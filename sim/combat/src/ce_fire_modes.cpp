// Combat Extended's fire and aim modes as choices: CombatExtended.CompFireModes'
// cycling and ResetModes, AI_Utility.TrySetFireMode and TrySetAimMode, and the
// legality of each attack mode (combat/ce_fire_modes.hpp).

#include "rwsim/combat/ce_fire_modes.hpp"

#include <algorithm>
#include <stdexcept>
#include <string>

#include "ce_internal.hpp"
#include "internal.hpp"
#include "rwsim/combat/ce_ammo.hpp"
#include "rwsim/combat/ce_lighting.hpp"
#include "rwsim/combat/ce_shooting.hpp"
#include "rwsim/combat/ce_suppression.hpp"
#include "rwsim/combat/combat.hpp"
#include "rwsim/data/ce_comp_properties.hpp"
#include "rwsim/data/ce_defs.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/pawn_kind_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/data/verb_properties.hpp"
#include "rwsim/stats/verb_stats.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/world/fire_modes.hpp"
#include "rwsim/world/gen_grid.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/reachability.hpp"
#include "rwsim/world/thing_class.hpp"
#include "rwsim/world/thing_utility.hpp"

namespace rwsim::combat::ce {

namespace {

FireModesState& modes_of(Thing& weapon) {
  if (!weapon.fire_modes.has_value()) throw std::logic_error(describe(weapon) + " has no CompFireModes");
  return *weapon.fire_modes;
}

// List.IndexOf of the current mode, then the next index modulo the count.
template <class Mode>
Mode next_of(const std::vector<Mode>& available, Mode current) {
  const auto it = std::ranges::find(available, current);
  const int index = it == available.end() ? -1 : static_cast<int>(it - available.begin());
  if (available.empty()) throw std::logic_error("CompFireModes cycles through no mode (a division by zero in the game)");
  return available[static_cast<std::size_t>((index + 1) % static_cast<int>(available.size()))];
}

// The first offered mode from the asked one on, in enum order wrapping around
// (AI_Utility.TrySetFireMode and TrySetAimMode).
template <class Mode>
void try_set(const std::vector<Mode>& available, Mode& current, Mode mode) {
  if (current == mode || available.size() == 1) return;
  const int start = static_cast<int>(mode);
  for (int i = 0; i < 3; ++i) {
    const auto candidate = static_cast<Mode>((start + i) % 3);
    if (std::ranges::find(available, candidate) != available.end()) {
      current = candidate;
      return;
    }
  }
}

// VerbTracker.PrimaryVerb of the pawn's primary weapon: its first verb with
// isPrimary, the weapon's own verbs coming before its tools'.
std::optional<VerbRef> primary_weapon_verb(const World& world, const Pawn& pawn) {
  const Thing* weapon = primary(pawn);
  if (weapon == nullptr) return std::nullopt;
  const auto verbs = stats::all_verb_properties(world.pack(), weapon->def->verbs, weapon->def->tools);
  for (std::size_t i = 0; i < verbs.size(); ++i) {
    if (verbs[i].verb_props->is_primary) return VerbRef{weapon->id, VerbSource::Equipment, static_cast<int>(i), -1};
  }
  return std::nullopt;
}

// Verb_LaunchProjectileCE.targetParams: the projectile's targeting
// parameters when its ProjectilePropertiesCE has them, else the verb's.
bool can_target_locations(const detail::VerbDefinition& definition) {
  const ThingDef* projectile = detail::verb_projectile(definition);
  if (projectile != nullptr && projectile->projectile.has_value() && projectile->projectile->ce != nullptr &&
      projectile->projectile->ce->target_params.has_value()) {
    return projectile->projectile->ce->target_params->can_target_locations;
  }
  return definition.properties->target_params.can_target_locations;
}

AttackModeRefusal ranged_refusal(World& world, Pawn& pawn, AttackMode mode, LocalTarget target) {
  const std::optional<VerbRef> ref = primary_weapon_verb(world, pawn);
  if (!ref) return AttackModeRefusal::NoRangedVerb;
  const detail::VerbDefinition definition = detail::require_verb(world, pawn, *ref);
  if (!definition.properties->is_ce_launch_verb()) return AttackModeRefusal::NoRangedVerb;
  const Thing& weapon = *definition.equipment;
  if (weapon.fire_modes.has_value()) {
    const std::vector<AimMode> offered = available_aim_modes(weapon);
    if (std::ranges::find(offered, aim_mode_of(mode)) == offered.end()) return AttackModeRefusal::ModeNotOffered;
  } else if (mode != AttackMode::Snapshot) {
    // Verb_ShootCE.ShouldAim is false without CompFireModes: every shot is a
    // plain snapshot.
    return AttackModeRefusal::ModeNotOffered;
  }
  if (!verb_available(world, pawn, *ref)) return AttackModeRefusal::VerbUnavailable;
  if (has_ammo_user(weapon) && !can_be_fired_now(world, weapon)) return AttackModeRefusal::CannotFireNow;
  if (target.thing == nullptr && !can_target_locations(definition)) return AttackModeRefusal::CannotTargetLocation;
  if (!combat::can_hit_target_from(world, pawn, *ref, pawn.position, target)) return AttackModeRefusal::CannotHit;
  return AttackModeRefusal::None;
}

AttackModeRefusal melee_refusal(World& world, Pawn& pawn, LocalTarget target) {
  if (target.thing == nullptr) return AttackModeRefusal::NoMeleeVerb;
  if (!kind_def_of(pawn).can_melee_attack) return AttackModeRefusal::NoMeleeVerb;
  if (!detail::any_melee_verb_usable_on(world, pawn, *target.thing)) return AttackModeRefusal::NoMeleeVerb;
  const TraverseParms parms = TraverseParms::for_pawn(world, pawn, Danger::Deadly, TraverseMode::ByPawn, false);
  if (!pawn.map->reachability().can_reach(pawn.position, target, PathEndMode::Touch, parms)) {
    return AttackModeRefusal::CannotReach;
  }
  return AttackModeRefusal::None;
}

}  // namespace

std::vector<FireMode> available_fire_modes(const Thing& weapon) {
  if (!weapon.fire_modes.has_value()) throw std::logic_error(describe(weapon) + " has no CompFireModes");
  return rwsim::available_fire_modes(*weapon.def);
}

std::vector<AimMode> available_aim_modes(const Thing& weapon) {
  if (!weapon.fire_modes.has_value()) throw std::logic_error(describe(weapon) + " has no CompFireModes");
  return rwsim::available_aim_modes(*weapon.def);
}

void toggle_fire_mode(Thing& weapon) {
  FireModesState& modes = modes_of(weapon);
  modes.current_fire_mode = next_of(available_fire_modes(weapon), modes.current_fire_mode);
}

void toggle_aim_mode(Thing& weapon) {
  FireModesState& modes = modes_of(weapon);
  modes.current_aim_mode = next_of(available_aim_modes(weapon), modes.current_aim_mode);
}

void change_target_mode(Thing& weapon) {
  FireModesState& modes = modes_of(weapon);
  switch (modes.target_mode) {
    case TargettingMode::Torso: modes.target_mode = TargettingMode::Head; break;
    case TargettingMode::Head: modes.target_mode = TargettingMode::Legs; break;
    case TargettingMode::Legs: modes.target_mode = TargettingMode::Automatic; break;
    case TargettingMode::Automatic: modes.target_mode = TargettingMode::Torso; break;
  }
}

void reset_modes(Thing& weapon) {
  FireModesState& modes = modes_of(weapon);
  const FireModesState fresh = make_fire_modes_state(*weapon.def);
  // ResetModes keeps the current fire mode when none is offered (the list
  // only has capacity then); a new comp's is AutoFire, its initializer.
  if (!available_fire_modes(weapon).empty()) modes.current_fire_mode = fresh.current_fire_mode;
  modes.current_aim_mode = fresh.current_aim_mode;
}

void try_set_fire_mode(Thing& weapon, FireMode mode) {
  FireModesState& modes = modes_of(weapon);
  try_set(available_fire_modes(weapon), modes.current_fire_mode, mode);
}

void try_set_aim_mode(Thing& weapon, AimMode mode) {
  FireModesState& modes = modes_of(weapon);
  try_set(available_aim_modes(weapon), modes.current_aim_mode, mode);
}

bool edging_closer(const Pawn& pawn, const Pawn& other) {
  const float cur_dist = other.position.distance_to(pawn.position);
  if (other.pather.moving && cur_dist > other.pather.destination.cell_of().distance_to(pawn.position)) return true;
  if (pawn.pather.moving && cur_dist > pawn.pather.destination.cell_of().distance_to(other.position)) return true;
  return false;
}

bool visibility_good_at(const World& world, const Pawn& shooter, Cell target, float night_vision_efficiency) {
  if (!is_night(world)) return true;
  if (target.distance_to(shooter.position) < 15.0f) return true;
  if (combat_glow_at_for(world, shooter.position, target) >= 0.5f) return true;
  // The float efficiency against the double 0.6.
  if (static_cast<double>(night_vision_efficiency) > 0.6) return true;
  return gen_grid::roofed(target, world.map());
}

void optimize_modes(World& world, Pawn& pawn, VerbRef verb, LocalTarget cast_target,
                    const std::function<float()>& night_vision_efficiency) {
  const detail::VerbDefinition definition = detail::require_verb(world, pawn, verb);
  if (definition.equipment == nullptr || !definition.equipment->fire_modes.has_value()) {
    throw std::logic_error(describe(pawn) + "'s fire selection needs a weapon with CompFireModes");
  }
  Thing& weapon = *definition.equipment;
  const auto set = [&weapon](AimMode aim, FireMode fire) {
    try_set_aim_mode(weapon, aim);
    try_set_fire_mode(weapon, fire);
  };
  const VerbProperties& props = *definition.properties;
  if (is_illumination_device(*weapon.def) || props.verb_class == "Verb_ShootFlareCE") {
    set(AimMode::Snapshot, FireMode::AutoFire);
    return;
  }
  if (is_aoe_weapon(*weapon.def)) {
    set(AimMode::Snapshot, FireMode::AutoFire);
    return;
  }
  const ThingDef* default_projectile = props.default_projectile;
  if (!props.is_shoot_ce_verb() || props.ce == nullptr || default_projectile == nullptr ||
      !default_projectile->projectile.has_value() || default_projectile->projectile->ce == nullptr) {
    return;
  }
  if (!has_ammo_user(weapon)) {
    set(AimMode::AimedShot, FireMode::AutoFire);
    return;
  }
  const float shot_dist = cast_target.cell_of().distance_to(pawn.position);
  if (default_projectile->projectile->ce->pellet_count > 1 && shot_dist < 20.0f) {
    set(AimMode::Snapshot, FireMode::AutoFire);
    return;
  }
  const float bullets = static_cast<float>(cur_mag_count(weapon) + mags_left(world, weapon));
  if (const Pawn* target = cast_target.thing != nullptr ? as_pawn(*cast_target.thing) : nullptr) {
    if (edging_closer(pawn, *target)) {
      if (shot_dist <= 15.0f) {
        set(AimMode::SuppressFire, FireMode::AutoFire);
        return;
      }
      if (shot_dist <= 30.0f) {
        set(AimMode::Snapshot, FireMode::AutoFire);
        return;
      }
    }
    const float range = mathf::max(detail::effective_range(world, pawn, definition), 1.0f);
    const float recoil_factor = recoil_amount(world, pawn, verb) * (0.6f + shot_dist / range);
    if (shot_dist / range > 0.5f &&
        !visibility_good_at(world, pawn, cast_target.cell_of(), night_vision_efficiency())) {
      set(AimMode::AimedShot, FireMode::BurstFire);
      return;
    }
    if (recoil_factor <= 0.6f) {
      if (shot_dist / range < 0.4f) {
        set(AimMode::Snapshot, FireMode::AutoFire);
        return;
      }
      set(AimMode::AimedShot, FireMode::AutoFire);
      return;
    }
    if (recoil_factor > 3.5f && shot_dist / range >= 0.6f) {
      set(AimMode::AimedShot, FireMode::BurstFire);
      return;
    }
  }
  if (cast_target.thing != nullptr && is_a(*cast_target.thing, "Building_Turret")) {
    if (shot_dist > 40.0f) {
      set(AimMode::AimedShot, FireMode::BurstFire);
      return;
    }
    set(AimMode::Snapshot, FireMode::AutoFire);
    return;
  }
  const int mag = mag_size(world, weapon);
  if (bullets < static_cast<float>(mag) && shot_dist > 50.0f) {
    set(AimMode::AimedShot, FireMode::SingleFire);
    return;
  }
  if (bullets < static_cast<float>(mag) * 1.5f && shot_dist > 35.0f) {
    set(AimMode::AimedShot, FireMode::BurstFire);
    return;
  }
  set(AimMode::AimedShot, FireMode::AutoFire);
}

std::string_view attack_mode_name(AttackMode mode) {
  switch (mode) {
    case AttackMode::AimedShot: return "AimedShot";
    case AttackMode::Snapshot: return "Snapshot";
    case AttackMode::SuppressFire: return "SuppressFire";
    case AttackMode::Melee: return "Melee";
  }
  return "?";
}

AimMode aim_mode_of(AttackMode mode) {
  switch (mode) {
    case AttackMode::AimedShot: return AimMode::AimedShot;
    case AttackMode::Snapshot: return AimMode::Snapshot;
    case AttackMode::SuppressFire: return AimMode::SuppressFire;
    case AttackMode::Melee: break;
  }
  throw std::invalid_argument("melee has no aim mode");
}

std::string_view attack_mode_refusal_name(AttackModeRefusal refusal) {
  switch (refusal) {
    case AttackModeRefusal::None: return "None";
    case AttackModeRefusal::CannotAct: return "CannotAct";
    case AttackModeRefusal::IncapableOfViolence: return "IncapableOfViolence";
    case AttackModeRefusal::Hunkering: return "Hunkering";
    case AttackModeRefusal::InvalidTarget: return "InvalidTarget";
    case AttackModeRefusal::NoRangedVerb: return "NoRangedVerb";
    case AttackModeRefusal::ModeNotOffered: return "ModeNotOffered";
    case AttackModeRefusal::VerbUnavailable: return "VerbUnavailable";
    case AttackModeRefusal::CannotFireNow: return "CannotFireNow";
    case AttackModeRefusal::CannotTargetLocation: return "CannotTargetLocation";
    case AttackModeRefusal::CannotHit: return "CannotHit";
    case AttackModeRefusal::NoMeleeVerb: return "NoMeleeVerb";
    case AttackModeRefusal::CannotReach: return "CannotReach";
  }
  return "?";
}

AttackModeRefusal attack_mode_refusal(World& world, Pawn& pawn, AttackMode mode, LocalTarget target) {
  if (world.ruleset() != Ruleset::CombatExtended) {
    throw std::logic_error("the Combat Extended attack modes need the Combat Extended ruleset");
  }
  if (!pawn.spawned || pawn.downed() || pawn.dead()) return AttackModeRefusal::CannotAct;
  if (work_tag_is_disabled(pawn, WorkTags::Violent)) return AttackModeRefusal::IncapableOfViolence;
  // An observer's read of the hunker (no repair of a pawn hunkering without
  // suppression), as the query changes nothing.
  if (suppressable(pawn) && observed_hunkering(world, pawn)) return AttackModeRefusal::Hunkering;
  if (!target.is_valid()) return AttackModeRefusal::InvalidTarget;
  if (target.thing != nullptr && (target.thing == &pawn || !target.thing->spawned || target.thing->destroyed)) {
    return AttackModeRefusal::InvalidTarget;
  }
  return mode == AttackMode::Melee ? melee_refusal(world, pawn, target) : ranged_refusal(world, pawn, mode, target);
}

bool attack_mode_legal(World& world, Pawn& pawn, AttackMode mode, LocalTarget target) {
  return attack_mode_refusal(world, pawn, mode, target) == AttackModeRefusal::None;
}

}  // namespace rwsim::combat::ce
