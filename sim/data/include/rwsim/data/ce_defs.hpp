#pragma once

// Combat Extended's def classes (CE 1.6.7.4.0, Source/CombatExtended), each with
// the C# fields in declaration order and their defaults:
//
// - the def types RWSIM_CE_PACK_DEF_TYPES registers (data/ce_def_fwd.hpp):
//   AmmoCategoryDef, AmmoSetDef, BipodCategoryDef, BodyShapeDef, and the
//   vanilla GameSetupStepDef for CE's default explosion falloff curve;
// - the own fields of CE's subclasses of classes the simulator binds by value,
//   which the vanilla struct holds when the XML's Class names the subclass
//   (FieldBinder::subclass): AmmoDef in ThingDef::ammo, VerbPropertiesCE in
//   VerbProperties::ce, ToolCE in Tool::ce, ProjectilePropertiesCE in
//   ProjectileProperties::ce, GasPropertiesCE in GasProperties::ce;
// - the DefModExtension classes the CE rules read, in Def::mod_extensions
//   (Def::mod_extension<T>()).
//
// CE's comp properties are in data/ce_comp_properties.hpp. A consumer reading a
// CE member includes this header; the vanilla headers only forward-declare the
// subclass parts.

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "rwsim/core/ranges.hpp"
#include "rwsim/core/simple_curve.hpp"
#include "rwsim/data/ce_comp_properties.hpp"
#include "rwsim/data/ce_def_fwd.hpp"
#include "rwsim/data/common_enums.hpp"
#include "rwsim/data/def.hpp"
#include "rwsim/data/enum_util.hpp"
#include "rwsim/data/recipe_defs.hpp"
#include "rwsim/data/verb_properties.hpp"

namespace rwsim {

class BindContext;
class Json;
struct BodyPartDef;
struct BodyPartGroupDef;
struct DamageDef;
struct FactionDef;
struct HediffDef;
struct MentalStateDef;
struct StatDef;

// CombatExtended.RecoilPattern.
RWSIM_ENUM(RecoilPattern, None, Regular, Mounted)

// ---------------------------------------------------------------------------
// Def types.

// CombatExtended.AmmoCategoryDef: a kind of round (FMJ, AP, HP, ...).
struct AmmoCategoryDef : Def {
  static constexpr std::string_view kTypeName = "AmmoCategoryDef";

  bool advanced = false;

  template <class B>
  void bind(B& b) {
    Def::bind(b);
    b.field("advanced", advanced);
    b.ignore({"labelShort"});
  }
};

// CombatExtended.AmmoLink, written <AmmoDefName>ProjectileDefName</AmmoDefName>
// (AmmoLink.LoadDataFromXmlCustom): a round of the set and the projectile it
// fires. ammo names an AmmoDef, a ThingDef whose ammo part is set.
struct AmmoLink {
  static constexpr KeyedElement kKeyed{"ammo", "projectile"};

  const ThingDef* ammo = nullptr;
  const ThingDef* projectile = nullptr;

  template <class B>
  void bind(B& b) {
    b.field("ammo", ammo);
    b.field("projectile", projectile);
  }
};

// CombatExtended.AmmoSetDef: the rounds a weapon (CompProperties_AmmoUser.ammoSet)
// can load.
struct AmmoSetDef : Def {
  static constexpr std::string_view kTypeName = "AmmoSetDef";

  std::vector<AmmoLink> ammo_types;
  bool is_mortar_ammo_set = false;
  const AmmoSetDef* similar_to = nullptr;
  int ammo_consumed_per_shot = 1;

  template <class B>
  void bind(B& b) {
    Def::bind(b);
    b.field("ammoTypes", ammo_types);
    b.field("isMortarAmmoSet", is_mortar_ammo_set);
    b.field("similarTo", similar_to);
    b.field("ammoConsumedPerShot", ammo_consumed_per_shot);
  }
};

// CombatExtended.BipodCategoryDef: the bipod a weapon tagged bipod_id gets
// (Bipod_Injector, at startup) and its set-up multipliers.
struct BipodCategoryDef : Def {
  static constexpr std::string_view kTypeName = "BipodCategoryDef";

  std::string bipod_id = "Bipod_Undefined";
  int ad_range = 0;
  int setuptime = 240;
  float recoil_mult_setup = 1.0f;
  float recoil_mult_not_setup = 1.0f;
  float warmup_mult_setup = 1.0f;
  float warmup_mult_not_setup = 1.0f;
  float sway_mult = 1.0f;
  float sway_penalty = 1.0f;
  AimMode autoset_mode = AimMode::SuppressFire;
  bool use_auto_set_mode = true;

  template <class B>
  void bind(B& b) {
    Def::bind(b);
    b.field("bipod_id", bipod_id);
    b.field("ad_Range", ad_range);
    b.field("setuptime", setuptime);
    b.field("recoil_mult_setup", recoil_mult_setup);
    b.field("recoil_mult_NOT_setup", recoil_mult_not_setup);
    b.field("warmup_mult_setup", warmup_mult_setup);
    b.field("warmup_mult_NOT_setup", warmup_mult_not_setup);
    b.field("swayMult", sway_mult);
    b.field("swayPenalty", sway_penalty);
    b.field("autosetMode", autoset_mode);
    b.field("useAutoSetMode", use_auto_set_mode);
    b.ignore({"logColor"});
  }
};

// CombatExtended.BodyShapeDef: a body's width and height, standing and lying,
// as fractions of its size (CollisionVertical).
struct BodyShapeDef : Def {
  static constexpr std::string_view kTypeName = "BodyShapeDef";

  float width = 1.0f;
  float width_laying = 1.0f;
  float height = 1.0f;
  float height_laying = 1.0f;

  template <class B>
  void bind(B& b) {
    Def::bind(b);
    b.field("width", width);
    b.field("widthLaying", width_laying);
    b.field("height", height);
    b.field("heightLaying", height_laying);
  }
};

// Verse.GameSetupStep, the work a GameSetupStepDef runs when a game is made
// or loaded. The vanilla steps (grids, components, tile elements) have no
// fields; Combat Extended's GameSetupStep_ExplosionCurve carries
// ExplosionCE.defaultCurve, which its GenerateFresh and GenerateFromScribe set.
struct GameSetupStep : PolyBase {
  static constexpr std::string_view kClassName = "GameSetupStep";
  using PolyRoot = GameSetupStep;

  template <class B>
  void bind(B&) {}
};

struct GameSetupStep_Grids final : GameSetupStep {
  static constexpr std::string_view kClassName = "GameSetupStep_Grids";
};

struct GameSetupStep_Components final : GameSetupStep {
  static constexpr std::string_view kClassName = "GameSetupStep_Components";
};

struct GameSetupStep_TileElementsCore final : GameSetupStep {
  static constexpr std::string_view kClassName = "GameSetupStep_TileElementsCore";
};

struct GameSetupStep_TileElementsOdyssey final : GameSetupStep {
  static constexpr std::string_view kClassName = "GameSetupStep_TileElementsOdyssey";
};

// CombatExtended.GameSetupStep_ExplosionCurve: the damage and penetration
// falloff of an explosion by its distance from the centre, for an
// ExplosionCE whose projectile names no explosionFalloffCurve.
struct GameSetupStep_ExplosionCurve final : GameSetupStep {
  static constexpr std::string_view kClassName = "GameSetupStep_ExplosionCurve";

  SimpleCurve default_explosion_falloff_curve;

  template <class B>
  void bind(B& b) {
    b.field("defaultExplosionFalloffCurve", default_explosion_falloff_curve);
  }
};

template <>
struct PolyClasses<GameSetupStep> {
  using type = TypeList<GameSetupStep, GameSetupStep_Grids, GameSetupStep_Components, GameSetupStep_TileElementsCore,
                        GameSetupStep_TileElementsOdyssey, GameSetupStep_ExplosionCurve>;
};

// Verse.GameSetupStepDef, a vanilla def type the Combat Extended overlay
// registers (the vanilla pack skips it): CE's CE_ExplosionFalloffCurve is the
// only one whose step a fight reads.
struct GameSetupStepDef : Def {
  static constexpr std::string_view kTypeName = "GameSetupStepDef";

  float order = 0.0f;
  bool execute_after_world_setup = false;
  Poly<GameSetupStep> setup_step;

  template <class B>
  void bind(B& b) {
    Def::bind(b);
    b.field("order", order);
    b.field("executeAfterWorldSetup", execute_after_world_setup);
    b.field("setupStep", setup_step);
  }
};

// ---------------------------------------------------------------------------
// The own fields of CE's subclasses of classes bound by value.

// CombatExtended.AmmoDef, a ThingDef: a round, its category and what it does
// when it cooks off.
struct AmmoDef : PolyBase {
  static constexpr std::string_view kClassName = "AmmoDef";
  using PolyRoot = AmmoDef;

  const AmmoCategoryDef* ammo_class = nullptr;
  int default_ammo_count = 1;
  float cook_off_speed = 1.0f;
  // AmmoInjector.Inject turns it off for the ammo the weapons use while the
  // ammo system is on (tools/defs/ce_startup.py); pawn generation skips a
  // hidden round (LoadoutPropertiesExtension.LoadWeaponWithRandAmmo).
  bool menu_hidden = false;
  const ThingDef* cook_off_projectile = nullptr;
  const ThingDef* detonate_projectile = nullptr;
  bool is_mortar_ammo = false;
  bool spawn_as_siege_ammo = true;
  int ammo_count = 1;
  const ThingDef* partial_unload_ammo_def = nullptr;
  std::vector<std::string> ammo_tags;

  template <class B>
  void bind(B& b) {
    b.field("ammoClass", ammo_class);
    b.field("defaultAmmoCount", default_ammo_count);
    b.field("cookOffSpeed", cook_off_speed);
    b.field("menuHidden", menu_hidden);
    b.field("cookOffProjectile", cook_off_projectile);
    b.field("detonateProjectile", detonate_projectile);
    b.field("isMortarAmmo", is_mortar_ammo);
    b.field("spawnAsSiegeAmmo", spawn_as_siege_ammo);
    b.field("ammoCount", ammo_count);
    b.field("partialUnloadAmmoDef", partial_unload_ammo_def);
    b.field("ammoTags", ammo_tags);
    b.ignore({"cookOffFlashScale", "worldTilesPerTick", "cookOffSound", "cookOffTailSound"});
  }
};

// CombatExtended.Lasers.LaserBeamDefCE, an AmmoDef: a beam's life, push, shield
// damage and fire.
struct LaserBeamDefCE final : AmmoDef {
  static constexpr std::string_view kClassName = "LaserBeamDefCE";

  int lifetime = 30;
  float impulse = 4.0f;
  float beam_width = 1.0f;
  float shield_damage_multiplier = 0.5f;
  float causefire_chance = -1.0f;
  bool can_explode = false;
  bool lightning_beam = false;
  float lightning_variance = 3.0f;
  bool static_lightning = true;
  int arc_count = 1;

  template <class B>
  void bind(B& b) {
    AmmoDef::bind(b);
    b.field("lifetime", lifetime);
    b.field("impulse", impulse);
    b.field("beamWidth", beam_width);
    b.field("shieldDamageMultiplier", shield_damage_multiplier);
    b.field("causefireChance", causefire_chance);
    b.field("canExplode", can_explode);
    b.field("LightningBeam", lightning_beam);
    b.field("LightningVariance", lightning_variance);
    b.field("StaticLightning", static_lightning);
    b.field("ArcCount", arc_count);
    b.ignore({"capSize", "capOverlap", "flickerFrameTime", "seam", "decorations", "explosionEffect",
              "hitLivingEffect", "beamGraphic", "textures"});
  }
};

template <>
struct PolyClasses<AmmoDef> {
  using type = TypeList<AmmoDef, LaserBeamDefCE>;
};

// CombatExtended.VerbPropertiesCE, a VerbProperties: recoil, indirect fire and
// the cover rules of CE's shooting verbs.
struct VerbPropertiesCE : PolyBase {
  static constexpr std::string_view kClassName = "VerbPropertiesCE";
  using PolyRoot = VerbPropertiesCE;

  RecoilPattern recoil_pattern = RecoilPattern::None;
  int ammo_consumed_per_shot_count = 1;
  float recoil_amount = 0.0f;
  float indirect_fire_penalty = 0.0f;
  float circular_error = 0.0f;
  int ticks_to_true_position = 5;
  bool ignore_partial_los_blocker = false;
  bool interruptible_burst = true;
  int min_range_in_cover = -1;
  float min_cover_height = 0.35f;
  std::vector<const ThingDef*> disallowed_projectile_defs;
  bool use_equipment_stat_values = true;

  template <class B>
  void bind(B& b) {
    b.field("recoilPattern", recoil_pattern);
    b.field("ammoConsumedPerShotCount", ammo_consumed_per_shot_count);
    b.field("recoilAmount", recoil_amount);
    b.field("indirectFirePenalty", indirect_fire_penalty);
    b.field("circularError", circular_error);
    b.field("ticksToTruePosition", ticks_to_true_position);
    b.field("ignorePartialLoSBlocker", ignore_partial_los_blocker);
    b.field("interruptibleBurst", interruptible_burst);
    b.field("minRangeInCover", min_range_in_cover);
    b.field("minCoverHeight", min_cover_height);
    b.field("disallowedProjectileDefs", disallowed_projectile_defs);
    b.field("useEquipmentStatValues", use_equipment_stat_values);
    b.ignore({"ejectsCasings"});
  }
};

template <>
struct PolyClasses<VerbPropertiesCE> {
  using type = TypeList<VerbPropertiesCE>;
};

// CombatExtended.ToolCE, a Tool: its sharp (mm RHA) and blunt (MPa) armor
// penetration.
struct ToolCE : PolyBase {
  static constexpr std::string_view kClassName = "ToolCE";
  using PolyRoot = ToolCE;

  float armor_penetration_sharp = 0.0f;
  float armor_penetration_blunt = 0.0f;
  Gender restricted_gender = Gender::None;
  // An AttachmentDef, a ThingDef.
  const ThingDef* required_attachment = nullptr;

  template <class B>
  void bind(B& b) {
    b.field("armorPenetrationSharp", armor_penetration_sharp);
    b.field("armorPenetrationBlunt", armor_penetration_blunt);
    b.field("restrictedGender", restricted_gender);
    b.field("requiredAttachment", required_attachment);
  }
};

template <>
struct PolyClasses<ToolCE> {
  using type = TypeList<ToolCE>;
};

// CombatExtended.SecondaryDamage: damage a projectile deals beside its main
// damage.
struct SecondaryDamage {
  const DamageDef* def = nullptr;
  int amount = 0;
  float chance = 1.0f;
  float shield_damage_multiplier = 1.0f;

  template <class B>
  void bind(B& b) {
    b.field("def", def);
    b.field("amount", amount);
    b.field("chance", chance);
    b.field("shieldDamageMultiplier", shield_damage_multiplier);
  }
};

// CombatExtended.ProjectilePropertiesCE, a ProjectileProperties: ballistics,
// pellets, armor penetration (sharp in mm RHA, blunt in MPa), suppression and
// the fuze and spawn options of CE's projectiles.
struct ProjectilePropertiesCE : PolyBase {
  static constexpr std::string_view kClassName = "ProjectilePropertiesCE";
  using PolyRoot = ProjectilePropertiesCE;

  float speed_gain = 0.0f;
  int fuel_ticks = 0;
  int pellet_count = 1;
  float spread_mult = 1.0f;
  std::vector<SecondaryDamage> secondary_damage;
  bool damage_adjacent_tiles = false;
  float gravity_factor = 1.0f;
  bool is_instant = false;
  bool damage_falloff = true;
  float armor_penetration_sharp = 0.0f;
  float armor_penetration_blunt = 0.0f;
  float recoil_multiplier = 1.0f;
  float recoil_offset = 0.0f;
  float warmup_multiplier = 1.0f;
  float warmup_offset = 0.0f;
  float effective_range_multiplier = 1.0f;
  float effective_range_offset = 0.0f;
  float muzzle_flash_multiplier = 1.0f;
  float muzzle_flash_offset = 0.0f;
  float reload_time_multiplier = 1.0f;
  float suppression_factor = 1.0f;
  float airborne_suppression_factor = 1.0f;
  float danger_factor = 1.0f;
  FloatRange ballistic_coefficient{1.0f, 1.0f};
  FloatRange mass{1.0f, 1.0f};
  FloatRange diameter{1.0f, 1.0f};
  bool detonate_in_space = true;
  std::optional<int> tick_to_true_pos;
  int fuze_delay = 2;
  bool hp_penetration = false;
  float hp_penetration_ratio = 1.0f;
  int arming_delay = 0;
  float aim_height_offset = 0.0f;
  float airburst_distance_offset = 0.0f;
  float emp_shield_break_chance = 1.0f;
  float shield_damage_multiplier = 1.0f;
  float collide_distance = 1.0f;
  float impact_chance = 1.0f;
  bool force_mental_state = false;
  const MentalStateDef* mental_state_def = nullptr;
  const FactionDef* faction_def = nullptr;
  std::optional<float> fixed_biological_age;
  std::optional<float> fixed_chronological_age;
  std::optional<FloatRange> exclude_biological_age_range;
  std::optional<FloatRange> biological_age_range;
  FloatRange weapon_deterioration_hp{1.0f, 1.0f};
  float weapon_deterioration_chance = 0.0f;
  const ThingDef* ciws_version = nullptr;
  // A System.Type: the trajectory worker's class name without its namespace.
  std::string trajectory_worker;
  std::string lerp_position;
  SimpleCurve explosion_falloff_curve;
  std::optional<TargetingParameters> target_params;

  // ProjectilePropertiesCE.TickToTruePos: tickToTruePos, else
  // Max(3, CeilToInt(600 / speed)); combat computes it from the base speed.

  template <class B>
  void bind(B& b) {
    b.field("speedGain", speed_gain);
    b.field("fuelTicks", fuel_ticks);
    b.field("pelletCount", pellet_count);
    b.field("spreadMult", spread_mult);
    b.field("secondaryDamage", secondary_damage);
    b.field("damageAdjacentTiles", damage_adjacent_tiles);
    b.field("gravityFactor", gravity_factor);
    b.field("isInstant", is_instant);
    b.field("damageFalloff", damage_falloff);
    b.field("armorPenetrationSharp", armor_penetration_sharp);
    b.field("armorPenetrationBlunt", armor_penetration_blunt);
    b.field("recoilMultiplier", recoil_multiplier);
    b.field("recoilOffset", recoil_offset);
    b.field("warmupMultiplier", warmup_multiplier);
    b.field("warmupOffset", warmup_offset);
    b.field("effectiveRangeMultiplier", effective_range_multiplier);
    b.field("effectiveRangeOffset", effective_range_offset);
    b.field("muzzleFlashMultiplier", muzzle_flash_multiplier);
    b.field("muzzleFlashOffset", muzzle_flash_offset);
    b.field("reloadTimeMultiplier", reload_time_multiplier);
    b.field("suppressionFactor", suppression_factor);
    b.field("airborneSuppressionFactor", airborne_suppression_factor);
    b.field("dangerFactor", danger_factor);
    b.field("ballisticCoefficient", ballistic_coefficient);
    b.field("mass", mass);
    b.field("diameter", diameter);
    b.field("detonateInSpace", detonate_in_space);
    b.field("tickToTruePos", tick_to_true_pos);
    b.field("fuze_delay", fuze_delay);
    b.field("HP_penetration", hp_penetration);
    b.field("HP_penetration_ratio", hp_penetration_ratio);
    b.field("armingDelay", arming_delay);
    b.field("aimHeightOffset", aim_height_offset);
    b.field("airburstDistanceOffset", airburst_distance_offset);
    b.field("empShieldBreakChance", emp_shield_break_chance);
    b.field("shieldDamageMultiplier", shield_damage_multiplier);
    b.field("collideDistance", collide_distance);
    b.field("impactChance", impact_chance);
    b.field("forceMentalState", force_mental_state);
    b.field("mentalStateDef", mental_state_def);
    b.field("factionDef", faction_def);
    b.field("fixedBiologicalAge", fixed_biological_age);
    b.field("fixedChronologicalAge", fixed_chronological_age);
    b.field("excludeBiologicalAgeRange", exclude_biological_age_range);
    b.field("biologicalAgeRange", biological_age_range);
    b.field("weaponDeteriorationHP", weapon_deterioration_hp);
    b.field("weaponDeteriorationChance", weapon_deterioration_chance);
    b.field("CIWSVersion", ciws_version);
    b.type_name("trajectoryWorker", trajectory_worker);
    b.field("lerpPosition", lerp_position);
    b.field("explosionFalloffCurve", explosion_falloff_curve);
    b.field("targetParams", target_params);
    b.ignore({"shellingProps", "dropsCasings", "casingMoteDefname", "casingFilthDefname", "castShadow",
              "detonateMoteDef", "detonateFleckDef", "detonateEffectsScaleOverride", "genericLabelOverride"});
  }
};

template <>
struct PolyClasses<ProjectilePropertiesCE> {
  using type = TypeList<ProjectilePropertiesCE>;
};

// CombatExtended.GasPropertiesCE, a GasProperties: CE smoke's aim penalty.
struct GasPropertiesCE : PolyBase {
  static constexpr std::string_view kClassName = "GasPropertiesCE";
  using PolyRoot = GasPropertiesCE;

  float accuracy_penalty = 0.0f;
  bool block_turret_tracking = false;

  template <class B>
  void bind(B& b) {
    b.field("accuracyPenalty", accuracy_penalty);
    b.field("blockTurretTracking", block_turret_tracking);
  }
};

template <>
struct PolyClasses<GasPropertiesCE> {
  using type = TypeList<GasPropertiesCE>;
};

// ---------------------------------------------------------------------------
// Mod extensions.

// CombatExtended.RacePropertiesExtensionCE: a race's body shape and parrying.
struct RacePropertiesExtensionCE final : DefModExtension {
  static constexpr std::string_view kClassName = "RacePropertiesExtensionCE";

  const BodyShapeDef* body_shape = nullptr;
  bool can_parry = false;
  int max_parry = 1;
  bool override_factors = false;
  float vert_scale = 1.0f;
  float hori_scale = 1.0f;

  template <class B>
  void bind(B& b) {
    b.field("bodyShape", body_shape);
    b.field("canParry", can_parry);
    b.field("maxParry", max_parry);
    b.field("overrideFactors", override_factors);
    b.field("vertScale", vert_scale);
    b.field("horiScale", hori_scale);
  }
};

// CombatExtended.ApparelPartialStat, read by its own loader
// (ApparelPartialStat.LoadDataFromXmlCustom): an optional leading <useStatic>,
// then an element named after the stat holding its value, and the last
// element listing the body parts.
struct ApparelPartialStat {
  const StatDef* stat = nullptr;
  std::vector<const BodyPartDef*> parts;
  float stat_value = 1.0f;
  bool is_stat_value_static = false;

  static ApparelPartialStat load_custom(BindContext& ctx, const Json& value);
};

// CombatExtended.PartialArmorExt: apparel stat values that hold only on some
// body parts.
struct PartialArmorExt final : DefModExtension {
  static constexpr std::string_view kClassName = "PartialArmorExt";

  std::vector<ApparelPartialStat> stats;

  template <class B>
  void bind(B& b) {
    b.field("stats", stats);
  }
};

// CombatExtended.DamageDefExtensionCE.
struct DamageDefExtensionCE final : DefModExtension {
  static constexpr std::string_view kClassName = "DamageDefExtensionCE";

  bool no_damage_on_deflect = false;
  bool harm_only_outside_layers = false;
  bool is_ambient_damage = false;
  bool can_cause_wall_fragmentation = true;
  bool secondary_damage_shield_override = false;
  float shield_damage_multiplier = 1.0f;

  template <class B>
  void bind(B& b) {
    b.field("noDamageOnDeflect", no_damage_on_deflect);
    b.field("harmOnlyOutsideLayers", harm_only_outside_layers);
    b.field("isAmbientDamage", is_ambient_damage);
    b.field("canCauseWallFragmentation", can_cause_wall_fragmentation);
    b.field("secondaryDamageShieldOverride", secondary_damage_shield_override);
    b.field("shieldDamageMultiplier", shield_damage_multiplier);
    b.ignore({"worldDamageMultiplier"});
  }
};

// CombatExtended.AttachmentOption.
struct AttachmentOption {
  FloatRange attachment_count = FloatRange::zero();
  std::vector<std::string> attachment_tags;

  template <class B>
  void bind(B& b) {
    b.field("attachmentCount", attachment_count);
    b.field("attachmentTags", attachment_tags);
  }
};

// CombatExtended.SidearmOption.
struct SidearmOption {
  FloatRange sidearm_money = FloatRange::zero();
  FloatRange magazine_count = FloatRange::zero();
  std::vector<std::string> weapon_tags;
  float generate_chance = 1.0f;
  std::optional<AttachmentOption> attachments;

  template <class B>
  void bind(B& b) {
    b.field("sidearmMoney", sidearm_money);
    b.field("magazineCount", magazine_count);
    b.field("weaponTags", weapon_tags);
    b.field("generateChance", generate_chance);
    b.field("attachments", attachments);
  }
};

// CombatExtended.WeightedAmmoCategory, written <AmmoCategoryName>chance</...>
// (WeightedAmmoCategory.LoadDataFromXmlCustom).
struct WeightedAmmoCategory {
  static constexpr KeyedElement kKeyed{"ammoCategory", "chance"};

  const AmmoCategoryDef* ammo_category = nullptr;
  float chance = 0.0f;

  template <class B>
  void bind(B& b) {
    b.field("ammoCategory", ammo_category);
    b.field("chance", chance);
  }
};

// CombatExtended.LoadoutPropertiesExtension: the magazines, sidearms and shield
// a pawn kind is generated with.
struct LoadoutPropertiesExtension final : DefModExtension {
  static constexpr std::string_view kClassName = "LoadoutPropertiesExtension";

  FloatRange primary_magazine_count = FloatRange::zero();
  std::optional<AttachmentOption> primary_attachments;
  int min_ammo_count = 0;
  FloatRange shield_money = FloatRange::zero();
  std::vector<std::string> shield_tags;
  float shield_chance = 0.0f;
  std::optional<SidearmOption> forced_sidearm;
  std::vector<SidearmOption> sidearms;
  const AmmoCategoryDef* forced_ammo_category = nullptr;
  bool force_shield_material = false;
  std::optional<ThingFilter> shield_material_filter;
  std::vector<WeightedAmmoCategory> weighted_ammo_categories;

  template <class B>
  void bind(B& b) {
    b.field("primaryMagazineCount", primary_magazine_count);
    b.field("primaryAttachments", primary_attachments);
    b.field("minAmmoCount", min_ammo_count);
    b.field("shieldMoney", shield_money);
    b.field("shieldTags", shield_tags);
    b.field("shieldChance", shield_chance);
    b.field("forcedSidearm", forced_sidearm);
    b.field("sidearms", sidearms);
    b.field("forcedAmmoCategory", forced_ammo_category);
    b.field("forceShieldMaterial", force_shield_material);
    b.field("shieldMaterialFilter", shield_material_filter);
    b.field("weightedAmmoCategories", weighted_ammo_categories);
  }
};

// CombatExtended.ApparelDefExtension.
struct ApparelDefExtension final : DefModExtension {
  static constexpr std::string_view kClassName = "ApparelDefExtension";

  bool is_radio_pack = false;
  bool is_soft_armor = false;
  bool is_backpack = false;
  bool is_webbing = false;

  template <class B>
  void bind(B& b) {
    b.field("isRadioPack", is_radio_pack);
    b.field("isSoftArmor", is_soft_armor);
    b.field("isBackpack", is_backpack);
    b.field("isWebbing", is_webbing);
  }
};

// CombatExtended.ShieldDefExtension: the body part groups a shield covers,
// standing and crouching.
struct ShieldDefExtension final : DefModExtension {
  static constexpr std::string_view kClassName = "ShieldDefExtension";

  std::vector<const BodyPartGroupDef*> shield_coverage;
  std::vector<const BodyPartGroupDef*> crouch_coverage;

  template <class B>
  void bind(B& b) {
    b.field("shieldCoverage", shield_coverage);
    b.field("crouchCoverage", crouch_coverage);
    b.ignore({"drawAsTall"});
  }
};

// CombatExtended.ModExtensionMeleeToolPenetration (on a ToolCapacityDef).
struct ModExtensionMeleeToolPenetration final : DefModExtension {
  static constexpr std::string_view kClassName = "ModExtensionMeleeToolPenetration";

  bool can_hit_internal = false;

  template <class B>
  void bind(B& b) {
    b.field("canHitInternal", can_hit_internal);
  }
};

// CombatExtended.ApparelLayerExtension (on an ApparelLayerDef).
struct ApparelLayerExtension final : DefModExtension {
  static constexpr std::string_view kClassName = "ApparelLayerExtension";

  bool is_headwear = false;

  template <class B>
  void bind(B& b) {
    b.field("IsHeadwear", is_headwear);
  }
};

// CombatExtended.JobDefExtensionCE: a job a pawn does crouched.
struct JobDefExtensionCE final : DefModExtension {
  static constexpr std::string_view kClassName = "JobDefExtensionCE";

  bool is_crouch_job = false;

  template <class B>
  void bind(B& b) {
    b.field("isCrouchJob", is_crouch_job);
  }
};

// CombatExtended.StuffToughnessMultiplierExtensionCE (on a stuff ThingDef).
struct StuffToughnessMultiplierExtensionCE final : DefModExtension {
  static constexpr std::string_view kClassName = "StuffToughnessMultiplierExtensionCE";

  float toughness_multiplier = 1.0f;

  template <class B>
  void bind(B& b) {
    b.field("toughnessMultiplier", toughness_multiplier);
  }
};

// CombatExtended.ApparelHediffExtension: the hediff its wearer has.
struct ApparelHediffExtension final : DefModExtension {
  static constexpr std::string_view kClassName = "ApparelHediffExtension";

  const HediffDef* hediff = nullptr;

  template <class B>
  void bind(B& b) {
    b.field("hediff", hediff);
  }
};

// CombatExtended.NonSnapTurretExtension: a turret that turns at a speed and
// weighs its targets by how far it must turn (NonSnapAttackTargetFinder,
// NonSnapTurretExtension.TweakWeight).
struct NonSnapTurretExtension final : DefModExtension {
  static constexpr std::string_view kClassName = "NonSnapTurretExtension";

  float speed = 1.0f;
  float prefered_angle_range = -1.0f;
  float angle_weight_multiplier = 1.0f;
  float min_angle_weight = 0.1f;

  template <class B>
  void bind(B& b) {
    b.field("speed", speed);
    b.field("preferedAngleRange", prefered_angle_range);
    b.field("angleWeightMultiplier", angle_weight_multiplier);
    b.field("minAngleWeight", min_angle_weight);
  }
};

// CombatExtended.FireSpreadExtension: on the Fire def, the numbers CE's fire
// rules use in place of the game's (the HarmonyCE.Harmony_Fire_* patches read
// them through FireSpread.values): spread timing, sparks, wind and the map's
// humidity.
struct FireSpreadExtension final : DefModExtension {
  static constexpr std::string_view kClassName = "FireSpreadExtension";

  int base_spread_ticks = 0;
  int min_spread_ticks = 0;
  float base_growth_per_tick = 0.0f;
  float spread_far_base_chance = 0.0f;
  float fire_size_multiplier = 0.0f;
  float wind_speed_multiplier = 0.0f;
  float max_humidity = 0.0f;
  float humidity_decay_per_tick = 0.0f;
  float humidity_increase_multiplier = 0.0f;
  float flammability_humidity_min = 0.0f;
  float flammability_humidity_half = 0.0f;
  float flammability_humidity_max = 0.0f;

  template <class B>
  void bind(B& b) {
    b.field("baseSpreadTicks", base_spread_ticks);
    b.field("minSpreadTicks", min_spread_ticks);
    b.field("baseGrowthPerTick", base_growth_per_tick);
    b.field("spreadFarBaseChance", spread_far_base_chance);
    b.field("fireSizeMultiplier", fire_size_multiplier);
    b.field("windSpeedMultiplier", wind_speed_multiplier);
    b.field("maxHumidity", max_humidity);
    b.field("humidityDecayPerTick", humidity_decay_per_tick);
    b.field("humidityIncreaseMultiplier", humidity_increase_multiplier);
    b.field("flammabilityHumidityMin", flammability_humidity_min);
    b.field("flammabilityHumidityHalf", flammability_humidity_half);
    b.field("flammabilityHumidityMax", flammability_humidity_max);
  }
};

// CombatExtended.JobDefBipodCancelExtension: on the jobs during which a bipod
// sets up (BipodComp), which CombatExtended.Bipod_Injector.AddJobModExts gives
// every JobDef whose defName contains "Wait" or "wait" (tools/defs/ce_startup.py).
struct JobDefBipodCancelExtension final : DefModExtension {
  static constexpr std::string_view kClassName = "JobDefBipodCancelExtension";

  template <class B>
  void bind(B&) {}
};

// CombatExtended.QualityConditionalModExt: whether StatPart_QualityConditional
// applies the quality factors to the def's stats.
struct QualityConditionalModExt final : DefModExtension {
  static constexpr std::string_view kClassName = "QualityConditionalModExt";

  bool use_quality_mult = true;

  template <class B>
  void bind(B& b) {
    b.field("UseQualityMult", use_quality_mult);
  }
};

// CombatExtended.MedicineFilthExtension (on the medicine ThingDefs): the
// filth JobDriver_Stabilize's finish action leaves around the medic. The sim
// makes no filth; the chance and the count are drawn as the game draws them.
struct MedicineFilthExtension final : DefModExtension {
  static constexpr std::string_view kClassName = "MedicineFilthExtension";

  const ThingDef* filth_def_name = nullptr;
  float filth_spawn_chance = 1.0f;
  IntRange filth_spawn_quantity = IntRange::one();

  template <class B>
  void bind(B& b) {
    b.field("filthDefName", filth_def_name);
    b.field("filthSpawnChance", filth_spawn_chance);
    b.field("filthSpawnQuantity", filth_spawn_quantity);
  }
};

template <>
struct PolyClasses<DefModExtension> {
  using type = TypeList<DefModExtension, RacePropertiesExtensionCE, PartialArmorExt, DamageDefExtensionCE,
                        LoadoutPropertiesExtension, ApparelDefExtension, ShieldDefExtension,
                        ModExtensionMeleeToolPenetration, ApparelLayerExtension, JobDefExtensionCE,
                        StuffToughnessMultiplierExtensionCE, ApparelHediffExtension, NonSnapTurretExtension,
                        FireSpreadExtension, JobDefBipodCancelExtension, QualityConditionalModExt,
                        MedicineFilthExtension>;
};

}  // namespace rwsim
