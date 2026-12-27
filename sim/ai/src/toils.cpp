#include "rwsim/ai/toils.hpp"

#include <algorithm>
#include <stdexcept>
#include <utility>

#include "think_internal.hpp"
#include "rwsim/ai/ai_context.hpp"
#include "rwsim/ai/cast_position.hpp"
#include "rwsim/ai/cell_finders.hpp"
#include "rwsim/ai/orders.hpp"
#include "rwsim/ai/job_tracker.hpp"
#include "rwsim/ai/pawn_util.hpp"
#include "rwsim/combat/combat.hpp"
#include "rwsim/combat/fire.hpp"
#include "rwsim/core/gen_hash.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/ingestion_defs.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/health/drugs.hpp"
#include "rwsim/world/forbiddable.hpp"
#include "rwsim/world/gen_adj.hpp"
#include "rwsim/world/gen_grid.hpp"
#include "rwsim/world/hostility.hpp"
#include "rwsim/world/invisibility.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/path_follower.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/region_grid.hpp"
#include "rwsim/world/thing_utility.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim::toils {

namespace {

std::unique_ptr<Toil> make(std::string name) { return std::make_unique<Toil>(std::move(name)); }

// Thing.IngestibleNow: not burning, and an ingestible def.
bool ingestible_now(const Thing& thing) { return !combat::is_burning(thing) && thing.def->ingestible.has_value(); }

// Toils_Ingest.TryFindChairOrSpot. In combat the region danger model returns
// Danger.None. Use the destination reservations already tracked for movement.
Cell find_chew_seat(World& world, const Pawn& actor, float radius) {
  if (radius <= 0.0f) return Cell::invalid();
  const Map& map = *actor.map;
  const bool player = of_player(world, actor);
  Cell seat = Cell::invalid();
  closest_thing_reachable(actor, ThingRequest::for_group(ThingRequestGroup::BuildingArtificial),
                          PathEndMode::OnCell, TraverseParms::for_pawn(world, actor), radius,
                          [&](const Thing& chair) {
    if (!chair.def->building || !chair.def->building->is_sittable ||
        (player && chair.faction != actor.faction) || thing_is_forbidden(world, chair, actor) ||
        combat::is_burning(chair) || hostile_to(world, chair, actor)) {
      return false;
    }
    for (const Cell c : gen_adj::occupied_rect(chair).cells()) {
      if (gen_grid::impassable(c, map) || cell_is_forbidden(world, c, actor) ||
          (chair.def->has_interaction_cell && c != interaction_cell(chair)) ||
          !map.pawn_destination_reservation_manager().can_reserve(c, actor)) {
        continue;
      }
      // BaseChairValidator requires a dining surface adjacent to the first free seat.
      if (!std::ranges::any_of(gen_adj::kCardinalDirections, [&](Cell offset) {
            const Cell adjacent = c + offset;
            if (!adjacent.in_bounds(map.size())) return false;
            const Building* table = gen_grid::get_edifice(adjacent, map);
            return table != nullptr && table->def->surface_type == SurfaceType::Eat;
          })) {
        return false;
      }
      seat = c;
      return true;
    }
    return false;
  });
  return seat;
}

}  // namespace

std::unique_ptr<Toil> goto_thing(JobDriver& driver, TargetIndex index, PathEndMode mode) {
  auto toil = make("GotoThing");
  toil->init_action = [&driver, index, mode] {
    Pawn& actor = driver.pawn();
    pather_start_path(driver.world(), actor, job_target(driver.job(), index), mode);
  };
  toil->default_complete_mode = ToilCompleteMode::PatherArrival;
  toil->add_end_condition(fail_on_despawned_or_null(driver, index));
  return toil;
}

std::unique_ptr<Toil> goto_cell(JobDriver& driver, TargetIndex index, PathEndMode mode) {
  auto toil = make("GotoCell");
  toil->init_action = [&driver, index, mode] {
    Pawn& actor = driver.pawn();
    const LocalTarget target = job_target(driver.job(), index);
    if (actor.position == target.cell_of()) {
      stop_path(driver.world(), actor);
      driver.ready_for_next_toil();
    } else {
      pather_start_path(driver.world(), actor, target, mode);
    }
  };
  toil->default_complete_mode = ToilCompleteMode::PatherArrival;
  return toil;
}

std::unique_ptr<Toil> goto_cell(JobDriver& driver, Cell cell, PathEndMode mode) {
  auto toil = make("GotoCell");
  toil->init_action = [&driver, cell, mode] {
    Pawn& actor = driver.pawn();
    if (actor.position == cell) {
      driver.ready_for_next_toil();
    } else {
      pather_start_path(driver.world(), actor, LocalTarget(cell), mode);
    }
  };
  toil->default_complete_mode = ToilCompleteMode::PatherArrival;
  return toil;
}

std::unique_ptr<Toil> stop_dead(JobDriver& driver) {
  auto toil = make("StopDead");
  toil->init_action = [&driver] { stop_path(driver.world(), driver.pawn()); };
  toil->default_complete_mode = ToilCompleteMode::Instant;
  return toil;
}

std::unique_ptr<Toil> wait(JobDriver& driver, int ticks) {
  auto toil = make("Wait");
  toil->init_action = [&driver] { stop_path(driver.world(), driver.pawn()); };
  toil->default_complete_mode = ToilCompleteMode::Delay;
  toil->default_duration = ticks;
  return toil;
}

std::unique_ptr<Toil> do_action(std::function<void()> action) {
  auto toil = make("Do");
  toil->init_action = std::move(action);
  return toil;
}

std::unique_ptr<Toil> do_atomic(std::function<void()> action) {
  auto toil = make("DoAtomic");
  toil->init_action = std::move(action);
  toil->atomic_with_previous = true;
  return toil;
}

std::unique_ptr<Toil> label() {
  auto toil = make("Label");
  toil->atomic_with_previous = true;
  toil->default_complete_mode = ToilCompleteMode::Instant;
  return toil;
}

std::unique_ptr<Toil> jump(JobDriver& driver, const Toil* target) {
  auto toil = make("Jump");
  toil->init_action = [&driver, target] { driver.jump_to_toil(target); };
  return toil;
}

std::unique_ptr<Toil> jump_if(JobDriver& driver, const Toil* target, std::function<bool()> condition) {
  auto toil = make("JumpIf");
  toil->init_action = [&driver, target, condition = std::move(condition)] {
    if (condition()) driver.jump_to_toil(target);
  };
  return toil;
}

std::unique_ptr<Toil> jump_if_target_despawned_or_null(JobDriver& driver, TargetIndex index, const Toil* target) {
  auto toil = make("JumpIfTargetDespawnedOrNull");
  toil->init_action = [&driver, index, target] {
    const Thing* thing = job_target(driver.job(), index).thing;
    if (thing == nullptr || !thing->spawned) driver.jump_to_toil(target);
  };
  return toil;
}

std::unique_ptr<Toil> jump_if_target_invalid(JobDriver& driver, TargetIndex index, const Toil* target) {
  auto toil = make("JumpIfTargetInvalid");
  toil->init_action = [&driver, index, target] {
    if (!job_target(driver.job(), index).is_valid()) driver.jump_to_toil(target);
  };
  return toil;
}

std::unique_ptr<Toil> jump_if_target_not_hittable(JobDriver& driver, TargetIndex index, const Toil* target) {
  auto toil = make("JumpIfTargetNotHittable");
  toil->init_action = [&driver, index, target] {
    World& world = driver.world();
    Pawn& actor = driver.pawn();
    const Job& job = driver.job();
    const LocalTarget local = job_target(job, index);
    if (!job.verb_to_use.is_valid() || !combat::verb_is_still_usable_by(world, actor, job.verb_to_use) ||
        !combat::can_hit_target(world, actor, job.verb_to_use, local)) {
      driver.jump_to_toil(target);
    }
  };
  return toil;
}

std::unique_ptr<Toil> jump_if_target_downed(JobDriver& driver, TargetIndex index, const Toil* target) {
  auto toil = make("JumpIfTargetDowned");
  toil->init_action = [&driver, index, target] {
    const Thing* thing = job_target(driver.job(), index).thing;
    const Pawn* pawn = thing != nullptr ? as_pawn(*thing) : nullptr;
    if (pawn != nullptr && pawn->downed()) driver.jump_to_toil(target);
  };
  return toil;
}

std::unique_ptr<Toil> jump_if_cannot_touch(JobDriver& driver, TargetIndex index, PathEndMode mode, const Toil* target) {
  auto toil = make("JumpIfCannotTouch");
  toil->init_action = [&driver, index, mode, target] {
    if (!pawn_can_reach_immediate(driver.pawn(), job_target(driver.job(), index), mode)) driver.jump_to_toil(target);
  };
  return toil;
}

std::unique_ptr<Toil> reserve_destination(JobDriver& driver, TargetIndex index) {
  auto toil = make("ReserveDestination");
  toil->init_action = [&driver, index] {
    Pawn& actor = driver.pawn();
    actor.map->pawn_destination_reservation_manager().reserve(actor, job_target(driver.job(), index).cell_of());
  };
  toil->default_complete_mode = ToilCompleteMode::Instant;
  toil->atomic_with_previous = true;
  return toil;
}

std::unique_ptr<Toil> release_destination(JobDriver& driver) {
  auto toil = make("ReleaseDestination");
  toil->init_action = [&driver] {
    Pawn& actor = driver.pawn();
    actor.map->pawn_destination_reservation_manager().release_all(actor);
  };
  toil->default_complete_mode = ToilCompleteMode::Instant;
  toil->atomic_with_previous = true;
  return toil;
}

std::unique_ptr<Toil> goto_cast_position(JobDriver& driver, TargetIndex target_index, TargetIndex cast_position) {
  auto toil = make("GotoCastPosition");
  toil->init_action = [&driver, target_index, cast_position] {
    World& world = driver.world();
    Pawn& actor = driver.pawn();
    Job& job = driver.job();
    Thing* thing = job_target(job, target_index).thing;
    if (thing == &actor || thing == nullptr) {
      stop_path(world, actor);
      driver.ready_for_next_toil();
      return;
    }
    const std::optional<combat::VerbInfo> info = combat::verb_info(world, actor, job.verb_to_use, LocalTarget::invalid());
    if (!info) throw std::logic_error(describe(actor) + " goes to cast a verb it lacks");
    CastPositionRequest request;
    request.caster = &actor;
    request.target = thing;
    request.verb = job.verb_to_use;
    request.max_range_from_target = mathf::max(info->verb_props_range, 1.42f);
    request.want_cover_from_target = false;
    if (cast_position != TargetIndex::None) request.preferred_cast_position = job_target(job, cast_position).cell_of();
    Cell dest;
    if (!try_find_cast_position(world, driver.context(), std::move(request), dest)) {
      end_current_job(world, driver.context(), actor, JobCondition::Incompletable);
      return;
    }
    pather_start_path(world, actor, LocalTarget(dest), PathEndMode::OnCell);
    actor.map->pawn_destination_reservation_manager().reserve(actor, dest);
  };
  toil->add_end_condition(fail_on_despawned_or_null(driver, target_index));
  toil->default_complete_mode = ToilCompleteMode::PatherArrival;
  return toil;
}

std::unique_ptr<Toil> carry_ingestible_to_chew_spot(JobDriver& driver, TargetIndex ingestible) {
  auto toil = make("CarryIngestibleToChewSpot");
  toil->init_action = [&driver, ingestible] {
    World& world = driver.world();
    Pawn& actor = driver.pawn();
    const Thing* thing = job_target(driver.job(), ingestible).thing;
    // RCellFinder.SpotToStandDuringJob hands the pawn's region to
    // CellFinder.RandomRegionNear, which throws ArgumentNullException for a
    // pawn in no region (one standing on a cell it cannot occupy, as after a
    // jump that landed on a rock raised under its destination);
    // JobDriver.TryActuallyStartNextToil catches it and starts the error
    // recover job.
    if (get_region(actor) == nullptr) {
      try_start_error_recover_job(world, driver.context(), actor);
      return;
    }
    Cell cell = find_chew_seat(world, actor, thing->def->ingestible->chair_search_radius);
    if (!cell.is_valid()) {
      cell = spot_to_chew_standing_near(world, driver.context(), actor, *thing, [&world, &actor](Cell c) {
        return !gen_grid::impassable(c, *actor.map) && !cell_is_forbidden(world, c, actor);
      });
    }
    if (!cell.is_valid()) {
      // The game warns once and walks to the pawn's own cell.
      pather_start_path(world, actor, LocalTarget(actor.position), PathEndMode::OnCell);
      return;
    }
    actor.map->pawn_destination_reservation_manager().reserve(actor, cell);
    pather_start_path(world, actor, LocalTarget(cell), PathEndMode::OnCell);
  };
  toil->default_complete_mode = ToilCompleteMode::PatherArrival;
  return toil;
}

std::unique_ptr<Toil> try_set_job_to_use_attack_verb(JobDriver& driver, TargetIndex index) {
  auto toil = make("TrySetJobToUseAttackVerb");
  toil->init_action = [&driver, index] {
    World& world = driver.world();
    Pawn& actor = driver.pawn();
    Job& job = driver.job();
    const std::optional<VerbRef> verb =
        combat::try_get_attack_verb(world, actor, job_target(job, index).thing, !is_colonist(world, actor));
    if (!verb) {
      end_current_job(world, driver.context(), actor, JobCondition::Incompletable);
    } else {
      job.verb_to_use = *verb;
    }
  };
  return toil;
}

const SkillDef* active_skill_for_toil(const JobDriver& driver) {
  const Pawn& actor = driver.pawn();
  if (!actor.ai.cur_job.has_value()) return nullptr;
  const VerbRef verb = actor.ai.cur_job->verb_to_use;
  if (!verb.is_valid() || (verb.source != VerbSource::Equipment && verb.source != VerbSource::Apparel)) return nullptr;
  const Thing* source = driver.world().find(verb.owner);
  if (source == nullptr) return nullptr;
  if (source->def->is_melee_weapon()) return &driver.world().pack().get<SkillDef>("Melee");
  if (source->def->is_ranged_weapon()) return &driver.world().pack().get<SkillDef>("Shooting");
  return nullptr;
}

std::unique_ptr<Toil> cast_verb(JobDriver& driver, TargetIndex target, TargetIndex destination,
                                bool can_hit_non_target_pawns) {
  auto toil = make("CastVerb");
  toil->init_action = [&driver, target, destination, can_hit_non_target_pawns] {
    World& world = driver.world();
    Job& job = driver.job();
    combat::CastOptions options;
    options.destination = destination != TargetIndex::None ? job_target(job, destination) : LocalTarget::invalid();
    options.can_hit_non_target_pawns = can_hit_non_target_pawns;
    options.prevent_friendly_fire = job.prevent_friendly_fire;
    combat::start_attack(world, driver.pawn(), job.verb_to_use, job_target(job, target), options);
  };
  toil->default_complete_mode = ToilCompleteMode::FinishedBusy;
  toil->active_skill = [&driver] { return active_skill_for_toil(driver); };
  return toil;
}

std::unique_ptr<Toil> follow_and_melee_attack(JobDriver& driver, TargetIndex target_index, TargetIndex stand_position,
                                              std::function<void()> hit_action) {
  auto toil = make("FollowAndMeleeAttack");
  toil->tick_interval_action = [&driver, target_index, stand_position, hit_action = std::move(hit_action)](int delta) {
    World& world = driver.world();
    Pawn& actor = driver.pawn();
    const Job& job = driver.job();
    const LocalTarget target = job_target(job, target_index);
    Thing* thing = target.thing;
    const Pawn* target_pawn = as_pawn(*thing);
    const bool check_reach = gen::is_hash_interval_tick(world.tick(), actor.id, 250, delta);
    if (!thing->spawned || (target_pawn != nullptr && is_psychologically_invisible(world, *target_pawn)) ||
        (check_reach && !pawn_can_reach(actor, target, PathEndMode::Touch, Danger::Deadly))) {
      driver.ready_for_next_toil();
      return;
    }
    LocalTarget destination = target;
    PathEndMode mode = PathEndMode::Touch;
    if (stand_position != TargetIndex::None) {
      const LocalTarget stand = job_target(job, stand_position);
      if (stand.is_valid()) {
        destination = stand;
        mode = PathEndMode::OnCell;
      }
    }
    if (destination != actor.pather.destination ||
        (!actor.pather.moving && !pawn_can_reach_immediate(actor, target, PathEndMode::Touch))) {
      if (job.ensure_reachable && !pawn_can_reach(actor, target, mode, Danger::Deadly)) {
        driver.ready_for_next_toil();
      } else {
        pather_start_path(world, actor, destination, mode);
      }
    } else if (pawn_can_reach_immediate(actor, target, PathEndMode::Touch)) {
      if (target_pawn != nullptr && target_pawn->downed() && !job.kill_incapped_target &&
          (!can_attack_while_crawling(*target_pawn) || threat_disabled(world, *target_pawn, nullptr))) {
        driver.ready_for_next_toil();
        return;
      }
      hit_action();
    }
  };
  toil->default_complete_mode = ToilCompleteMode::Never;
  toil->active_skill = [&driver] { return &driver.world().pack().get<SkillDef>("Melee"); };
  return toil;
}

std::unique_ptr<Toil> start_carry_thing(JobDriver& driver, TargetIndex index) {
  auto toil = make("StartCarryThing");
  toil->init_action = [&driver, index] {
    World& world = driver.world();
    Pawn& actor = driver.pawn();
    Job& job = driver.job();
    Thing* thing = job_target(job, index).thing;
    // Toils_Haul.ErrorCheckForCarry: the game logs a message for the first
    // two and an error for the count.
    if (thing == nullptr || !thing->spawned || thing->stack_count == 0) {
      end_current_job(world, driver.context(), actor, JobCondition::Incompletable);
      return;
    }
    if (job.count <= 0) job.count = 1;
    const int space = available_stack_space(world, actor, *thing->def);
    if (space <= 0) throw std::logic_error("StartCarryThing got availableStackSpace " + std::to_string(space));
    const int take = std::min({job.count, space, thing->stack_count});
    if (try_start_carry(world, actor, *thing, take) == 0) {
      end_current_job(world, driver.context(), actor, JobCondition::Incompletable);
      return;
    }
    // A part left on the map stays reserved by nobody: the sim has no
    // physical reservations to release.
    set_job_target(job, index, LocalTarget(actor.carried));
  };
  return toil;
}

std::unique_ptr<Toil> throw_colonist_attacking_mote() { return make("ThrowColonistAttackingMote"); }

std::unique_ptr<Toil> take_item_from_inventory_to_carrier(JobDriver& driver, TargetIndex index) {
  auto toil = make("TakeItemFromInventoryToCarrier");
  toil->init_action = [&driver, index] {
    Pawn& actor = driver.pawn();
    Job& job = driver.job();
    Thing* item = job_target(job, index).thing;
    const int count = std::min(item->stack_count, job.count);
    take_from_inventory_to_carrier(driver.world(), actor, *item, count);
    set_job_target(job, index, LocalTarget(actor.carried));
  };
  return toil;
}

std::unique_ptr<Toil> find_adjacent_eat_surface(JobDriver& driver, TargetIndex surface, TargetIndex) {
  auto toil = make("FindAdjacentEatSurface");
  toil->init_action = [&driver, surface] {
    Pawn& actor = driver.pawn();
    const Map& map = *actor.map;
    for (int i = 0; i < 4; ++i) {
      const Cell cell = actor.position + Rot4(i).facing_cell();
      // GenGrid.HasEatSurface: the first thing of the cell with a surface
      // type decides.
      SurfaceType type = SurfaceType::None;
      if (cell.in_bounds(map.size())) {
        for (const Thing* thing : gen_grid::get_thing_list(cell, map)) {
          if (thing->def->surface_type != SurfaceType::None) {
            type = thing->def->surface_type;
            break;
          }
        }
      }
      if (type != SurfaceType::Eat) continue;
      // rotateToFace and the food's rotation are drawing state.
      set_job_target(driver.job(), surface, LocalTarget(cell));
      break;
    }
  };
  toil->default_complete_mode = ToilCompleteMode::Instant;
  return toil;
}

std::unique_ptr<Toil> chew_ingestible(JobDriver& driver, float duration_multiplier, TargetIndex ingestible,
                                      TargetIndex) {
  auto toil = make("ChewIngestible");
  toil->init_action = [&driver, duration_multiplier, ingestible] {
    World& world = driver.world();
    Pawn& actor = driver.pawn();
    const Thing* thing = job_target(driver.job(), ingestible).thing;
    if (!ingestible_now(*thing)) {
      end_current_job(world, driver.context(), actor, JobCondition::Incompletable);
      return;
    }
    stop_path(world, actor);
    driver.state().ticks_left_this_toil =
        mathf::round_to_int(static_cast<float>(thing->def->ingestible->base_ingest_ticks) * duration_multiplier);
    // A spawned ingestible's physical interaction reservation is left out
    // with the physical reservations; combat pawns chew a carried drug.
  };
  // The tick interval action faces the food and gains comfort: drawing and
  // mood state.
  toil->default_complete_mode = ToilCompleteMode::Delay;
  toil->add_end_condition(fail_on_destroyed_or_null(driver, ingestible));
  return toil;
}

std::unique_ptr<Toil> finalize_ingest(JobDriver& driver, TargetIndex ingestible) {
  auto toil = make("FinalizeIngest");
  toil->init_action = [&driver, ingestible] {
    Pawn& actor = driver.pawn();
    Thing* thing = job_target(driver.job(), ingestible).thing;
    // The meal thoughts and nutrition are needs and mood, out of scope;
    // Thing.Ingested of a combat drug is health's.
    health::ingest_combat_drug(driver.world(), actor, *thing);
    // CompDrug.PostIngested's last mind state step for a combat drug.
    if (!actor.dead()) actor.ai.mind.last_take_combat_enhancing_drug_tick = driver.world().tick();
  };
  toil->default_complete_mode = ToilCompleteMode::Instant;
  return toil;
}

}  // namespace rwsim::toils
