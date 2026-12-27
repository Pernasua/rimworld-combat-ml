// Combat Extended's def classes (data/ce_defs.hpp, data/ce_comp_properties.hpp):
// their C# defaults, the binder rules they use on a small synthetic pack (a
// subclass's own fields beside its base class's, a custom loader, mod
// extensions), and the real Combat Extended pack set
// (data/packs/vanilla.json with mods/combat_extended.json, built by
// scripts/check.sh): every registered type loads with the CE manifest's counts,
// nothing is left unbound, and well-known defs carry the numbers CE's XML gives
// them (the file named in each case, under the CE reference checkout).

#include <algorithm>
#include <filesystem>
#include <iostream>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "rwsim/core/io.hpp"
#include "rwsim/core/json.hpp"
#include "rwsim/data/ability_defs.hpp"
#include "rwsim/data/bind.hpp"
#include "rwsim/data/body_defs.hpp"
#include "rwsim/data/ce_comp_properties.hpp"
#include "rwsim/data/ce_defs.hpp"
#include "rwsim/data/damage_defs.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/faction_defs.hpp"
#include "rwsim/data/hediff_defs.hpp"
#include "rwsim/data/job_defs.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/need_defs.hpp"
#include "rwsim/data/pawn_kind_defs.hpp"
#include "rwsim/data/recipe_defs.hpp"
#include "rwsim/data/stat_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/data/verb_properties.hpp"
#include "rwsim/test/test.hpp"

using namespace rwsim;

TEST_CASE("CE def types default to the C# field initializers") {
  AmmoCategoryDef category;
  CHECK(!category.advanced);
  AmmoSetDef set;
  CHECK(set.ammo_types.empty());
  CHECK(!set.is_mortar_ammo_set);
  CHECK(set.similar_to == nullptr);
  CHECK_EQ(set.ammo_consumed_per_shot, 1);
  BipodCategoryDef bipod;
  CHECK_EQ(bipod.bipod_id, "Bipod_Undefined");
  CHECK_EQ(bipod.ad_range, 0);
  CHECK_EQ(bipod.setuptime, 240);
  CHECK_EQ(bipod.recoil_mult_setup, 1.0f);
  CHECK_EQ(bipod.warmup_mult_not_setup, 1.0f);
  CHECK_EQ(bipod.sway_penalty, 1.0f);
  CHECK(bipod.autoset_mode == AimMode::SuppressFire);
  CHECK(bipod.use_auto_set_mode);
  BodyShapeDef shape;
  CHECK_EQ(shape.width, 1.0f);
  CHECK_EQ(shape.width_laying, 1.0f);
  CHECK_EQ(shape.height, 1.0f);
  CHECK_EQ(shape.height_laying, 1.0f);
}

TEST_CASE("CE subclass parts default to the C# field initializers") {
  AmmoDef ammo;
  CHECK(ammo.ammo_class == nullptr);
  CHECK_EQ(ammo.default_ammo_count, 1);
  CHECK_EQ(ammo.cook_off_speed, 1.0f);
  CHECK(!ammo.is_mortar_ammo);
  CHECK(ammo.spawn_as_siege_ammo);
  CHECK_EQ(ammo.ammo_count, 1);
  LaserBeamDefCE laser;
  CHECK_EQ(laser.lifetime, 30);
  CHECK_EQ(laser.impulse, 4.0f);
  CHECK_EQ(laser.shield_damage_multiplier, 0.5f);
  CHECK_EQ(laser.causefire_chance, -1.0f);
  CHECK(laser.static_lightning);
  CHECK_EQ(laser.arc_count, 1);

  VerbPropertiesCE verb;
  CHECK(verb.recoil_pattern == RecoilPattern::None);
  CHECK_EQ(verb.ammo_consumed_per_shot_count, 1);
  CHECK_EQ(verb.recoil_amount, 0.0f);
  CHECK_EQ(verb.ticks_to_true_position, 5);
  CHECK(!verb.ignore_partial_los_blocker);
  CHECK(verb.interruptible_burst);
  CHECK_EQ(verb.min_range_in_cover, -1);
  CHECK_EQ(verb.min_cover_height, 0.35f);
  CHECK(verb.use_equipment_stat_values);

  ToolCE tool;
  CHECK_EQ(tool.armor_penetration_sharp, 0.0f);
  CHECK_EQ(tool.armor_penetration_blunt, 0.0f);
  CHECK(tool.restricted_gender == Gender::None);

  ProjectilePropertiesCE projectile;
  CHECK_EQ(projectile.pellet_count, 1);
  CHECK_EQ(projectile.spread_mult, 1.0f);
  CHECK_EQ(projectile.gravity_factor, 1.0f);
  CHECK(projectile.damage_falloff);
  CHECK_EQ(projectile.suppression_factor, 1.0f);
  CHECK_EQ(projectile.airborne_suppression_factor, 1.0f);
  CHECK_EQ(projectile.danger_factor, 1.0f);
  CHECK_EQ(projectile.ballistic_coefficient.min, 1.0f);
  CHECK(projectile.detonate_in_space);
  CHECK(!projectile.tick_to_true_pos.has_value());
  CHECK_EQ(projectile.fuze_delay, 2);
  CHECK_EQ(projectile.hp_penetration_ratio, 1.0f);
  CHECK_EQ(projectile.emp_shield_break_chance, 1.0f);
  CHECK_EQ(projectile.collide_distance, 1.0f);
  CHECK_EQ(projectile.impact_chance, 1.0f);
  CHECK_EQ(projectile.weapon_deterioration_hp.max, 1.0f);
  CHECK(!projectile.target_params.has_value());
  SecondaryDamage secondary;
  CHECK_EQ(secondary.amount, 0);
  CHECK_EQ(secondary.chance, 1.0f);
  CHECK_EQ(secondary.shield_damage_multiplier, 1.0f);

  GasProperties gas;
  CHECK_EQ(gas.expire_seconds.min, 30.0f);
  CHECK_EQ(gas.expire_seconds.max, 30.0f);
  CHECK(gas.ce == nullptr);
  GasPropertiesCE gas_ce;
  CHECK_EQ(gas_ce.accuracy_penalty, 0.0f);
  CHECK(!gas_ce.block_turret_tracking);

  // A vanilla struct holds no CE part until the Class names one.
  CHECK(ThingDef().ammo == nullptr);
  CHECK(VerbProperties().ce == nullptr);
  CHECK(Tool().ce == nullptr);
  CHECK(ProjectileProperties().ce == nullptr);
}

TEST_CASE("CE comp properties and mod extensions default to the C# field initializers") {
  CompProperties_AmmoUser ammo_user;
  CHECK_EQ(ammo_user.comp_class, "CompAmmoUser");
  CHECK_EQ(ammo_user.magazine_size, 0);
  CHECK_EQ(ammo_user.reload_time, 1.0f);
  CHECK(ammo_user.throw_mote);
  CHECK(ammo_user.ammo_set == nullptr);
  CompProperties_FireModes fire_modes;
  CHECK_EQ(fire_modes.comp_class, "CompFireModes");
  CHECK_EQ(fire_modes.aimed_burst_shot_count, -1);
  CHECK(!fire_modes.ai_use_burst_mode);
  CHECK(fire_modes.ai_aim_mode == AimMode::AimedShot);
  CompProperties_Fragments fragments;
  CHECK_EQ(fragments.comp_class, "CompFragments");
  CHECK_EQ(fragments.frag_speed_factor, 1.0f);
  CHECK_EQ(fragments.frag_shadow_chance, 0.2f);
  CHECK_EQ(fragments.frag_angle_range.min, 0.5f);
  CHECK_EQ(fragments.frag_angle_range.max, 5.0f);
  CHECK_EQ(fragments.frag_xz_angle_range.max, 360.0f);
  StatPart_QualityConditional quality_part;
  CHECK(!quality_part.apply_to_negative_values);
  CHECK_EQ(quality_part.factor_awful, 1.0f);
  CHECK_EQ(quality_part.max_gain_normal, 9999999.0f);
  QualityConditionalModExt quality_ext;
  CHECK(quality_ext.use_quality_mult);
  CompProperties_ArmorDurability durability;
  CHECK_EQ(durability.comp_class, "CompArmorDurability");
  CHECK_EQ(durability.min_armor_value_sharp, -1.0f);
  CHECK_EQ(durability.min_armor_pct, 0.25f);
  CompProperties_ExplosiveCE explosive;
  CHECK_EQ(explosive.comp_class, "CompExplosiveCE");
  CHECK_EQ(explosive.damage_amount_base, -1.0f);
  CHECK_EQ(explosive.explosive_radius, 1.9f);
  CHECK(explosive.damage_falloff);
  CHECK_EQ(explosive.post_explosion_gas_amount, 255);
  CompProperties_BipodComp bipod;
  CHECK_EQ(bipod.comp_class, "BipodComp");
  CHECK_EQ(bipod.additionalrange, 12);
  CHECK_EQ(bipod.recoil_multon, 0.5f);
  CHECK_EQ(bipod.recoil_multoff, 1.0f);
  CHECK_EQ(bipod.warmup_mult, 0.85f);
  CHECK_EQ(bipod.warmup_penalty, 2.0f);
  CHECK_EQ(bipod.sway_mult, 1.0f);
  CHECK_EQ(bipod.sway_penalty, 1.0f);
  CHECK_EQ(bipod.ticks_to_set_up, 60);
  CHECK(bipod.cat_def == nullptr);
  CHECK_EQ(CompProperties_Charges().comp_class, "CompCharges");
  CHECK_EQ(CompProperties_Suppressable().comp_class, "CompSuppressable");
  CHECK_EQ(CompProperties_Inventory().comp_class, "CompInventory");
  CHECK_EQ(CompProperties_TacticalManager().comp_class, "CompTacticalManager");

  RacePropertiesExtensionCE race;
  CHECK(race.body_shape == nullptr);
  CHECK(!race.can_parry);
  CHECK_EQ(race.max_parry, 1);
  CHECK_EQ(race.vert_scale, 1.0f);
  CHECK_EQ(race.hori_scale, 1.0f);
  ApparelPartialStat partial;
  CHECK_EQ(partial.stat_value, 1.0f);
  CHECK(!partial.is_stat_value_static);
  DamageDefExtensionCE damage;
  CHECK(damage.can_cause_wall_fragmentation);
  CHECK_EQ(damage.shield_damage_multiplier, 1.0f);
  LoadoutPropertiesExtension loadout;
  CHECK_EQ(loadout.primary_magazine_count.max, 0.0f);
  CHECK_EQ(loadout.min_ammo_count, 0);
  CHECK_EQ(loadout.shield_chance, 0.0f);
  CHECK(!loadout.shield_material_filter.has_value());
  CHECK_EQ(SidearmOption().generate_chance, 1.0f);
  CHECK_EQ(StuffToughnessMultiplierExtensionCE().toughness_multiplier, 1.0f);
  MedicineFilthExtension filth;
  CHECK(filth.filth_def_name == nullptr);
  CHECK_EQ(filth.filth_spawn_chance, 1.0f);
  CHECK_EQ(filth.filth_spawn_quantity.min, 1);
  CHECK_EQ(filth.filth_spawn_quantity.max, 1);
}

namespace {

// Types listed so that ThingDef comes before the types it references: pass 1
// creates every def before pass 2 binds any.
constexpr const char* kCePack = R"json({
  "format": "rwsim-defs-1",
  "game_version": "1.6.test",
  "assembly_version": "1.6.0.0",
  "mods": ["ludeon.rimworld", "ceteam.combatextended"],
  "defs": {
    "ThingDef": [
      {
        "defName": "Gun_Test",
        "@id": "a stray attribute",
        "statBases": {"ArmorRating_Sharp": {"#text": "0.5", "ArmorRating_Sharp": "6"}},
        "verbs": [
          {"@Class": "CombatExtended.VerbPropertiesCE", "verbClass": "CombatExtended.Verb_ShootCE", "range": "30",
           "recoilAmount": "1.5", "recoilPattern": "Mounted", "ejectsCasings": "false"},
          {"@Class": "VerbProperties", "range": "2"},
          {"@Class": "CombatExtended.VerbProperties_CIWSSkyfaller", "range": "3", "holdFireLabel": "hold"}
        ],
        "tools": [{"@Class": "CombatExtended.ToolCE", "label": "stock", "power": "8",
                   "armorPenetrationBlunt": "2.755"}],
        "comps": [
          {"@Class": "CombatExtended.CompProperties_AmmoUser", "magazineSize": "30", "ammoSet": "AmmoSet_Test"},
          {"@Class": "CombatExtended.CompProperties_FireModes", "aiAimMode": "SuppressFire", "aiUseBurstMode": "TRUE"}
        ],
        "modExtensions": [
          {"@Class": "CombatExtended.PartialArmorExt", "stats": [
            {"useStatic": "true", "ArmorRating_Sharp": "0.6", "parts": ["Neck", "Missing"]},
            {"ArmorRating_Sharp": "0.9", "parts": ["Neck"]}
          ]},
          {"@Class": "CombatExtended.GunDrawExtension", "DrawSize": "1,1"}
        ]
      },
      {"defName": "Ammo_Test", "@Class": "CombatExtended.AmmoDef", "ammoClass": "FullMetalJacket",
       "ammoTags": ["Rifle"], "cookOffSound": "Explosion"},
      {"defName": "Bullet_Test", "projectile": {"@Class": "CombatExtended.ProjectilePropertiesCE", "speed": "100",
       "damageDef": "Bomb", "armorPenetrationSharp": "3.5", "pelletCount": "9",
       "secondaryDamage": [{"def": "Bomb", "amount": "3"}], "dropsCasings": "true"}},
      {"defName": "Laser_Test", "@Class": "CombatExtended.Lasers.LaserBeamDefCE", "ammoClass": "FullMetalJacket",
       "beamWidth": "2", "seam": "1"},
      {"defName": "Gun_Plain", "tools": [{"@Class": "SomethingElse", "label": "x", "edge": "1"}],
       "verbs": [{"recoilAmount": "1"}]}
    ],
    "StatDef": [{"defName": "ArmorRating_Sharp"}],
    "BodyPartDef": [{"defName": "Neck"}],
    "DamageDef": [{"defName": "Bomb"}],
    "AmmoCategoryDef": [{"defName": "FullMetalJacket", "advanced": "true", "labelShort": "FMJ"}],
    "AmmoSetDef": [{"defName": "AmmoSet_Test", "ammoTypes": {"Ammo_Test": "Bullet_Test"}, "similarTo": "AmmoSet_Test"}],
    "BodyShapeDef": [{"defName": "Humanoid", "width": "0.25", "heightLaying": "0.3"}]
  }
})json";

}  // namespace

TEST_CASE("CE classes bind beside their base classes, with the binder's report") {
  BindReport report;
  const std::shared_ptr<const DataPack> pack = DataPack::load(Json::parse(kCePack), &report);
  const ThingDef& gun = pack->get<ThingDef>("Gun_Test");

  // A Class naming the subclass binds its own fields into the base's slot; the
  // base class itself, and a subclass the simulator does not model, leave it
  // null (the latter counted as unknown, its members unreported).
  REQUIRE(gun.verbs.size() == 3u);
  REQUIRE(gun.verbs[0].ce != nullptr);
  CHECK_EQ(gun.verbs[0].verb_class, "Verb_ShootCE");
  CHECK_EQ(gun.verbs[0].range, 30.0f);
  CHECK_EQ(gun.verbs[0].ce->recoil_amount, 1.5f);
  CHECK(gun.verbs[0].ce->recoil_pattern == RecoilPattern::Mounted);
  CHECK_EQ(gun.verbs[0].ce->class_name, "VerbPropertiesCE");
  CHECK(gun.verbs[1].ce == nullptr);
  CHECK(gun.verbs[2].ce == nullptr);
  CHECK_EQ(gun.verbs[2].range, 3.0f);
  REQUIRE(gun.tools.size() == 1u);
  REQUIRE(gun.tools[0].ce != nullptr);
  CHECK_EQ(gun.tools[0].power, 8.0f);
  CHECK_EQ(gun.tools[0].ce->armor_penetration_blunt, 2.755f);

  const auto* ammo_user = gun.comp_properties<CompProperties_AmmoUser>();
  REQUIRE(ammo_user != nullptr);
  CHECK_EQ(ammo_user->magazine_size, 30);
  CHECK(ammo_user->ammo_set == &pack->get<AmmoSetDef>("AmmoSet_Test"));
  CHECK(ammo_user->comp == ThingCompClass::Other);
  const auto* fire_modes = gun.comp_properties<CompProperties_FireModes>();
  REQUIRE(fire_modes != nullptr);
  CHECK(fire_modes->ai_aim_mode == AimMode::SuppressFire);
  CHECK(fire_modes->ai_use_burst_mode);

  // A patch left an element beside the stat's text: the value is the text, as
  // StatModifier.LoadDataFromXmlCustom reads the first child.
  CHECK_EQ(gun.stat_base("ArmorRating_Sharp", -1.0f), 0.5f);

  // PartialArmorExt's stats come through ApparelPartialStat's own loader; a
  // GunDrawExtension (graphics) binds as the base class.
  const PartialArmorExt* partial = gun.mod_extension<PartialArmorExt>();
  REQUIRE(partial != nullptr);
  REQUIRE(partial->stats.size() == 2u);
  CHECK(partial->stats[0].is_stat_value_static);
  CHECK(partial->stats[0].stat == &pack->get<StatDef>("ArmorRating_Sharp"));
  CHECK_EQ(partial->stats[0].stat_value, 0.6f);
  REQUIRE(partial->stats[0].parts.size() == 1u);
  CHECK(partial->stats[0].parts[0] == &pack->get<BodyPartDef>("Neck"));
  CHECK(!partial->stats[1].is_stat_value_static);
  CHECK_EQ(partial->stats[1].stat_value, 0.9f);
  CHECK_EQ(gun.mod_extensions.size(), 2u);
  CHECK(gun.mod_extension<RacePropertiesExtensionCE>() == nullptr);

  // AmmoDef and its laser subclass on ThingDefs; the projectile's CE part.
  const ThingDef& ammo = pack->get<ThingDef>("Ammo_Test");
  CHECK_EQ(ammo.class_name, "AmmoDef");
  REQUIRE(ammo.ammo != nullptr);
  CHECK(ammo.ammo->ammo_class == &pack->get<AmmoCategoryDef>("FullMetalJacket"));
  CHECK(ammo.ammo->ammo_tags == std::vector<std::string>{"Rifle"});
  CHECK(ammo.ammo->as<LaserBeamDefCE>() == nullptr);
  const ThingDef& laser = pack->get<ThingDef>("Laser_Test");
  REQUIRE(laser.ammo != nullptr);
  const LaserBeamDefCE* beam = laser.ammo->as<LaserBeamDefCE>();
  REQUIRE(beam != nullptr);
  CHECK_EQ(beam->beam_width, 2.0f);
  CHECK(beam->ammo_class == ammo.ammo->ammo_class);
  const ThingDef& bullet = pack->get<ThingDef>("Bullet_Test");
  REQUIRE(bullet.projectile.has_value());
  CHECK_EQ(bullet.projectile->speed, 100.0f);
  REQUIRE(bullet.projectile->ce != nullptr);
  CHECK_EQ(bullet.projectile->ce->armor_penetration_sharp, 3.5f);
  CHECK_EQ(bullet.projectile->ce->pellet_count, 9);
  REQUIRE(bullet.projectile->ce->secondary_damage.size() == 1u);
  CHECK(bullet.projectile->ce->secondary_damage[0].def == &pack->get<DamageDef>("Bomb"));
  CHECK_EQ(bullet.projectile->ce->secondary_damage[0].amount, 3);
  CHECK(pack->get<ThingDef>("Gun_Plain").tools[0].ce == nullptr);

  // The CE def types: keyed ammo links, a set naming itself, a body shape.
  const AmmoSetDef& set = pack->get<AmmoSetDef>("AmmoSet_Test");
  REQUIRE(set.ammo_types.size() == 1u);
  CHECK(set.ammo_types[0].ammo == &ammo);
  CHECK(set.ammo_types[0].projectile == &bullet);
  CHECK(set.similar_to == &set);
  CHECK(pack->get<AmmoCategoryDef>("FullMetalJacket").advanced);
  CHECK_EQ(pack->get<BodyShapeDef>("Humanoid").width, 0.25f);
  CHECK_EQ(pack->get<BodyShapeDef>("Humanoid").height_laying, 0.3f);

  // The report: the stray attribute and the ignored members are not members;
  // a CE field on a verb without its Class is.
  CHECK(report.unbound_members == (std::map<std::string, int>{{"ThingDef.verbs[].recoilAmount", 1}}));
  CHECK(report.unknown_classes == (std::map<std::string, int>{
                                      {"ThingDef.modExtensions[](GunDrawExtension)", 1},
                                      {"ThingDef.tools[](SomethingElse)", 1},
                                      {"ThingDef.verbs[](VerbProperties_CIWSSkyfaller)", 1}}));
  CHECK(report.missing_refs ==
        (std::map<std::string, int>{
            {"BodyPartDef:Missing at ThingDef.modExtensions[](PartialArmorExt).stats[].parts[]", 1}}));
  CHECK(report.skipped_def_types.empty());
  CHECK(report.load_errors.empty());
}

namespace {

struct CeSet {
  BindReport report;
  std::shared_ptr<const DataPack> pack;
  // The vanilla pack alone, for what the overlay adds to its report.
  BindReport vanilla_report;
  std::shared_ptr<const DataPack> vanilla;
};

// The vanilla pack with the CE overlay, and the vanilla pack alone, loaded once
// for every case. The set's report is printed once so a test run shows what the
// binder left to later slices.
const CeSet& ce_set() {
  static const CeSet loaded = [] {
    const std::string vanilla = test::source_path("data/packs/vanilla.json");
    const std::string overlay = test::source_path("data/packs/mods/combat_extended.json");
    for (const std::string& path : {vanilla, overlay}) {
      if (!std::filesystem::exists(path)) {
        throw std::runtime_error(path + " is missing: run RWSIM_JOBS=2 scripts/check.sh, which builds the packs "
                                        "before the tests");
      }
    }
    CeSet result;
    const std::vector<std::string> mods{"mods/combat_extended.json"};
    result.pack = DataPack::load_set(vanilla, mods, &result.report);
    result.vanilla = DataPack::load_file(vanilla, &result.vanilla_report);
    std::cout << "combat extended pack set report\n" << result.report.summary() << std::flush;
    return result;
  }();
  return loaded;
}

const ThingDef& thing(std::string_view name) { return ce_set().pack->get<ThingDef>(name); }

const VerbPropertiesCE& verb_ce(const ThingDef& def) {
  for (const VerbProperties& verb : def.verbs) {
    if (verb.ce != nullptr) return *verb.ce;
  }
  throw std::runtime_error(def.def_name + " has no VerbPropertiesCE");
}

const VerbProperties& ce_verb(const ThingDef& def) {
  for (const VerbProperties& verb : def.verbs) {
    if (verb.ce != nullptr) return verb;
  }
  throw std::runtime_error(def.def_name + " has no VerbPropertiesCE");
}

const ProjectilePropertiesCE& projectile_ce(const ThingDef& def) {
  if (!def.projectile.has_value() || def.projectile->ce == nullptr) {
    throw std::runtime_error(def.def_name + " has no ProjectilePropertiesCE");
  }
  return *def.projectile->ce;
}

// The class names a report counts as unknown.
std::set<std::string> unknown_class_names(const BindReport& report) {
  std::set<std::string> names;
  for (const auto& [path, count] : report.unknown_classes) {
    const std::size_t open = path.rfind('(');
    names.insert(path.substr(open + 1, path.size() - open - 2));
  }
  return names;
}

}  // namespace

TEST_CASE("CE pack set loads every registered type with the CE manifest's counts and nothing unbound") {
  const CeSet& set = ce_set();
  const DataPack& pack = *set.pack;
  CHECK(pack.ruleset() == Ruleset::CombatExtended);
  REQUIRE(pack.mods().size() == 7u);
  CHECK_EQ(pack.mods()[6], "ceteam.combatextended");
  const Json manifest =
      Json::parse(io::read_file(test::source_path("data/mods/combat_extended.manifest.json")));
  CHECK_EQ(manifest.at("mod_version").as_string(), "1.6.7.4.0");
  CHECK_EQ(manifest.at("mod_commit").as_string(), "979aed6f0dfe8d73775f0ef687445c6350bb120b");
  CHECK_EQ(manifest.at("base_source_hash").as_string(), pack.source_hash());
  const Json& counts = manifest.at("def_counts");
  std::size_t checked = 0;
#define RWSIM_CHECK_COUNT(T)                                                      \
  {                                                                               \
    const Json* count = counts.find(T::kTypeName);                                \
    REQUIRE(count != nullptr);                                                    \
    CHECK_EQ(pack.defs<T>().size(), static_cast<std::size_t>(count->as_int64())); \
    ++checked;                                                                    \
  }
  RWSIM_REGISTERED_DEF_TYPES(RWSIM_CHECK_COUNT)
#undef RWSIM_CHECK_COUNT
  CHECK_EQ(checked, counts.size());

  // The binder reads or deliberately ignores every member CE's defs carry; the
  // missing references are vanilla's (the meat and corpses the game generates
  // at load), and every def type the overlay lists is registered.
  for (const auto& [member, count] : set.report.unbound_members) {
    test::fail(__FILE__, __LINE__, "unexpected unbound member " + member);
  }
  CHECK(set.report.missing_refs == set.vanilla_report.missing_refs);
  CHECK(set.report.skipped_def_types.empty());
  CHECK(set.report.load_errors.empty());

  // The classes CE adds that bind as their base, each outside the simulator's
  // scope or deferred to the slice that ports its rule (docs/ARCHITECTURE.md,
  // data's Combat Extended deferrals).
  std::set<std::string> added;
  const std::set<std::string> vanilla_unknown = unknown_class_names(set.vanilla_report);
  for (const std::string& name : unknown_class_names(set.report)) {
    if (!vanilla_unknown.contains(name)) added.insert(name);
  }
  CHECK(added == (std::set<std::string>{
                     // Graphics, labels, filth and UI.
                     "ApperalRenderingExtension", "EffectProjectileExtension", "GunDrawExtension",
                     "GenericLabelExtension", "ThingDefExtensionCE",
                     "CompProperties_ProjectileFleck", "CompProperties_ShearableRenameable",
                     // The world map, and settings off by default (CIWS, arc of fire).
                     "FactionDefExtensionCE", "WorldObjectHealthExtension", "WorldObjectHostilityExtension",
                     "CompProperties_CIWSImpactHandler", "VerbProperties_CIWSSkyfaller", "CompProperties_FireArc",
                     // Logistics outside a fight: mechanoids fetching ammo, ancient turrets restocked.
                     "CompProperties_MechAmmo", "CompProperties_AmmoResupplyOnWakeup",
                     // The game's case-insensitive type lookup makes StatPart_Bodysize the vanilla
                     // StatPart_BodySize, which has no fields; the stats area evaluates it as that.
                     "StatPart_Bodysize",
                     // Deferred to the slices that port their rules: CE's ammunition stat parts (the
                     // stats area throws on them at evaluation) and underbarrel launchers.
                     "StatPart_ExtendedMagazine", "StatPart_LoadedAmmo", "CompProperties_UnderBarrel"}));
}

TEST_CASE("CE pack set: the EMP pulser binds the CE explosion and its damage settings") {
  const auto& pulse = ce_set().pack->get<AbilityDef>("EMPPulse");
  REQUIRE(pulse.comps.size() == 1);
  const auto* blast = pulse.comps.front()->as<CompProperties_AbilityExplosionCE>();
  REQUIRE(blast != nullptr);
  CHECK_EQ(blast->comp, AbilityCompClass::Explosion);
  CHECK_EQ(blast->damage_def, &ce_set().pack->get<DamageDef>("EMP"));
  CHECK_EQ(blast->explosion_radius, 7.9f);
  CHECK_EQ(blast->damage_amount, 25);
  CHECK(blast->ignore_self);
}

TEST_CASE("CE pack set: the explosion falloff curve, the prometheum comp and the filth CE's fire reads") {
  const DataPack& pack = *ce_set().pack;
  // GameSetupStepDef registers with the CE types: the four vanilla steps and
  // CE_ExplosionFalloffCurve, whose step carries ExplosionCE.defaultCurve.
  CHECK_EQ(pack.defs<GameSetupStepDef>().size(), 5u);
  const GameSetupStepDef& curve_step = pack.get<GameSetupStepDef>("CE_ExplosionFalloffCurve");
  CHECK_EQ(curve_step.order, 1000.0f);
  REQUIRE(curve_step.setup_step != nullptr);
  const auto* explosion_curve = curve_step.setup_step->as<GameSetupStep_ExplosionCurve>();
  REQUIRE(explosion_curve != nullptr);
  const SimpleCurve& curve = explosion_curve->default_explosion_falloff_curve;
  CHECK(curve.points() == (std::vector<CurvePoint>{{1.5f, 1.0f}, {2.5f, 0.5f}, {5.0f, 0.25f}, {8.0f, 0.1f},
                                                   {12.0f, 0.05f}}));
  CHECK(pack.get<GameSetupStepDef>("Grids").setup_step->as<GameSetupStep_Grids>() != nullptr);
  // PrometheumSoaked's comp binds as HediffComp_Prometheum's.
  const HediffDef& soaked = pack.get<HediffDef>("PrometheumSoaked");
  bool found = false;
  for (const Poly<HediffCompProperties>& comp : soaked.comps) {
    found = found || comp->as<HediffCompProperties_Prometheum>() != nullptr;
  }
  CHECK(found);
  // FilthPrometheum and the chemfuel puddle: CE's IncendiaryFuel, one thick,
  // unnatural (the default placementMask), Filth_Fuel ignoring FilthMultiplier.
  const ThingDef& prometheum = pack.get<ThingDef>("FilthPrometheum");
  CHECK_EQ(prometheum.thing_class, "IncendiaryFuel");
  REQUIRE(prometheum.filth.has_value());
  CHECK_EQ(prometheum.filth->max_thickness, 1);
  CHECK(prometheum.filth->placement_mask == FilthSourceFlags::Unnatural);
  CHECK(!prometheum.filth->ignore_filth_multiplier_stat);
  const ThingDef& fuel = pack.get<ThingDef>("Filth_Fuel");
  CHECK_EQ(fuel.thing_class, "IncendiaryFuel");
  CHECK(fuel.filth->ignore_filth_multiplier_stat);
  CHECK_EQ(fuel.filth->disappears_in_days.min, 35.0f);
  // Soil takes unnatural filth only; shallow water none.
  CHECK(pack.get<TerrainDef>("Soil").filth_acceptance_mask == FilthSourceFlags::Unnatural);
  CHECK(pack.get<TerrainDef>("WaterShallow").filth_acceptance_mask == FilthSourceFlags::None);
  // The stabilizing filth of the medicines (Patches/Core/ThingDefs_Items/
  // Items_Resource_Manufactured.xml): herbal scatters 1~3, industrial one
  // used medkit, both at the default chance 1; glitterworld medicine has none.
  const auto* herbal = pack.get<ThingDef>("MedicineHerbal").mod_extension<MedicineFilthExtension>();
  REQUIRE(herbal != nullptr);
  CHECK(herbal->filth_def_name == &pack.get<ThingDef>("Filth_StabilizeMedicineHerbal"));
  CHECK_EQ(herbal->filth_spawn_chance, 1.0f);
  CHECK_EQ(herbal->filth_spawn_quantity.min, 1);
  CHECK_EQ(herbal->filth_spawn_quantity.max, 3);
  const auto* industrial = pack.get<ThingDef>("MedicineIndustrial").mod_extension<MedicineFilthExtension>();
  REQUIRE(industrial != nullptr);
  CHECK(industrial->filth_def_name == &pack.get<ThingDef>("Filth_StabilizeMedicineIndustrial"));
  CHECK_EQ(industrial->filth_spawn_quantity.max, 1);
  CHECK(pack.get<ThingDef>("MedicineUltratech").mod_extension<MedicineFilthExtension>() == nullptr);
}

TEST_CASE("CE pack set: a vanilla pack leaves the CE registries and parts empty") {
  const std::shared_ptr<const DataPack>& vanilla = ce_set().vanilla;
  CHECK(vanilla->ruleset() == Ruleset::Vanilla);
#define RWSIM_CHECK_EMPTY(T) CHECK(vanilla->defs<T>().size() == 0u);
  RWSIM_CE_PACK_DEF_TYPES(RWSIM_CHECK_EMPTY)
#undef RWSIM_CHECK_EMPTY
  for (const ThingDef& def : vanilla->defs<ThingDef>()) {
    CHECK(def.ammo == nullptr);
    for (const VerbProperties& verb : def.verbs) CHECK(verb.ce == nullptr);
    for (const Tool& tool : def.tools) CHECK(tool.ce == nullptr);
    if (def.projectile.has_value()) CHECK(def.projectile->ce == nullptr);
    if (def.gas.has_value()) CHECK(def.gas->ce == nullptr);
    CHECK(def.mod_extension<RacePropertiesExtensionCE>() == nullptr);
    CHECK(def.mod_extension<PartialArmorExt>() == nullptr);
  }
}

TEST_CASE("CE pack set: autopistol, pump shotgun and assault rifle") {
  // Patches/Core/ThingDefs_Misc/Weapons_Guns.xml (the MakeGunCECompatible
  // operations), Defs/Ammo/Pistols/45ACP.xml, Defs/Ammo/Shotgun/12Gauge.xml,
  // Defs/Ammo/Rifle/556x45mmNATO.xml.
  const DataPack& pack = *ce_set().pack;
  const ThingDef& autopistol = thing("Gun_Autopistol");
  REQUIRE(autopistol.verbs.size() == 1u);  // The vanilla Verb_Shoot is gone.
  const VerbProperties& pistol_verb = ce_verb(autopistol);
  CHECK_EQ(pistol_verb.verb_class, "Verb_ShootCE");
  CHECK(pistol_verb.default_projectile == &thing("Bullet_45ACP_FMJ"));
  CHECK_EQ(pistol_verb.warmup_time, 0.6f);
  CHECK_EQ(pistol_verb.range, 12.0f);
  CHECK_EQ(verb_ce(autopistol).recoil_amount, 2.72f);
  const auto* pistol_ammo = autopistol.comp_properties<CompProperties_AmmoUser>();
  REQUIRE(pistol_ammo != nullptr);
  CHECK_EQ(pistol_ammo->magazine_size, 7);
  CHECK_EQ(pistol_ammo->reload_time, 4.0f);
  CHECK(pistol_ammo->ammo_set == &pack.get<AmmoSetDef>("AmmoSet_45ACP"));
  const auto* pistol_modes = autopistol.comp_properties<CompProperties_FireModes>();
  REQUIRE(pistol_modes != nullptr);
  CHECK(!pistol_modes->ai_use_burst_mode);
  CHECK(pistol_modes->ai_aim_mode == AimMode::Snapshot);
  CHECK_EQ(autopistol.stat_base("Mass", 0.0f), 1.11f);
  CHECK_EQ(autopistol.stat_base("Bulk", 0.0f), 2.10f);
  CHECK_EQ(autopistol.stat_base("SwayFactor", 0.0f), 1.07f);
  CHECK_EQ(autopistol.stat_base("ShotSpread", 0.0f), 0.17f);
  CHECK_EQ(autopistol.stat_base("SightsEfficiency", 0.0f), 0.7f);
  CHECK_EQ(autopistol.stat_base("AccuracyTouch", -1.0f), -1.0f);
  const AmmoSetDef& acp = pack.get<AmmoSetDef>("AmmoSet_45ACP");
  REQUIRE(acp.ammo_types.size() == 3u);
  CHECK(acp.ammo_types[0].ammo == &thing("Ammo_45ACP_FMJ"));
  CHECK(acp.ammo_types[0].projectile == &thing("Bullet_45ACP_FMJ"));
  CHECK(acp.similar_to == &pack.get<AmmoSetDef>("AmmoSet_Pistol"));
  const ThingDef& fmj = thing("Bullet_45ACP_FMJ");
  CHECK_EQ(fmj.thing_class, "BulletCE");
  CHECK(fmj.projectile->damage_def == &pack.get<DamageDef>("Bullet"));
  CHECK_EQ(fmj.projectile->damage_amount_base, 12);
  CHECK_EQ(fmj.projectile->speed, 67.0f);
  CHECK_EQ(projectile_ce(fmj).armor_penetration_sharp, 3.5f);   // mm RHA
  CHECK_EQ(projectile_ce(fmj).armor_penetration_blunt, 10.86f);  // MPa
  const ThingDef& cartridge = thing("Ammo_45ACP_FMJ");
  REQUIRE(cartridge.ammo != nullptr);
  CHECK(cartridge.ammo->ammo_class == &pack.get<AmmoCategoryDef>("FullMetalJacket"));
  CHECK_EQ(cartridge.stat_base("Bulk", 0.0f), 0.02f);
  // AmmoBase hides the round and destroys it on drop; AmmoInjector.Inject
  // turns both off for the rounds the weapons use (the ammo system is on).
  CHECK(!cartridge.ammo->menu_hidden);
  CHECK(!cartridge.destroy_on_drop);
  CHECK(thing("Ammo_12mmRailgun_Sabot").ammo->menu_hidden);
  CHECK(thing("Ammo_12mmRailgun_Sabot").destroy_on_drop);

  const ThingDef& shotgun = thing("Gun_PumpShotgun");
  CHECK(ce_verb(shotgun).default_projectile == &thing("Bullet_12Gauge_Buck"));
  CHECK_EQ(ce_verb(shotgun).range, 16.0f);
  const auto* shotgun_ammo = shotgun.comp_properties<CompProperties_AmmoUser>();
  REQUIRE(shotgun_ammo != nullptr);
  CHECK_EQ(shotgun_ammo->magazine_size, 5);
  CHECK(shotgun_ammo->reload_one_at_a_time);
  CHECK_EQ(shotgun_ammo->reload_time, 0.85f);
  const ProjectilePropertiesCE& buck = projectile_ce(thing("Bullet_12Gauge_Buck"));
  CHECK_EQ(thing("Bullet_12Gauge_Buck").projectile->damage_amount_base, 8);
  CHECK_EQ(buck.pellet_count, 9);
  CHECK_EQ(buck.armor_penetration_sharp, 4.0f);
  CHECK_EQ(buck.armor_penetration_blunt, 4.52f);
  CHECK_EQ(buck.spread_mult, 8.9f);

  const ThingDef& rifle = thing("Gun_AssaultRifle");
  const VerbProperties& rifle_verb = ce_verb(rifle);
  CHECK_EQ(rifle_verb.burst_shot_count, 6);
  CHECK_EQ(rifle_verb.ticks_between_burst_shots, 4);
  CHECK_EQ(rifle_verb.range, 55.0f);
  CHECK_EQ(rifle_verb.warmup_time, 1.1f);
  CHECK_EQ(verb_ce(rifle).recoil_amount, 1.5f);
  const auto* rifle_modes = rifle.comp_properties<CompProperties_FireModes>();
  REQUIRE(rifle_modes != nullptr);
  CHECK_EQ(rifle_modes->aimed_burst_shot_count, 3);
  CHECK(rifle_modes->ai_use_burst_mode);
  CHECK(rifle_modes->ai_aim_mode == AimMode::AimedShot);
  CHECK_EQ(rifle.comp_properties<CompProperties_AmmoUser>()->magazine_size, 30);
  // DefUtility.ProcessWeapons: the verb's burst numbers and recoil, and the
  // ammo user's reloadTime and AmmoGenPerMagOverride, as statBases.
  CHECK_EQ(rifle.stat_base("TicksBetweenBurstShots", -1.0f), 4.0f);
  CHECK_EQ(rifle.stat_base("BurstShotCount", -1.0f), 6.0f);
  CHECK_EQ(rifle.stat_base("Recoil", -1.0f), 1.5f);
  CHECK_EQ(rifle.stat_base("ReloadTime", -1.0f), 4.0f);
  CHECK_EQ(rifle.stat_base("AmmoGenPerMagOverride", -1.0f), 0.0f);
  CHECK_EQ(shotgun.stat_base("ReloadTime", -1.0f), 0.85f);
  const ThingDef& nato = thing("Bullet_556x45mmNATO_FMJ");
  CHECK_EQ(nato.projectile->damage_amount_base, 14);
  CHECK_EQ(nato.projectile->speed, 168.0f);
  CHECK_EQ(projectile_ce(nato).armor_penetration_sharp, 6.0f);
  CHECK_EQ(projectile_ce(nato).armor_penetration_blunt, 34.18f);
}

TEST_CASE("CE pack set: bolt-action rifle, sniper rifle and LMG") {
  // Patches/Core/ThingDefs_Misc/Weapons_Guns.xml, Defs/Ammo/Rifle/303British.xml,
  // Defs/Ammo/Rifle/762x51mmNATO.xml.
  const ThingDef& bolt = thing("Gun_BoltActionRifle");
  CHECK(ce_verb(bolt).default_projectile == &thing("Bullet_303British_FMJ"));
  CHECK_EQ(ce_verb(bolt).range, 55.0f);
  CHECK_EQ(verb_ce(bolt).recoil_amount, 2.04f);
  CHECK_EQ(bolt.comp_properties<CompProperties_AmmoUser>()->magazine_size, 10);
  CHECK_EQ(bolt.comp_properties<CompProperties_AmmoUser>()->reload_time, 4.3f);
  const ThingDef& british = thing("Bullet_303British_FMJ");
  CHECK_EQ(british.projectile->damage_amount_base, 20);
  CHECK_EQ(british.projectile->speed, 147.0f);
  CHECK_EQ(projectile_ce(british).armor_penetration_sharp, 6.5f);
  CHECK_EQ(projectile_ce(british).armor_penetration_blunt, 67.0f);

  const ThingDef& sniper = thing("Gun_SniperRifle");
  CHECK(ce_verb(sniper).default_projectile == &thing("Bullet_762x51mmNATO_FMJ"));
  CHECK_EQ(ce_verb(sniper).range, 75.0f);
  CHECK_EQ(ce_verb(sniper).warmup_time, 1.8f);
  CHECK_EQ(sniper.stat_base("SightsEfficiency", 0.0f), 2.6f);
  CHECK_EQ(sniper.comp_properties<CompProperties_AmmoUser>()->magazine_size, 5);
  const ThingDef& nato = thing("Bullet_762x51mmNATO_FMJ");
  CHECK_EQ(projectile_ce(nato).armor_penetration_sharp, 7.0f);
  CHECK_EQ(projectile_ce(nato).armor_penetration_blunt, 66.72f);
  CHECK_EQ(nato.projectile->speed, 156.0f);

  const ThingDef& lmg = thing("Gun_LMG");
  CHECK_EQ(ce_verb(lmg).burst_shot_count, 10);
  CHECK_EQ(ce_verb(lmg).ticks_between_burst_shots, 7);
  CHECK_EQ(ce_verb(lmg).range, 62.0f);
  CHECK(ce_verb(lmg).target_params.can_target_locations);
  CHECK_EQ(verb_ce(lmg).recoil_amount, 1.38f);
  CHECK(verb_ce(lmg).recoil_pattern == RecoilPattern::Mounted);
  const auto* lmg_ammo = lmg.comp_properties<CompProperties_AmmoUser>();
  REQUIRE(lmg_ammo != nullptr);
  CHECK_EQ(lmg_ammo->magazine_size, 50);
  CHECK_EQ(lmg_ammo->reload_time, 4.9f);
  const auto* lmg_modes = lmg.comp_properties<CompProperties_FireModes>();
  REQUIRE(lmg_modes != nullptr);
  CHECK_EQ(lmg_modes->aimed_burst_shot_count, 5);
  CHECK(lmg_modes->ai_aim_mode == AimMode::SuppressFire);
}

TEST_CASE("CE pack set: frag grenade and grenade launcher") {
  // Patches/Core/ThingDefs_Misc/Weapons_Grenades.xml; Defs/ThingDefs_Misc/
  // Weapons_Ranged.xml (CE_GrenadeLauncher), Defs/Ammo/Grenade/40x46mmGrenade.xml,
  // Defs/Ammo/AmmoBases.xml (BaseExplosiveBullet's suppression and danger).
  const DataPack& pack = *ce_set().pack;
  const ThingDef& frag = thing("Weapon_GrenadeFrag");
  const VerbProperties& throw_verb = ce_verb(frag);
  CHECK_EQ(throw_verb.verb_class, "Verb_ShootCEOneUse");
  CHECK_EQ(throw_verb.range, 10.0f);
  CHECK_EQ(throw_verb.min_range, 4.0f);
  CHECK_EQ(throw_verb.ai_avoid_friendly_fire_radius, 7.0f);
  CHECK(throw_verb.default_projectile == &thing("Proj_GrenadeFrag"));
  CHECK_EQ(verb_ce(frag).min_range_in_cover, 2);
  CHECK(verb_ce(frag).ignore_partial_los_blocker);
  const ThingDef& grenade = thing("Proj_GrenadeFrag");
  CHECK_EQ(grenade.thing_class, "ProjectileCE_Explosive");
  CHECK(grenade.projectile->damage_def == &pack.get<DamageDef>("Bomb"));
  CHECK_EQ(grenade.projectile->damage_amount_base, 56);
  CHECK_EQ(grenade.projectile->explosion_radius, 1.5f);
  CHECK_EQ(grenade.projectile->explosion_delay, 60);
  CHECK_EQ(projectile_ce(grenade).suppression_factor, 3.0f);
  CHECK_EQ(projectile_ce(grenade).danger_factor, 2.0f);
  CHECK_EQ(projectile_ce(grenade).airborne_suppression_factor, 0.25f);
  const auto* shrapnel = grenade.comp_properties<CompProperties_Fragments>();
  REQUIRE(shrapnel != nullptr);
  REQUIRE(shrapnel->fragments.size() == 1u);
  CHECK(shrapnel->fragments[0].thing_def == &thing("Fragment_Small"));
  CHECK_EQ(shrapnel->fragments[0].count, 40);

  const ThingDef& launcher = thing("CE_GrenadeLauncher");
  CHECK(ce_verb(launcher).default_projectile == &thing("Bullet_40x46mmGrenade_HE"));
  CHECK_EQ(ce_verb(launcher).range, 44.0f);
  CHECK_EQ(verb_ce(launcher).recoil_amount, 3.28f);
  const auto* launcher_ammo = launcher.comp_properties<CompProperties_AmmoUser>();
  REQUIRE(launcher_ammo != nullptr);
  CHECK_EQ(launcher_ammo->magazine_size, 1);
  CHECK_EQ(launcher_ammo->ammo_gen_per_mag_override, 4);
  CHECK_EQ(launcher_ammo->reload_time, 2.2f);
  // Five rounds in the set's XML and the tox grenade the Biotech folder's patch adds.
  CHECK_EQ(launcher_ammo->ammo_set->ammo_types.size(), 6u);
  const ThingDef& shell = thing("Bullet_40x46mmGrenade_HE");
  CHECK_EQ(shell.projectile->damage_amount_base, 22);
  CHECK_EQ(shell.projectile->explosion_radius, 1.0f);
  CHECK_EQ(shell.projectile->speed, 27.0f);
  CHECK_EQ(projectile_ce(shell).suppression_factor, 3.0f);
  CHECK_EQ(shell.comp_properties<CompProperties_Fragments>()->fragments[0].count, 20);
}

TEST_CASE("CE pack set: longsword, armor, turret and cover") {
  // Patches/Core/ThingDefs_Misc/Weapons_Melee.xml, Patches/Core/ThingDefs_Misc/
  // Apparel_Various.xml, the Royalty folder's Patches/Royalty/ThingDefs_Misc/
  // Apparel_RoyaltyArmor.xml, Defs/ThingDefs_Buildings/Buildings_Defenses.xml and
  // Patches/Core/ThingDefs_Buildings/Buildings_Security.xml.
  const ThingDef& sword = thing("MeleeWeapon_LongSword");
  REQUIRE(sword.tools.size() == 3u);
  for (const Tool& tool : sword.tools) REQUIRE(tool.ce != nullptr);
  CHECK_EQ(sword.tools[0].label, "handle");
  CHECK_EQ(sword.tools[0].ce->armor_penetration_blunt, 1.0f);
  CHECK_EQ(sword.tools[1].label, "point");
  CHECK_EQ(sword.tools[1].power, 18.0f);
  CHECK_EQ(sword.tools[1].ce->armor_penetration_sharp, 2.0f);
  CHECK_EQ(sword.tools[2].label, "edge");
  CHECK_EQ(sword.tools[2].power, 40.0f);
  CHECK_EQ(sword.tools[2].cooldown_time, 1.64f);
  CHECK_EQ(sword.tools[2].ce->armor_penetration_sharp, 0.72f);
  CHECK_EQ(sword.tools[2].ce->armor_penetration_blunt, 3.24f);
  CHECK_EQ(sword.stat_base("Bulk", 0.0f), 8.0f);
  CHECK_EQ(sword.stat_base("MeleeCounterParryBonus", 0.0f), 0.8f);

  struct Armor {
    std::string_view def;
    float sharp, blunt, bulk, worn_bulk, mass;
  };
  for (const Armor& armor : {Armor{"Apparel_FlakJacket", 2.0f, 1.5f, 5.0f, 2.5f, 4.0f},
                             Armor{"Apparel_ArmorRecon", 16.0f, 34.0f, 80.0f, 12.0f, 30.0f},
                             Armor{"Apparel_PowerArmor", 20.0f, 45.0f, 100.0f, 15.0f, 50.0f},
                             Armor{"Apparel_ArmorCataphract", 28.0f, 60.0f, 100.0f, 15.0f, 80.0f}}) {
    const ThingDef& def = thing(armor.def);
    CHECK_EQ(def.stat_base("ArmorRating_Sharp", -1.0f), armor.sharp);  // mm RHA
    CHECK_EQ(def.stat_base("ArmorRating_Blunt", -1.0f), armor.blunt);  // MPa
    CHECK_EQ(def.stat_base("Bulk", -1.0f), armor.bulk);
    CHECK_EQ(def.stat_base("WornBulk", -1.0f), armor.worn_bulk);
    CHECK_EQ(def.stat_base("Mass", -1.0f), armor.mass);
  }
  // The flak vest's armor comes from its steel: a stuff multiplier, no rating of its own.
  // CE's armor ratings scale with quality through StatPart_QualityConditional
  // (Patches/Core/Stats/Stats_Apparel.xml).
  const StatPart_QualityConditional* quality = nullptr;
  for (const Poly<StatPart>& part : ce_set().pack->get<StatDef>("ArmorRating_Sharp").parts) {
    if (quality == nullptr) quality = part->as<StatPart_QualityConditional>();
  }
  REQUIRE(quality != nullptr);
  CHECK(!quality->apply_to_negative_values);
  CHECK_EQ(quality->factor(QualityCategory::Awful), 0.6f);
  CHECK_EQ(quality->factor(QualityCategory::Normal), 1.0f);
  CHECK_EQ(quality->factor(QualityCategory::Good), 1.15f);
  CHECK_EQ(quality->factor(QualityCategory::Legendary), 1.75f);
  CHECK_EQ(quality->max_gain(QualityCategory::Legendary), 9999999.0f);
  const ThingDef& vest = thing("Apparel_FlakVest");
  CHECK_EQ(vest.stat_base("ArmorRating_Sharp", -1.0f), -1.0f);
  CHECK_EQ(vest.stat_base("StuffEffectMultiplierArmor", -1.0f), 8.0f);
  CHECK_EQ(vest.stat_base("WornBulk", -1.0f), 3.0f);
  const PartialArmorExt* neck = vest.mod_extension<PartialArmorExt>();
  REQUIRE(neck != nullptr);
  REQUIRE(neck->stats.size() == 2u);
  CHECK_EQ(neck->stats[0].stat->def_name, "ArmorRating_Sharp");
  CHECK_EQ(neck->stats[0].stat_value, 0.6f);
  REQUIRE(neck->stats[0].parts.size() == 1u);
  CHECK_EQ(neck->stats[0].parts[0]->def_name, "Neck");

  // The mini-turret: CE's turret class and a gun with a CE verb, a magazine and
  // fire modes (Patches/Core/ThingDefs_Buildings/Buildings_Security.xml,
  // Patches/Core/ThingDefs_Misc/Weapons_Mech_Turrets.xml).
  const ThingDef& turret = thing("Turret_MiniTurret");
  CHECK_EQ(turret.thing_class, "Building_TurretGunCE");
  REQUIRE(turret.building.has_value());
  CHECK_EQ(turret.building->turret_burst_cooldown_time, 1.0f);
  CHECK_EQ(turret.stat_base("AimingAccuracy", -1.0f), 0.25f);
  REQUIRE(turret.building->turret_gun_def != nullptr);
  const ThingDef& turret_gun = *turret.building->turret_gun_def;
  CHECK_EQ(ce_verb(turret_gun).burst_shot_count, 10);
  CHECK(verb_ce(turret_gun).recoil_pattern == RecoilPattern::Mounted);
  const auto* turret_ammo = turret_gun.comp_properties<CompProperties_AmmoUser>();
  REQUIRE(turret_ammo != nullptr);
  CHECK_EQ(turret_ammo->magazine_size, 100);
  CHECK_EQ(turret_ammo->reload_time, 7.8f);
  CHECK(turret_gun.comp_properties<CompProperties_FireModes>() != nullptr);

  const ThingDef& embrasure = thing("CE_Embrasure");
  CHECK_EQ(embrasure.fill_percent, 0.7f);
  CHECK(embrasure.fillage() == FillCategory::Partial);
  CHECK(embrasure.passability == Traversability::Impassable);
  for (const std::string_view name : {"Sandbags", "Barricade"}) {
    CHECK_EQ(thing(name).fill_percent, 0.6f);
    CHECK(thing(name).passability == Traversability::PassThroughOnly);
  }
}

TEST_CASE("CE pack set: body shapes, bipods, fire, smoke and every ammo link names an AmmoDef") {
  // Defs/Bodies/BodyShapes.xml, Defs/BipodCategoryDefs/BipodCategories.xml.
  const DataPack& pack = *ce_set().pack;
  const RacePropertiesExtensionCE* human = thing("Human").mod_extension<RacePropertiesExtensionCE>();
  REQUIRE(human != nullptr);
  REQUIRE(human->body_shape != nullptr);
  CHECK_EQ(human->body_shape->def_name, "Humanoid");
  CHECK_EQ(human->body_shape->width, 0.25f);
  CHECK_EQ(human->body_shape->height, 1.0f);
  const BipodCategoryDef& rifle = pack.get<BipodCategoryDef>("bipodRifle");
  CHECK_EQ(rifle.bipod_id, "Bipod_Rifle");
  CHECK_EQ(rifle.ad_range, 3);
  CHECK_EQ(rifle.setuptime, 150);
  CHECK_EQ(rifle.recoil_mult_setup, 0.8f);
  CHECK(!rifle.use_auto_set_mode);
  // An AmmoLink's ammo is an AmmoDef (DefDatabase<AmmoDef>), its projectile a ThingDef.
  for (const AmmoSetDef& set : pack.defs<AmmoSetDef>()) {
    for (const AmmoLink& link : set.ammo_types) {
      REQUIRE(link.ammo != nullptr);
      CHECK(link.ammo->ammo != nullptr);
      CHECK(link.projectile != nullptr);
    }
  }
  // CE's fire spread numbers on the Fire def (Patches/Core/ThingDefs_Misc/Things_Special.xml).
  const FireSpreadExtension* fire = thing("Fire").mod_extension<FireSpreadExtension>();
  REQUIRE(fire != nullptr);
  CHECK_EQ(fire->base_spread_ticks, 14);
  CHECK_EQ(fire->min_spread_ticks, 8);
  CHECK_EQ(fire->base_growth_per_tick, 0.0015f);
  CHECK_EQ(fire->spread_far_base_chance, 0.035f);
  CHECK_EQ(fire->fire_size_multiplier, 2.5f);
  CHECK_EQ(fire->wind_speed_multiplier, 0.5f);
  CHECK_EQ(fire->max_humidity, 180000.0f);
  CHECK_EQ(fire->humidity_decay_per_tick, 0.05f);
  CHECK_EQ(fire->humidity_increase_multiplier, 3.0f);
  CHECK_EQ(fire->flammability_humidity_min, 2.0f);
  CHECK_EQ(fire->flammability_humidity_half, 1.0f);
  CHECK_EQ(fire->flammability_humidity_max, 0.3f);
  // CE smoke's aim penalty (Defs/ThingDefs_Misc/Gas_Various.xml).
  const ThingDef& smoke = thing("Gas_BlackSmoke");
  REQUIRE(smoke.gas.has_value());
  REQUIRE(smoke.gas->ce != nullptr);
  CHECK_EQ(smoke.gas->ce->accuracy_penalty, 0.7f);
  CHECK(smoke.gas->ce->block_turret_tracking);
}

TEST_CASE("CE pack set: the def changes CE's static constructors make at startup") {
  // tools/defs/ce_startup.py: Bipod_Injector, BurnCompAdder, WeaponToughnessAutoPatcher and
  // PawnKindPatcher, with Defs/BipodCategoryDefs/BipodCategories.xml (bipodLMG) and
  // Patches/Core/ThingDefs_Items/Items_Resource_Stuff.xml (Steel's StuffPower_Armor_Sharp 1).
  const DataPack& pack = *ce_set().pack;
  const ThingDef& lmg = thing("Gun_LMG");
  const auto* bipod = lmg.comp_properties<CompProperties_BipodComp>();
  REQUIRE(bipod != nullptr);
  CHECK(bipod->cat_def == &pack.get<BipodCategoryDef>("bipodLMG"));
  CHECK_EQ(bipod->comp_class, "BipodComp");
  CHECK_EQ(bipod->additionalrange, 7);
  CHECK_EQ(bipod->ticks_to_set_up, 240);
  CHECK_EQ(bipod->recoil_multon, 0.9f);
  CHECK_EQ(bipod->recoil_multoff, 1.5f);
  CHECK_EQ(bipod->warmup_mult, 0.85f);
  CHECK_EQ(bipod->warmup_penalty, 1.5f);
  CHECK_EQ(bipod->sway_mult, 0.9f);
  CHECK_EQ(bipod->sway_penalty, 1.4f);
  CHECK_EQ(lmg.verbs.size(), 1u);
  CHECK_EQ(lmg.stat_base("BipodStats", -1.0f), 0.0f);
  CHECK_EQ(lmg.stat_base("ToughnessRating", -1.0f), 3.591657f);  // sqrt(Bulk 12.9) times Steel's 1
  CHECK(thing("Gun_AssaultRifle").comp_properties<CompProperties_BipodComp>() == nullptr);
  CHECK_EQ(thing("MeleeWeapon_LongSword").stat_base("StuffEffectMultiplierToughness", -1.0f), 2.828427f);
  CHECK_EQ(thing("Bow_Short").stat_base("ToughnessRating", -1.0f), 0.8660254f);  // WoodLog's 0.1 times 5

  CHECK(pack.get<JobDef>("Wait_Combat").mod_extension<JobDefBipodCancelExtension>() != nullptr);
  CHECK(pack.get<JobDef>("AttackStatic").mod_extension<JobDefBipodCancelExtension>() == nullptr);

  // BurnCompAdder's comp, then MeleeTargettingAdd's on a humanlike race.
  const ThingDef& human = thing("Human");
  REQUIRE(human.comps.size() >= 2u);
  CHECK_EQ(human.comps[human.comps.size() - 2]->comp_class, "Comp_BurnDamageCalc");
  CHECK_EQ(human.comps.back()->comp_class, "CompMeleeTargettingGizmo");
  CHECK(human.comps.back()->comp == ThingCompClass::Other);
  CHECK(std::ranges::none_of(thing("Megascarab").comps, [](const auto& comp) {
    return comp->comp_class == "CompMeleeTargettingGizmo";
  }));

  // A kind CE gives no loadout gets two to five magazines; one it does keeps its own.
  const auto* knight = pack.get<PawnKindDef>("Empire_Royal_Knight").mod_extension<LoadoutPropertiesExtension>();
  REQUIRE(knight != nullptr);
  CHECK_EQ(knight->primary_magazine_count.min, 2.0f);
  CHECK_EQ(knight->primary_magazine_count.max, 5.0f);
  CHECK_EQ(knight->min_ammo_count, 0);
  const auto* gunner = pack.get<PawnKindDef>("Mercenary_Gunner").mod_extension<LoadoutPropertiesExtension>();
  REQUIRE(gunner != nullptr);
  CHECK_EQ(gunner->primary_magazine_count.max, 4.0f);
  CHECK_EQ(gunner->min_ammo_count, 20);
}
