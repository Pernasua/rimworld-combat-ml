// The fighting job givers: the JobGiver_AIFightEnemy family (AIFightEnemies,
// AIDefendPoint, AIDefendPawn with AIDefendSelf and AIDefendEscortee),
// ReactToCloseMeleeThreat, Berserk, ConfigurableHostilityResponse,
// TakeCombatEnhancingDrug, AIGotoNearestHostile and the trash givers
// (AITrashColonyClose, AITrashBuildingsDistant, TrashUtility).

#include <algorithm>
#include <map>
#include <memory>
#include <optional>
#include <string>

#include "rwsim/ai/abilities.hpp"
#include "rwsim/ai/ai_context.hpp"
#include "rwsim/ai/ce_reload.hpp"
#include "rwsim/ai/attack_target_finder.hpp"
#include "rwsim/ai/cast_position.hpp"
#include "rwsim/ai/cell_finders.hpp"
#include "rwsim/ai/job_tracker.hpp"
#include "rwsim/ai/lord.hpp"
#include "rwsim/ai/mind_state.hpp"
#include "rwsim/ai/pawn_util.hpp"
#include "rwsim/combat/ability.hpp"
#include "rwsim/combat/combat.hpp"
#include "rwsim/combat/fire.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/ability_defs.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/hediff_defs.hpp"
#include "rwsim/data/job_defs.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/data/verb_properties.hpp"
#include "rwsim/data/faction_defs.hpp"
#include "rwsim/sight/cover.hpp"
#include "rwsim/sight/gen_sight.hpp"
#include "rwsim/world/cell_finder.hpp"
#include "rwsim/world/door.hpp"
#include "rwsim/world/dormancy.hpp"
#include "rwsim/world/edifice_grid.hpp"
#include "rwsim/world/faction.hpp"
#include "rwsim/world/game_null_reference.hpp"
#include "rwsim/world/gen_grid.hpp"
#include "rwsim/world/gen_sight.hpp"
#include "rwsim/world/hostility.hpp"
#include "rwsim/world/invisibility.hpp"
#include "rwsim/world/lister_buildings.hpp"
#include "rwsim/world/lister_things.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/path_finder.hpp"
#include "rwsim/world/path_follower.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/region.hpp"
#include "rwsim/world/thing_class.hpp"
#include "rwsim/world/world.hpp"
#include "think_internal.hpp"

namespace rwsim {

namespace {

using Table = std::map<std::string, ThinkNodeFactory, std::less<>>;

void take_report_text(ThinkNodeFields& fields) {
  static_cast<void>(fields.string("reportStringOverride"));
  static_cast<void>(fields.string("crawlingReportStringOverride"));
}

// Pawn_PlayerSettings.UsesConfigurableHostilityResponse: a colonist with no
// host faction (colony subhumans are mutants, deferred).
bool uses_configurable_hostility_response(const World& world, const Pawn& pawn) {
  return is_colonist(world, pawn) && pawn.host_faction == kNoFaction;
}

// PawnUtility.PlayerForcedJobNowOrSoon: the current job's playerForced, else
// the first queued job's (a queued null job's raises the game's
// NullReferenceException).
bool player_forced_job_now_or_soon(const Pawn& pawn) {
  if (pawn.ai.cur_job.has_value()) return pawn.ai.cur_job->player_forced;
  if (pawn.ai.job_queue.empty()) return false;
  const QueuedJob& front = pawn.ai.job_queue.front();
  if (front.null_job()) throw GameNullReference("PawnUtility.PlayerForcedJobNowOrSoon, a queued null job");
  return front.job.player_forced;
}

std::optional<combat::VerbInfo> info_of(World& world, Pawn& pawn, VerbRef verb) {
  return combat::verb_info(world, pawn, verb, LocalTarget::invalid());
}

// VerbUtility.IsIncendiary_Ranged, whose projectile is VerbUtility.GetProjectile's
// (VerbInfo::projectile).
bool is_incendiary_ranged(const combat::VerbInfo& info) {
  if (info.properties->ai_beam_is_incendiary) return true;
  const ThingDef* projectile = info.projectile;
  return projectile != nullptr && projectile->projectile.has_value() && projectile->projectile->ai_is_incendiary;
}

// JobGiver_AIFightEnemy.PrimaryVerbIsIncendiary: the primary weapon's first
// verb whose properties are primary.
bool primary_verb_is_incendiary(World& world, Pawn& pawn) {
  const Thing* weapon = primary(pawn);
  if (weapon == nullptr) return false;
  for (const VerbRef ref : combat::available_verbs(world, pawn)) {
    if (ref.owner != weapon->id || ref.source != VerbSource::Equipment) continue;
    const std::optional<combat::VerbInfo> info = info_of(world, pawn, ref);
    if (info && info->properties->is_primary) return is_incendiary_ranged(*info);
  }
  return false;
}

// MentalStateUtility.IsHavingMentalBreak: in a mental state some
// MentalBreakDef starts.
bool is_having_mental_break(const World& world, const Pawn& pawn) {
  const MentalStateDef* def = pawn.mental_state_def();
  if (def == nullptr) return false;
  for (const MentalBreakDef& brk : world.pack().defs<MentalBreakDef>()) {
    if (brk.mental_state == def) return true;
  }
  return false;
}

// ---- JobGiver_AIFightEnemy ------------------------------------------------------

// RimWorld.JobGiver_AIFightEnemy. A pawn that is not a colonist tries its
// AI-castable abilities first (GetAbilityJob, ai/abilities.hpp).
class JobGiver_AIFightEnemy : public ThinkNode_JobGiver {
 public:
  float target_acquire_radius = 56.0f;
  float target_keep_radius = 65.0f;
  bool need_los_to_acquire_non_pawn_targets = false;
  bool chase_target = false;
  bool allow_turrets = false;
  bool ignore_non_combatants = false;
  bool humanlikes_only = false;

  void bind_fields(ThinkNodeFields& f) {
    take_report_text(f);
    target_acquire_radius = f.number("targetAcquireRadius", 56.0f);
    target_keep_radius = f.number("targetKeepRadius", 65.0f);
    need_los_to_acquire_non_pawn_targets = f.boolean("needLOSToAcquireNonPawnTargets", false);
    chase_target = f.boolean("chaseTarget", false);
    allow_turrets = f.boolean("allowTurrets", false);
    ignore_non_combatants = f.boolean("ignoreNonCombatants", false);
    humanlikes_only = f.boolean("humanlikesOnly", false);

  }

  std::optional<Job> try_give_job(World& world, AiContext& ctx, Pawn& pawn) const override {
    // LordJob_Ritual_Duel is outside a fight.
    if (is_colonist(world, pawn) && pawn.ai.hostility_response != HostilityResponseMode::Attack) return std::nullopt;
    update_enemy_target(world, ctx, pawn);
    Thing* enemy = pawn.ai.mind.enemy_target;
    if (enemy == nullptr) return std::nullopt;
    if (const Pawn* enemy_pawn = as_pawn(*enemy); enemy_pawn != nullptr && is_psychologically_invisible(world, *enemy_pawn)) {
      return std::nullopt;
    }
    const bool colony_mutant = is_subhuman(pawn) && world.player_faction() != nullptr &&
                               pawn.faction == world.player_faction()->id;
    const bool allow_manual_cast = !is_colonist(world, pawn) && !colony_mutant && !is_shambler(pawn);
    if (allow_manual_cast) {
      if (std::optional<Job> ability = get_ability_job(world, ctx, pawn, *enemy)) return ability;
    }
    if (ability_only()) return shooting_position_job(world, ctx, pawn, {30, 30});
    const std::optional<VerbRef> verb = combat::try_get_attack_verb(world, pawn, enemy, allow_manual_cast, allow_turrets);
    if (!verb) return std::nullopt;
    const std::optional<combat::VerbInfo> info = info_of(world, pawn, *verb);
    if (info->properties->is_melee_attack()) return melee_attack_job(world, ctx, pawn, *enemy);
    const Map& map = *pawn.map;
    const bool in_cover = calculate_overall_block_chance(LocalTarget(&pawn), enemy->position, map) > 0.01f;
    const bool can_stand = gen_grid::walkable_by(pawn.position, map, &pawn) &&
                           map.pawn_destination_reservation_manager().can_reserve(pawn.position, pawn, pawn.drafted);
    const bool can_hit = combat::can_hit_target(world, pawn, *verb, LocalTarget(enemy));
    const bool close = (pawn.position - enemy->position).length_horizontal_squared() < 25;
    if ((in_cover && can_stand && can_hit) || (close && can_hit)) {
      stop_path(world, pawn);
      return make_job(ctx, job_def(world, "Wait_Combat"), LocalTarget::invalid(),
                      kExpiryShooterSucceeded.random_in_range(pawn_rand(world, pawn)), true);
    }
    return shooting_position_job(world, ctx, pawn, kExpiryShooterSucceeded);
  }

  std::optional<Job> shooting_position_job(World& world, AiContext& ctx, Pawn& pawn, IntRange expiry) const {
    Cell dest;
    if (!try_find_shooting_position(world, ctx, pawn, dest)) return std::nullopt;
    if (dest == pawn.position) {
      stop_path(world, pawn);
      return make_job(ctx, job_def(world, "Wait_Combat"), LocalTarget::invalid(),
                      expiry.random_in_range(pawn_rand(world, pawn)), true);
    }
    Job job = make_job(ctx, job_def(world, "Goto"), LocalTarget(dest));
    job.expiry_interval = expiry.random_in_range(pawn_rand(world, pawn));
    job.check_override_on_expire = true;
    return job;
  }

  // JobGiver_AIFightEnemy.ExpiryInterval_ShooterSucceeded, ExpiryInterval_Melee
  // and TicksSinceEngageToLoseTarget.
  static constexpr IntRange kExpiryShooterSucceeded{450, 550};
  static constexpr IntRange kExpiryMelee{360, 480};
  static constexpr int kTicksSinceEngageToLoseTarget = 400;

 protected:
  virtual bool ability_only() const { return false; }
  virtual bool can_target(World&, Pawn&, const Thing&) const { return true; }
  virtual bool try_find_shooting_position(World& world, AiContext& ctx, Pawn& pawn, Cell& dest) const = 0;
  virtual float get_flag_radius(World&, Pawn&) const { return 999999.0f; }
  virtual Cell get_flag_position(World&, Pawn&) const { return Cell::invalid(); }

  // JobGiver_AIFightEnemy.ExtraTargetValidator (colony mechs are deferred).
  bool extra_target_validator(const Thing& target) const {
    if (humanlikes_only) {
      if (const Pawn* other = as_pawn(target); other != nullptr && !humanlike(*other)) return false;
    }
    return true;
  }

  // JobGiver_AIFightEnemy.FindAttackTarget.
  virtual Thing* find_attack_target(World& world, AiContext& ctx, Pawn& pawn) const {
    AttackTargetSearch search;
    search.flags = TargetScanFlags::NeedLOSToPawns | TargetScanFlags::NeedReachableIfCantHitFromMyPos |
                   TargetScanFlags::NeedThreat | TargetScanFlags::NeedAutoTargetable;
    if (need_los_to_acquire_non_pawn_targets) search.flags = search.flags | TargetScanFlags::NeedLOSToNonPawns;
    if (primary_verb_is_incendiary(world, pawn)) search.flags = search.flags | TargetScanFlags::NeedNonBurning;
    if (ignore_non_combatants) search.flags = search.flags | TargetScanFlags::IgnoreNonCombatants;
    search.only_ranged = ability_only();
    search.validator = [&](const Thing& t) {
      return extra_target_validator(t) && can_target(world, pawn, t);
    };
    search.max_dist = target_acquire_radius;
    search.locus = get_flag_position(world, pawn);
    search.max_travel_radius_from_locus = get_flag_radius(world, pawn);
    return best_attack_target(world, pawn, search);
  }

  // JobGiver_AIFightEnemy.MeleeAttackJob.
  virtual Job melee_attack_job(World& world, AiContext& ctx, Pawn& pawn, Thing& enemy) const {
    Job job = make_job(ctx, job_def(world, "AttackMelee"), LocalTarget(&enemy));
    job.expiry_interval = kExpiryMelee.random_in_range(pawn_rand(world, pawn));
    job.check_override_on_expire = true;
    job.expire_requires_enemies_nearby = true;
    return job;
  }

  // JobGiver_AIFightEnemy.UpdateEnemyTarget.
  virtual void update_enemy_target(World& world, AiContext& ctx, Pawn& pawn) const {
    Thing* thing = pawn.ai.mind.enemy_target;
    if (thing != nullptr && should_lose_target(world, pawn)) thing = nullptr;
    if (thing == nullptr) {
      thing = find_attack_target_if_possible(world, ctx, pawn);
      if (thing != nullptr) {
        mind_notify_engaged_target(world, pawn);
        lord_notify_pawn_acquired_target(world, ctx, pawn, *thing);
      }
    } else {
      Thing* found = find_attack_target_if_possible(world, ctx, pawn);
      if (found == nullptr && !chase_target) {
        thing = nullptr;
      } else if (found != nullptr && found != thing) {
        mind_notify_engaged_target(world, pawn);
        thing = found;
      }
    }
    pawn.ai.mind.enemy_target = thing;
    // TickManager.slower.SignalForceNormalSpeed is the player's clock.
  }

  // JobGiver_AIFightEnemy.FindAttackTargetIfPossible.
  Thing* find_attack_target_if_possible(World& world, AiContext& ctx, Pawn& pawn) const {
    if (!combat::try_get_attack_verb(world, pawn, nullptr, !is_colonist(world, pawn))) return nullptr;
    return find_attack_target(world, ctx, pawn);
  }

  // JobGiver_AIFightEnemy.ShouldLoseTarget.
  bool should_lose_target(World& world, Pawn& pawn) const {
    Thing& enemy = *pawn.ai.mind.enemy_target;
    if (enemy.destroyed || world.tick() - pawn.ai.mind.last_engage_target_tick > kTicksSinceEngageToLoseTarget ||
        !pawn_can_reach(pawn, LocalTarget(&enemy), PathEndMode::Touch, Danger::Deadly) ||
        static_cast<float>((pawn.position - enemy.position).length_horizontal_squared()) >
            target_keep_radius * target_keep_radius) {
      return true;
    }
    return (is_attack_target(enemy) && threat_disabled(world, enemy, &pawn)) || !can_target(world, pawn, enemy);
  }
};

// JobGiver_AIAbilityFight uses the configured ability's range, even when the pawn's
// normal attack is melee. A gorehulk keeps its position between spine shots.
class JobGiver_AIAbilityFight final : public JobGiver_AIFightEnemy {
 public:
  const AbilityDef* ability = nullptr;
  bool skip_if_cant_target_now = true;

  std::optional<Job> try_give_job(World& world, AiContext& ctx, Pawn& pawn) const override {
    const auto* state = combat::get_ability(pawn, *ability);
    if (state == nullptr || (skip_if_cant_target_now && combat::on_cooldown(*state))) return std::nullopt;
    return JobGiver_AIFightEnemy::try_give_job(world, ctx, pawn);
  }

 protected:
  bool ability_only() const override { return true; }

  bool can_target(World& world, Pawn& pawn, const Thing& target) const override {
    Thing* candidate = world.find(target.id);
    if (!candidate) return false;
    const auto& state = *combat::get_ability(pawn, *ability);
    return combat::can_target_with_ability(world, pawn, state, LocalTarget(candidate), skip_if_cant_target_now);
  }

  bool try_find_shooting_position(World& world, AiContext& ctx, Pawn& pawn, Cell& dest) const override {
    const auto& state = *combat::get_ability(pawn, *ability);
    const VerbRef verb = combat::ability_verb_ref(pawn, state);
    CastPositionRequest request;
    request.caster = &pawn;
    request.target = pawn.ai.mind.enemy_target;
    request.verb = verb;
    request.max_range_from_target = info_of(world, pawn, verb)->effective_range;
    request.want_cover_from_target = false;
    request.preferred_cast_position = pawn.position;
    return try_find_cast_position(world, ctx, std::move(request), dest);
  }
};

// MetalhorrorUtility.FindTarget and MutantUtility.FindShamblerTarget both require a reachable threat.
class EntityMeleeFight : public JobGiver_AIFightEnemy {
 protected:
  Thing* find_attack_target(World& world, AiContext&, Pawn& pawn) const override {
    AttackTargetSearch search;
    search.flags = TargetScanFlags::NeedLOSToPawns | TargetScanFlags::NeedReachable | TargetScanFlags::NeedThreat |
                   TargetScanFlags::NeedAutoTargetable;
    search.max_dist = is_shambler(pawn) ? 20.0f : 29.9f;
    search.can_bash_doors = is_shambler(pawn);
    search.can_bash_fences = is_shambler(pawn);
    return best_attack_target(world, pawn, search);
  }

  bool try_find_shooting_position(World&, AiContext&, Pawn&, Cell&) const override { return false; }
};

class JobGiver_ShamblerFight final : public EntityMeleeFight {
 protected:
  void update_enemy_target(World& world, AiContext& ctx, Pawn& pawn) const override {
    auto& mind = pawn.ai.mind;
    Thing* current = mind.enemy_target;
    Thing* closer = find_attack_target_if_possible(world, ctx, pawn);
    if (current == nullptr || current->destroyed || !current->spawned || threat_disabled(world, *current, &pawn) ||
        (closer != nullptr && pawn.position.distance_to(closer->position) < pawn.position.distance_to(current->position) / 2.0f)) {
      mind.enemy_target = closer;
      if (closer != nullptr) mind_notify_engaged_target(world, pawn);
    }
  }

  Job melee_attack_job(World& world, AiContext& ctx, Pawn& pawn, Thing& enemy) const override {
    if (world.player_faction() != nullptr && pawn.faction == world.player_faction()->id) {
      return JobGiver_AIFightEnemy::melee_attack_job(world, ctx, pawn, enemy);
    }
    const auto parms = TraverseParms::for_mode(TraverseMode::PassAllDestroyablePlayerOwnedThings);
    const auto path = find_path_now(*pawn.map, pawn.position, LocalTarget(enemy.position), PathEndMode::OnCell, parms);
    const int expiry = pawn_rand(world, pawn).range_inclusive(240, 540);
    if (!path) return make_job(ctx, job_def(world, "Wait"), expiry);
    Thing* blocker = first_blocking_building(*pawn.map, *path, pawn);
    Job job = make_job(ctx, job_def(world, "AttackMelee"), LocalTarget(blocker != nullptr ? blocker : &enemy));
    job.expiry_interval = expiry;
    job.check_override_on_expire = true;
    job.expire_requires_enemies_nearby = true;
    return job;
  }
};

class JobGiver_SightstealerAttack final : public ThinkNode_JobGiver {
 public:
  int target_acquire_radius = -1;

  std::optional<Job> try_give_job(World& world, AiContext& ctx, Pawn& pawn) const override {
    AttackTargetSearch search;
    search.flags = TargetScanFlags::NeedThreat | TargetScanFlags::NeedAutoTargetable;
    search.validator = [](const Thing& thing) {
      const Pawn* other = as_pawn(thing);
      return other != nullptr && race_props(*other).intelligence >= Intelligence::ToolUser;
    };
    if (target_acquire_radius > 0) search.max_dist = static_cast<float>(target_acquire_radius);
    Thing* target = best_attack_target(world, pawn, search);
    if (target == nullptr) return std::nullopt;
    Job job = make_job(ctx, job_def(world, "AttackMelee"), LocalTarget(target));
    job.max_num_melee_attacks = 1;
    job.expiry_interval = pawn_rand(world, pawn).range(420, 900);
    job.attack_door_if_target_lost = true;
    return job;
  }
};

// RimWorld.JobGiver_AIFightEnemies: a cast position within the verb's
// effective range, wanting cover beyond range 5.
class JobGiver_AIFightEnemies final : public JobGiver_AIFightEnemy {
 protected:
  bool try_find_shooting_position(World& world, AiContext& ctx, Pawn& pawn, Cell& dest) const override {
    Thing* enemy = pawn.ai.mind.enemy_target;
    const std::optional<VerbRef> verb = combat::try_get_attack_verb(world, pawn, enemy, !is_colonist(world, pawn));
    if (!verb) {
      dest = Cell::invalid();
      return false;
    }
    const float range = info_of(world, pawn, *verb)->effective_range;
    CastPositionRequest request;
    request.caster = &pawn;
    request.target = enemy;
    request.verb = *verb;
    request.max_range_from_target = range;
    request.want_cover_from_target = range > 5.0f;
    return try_find_cast_position(world, ctx, std::move(request), dest);
  }
};

// RimWorld.JobGiver_AIDefendPoint: a cast position within the duty radius of
// the duty's focus, wanting cover beyond range 7.
class JobGiver_AIDefendPoint final : public JobGiver_AIFightEnemy {
 protected:
  bool try_find_shooting_position(World& world, AiContext& ctx, Pawn& pawn, Cell& dest) const override {
    Thing* enemy = pawn.ai.mind.enemy_target;
    const std::optional<VerbRef> verb = combat::try_get_attack_verb(world, pawn, enemy, !is_colonist(world, pawn));
    if (!verb) {
      dest = Cell::invalid();
      return false;
    }
    const Duty& duty = *pawn.ai.mind.duty;
    CastPositionRequest request;
    request.caster = &pawn;
    request.target = enemy;
    request.verb = *verb;
    request.max_range_from_target = 9999.0f;
    request.locus = duty.focus.cell_of();
    request.max_range_from_locus = duty.radius;
    request.want_cover_from_target = info_of(world, pawn, *verb)->effective_range > 7.0f;
    return try_find_cast_position(world, ctx, std::move(request), dest);
  }
};

// RimWorld.JobGiver_AIDefendPawn: defend a pawn, keeping within the flag
// radius of it (50 regions).
class JobGiver_AIDefendPawn : public JobGiver_AIFightEnemy {
 public:
  bool attack_melee_threat_even_if_not_hostile = false;

  std::optional<Job> try_give_job(World& world, AiContext& ctx, Pawn& pawn) const override {
    Pawn* defendee = get_defendee(pawn);
    // The game logs an error for a null defendee.
    if (defendee == nullptr) throw std::logic_error(class_name + " has no defendee for " + describe(pawn));
    // A carried defendee (Pawn.CarriedBy) is outside a fight: no pawn carries one.
    if (!defendee->spawned || !pawn_can_reach(pawn, LocalTarget(defendee), PathEndMode::OnCell, Danger::Deadly)) {
      return std::nullopt;
    }
    return JobGiver_AIFightEnemy::try_give_job(world, ctx, pawn);
  }

 protected:
  virtual Pawn* get_defendee(Pawn& pawn) const = 0;

  Cell get_flag_position(World&, Pawn& pawn) const override {
    const Pawn* defendee = get_defendee(pawn);
    return defendee->spawned ? defendee->position_held() : Cell::invalid();
  }

  Thing* find_attack_target(World& world, AiContext& ctx, Pawn& pawn) const override {
    if (attack_melee_threat_even_if_not_hostile) {
      Pawn* defendee = get_defendee(pawn);
      Pawn* threat = defendee->ai.mind.melee_threat;
      if (defendee->spawned && !defendee->in_mental_state() && threat != nullptr && threat != &pawn &&
          combat::melee_threat_still_threat(world, *defendee) &&
          pawn_can_reach(pawn, LocalTarget(threat), PathEndMode::Touch, Danger::Deadly)) {
        return threat;
      }
    }
    return JobGiver_AIFightEnemy::find_attack_target(world, ctx, pawn);
  }

  bool try_find_shooting_position(World& world, AiContext& ctx, Pawn& pawn, Cell& dest) const override {
    const std::optional<VerbRef> verb = combat::try_get_attack_verb(world, pawn, nullptr, !is_colonist(world, pawn));
    if (!verb) {
      dest = Cell::invalid();
      return false;
    }
    CastPositionRequest request;
    request.caster = &pawn;
    request.target = pawn.ai.mind.enemy_target;
    request.verb = *verb;
    request.max_range_from_target = 9999.0f;
    request.locus = get_defendee(pawn)->position_held();
    request.max_range_from_locus = get_flag_radius(world, pawn);
    request.want_cover_from_target = info_of(world, pawn, *verb)->effective_range > 7.0f;
    request.max_regions = 50;
    return try_find_cast_position(world, ctx, std::move(request), dest);
  }
};

// RimWorld.JobGiver_AIDefendSelf: the pawn defends itself within its duty radius.
class JobGiver_AIDefendSelf final : public JobGiver_AIDefendPawn {
 protected:
  Pawn* get_defendee(Pawn& pawn) const override { return &pawn; }
  float get_flag_radius(World&, Pawn& pawn) const override { return pawn.ai.mind.duty->radius; }
};

// RimWorld.JobGiver_AIDefendEscortee: the duty's focus pawn within the duty radius.
class JobGiver_AIDefendEscortee final : public JobGiver_AIDefendPawn {
 protected:
  Pawn* get_defendee(Pawn& pawn) const override {
    Thing* focus = pawn.ai.mind.duty->focus.thing;
    return focus == nullptr ? nullptr : as_pawn(*focus);
  }
  float get_flag_radius(World&, Pawn& pawn) const override { return pawn.ai.mind.duty->radius; }
};

// ---- Melee threat, berserk and hostility response --------------------------------------

// RimWorld.JobGiver_ReactToCloseMeleeThreat: one melee blow back at the pawn
// that struck in melee, expiring after 200 ticks. Hunting, duels, hate
// chants, awoken corpses and dormant CompActivity are outside a fight.
class JobGiver_ReactToCloseMeleeThreat final : public ThinkNode_JobGiver {
 public:
  float max_distance = -1.0f;

  std::optional<Job> try_give_job(World& world, AiContext& ctx, Pawn& pawn) const override {
    Pawn* threat = pawn.ai.mind.melee_threat;
    if (threat == nullptr) return std::nullopt;
    if (max_distance > 0.0f && pawn.position.distance_to(threat->position) > max_distance) return std::nullopt;
    if (is_psychologically_invisible(world, *threat)) return std::nullopt;
    if (is_having_mental_break(world, pawn)) return std::nullopt;
    if (player_forced_job_now_or_soon(pawn)) return std::nullopt;
    if (uses_configurable_hostility_response(world, pawn) &&
        pawn.ai.hostility_response != HostilityResponseMode::Attack) {
      return std::nullopt;
    }
    if (!combat::melee_threat_still_threat(world, pawn)) {
      pawn.ai.mind.melee_threat = nullptr;
      return std::nullopt;
    }
    if (work_tag_is_disabled(pawn, WorkTags::Violent)) return std::nullopt;
    Job job = make_job(ctx, job_def(world, "AttackMelee"), LocalTarget(threat));
    job.max_num_melee_attacks = 1;
    job.expiry_interval = 200;
    job.reacting_to_melee_threat = true;
    return job;
  }
};

// RimWorld.JobGiver_Berserk: half the time a 90 tick Wait_Combat without the
// ranged weapon, otherwise one blow at the best reachable standing pawn within
// maxAttackDistance (BestAttackTarget's melee branch, the berserker being in
// an aggro mental state), bashing doors on the way.
class JobGiver_Berserk final : public ThinkNode_JobGiver {
 public:
  float max_attack_distance = 40.0f;

  std::optional<Job> try_give_job(World& world, AiContext& ctx, Pawn& pawn) const override {
    if (pawn_rand(world, pawn).value() < 0.5f) {
      Job job = make_job(ctx, job_def(world, "Wait_Combat"));
      job.expiry_interval = 90;
      job.can_use_ranged_weapon = false;
      return job;
    }
    if (!combat::try_get_attack_verb(world, pawn, nullptr)) return std::nullopt;
    AttackTargetSearch search;
    search.flags = TargetScanFlags::NeedReachable;
    // JobGiver_Berserk.IsGoodTarget.
    search.validator = [&world](const Thing& thing) {
      const Pawn* other = as_pawn(thing);
      return other != nullptr && other->spawned && !other->downed() && !is_psychologically_invisible(world, *other);
    };
    search.max_dist = max_attack_distance;
    search.can_bash_doors = true;
    Thing* target = best_attack_target(world, pawn, search);
    if (target == nullptr) return std::nullopt;
    Job job = make_job(ctx, job_def(world, "AttackMelee"), LocalTarget(target));
    job.max_num_melee_attacks = 1;
    job.expiry_interval = pawn_rand(world, pawn).range(420, 900);
    job.can_bash_doors = true;
    return job;
  }
};

// RimWorld.JobGiver_Manhunter: melee-attacks the nearest reachable tool-user
// pawn (without bashing doors), else the nearest reachable turret within 70
// cells, else wanders outside the first closed door blocking a path to the
// target (ConceptDefOf.AnimalsDontAttackDoors; JobDriver_AttackMelee still
// bashes via attack_door_if_target_lost if a chased pawn ducks through a door).
class JobGiver_Manhunter final : public ThinkNode_JobGiver {
 public:
  bool can_bash_doors = true;

  std::optional<Job> try_give_job(World& world, AiContext& ctx, Pawn& pawn) const override {
    if (!combat::try_get_attack_verb(world, pawn, nullptr)) return std::nullopt;
    const bool fenced = fence_blocked(pawn);
    Thing* pawn_target = find_pawn_target(world, pawn, fenced);
    if (pawn_target != nullptr &&
        pawn_can_reach(pawn, LocalTarget(pawn_target), PathEndMode::Touch, Danger::Deadly, false, fenced)) {
      return melee_attack_job(world, ctx, pawn, pawn_target, fenced, can_bash_doors);
    }
    if (Thing* turret = find_turret_target(world, pawn, fenced)) {
      return melee_attack_job(world, ctx, pawn, turret, fenced, can_bash_doors);
    }
    if (pawn_target != nullptr && pawn.map != nullptr) {
      const Map& map = *pawn.map;
      const TraverseMode mode = can_bash_doors ? TraverseMode::PassDoors : TraverseMode::NoPassClosedDoors;
      const TraverseParms path_parms = TraverseParms::for_pawn(world, pawn, Danger::Deadly, mode);
      const std::optional<PawnPath> path =
          find_path_now(map, pawn.position, LocalTarget(pawn_target->position), PathEndMode::OnCell, path_parms);
      if (!path.has_value()) return std::nullopt;
      Cell outside;
      if (!try_find_last_cell_before_blocking_door(world, map, *path, pawn, outside)) {
        const Building* target_edifice = map.edifice_grid()[pawn_target->position];
        if (target_edifice == nullptr || !target_edifice->door.has_value() || path->nodes.size() < 2) {
          return std::nullopt;
        }
        outside = path->nodes[1];
      }
      if (Region* reg = region_at(outside, map); reg != nullptr) {
        Rand& rand = pawn_rand(world, pawn);
        const TraverseParms wander_parms = TraverseParms::for_pawn(world, pawn);
        const Cell dest = cell_finder::random_region_near(*reg, 9, wander_parms, rand).random_cell(rand);
        if (dest == pawn.position) {
          Job wait = make_job(ctx, job_def(world, "Wait"));
          wait.expiry_interval = 30;
          return wait;
        }
        return make_job(ctx, job_def(world, "Goto"), LocalTarget(dest));
      }
      Job wait = make_job(ctx, job_def(world, "Wait"));
      wait.expiry_interval = 30;
      return wait;
    }
    return std::nullopt;
  }

 private:
  // Verse.AI.PawnPathUtility.TryFindLastCellBeforeBlockingDoor.
  static bool try_find_last_cell_before_blocking_door(const World& world, const Map& map, const PawnPath& path,
                                                      const Pawn& pawn, Cell& result) {
    if (path.nodes.size() <= 1) {
      if (!path.nodes.empty()) result = path.nodes[0];
      return false;
    }
    for (int i = static_cast<int>(path.nodes.size()) - 2; i >= 1; --i) {
      const Building* edifice = map.edifice_grid()[path.nodes[static_cast<std::size_t>(i)]];
      if (edifice != nullptr && edifice->door.has_value() && !can_physically_pass(world, *edifice, pawn)) {
        result = path.nodes[static_cast<std::size_t>(i + 1)];
        return true;
      }
    }
    result = path.nodes[0];
    return false;
  }
  static Job melee_attack_job(World& world, AiContext& ctx, Pawn& pawn, Thing* target, bool can_bash_fences,
                              bool bash_doors) {
    Job job = make_job(ctx, job_def(world, "AttackMelee"), LocalTarget(target));
    job.max_num_melee_attacks = 1;
    job.expiry_interval = pawn_rand(world, pawn).range(420, 900);
    job.attack_door_if_target_lost = bash_doors;
    job.can_bash_fences = can_bash_fences;
    return job;
  }

  Thing* find_pawn_target(World& world, Pawn& pawn, bool can_bash_fences) const {
    AttackTargetSearch search;
    search.flags = TargetScanFlags::NeedThreat | TargetScanFlags::NeedAutoTargetable;
    search.validator = [](const Thing& thing) {
      const Pawn* other = as_pawn(thing);
      return other != nullptr && other->spawned && !other->downed() &&
             static_cast<int>(race_props(*other).intelligence) >= static_cast<int>(Intelligence::ToolUser);
    };
    search.max_dist = 9999.0f;
    search.can_bash_doors = can_bash_doors;
    search.can_bash_fences = can_bash_fences;
    return best_attack_target(world, pawn, search);
  }

  static Thing* find_turret_target(World& world, Pawn& pawn, bool can_bash_fences) {
    AttackTargetSearch search;
    search.flags = TargetScanFlags::NeedLOSToAll | TargetScanFlags::NeedReachable | TargetScanFlags::NeedThreat |
                   TargetScanFlags::NeedAutoTargetable;
    search.validator = [](const Thing& thing) { return as_building(thing) != nullptr; };
    search.max_dist = 70.0f;
    search.can_bash_doors = false;
    search.can_bash_fences = can_bash_fences;
    return best_attack_target(world, pawn, search);
  }
};

// RimWorld.JobGiver_ConfigurableHostilityResponse for an undrafted colonist:
// Attack fights back within reach (melee, or two shots from where it stands),
// Flee runs from threats within 8 cells to the best flee destination and
// cowers.
class JobGiver_ConfigurableHostilityResponse final : public ThinkNode_JobGiver {
 public:
  std::optional<Job> try_give_job(World& world, AiContext& ctx, Pawn& pawn) const override {
    if (!uses_configurable_hostility_response(world, pawn)) return std::nullopt;
    if (player_forced_job_now_or_soon(pawn)) return std::nullopt;
    if (pawn.downed()) return std::nullopt;
    // LordJob_PsychicRitual is outside a fight.
    switch (pawn.ai.hostility_response) {
      case HostilityResponseMode::Ignore:
        return std::nullopt;
      case HostilityResponseMode::Attack: {
        std::optional<Job> job = attack_nearby_enemy_job(world, ctx, pawn);
        if (world.ruleset() == Ruleset::CombatExtended) ce_attack_nearby_enemy_job_postfix(world, ctx, pawn, job);
        return job;
      }
      case HostilityResponseMode::Flee:
        return flee_job(world, ctx, pawn);
    }
    return std::nullopt;
  }

 private:
  static std::optional<Job> attack_nearby_enemy_job(World& world, AiContext& ctx, Pawn& pawn) {
    if (work_tag_is_disabled(pawn, WorkTags::Violent)) return std::nullopt;
    const std::optional<VerbRef> current = combat::current_effective_verb(world, pawn);
    if (!current) throw std::logic_error(describe(pawn) + " responds to hostility with no verb");
    const std::optional<combat::VerbInfo> info = info_of(world, pawn, *current);
    const bool melee = info->properties->is_melee_attack();
    float max_dist = 8.0f;
    if (!melee) max_dist = mathf::clamp(info->effective_range * 0.66f, 2.0f, 20.0f);
    AttackTargetSearch search;
    search.flags = TargetScanFlags::NeedLOSToAll | TargetScanFlags::NeedReachableIfCantHitFromMyPos |
                   TargetScanFlags::NeedThreat | TargetScanFlags::NeedAutoTargetable;
    search.max_dist = max_dist;
    Thing* target = best_attack_target(world, pawn, search);
    if (target == nullptr) return std::nullopt;
    if (melee || pawn_can_reach_immediate(pawn, LocalTarget(target), PathEndMode::Touch)) {
      return make_job(ctx, job_def(world, "AttackMelee"), LocalTarget(target));
    }
    const std::optional<VerbRef> verb = combat::try_get_attack_verb(world, pawn, target, !is_colonist(world, pawn));
    if (!verb || combat::apparel_prevents_shooting(world, pawn, *verb)) return std::nullopt;
    Job job = make_job(ctx, job_def(world, "AttackStatic"), LocalTarget(target));
    job.max_num_static_attacks = 2;
    job.expiry_interval = 2000;
    job.end_if_cant_shoot_target_from_cur_pos = true;
    return job;
  }

  static std::optional<Job> flee_job(World& world, AiContext& ctx, Pawn& pawn) {
    if (!should_start_fleeing(world, pawn)) return std::nullopt;
    Cell dest;
    if (const JobDef* job = cur_job_def(pawn); job != nullptr && job->def_name == "FleeAndCower") {
      dest = pawn.ai.cur_job->target_a.cell_of();
    } else {
      std::vector<Thing*> threats;
      const Map& map = *pawn.map;
      for (Thing* thing : map.attack_targets_cache().get_potential_targets_for(pawn)) {
        if (should_flee_from(world, *thing, pawn, false, false)) threats.push_back(thing);
      }
      for (Thing* thing : map.lister_things().things_in_group(ThingRequestGroup::AlwaysFlee)) {
        if (should_flee_from(world, *thing, pawn, false, false)) threats.push_back(thing);
      }
      if (threats.empty()) {
        // The game logs an error, then looks for the threats region by region
        // (the attack targets cache missed one), which only its own cache
        // inconsistency can need; the sim throws.
        throw std::logic_error(describe(pawn) + " decided to flee but there is not any threat around");
      }
      dest = get_flee_dest(world, pawn, threats);
    }
    return make_job(ctx, job_def(world, "FleeAndCower"), LocalTarget(dest));
  }
};

// RimWorld.JobGiver_TakeCombatEnhancingDrug: a humanlike that is not a
// teetotaler takes the first combat drug of its inventory, at most every
// 20000 ticks; with onlyIfInDanger, once clamp(n / 2, 1, 4) of its lord's n
// pawns (or the pawn itself without a lord) were harmed within 2500 ticks.
class JobGiver_TakeCombatEnhancingDrug final : public ThinkNode_JobGiver {
 public:
  bool only_if_in_danger = false;

  std::optional<Job> try_give_job(World& world, AiContext& ctx, Pawn& pawn) const override {
    if (!humanlike(pawn)) return std::nullopt;
    if (is_teetotaler(pawn)) return std::nullopt;
    if (world.tick() - pawn.ai.mind.last_take_combat_enhancing_drug_tick < 20000) return std::nullopt;
    Thing* drug = find_combat_enhancing_drug(pawn);
    if (drug == nullptr) return std::nullopt;
    if (only_if_in_danger) {
      const Lord* lord = lord_of(ctx, pawn);
      if (lord == nullptr) {
        if (!harmed_recently(world, pawn)) return std::nullopt;
      } else {
        int harmed = 0;
        const int needed = std::clamp(static_cast<int>(lord->owned_pawns.size()) / 2, 1, 4);
        for (const Pawn* member : lord->owned_pawns) {
          if (harmed_recently(world, *member) && ++harmed >= needed) break;
        }
        if (harmed < needed) return std::nullopt;
      }
    }
    Job job = make_job(ctx, job_def(world, "Ingest"), LocalTarget(drug));
    job.count = 1;
    return job;
  }

 private:
  static bool harmed_recently(const World& world, const Pawn& pawn) {
    return world.tick() - pawn.ai.mind.last_harm_tick < 2500;
  }

  // Pawn_InventoryTracker.FindCombatEnhancingDrug: the first inventory thing
  // whose CompDrug is combat enhancing.
  static Thing* find_combat_enhancing_drug(Pawn& pawn) {
    for (Thing* thing : pawn.inventory) {
      const auto* drug = thing->def->comp_properties<CompProperties_Drug>();
      if (drug != nullptr && drug->is_combat_enhancing_drug) return thing;
    }
    return nullptr;
  }
};

// ---- Going for the colony ------------------------------------------------------------

// RimWorld.JobGiver_AIGotoTarget: walk toward pawn.mindState.enemyTarget if
// valid, reachable and not already adjacent (used by HunterDroneConstant).
class JobGiver_AIGotoTarget final : public ThinkNode_JobGiver {
 public:
  int override_expiry_interval = -1;

  std::optional<Job> try_give_job(World& world, AiContext& ctx, Pawn& pawn) const override {
    Thing* target = pawn.ai.mind.enemy_target;
    if (target == nullptr) return std::nullopt;
    if (target->position_held() == pawn.position_held() ||
        pawn_can_reach_immediate(pawn, LocalTarget(target), PathEndMode::Touch)) {
      return std::nullopt;
    }
    const Pawn* target_pawn = as_pawn(*target);
    const bool valid = !(target_pawn != nullptr && threat_disabled(world, *target, &pawn)) &&
                       pawn_can_reach(pawn, LocalTarget(target), PathEndMode::Touch, Danger::Deadly);
    if (!valid) {
      pawn.ai.mind.enemy_target = nullptr;
      return std::nullopt;
    }
    Job job = make_job(ctx, job_def(world, "Goto"), LocalTarget(target));
    if (override_expiry_interval > 0) {
      job.expiry_interval = override_expiry_interval;
    } else {
      job.interval_scaling_target = TargetIndex::A;
    }
    job.check_override_on_expire = true;
    job.collide_with_pawns = true;
    return job;
  }
};

// RimWorld.JobGiver_AIGotoNearestHostile: walk toward the nearest reachable
// hostile target, checking again as the walk scales its expiry.
class JobGiver_AIGotoNearestHostile final : public ThinkNode_JobGiver {
 public:
  bool ignore_non_combatants = false;
  bool humanlikes_only = false;
  int override_expiry_interval = -1;

  std::optional<Job> try_give_job(World& world, AiContext& ctx, Pawn& pawn) const override {
    float closest = 3.4028235e38f;
    Thing* found = nullptr;
    const Map& map = *pawn.map;
    for (Thing* target : map.attack_targets_cache().get_potential_targets_for(pawn)) {
      if (threat_disabled(world, *target, &pawn) || !combat::is_auto_targetable(world, *target)) continue;
      const Pawn* target_pawn = as_pawn(*target);
      if (humanlikes_only && target_pawn != nullptr && !humanlike(*target_pawn)) continue;
      if (target_pawn != nullptr && !combat::is_combatant(world, *target_pawn) &&
          (ignore_non_combatants || !gen_sight::line_of_sight_to_thing(pawn.position, *target_pawn, map))) {
        continue;
      }
      // The player's fog test passes: the map has no fog.
      const float squared = static_cast<float>(target->position.distance_to_squared(pawn.position));
      if (squared < closest && pawn_can_reach(pawn, LocalTarget(target), PathEndMode::OnCell, Danger::Deadly)) {
        closest = squared;
        found = target;
      }
    }
    if (found == nullptr) return std::nullopt;
    if (found->position_held() == pawn.position_held() ||
        pawn_can_reach_immediate(pawn, LocalTarget(found), PathEndMode::Touch)) {
      return std::nullopt;
    }
    Job job = make_job(ctx, job_def(world, "Goto"), LocalTarget(found));
    if (override_expiry_interval > 0) {
      job.expiry_interval = override_expiry_interval;
    } else {
      job.interval_scaling_target = TargetIndex::A;
    }
    job.check_override_on_expire = true;
    job.expire_requires_enemies_nearby = true;
    job.collide_with_pawns = true;
    return job;
  }
};

// RimWorld.TrashUtility.
namespace trash {

// TrashUtility.TrashJobCheckOverrideInterval.
constexpr IntRange kCheckOverrideInterval{450, 500};

// TrashUtility.ShouldTrashBuilding(Building).
bool should_trash_building(const World& world, const Building* building) {
  if (building == nullptr || !building->def->building.has_value()) return false;
  const BuildingProperties& props = *building->def->building;
  // Building.IsClearableFreeBuilding needs a building without hit points,
  // which the first test already refuses.
  if (!building->def->use_hit_points || props.ai_never_trash_this || props.is_trap) return false;
  if (!comp_can_be_dormant_awake(world, *building)) return false;
  const Faction* faction = world.find_faction(building->faction);
  return !(faction != nullptr && faction->def->def_name == "Mechanoid");
}

// TrashUtility.CanTrash.
bool can_trash(const Pawn& pawn, const Thing& thing) {
  return pawn_can_reach(pawn, LocalTarget(const_cast<Thing*>(&thing)), PathEndMode::Touch, Danger::Some) &&
         !combat::is_burning(thing);
}

// TrashUtility.ShouldTrashBuilding(Pawn, Building, attackAllInert). The
// infestation spawner rule is for insects (CompCreatesInfestations).
bool should_trash_building(World& world, Pawn& pawn, const Building* building, bool attack_all_inert) {
  if (!should_trash_building(world, building)) return false;
  const BuildingProperties& props = *building->def->building;
  if (((props.is_inert || building->def->is_frame()) && !attack_all_inert) || props.is_trap) {
    // Rand.ChanceSeeded(0.008, seed): the seed mixes Thing.GetHashCode (the
    // thing id), the pawn's and GenLocalDate.HourOfDay / 3. The fight's local
    // hour is the scenario's start hour plus the ticks passed.
    const int hour = static_cast<int>((world.tick() / 2500) % 24) / 3;
    const std::int32_t seed = static_cast<std::int32_t>(static_cast<std::uint32_t>(building->id) * 612361u) ^
                              static_cast<std::int32_t>(static_cast<std::uint32_t>(pawn.id) * 391u) ^
                              static_cast<std::int32_t>(static_cast<std::uint32_t>(hour) * 73427324u);
    if (!(rand_value_seeded(seed) < 0.008f)) return false;
  }
  return can_trash(pawn, *building) && hostile_to(world, pawn, *building);
}

void finalize_trash_job(World& world, Pawn& pawn, Job& job) {
  job.expiry_interval = kCheckOverrideInterval.random_in_range(pawn_rand(world, pawn));
  job.check_override_on_expire = true;
  job.expire_requires_enemies_nearby = true;
  job.ensure_reachable = true;
}

// TrashUtility.TrashJob for a building: seven times in ten a weapon verb
// that destroys buildings (ai_IsBuildingDestroyer, the frag grenade's) is
// used on it (UseVerbOnThing); else, on a 0.35 chance, a flammable building
// that is not burning and is no door is set alight with the pawn's ignite
// verb (Ignite); else the pawn attacks it in melee. Without Odyssey's vacuum
// every cell keeps its fire (FireUtility.GetEffectiveVacuumForFire is 0).
std::optional<Job> trash_job(World& world, AiContext& ctx, Pawn& pawn, Thing& thing, bool allow_punching_inert = false,
                             bool kill_incapped_target = false) {
  Rand& rand = pawn_rand(world, pawn);
  if (rand.value() < 0.7f) {
    for (const VerbRef ref : combat::available_verbs(world, pawn)) {
      if (ref.source != VerbSource::Equipment) continue;
      const std::optional<combat::VerbInfo> info = info_of(world, pawn, ref);
      if (info && info->properties->ai_is_building_destroyer) {
        Job job = make_job(ctx, job_def(world, "UseVerbOnThing"), LocalTarget(&thing));
        job.verb_to_use = ref;
        finalize_trash_job(world, pawn, job);
        return job;
      }
    }
  }
  const Building* building = as_building(thing);
  const std::optional<VerbRef> ignite = combat::ignite_verb(pawn);
  std::optional<Job> job;
  if (rand.value() < 0.35f && ignite && combat::verb_is_still_usable_by(world, pawn, *ignite) &&
      combat::flammable_now(world, thing) && !combat::is_burning(thing) &&
      !(building != nullptr && building->door.has_value())) {
    job = make_job(ctx, job_def(world, "Ignite"), LocalTarget(&thing));
  } else {
    if (building != nullptr && building->def->building->is_inert && !allow_punching_inert) return std::nullopt;
    job = make_job(ctx, job_def(world, "AttackMelee"), LocalTarget(&thing));
  }
  job->kill_incapped_target = kill_incapped_target;
  finalize_trash_job(world, pawn, *job);
  return job;
}

}  // namespace trash

// RimWorld.JobGiver_AITrashColonyClose: 35 random cells within 5 of the
// pawn; the first edifice it should trash and sees is attacked. The plant a
// pawn with the ignite verb would set alight must be sown
// (TrashUtility.ShouldTrashPlant's first test), and nothing sows a plant in a
// fight, so the plant branch finds none and draws nothing.
class JobGiver_AITrashColonyClose final : public ThinkNode_JobGiver {
 public:
  std::optional<Job> try_give_job(World& world, AiContext& ctx, Pawn& pawn) const override {
    const Faction* player = world.player_faction();
    if (player == nullptr || !hostile_to(world, pawn, player)) return std::nullopt;
    const Map& map = *pawn.map;
    const CellRect rect = CellRect::centered_on(pawn.position, 5);
    Rand& rand = pawn_rand(world, pawn);
    for (int i = 0; i < 35; ++i) {
      const int x = rand.range_inclusive(rect.min_x, rect.max_x);
      const int z = rand.range_inclusive(rect.min_z, rect.max_z);
      const Cell cell(x, z);
      if (!cell.in_bounds(map.size())) continue;
      Building* edifice = gen_grid::get_edifice(cell, map);
      if (edifice != nullptr && trash::should_trash_building(world, pawn, edifice, false) &&
          gen_sight::line_of_sight(pawn.position, cell, map)) {
        if (std::optional<Job> job = trash::trash_job(world, ctx, pawn, *edifice)) return job;
      }
    }
    return std::nullopt;
  }
};

// RimWorld.JobGiver_AITrashBuildingsDistant: 75 picks of a random colony
// building to trash.
class JobGiver_AITrashBuildingsDistant final : public ThinkNode_JobGiver {
 public:
  bool attack_all_inert = false;

  std::optional<Job> try_give_job(World& world, AiContext& ctx, Pawn& pawn) const override {
    const std::vector<Building*> candidates = pawn.map->lister_buildings().all_buildings_colonist();
    if (candidates.empty()) return std::nullopt;
    Rand& rand = pawn_rand(world, pawn);
    for (int i = 0; i < 75; ++i) {
      // GenCollection.RandomElement: Rand.Range(0, count).
      Building* building = candidates[static_cast<std::size_t>(rand.range(0, static_cast<int>(candidates.size())))];
      if (trash::should_trash_building(world, pawn, building, attack_all_inert)) {
        if (std::optional<Job> job = trash::trash_job(world, ctx, pawn, *building, attack_all_inert)) return job;
      }
    }
    return std::nullopt;
  }
};

template <class Node>
std::unique_ptr<ThinkNode> fight_enemy(ThinkNodeFields& f, ThinkTreeBuilder&) {
  auto node = std::make_unique<Node>();
  node->bind_fields(f);
  return node;
}

template <class Node>
std::unique_ptr<ThinkNode> defend_pawn(ThinkNodeFields& f, ThinkTreeBuilder&) {
  auto node = std::make_unique<Node>();
  node->bind_fields(f);
  node->attack_melee_threat_even_if_not_hostile = f.boolean("attackMeleeThreatEvenIfNotHostile", false);
  return node;
}

}  // namespace

void add_fight_job_giver_factories(Table& table) {
  table["JobGiver_AIAbilityFight"] = [](ThinkNodeFields& f, ThinkTreeBuilder&) -> std::unique_ptr<ThinkNode> {
    auto node = std::make_unique<JobGiver_AIAbilityFight>();
    node->bind_fields(f);
    node->ability = f.def<AbilityDef>("ability");
    if (node->ability == nullptr) throw std::invalid_argument("JobGiver_AIAbilityFight needs an ability");
    node->skip_if_cant_target_now = f.boolean("skipIfCantTargetNow", true);
    return node;
  };
  table["JobGiver_ShamblerFight"] = &fight_enemy<JobGiver_ShamblerFight>;
  table["JobGiver_MetalhorrorFight"] = &fight_enemy<EntityMeleeFight>;
  table["JobGiver_SightstealerAttack"] = [](ThinkNodeFields& f, ThinkTreeBuilder&) -> std::unique_ptr<ThinkNode> {
    auto node = std::make_unique<JobGiver_SightstealerAttack>();
    node->target_acquire_radius = f.integer("targetAcquireRadius", -1);
    return node;
  };
  table["JobGiver_AIFightEnemies"] = &fight_enemy<JobGiver_AIFightEnemies>;
  table["JobGiver_AIDefendPoint"] = &fight_enemy<JobGiver_AIDefendPoint>;
  table["JobGiver_AIDefendSelf"] = &defend_pawn<JobGiver_AIDefendSelf>;
  table["JobGiver_AIDefendEscortee"] = &defend_pawn<JobGiver_AIDefendEscortee>;
  table["JobGiver_ReactToCloseMeleeThreat"] = [](ThinkNodeFields& f, ThinkTreeBuilder&) -> std::unique_ptr<ThinkNode> {
    take_report_text(f);
    auto node = std::make_unique<JobGiver_ReactToCloseMeleeThreat>();
    node->max_distance = f.number("maxDistance", -1.0f);
    return node;
  };
  table["JobGiver_Berserk"] = [](ThinkNodeFields& f, ThinkTreeBuilder&) -> std::unique_ptr<ThinkNode> {
    take_report_text(f);
    auto node = std::make_unique<JobGiver_Berserk>();
    node->max_attack_distance = f.number("maxAttackDistance", 40.0f);
    return node;
  };
  table["JobGiver_Manhunter"] = [](ThinkNodeFields& f, ThinkTreeBuilder&) -> std::unique_ptr<ThinkNode> {
    take_report_text(f);
    auto node = std::make_unique<JobGiver_Manhunter>();
    node->can_bash_doors = f.boolean("canBashDoors", true);
    return node;
  };
  table["JobGiver_ConfigurableHostilityResponse"] = [](ThinkNodeFields& f,
                                                       ThinkTreeBuilder&) -> std::unique_ptr<ThinkNode> {
    take_report_text(f);
    return std::make_unique<JobGiver_ConfigurableHostilityResponse>();
  };
  table["JobGiver_TakeCombatEnhancingDrug"] = [](ThinkNodeFields& f, ThinkTreeBuilder&) -> std::unique_ptr<ThinkNode> {
    take_report_text(f);
    auto node = std::make_unique<JobGiver_TakeCombatEnhancingDrug>();
    node->only_if_in_danger = f.boolean("onlyIfInDanger", false);
    return node;
  };
  table["JobGiver_AIGotoTarget"] = [](ThinkNodeFields& f, ThinkTreeBuilder&) -> std::unique_ptr<ThinkNode> {
    take_report_text(f);
    auto node = std::make_unique<JobGiver_AIGotoTarget>();
    node->override_expiry_interval = f.integer("overrideExpiryInterval", -1);
    return node;
  };
  table["JobGiver_AIGotoNearestHostile"] = [](ThinkNodeFields& f, ThinkTreeBuilder&) -> std::unique_ptr<ThinkNode> {
    take_report_text(f);
    auto node = std::make_unique<JobGiver_AIGotoNearestHostile>();
    node->ignore_non_combatants = f.boolean("ignoreNonCombatants", false);
    node->humanlikes_only = f.boolean("humanlikesOnly", false);
    node->override_expiry_interval = f.integer("overrideExpiryInterval", -1);
    return node;
  };
  table["JobGiver_AITrashColonyClose"] = [](ThinkNodeFields& f, ThinkTreeBuilder&) -> std::unique_ptr<ThinkNode> {
    take_report_text(f);
    return std::make_unique<JobGiver_AITrashColonyClose>();
  };
  table["JobGiver_AITrashBuildingsDistant"] = [](ThinkNodeFields& f, ThinkTreeBuilder&) -> std::unique_ptr<ThinkNode> {
    take_report_text(f);
    auto node = std::make_unique<JobGiver_AITrashBuildingsDistant>();
    node->attack_all_inert = f.boolean("attackAllInert", false);
    return node;
  };
}

}  // namespace rwsim
