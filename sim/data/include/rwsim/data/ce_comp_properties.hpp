#pragma once

// Combat Extended's CompProperties subclasses that the CE rules read, each with
// the C# fields in declaration order and their defaults (CE 1.6.7.4.0,
// Source/CombatExtended/CombatExtended/Comps). PolyClasses<CompProperties> in
// data/thing_defs.hpp lists them with the vanilla ones. Their comp classes are
// Combat Extended's, so CompProperties::comp stays ThingCompClass::Other and no
// vanilla comp tick runs them.

#include <optional>
#include <string_view>
#include <vector>

#include "rwsim/core/ranges.hpp"
#include "rwsim/data/ce_def_fwd.hpp"
#include "rwsim/data/common_enums.hpp"
#include "rwsim/data/comp_properties.hpp"
#include "rwsim/data/enum_util.hpp"

namespace rwsim {

struct DamageDef;

// CombatExtended.AimMode (AimedShot 0, SuppressFire 1, Snapshot 2).
RWSIM_ENUM(AimMode, AimedShot, SuppressFire, Snapshot)

// CombatExtended.CompProperties_AmmoUser: a magazine fed from an ammo set.
struct CompProperties_AmmoUser final : CompProperties {
  static constexpr std::string_view kClassName = "CompProperties_AmmoUser";

  int magazine_size = 0;
  int ammo_gen_per_mag_override = 0;
  float reload_time = 1.0f;
  bool reload_one_at_a_time = false;
  bool throw_mote = true;
  const AmmoSetDef* ammo_set = nullptr;
  float loaded_ammo_bulk_factor = 0.0f;

  CompProperties_AmmoUser() { comp_class = "CompAmmoUser"; }

  template <class B>
  void bind(B& b) {
    CompProperties::bind(b);
    b.field("magazineSize", magazine_size);
    b.field("AmmoGenPerMagOverride", ammo_gen_per_mag_override);
    b.field("reloadTime", reload_time);
    b.field("reloadOneAtATime", reload_one_at_a_time);
    b.field("throwMote", throw_mote);
    b.field("ammoSet", ammo_set);
    b.field("loadedAmmoBulkFactor", loaded_ammo_bulk_factor);
  }
};

// CombatExtended.CompProperties_FireModes: the fire and aim modes a weapon offers
// and the ones the AI picks.
struct CompProperties_FireModes final : CompProperties {
  static constexpr std::string_view kClassName = "CompProperties_FireModes";

  int aimed_burst_shot_count = -1;
  bool ai_use_burst_mode = false;
  bool no_single_shot = false;
  bool no_snapshot = false;
  AimMode ai_aim_mode = AimMode::AimedShot;

  CompProperties_FireModes() { comp_class = "CompFireModes"; }

  template <class B>
  void bind(B& b) {
    CompProperties::bind(b);
    b.field("aimedBurstShotCount", aimed_burst_shot_count);
    b.field("aiUseBurstMode", ai_use_burst_mode);
    b.field("noSingleShot", no_single_shot);
    b.field("noSnapshot", no_snapshot);
    b.field("aiAimMode", ai_aim_mode);
  }
};

// CombatExtended.CompProperties_Fragments: the fragments a projectile or an
// explosive thing throws when it explodes.
struct CompProperties_Fragments final : CompProperties {
  static constexpr std::string_view kClassName = "CompProperties_Fragments";

  std::vector<ThingDefCountClass> fragments;
  float frag_speed_factor = 1.0f;
  float frag_shadow_chance = 0.2f;
  FloatRange frag_angle_range{0.5f, 5.0f};
  FloatRange frag_xz_angle_range{0.0f, 360.0f};

  CompProperties_Fragments() { comp_class = "CompFragments"; }

  template <class B>
  void bind(B& b) {
    CompProperties::bind(b);
    b.field("fragments", fragments);
    b.field("fragSpeedFactor", frag_speed_factor);
    b.field("fragShadowChance", frag_shadow_chance);
    b.field("fragAngleRange", frag_angle_range);
    b.field("fragXZAngleRange", frag_xz_angle_range);
  }
};

// CombatExtended.CompProperties_ArmorDurability: armor that wears down as it
// deflects (mechanoids' and other creatures' natural armor).
struct CompProperties_ArmorDurability final : CompProperties {
  static constexpr std::string_view kClassName = "CompProperties_ArmorDurability";

  float durability = 0.0f;
  bool regenerates = false;
  int regen_interval = 0;
  float regen_value = 0.0f;
  bool repairable = false;
  std::vector<ThingDefCountClass> repair_ingredients;
  int repair_time = 0;
  float repair_value = 0.0f;
  bool can_over_heal = false;
  float max_over_heal = 0.0f;
  float min_armor_value_sharp = -1.0f;
  float min_armor_value_blunt = -1.0f;
  float min_armor_value_heat = -1.0f;
  float min_armor_value_electric = -1.0f;
  float min_armor_pct = 0.25f;

  CompProperties_ArmorDurability() { comp_class = "CompArmorDurability"; }

  template <class B>
  void bind(B& b) {
    CompProperties::bind(b);
    b.field("Durability", durability);
    b.field("Regenerates", regenerates);
    b.field("RegenInterval", regen_interval);
    b.field("RegenValue", regen_value);
    b.field("Repairable", repairable);
    b.field("RepairIngredients", repair_ingredients);
    b.field("RepairTime", repair_time);
    b.field("RepairValue", repair_value);
    b.field("CanOverHeal", can_over_heal);
    b.field("MaxOverHeal", max_over_heal);
    b.field("MinArmorValueSharp", min_armor_value_sharp);
    b.field("MinArmorValueBlunt", min_armor_value_blunt);
    b.field("MinArmorValueHeat", min_armor_value_heat);
    b.field("MinArmorValueElectric", min_armor_value_electric);
    b.field("MinArmorPct", min_armor_pct);
  }
};

// CombatExtended.CompProperties_ExplosiveCE: an explosive thing (ammo cooking
// off, a shell) that explodes without the vanilla wick.
struct CompProperties_ExplosiveCE final : CompProperties {
  static constexpr std::string_view kClassName = "CompProperties_ExplosiveCE";

  float damage_amount_base = -1.0f;
  std::vector<ThingDefCountClass> fragments;
  float frag_speed_factor = 1.0f;
  float explosive_radius = 1.9f;
  const DamageDef* explosive_damage_type = nullptr;
  const ThingDef* post_explosion_spawn_thing_def = nullptr;
  float post_explosion_spawn_chance = 0.0f;
  int post_explosion_spawn_thing_count = 1;
  bool apply_damage_to_explosion_cells_neighbors = false;
  const ThingDef* pre_explosion_spawn_thing_def = nullptr;
  float pre_explosion_spawn_chance = 0.0f;
  int pre_explosion_spawn_thing_count = 1;
  const ThingDef* pre_explosion_spawn_single_thing_def = nullptr;
  const ThingDef* post_explosion_spawn_single_thing_def = nullptr;
  bool damage_falloff = true;
  float chance_to_start_fire = 0.0f;
  float screen_shake_factor = 0.0f;
  std::optional<GasType> post_explosion_gas_type;
  std::optional<float> post_explosion_gas_radius_override;
  int post_explosion_gas_amount = 255;

  CompProperties_ExplosiveCE() { comp_class = "CompExplosiveCE"; }

  template <class B>
  void bind(B& b) {
    CompProperties::bind(b);
    b.field("damageAmountBase", damage_amount_base);
    b.field("fragments", fragments);
    b.field("fragSpeedFactor", frag_speed_factor);
    b.field("explosiveRadius", explosive_radius);
    b.field("explosiveDamageType", explosive_damage_type);
    b.field("postExplosionSpawnThingDef", post_explosion_spawn_thing_def);
    b.field("postExplosionSpawnChance", post_explosion_spawn_chance);
    b.field("postExplosionSpawnThingCount", post_explosion_spawn_thing_count);
    b.field("applyDamageToExplosionCellsNeighbors", apply_damage_to_explosion_cells_neighbors);
    b.field("preExplosionSpawnThingDef", pre_explosion_spawn_thing_def);
    b.field("preExplosionSpawnChance", pre_explosion_spawn_chance);
    b.field("preExplosionSpawnThingCount", pre_explosion_spawn_thing_count);
    b.field("preExplosionSpawnSingleThingDef", pre_explosion_spawn_single_thing_def);
    b.field("postExplosionSpawnSingleThingDef", post_explosion_spawn_single_thing_def);
    b.field("damageFalloff", damage_falloff);
    b.field("chanceToStartFire", chance_to_start_fire);
    b.field("screenShakeFactor", screen_shake_factor);
    b.field("postExplosionGasType", post_explosion_gas_type);
    b.field("postExplosionGasRadiusOverride", post_explosion_gas_radius_override);
    b.field("postExplosionGasAmount", post_explosion_gas_amount);
    b.ignore({"explosionSound"});
  }
};

// CombatExtended.CompProperties_Charges: the launch speeds of a weapon that
// fires at several charges (mortars and launchers).
struct CompProperties_Charges final : CompProperties {
  static constexpr std::string_view kClassName = "CompProperties_Charges";

  std::vector<int> charge_speeds;

  CompProperties_Charges() { comp_class = "CompCharges"; }

  template <class B>
  void bind(B& b) {
    CompProperties::bind(b);
    b.field("chargeSpeeds", charge_speeds);
  }
};

// CombatExtended.CompProperties_BipodComp: a gun's bipod, which only
// CombatExtended.Bipod_Injector adds at startup (tools/defs/ce_startup.py), with
// the numbers of the BipodCategoryDef whose bipod_id the gun's weaponTags hold.
struct CompProperties_BipodComp final : CompProperties {
  static constexpr std::string_view kClassName = "CompProperties_BipodComp";

  int additionalrange = 12;
  float recoil_multon = 0.5f;
  float recoil_multoff = 1.0f;
  float warmup_mult = 0.85f;
  float warmup_penalty = 2.0f;
  float sway_mult = 1.0f;
  float sway_penalty = 1.0f;
  int ticks_to_set_up = 60;
  const BipodCategoryDef* cat_def = nullptr;

  CompProperties_BipodComp() { comp_class = "BipodComp"; }

  template <class B>
  void bind(B& b) {
    CompProperties::bind(b);
    b.field("additionalrange", additionalrange);
    b.field("recoilMulton", recoil_multon);
    b.field("recoilMultoff", recoil_multoff);
    b.field("warmupMult", warmup_mult);
    b.field("warmupPenalty", warmup_penalty);
    b.field("swayMult", sway_mult);
    b.field("swayPenalty", sway_penalty);
    b.field("ticksToSetUp", ticks_to_set_up);
    b.field("catDef", cat_def);
  }
};

// CombatExtended.CompProperties_Suppressable: a pawn that suppression reaches.
struct CompProperties_Suppressable final : CompProperties {
  static constexpr std::string_view kClassName = "CompProperties_Suppressable";

  CompProperties_Suppressable() { comp_class = "CompSuppressable"; }

  template <class B>
  void bind(B& b) {
    CompProperties::bind(b);
  }
};

// CombatExtended.CompProperties_Inventory: a pawn whose carried mass and bulk
// CE tracks.
struct CompProperties_Inventory final : CompProperties {
  static constexpr std::string_view kClassName = "CompProperties_Inventory";

  CompProperties_Inventory() { comp_class = "CompInventory"; }

  template <class B>
  void bind(B& b) {
    CompProperties::bind(b);
  }
};

// CombatExtended.CompProperties_TacticalManager: a pawn whose CE AI comps
// (reloading, fire selection, opportunistic switches) it runs.
struct CompProperties_TacticalManager final : CompProperties {
  static constexpr std::string_view kClassName = "CompProperties_TacticalManager";

  CompProperties_TacticalManager() { comp_class = "CompTacticalManager"; }

  template <class B>
  void bind(B& b) {
    CompProperties::bind(b);
  }
};

}  // namespace rwsim
