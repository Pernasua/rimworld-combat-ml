// RimWorld.Building_TurretGun and Building_Turret, with the turret's half of
// Verse.AI.AttackTargetFinder (BestShootTargetFromCurrentPosition for a
// searcher that is not a pawn).

#include "rwsim/combat/turret.hpp"

#include <algorithm>
#include <array>
#include <functional>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "ce_internal.hpp"
#include "internal.hpp"
#include "rwsim/combat/attack_target_finder.hpp"
#include "rwsim/combat/combat.hpp"
#include "rwsim/combat/fire.hpp"
#include "rwsim/combat/rng_purposes.hpp"
#include "rwsim/combat/projectile.hpp"
#include "rwsim/core/gen_hash.hpp"
#include "rwsim/core/ticks.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/damage_defs.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/data/thing_filter.hpp"
#include "rwsim/sight/cover.hpp"
#include "rwsim/sight/gen_sight.hpp"
#include "rwsim/sight/shoot_line.hpp"
#include "rwsim/world/attack_targets_cache.hpp"
#include "rwsim/world/dormancy.hpp"
#include "rwsim/world/faction.hpp"
#include "rwsim/world/gen_grid.hpp"
#include "rwsim/world/hostility.hpp"
#include "rwsim/world/mannable.hpp"
#include "rwsim/world/mech_power_cell.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/power_net.hpp"
#include "rwsim/world/replay_lock.hpp"
#include "rwsim/world/thing_class.hpp"

namespace rwsim::combat {
namespace {

using detail::VerbDefinition;

// The comp classes that derive from CompInteractable (GetComp<CompInteractable>).
constexpr std::array<std::string_view, 11> kInteractableCompClasses = {
    "CompInteractable",           "CompInteractableFoamTurret",   "CompInteractableRocketswarmLauncher",
    "CompDestroyHeart",           "CompNociosphere",              "CompInteractable_GravshipShieldGenerator",
    "CompVoidStructure",          "CompObeliskTriggerInteractor", "CompDisableUnnaturalCorpse",
    "CompGoldenCube",             "CompObelisk_Labyrinth"};

bool has_interactable(const ThingDef& def) {
  return std::ranges::any_of(def.comps, [](const Poly<CompProperties>& comp) {
    return comp != nullptr && std::ranges::find(kInteractableCompClasses, comp->comp_class) !=
                                  kInteractableCompClasses.end();
  });
}

// Whether one of the def's comps has properties of the class. The pack binds
// the comps a class's constructor names (CompProperties_WakeUpDormant names
// CompWakeUpDormant) only for the classes data models, so for the rest the
// properties class is what tells the comp.
bool has_comp_properties_class(const ThingDef& def, std::string_view class_name) {
  return std::ranges::any_of(def.comps, [&](const Poly<CompProperties>& comp) {
    return comp != nullptr && comp->class_name == class_name;
  });
}

TurretState& state_of(Building& turret) {
  if (!turret.turret.has_value()) throw std::logic_error(describe(turret) + " is not a Building_TurretGun");
  return *turret.turret;
}

VerbDefinition attack_definition(const World& world, const Building& turret) {
  return detail::require_verb(world, turret, turret_attack_verb(world, turret));
}

// VerbUtility.ProjectileFliesOverhead.
bool projectile_flies_overhead(const VerbProperties& verb) {
  const ThingDef* projectile = verb.default_projectile;
  return projectile != nullptr && projectile->projectile.has_value() && projectile->projectile->fly_overhead;
}

// VerbUtility.IsIncendiary_Ranged.
bool is_incendiary_ranged(const VerbDefinition& attack) {
  if (attack.properties->ai_beam_is_incendiary) return true;
  const ThingDef* projectile = detail::verb_projectile(attack);
  return projectile != nullptr && projectile->projectile.has_value() && projectile->projectile->ai_is_incendiary;
}

// Building_TurretGun.IsValidTarget for a turret that is not a mortar (the
// thick roof rule is for projectiles that fly overhead).
bool is_valid_target(const World& world, const Building& turret, const Thing& thing) {
  const Pawn* pawn = as_pawn(thing);
  if (pawn == nullptr) return true;
  const Faction* player = world.player_faction();
  const bool player_turret = player != nullptr && turret.faction == player->id;
  if (player_turret && pawn->is_prisoner()) return false;
  if (!turret.mannable.has_value()) return !machines_like(world, world.find_faction(turret.faction), *pawn);
  return !(race_props(*pawn).animal() && player != nullptr && pawn->faction == player->id);
}

// AttackTargetFinder.BestShootTargetFromCurrentPosition for the turret as the
// IAttackTargetSearcher: BestAttackTarget's shooting branch with NeedThreat,
// NeedAutoTargetable, NeedLOSToAll and LOSBlockableByGas (and NeedNonBurning
// for an incendiary gun), Building_TurretGun.IsValidTarget as the validator,
// minDist the verb's minRange, maxDist its EffectiveRange and no targets
// closer than its effective minimum range. A turret has no lord, no race (the
// wick rule) and no mental state, so the shooting branch is the one it takes.
Thing* best_shoot_target(World& world, Building& turret, const VerbDefinition& attack, Rand& rand) {
  const VerbProperties& verb = *attack.properties;
  AttackTargetSearch search;
  search.flags = TargetScanFlags::NeedThreat | TargetScanFlags::NeedAutoTargetable;
  const ThingDef* projectile = detail::verb_projectile(attack);
  if (projectile != nullptr && projectile->projectile && projectile->projectile->fly_overhead) {
    search.flags = search.flags | TargetScanFlags::NeedNotUnderThickRoof;
  } else {
    search.flags = search.flags | TargetScanFlags::NeedLOSToAll | TargetScanFlags::LOSBlockableByGas;
  }
  if (is_incendiary_ranged(attack)) search.flags = search.flags | TargetScanFlags::NeedNonBurning;
  search.validator = [&world, &turret](const Thing& thing) { return is_valid_target(world, turret, thing); };
  search.min_dist = mathf::max(0.0f, verb.min_range);
  search.max_dist = mathf::min(9999.0f, detail::effective_range(world, turret, attack));
  search.can_take_targets_closer_than_effective_min_range = false;
  return best_shooting_attack_target(world, turret, attack.ref, search, rand);
}

// ---- Building_TurretGun --------------------------------------------------

// Building_TurretGun.TryFindNewTarget.
LocalTarget try_find_new_target(World& world, Building& turret, const VerbDefinition& attack, Rand& rand) {
  if (Thing* building = detail::mortar_colony_target(world, turret, attack, rand)) return LocalTarget(building);
  return LocalTarget(best_shoot_target(world, turret, attack, rand));
}

// Building_TurretGun.BeginBurst: AttackVerb.TryStartCastOn(CurrentTarget),
// then Building_Turret.OnAttackedTarget, whether the cast started or not.
void begin_burst(World& world, Building& turret) {
  TurretState& state = state_of(turret);
  const LocalTarget target = state.target;
  static_cast<void>(start_attack(world, turret, turret_attack_verb(world, turret), target));
  state.last_attack_target_tick = world.tick();
  state.last_attacked_target = target;
}

// Building_TurretGun.TryStartShootSomething. Mortars honor the assigned
// target before using automatic targeting.
void try_start_shoot_something(World& world, Building& turret, bool can_begin_burst_immediately) {
  TurretState& state = state_of(turret);
  const VerbDefinition attack = attack_definition(world, turret);
  const ThingDef* projectile = detail::verb_projectile(attack);
  const bool overhead = projectile != nullptr && projectile->projectile && projectile->projectile->fly_overhead;
  if (!turret.spawned || (overhead && gen_grid::roofed(turret.position, *turret.map)) ||
      !detail::available(world, turret, attack)) {
    detail::reset_current_target(state);
    return;
  }
  if (world.replay_lock != nullptr) {
    if (const auto locked = world.replay_lock->on_turret_lock(world.tick(), turret)) {
      state.target = locked->target;
      if (!state.target.is_valid()) {
        detail::reset_current_target(state);
        return;
      }
      if (locked->warmup_ticks > 0) {
        state.burst_warmup_ticks_left = locked->warmup_ticks;
      } else if (can_begin_burst_immediately) {
        begin_burst(world, turret);
      } else {
        state.burst_warmup_ticks_left = 1;
      }
      return;
    }
  }
  Rand rand = detail::open_stream(world, turret, rng::kTurret);
  state.target = state.forced_target.is_valid() ? state.forced_target
                                               : try_find_new_target(world, turret, attack, rand);
  if (!state.target.is_valid()) {
    detail::reset_current_target(state);
    return;
  }
  const float warmup = turret.def->building->turret_burst_warmup_time.random_in_range(rand);
  if (warmup > 0.0f) {
    state.burst_warmup_ticks_left = ticks::seconds_to_ticks(warmup);
  } else if (can_begin_burst_immediately) {
    begin_burst(world, turret);
  } else {
    state.burst_warmup_ticks_left = 1;
  }
}

}  // namespace

namespace detail {

Thing* mortar_colony_target(World& world, Building& turret, const VerbDefinition& attack, Rand& rand) {
  // TryFindNewTarget makes the 50 percent draw before checking the projectile.
  if (rand.value() >= 0.5f) return nullptr;
  const ThingDef* projectile = verb_projectile(attack);
  if (projectile == nullptr || !projectile->projectile || !projectile->projectile->fly_overhead) return nullptr;
  const Pawn* crew = turret.mannable ? manning_pawn(world, turret) : nullptr;
  const Faction* faction = world.find_faction(crew != nullptr ? crew->faction : turret.faction);
  if (!hostile_to(faction, world.player_faction())) return nullptr;

  std::vector<Building*> targets;
  const float range = effective_range(world, turret, attack);
  for (Building* building : turret.map->lister_buildings().all_buildings_colonist()) {
    if (is_untargetable_power_infrastructure(*building->def)) continue;
    const float distance = static_cast<float>(turret.position.distance_to_squared(building->position));
    const float minimum = effective_min_range(world, turret, attack, LocalTarget(building));
    if (distance > minimum * minimum && distance < range * range) targets.push_back(building);
  }
  if (targets.empty()) return nullptr;
  return targets[rand.range(0, static_cast<int>(targets.size()))];
}

void reset_current_target(TurretState& state) {
  state.target = LocalTarget::invalid();
  state.burst_warmup_ticks_left = 0;
}

void burst_complete(World& world, Building& turret) {
  state_of(turret).burst_cooldown_ticks_left = ticks::seconds_to_ticks(turret_burst_cooldown_time(world, turret));
  // Building_TurretGunCE.BurstComplete adds its empty magazine check.
  if (world.ruleset() == Ruleset::CombatExtended && ce::is_ce_turret(turret)) ce::turret_burst_complete(world, turret);
}

}  // namespace detail

bool is_mortar(const ThingDef& def) {
  if (!def.building.has_value() || !def.building->is_turret()) return false;
  const ThingDef& gun = *def.building->turret_gun_def;
  for (const VerbProperties& verb : gun.verbs) {
    if (verb.is_primary && projectile_flies_overhead(verb)) return true;
  }
  return has_comp_properties_class(gun, "CompProperties_ChangeableProjectile");
}

bool turret_loads_shells(const Building& turret) {
  const Thing* gun = turret.turret ? turret.turret->gun : nullptr;
  return gun != nullptr && !gun->ammo_user &&
         has_comp_properties_class(*gun->def, "CompProperties_ChangeableProjectile");
}

bool turret_projectile_overhead(const World& world, const Building& turret) {
  const ThingDef* projectile = detail::verb_projectile(attack_definition(world, turret));
  return projectile != nullptr && projectile->projectile && projectile->projectile->fly_overhead;
}

bool mortar_accepts_shell(const Building& mortar, const ThingDef& shell) {
  const Thing* gun = mortar.turret ? mortar.turret->gun : nullptr;
  const ThingDef* projectile = shell.projectile_when_loaded;
  if (!turret_loads_shells(mortar) || projectile == nullptr || !projectile_supported(*projectile)) return false;
  // These shells leave a gas-releasing Thing on impact. That comp and the
  // corresponding effects on pawns are deferred.
  const auto& props = *projectile->projectile;
  if (props.post_explosion_spawn_thing_def != nullptr &&
      props.post_explosion_spawn_thing_def->category != ThingCategory::Filth) return false;
  const auto& storage = gun->def->building;
  return storage && storage->fixed_storage_settings && storage->fixed_storage_settings->filter.allows(shell);
}

bool load_mortar_shell(Building& mortar, const ThingDef& shell) {
  if (!mortar_accepts_shell(mortar, shell) || mortar.turret->loaded_shell != nullptr) return false;
  mortar.turret->loaded_shell = &shell;
  return true;
}

bool turret_can_target(const World& world, const Building& turret, LocalTarget target) {
  if (!turret.spawned || !turret.turret || !turret.mannable || !target.is_valid() ||
      !target.cell_of().in_bounds(turret.map->size())) return false;
  if (target.thing != nullptr && (!target.thing->spawned || target.thing->map != turret.map)) return false;
  if (turret_projectile_overhead(world, turret) || is_mortar(*turret.def)) {
    if (gen_grid::roofed(turret.position, *turret.map)) return false;
    const auto* roof = turret.map->roof_grid().roof_at(target.cell_of());
    if (roof != nullptr && roof->is_thick_roof) return false;
  }
  ShootLine line;
  return detail::try_find_shoot_line(world, turret, attack_definition(world, turret), turret.position, target, line);
}

bool order_turret_attack(World& world, Building& turret, LocalTarget target) {
  if (!turret.turret || !turret.mannable) return false;
  if (target.is_valid() && !turret_can_target(world, turret, target)) return false;
  if (turret.turret->forced_target != target) {
    turret.turret->forced_target = target;
    detail::reset_current_target(*turret.turret);
  }
  return true;
}

bool order_mortar_attack(World& world, Building& mortar, LocalTarget target) {
  return is_mortar(*mortar.def) && order_turret_attack(world, mortar, target);
}

void require_supported_turret(const Building& turret) {
  if (has_comp_properties_class(*turret.def, "CompProperties_WakeUpDormant")) {
    throw std::logic_error(describe(turret) + ": mechanoid cluster turrets (CompWakeUpDormant) are deferred");
  }
}

bool turret_active(const World& world, const Building& turret) {
  if (turret.power_on.has_value() && !*turret.power_on) return false;
  if (!comp_can_be_dormant_awake(world, turret) || !comp_initiatable_initiated(world, turret)) return false;
  if (has_interactable(*turret.def)) return false;
  // A CompMechPowerCell that ran out (the tactical turret's battery).
  return !mech_power_cell_depleted(turret);
}

bool turret_stunned(const Building& turret) { return turret.stunner.has_value() && turret.stunner->stunned(); }

VerbRef turret_attack_verb(const World& world, const Building& turret) {
  // The first primary verb of the gun's verbs (detail::definitions_for).
  std::optional<VerbDefinition> verb;
  if (turret.turret.has_value()) {
    Thing* gun = turret.turret->gun;
    if (gun == nullptr) throw std::logic_error(describe(turret) + " has no gun");
    verb = detail::equipment_primary_verb(world, *gun);
  }
  if (!verb) throw std::logic_error(describe(turret) + "'s gun has no primary verb");
  return verb->ref;
}

float turret_effective_range(const World& world, const Building& turret) {
  return detail::effective_range(world, turret, attack_definition(world, turret));
}

float turret_effective_min_range(const World& world, const Building& turret) {
  return detail::effective_min_range(world, turret, attack_definition(world, turret), LocalTarget::invalid());
}

float turret_burst_cooldown_time(const World& world, const Building& turret) {
  const float cooldown = turret.def->building->turret_burst_cooldown_time;
  if (cooldown >= 0.0f) return cooldown;
  return attack_definition(world, turret).properties->default_cooldown_time;
}

void turret_tick(World& world, Building& turret) {
  require_supported_turret(turret);
  if (ce::is_ce_turret(turret)) {
    ce::turret_tick(world, turret);
    return;
  }
  TurretState& state = state_of(turret);
  // ThingWithComps.Tick, the base of Building_Turret.Tick.
  comps_tick(world, turret);
  const bool manned = !turret.mannable.has_value() || manned_now(world, turret);
  if (!(turret_active(world, turret) && manned && !turret_stunned(turret) && turret.spawned)) {
    detail::reset_current_target(state);
    return;
  }
  if (state.forced_target.thing != nullptr && !state.forced_target.thing->spawned) {
    state.forced_target = LocalTarget::invalid();
    detail::reset_current_target(state);
  }
  // GunCompEq.verbTracker.VerbsTick: the gun's verbs in VerbTracker order.
  const VerbRef attack = turret_attack_verb(world, turret);
  static_cast<void>(detail::verb_instance(world, turret, attack));
  for (std::size_t i = 0; i < state.verbs.size(); ++i) detail::verb_tick(world, turret, state.verbs[i].ref);
  if (detail::verb_instance(world, turret, attack).state == VerbState::Bursting) return;
  // The game clears burstActivated here; only an activated CompInteractable
  // turret sets it, and none is (turret_active).
  if (state.burst_warmup_ticks_left > 0) {
    --state.burst_warmup_ticks_left;
    if (state.burst_warmup_ticks_left <= 0) begin_burst(world, turret);
    return;
  }
  if (state.burst_cooldown_ticks_left > 0) --state.burst_cooldown_ticks_left;
  if (state.burst_cooldown_ticks_left <= 0 &&
      gen::is_hash_interval_tick(world.tick(), static_cast<int>(turret.id), kTryStartShootSomethingIntervalTicks)) {
    try_start_shoot_something(world, turret, true);
  }
}

static std::optional<combat::detail::VerbDefinition> mounted_attack(const World& world, const Pawn& pawn) {
  if (!pawn.combat.mounted_turret) return std::nullopt;
  const auto attack = detail::equipment_primary_verb(world, *pawn.combat.mounted_turret->gun);
  if (!attack) throw std::logic_error(describe(pawn) + " has no mounted turret verb");
  const VerbProperties& props = *attack->properties;
  if (props.ensure_linked_body_parts_group_always_usable && props.linked_body_parts_group != nullptr &&
      health::natural_parts_average_efficiency(pawn, *props.linked_body_parts_group) <= 0.0f) return std::nullopt;
  return attack;
}

std::optional<VerbRef> mounted_gun(const World& world, const Pawn& pawn) {
  const auto attack = mounted_attack(world, pawn);
  if (!attack) return std::nullopt;
  return attack->ref;
}

// RimWorld.CompTurretGun.CompTick: an awake, unstunned mech's gun searches
// for a target every ten ticks, then fires on the following tick. It has its
// own burst and cooldown, so it can shoot while the pawn is moving or meleeing.
void detail::mounted_turret_tick(World& world, Pawn& pawn) {
  if (!pawn.spawned || pawn.dead() || pawn.downed() || pawn.combat.stunner.stunned() ||
      !awake(world, pawn) || !comp_can_be_dormant_awake(world, pawn)) return;
  MountedTurretState& state = *pawn.combat.mounted_turret;
  const auto attack = mounted_attack(world, pawn);
  if (!attack) return;
  const VerbProperties& props = *attack->properties;

  const auto cooldown = [&] { return ticks::seconds_to_ticks(props.default_cooldown_time); };
  const bool was_bursting = verb_instance(world, pawn, attack->ref).state == VerbState::Bursting;
  verb_tick(world, pawn, attack->ref);
  if (verb_instance(world, pawn, attack->ref).state == VerbState::Bursting) return;
  if (was_bursting) state.burst_cooldown_ticks_left = cooldown();

  if (state.burst_warmup_ticks_left > 0) {
    if (--state.burst_warmup_ticks_left == 0) {
      CastOptions options;
      options.non_interrupting_self_cast = true;
      if (start_attack(world, pawn, attack->ref, state.target, options) &&
          verb_instance(world, pawn, attack->ref).state == VerbState::Idle) {
        state.burst_cooldown_ticks_left = cooldown();
      }
    }
    return;
  }
  if (state.burst_cooldown_ticks_left > 0) --state.burst_cooldown_ticks_left;
  if (state.burst_cooldown_ticks_left > 0 || !gen::is_hash_interval_tick(world.tick(), pawn.id, 10)) return;

  AttackTargetSearch search;
  search.flags = TargetScanFlags::NeedThreat | TargetScanFlags::NeedAutoTargetable | TargetScanFlags::NeedLOSToAll;
  search.min_dist = props.min_range;
  search.max_dist = effective_range(world, pawn, *attack);
  search.can_take_targets_closer_than_effective_min_range = false;
  Rand rand = open_stream(world, pawn, rng::kTurret);
  state.target = LocalTarget(best_shooting_attack_target(world, pawn, attack->ref, search, rand));
  if (state.target.is_valid()) state.burst_warmup_ticks_left = 1;
}

}  // namespace rwsim::combat
