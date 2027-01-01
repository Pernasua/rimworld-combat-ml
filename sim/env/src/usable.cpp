#include "rwsim/env/usable.hpp"

#include <stdexcept>
#include <string>

#include "env_internal.hpp"
#include "rwsim/ai/abilities.hpp"
#include "rwsim/ai/ai.hpp"
#include "rwsim/ai/beat_fire.hpp"
#include "rwsim/ai/carry.hpp"
#include "rwsim/ai/ce_reload.hpp"
#include "rwsim/ai/drugs.hpp"
#include "rwsim/ai/equip.hpp"
#include "rwsim/ai/gear.hpp"
#include "rwsim/ai/mannable_jobs.hpp"
#include "rwsim/combat/turret.hpp"
#include "rwsim/env/external_control.hpp"
#include "rwsim/world/hostility.hpp"
#include "rwsim/world/mannable.hpp"
#include "rwsim/world/outfit_stand.hpp"
#include "rwsim/ai/tend.hpp"
#include "rwsim/combat/ability.hpp"
#include "rwsim/combat/apparel_verbs.hpp"
#include "rwsim/combat/ce_ammo.hpp"
#include "rwsim/combat/combat.hpp"
#include "rwsim/combat/equipment.hpp"
#include "rwsim/combat/fire.hpp"
#include "rwsim/combat/sidearms.hpp"
#include "rwsim/core/ticks.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/ability_defs.hpp"
#include "rwsim/data/ce_comp_properties.hpp"
#include "rwsim/data/ce_defs.hpp"
#include "rwsim/data/damage_defs.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/hediff_defs.hpp"
#include "rwsim/data/job_defs.hpp"
#include "rwsim/data/stat_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/stats/stat_def_of.hpp"
#include "rwsim/stats/verb_stats.hpp"
#include "rwsim/world/lister_things.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/power_net.hpp"
#include "rwsim/world/stat_source.hpp"
#include "rwsim/world/thing_request.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim::env {

std::string_view target_mode_name(TargetMode mode) {
  switch (mode) {
    case TargetMode::Self: return "self";
    case TargetMode::PawnEnemy: return "pawn_enemy";
    case TargetMode::PawnAlly: return "pawn_ally";
    case TargetMode::PawnAny: return "pawn_any";
    case TargetMode::Cell: return "cell";
    case TargetMode::DualPawnToCell: return "dual_pawn_to_cell";
  }
  throw std::logic_error("unknown target mode");
}

std::string_view effect_family_name(EffectFamily family) {
  switch (family) {
    case EffectFamily::Damage: return "damage";
    case EffectFamily::Stun: return "stun";
    case EffectFamily::Debuff: return "debuff";
    case EffectFamily::Buff: return "buff";
    case EffectFamily::TeleportOrJump: return "teleport_or_jump";
    case EffectFamily::Wallraise: return "wallraise";
    case EffectFamily::Smoke: return "smoke";
    case EffectFamily::ShieldBubble: return "shield_bubble";
    case EffectFamily::Invisibility: return "invisibility";
    case EffectFamily::Berserk: return "berserk";
    case EffectFamily::SpawnTurret: return "spawn_turret";
    case EffectFamily::Firefoam: return "firefoam";
    case EffectFamily::HealOrTend: return "heal_or_tend";
    case EffectFamily::ExtinguishFire: return "extinguish_fire";
    case EffectFamily::CarryDowned: return "carry_downed";
  }
  throw std::logic_error("unknown effect family");
}

namespace {

// Every use orders a job, through Pawn_JobTracker.TryTakeOrderedJob or a
// StartJob that suspends the current job (the ammunition options), and each
// reads the current job's def first; for a job Job.Clear emptied (Combat
// Extended's IsHunkering) that raises the game's NullReferenceException
// before anything is ordered, so the pawn can use nothing.
bool orders_nothing(const Pawn& pawn) { return cur_job_cleared(pawn); }

constexpr std::uint16_t kHarmful = effect_bit(EffectFamily::Damage) | effect_bit(EffectFamily::Stun) |
                                   effect_bit(EffectFamily::Debuff) | effect_bit(EffectFamily::Berserk);
constexpr std::uint16_t kHelpful = effect_bit(EffectFamily::Buff) | effect_bit(EffectFamily::Invisibility) |
                                   effect_bit(EffectFamily::ShieldBubble) | effect_bit(EffectFamily::HealOrTend);
// The families the effect fields of a usable set's schema show: schema v2's
// effects field, and v4's effects_v4 with it.
constexpr std::uint16_t kV2Effects = static_cast<std::uint16_t>((1u << kV2EffectFamilies) - 1u);
constexpr std::uint16_t kV4Effects = static_cast<std::uint16_t>((1u << kEffectFamilies) - 1u);

std::uint16_t hediff_effect(const HediffDef* hediff) {
  if (hediff == nullptr) return 0;
  for (const Poly<HediffCompProperties>& comp : hediff->comps) {
    if (comp->comp_class_name() == "HediffComp_Invisibility") return effect_bit(EffectFamily::Invisibility);
  }
  return effect_bit(hediff->is_bad ? EffectFamily::Debuff : EffectFamily::Buff);
}

std::uint16_t spawn_effect(const ThingDef* thing) {
  if (thing == nullptr) return 0;
  if (thing->comp_properties<CompProperties_ProjectileInterceptor>() != nullptr) {
    return effect_bit(EffectFamily::ShieldBubble);
  }
  return thing->building && thing->building->is_turret() ? effect_bit(EffectFamily::SpawnTurret) : 0;
}

std::uint16_t spray_effect(const ThingDef* projectile) {
  const DamageDef* damage =
      projectile != nullptr && projectile->projectile ? projectile->projectile->damage_def : nullptr;
  if (damage != nullptr && damage->worker_class == "DamageWorker_Extinguish") return effect_bit(EffectFamily::Firefoam);
  return effect_bit(EffectFamily::Damage);
}

const combat::PackInfo pack_of(World& world, const Pawn& pawn, const Usable& usable) {
  const std::optional<combat::PackInfo> info = combat::pack_info(world, pawn, usable.verb);
  if (!info) throw std::invalid_argument(describe(pawn) + " has no such pack verb");
  return *info;
}

// The refusals of the pack's use path that read only the user.
bool pack_user_refusal(combat::PackRefusal refusal) {
  using combat::PackRefusal;
  switch (refusal) {
    case PackRefusal::CasterUnable:
    case PackRefusal::IncapableOfViolence:
    case PackRefusal::NoCharges:
    case PackRefusal::Unavailable:
    case PackRefusal::Busy:
      return true;
    default:
      return false;
  }
}

std::uint16_t pack_effects(combat::PackEffect effect) {
  switch (effect) {
    case combat::PackEffect::Smoke: return effect_bit(EffectFamily::Smoke);
    case combat::PackEffect::ShieldBubble: return effect_bit(EffectFamily::ShieldBubble);
    case combat::PackEffect::Jump: return effect_bit(EffectFamily::TeleportOrJump);
    case combat::PackEffect::SpawnTurret: return effect_bit(EffectFamily::SpawnTurret);
    case combat::PackEffect::Firefoam: return effect_bit(EffectFamily::Firefoam);
    case combat::PackEffect::Launch: return effect_bit(EffectFamily::Damage);
    case combat::PackEffect::SpawnDrone:
      return effect_bit(EffectFamily::SpawnTurret) | effect_bit(EffectFamily::Damage);
    case combat::PackEffect::DisruptorFlare:
      return effect_bit(EffectFamily::Stun) | effect_bit(EffectFamily::Debuff);
    case combat::PackEffect::ToxGas:
      return effect_bit(EffectFamily::Damage) | effect_bit(EffectFamily::Debuff);
  }
  throw std::logic_error("unknown pack effect");
}

TargetMode pack_target_mode(combat::PackTargetMode mode) {
  switch (mode) {
    case combat::PackTargetMode::Self: return TargetMode::Self;
    case combat::PackTargetMode::Cell: return TargetMode::Cell;
    case combat::PackTargetMode::Pawn: return TargetMode::PawnAny;
  }
  throw std::logic_error("unknown pack target mode");
}

DrugInfo drug_of(World& world, const Pawn& pawn, const Usable& usable) {
  const std::optional<DrugInfo> info = drug_info(world, pawn, *usable.drug);
  if (!info) throw std::invalid_argument(describe(pawn) + " carries no such combat drug");
  return *info;
}

// A pawn with an ability of its own or one its primary's
// CompEquippableAbility gives.
bool has_abilities(const Pawn& pawn) {
  if (!pawn.combat.abilities.abilities.empty()) return true;
  const Thing* weapon = primary(pawn);
  return weapon != nullptr && weapon->equippable_ability.has_value();
}

const AbilityState& ability_of(const Pawn& pawn, const Usable& usable) {
  const AbilityState* ability = combat::find_ability(pawn, usable.id);
  if (ability == nullptr) throw std::invalid_argument(describe(pawn) + " has no ability " + std::to_string(usable.id));
  return *ability;
}

// The refusals that read only the caster, in the order cast_refusal checks
// them; the rest read the target.
bool caster_refusal(combat::CastRefusal refusal) {
  using combat::CastRefusal;
  switch (refusal) {
    case CastRefusal::CasterUnable:
    case CastRefusal::PsychicallyDeaf:
    case CastRefusal::PsylinkLevelTooLow:
    case CastRefusal::NotEnoughPsyfocus:
    case CastRefusal::PsyfocusBandTooLow:
    case CastRefusal::NeuralHeatLimit:
    case CastRefusal::OnCooldown:
    case CastRefusal::NoCharges:
    case CastRefusal::CompDisabled:
    case CastRefusal::CannotCast:
    case CastRefusal::Deathresting:
    case CastRefusal::IncapableOfViolence:
    case CastRefusal::AlreadyQueued:
      return true;
    default:
      return false;
  }
}

// ---- Combat Extended's ammunition (Command_Reload's options) ----------------------

// The pawn's primary gun with CompAmmoUser, else null.
Thing* ammo_gun(const Pawn& pawn) {
  Thing* gun = primary(pawn);
  return gun != nullptr && combat::ce::has_ammo_user(*gun) ? gun : nullptr;
}

Thing& require_ammo_gun(const Pawn& pawn) {
  Thing* gun = ammo_gun(pawn);
  if (gun == nullptr) throw std::invalid_argument(describe(pawn) + " has no gun with CompAmmoUser");
  return *gun;
}

// Command_Reload's option of another round: on offer (ammo_options: a round of
// the set the pawn carries), not the selected one, for the gun's wielder.
bool switch_ammo_offered(const Pawn& pawn, const Thing& gun, const ThingDef& round) {
  if (combat::ce::wielder(gun) != &pawn || combat::ce::selected_ammo(gun) == &round) return false;
  const std::vector<const ThingDef*> options = combat::ce::ammo_options(pawn);
  return std::ranges::find(options, &round) != options.end();
}

bool ammo_usable_ready(const World& world, const Pawn& pawn, const Usable& usable) {
  const Thing* gun = ammo_gun(pawn);
  if (gun == nullptr) return false;
  if (usable.kind == UsableKind::Reload) {
    return combat::ce::wielder(*gun) == &pawn && combat::ce::reload_job_would_start(world, *gun);
  }
  return switch_ammo_offered(pawn, *gun, *usable.ammo);
}

// The projectile the gun fires with the round: its set's link.
const ThingDef* round_projectile(const Thing& gun, const ThingDef& round) {
  const CompProperties_AmmoUser* props = combat::ce::ammo_user_props(gun);
  if (props == nullptr || props->ammo_set == nullptr) return nullptr;
  for (const AmmoLink& link : props->ammo_set->ammo_types) {
    if (link.ammo == &round) return link.projectile;
  }
  return nullptr;
}

}  // namespace

float ability_blast_radius(const AbilityDef& def, float ordinary_radius) {
  for (const auto& comp : def.comps) {
    if (const auto* explosion = comp->as<CompProperties_AbilityExplosion>()) return explosion->explosion_radius;
  }
  return ordinary_radius;
}

bool ability_covered(const AbilityDef& def, UsableSet set) {
  return ability_cast_ported(def) && ability_effects(def, set) != 0;
}

std::uint16_t ability_effects(const AbilityDef& def, UsableSet set) {
  // Verb_CastAbilityJump.TryCastShot jumps (JumpUtility.DoJump): Longjump's
  // effect is its verb, its one comp the hemogen cost.
  const bool jump = def.verb_properties && def.verb().verb_class == "Verb_CastAbilityJump";
  std::uint16_t effects = jump ? effect_bit(EffectFamily::TeleportOrJump) : 0;
  for (const Poly<AbilityCompProperties>& comp : def.comps) {
    switch (comp->comp) {
      case AbilityCompClass::Stun: effects |= effect_bit(EffectFamily::Stun); break;
      case AbilityCompClass::GiveHediff:
        effects |= hediff_effect(comp->as<CompProperties_AbilityGiveHediff>()->hediff_def);
        break;
      case AbilityCompClass::GiveMentalState: effects |= effect_bit(EffectFamily::Berserk); break;
      case AbilityCompClass::Teleport: {
        // CompAbilityEffect_Teleport stuns the pawn it moves for stunTicks
        // (the skips' 18 to 60, the chaos skips').
        effects |= effect_bit(EffectFamily::TeleportOrJump);
        if (comp->as<CompProperties_AbilityTeleport>()->stun_ticks.max > 0) effects |= effect_bit(EffectFamily::Stun);
        break;
      }
      case AbilityCompClass::ForceJob: effects |= effect_bit(EffectFamily::Debuff); break;
      case AbilityCompClass::Wallraise: effects |= effect_bit(EffectFamily::Wallraise); break;
      case AbilityCompClass::Smokepop: effects |= effect_bit(EffectFamily::Smoke); break;
      case AbilityCompClass::Spawn: effects |= spawn_effect(comp->as<CompProperties_AbilitySpawn>()->thing_def); break;
      case AbilityCompClass::Flashstorm:
      case AbilityCompClass::LaunchProjectile:
      case AbilityCompClass::FireSpew:
      case AbilityCompClass::FireBurst:
        effects |= effect_bit(EffectFamily::Damage);
        break;
      case AbilityCompClass::SprayLiquid:
        effects |= spray_effect(comp->as<CompProperties_AbilitySprayLiquid>()->projectile_def);
        break;
      // CompAbilityEffect_Coagulate tends the target's wounds: a family only
      // schemas v4 and v4_ce show, so the ability has none in v2 and v3_ce
      // and stays hidden there (ability_covered).
      case AbilityCompClass::Coagulate: effects |= effect_bit(EffectFamily::HealOrTend); break;
      // Native creature attacks do not add orders to the pawn action space.
      case AbilityCompClass::ResurrectMech:
      case AbilityCompClass::AnimalRoar:
      case AbilityCompClass::ConsumeLeap:
        return 0;
      case AbilityCompClass::Explosion: {
        const auto* damage = comp->as<CompProperties_AbilityExplosion>()->damage_def;
        if (damage && damage->def_name == "EMP") effects |= effect_bit(EffectFamily::Stun);
        break;
      }
      case AbilityCompClass::RequiresTrainable:
      case AbilityCompClass::OnlyTargetHostiles:
      case AbilityCompClass::EffecterOnCaster:
      case AbilityCompClass::Other:
      case AbilityCompClass::FleckOnTarget:
      case AbilityCompClass::EffecterOnTarget:
      case AbilityCompClass::HemogenCost:
      case AbilityCompClass::Burner:
      // RequiresCapacity only disables a gizmo.
      case AbilityCompClass::RequiresCapacity:
        break;
    }
  }
  return static_cast<std::uint16_t>(effects & (set == UsableSet::V4 ? kV4Effects : kV2Effects));
}

TargetMode ability_target_mode(const AbilityDef& def) {
  if (!def.target_required) return TargetMode::Self;
  for (const Poly<AbilityCompProperties>& comp : def.comps) {
    const auto* dest = comp->as<CompProperties_EffectWithDest>();
    if (dest != nullptr && dest->destination == AbilityEffectDestination::Selected) return TargetMode::DualPawnToCell;
  }
  const TargetingParameters& params = def.verb().target_params;
  if (params.can_target_locations) return TargetMode::Cell;
  if (!params.can_target_pawns) return params.can_target_self ? TargetMode::Self : TargetMode::Cell;
  const std::uint16_t effects = ability_effects(def, UsableSet::V4);
  if (effects != 0 && (effects & ~kHarmful) == 0) return TargetMode::PawnEnemy;
  if (effects != 0 && (effects & ~kHelpful) == 0) return TargetMode::PawnAlly;
  return TargetMode::PawnAny;
}

std::vector<const AbilityState*> covered_abilities(const Pawn& pawn, UsableSet set) {
  std::vector<const AbilityState*> out;
  if (!has_abilities(pawn)) return out;
  for (const AbilityState* ability : combat::all_abilities_for_reading(pawn)) {
    if (ability_covered(*ability->def, set)) out.push_back(ability);
  }
  return out;
}

void usable_things(World& world, const Pawn& pawn, std::vector<Usable>& out, UsableSet set) {
  out.clear();
  for (const AbilityState* ability : covered_abilities(pawn, set)) {
    out.push_back(Usable{UsableKind::Ability, ability->id, VerbRef{}, nullptr, nullptr, nullptr});
  }
  if (!pawn.apparel.empty()) {
    for (const VerbRef& verb : combat::pack_verbs(world, pawn)) {
      out.push_back(Usable{UsableKind::Pack, -1, verb, nullptr, nullptr, nullptr});
    }
  }
  if (!pawn.inventory.empty()) {
    for (const ThingDef* drug : usable_drugs(pawn)) {
      out.push_back(Usable{UsableKind::Drug, -1, VerbRef{}, drug, nullptr, nullptr});
    }
  }
  if (world.ruleset() == Ruleset::CombatExtended) {
    if (const Thing* gun = ammo_gun(pawn)) {
      if (combat::ce::has_magazine(world, *gun)) {
        out.push_back(Usable{UsableKind::Reload, -1, VerbRef{}, nullptr, nullptr, nullptr});
      }
      for (const ThingDef* round : combat::ce::ammo_options(pawn)) {
        if (round != combat::ce::selected_ammo(*gun)) {
          out.push_back(Usable{UsableKind::SwitchAmmo, -1, VerbRef{}, nullptr, round, nullptr});
        }
      }
    }
  }
}

void drafted_order_usables(const Pawn& pawn, std::span<Pawn* const> teammates, std::vector<Usable>& out) {
  bool needs_tending = health::has_hediffs_needing_tend(pawn);
  bool burning = false;
  bool downed = false;
  for (const Pawn* mate : teammates) {
    needs_tending = needs_tending || health::has_hediffs_needing_tend(*mate);
    burning = burning || combat::is_burning(*mate);
    downed = downed || mate->downed();
  }
  const auto order = [](UsableKind kind) { return Usable{kind, -1, VerbRef{}, nullptr, nullptr, nullptr}; };
  if (needs_tending) out.push_back(order(UsableKind::FieldTend));
  if (burning) out.push_back(order(UsableKind::BeatFire));
  if (downed) out.push_back(order(UsableKind::Carry));
}

namespace {

// A weapon a weapon order may take: an item with CompEquippable
// (ThingDef.IsWeapon, TryGetComp<CompEquippable>).
bool order_weapon(const Thing& thing) {
  return thing.def->is_weapon() && combat::has_comp_equippable(*thing.def);
}

}  // namespace

void weapon_order_usables(const World& world, const Pawn& pawn, std::vector<Usable>& out) {
  for (Thing* carried : pawn.inventory) {
    if (!order_weapon(*carried)) continue;
    out.push_back(Usable{UsableKind::SwitchWeapon, -1, VerbRef{}, nullptr, nullptr, carried});
  }
  const std::vector<Thing*>& lying = world.map().lister_things().things_in_group(ThingRequestGroup::Weapon);
  if (std::ranges::none_of(lying, [](const Thing* thing) { return order_weapon(*thing); })) return;
  out.push_back(Usable{UsableKind::Pickup, -1, VerbRef{}, nullptr, nullptr, nullptr});
  if (world.ruleset() == Ruleset::CombatExtended || combat::uses_sidearms(world, pawn)) {
    out.push_back(Usable{UsableKind::PickupToInventory, -1, VerbRef{}, nullptr, nullptr, nullptr});
  }
}

void gear_order_usables(const World& world, const Pawn& pawn, std::vector<Usable>& out) {
  const ListerThings& lister = world.map().lister_things();
  if (!lister.things_in_group(ThingRequestGroup::Apparel).empty()) out.push_back(Usable{.kind = UsableKind::WearApparel});
  if (!is_colonist(world, pawn)) return;
  const std::vector<Building*>& stands = lister.outfit_stands();
  if (std::ranges::any_of(stands, [&](const Building* stand) {
        return stand != nullptr && can_swap_at_outfit_stand(world, pawn, *stand);
      })) {
    out.push_back(Usable{.kind = UsableKind::UseOutfitStand});
  }
}

Thing* apparel_at(const World& world, Cell cell) {
  if (!cell.in_bounds(world.map().size())) return nullptr;
  for (Thing* thing : world.map().thing_grid().things_list_at(cell)) {
    if (thing->def->is_apparel()) return thing;
  }
  return nullptr;
}

namespace {

bool gives_shield(const std::vector<Thing*>& worn) {
  return std::ranges::any_of(worn, [](const Thing* apparel) {
    return apparel->def->comp_properties<CompProperties_Shield>() != nullptr;
  });
}

bool gives_pack(const std::vector<Thing*>& worn) {
  return std::ranges::any_of(worn, [](const Thing* apparel) {
    return std::ranges::any_of(apparel->def->verbs,
                               [](const VerbProperties& verb) { return combat::pack_effect(verb).has_value(); });
  });
}

float vacuum_offset(const DataPack& pack, const std::vector<Thing*>& worn) {
  const StatDef& vacuum = pack.get<StatDef>("VacuumResistance");
  float total = 0.0f;
  for (const Thing* apparel : worn) {
    for (const StatModifier& modifier : apparel->def->equipped_stat_offsets) {
      if (modifier.stat == &vacuum) total += modifier.value;
    }
  }
  return total;
}

// The damage def of a weapon's primary verb's projectile, null for a melee
// weapon or a verb without one.
const DamageDef* weapon_damage_def(const Thing& weapon) {
  if (weapon.def->verbs.empty()) return nullptr;
  const ThingDef* projectile = weapon.def->verbs.front().default_projectile;
  return projectile != nullptr && projectile->projectile.has_value() ? projectile->projectile->damage_def : nullptr;
}

}  // namespace

GearDescription describe_gear(World& world, const Pawn& pawn, Cell cell) {
  GearDescription out;
  std::vector<Thing*> after;
  Thing* stand_weapon = nullptr;
  if (Thing* apparel = apparel_at(world, cell)) {
    out.apparel = true;
    const std::vector<Thing*> replaced = apparel_replaced_by(world, pawn, *apparel->def);
    for (Thing* worn : pawn.apparel) {
      if (std::ranges::find(replaced, worn) == replaced.end()) after.push_back(worn);
    }
    after.push_back(apparel);
    out.equip_ticks = wear_duration_ticks(world, pawn, *apparel);
  } else if (Building* stand = outfit_stand_at(world.map(), cell);
             stand != nullptr && can_swap_at_outfit_stand(world, pawn, *stand)) {
    out.outfit_stand = true;
    const OutfitSwapPlan plan = plan_outfit_swap(world, pawn, *stand);
    for (Thing* worn : pawn.apparel) {
      if (std::ranges::find(plan.worn_to_stand, worn) == plan.worn_to_stand.end()) after.push_back(worn);
    }
    after.insert(after.end(), plan.stand_to_pawn.begin(), plan.stand_to_pawn.end());
    out.equip_ticks = plan.duration_ticks;
    stand_weapon = plan.weapon;
  } else {
    return out;
  }
  const detail::Armor before = detail::armor_of(world, pawn);
  const detail::Armor then = detail::armor_of(world, pawn, after);
  out.sharp_delta = then.sharp - before.sharp;
  out.blunt_delta = then.blunt - before.blunt;
  out.heat_delta = then.heat - before.heat;
  out.gives_shield_belt = gives_shield(after) && !gives_shield(pawn.apparel);
  out.gives_utility_pack = gives_pack(after) && !gives_pack(pawn.apparel);
  out.gives_vacsuit = vacuum_offset(world.pack(), after) > vacuum_offset(world.pack(), pawn.apparel);
  if (stand_weapon != nullptr) {
    const Thing* held = primary(pawn);
    const float current = held != nullptr ? describe_weapon(world, *held).dps : 0.0f;
    out.stand_weapon_dps_delta = describe_weapon(world, *stand_weapon).dps - current;
    const DamageDef* damage = weapon_damage_def(*stand_weapon);
    out.stand_weapon_emp = damage != nullptr && damage->def_name == "EMP";
  }
  out.upgrade = out.sharp_delta > 0.0f || out.blunt_delta > 0.0f || out.heat_delta > 0.0f || out.gives_shield_belt ||
                out.gives_utility_pack || out.gives_vacsuit || out.stand_weapon_dps_delta > 0.0f;
  return out;
}

Thing* weapon_at(const World& world, Cell cell) {
  if (!cell.in_bounds(world.map().size())) return nullptr;
  for (Thing* thing : world.map().thing_grid().things_list_at(cell)) {
    if (order_weapon(*thing)) return thing;
  }
  return nullptr;
}

namespace {

// StatWorker_MeleeAverageDPS and StatWorker_MeleeAverageArmorPenetration of a
// weapon with no wielder: its melee verbs' AdjustedMeleeDamageAmount and
// AdjustedArmorPenetration, each averaged by AdjustedMeleeSelectionWeight
// (GenCollection.AverageWeighted), the damage over the averaged
// AdjustedCooldown. The vanilla formulas under both rulesets: Combat
// Extended's workers for the two stats are not ported.
void describe_melee(World& world, const Thing& weapon, WeaponDescription& out) {
  const stats::VerbStats verb_stats(*world.stats, stats::StatDefOf::of(world.pack()));
  float weights = 0.0f;
  float damage = 0.0f;
  float cooldown = 0.0f;
  float penetration = 0.0f;
  for (const stats::VerbPropertiesWithSource& entry :
       stats::all_verb_properties(world.pack(), weapon.def->verbs, weapon.def->tools)) {
    const VerbProperties& verb = *entry.verb_props;
    if (!verb.is_melee_attack()) continue;
    const float weight = verb_stats.melee_selection_weight(verb, entry.tool, nullptr, &weapon, nullptr, false);
    weights += weight;
    damage += weight * verb_stats.melee_damage_amount(verb, entry.tool, nullptr, &weapon, nullptr);
    cooldown += weight * verb_stats.cooldown(verb, entry.tool, nullptr, &weapon);
    penetration += weight * verb_stats.armor_penetration(verb, entry.tool, nullptr, &weapon, nullptr);
  }
  if (weights <= 0.0f) return;
  const float mean_cooldown = cooldown / weights;
  out.dps = mean_cooldown > 0.0f ? damage / weights / mean_cooldown : 0.0f;
  out.armor_penetration = penetration / weights;
}

}  // namespace

WeaponDescription describe_weapon(World& world, const Thing& weapon) {
  WeaponDescription out;
  out.present = true;
  const ThingDef& def = *weapon.def;
  const stats::StatDefOf& defs = stats::StatDefOf::of(world.pack());
  if (!def.is_ranged_weapon()) {
    describe_melee(world, weapon, out);
    return out;
  }
  out.ranged = true;
  const auto entry = stats::first_primary_verb_properties(world.pack(), def.verbs, def.tools);
  if (!entry) return out;
  const VerbProperties& verb = *entry->second.verb_props;
  out.range = verb.range * world.stats->stat_value(weapon, defs.ranged_weapon_range_multiplier, true);
  const ThingDef* projectile = verb.default_projectile;
  if (combat::ce::has_ammo_user(weapon)) {
    if (const ThingDef* loaded = combat::ce::cur_ammo_projectile(weapon)) {
      projectile = loaded;
    } else if (const ThingDef* selected = combat::ce::selected_ammo_projectile(weapon)) {
      projectile = selected;
    }
  }
  const auto hit = combat::ranged_hit(world, verb, &weapon, projectile);
  if (!hit.type) return out;
  out.armor_penetration = hit.armor_penetration;
  const int burst = mathf::max(verb.burst_shot_count, 1);
  const int cycle = ticks::seconds_to_ticks(verb.warmup_time) +
                    ticks::seconds_to_ticks(world.stats->stat_value(weapon, defs.ranged_weapon_cooldown, true)) +
                    (burst - 1) * verb.ticks_between_burst_shots;
  out.dps = cycle > 0 ? hit.damage * static_cast<float>(burst) * 60.0f / static_cast<float>(cycle) : 0.0f;
  return out;
}

Building* mannable_at(const Pawn& pawn, Cell cell) {
  if (pawn.map == nullptr || !cell.in_bounds(pawn.map->size())) return nullptr;
  Building* turret = pawn.map->edifice_grid()[cell];
  return turret != nullptr && turret->position == cell && turret->mannable && turret->turret &&
         turret->faction == pawn.faction ? turret : nullptr;
}

Building* crewed_turret(const Pawn& pawn) {
  const auto& job = pawn.ai.cur_job;
  if (!job || job->def == nullptr || job->target_a.thing == nullptr ||
      (job->def->def_name != "ManTurret" && job->def->def_name != "ReloadTurret")) return nullptr;
  Building* turret = as_building(*job->target_a.thing);
  return turret != nullptr && turret->spawned && turret->mannable && turret->turret ? turret : nullptr;
}

bool turret_crew_reloading(const World& world, const Pawn& pawn, const Building& turret) {
  if (crewed_turret(pawn) != &turret) return false;
  const Job& job = *pawn.ai.cur_job;
  return job.def->def_name == "ReloadTurret" ||
         (combat::turret_loads_shells(turret) && job.target_b.thing != nullptr &&
          !job.target_b.thing->destroyed && manning_pawn(world, turret) != &pawn);
}

namespace {

Building* actively_manning(const World& world, const Pawn& pawn) {
  Building* turret = crewed_turret(pawn);
  return turret != nullptr && pawn.ai.cur_job->def->def_name == "ManTurret" &&
         manning_pawn(world, *turret) == &pawn ? turret : nullptr;
}

LocalTarget turret_order_target(const World& world, const Pawn& pawn, LocalTarget target) {
  if (target.thing != nullptr || pawn.map == nullptr || !target.cell.in_bounds(pawn.map->size())) return target;
  Building* building = pawn.map->edifice_grid()[target.cell];
  if (building != nullptr && !is_untargetable_power_infrastructure(*building->def) &&
      hostile_to(world, pawn, *building)) {
    return LocalTarget(building);
  }
  for (Thing* thing : pawn.map->thing_grid().things_at(target.cell)) {
    if (as_building(*thing) != nullptr && !is_untargetable_power_infrastructure(*thing->def) &&
        hostile_to(world, pawn, *thing)) {
      return LocalTarget(thing);
    }
  }
  return target;
}

bool has_queued_null_job(const Pawn& pawn) {
  return std::ranges::any_of(pawn.ai.job_queue, [](const QueuedJob& queued) { return queued.null_job(); });
}

}  // namespace

UsableMechanics usable_mechanics(World& world, Pawn& pawn, const Usable& usable) {
  if (usable.kind == UsableKind::WearApparel || usable.kind == UsableKind::UseOutfitStand) {
    UsableMechanics m;
    m.ready = usable_ready(world, pawn, usable);
    m.target_mode = TargetMode::Cell;
    m.is_wear_apparel = usable.kind == UsableKind::WearApparel;
    m.is_use_outfit_stand = usable.kind == UsableKind::UseOutfitStand;
    return m;
  }
  if (usable.kind == UsableKind::ManTurret || usable.kind == UsableKind::TargetTurret) {
    UsableMechanics m;
    m.ready = usable_ready(world, pawn, usable);
    m.target_mode = TargetMode::Cell;
    m.is_man_turret = usable.kind == UsableKind::ManTurret;
    m.is_target_turret = usable.kind == UsableKind::TargetTurret;
    if (Building* turret = m.is_target_turret ? actively_manning(world, pawn) : nullptr) {
      m.range = combat::turret_effective_range(world, *turret);
      m.needs_los = !combat::turret_projectile_overhead(world, *turret);
      m.effects = effect_bit(EffectFamily::Damage);
      if (!m.needs_los) m.effect_radius = 3.0f;
    }
    return m;
  }
  if (usable.kind == UsableKind::SwitchWeapon || usable.kind == UsableKind::Pickup ||
      usable.kind == UsableKind::PickupToInventory) {
    UsableMechanics m;
    m.ready = usable_ready(world, pawn, usable);
    m.target_mode = usable.kind == UsableKind::SwitchWeapon ? TargetMode::Self : TargetMode::Cell;
    m.is_weapon_switch = usable.kind == UsableKind::SwitchWeapon;
    m.is_weapon_pickup = usable.kind == UsableKind::Pickup;
    m.is_pickup_to_inventory = usable.kind == UsableKind::PickupToInventory;
    if (usable.weapon != nullptr) m.weapon = describe_weapon(world, *usable.weapon);
    return m;
  }
  if (usable.kind == UsableKind::FieldTend) {
    // The order's own numbers: the medicine it carries as charges, one
    // treatment's wait (a tend's; build_ability_rows shows the first allowed
    // patient's plan; none for a doctor that cannot tend, whose
    // MedicalTendSpeed may be 0), and no range (the doctor walks to touch the
    // patient, so the mask holds the reachable ones).
    UsableMechanics m;
    m.ready = usable_ready(world, pawn, usable);
    m.uses_charges = true;
    m.charges = detail::carried_medicine(pawn);
    m.max_charges = m.charges;
    if (m.ready) m.warmup_ticks = field_tend_treatment_ticks(world, pawn, FieldTendOrder::Tend);
    m.target_mode = TargetMode::PawnAlly;
    m.effects = effect_bit(EffectFamily::HealOrTend);
    return m;
  }
  if (usable.kind == UsableKind::BeatFire || usable.kind == UsableKind::Carry) {
    // A walk to touch the burning or downed teammate: no warmup (the BeatFire
    // verb's beats have none), no range, no charges.
    UsableMechanics m;
    m.ready = usable_ready(world, pawn, usable);
    const bool beat = usable.kind == UsableKind::BeatFire;
    m.target_mode = beat ? TargetMode::PawnAlly : TargetMode::DualPawnToCell;
    m.effects = effect_bit(beat ? EffectFamily::ExtinguishFire : EffectFamily::CarryDowned);
    return m;
  }
  if (usable.kind == UsableKind::Reload || usable.kind == UsableKind::SwitchAmmo) {
    const Thing& gun = require_ammo_gun(pawn);
    UsableMechanics m;
    m.ready = usable_ready(world, pawn, usable);
    m.target_mode = TargetMode::Self;
    m.is_reload = usable.kind == UsableKind::Reload;
    m.is_ammo_switch = usable.kind == UsableKind::SwitchAmmo;
    // A switch on a gun without a magazine loads the round at once.
    if (combat::ce::has_magazine(world, gun)) m.warmup_ticks = ce_reload_wait_ticks(world, pawn, gun);
    const ThingDef* projectile = m.is_reload ? combat::ce::selected_ammo_projectile(gun)
                                             : round_projectile(gun, *usable.ammo);
    if (projectile != nullptr) m.round_penetration = combat::ce::round_penetration(world, *projectile, &gun);
    return m;
  }
  if (usable.kind == UsableKind::Drug) {
    const DrugInfo info = drug_of(world, pawn, usable);
    UsableMechanics m;
    m.ready = usable_ready(world, pawn, usable);
    m.uses_charges = true;
    m.charges = info.carried_count;
    m.max_charges = info.carried_count;
    m.warmup_ticks = info.ingest_ticks;
    m.is_drug = true;
    m.target_mode = TargetMode::Self;
    m.effects = effect_bit(EffectFamily::Buff);
    return m;
  }
  if (usable.kind == UsableKind::Pack) {
    const combat::PackInfo info = pack_of(world, pawn, usable);
    UsableMechanics m;
    m.ready = usable_ready(world, pawn, usable);
    m.uses_charges = info.max_charges > 0;
    m.charges = info.charges_left;
    m.max_charges = info.max_charges;
    m.warmup_ticks = info.warmup_ticks;
    m.range = info.range;
    m.effect_radius = info.effect_radius;
    m.needs_los = info.needs_line_of_sight;
    m.target_mode = pack_target_mode(info.target_mode);
    m.effects = pack_effects(info.effect);
    return m;
  }
  const AbilityState& ability = ability_of(pawn, usable);
  const AbilityDef& def = *ability.def;
  UsableMechanics m;
  m.ready = usable_ready(world, pawn, usable);
  m.cooldown_ticks_left = combat::on_cooldown(ability) ? combat::cooldown_ticks_remaining(world, ability) : 0;
  m.uses_charges = combat::uses_charges(ability);
  m.charges = ability.charges;
  m.max_charges = ability.max_charges;
  m.warmup_ticks = combat::warmup_ticks(world, pawn, ability);
  m.range = combat::effective_range(world, pawn, ability);
  m.effect_radius = ability_blast_radius(def, def.effect_radius());
  m.needs_los = def.verb().require_line_of_sight;
  m.psyfocus_cost = combat::final_psyfocus_cost(ability, LocalTarget::invalid());
  m.entropy_gain = def.entropy_gain();
  m.effect_duration_ticks = mathf::round_to_int(combat::effect_duration_seconds(world, pawn, def) * 60.0f);
  m.target_mode = ability_target_mode(def);
  // Every family: a v2 or v3_ce row shows v2's columns only, and an ability
  // with only v4's (Coagulate) is no row there.
  m.effects = ability_effects(def, UsableSet::V4);
  for (const Poly<AbilityCompProperties>& comp : def.comps) {
    if (comp->comp == AbilityCompClass::HemogenCost) {
      m.hemogen_cost += comp->as<CompProperties_AbilityHemogenCost>()->hemogen_cost;
    }
  }
  return m;
}

std::string_view usable_kind_name(UsableKind kind) {
  switch (kind) {
    case UsableKind::Ability: return "ability";
    case UsableKind::Pack: return "pack";
    case UsableKind::Drug: return "drug";
    case UsableKind::Reload: return "reload";
    case UsableKind::SwitchAmmo: return "switch_ammo";
    case UsableKind::FieldTend: return "field_tend";
    case UsableKind::BeatFire: return "beat_fire";
    case UsableKind::Carry: return "carry";
    case UsableKind::SwitchWeapon: return "switch_weapon";
    case UsableKind::Pickup: return "pickup";
    case UsableKind::PickupToInventory: return "pickup_inventory";
    case UsableKind::ManTurret: return "man_turret";
    case UsableKind::TargetTurret: return "target_turret";
    case UsableKind::WearApparel: return "wear_apparel";
    case UsableKind::UseOutfitStand: return "use_outfit_stand";
  }
  throw std::logic_error("unknown usable kind");
}

std::string usable_def_name(World& world, const Pawn& pawn, const Usable& usable, LocalTarget target) {
  if (usable.kind == UsableKind::FieldTend) {
    const Pawn* patient = target.thing != nullptr ? as_pawn(*target.thing) : nullptr;
    if (patient == nullptr) throw std::invalid_argument("a field tend's target is a pawn");
    const std::optional<FieldTendPlan> plan = field_tend_plan(world, pawn, *patient);
    return plan.has_value() && plan->medicine != nullptr ? plan->medicine->def->def_name : std::string();
  }
  if (usable.kind == UsableKind::BeatFire || usable.kind == UsableKind::Carry) return {};
  if (usable.kind == UsableKind::Pickup || usable.kind == UsableKind::PickupToInventory) {
    const Thing* weapon = target.thing != nullptr ? target.thing : weapon_at(world, target.cell);
    return weapon != nullptr ? weapon->def->def_name : std::string();
  }
  if (usable.kind == UsableKind::WearApparel) {
    const Thing* apparel = target.thing != nullptr ? target.thing : apparel_at(world, target.cell);
    return apparel != nullptr ? apparel->def->def_name : std::string();
  }
  if (usable.kind == UsableKind::UseOutfitStand) {
    const Thing* stand = target.thing != nullptr ? target.thing : outfit_stand_at(world.map(), target.cell);
    return stand != nullptr ? stand->def->def_name : std::string();
  }
  return usable_def_name(pawn, usable);
}

bool usable_def_reads_target(UsableKind kind) {
  return kind == UsableKind::FieldTend || kind == UsableKind::BeatFire || kind == UsableKind::Carry ||
         kind == UsableKind::Pickup || kind == UsableKind::PickupToInventory || kind == UsableKind::WearApparel ||
         kind == UsableKind::UseOutfitStand;
}

std::string usable_def_name(const Pawn& pawn, const Usable& usable) {
  if (usable.kind == UsableKind::ManTurret || usable.kind == UsableKind::TargetTurret) {
    return std::string(usable_kind_name(usable.kind));
  }
  if (usable_def_reads_target(usable.kind)) {
    throw std::invalid_argument("the def of a drafted order or a pick-up reads its target");
  }
  if (usable.kind == UsableKind::SwitchWeapon) return usable.weapon->def->def_name;
  if (usable.kind == UsableKind::Drug) return usable.drug->def_name;
  if (usable.kind == UsableKind::Reload) return require_ammo_gun(pawn).def->def_name;
  if (usable.kind == UsableKind::SwitchAmmo) return usable.ammo->def_name;
  if (usable.kind == UsableKind::Pack) {
    const Thing* apparel = combat::apparel_of_verb(pawn, usable.verb);
    if (apparel == nullptr) throw std::invalid_argument(describe(pawn) + " wears no such pack");
    return apparel->def->def_name;
  }
  return ability_of(pawn, usable).def->def_name;
}

bool usable_ready(World& world, Pawn& pawn, const Usable& usable) {
  if (orders_nothing(pawn)) return false;
  if (usable.kind == UsableKind::ManTurret) return race_props(pawn).tool_user();
  if (usable.kind == UsableKind::TargetTurret) return actively_manning(world, pawn) != nullptr;
  if (usable.kind == UsableKind::WearApparel) {
    return gear_user_refusal(world, pawn) == GearOrderRefusal::None;
  }
  if (usable.kind == UsableKind::UseOutfitStand) {
    return gear_user_refusal(world, pawn) == GearOrderRefusal::None && is_colonist(world, pawn);
  }
  // The user's checks come first in each query; an invalid target fails only
  // after them. Every check of a drug's query and of the ammunition options
  // reads only the user. Beating a fire and carrying check the pawn, then
  // refuse it as its own target: a pawn refused only as its own target
  // passes every check of its own. The field tend's Doctor work type check
  // follows the patient's in the float menu's order; field_tend_doctor_refusal
  // asks it with the doctor's.
  if (usable.kind == UsableKind::FieldTend) return field_tend_doctor_refusal(world, pawn) == TendRefusal::None;
  if (usable.kind == UsableKind::BeatFire) return beat_fire_refusal(world, pawn, pawn) == BeatFireRefusal::SelfTarget;
  if (usable.kind == UsableKind::Carry) return carry_refusal(world, pawn, pawn) == CarryRefusal::SelfTarget;
  // A switch reads only the pawn and its carried weapon; a pick-up's user
  // checks come before any on the weapon.
  if (usable.kind == UsableKind::SwitchWeapon) {
    return switch_weapon_refusal(world, pawn, *usable.weapon) == WeaponOrderRefusal::None;
  }
  if (usable.kind == UsableKind::Pickup) return equip_user_refusal(world, pawn) == WeaponOrderRefusal::None;
  if (usable.kind == UsableKind::PickupToInventory) {
    return pick_up_user_refusal(world, pawn) == WeaponOrderRefusal::None;
  }
  if (usable.kind == UsableKind::Drug) return drug_use_refusal(world, pawn, *usable.drug) == DrugRefusal::None;
  if (usable.kind == UsableKind::Reload || usable.kind == UsableKind::SwitchAmmo) {
    return ammo_usable_ready(world, pawn, usable);
  }
  if (usable.kind == UsableKind::Pack) {
    return !pack_user_refusal(combat::pack_use_refusal(world, pawn, usable.verb, LocalTarget::invalid()));
  }
  if (has_queued_null_job(pawn)) return false;
  return !caster_refusal(combat::cast_refusal(world, pawn, usable.id, LocalTarget::invalid()));
}

bool usable_needs_destination(const Pawn& pawn, const Usable& usable) {
  if (usable.kind == UsableKind::Carry) return true;
  return usable.kind == UsableKind::Ability && combat::needs_destination(ability_of(pawn, usable));
}

namespace {

// The pawn a drafted order targets; null for a cell or another thing.
Pawn* target_pawn(LocalTarget target) { return target.thing != nullptr ? as_pawn(*target.thing) : nullptr; }

// The weapon a pick-up targets: the thing, or the weapon lying on the cell.
Thing* target_weapon(const World& world, LocalTarget target) {
  if (!target.is_valid()) return nullptr;
  return target.thing != nullptr ? target.thing : weapon_at(world, target.cell);
}

// The apparel a Wear order targets and the stand a swap targets: the thing,
// or what lies or stands on the cell.
Thing* target_apparel(const World& world, LocalTarget target) {
  if (!target.is_valid()) return nullptr;
  return target.thing != nullptr ? target.thing : apparel_at(world, target.cell);
}

Building* target_stand(const World& world, LocalTarget target) {
  if (!target.is_valid()) return nullptr;
  if (target.thing != nullptr) {
    Building* stand = as_building(*target.thing);
    return stand != nullptr && stand->outfit_stand.has_value() ? stand : nullptr;
  }
  return outfit_stand_at(world.map(), target.cell);
}

}  // namespace

bool usable_legal(World& world, Pawn& pawn, const Usable& usable, LocalTarget target, LocalTarget destination) {
  if (orders_nothing(pawn)) return false;
  if (usable.kind == UsableKind::ManTurret) {
    Building* turret = target.thing == nullptr ? mannable_at(pawn, target.cell) : nullptr;
    return turret != nullptr && can_man_turret(world, pawn, *turret) && turret_has_supply(world, pawn, *turret);
  }
  if (usable.kind == UsableKind::TargetTurret) {
    Building* turret = actively_manning(world, pawn);
    if (turret == nullptr || !can_crew_turret(world, pawn, *turret)) return false;
    const LocalTarget order = turret_order_target(world, pawn, target);
    if (const Thing* thing = order.thing) {
      if (is_untargetable_power_infrastructure(*thing->def) || !hostile_to(world, pawn, *thing)) return false;
      const Pawn* victim = as_pawn(*thing);
      if (victim != nullptr && (victim->downed() || victim->dead())) return false;
    } else if (!combat::turret_projectile_overhead(world, *turret)) {
      return false;
    }
    return combat::turret_can_target(world, *turret, order);
  }
  if (usable.kind == UsableKind::SwitchWeapon) {
    return target.thing == &pawn && switch_weapon_refusal(world, pawn, *usable.weapon) == WeaponOrderRefusal::None;
  }
  if (usable.kind == UsableKind::WearApparel) {
    const Thing* apparel = target_apparel(world, target);
    return apparel != nullptr && wear_refusal(world, pawn, *apparel) == GearOrderRefusal::None;
  }
  if (usable.kind == UsableKind::UseOutfitStand) {
    const Building* stand = target_stand(world, target);
    return stand != nullptr && use_outfit_stand_refusal(world, pawn, *stand) == GearOrderRefusal::None;
  }
  if (usable.kind == UsableKind::Pickup || usable.kind == UsableKind::PickupToInventory) {
    const Thing* weapon = target_weapon(world, target);
    if (weapon == nullptr) return false;
    return (usable.kind == UsableKind::Pickup ? equip_refusal(world, pawn, *weapon)
                                              : pick_up_refusal(world, pawn, *weapon)) == WeaponOrderRefusal::None;
  }
  if (usable.kind == UsableKind::FieldTend) {
    const Pawn* patient = target_pawn(target);
    return patient != nullptr && field_tend_refusal(world, pawn, *patient) == TendRefusal::None;
  }
  if (usable.kind == UsableKind::BeatFire) {
    const Pawn* burning = target_pawn(target);
    return burning != nullptr && beat_fire_refusal(world, pawn, *burning) == BeatFireRefusal::None;
  }
  if (usable.kind == UsableKind::Carry) {
    const Pawn* takee = target_pawn(target);
    return takee != nullptr && destination.is_valid() && destination.thing == nullptr &&
           carry_to_cell_refusal(world, pawn, *takee, destination.cell) == CarryRefusal::None;
  }
  if (usable.kind == UsableKind::Drug) {
    return target.thing == &pawn && drug_use_refusal(world, pawn, *usable.drug) == DrugRefusal::None;
  }
  if (usable.kind == UsableKind::Reload || usable.kind == UsableKind::SwitchAmmo) {
    return target.thing == &pawn && ammo_usable_ready(world, pawn, usable);
  }
  if (usable.kind == UsableKind::Pack) {
    return combat::pack_use_refusal(world, pawn, usable.verb, target) == combat::PackRefusal::None;
  }
  if (has_queued_null_job(pawn)) return false;
  return combat::cast_refusal(world, pawn, usable.id, target, destination) == combat::CastRefusal::None;
}

bool usable_target_legal(World& world, Pawn& pawn, const Usable& usable, LocalTarget target) {
  if (orders_nothing(pawn)) return false;
  if (usable.kind == UsableKind::Carry) {
    const Pawn* takee = target_pawn(target);
    return takee != nullptr && carry_refusal(world, pawn, *takee) == CarryRefusal::None;
  }
  if (usable.kind != UsableKind::Ability) return usable_legal(world, pawn, usable, target);
  if (has_queued_null_job(pawn)) return false;
  const combat::CastRefusal refusal = combat::cast_refusal(world, pawn, usable.id, target, LocalTarget::invalid());
  return refusal == combat::CastRefusal::None || refusal == combat::CastRefusal::InvalidDestination;
}

int usable_warmup_at(World& world, Pawn& pawn, const Usable& usable, const UsableMechanics& mechanics,
                     LocalTarget target) {
  if (usable.kind != UsableKind::FieldTend) return mechanics.warmup_ticks;
  const Pawn* patient = target_pawn(target);
  if (patient == nullptr) throw std::invalid_argument("a field tend's target is a pawn");
  const std::optional<FieldTendPlan> plan = field_tend_plan(world, pawn, *patient);
  if (!plan.has_value()) throw std::invalid_argument(describe(pawn) + " may not tend " + describe(*patient));
  return plan->treatment_ticks;
}

bool use_usable(World& world, AiContext& ai, Pawn& pawn, const Usable& usable, LocalTarget target,
                LocalTarget destination, ExternalController* control) {
  if (usable.kind == UsableKind::ManTurret || usable.kind == UsableKind::TargetTurret ||
      (control != nullptr && pawn.ai.intent.kind == IntentKind::ManTurret)) {
    if (!usable_legal(world, pawn, usable, target, destination)) return false;
    if (usable.kind == UsableKind::ManTurret) {
      if (control == nullptr) return false;
      if (on_gear_job(pawn)) end_current_job(world, ai, pawn, JobCondition::InterruptForced);
      Building& turret = *mannable_at(pawn, target.cell);
      if (control->set_intent(world, ai, pawn, {IntentKind::ManTurret, LocalTarget(&turret), {}})) {
        check_for_job_override(world, ai, pawn);
      }
      return true;
    }
    if (usable.kind == UsableKind::TargetTurret) {
      Building& turret = *actively_manning(world, pawn);
      return combat::order_turret_attack(world, turret, turret_order_target(world, pawn, target));
    }
    control->set_intent(world, ai, pawn, {IntentKind::Idle, {}, {}});
  }
  // The gear orders: each order's own entry point runs its query again.
  if (usable.kind == UsableKind::WearApparel) {
    Thing* apparel = target_apparel(world, target);
    return apparel != nullptr && order_wear(world, ai, pawn, *apparel) == GearOrderRefusal::None;
  }
  if (usable.kind == UsableKind::UseOutfitStand) {
    Building* stand = target_stand(world, target);
    return stand != nullptr && order_use_outfit_stand(world, ai, pawn, *stand) == GearOrderRefusal::None;
  }
  // The weapon orders: each order's own entry point runs its query again.
  if (usable.kind == UsableKind::SwitchWeapon) {
    if (!usable_legal(world, pawn, usable, target)) return false;
    return order_switch_weapon(world, ai, pawn, *usable.weapon) == WeaponOrderRefusal::None;
  }
  if (usable.kind == UsableKind::Pickup || usable.kind == UsableKind::PickupToInventory) {
    if (!usable_legal(world, pawn, usable, target)) return false;
    Thing* weapon = target_weapon(world, target);
    return (usable.kind == UsableKind::Pickup ? order_equip(world, ai, pawn, *weapon)
                                              : order_pick_up(world, ai, pawn, *weapon)) == WeaponOrderRefusal::None;
  }
  // The drafted orders: each order's own entry point runs its query first.
  if (usable.kind == UsableKind::FieldTend || usable.kind == UsableKind::BeatFire ||
      usable.kind == UsableKind::Carry) {
    if (!usable_legal(world, pawn, usable, target, destination)) return false;
    Pawn& other = *target_pawn(target);
    if (usable.kind == UsableKind::FieldTend) return order_field_tend(world, ai, pawn, other) == TendRefusal::None;
    if (usable.kind == UsableKind::BeatFire) return order_beat_fire(world, ai, pawn, other) == BeatFireRefusal::None;
    if (control != nullptr && pawn.ai.intent.kind != IntentKind::Native) {
      control->set_intent(world, ai, pawn, {IntentKind::Idle, {}, {}});
    }
    return carry_to_cell(world, ai, pawn, other, destination.cell) == CarryRefusal::None;
  }
  if (usable.kind == UsableKind::Reload || usable.kind == UsableKind::SwitchAmmo) {
    // Command_Reload's options act at once: the reload (CompAmmoUser.TryStartReload)
    // and the switch (SetAmmoType, then the reload with autoReloadOnChangeAmmo).
    if (!usable_legal(world, pawn, usable, target)) return false;
    Thing& gun = require_ammo_gun(pawn);
    if (usable.kind == UsableKind::Reload) {
      combat::ce::try_start_reload(world, gun);
      return true;
    }
    return combat::ce::switch_ammo(world, pawn, *usable.ammo);
  }
  Command command;
  command.kind = CommandKind::UseAbility;
  command.target = target;
  if (usable.kind == UsableKind::Drug) {
    command.drug = usable.drug;
  } else if (usable.kind == UsableKind::Pack) {
    command.verb = usable.verb;
  } else {
    command.ability = usable.id;
    command.destination = destination;
  }
  return apply_command(world, ai, pawn, command);
}

}  // namespace rwsim::env
