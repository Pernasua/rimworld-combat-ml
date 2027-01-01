#include "rwsim/ai/job_drivers.hpp"

#include <algorithm>
#include <map>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>

#include "mech_jobs.hpp"
#include "revenant.hpp"
#include "rwsim/ai/ai_context.hpp"
#include "rwsim/ai/attack_target_finder.hpp"
#include "rwsim/ai/gear.hpp"
#include "rwsim/ai/job_tracker.hpp"
#include "rwsim/ai/mind_state.hpp"
#include "rwsim/ai/pawn_util.hpp"
#include "rwsim/ai/toils.hpp"
#include "rwsim/combat/ce_suppression.hpp"
#include "rwsim/combat/combat.hpp"
#include "rwsim/combat/devourer.hpp"
#include "rwsim/combat/equipment.hpp"
#include "rwsim/combat/fire.hpp"
#include "rwsim/combat/sidearms.hpp"
#include "rwsim/core/gen_hash.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/ingestion_defs.hpp"
#include "rwsim/data/job_defs.hpp"
#include "rwsim/data/pawn_kind_defs.hpp"
#include "rwsim/data/stat_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/data/verb_properties.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/stats/stat_def_of.hpp"
#include "rwsim/world/forbiddable.hpp"
#include "rwsim/world/gen_adj.hpp"
#include "rwsim/world/gen_grid.hpp"
#include "rwsim/world/gen_place.hpp"
#include "rwsim/world/hostility.hpp"
#include "rwsim/world/invisibility.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/outfit_stand.hpp"
#include "rwsim/world/path_finder.hpp"
#include "rwsim/world/path_follower.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/run_and_gun.hpp"
#include "rwsim/world/stat_source.hpp"
#include "rwsim/world/thing_class.hpp"
#include "rwsim/world/thing_lifecycle.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim {

namespace {

// JobDriver_Wait.TargetSearchInterval.
constexpr int kTargetSearchInterval = 4;
// JobDriver_FleeAndCower.CowerTicks and CheckFleeAgainIntervalTicks.
constexpr int kCowerTicks = 1200;
constexpr int kCheckFleeAgainIntervalTicks = 35;

bool is_job(const Job& job, std::string_view def_name) { return job.def->def_name == def_name; }

// Wait_Combat and RunAndGun.JobDriver_SetupToils use the same threat scan.
bool fire_at_best_target(World& world, Pawn& pawn, std::optional<VerbRef> verb) {
  if (!verb) return false;
  const auto info = combat::verb_info(world, pawn, *verb, LocalTarget::invalid());
  if (!info || info->properties->is_melee_attack()) return false;
  TargetScanFlags flags =
      TargetScanFlags::NeedLOSToAll | TargetScanFlags::NeedThreat | TargetScanFlags::NeedAutoTargetable;
  const ThingDef* projectile = info->projectile;
  if (info->properties->ai_beam_is_incendiary ||
      (projectile && projectile->projectile && projectile->projectile->ai_is_incendiary)) {
    flags = flags | TargetScanFlags::NeedNonBurning;
  }
  Thing* target = best_shoot_target_from_current_position(world, pawn, flags);
  if (target == nullptr) return false;
  combat::try_start_attack(world, pawn, LocalTarget(target));
  return true;
}

}  // namespace

// ---- JobDriver_Wait ---------------------------------------------------------

std::vector<std::unique_ptr<Toil>> JobDriver_Wait::make_new_toils() {
  // Job.forceSleep (deathrest and the lay down toil) is outside a fight.
  auto toil = std::make_unique<Toil>("MakeNewToils");
  toil->init_action = [this] {
    pawn_.map->pawn_destination_reservation_manager().reserve(pawn_, pawn_.position);
    stop_path(world_, pawn_);
    if (world_.allow_shared_destination_reservations) {
      pawn_.map->pawn_destination_reservation_manager().reserve(pawn_, pawn_.position);
    }
    check_for_auto_attack();
  };
  toil->tick_interval_action = [this](int delta) {
    const Job& j = job();
    if (j.expiry_interval == -1 && is_job(j, "Wait_Combat") && !pawn_.drafted) {
      // The game logs an error and ends the toil; the sim throws.
      throw std::logic_error(describe(pawn_) + " is in an eternal Wait_Combat without being drafted");
    }
    if (is_tick_interval_delta(world_, pawn_.id, kTargetSearchInterval, delta)) check_for_auto_attack();
  };
  decorate_wait_toil(*toil);
  toil->default_complete_mode = ToilCompleteMode::Never;
  // Job.overrideFacing and the duty focus only turn the pawn (rotation).
  std::vector<std::unique_ptr<Toil>> toils;
  toils.push_back(std::move(toil));
  return toils;
}

void JobDriver_WaitKnockdown::set_initial_posture() { pawn().ai.posture = PawnPosture::LayingOnGroundNormal; }

// ---- JobDriver_LayDown --------------------------------------------------------

void JobDriver_LayDown::require_supported() const {
  const Thing* thing = job().target_a.thing;
  if (thing != nullptr && is_a(*thing, "Building_Bed")) {
    throw std::logic_error("JobDriver_LayDown in a bed: beds are outside a fight");
  }
}

void JobDriver_LayDown::notify_starting() {
  JobDriver::notify_starting();
  can_move_or_crawl_ = !pawn_.downed() || health::can_crawl(world_, pawn_);
}

bool JobDriver_LayDown::is_continuation(const Job& other) const {
  return job().target_a == other.target_a;
}

bool JobDriver_LayDown::can_begin_now_while_lying_down() const {
  // JobInBedUtility.InBedOrRestSpotNow for a cell: on it, spawned.
  const LocalTarget spot = job().target_a;
  return spot.is_valid() && pawn_.spawned && spot.thing == nullptr && pawn_.position == spot.cell;
}

std::vector<std::unique_ptr<Toil>> JobDriver_LayDown::make_new_toils() {
  std::vector<std::unique_ptr<Toil>> toils;
  // No bed: the walk to the spot unless the pawn is held there or cannot move.
  const Thing* thing = job().target_a.thing;
  if (thing == nullptr && can_move_or_crawl_) {
    std::unique_ptr<Toil> go = toils::goto_cell(*this, TargetIndex::A, PathEndMode::OnCell);
    go->add_fail_condition([this] { return pawn_.downed() && !health::can_crawl(world_, pawn_); });
    toils.push_back(std::move(go));
  }
  // Toils_LayDown.LayDown(A, hasBed: false, lookForOtherJobs: true).
  auto lay_down = std::make_unique<Toil>("LayDown");
  lay_down->init_action = [this] {
    stop_path(world_, pawn_);
    pawn_.ai.posture = PawnPosture::LayingOnGroundNormal;
    MindState& mind = pawn_.ai.mind;
    if (mind.apply_bed_thoughts_tick == 0) {
      mind.apply_bed_thoughts_tick = world_.tick() + pawn_rand(world_, pawn_).range(2500, 10000);
    }
  };
  lay_down->tick_action = [this] {
    if (gen::is_hash_interval_tick(world_.tick(), pawn_.id, 211)) check_for_job_override(world_, ctx_, pawn_);
  };
  lay_down->default_complete_mode = ToilCompleteMode::Never;
  toils.push_back(std::move(lay_down));
  return toils;
}

// ---- JobDriver_HunkerDown (Combat Extended) ---------------------------------

std::vector<std::unique_ptr<Toil>> JobDriver_HunkerDown::make_new_toils() {
  add_end_condition(fail_on_despawned_or_null(*this, TargetIndex::A));
  if (world_.stats == nullptr) throw std::logic_error("JobDriver_HunkerDown reads MoveSpeed through World.stats");
  const float move_speed = world_.stats->stat_value(pawn_, stats::StatDefOf::of(world_.pack()).move_speed, true);
  const int change_posture_delay = 10 + mathf::round_to_int(60.0f / mathf::max(0.6f, move_speed - 1.25f));
  std::unique_ptr<Toil> change_posture = toils::wait(*this, change_posture_delay);
  change_posture->add_finish_action([this] { pawn_.ai.posture = PawnPosture::LayingOnGroundNormal; });
  // GetUpCheckInterval.
  auto nothing = std::make_unique<Toil>("Hunkering");
  nothing->default_complete_mode = ToilCompleteMode::Delay;
  nothing->default_duration = 60;
  std::unique_ptr<Toil> again = toils::jump_if(*this, nothing.get(), [this] {
    return combat::ce::suppressable(pawn_) && combat::ce::can_react_to_suppression(world_, pawn_) &&
           combat::ce::is_hunkering(world_, pawn_);
  });
  std::vector<std::unique_ptr<Toil>> toils;
  toils.push_back(std::move(change_posture));
  toils.push_back(std::move(nothing));
  toils.push_back(std::move(again));
  return toils;
}

void JobDriver_Wait::notify_stance_changed() {
  if (pawn_.combat.stance.kind == StanceKind::Mobile) check_for_auto_attack();
}

void JobDriver_Wait::check_for_auto_attack() {
  // An invisible pawn the player does not control waits unseen
  // (Pawn.IsPlayerControlled: a player-controlled colonist, since colony
  // mechs need a mechanitor and colony subhumans are Anomaly's). Shamblers
  // are Anomaly's.
  const bool carrying_pawn = pawn_.carried != nullptr && as_pawn(*pawn_.carried) != nullptr;
  if (!kind_def_of(pawn_).can_melee_attack || pawn_.downed() || pawn_.combat.full_body_busy() || carrying_pawn ||
      (!is_colonist_player_controlled(world_, pawn_) && is_psychologically_invisible(world_, pawn_))) {
    return;
  }
  // DESIGN.md Override 2: an explicit Idle intent waits without attacking.
  if (pawn_.ai.intent.kind == IntentKind::Idle) return;
  if (current()) state().collide_with_pawns = false;
  const bool violent = !work_tag_is_disabled(pawn_, WorkTags::Violent);
  const Faction* player = world_.player_faction();
  const bool firefighter = race_props(pawn_).tool_user() && player != nullptr && pawn_.faction == player->id &&
                           !work_tag_is_disabled(pawn_, WorkTags::Firefighting);
  if (!(violent || firefighter)) return;
  Fire* fire = nullptr;
  const Map& map = *pawn_.map;
  for (int i = 0; i < 9; ++i) {
    const Cell cell = pawn_.position + gen_adj::kAdjacentCellsAndInside[static_cast<std::size_t>(i)];
    if (!cell.in_bounds(map.size())) continue;
    // A copy: a melee attack below can change the cell's things.
    const std::vector<Thing*> things = gen_grid::get_thing_list(cell, map);
    for (Thing* thing : things) {
      Pawn* other = as_pawn(*thing);
      if (violent && kind_def_of(pawn_).can_melee_attack && other != nullptr &&
          !threat_disabled(world_, *other, &pawn_) && hostile_to(world_, pawn_, *other)) {
        // CompActivity is Anomaly's; the roamer and active threat tests.
        const Faction* faction = world_.find_faction(pawn_.faction);
        if (!threat_disabled_because_non_aggressive_roamer(world_, pawn_, other) && faction != nullptr &&
            is_active_threat_to(world_, *other, *faction)) {
          combat::try_melee_attack(world_, pawn_, *other);
          if (current()) state().collide_with_pawns = true;
          return;
        }
      }
      // The smallest fire in reach, the one in the pawn's own cell winning,
      // not one burning on the pawn itself.
      if (Fire* candidate = as_fire(*thing); firefighter && candidate != nullptr &&
                                                   (fire == nullptr || candidate->fire.fire_size < fire->fire.fire_size ||
                                                    i == 8) &&
                                                   candidate->fire.parent != &pawn_) {
        fire = candidate;
      }
    }
  }
  if (fire != nullptr && (!pawn_.in_mental_state() || pawn_.mental_state_def()->allow_beatfire)) {
    combat::try_beat_fire(world_, pawn_, *fire);
    return;
  }
  const Job& j = job();
  if (!violent || !j.can_use_ranged_weapon || !is_job(j, "Wait_Combat") || !pawn_.fire_at_will) return;
  if (fire_at_best_target(world_, pawn_, combat::current_effective_verb(world_, pawn_)) && current()) {
    state().collide_with_pawns = true;
  }
}

void JobDriver_WaitDowned::decorate_wait_toil(Toil& wait) {
  JobDriver_Wait::decorate_wait_toil(wait);
  wait.add_fail_condition([this] { return !pawn_.downed(); });
}

// ---- JobDriver_Goto -----------------------------------------------------------

bool JobDriver_Goto::try_make_pre_toil_reservations(bool) {
  pawn_.map->pawn_destination_reservation_manager().reserve(pawn_, job().target_a.cell_of());
  return true;
}

std::vector<std::unique_ptr<Toil>> JobDriver_Goto::make_new_toils() {
  std::vector<std::unique_ptr<Toil>> toils;
  auto go = toils::goto_cell(*this, TargetIndex::A, PathEndMode::OnCell);
  go->pre_tick_actions.push_back([this] {
    if (job().exit_map_on_arrival && is_exit_cell(world_, pawn_.position)) try_exit_map();
  });
  if (world_.run_and_gun) {
    go->pre_tick_actions.push_back([this] {
      // RunAndGun.JobDriver_SetupToils checks every ten ticks of Goto.
      if (!gen::is_hash_interval_tick(world_.tick(), pawn_.id, 10) || pawn_.combat.full_body_busy() ||
          !pawn_.fire_at_will || pawn_.downed() || pawn_.faction == kNoFaction || combat::is_burning(pawn_) ||
          (!pawn_.drafted && is_colonist(world_, pawn_)) || work_tag_is_disabled(pawn_, WorkTags::Violent) ||
          !run_and_gun_enabled(world_, pawn_)) return;
      fire_at_best_target(world_, pawn_, combat::try_get_attack_verb(world_, pawn_, nullptr));
    });
  }
  // failIfCantJoinOrCreateCaravan and a target pawn held in a corpse are
  // caravan and corpse states, outside a fight.
  go->add_fail_condition([this] {
    const Thing* thing = job().target_a.thing;
    return thing != nullptr && thing->destroyed;
  });
  // The look-at target only turns the pawn; the control group tag is a
  // mechanitor's.
  toils.push_back(std::move(go));
  auto arrive = std::make_unique<Toil>("MakeNewToils");
  arrive->init_action = [this] {
    Job& j = job();
    if (pawn_.ai.mind.forced_goto_position == j.target_a.cell_of()) pawn_.ai.mind.forced_goto_position = Cell::invalid();
    if (j.exit_map_on_arrival && (CellRect::whole_map(pawn_.map->size()).is_on_edge(pawn_.position) ||
                                  is_exit_cell(world_, pawn_.position))) {
      try_exit_map();
    }
  };
  arrive->default_complete_mode = ToilCompleteMode::Instant;
  toils.push_back(std::move(arrive));
  return toils;
}

void JobDriver_Goto::try_exit_map() {
  // JobDriver_Goto.TryExitMap: caravans, mechanitors and metalhorrors are
  // outside a fight, so the pawn leaves.
  pawn_exit_map(world_, ctx_, pawn_);
}

// ---- JobDriver_GotoMindControlled -------------------------------------------------

std::vector<std::unique_ptr<Toil>> JobDriver_GotoMindControlled::make_new_toils() {
  std::vector<std::unique_ptr<Toil>> toils;
  toils.push_back(toils::goto_cell(*this, TargetIndex::A, PathEndMode::OnCell));
  if (job().def->wait_after_arriving > 0) toils.push_back(toils::wait(*this, job().def->wait_after_arriving));
  return toils;
}

// ---- JobDriver_Vomit ---------------------------------------------------------------

std::vector<std::unique_ptr<Toil>> JobDriver_Vomit::make_new_toils() {
  std::vector<std::unique_ptr<Toil>> toils;
  auto vomit = std::make_unique<Toil>("MakeNewToils");
  vomit->init_action = [this] {
    Rand& rand = pawn_rand(world_, pawn_);
    ticks_left_ = rand.range(300, 900);
    const Map& map = *pawn_.map;
    int tries = 0;
    Cell cell;
    do {
      cell = pawn_.position + gen_adj::kAdjacentCellsAndInside[static_cast<std::size_t>(rand.range(0, 9))];
      ++tries;
      if (tries > 12) {
        cell = pawn_.position;
        break;
      }
    } while (!cell.in_bounds(map.size()) || !gen_grid::standable(cell, map));
    job().target_a = LocalTarget(cell);
    stop_path(world_, pawn_);
  };
  vomit->tick_interval_action = [this](int delta) {
    ticks_left_ -= delta;
    if (ticks_left_ <= 0) ready_for_next_toil();
  };
  vomit->default_complete_mode = ToilCompleteMode::Never;
  toils.push_back(std::move(vomit));
  return toils;
}

// ---- JobDriver_AttackMelee ------------------------------------------------------

bool JobDriver_AttackMelee::try_make_pre_toil_reservations(bool) {
  Thing* target = job().target_a.thing;
  if (target != nullptr && is_attack_target(*target)) {
    pawn_.map->attack_target_reservation_manager().reserve(pawn_, job().load_id, *target);
  }
  if (world_.simple_sidearms && target && as_pawn(*target) &&
      combat::draw_melee_sidearm(world_, pawn_, *as_pawn(*target), false)) {
    // A forced attack may still name a verb of the gun now in inventory.
    job().verb_to_use = {};
  }
  return true;
}

std::vector<std::unique_ptr<Toil>> JobDriver_AttackMelee::make_new_toils() {
  // The finish action that queues an attack on a nearby identical thing reads
  // ThingDef.autoTargetNearbyIdenticalThings, set only on Anomaly fleshmass
  // and Odyssey natural buildings, which the sim does not model.
  std::vector<std::unique_ptr<Toil>> toils;
  // The first toil sets killIncappedTarget for a starving pawn whose duty
  // attacks the downed, or for a dormant CompActivity target: the food need
  // and CompActivity are outside a fight, so it does nothing here and stays
  // for the toil order.
  toils.push_back(toils::do_atomic(nullptr));
  toils.push_back(toils::throw_colonist_attacking_mote());
  auto follow = toils::follow_and_melee_attack(*this, TargetIndex::A, TargetIndex::B, [this] {
    Thing* thing = job_target(job(), TargetIndex::A).thing;
    const Pawn* target_pawn = as_pawn(*thing);
    if (job().reacting_to_melee_threat && target_pawn != nullptr && !combat::awake(world_, *target_pawn)) {
      end_job_with(JobCondition::InterruptForced);
      return;
    }
    const VerbRef verb = job().verb_to_use;
    if (combat::try_melee_attack(world_, pawn_, *thing, verb) && current()) {
      // LordJob_Ritual_Duel is outside a fight.
      ++num_melee_attacks_made_;
      if (num_melee_attacks_made_ >= job().max_num_melee_attacks) end_job_with(JobCondition::Succeeded);
    }
  });
  follow->add_end_condition(fail_on_despawned_or_null(*this, TargetIndex::A));
  toils.push_back(std::move(follow));
  return toils;
}

void JobDriver_AttackMelee::notify_pather_failed() {
  if (job().attack_door_if_target_lost && pawn_.map != nullptr && job().target_a.is_valid()) {
    const TraverseParms parms = TraverseParms::for_pawn(world_, pawn_, Danger::Deadly, TraverseMode::PassDoors);
    const std::optional<PawnPath> path =
        find_path_now(*pawn_.map, pawn_.position, LocalTarget(job().target_a.cell_of()), PathEndMode::OnCell, parms);
    if (!path.has_value()) {
      return;
    }
    Building* blocker = first_blocking_building(*pawn_.map, *path, pawn_);
    if (blocker != nullptr && blocker->position.in_hor_dist_of(pawn_.position, 6.0f)) {
      Rand& rand = pawn_rand(world_, pawn_);
      job().target_a = blocker;
      job().max_num_melee_attacks = rand.range_inclusive(2, 5);
      job().expiry_interval = rand.range(2000, 4000);
      return;
    }
  }
  JobDriver::notify_pather_failed();
}

bool JobDriver_AttackMelee::is_continuation(const Job& other) const {
  return job_target(job(), TargetIndex::A) == job_target(other, TargetIndex::A);
}

// ---- JobDriver_AttackStatic -----------------------------------------------------

std::vector<std::unique_ptr<Toil>> JobDriver_AttackStatic::make_new_toils() {
  // The finish action that queues a nearby identical thing: see AttackMelee.
  std::vector<std::unique_ptr<Toil>> toils;
  toils.push_back(toils::throw_colonist_attacking_mote());
  auto init = std::make_unique<Toil>("MakeNewToils");
  init->init_action = [this] {
    if (Thing* thing = job().target_a.thing) {
      if (const Pawn* target = as_pawn(*thing)) started_incapacitated_ = target->downed();
    }
    stop_path(world_, pawn_);
  };
  init->tick_interval_action = [this](int) {
    const LocalTarget target = job().target_a;
    if (!target.is_valid()) {
      end_job_with(JobCondition::Succeeded);
      return;
    }
    if (target.has_thing()) {
      const Pawn* target_pawn = as_pawn(*target.thing);
      if (target.thing->destroyed || (target_pawn != nullptr && !started_incapacitated_ && target_pawn->downed()) ||
          (target_pawn != nullptr && is_psychologically_invisible(world_, *target_pawn))) {
        end_job_with(JobCondition::Succeeded);
        return;
      }
    }
    if (num_attacks_made_ >= job().max_num_static_attacks && !pawn_.combat.full_body_busy()) {
      end_job_with(JobCondition::Succeeded);
    } else if (combat::try_start_attack(world_, pawn_, target)) {
      ++num_attacks_made_;
    } else if (current() && !pawn_.combat.full_body_busy()) {
      const std::optional<VerbRef> verb =
          combat::try_get_attack_verb(world_, pawn_, target.thing, !is_colonist(world_, pawn_));
      // Under Combat Extended, Verb_ShootCE.Available starts a reload or
      // CompAmmoUser.DoOutOfAmmoAction puts the gun away while it refuses
      // (try_start_attack's or this one), ending this job; the game's driver
      // goes on with its own job, whose EndJobWith then does nothing.
      if (!current()) return;
      if (job().end_if_cant_shoot_target_from_cur_pos &&
          (!verb || !combat::can_hit_target_from(world_, pawn_, *verb, pawn_.position, target))) {
        end_job_with(JobCondition::Incompletable);
      } else if (job().end_if_cant_shoot_in_melee) {
        if (!verb) {
          end_job_with(JobCondition::Incompletable);
        } else {
          const std::optional<combat::VerbInfo> info = combat::verb_info(world_, pawn_, *verb, target);
          const float min_range = info->effective_min_range;
          if (static_cast<float>(pawn_.position.distance_to_squared(target.cell_of())) < min_range * min_range &&
              pawn_.position.adjacent_to_8way_or_inside(target.cell_of())) {
            end_job_with(JobCondition::Incompletable);
          }
        }
      }
    }
  };
  init->default_complete_mode = ToilCompleteMode::Never;
  init->active_skill = [this] { return toils::active_skill_for_toil(*this); };
  toils.push_back(std::move(init));
  return toils;
}

// ---- JobDriver_Flee and JobDriver_FleeAndCower ----------------------------------

bool JobDriver_Flee::try_make_pre_toil_reservations(bool) {
  pawn_.map->pawn_destination_reservation_manager().reserve(pawn_, job_target(job(), TargetIndex::A).cell_of());
  return true;
}

std::vector<std::unique_ptr<Toil>> JobDriver_Flee::make_new_toils() {
  std::vector<std::unique_ptr<Toil>> toils;
  // The first toil only shows a colonist's flee mote.
  auto mote = std::make_unique<Toil>("MakeNewToils");
  mote->atomic_with_previous = true;
  mote->default_complete_mode = ToilCompleteMode::Instant;
  toils.push_back(std::move(mote));
  auto go = toils::goto_cell(*this, TargetIndex::A, PathEndMode::OnCell);
  go->tick_action = [this] {
    if (job().exit_map_on_arrival && is_exit_cell(world_, pawn_.position)) pawn_exit_map(world_, ctx_, pawn_);
  };
  go->add_fail_condition([this] { return pawn_.downed() && !health::can_crawl(world_, pawn_); });
  toils.push_back(std::move(go));
  auto arrive = std::make_unique<Toil>("MakeNewToils");
  arrive->init_action = [this] {
    if (job().exit_map_on_arrival && (CellRect::whole_map(pawn_.map->size()).is_on_edge(pawn_.position) ||
                                      is_exit_cell(world_, pawn_.position))) {
      pawn_exit_map(world_, ctx_, pawn_);
    }
  };
  arrive->default_complete_mode = ToilCompleteMode::Instant;
  toils.push_back(std::move(arrive));
  return toils;
}

std::vector<std::unique_ptr<Toil>> JobDriver_FleeAndCower::make_new_toils() {
  std::vector<std::unique_ptr<Toil>> toils = JobDriver_Flee::make_new_toils();
  auto cower = std::make_unique<Toil>("MakeNewToils");
  cower->default_complete_mode = ToilCompleteMode::Delay;
  cower->default_duration = kCowerTicks;
  cower->tick_interval_action = [this](int delta) {
    if (gen::is_hash_interval_tick(world_.tick(), pawn_.id, kCheckFleeAgainIntervalTicks, delta) &&
        should_start_fleeing(world_, pawn_)) {
      end_job_with(JobCondition::InterruptForced);
    }
  };
  toils.push_back(std::move(cower));
  return toils;
}

// ---- JobDriver_Ingest -----------------------------------------------------------

void JobDriver_Ingest::require_supported() const {
  const Thing* source = job().target_a.thing;
  // A nutrient paste dispenser (a building, no ingestible) is outside a fight.
  if (source == nullptr || !source->def->ingestible.has_value()) {
    throw std::logic_error("JobDriver_Ingest needs an ingestible thing as target A");
  }
  if (!race_props(pawn_).tool_user()) {
    throw std::logic_error("JobDriver_Ingest for a pawn that is not a tool user is deferred with animals");
  }
  // Every ported Ingest job is made with a count.
  if (job().count <= 0) throw std::logic_error("JobDriver_Ingest needs a job count");
}

bool JobDriver_Ingest::try_make_pre_toil_reservations(bool) {
  // The game reserves the ingestible for a pawn with a faction (10 pawns,
  // FoodUtility.GetMaxAmountToPickup's count). The physical reservations are
  // left out, so it fails only where ReservationManager.CanReserve fails
  // whoever else claims: a pawn that is not spawned, or an ingestible
  // destroyed since the job was made (the dose a suspended Ingest dropped,
  // burned before the job resumes).
  if (pawn_.faction == kNoFaction) return true;
  return pawn_.spawned && !job().target_a.thing->destroyed;
}

void JobDriver_Ingest::notify_starting() {
  JobDriver::notify_starting();
  // usingNutrientPasteDispenser: dispensers are outside a fight.
  const Thing* source = job().target_a.thing;
  eating_from_inventory_ = std::ranges::find(pawn_.inventory, source) != pawn_.inventory.end();
}

std::vector<std::unique_ptr<Toil>> JobDriver_Ingest::make_new_toils() {
  add_fail_condition([this] {
    const Thing* source = job().target_a.thing;
    // Thing.IngestibleNow: not burning and ingestible.
    return !source->destroyed && (!source->def->ingestible.has_value() || combat::is_burning(*source));
  });
  // JobDriver_Ingest.ChewDurationMultiplier.
  float multiplier = 1.0f;
  const Thing* source = job().target_a.thing;
  if (source->def->ingestible->use_eating_speed_stat) {
    multiplier = 1.0f / world_.stats->stat_value(pawn_, world_.pack().get<StatDef>("EatingSpeed"), true);
  }
  auto chewing = toils::chew_ingestible(*this, multiplier, TargetIndex::A, TargetIndex::B);
  chewing->add_fail_condition([this] {
    const Thing* thing = job().target_a.thing;
    return !thing->spawned && pawn_.carried != thing;
  });
  chewing->add_end_condition(fail_on_cannot_touch(*this, TargetIndex::A, PathEndMode::Touch));
  const Toil* chew = chewing.get();
  std::vector<std::unique_ptr<Toil>> toils;
  // PrepareToIngestToils_ToolUser: a dose in the inventory is taken into the
  // hands; one on the ground (dropped as a suspended Ingest's cleanup put it
  // down) is walked to and picked up, or, by a pawn without manipulation,
  // chewed where it lies. Then an undrafted pawn walks to a chew spot, and a
  // table beside the pawn is looked for. takeExtraIngestibles is set only by
  // the food job givers, outside a fight.
  if (eating_from_inventory_) {
    toils.push_back(toils::take_item_from_inventory_to_carrier(*this, TargetIndex::A));
  } else {
    toils.push_back(reserve_food());
    // Both walks' FailOnDespawnedNullOrForbidden(A) is GotoThing's own
    // FailOnDespawnedOrNull: forbidding is not modelled.
    auto pickup_walk = toils::goto_thing(*this, TargetIndex::A, PathEndMode::ClosestTouch);
    const Toil* to_pickup = pickup_walk.get();
    toils.push_back(toils::jump_if(*this, to_pickup, [this] {
      return health::capable_of(world_, pawn_, world_.pack().get<PawnCapacityDef>("Manipulation"));
    }));
    toils.push_back(toils::goto_thing(*this, TargetIndex::A, PathEndMode::Touch));
    toils.push_back(toils::jump(*this, chew));
    toils.push_back(std::move(pickup_walk));
    toils.push_back(pickup_ingestible());
  }
  if (!pawn_.drafted) {
    auto carry = toils::carry_ingestible_to_chew_spot(*this, TargetIndex::A);
    carry->add_end_condition(fail_on_destroyed_or_null(*this, TargetIndex::A));
    toils.push_back(std::move(carry));
  }
  toils.push_back(toils::find_adjacent_eat_surface(*this, TargetIndex::B, TargetIndex::A));
  toils.push_back(std::move(chewing));
  toils.push_back(toils::finalize_ingest(*this, TargetIndex::A));
  // The jump back to chewing is for eating a corpse; a drug is never one.
  toils.push_back(toils::jump_if(*this, chew, [] { return false; }));
  return toils;
}

std::unique_ptr<Toil> JobDriver_Ingest::reserve_food() {
  // JobDriver_Ingest.ReserveFood for a pawn with a faction and an ingestible
  // it does not carry: the job's count becomes FoodUtility.GetMaxAmountToPickup's,
  // the wanted count (1 for none) and at most the stack (CanReserveStack
  // leaves it whole without other claimants). Its reservation is left out
  // with the physical reservations; the failure it logs needs another
  // claimant or a destroyed ingestible, which the job's own reservation
  // refused as it started this tick.
  auto toil = std::make_unique<Toil>("ReserveFood");
  toil->init_action = [this] {
    Thing* thing = job().target_a.thing;
    if (pawn_.faction == kNoFaction || pawn_.carried == thing) return;
    const int wanted = job().count < 0 ? 1 : job().count;
    const int amount = std::min(wanted, thing->stack_count);
    if (amount != 0) job().count = amount;
  };
  toil->default_complete_mode = ToilCompleteMode::Instant;
  toil->atomic_with_previous = true;
  return toil;
}

std::unique_ptr<Toil> JobDriver_Ingest::pickup_ingestible() {
  // Toils_Ingest.PickupIngestible with the job's count ReserveFood left (at
  // least 1): Pawn_CarryTracker.TryStartCarry of min(stack, count), the
  // carried thing becoming target A (the release of a part left on the ground
  // is the physical reservations').
  auto toil = std::make_unique<Toil>("PickupIngestible");
  toil->init_action = [this] {
    Thing& thing = *job().target_a.thing;
    try_start_carry(world_, pawn_, thing, std::min(thing.stack_count, job().count));
    job().target_a = LocalTarget(pawn_.carried);
  };
  toil->default_complete_mode = ToilCompleteMode::Instant;
  return toil;
}

// ---- JobDriver_ExtinguishSelf, JobDriver_CastVerbOnce and JobDriver_Ignite ------------

std::vector<std::unique_ptr<Toil>> JobDriver_ExtinguishSelf::make_new_toils() {
  std::vector<std::unique_ptr<Toil>> toils;
  auto pat = std::make_unique<Toil>("MakeNewToils");
  pat->default_complete_mode = ToilCompleteMode::Delay;
  pat->default_duration = 150;
  toils.push_back(std::move(pat));
  auto out = std::make_unique<Toil>("MakeNewToils");
  out->init_action = [this] {
    // RecordDefOf.FiresExtinguished is a record, outside a fight.
    destroy(world_, *job().target_a.thing);
  };
  out->add_end_condition(fail_on_destroyed_or_null(*this, TargetIndex::A));
  out->default_complete_mode = ToilCompleteMode::Instant;
  toils.push_back(std::move(out));
  return toils;
}

std::vector<std::unique_ptr<Toil>> JobDriver_CastVerbOnce::make_new_toils() {
  add_end_condition(fail_on_despawned_or_null(*this, TargetIndex::A));
  std::vector<std::unique_ptr<Toil>> toils;
  toils.push_back(toils::goto_cast_position(*this, TargetIndex::A, TargetIndex::B));
  toils.push_back(toils::cast_verb(*this, TargetIndex::A));
  return toils;
}

std::vector<std::unique_ptr<Toil>> JobDriver_CastVerbOnceStatic::make_new_toils() {
  add_end_condition(fail_on_despawned_or_null(*this, TargetIndex::A));
  std::vector<std::unique_ptr<Toil>> toils;
  toils.push_back(toils::stop_dead(*this));
  toils.push_back(toils::cast_verb(*this, TargetIndex::A));
  return toils;
}

bool JobDriver_CastJump::try_make_pre_toil_reservations(bool) {
  pawn_.map->pawn_destination_reservation_manager().reserve(pawn_, job().target_a.cell_of());
  return true;
}

std::vector<std::unique_ptr<Toil>> JobDriver_Carried::make_new_toils() {
  add_end_condition([this] { return pawn_.spawned ? JobCondition::Succeeded : JobCondition::Ongoing; });
  std::vector<std::unique_ptr<Toil>> toils;
  auto carry = std::make_unique<Toil>("CarryToil");
  carry->default_complete_mode = ToilCompleteMode::Never;
  toils.push_back(std::move(carry));
  return toils;
}

std::vector<std::unique_ptr<Toil>> JobDriver_IdleWhileDespawned::make_new_toils() {
  add_end_condition([this] { return pawn_.spawned ? JobCondition::Succeeded : JobCondition::Ongoing; });
  std::vector<std::unique_ptr<Toil>> toils;
  auto idle = std::make_unique<Toil>("IdleWhileDespawned");
  idle->default_complete_mode = ToilCompleteMode::Never;
  toils.push_back(std::move(idle));
  return toils;
}

std::vector<std::unique_ptr<Toil>> JobDriver_Ignite::make_new_toils() {
  add_end_condition(fail_on_despawned_or_null(*this, TargetIndex::A));
  auto go = toils::goto_thing(*this, TargetIndex::A, PathEndMode::Touch);
  // FailOnBurningImmobile.
  go->add_end_condition([this] {
    const Thing* target = job().target_a.thing;
    return target != nullptr && combat::is_burning(*target) ? JobCondition::Incompletable : JobCondition::Ongoing;
  });
  if (job().ensure_reachable) {
    // FailOnCannotReach(A, Touch): checked on the pawn's 300-tick hash interval.
    go->add_end_condition([this] {
      return gen::is_hash_interval_tick(world_.tick(), pawn_.id, 300) &&
                     !pawn_can_reach(pawn_, job().target_a, PathEndMode::Touch, Danger::Deadly)
                 ? JobCondition::Incompletable
                 : JobCondition::Ongoing;
    });
  }
  std::vector<std::unique_ptr<Toil>> toils;
  toils.push_back(std::move(go));
  auto ignite = std::make_unique<Toil>("MakeNewToils");
  ignite->init_action = [this] { combat::try_start_ignite(world_, pawn_, *job().target_a.thing); };
  ignite->default_complete_mode = ToilCompleteMode::Instant;
  toils.push_back(std::move(ignite));
  return toils;
}

// ---- JobDriver_Equip, DropEquipment and RemoveApparel ------------------------------

bool JobDriver_Equip::target_is_on_outfit_stand() const {
  const Thing* target = job().target_a.thing;
  if (target == nullptr || target->spawned || target->holder == nullptr) return false;
  const Building* holder = as_building(*target->holder);
  return holder != nullptr && holder->outfit_stand.has_value();
}

void JobDriver_Equip::notify_starting() {
  JobDriver::notify_starting();
  if (target_is_on_outfit_stand()) job().target_b = LocalTarget(job().target_a.thing->holder);
}

std::vector<std::unique_ptr<Toil>> JobDriver_Equip::make_new_toils() {
  add_end_condition(fail_on_destroyed_or_null(*this, TargetIndex::A));
  // FailOnBurningImmobile(A).
  add_end_condition([this] {
    const Thing* thing = job().target_a.thing;
    return thing != nullptr && thing->spawned && combat::is_burning(*thing) ? JobCondition::Incompletable
                                                                            : JobCondition::Ongoing;
  });
  std::vector<std::unique_ptr<Toil>> toils;
  toils.push_back(toils::do_action([this] { pawn_.ai.mind.dropped_weapon = nullptr; }));
  // GotoThing (which fails once the weapon, or the stand holding it, is
  // despawned) with FailOnDespawnedNullOrForbidden, FailOnDespawnedOrNull
  // alone for a job that ignores forbidding.
  const bool on_stand = target_is_on_outfit_stand();
  const TargetIndex walk_to = on_stand ? TargetIndex::B : TargetIndex::A;
  auto go = toils::goto_thing(*this, walk_to, PathEndMode::ClosestTouch);
  if (!job().ignore_forbidden) go->add_end_condition(fail_on_forbidden(*this, walk_to));
  toils.push_back(std::move(go));
  auto equip = std::make_unique<Toil>("MakeNewToils");
  if (on_stand) {
    equip->init_action = [this] {
      Building& stand = *as_building(*job().target_b.thing);
      Thing* weapon = stand_held_weapon(stand);
      if (weapon == nullptr || weapon != job().target_a.thing) {
        end_job_with(JobCondition::Errored);
        return;
      }
      stand_remove(stand, *weapon);
      combat::make_room_for(world_, pawn_, *weapon);
      combat::add_equipment(world_, pawn_, *weapon);
    };
    equip->default_complete_mode = ToilCompleteMode::Instant;
    toils.push_back(std::move(equip));
    return toils;
  }
  equip->init_action = [this] {
    Thing& thing = *job().target_a.thing;
    Thing* weapon = &thing;
    if (thing.def->stack_limit > 1 && thing.stack_count > 1) {
      weapon = &split_off(world_, thing, 1);
    } else if (thing.spawned) {
      despawn(world_, thing);
    }
    // A weapon another pawn took in the tick this one arrives (the goto's
    // FailOnDespawnedNullOrForbidden is checked by the driver's tick, after
    // the pather's arrival started this toil; the physical reservation that
    // would keep a pawn of a faction respecting it off is left out,
    // Approximations (ai)): Thing.DeSpawn logs that it is not spawned,
    // MakeRoomFor still drops the primary, and AddEquipment's ThingOwner.TryAdd
    // refuses a thing in another container with a warning.
    combat::make_room_for(world_, pawn_, *weapon);
    if (weapon->holder == nullptr) combat::add_equipment(world_, pawn_, *weapon);
    // The def's soundInteract is sound.
  };
  equip->default_complete_mode = ToilCompleteMode::Instant;
  toils.push_back(std::move(equip));
  return toils;
}

std::vector<std::unique_ptr<Toil>> JobDriver_DropEquipment::make_new_toils() {
  add_end_condition(fail_on_destroyed_or_null(*this, TargetIndex::A));
  std::vector<std::unique_ptr<Toil>> toils;
  auto wait = std::make_unique<Toil>("MakeNewToils");
  wait->init_action = [this] { stop_path(world_, pawn_); };
  wait->default_complete_mode = ToilCompleteMode::Delay;
  wait->default_duration = 30;
  toils.push_back(std::move(wait));
  auto drop = std::make_unique<Toil>("MakeNewToils");
  drop->init_action = [this] {
    Thing* equipment = job().target_a.thing;
    // Pawn_EquipmentTracker.TryDropEquipment: ThingOwner.TryDrop logs an
    // error for equipment the pawn does not hold and returns false.
    if (equipment == nullptr || std::ranges::find(pawn_.equipment, equipment) == pawn_.equipment.end() ||
        !combat::try_drop_equipment(world_, pawn_, *equipment, pawn_.position)) {
      end_job_with(JobCondition::Incompletable);
    }
  };
  toils.push_back(std::move(drop));
  return toils;
}

void JobDriver_RemoveApparel::notify_starting() {
  JobDriver::notify_starting();
  const Thing& apparel = *job().target_a.thing;
  duration_ = static_cast<int>(world_.stats->stat_value(apparel, world_.pack().get<StatDef>("EquipDelay"), true) * 60.0f);
}

std::vector<std::unique_ptr<Toil>> JobDriver_RemoveApparel::make_new_toils() {
  add_end_condition(fail_on_destroyed_or_null(*this, TargetIndex::A));
  std::vector<std::unique_ptr<Toil>> toils;
  toils.push_back(toils::wait(*this, duration_));
  toils.push_back(toils::do_action([this] {
    Thing& apparel = *job().target_a.thing;
    if (std::ranges::find(pawn_.apparel, &apparel) == pawn_.apparel.end()) {
      end_job_with(JobCondition::Incompletable);
      return;
    }
    // Pawn_ApparelTracker.TryDrop(ap, out resultingAp): ThingOwner.TryDrop at
    // PositionHeld, Near, the resulting apparel forbidden.
    Thing* dropped = nullptr;
    if (!try_drop_spawn(world_, apparel, pawn_.position_held(), ThingPlaceMode::Near, &dropped)) {
      end_job_with(JobCondition::Incompletable);
      return;
    }
    if (dropped != nullptr) set_forbidden(*dropped, true);
    job().target_a = LocalTarget(dropped);
    end_job_with(JobCondition::Succeeded);
  }));
  return toils;
}

bool ingesting_from_inventory(const Pawn& pawn) {
  const auto* driver = dynamic_cast<const JobDriver_Ingest*>(pawn.ai.cur_driver.get());
  return driver != nullptr && driver->eating_from_inventory();
}

// ---- Registry ---------------------------------------------------------------

namespace {

class JobDriver_DevourerDigest final : public JobDriver {
 public:
  using JobDriver::JobDriver;
  bool try_make_pre_toil_reservations(bool) override { return true; }

 protected:
  std::vector<std::unique_ptr<Toil>> make_new_toils() override {
    const auto& digestion = pawn().combat.digestion;
    auto wait = toils::wait(*this, digestion ? digestion->duration : 0);
    wait->add_end_condition([this] {
      return pawn().combat.digestion ? JobCondition::Ongoing : JobCondition::Incompletable;
    });
    wait->add_finish_action([this] { combat::finish_digestion(world(), pawn()); });
    std::vector<std::unique_ptr<Toil>> toils;
    toils.push_back(std::move(wait));
    return toils;
  }
};

using DriverFactory = std::shared_ptr<JobDriver> (*)(World&, AiContext&, Pawn&, const Job&);

template <class T>
std::shared_ptr<JobDriver> make(World& world, AiContext& ctx, Pawn& pawn, const Job& job) {
  return std::make_shared<T>(world, ctx, pawn, job);
}

// The class names drop their namespace, and RimWorld.JobDriver_Reload (the
// vanilla Reload job of CompApparelReloadable, which no ported rule makes)
// shares CombatExtended.JobDriver_Reload's: only CE's ReloadWeapon job gets
// the CE driver.
std::shared_ptr<JobDriver> make_ce_reload(World& world, AiContext& ctx, Pawn& pawn, const Job& job) {
  if (world.ruleset() != Ruleset::CombatExtended || job.def->def_name != "ReloadWeapon") {
    throw std::invalid_argument("JobDef " + job.def->def_name +
                                ": RimWorld.JobDriver_Reload (CompApparelReloadable) is not ported");
  }
  return make<JobDriver_Reload>(world, ctx, pawn, job);
}

// Vanilla alone does not start these jobs. Simple Sidearms shares only
// the pickup driver with Combat Extended's tactical AI.
template <class Driver>
std::shared_ptr<JobDriver> make_mod_job(World& world, AiContext& ctx, Pawn& pawn, const Job& job) {
  const bool sidearm_pickup = std::is_same_v<Driver, JobDriver_TakeInventory> && combat::uses_sidearms(world, pawn);
  if (world.ruleset() != Ruleset::CombatExtended && !sidearm_pickup) {
    throw std::invalid_argument("JobDef " + job.def->def_name + " has driver class " + job.def->driver_class +
                                ", which has no registered driver under the vanilla ruleset");
  }
  return make<Driver>(world, ctx, pawn, job);
}

const std::map<std::string, DriverFactory, std::less<>>& driver_registry() {
  static const std::map<std::string, DriverFactory, std::less<>> registry{
      {"JobDriver_AttackMelee", &make<JobDriver_AttackMelee>},
      {"JobDriver_AttackStatic", &make<JobDriver_AttackStatic>},
      {"JobDriver_BeatFire", &make<JobDriver_BeatFire>},
      {"JobDriver_Carried", &make<JobDriver_Carried>},
      {"JobDriver_CarryDownedPawn", &make<JobDriver_CarryDownedPawn>},
      {"JobDriver_CastAbility", &make<JobDriver_CastAbility>},
      {"JobDriver_CastAbilityGoTo", &make<JobDriver_CastAbilityGoTo>},
      {"JobDriver_ReleaseMechs", &make<JobDriver_ReleaseMechs>},
      {"JobDriver_DevourerDigest", &make<JobDriver_DevourerDigest>},
      {"JobDriver_RevenantAttack", &make<JobDriver_Revenant>},
      {"JobDriver_RevenantEscape", &make<JobDriver_Revenant>},
      {"JobDriver_RevenantWander", &make<JobDriver_Revenant>},
      {"JobDriver_RevenantSleep", &make<JobDriver_Revenant>},
      {"JobDriver_CastAbilityMelee", &make<JobDriver_CastAbilityMelee>},
      {"JobDriver_CastJump", &make<JobDriver_CastJump>},
      {"JobDriver_CastVerbOnce", &make<JobDriver_CastVerbOnce>},
      {"JobDriver_CastVerbOnceStatic", &make<JobDriver_CastVerbOnceStatic>},
      {"JobDriver_CastVerbOnceStaticReserve", &make<JobDriver_CastVerbOnceStaticReserve>},
      {"JobDriver_ExtinguishSelf", &make<JobDriver_ExtinguishSelf>},
      {"JobDriver_Flee", &make<JobDriver_Flee>},
      {"JobDriver_FleeAndCower", &make<JobDriver_FleeAndCower>},
      {"JobDriver_Goto", &make<JobDriver_Goto>},
      {"JobDriver_GotoMindControlled", &make<JobDriver_GotoMindControlled>},
      {"JobDriver_IdleWhileDespawned", &make<JobDriver_IdleWhileDespawned>},
      {"JobDriver_Ignite", &make<JobDriver_Ignite>},
      {"JobDriver_Ingest", &make<JobDriver_Ingest>},
      {"JobDriver_ManTurret", &make<JobDriver_ManTurret>},
      {"JobDriver_Equip", &make<JobDriver_Equip>},
      {"JobDriver_DropEquipment", &make<JobDriver_DropEquipment>},
      {"JobDriver_RemoveApparel", &make<JobDriver_RemoveApparel>},
      {"JobDriver_Wear", &make<JobDriver_Wear>},
      {"JobDriver_UseOutfitStand", &make<JobDriver_UseOutfitStand>},
      {"JobDriver_Vomit", &make<JobDriver_Vomit>},
      {"JobDriver_Wait", &make<JobDriver_Wait>},
      {"JobDriver_WaitDowned", &make<JobDriver_WaitDowned>},
      {"JobDriver_WaitMaintainPosture", &make<JobDriver_WaitMaintainPosture>},
      // Combat Extended's.
      {"JobDriver_WaitKnockdown", &make<JobDriver_WaitKnockdown>},
      {"JobDriver_HunkerDown", &make<JobDriver_HunkerDown>},
      {"JobDriver_LayDown", &make<JobDriver_LayDown>},
      {"JobDriver_Reload", &make_ce_reload},
      {"JobDriver_EquipFromInventory", &make<JobDriver_EquipFromInventory>},
      {"JobDriver_ReloadTurret", &make<JobDriver_ReloadTurret>},
      {"JobDriver_AttackOpportunistic", &make_mod_job<JobDriver_AttackOpportunistic>},
      {"JobDriver_TakeInventory", &make_mod_job<JobDriver_TakeInventory>},
      {"JobDriver_SetUpBipod", &make_mod_job<JobDriver_SetUpBipod>},
      // The field tend's (ai/tend.hpp), which Combat Extended's CompTend
      // starts too (TendSelf), and Combat Extended's Stabilize, whose JobDef
      // only the CE pack has.
      {"JobDriver_TendPatient", &make<JobDriver_TendPatient>},
      {"JobDriver_Stabilize", &make<JobDriver_Stabilize>},
  };
  return registry;
}

}  // namespace

std::shared_ptr<JobDriver> make_driver(World& world, AiContext& ctx, Pawn& pawn, const Job& job) {
  if (job.def == nullptr) throw std::invalid_argument("a job needs a JobDef");
  const auto& registry = driver_registry();
  const auto found = registry.find(job.def->driver_class);
  if (found == registry.end()) {
    throw std::invalid_argument("JobDef " + job.def->def_name + " has driver class " + job.def->driver_class +
                                ", which has no registered driver");
  }
  return found->second(world, ctx, pawn, job);
}

bool driver_class_registered(std::string_view driver_class) { return driver_registry().contains(driver_class); }

}  // namespace rwsim
