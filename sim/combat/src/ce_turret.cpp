// CombatExtended.Building_TurretGunCE, Combat Extended's clone of
// Building_TurretGun: the gates of its Tick, the target search every tick its
// cooldown is over, the warmup of its gun's verb (Verb_ShootCE's aim adds to
// it) and the burst through the gun's primary verb.

#include <stdexcept>
#include <string>

#include "ce_internal.hpp"
#include "internal.hpp"
#include "rwsim/combat/attack_target_finder.hpp"
#include "rwsim/combat/ce_ammo.hpp"
#include "rwsim/combat/combat.hpp"
#include "rwsim/combat/rng_purposes.hpp"
#include "rwsim/combat/turret.hpp"
#include "rwsim/core/gen_hash.hpp"
#include "rwsim/core/ticks.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/world/dormancy.hpp"
#include "rwsim/world/faction.hpp"
#include "rwsim/world/gen_grid.hpp"
#include "rwsim/world/hostility.hpp"
#include "rwsim/world/listener.hpp"
#include "rwsim/world/mannable.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/thing_class.hpp"

namespace rwsim::combat::ce {

namespace {

using detail::VerbDefinition;

TurretState& state_of(Building& turret) {
  if (!turret.turret.has_value()) throw std::logic_error(describe(turret) + " is not a Building_TurretGunCE");
  return *turret.turret;
}

// Building_TurretGunCE.Active: powered, awake and initiated (no turret is
// hacked). Unlike Building_TurretGun's, it has no CompInteractable gate.
bool active(const World& world, const Building& turret) {
  if (turret.power_on.has_value() && !*turret.power_on) return false;
  return comp_can_be_dormant_awake(world, turret) && comp_initiatable_initiated(world, turret);
}

// Building_TurretGunCE.IsValidTarget: an unmanned turret skips pawns its
// faction's machines like (CompFireArc is on no unmanned turret of the pack).
bool is_valid_target(const World& world, const Building& turret, const Thing& thing) {
  const Pawn* pawn = as_pawn(thing);
  if (pawn == nullptr) return true;
  if (!turret.mannable.has_value()) return !machines_like(world, world.find_faction(turret.faction), *pawn);
  const Faction* player = world.player_faction();
  return !(race_props(*pawn).animal() && player != nullptr && pawn->faction == player->id);
}

// Building_TurretGunCE.TryFindNewTarget: nothing while the gun's verb is not
// available; the mortar's pick of a colony building draws Rand.Value first
// and needs a projectile that flies overhead, which the slice refuses; then
// AttackTargetFinder.BestShootTargetFromCurrentPosition with NeedThreat,
// NeedLOSToAll and LOSBlockableByGas (NeedNonBurning for an incendiary gun;
// no NeedAutoTargetable, unlike Building_TurretGun), its IsValidTarget and
// the verb's raw range as the maximum distance.
LocalTarget try_find_new_target(World& world, Building& turret, const VerbDefinition& attack, Rand& rand) {
  if (!detail::available(world, turret, attack)) return LocalTarget::invalid();
  if (Thing* building = detail::mortar_colony_target(world, turret, attack, rand)) return LocalTarget(building);
  const VerbProperties& verb = *attack.properties;
  AttackTargetSearch search;
  search.flags = TargetScanFlags::NeedThreat;
  // VerbUtility.IsIncendiary_Ranged of the verb: CE's Harmony_VerbUtility
  // makes its GetProjectile the verb's Projectile, the loaded round's.
  const ThingDef* projectile = detail::verb_projectile(attack);
  if (projectile != nullptr && projectile->projectile && projectile->projectile->fly_overhead) {
    search.flags = search.flags | TargetScanFlags::NeedNotUnderThickRoof;
  } else {
    search.flags = search.flags | TargetScanFlags::NeedLOSToAll;
    if (!turret.mannable) search.flags = search.flags | TargetScanFlags::LOSBlockableByGas;
  }
  if (verb.ai_beam_is_incendiary ||
      (projectile != nullptr && projectile->projectile.has_value() && projectile->projectile->ai_is_incendiary)) {
    search.flags = search.flags | TargetScanFlags::NeedNonBurning;
  }
  search.validator = [&world, &turret](const Thing& thing) { return is_valid_target(world, turret, thing); };
  // BestShootTargetFromCurrentPosition: Max(minDistance 0, minRange) and
  // Min(maxDistance range, EffectiveRange).
  search.min_dist = mathf::max(0.0f, verb.min_range);
  search.max_dist = mathf::min(verb.range, detail::effective_range(world, turret, attack));
  search.can_take_targets_closer_than_effective_min_range = false;
  return LocalTarget(best_shooting_attack_target(world, turret, attack.ref, search, rand));
}

// Building_TurretGunCE.BeginBurst: the auto reload waits out
// Settings.secondsAfterFightToOpportunisticReload (5) real seconds, then
// AttackVerb.TryStartCastOn(CurrentTarget, false, true) and
// Building_Turret.OnAttackedTarget.
void begin_burst(World& world, Building& turret) {
  TurretState& state = state_of(turret);
  state.ticks_until_auto_reload = kOpportunisticReloadDelayTicks;
  const LocalTarget target = state.target;
  static_cast<void>(start_attack(world, turret, turret_attack_verb(world, turret), target));
  state.last_attack_target_tick = world.tick();
  state.last_attacked_target = target;
}

// Building_TurretGunCE.TryStartShootSomething: the verb's own warmup instead
// of turretBurstWarmupTime. Hold fire and forced targets are the player's.
// A turret whose gun has CompAmmoUser does nothing while it is reloading or,
// unmanned, with an empty magazine; one that cannot fire now (or has no
// projectile) orders its reload (TryOrderReload).
void try_start_shoot_something(World& world, Building& turret, bool can_begin_burst_immediately) {
  TurretState& state = state_of(turret);
  const VerbDefinition attack = detail::require_verb(world, turret, turret_attack_verb(world, turret));
  Thing* gun = state.gun;
  const bool ammo = gun != nullptr && has_ammo_user(*gun);
  const ThingDef* projectile = turret_projectile(turret);
  if (!turret.spawned ||
      (projectile != nullptr && projectile->projectile && projectile->projectile->fly_overhead &&
       gen_grid::roofed(turret.position, *turret.map)) ||
      (ammo && (state.is_reloading || (!turret.mannable.has_value() && cur_mag_count(*gun) <= 0)))) {
    detail::reset_current_target(state);
    return;
  }
  if (!state.is_reloading && (projectile == nullptr || (ammo && !can_be_fired_now(world, *gun)))) {
    detail::reset_current_target(state);
    turret_try_order_reload(world, turret, false);
    return;
  }
  Rand rand = detail::open_stream(world, turret, rng::kTurret);
  state.target = state.forced_target.is_valid() ? state.forced_target
                                               : try_find_new_target(world, turret, attack, rand);
  if (!state.target.is_valid()) {
    detail::reset_current_target(state);
    return;
  }
  const float warmup = detail::warmup_time(world, attack);
  if (warmup > 0.0f) {
    state.burst_warmup_ticks_left = ticks::seconds_to_ticks(warmup);
    return;
  }
  if (can_begin_burst_immediately) {
    begin_burst(world, turret);
    return;
  }
  state.burst_warmup_ticks_left = 1;
}

}  // namespace

bool is_ce_turret(const Building& turret) { return turret.turret.has_value() && is_a(turret, "Building_TurretGunCE"); }

TurretState& turret_state_of(Building& turret) { return state_of(turret); }

const ThingDef* turret_projectile(const Building& turret) {
  // Building_TurretGunCE.Projectile: the gun's loaded round's projectile, a
  // loaded shell's (CompChangeableProjectile: mortars, which are refused),
  // else the gun's primary verb's defaultProjectile.
  const Thing* gun = turret.turret.has_value() ? turret.turret->gun : nullptr;
  if (gun == nullptr) throw std::logic_error(describe(turret) + " has no gun");
  if (has_ammo_user(*gun) && current_ammo(*gun) != nullptr) return cur_ammo_projectile(*gun);
  for (const VerbProperties& verb : gun->def->verbs) {
    if (verb.is_primary) return verb.default_projectile;
  }
  return nullptr;
}

void turret_try_order_reload(World& world, Building& turret, bool forced) {
  TurretState& state = state_of(turret);
  Thing* gun = state.gun;
  if (gun == nullptr || !has_ammo_user(*gun) || state.is_reloading) return;
  if (current_ammo(*gun) == selected_ammo(*gun) &&
      (!has_magazine(world, *gun) || cur_mag_count(*gun) == mag_size(world, *gun))) return;
  if (!turret.mannable || !manned_now(world, turret)) return;
  if (!forced && (state.ticks_until_auto_reload > 0 || cur_mag_count(*gun) > 0)) return;
  if (world.listener != nullptr) {
    Pawn& crew = *as_pawn(*world.find(turret.mannable->last_man_pawn));
    world.listener->ce_start_reload_job(world, crew, *gun);
  }
}

void turret_burst_complete(World& world, Building& turret) {
  // Building_TurretGunCE.BurstComplete after the cooldown: an empty magazine
  // forces the reload order (TryForceReload).
  Thing* gun = state_of(turret).gun;
  if (gun != nullptr && has_ammo_user(*gun) && cur_mag_count(*gun) <= 0) turret_try_order_reload(world, turret, true);
}

void turret_spawn_setup(World& world, Building& turret) {
  // Building_TurretGunCE.SpawnSetup after its base: the turret joins the
  // TurretTracker; a turret that is not the player's (the fight's map is the
  // player's home, Map.IsPlayerHome) loads a full magazine at its first spawn
  // (CompAmmoUser.ResetAmmoCount); a mannable one waits the auto reload
  // delay. The first burst cooldown is set where the gun is made.
  TurretState& state = state_of(turret);
  world.ce_turret_tracker.turrets.add(&turret);
  const Faction* player = world.player_faction();
  if (!state.ever_spawned && (player == nullptr || turret.faction != player->id)) {
    if (state.gun != nullptr && has_ammo_user(*state.gun)) reset_ammo_count(world, *state.gun);
    state.ever_spawned = true;
  }
  if (turret.mannable.has_value()) {
    state.ticks_until_auto_reload = kOpportunisticReloadDelayTicks;
  }
}

void turret_despawn(World& world, Building& turret) {
  // Building_TurretGunCE.DeSpawn: a deconstructed turret unloads (no fight
  // deconstructs), and the turret leaves the TurretTracker.
  world.ce_turret_tracker.turrets.remove(&turret);
}

bool is_ce_ammo_turret(const Building& turret) { return is_ce_turret(turret); }

Thing* turret_ammo_gun(const Building& turret) {
  if (!is_ce_turret(turret)) return nullptr;
  Thing* gun = turret.turret->gun;
  return gun != nullptr && has_ammo_user(*gun) ? gun : nullptr;
}

bool turret_reloading(const Building& turret) { return is_ce_turret(turret) && turret.turret->is_reloading; }

void set_turret_reloading(Building& turret, bool reloading) {
  if (!is_ce_turret(turret)) throw std::logic_error(describe(turret) + " is not a Building_TurretGunCE");
  turret.turret->is_reloading = reloading;
}

bool turret_should_reload(const World& world, const Building& turret, float threshold, bool ensure_ammo_type) {
  const Thing* gun = turret_ammo_gun(turret);
  if (gun == nullptr) return false;
  return (has_magazine(world, *gun) &&
          static_cast<float>(cur_mag_count(*gun)) <= static_cast<float>(mag_size(world, *gun)) * threshold) ||
         (ensure_ammo_type && current_ammo(*gun) != selected_ammo(*gun));
}

std::vector<Building*> ce_turrets(const World& world) {
  std::vector<Building*> result;
  for (Thing* thing : world.ce_turret_tracker.turrets) result.push_back(as_building(*thing));
  return result;
}

void turret_tick(World& world, Building& turret) {
  TurretState& state = state_of(turret);
  // Building_Turret.Tick's base: the comps.
  comps_tick(world, turret);
  if (state.ticks_until_auto_reload > 0) --state.ticks_until_auto_reload;
  const bool manned_ok = !turret.mannable || manned_now(world, turret);
  if (turret.mannable && manned_ok && gen::is_hash_interval_tick(world.tick(), turret.id, 300)) {
    turret_try_order_reload(world, turret, false);
  }
  if (state.forced_target.thing != nullptr && !state.forced_target.thing->spawned) {
    state.forced_target = LocalTarget::invalid();
    detail::reset_current_target(state);
  }
  if (!(active(world, turret) && manned_ok && turret.spawned &&
        !(state.is_reloading && state.burst_warmup_ticks_left > 0))) {
    detail::reset_current_target(state);
    return;
  }
  // GunCompEq.verbTracker.VerbsTick: each gun verb's VerbTick, then VerbTickCE.
  const VerbRef attack = turret_attack_verb(world, turret);
  static_cast<void>(detail::verb_instance(world, turret, attack));
  for (std::size_t i = 0; i < state.verbs.size(); ++i) {
    const VerbRef ref = state.verbs[i].ref;
    const bool ce = state.verbs[i].ce.has_value();
    detail::verb_tick(world, turret, ref);
    if (ce) verb_tick_ce(world, turret, ref);
  }
  if (turret_stunned(turret) || detail::verb_instance(world, turret, attack).state == VerbState::Bursting) return;
  if (state.burst_warmup_ticks_left > 0) {
    --state.burst_warmup_ticks_left;
    if (state.burst_warmup_ticks_left == 0) begin_burst(world, turret);
    return;
  }
  if (state.burst_cooldown_ticks_left > 0) --state.burst_cooldown_ticks_left;
  if (state.burst_cooldown_ticks_left <= 0) try_start_shoot_something(world, turret, true);
}

}  // namespace rwsim::combat::ce
