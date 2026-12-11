// The real vanilla pack (data/packs/vanilla.json, built by scripts/check.sh):
// every registered type loads with the manifest's counts, the report lists only
// what is deliberately deferred, and well-known defs carry the values the
// game's XML gives them after inheritance.

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>

#include "rwsim/core/io.hpp"
#include "rwsim/core/json.hpp"
#include "rwsim/data/ability_defs.hpp"
#include "rwsim/data/bind.hpp"
#include "rwsim/data/body_defs.hpp"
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

namespace {

struct Vanilla {
  BindReport report;
  std::shared_ptr<const DataPack> pack;
};

// Loaded once for every case. The report is printed once so a test run shows
// what the binder dropped from the real data.
const Vanilla& vanilla() {
  static const Vanilla loaded = [] {
    const std::string path = test::source_path("data/packs/vanilla.json");
    if (!std::filesystem::exists(path)) {
      throw std::runtime_error(path +
                               " is missing: run RWSIM_JOBS=2 scripts/check.sh, which builds the vanilla pack "
                               "before the tests");
    }
    Vanilla result;
    result.pack = DataPack::load_file(path, &result.report);
    std::cout << "vanilla pack report\n" << result.report.summary() << std::flush;
    return result;
  }();
  return loaded;
}

const BodyPartRecord& human_part(const BodyDef& body, std::string_view label) {
  for (const BodyPartRecord* part : body.all_parts) {
    if (part->custom_label == label || (part->custom_label.empty() && part->def->def_name == label)) return *part;
  }
  throw std::runtime_error("no body part " + std::string(label));
}

}  // namespace

TEST_CASE("vanilla pack loads every registered def type with the manifest's counts") {
  const Vanilla& v = vanilla();
  const DataPack& pack = *v.pack;
  const Json manifest = Json::parse(io::read_file(test::source_path("data/manifest.json")));
  CHECK_EQ(pack.game_version(), manifest.at("game_version").as_string());
  CHECK_EQ(pack.assembly_version(), manifest.at("assembly_version").as_string());
  CHECK_EQ(pack.game_version(), "1.7.5028 rev893");
  CHECK_EQ(pack.source_hash(), manifest.at("source_hash").as_string());
  CHECK_EQ(pack.source_hash().size(), 64u);
  CHECK_EQ(pack.mods().size(), manifest.at("mods").size());
  REQUIRE(pack.mods().size() == 6u);
  CHECK_EQ(pack.mods()[0], "ludeon.rimworld");
  CHECK_EQ(pack.mods()[5], "ludeon.rimworld.odyssey");

  const Json& counts = manifest.at("def_counts");
  std::size_t checked = 0;
#define RWSIM_CHECK_COUNT(T)                                                        \
  {                                                                                 \
    const Json* count = counts.find(T::kTypeName);                                  \
    REQUIRE(count != nullptr);                                                      \
    CHECK_EQ(pack.defs<T>().size(), static_cast<std::size_t>(count->as_int64()));   \
    ++checked;                                                                      \
  }
  RWSIM_PACK_DEF_TYPES(RWSIM_CHECK_COUNT)
#undef RWSIM_CHECK_COUNT
  // Every manifest entry is a registered type and the other way round.
  CHECK_EQ(checked, counts.size());
  CHECK(v.report.skipped_def_types.empty());
  CHECK(v.report.load_errors.empty());
}

TEST_CASE("vanilla pack report lists only the deferred members and the generated things") {
  const Vanilla& v = vanilla();
  for (const auto& [member, count] : v.report.unbound_members) {
    test::fail(__FILE__, __LINE__, "unexpected unbound member " + member);
  }
  // ThingDefGenerator_Meat makes each race's meat at run time, so the XML pack
  // cannot carry it; the cannibal platter's cost entry keeps a null def, and
  // so do the storage settings that leave human and megaspider meat out.
  // ThingDefGenerator_Corpses makes the corpses, which the mechanoid
  // resurrection recipes name. (The pack builder does make the implied genes.)
  for (const auto& [reference, count] : v.report.missing_refs) {
    const bool generated_meat =
        reference == "ThingDef:Meat_Human at ThingDef.costList[].thingDef" ||
        (reference.starts_with("ThingDef:Meat_") &&
         reference.ends_with(" at ThingDef.building.defaultStorageSettings.filter.disallowedThingDefs[]"));
    const bool generated_corpse = reference.starts_with("ThingDef:Corpse_") &&
                                  reference.ends_with(" at RecipeDef.fixedIngredientFilter.thingDefs[]");
    if (!generated_meat && !generated_corpse) {
      test::fail(__FILE__, __LINE__, "unexpected missing reference " + reference);
    }
  }
  CHECK(!v.report.summary().empty());
}

TEST_CASE("vanilla gear defs bind specific apparel, faction stuff filters, and drug chemicals") {
  const DataPack& pack = *vanilla().pack;
  const FactionDef& empire = pack.get<FactionDef>("Empire");
  REQUIRE(empire.apparel_stuff_filter.has_value());
  CHECK(empire.apparel_stuff_filter->allows(pack.get<ThingDef>("Cloth")));
  CHECK(!empire.apparel_stuff_filter->allows(pack.get<ThingDef>("DevilstrandCloth")));

  bool found_specific_apparel = false;
  for (const PawnKindDef& kind : pack.defs<PawnKindDef>()) {
    if (!kind.specific_apparel_requirements.empty()) found_specific_apparel = true;
  }
  CHECK(found_specific_apparel);

  const CompProperties_Drug* go_juice = pack.get<ThingDef>("GoJuice").comp_properties<CompProperties_Drug>();
  REQUIRE(go_juice != nullptr);
  REQUIRE(go_juice->chemical != nullptr);
  CHECK_EQ(go_juice->chemical->def_name, "GoJuice");
  CHECK(go_juice->is_combat_enhancing_drug);
  // IngestibleProperties.chairSearchRadius: 32 by default, 8 from DrugBase (Yayo),
  // 0 from MakeableDrugPillBase's pills and GoJuice itself; DrugBase also
  // sets alwaysHaulable (ThingDef.EverHaulable).
  const ThingDef& go_juice_def = pack.get<ThingDef>("GoJuice");
  CHECK_EQ(go_juice_def.ingestible->chair_search_radius, 0.0f);
  CHECK_EQ(pack.get<ThingDef>("Yayo").ingestible->chair_search_radius, 8.0f);
  CHECK_EQ(pack.get<ThingDef>("Beer").ingestible->chair_search_radius, 25.0f);
  CHECK_EQ(pack.get<ThingDef>("MealSimple").ingestible->chair_search_radius, 32.0f);
  CHECK(go_juice_def.ever_haulable());
  CHECK(!pack.get<ThingDef>("Wall").ever_haulable());
  // BuildingProperties.isSittable: a chair is, a wall is not.
  CHECK(pack.get<ThingDef>("DiningChair").building->is_sittable);
  CHECK(!pack.get<ThingDef>("Wall").building->is_sittable);
}

TEST_CASE("mental break defs name the mental state they start") {
  const DataPack& pack = *vanilla().pack;
  // Core's Berserk break starts the Berserk state; no break starts PanicFlee,
  // which only damage and fleeing lords start.
  const MentalBreakDef& berserk = pack.get<MentalBreakDef>("Berserk");
  CHECK(berserk.mental_state == &pack.get<MentalStateDef>("Berserk"));
  CHECK(berserk.intensity == MentalBreakIntensity::Extreme);
  const MentalStateDef* panic = &pack.get<MentalStateDef>("PanicFlee");
  for (const MentalBreakDef& def : pack.defs<MentalBreakDef>()) CHECK(def.mental_state != panic);
  CHECK_EQ(pack.defs<MentalBreakDef>().size(), 33U);
}

TEST_CASE("short hashes use stable def-name hashing with per-type collision handling") {
  const DataPack& pack = *vanilla().pack;
  // Verse.GenText.StableStringHash starts at 23 and multiplies by 31 per UTF-16
  // code unit; ShortHashGiver sorts each DefDatabase before resolving collisions.
  CHECK_EQ(pack.get<ThingDef>("Apparel_BasicShirt").short_hash, 55246);
  CHECK_EQ(pack.get<ThingDef>("Gun_Autopistol").short_hash, 39312);
  CHECK_EQ(pack.get<PawnKindDef>("Mercenary_Gunner").short_hash, 8081);
}

TEST_CASE("vanilla Human body resolves to the game's part tree") {
  const DataPack& pack = *vanilla().pack;
  const BodyDef& body = pack.get<BodyDef>("Human");
  REQUIRE(body.core_part.has_value());
  REQUIRE(body.all_parts.size() == 64u);

  const BodyPartRecord& torso = *body.all_parts[0];
  CHECK(torso.is_core_part());
  CHECK(&torso == &*body.core_part);
  CHECK(torso.body == &body);
  CHECK_EQ(torso.def->def_name, "Torso");
  CHECK_EQ(torso.coverage_abs_with_children, 1.0f);
  CHECK_NEAR(torso.coverage_abs, 0.15f, 1e-6f);
  CHECK(torso.height == BodyPartHeight::Middle);
  CHECK(torso.depth == BodyPartDepth::Outside);

  const BodyPartRecord& neck = human_part(body, "Neck");
  CHECK(neck.parent == &torso);
  CHECK_EQ(neck.index, 12);
  CHECK_NEAR(neck.coverage_abs_with_children, 0.075f, 1e-6f);
  CHECK_NEAR(neck.coverage_abs, 0.015f, 1e-6f);
  CHECK(neck.height == BodyPartHeight::Top);

  const BodyPartRecord& head = human_part(body, "Head");
  CHECK(head.parent == &neck);
  CHECK_EQ(head.index, 13);
  CHECK_NEAR(head.coverage_abs_with_children, 0.06f, 1e-6f);
  CHECK_NEAR(head.coverage_abs, 0.0174f, 1e-6f);

  const BodyPartRecord& brain = human_part(body, "Brain");
  CHECK_EQ(brain.index, 15);
  REQUIRE(brain.parent != nullptr);
  CHECK_EQ(brain.parent->def->def_name, "Skull");
  CHECK_NEAR(brain.coverage_abs, 0.00864f, 1e-6f);
  CHECK(brain.depth == BodyPartDepth::Inside);
  // Height is inherited through the head from the neck.
  CHECK(brain.height == BodyPartHeight::Top);

  const BodyPartRecord& left_arm = human_part(body, "left arm");
  CHECK_EQ(left_arm.def->def_name, "Arm");
  CHECK_NEAR(left_arm.coverage_abs_with_children, 0.0924f, 1e-6f);
  CHECK_NEAR(left_arm.coverage_abs, 0.060984f, 1e-6f);
  CHECK(left_arm.height == BodyPartHeight::Middle);
  CHECK(left_arm.depth == BodyPartDepth::Outside);
  const BodyPartRecord& left_hand = human_part(body, "left hand");
  CHECK(left_hand.parent == &left_arm);
  CHECK_NEAR(left_hand.coverage_abs, 0.00827904f, 1e-7f);
  CHECK(left_hand.height == BodyPartHeight::Bottom);
  const BodyPartRecord& left_leg = human_part(body, "left leg");
  CHECK_NEAR(left_leg.coverage_abs, 0.098f, 1e-6f);
  CHECK(left_leg.is_in_group(pack.find<BodyPartGroupDef>("Legs")));
  CHECK(!left_leg.is_in_group(pack.find<BodyPartGroupDef>("Torso")));
  CHECK_EQ(human_part(body, "Waist").coverage_abs, 0.0f);
  CHECK(human_part(body, "Pelvis").height == BodyPartHeight::Bottom);
  CHECK(human_part(body, "Pelvis").depth == BodyPartDepth::Inside);

  const BodyPartTagDef* consciousness = pack.find<BodyPartTagDef>("ConsciousnessSource");
  REQUIRE(consciousness != nullptr);
  REQUIRE(body.parts_with_tag(consciousness).size() == 1u);
  CHECK(body.parts_with_tag(consciousness)[0] == &brain);
  CHECK_EQ(body.parts_with_tag(pack.find<BodyPartTagDef>("BreathingSource")).size(), 2u);
  CHECK(body.has_part_with_tag(pack.find<BodyPartTagDef>("BloodPumpingSource")));
  CHECK_EQ(body.parts_with_def(pack.find<BodyPartDef>("Finger")).size(), 10u);
  // Ears, nose, jaw, hands, fingers, feet and toes.
  CHECK_EQ(body.parts_vulnerable_to_frostbite.size(), 28u);
  CHECK(body.parts_vulnerable_to_frostbite[0] == &human_part(body, "left ear"));
  // canScarify: the torso, head, arms, legs, eyes and nose only.
  CHECK(pack.get<BodyPartDef>("Torso").can_scarify);
  CHECK(pack.get<BodyPartDef>("Nose").can_scarify);
  CHECK(!brain.def->can_scarify);
  CHECK(!pack.get<BodyPartDef>("Finger").can_scarify);
}

TEST_CASE("vanilla Human body lists each body part group's parts in AllParts order") {
  const DataPack& pack = *vanilla().pack;
  const BodyDef& body = pack.get<BodyDef>("Human");
  std::size_t listed = 0;
  for (const BodyPartGroupDef& group : pack.defs<BodyPartGroupDef>()) {
    std::vector<const BodyPartRecord*> expected;
    for (const BodyPartRecord* part : body.all_parts) {
      if (part->is_in_group(&group)) expected.push_back(part);
    }
    CHECK(body.parts_in_group(group) == expected);
    listed += expected.size();
  }
  CHECK(listed > 0u);
  // The left fist (LeftHand) is the left hand's five fingers, pinky first
  // (Bodies_Humanlike.xml); the hand itself is in Hands.
  const std::vector<const BodyPartRecord*>& left_hand = body.parts_in_group(pack.get<BodyPartGroupDef>("LeftHand"));
  REQUIRE(left_hand.size() == 5u);
  for (const BodyPartRecord* finger : left_hand) CHECK_EQ(finger->def->def_name, "Finger");
  CHECK_EQ(left_hand[0]->parent->def->def_name, "Hand");
}

TEST_CASE("vanilla Gun_BoltActionRifle carries its verb, stat bases and tools") {
  const DataPack& pack = *vanilla().pack;
  const ThingDef& gun = pack.get<ThingDef>("Gun_BoltActionRifle");
  CHECK_EQ(gun.label, "bolt-action rifle");
  CHECK_EQ(gun.thing_class, "ThingWithComps");
  CHECK(gun.category == ThingCategory::Item);
  CHECK(gun.is_weapon());
  CHECK(gun.is_ranged_weapon());
  CHECK(gun.is_weapon_using_projectiles());
  CHECK(gun.equipment_type == EquipmentType::Primary);
  CHECK(gun.tech_level == TechLevel::Industrial);

  REQUIRE(gun.verbs.size() == 1u);
  const VerbProperties& verb = gun.verbs[0];
  CHECK_EQ(verb.verb_class, "Verb_Shoot");
  // ThingDef.PostLoad names a lone verb after its weapon.
  CHECK_EQ(verb.label, "bolt-action rifle");
  CHECK_NEAR(verb.range, 36.9f, 1e-6f);
  CHECK_NEAR(verb.warmup_time, 1.7f, 1e-6f);
  CHECK_EQ(verb.burst_shot_count, 1);
  CHECK(verb.default_projectile == pack.find<ThingDef>("Bullet_BoltActionRifle"));
  // In 1.6 the cooldown and the four accuracies are stat bases on the weapon,
  // not verb members, so the verb keeps its defaults.
  CHECK_EQ(verb.default_cooldown_time, 0.0f);
  CHECK_EQ(verb.accuracy_touch, 1.0f);
  CHECK_NEAR(gun.stat_base("RangedWeapon_Cooldown", 0.0f), 1.5f, 1e-6f);
  CHECK_NEAR(gun.stat_base("AccuracyTouch", 0.0f), 0.65f, 1e-6f);
  CHECK_NEAR(gun.stat_base("AccuracyShort", 0.0f), 0.80f, 1e-6f);
  CHECK_NEAR(gun.stat_base("AccuracyMedium", 0.0f), 0.90f, 1e-6f);
  CHECK_NEAR(gun.stat_base("AccuracyLong", 0.0f), 0.80f, 1e-6f);
  CHECK_NEAR(gun.stat_base("Mass", 0.0f), 3.5f, 1e-6f);
  CHECK_NEAR(gun.stat_base("MaxHitPoints", 0.0f), 100.0f, 1e-6f);

  REQUIRE(gun.tools.size() == 2u);
  CHECK_EQ(gun.tools[0].id, "0");
  CHECK_EQ(gun.tools[0].label, "stock");
  CHECK_EQ(gun.tools[1].id, "1");
  CHECK_EQ(gun.tools[1].label, "barrel");
  REQUIRE(gun.tools[1].capacities.size() == 2u);
  CHECK(gun.tools[1].capacities[0] == pack.find<ToolCapacityDef>("Blunt"));
  CHECK(gun.tools[1].capacities[1] == pack.find<ToolCapacityDef>("Poke"));
  CHECK_EQ(gun.tools[1].power, 9.0f);
  CHECK_EQ(gun.tools[1].cooldown_time, 2.0f);
}

TEST_CASE("vanilla Bullet_BoltActionRifle projectile") {
  const DataPack& pack = *vanilla().pack;
  const ThingDef& bullet = pack.get<ThingDef>("Bullet_BoltActionRifle");
  CHECK(bullet.category == ThingCategory::Projectile);
  CHECK_EQ(bullet.thing_class, "Bullet");
  REQUIRE(bullet.projectile.has_value());
  const ProjectileProperties& projectile = *bullet.projectile;
  CHECK(projectile.damage_def == pack.find<DamageDef>("Bullet"));
  CHECK_EQ(projectile.damage_amount_base, 18);
  // Not set in the XML: the game derives the penetration from the damage.
  CHECK_EQ(projectile.armor_penetration_base, -1.0f);
  CHECK_EQ(projectile.speed, 70.0f);
  CHECK_EQ(projectile.stopping_power, 1.5f);
  CHECK(!projectile.fly_overhead);
  // BuildableDef.Altitude: AltitudeLayer.Projectile is layer 22, times 0.36585367.
  CHECK_EQ(bullet.altitude(), 22.0f * 0.36585367f);
  CHECK(!bullet.can_benefit_from_cover());
}

TEST_CASE("vanilla fields of verb use and damage: soundAttackChance, makesBlood and turrets") {
  const DataPack& pack = *vanilla().pack;
  // LifeStageDef.soundAttackChance keeps its C# default 0.25 unless the XML sets it.
  CHECK_EQ(pack.get<LifeStageDef>("HumanlikeAdult").sound_attack_chance, 0.25f);
  CHECK(pack.get<DamageDef>("Bullet").makes_blood);
  CHECK(!pack.get<DamageDef>("Flame").makes_blood);
  // ThingDef.CanBenefitFromCover: pawns and turrets (building.turretGunDef set).
  CHECK(pack.get<ThingDef>("Human").can_benefit_from_cover());
  CHECK(pack.get<ThingDef>("Turret_MiniTurret").can_benefit_from_cover());
  CHECK(!pack.get<ThingDef>("Sandbags").can_benefit_from_cover());
}

TEST_CASE("vanilla MeleeWeapon_Knife tools") {
  const DataPack& pack = *vanilla().pack;
  const ThingDef& knife = pack.get<ThingDef>("MeleeWeapon_Knife");
  CHECK(knife.is_weapon());
  CHECK(knife.is_melee_weapon());
  CHECK(!knife.is_ranged_weapon());
  CHECK(knife.verbs.empty());
  REQUIRE(knife.tools.size() == 3u);
  const char* const labels[] = {"handle", "blade", "point"};
  const char* const capacities[] = {"Blunt", "Cut", "Stab"};
  const float powers[] = {9.0f, 12.0f, 13.0f};
  const float cooldowns[] = {2.0f, 1.5f, 2.0f};
  for (std::size_t i = 0; i < 3; ++i) {
    const Tool& tool = knife.tools[i];
    CHECK_EQ(tool.id, std::to_string(i));
    CHECK_EQ(tool.label, labels[i]);
    REQUIRE(tool.capacities.size() == 1u);
    CHECK(tool.capacities[0] == pack.find<ToolCapacityDef>(capacities[i]));
    CHECK_EQ(tool.power, powers[i]);
    CHECK_EQ(tool.cooldown_time, cooldowns[i]);
    CHECK_EQ(tool.armor_penetration, -1.0f);
    CHECK(tool.hediff == nullptr);
  }
  CHECK(!knife.stuff_categories.empty());
}

TEST_CASE("vanilla Apparel_FlakVest armor and coverage") {
  const DataPack& pack = *vanilla().pack;
  const ThingDef& vest = pack.get<ThingDef>("Apparel_FlakVest");
  CHECK(vest.is_apparel());
  CHECK(!vest.is_weapon());
  CHECK_NEAR(vest.stat_base("ArmorRating_Sharp", 0.0f), 1.0f, 1e-6f);
  CHECK_NEAR(vest.stat_base("ArmorRating_Blunt", 0.0f), 0.36f, 1e-6f);
  CHECK_NEAR(vest.stat_base("ArmorRating_Heat", 0.0f), 0.27f, 1e-6f);
  CHECK_NEAR(vest.stat_base("Mass", 0.0f), 4.0f, 1e-6f);
  CHECK_NEAR(vest.stat_base("MaxHitPoints", 0.0f), 200.0f, 1e-6f);
  CHECK_NEAR(vest.stat_base(pack.get<StatDef>("ArmorRating_Sharp")), 1.0f, 1e-6f);
  CHECK_NEAR(vest.stat_base("Flammability", 0.0f), 0.6f, 1e-6f);
  // A stat the vest does not list falls back to the caller's default.
  CHECK_EQ(vest.stat_base("MoveSpeed", -7.0f), -7.0f);
  REQUIRE(vest.apparel.has_value());
  REQUIRE(vest.apparel->body_part_groups.size() == 2u);
  CHECK(vest.apparel->body_part_groups[0] == pack.find<BodyPartGroupDef>("Torso"));
  CHECK(vest.apparel->body_part_groups[1] == pack.find<BodyPartGroupDef>("Neck"));
  REQUIRE(vest.apparel->layers.size() == 1u);
  CHECK(vest.apparel->layers[0] == pack.find<ApparelLayerDef>("Middle"));
  REQUIRE(vest.apparel->tags.size() == 1u);
  CHECK_EQ(vest.apparel->tags[0], "IndustrialMilitaryBasic");
}

TEST_CASE("vanilla Gunshot hediff injury properties and comps") {
  const DataPack& pack = *vanilla().pack;
  const HediffDef& gunshot = pack.get<HediffDef>("Gunshot");
  CHECK_EQ(gunshot.hediff_class, "Hediff_Injury");
  CHECK_EQ(gunshot.label, "gunshot");
  CHECK_EQ(gunshot.label_noun, "a gunshot wound");
  CHECK(gunshot.tendable);
  CHECK(gunshot.display_wound);
  CHECK(gunshot.is_bad);
  REQUIRE(gunshot.injury_props.has_value());
  CHECK_NEAR(gunshot.injury_props->pain_per_severity, 0.0125f, 1e-7f);
  CHECK_NEAR(gunshot.injury_props->average_pain_per_severity_permanent, 0.00625f, 1e-7f);
  CHECK_NEAR(gunshot.injury_props->bleed_rate, 0.06f, 1e-7f);
  CHECK(!gunshot.injury_props->can_merge);
  REQUIRE(gunshot.comps.size() == 3u);
  CHECK(gunshot.comps[0]->as<HediffCompProperties_TendDuration>() != nullptr);
  const HediffCompProperties_Infecter* infecter = gunshot.comps[1]->as<HediffCompProperties_Infecter>();
  REQUIRE(infecter != nullptr);
  CHECK_NEAR(infecter->infection_chance, 0.15f, 1e-7f);
  CHECK(gunshot.comps[2]->as<HediffCompProperties_GetsPermanent>() != nullptr);
  CHECK_EQ(gunshot.comps[2]->class_name, "HediffCompProperties_GetsPermanent");
  CHECK(gunshot.comps[0]->comp == HediffCompClass::TendDuration);
  CHECK(gunshot.comps[1]->comp == HediffCompClass::Infecter);
  CHECK(gunshot.comps[2]->comp == HediffCompClass::GetsPermanent);
}

TEST_CASE("vanilla hediff comp properties resolve the comp class they name") {
  const DataPack& pack = *vanilla().pack;
  // RegenerationComa's HediffCompProperties_Disappears names
  // HediffComp_DisappearsPausable_LethalInjuries in compClass.
  const HediffDef& coma = pack.get<HediffDef>("RegenerationComa");
  REQUIRE(coma.comps.size() == 1u);
  CHECK_EQ(coma.comps[0]->comp_class, "HediffComp_DisappearsPausable_LethalInjuries");
  CHECK(coma.comps[0]->comp == HediffCompClass::DisappearsPausableLethalInjuries);
  // AlcoholHigh's HediffCompProperties_Effecter binds as the base, without a
  // compClass: its constructor's HediffComp_Effecter comes from the class name.
  const HediffDef& high = pack.get<HediffDef>("AlcoholHigh");
  REQUIRE(high.comps.size() == 2u);
  CHECK_EQ(high.comps[0]->class_name, "HediffCompProperties_Effecter");
  CHECK_EQ(high.comps[0]->comp_class_name(), "HediffComp_Effecter");
  CHECK(high.comps[0]->comp == HediffCompClass::Effecter);
  CHECK(high.comps[1]->comp == HediffCompClass::SeverityPerDay);
  // CombatCommandBuff's HediffComp_Link is a class the sim does not name.
  const HediffDef& buff = pack.get<HediffDef>("CombatCommandBuff");
  REQUIRE(buff.comps.size() == 3u);
  CHECK(buff.comps[0]->comp == HediffCompClass::Disappears);
  CHECK(buff.comps[1]->comp == HediffCompClass::DisappearsOnDeath);
  CHECK_EQ(buff.comps[2]->comp_class_name(), "HediffComp_Link");
  CHECK(buff.comps[2]->comp == HediffCompClass::Other);
}

TEST_CASE("vanilla DeathAcidifier binds the members its death draws read") {
  const DataPack& pack = *vanilla().pack;
  const HediffDef& acidifier = pack.get<HediffDef>("DeathAcidifier");
  const auto* dissolve = acidifier.comp_props<HediffCompProperties_DissolveGearOnDeath>();
  REQUIRE(dissolve != nullptr);
  CHECK_EQ(dissolve->fleck, "AcidCloud");
  CHECK(dissolve->mote.empty());
  CHECK_EQ(dissolve->mote_count, 6);
  CHECK_EQ(dissolve->mote_offset_range, FloatRange(0.25f, 0.75f));
  CHECK_EQ(dissolve->injury_created_on_death, &pack.get<HediffDef>("ChemicalBurn"));
  CHECK_EQ(dissolve->injury_count, IntRange(3, 6));
}

TEST_CASE("vanilla Human race properties") {
  const DataPack& pack = *vanilla().pack;
  const ThingDef& human = pack.get<ThingDef>("Human");
  CHECK(human.category == ThingCategory::Pawn);
  CHECK_EQ(human.thing_class, "Pawn");
  REQUIRE(human.race.has_value());
  const RaceProperties& race = *human.race;
  CHECK(race.body == pack.find<BodyDef>("Human"));
  CHECK_EQ(race.base_health_scale, 1.0f);
  CHECK_EQ(race.base_body_size, 1.0f);
  CHECK(race.intelligence == Intelligence::Humanlike);
  CHECK(race.humanlike());
  CHECK(race.tool_user());
  CHECK(race.is_flesh());
  CHECK(!race.is_mechanoid());
  CHECK(race.think_tree_main == pack.find<ThinkTreeDef>("Humanlike"));
  CHECK(race.think_tree_constant == pack.find<ThinkTreeDef>("HumanlikeConstant"));
  CHECK(race.food_type == FoodTypeFlags::OmnivoreHuman);
  REQUIRE(race.life_stage_ages.size() == 5u);
  const char* const stages[] = {"HumanlikeBaby", "HumanlikeChild", "HumanlikePreTeenager", "HumanlikeTeenager",
                                "HumanlikeAdult"};
  const float ages[] = {0.0f, 3.0f, 9.0f, 13.0f, 18.0f};
  for (std::size_t i = 0; i < 5; ++i) {
    CHECK(race.life_stage_ages[i].def == pack.find<LifeStageDef>(stages[i]));
    CHECK_EQ(race.life_stage_ages[i].min_age, ages[i]);
  }
  REQUIRE(race.think_tree_main != nullptr);
  REQUIRE(race.think_tree_main->think_root.has_value());
  CHECK_EQ(race.think_tree_main->think_root->class_name, "ThinkNode_Priority");
  CHECK(!race.think_tree_main->think_root->sub_nodes.empty());
}

TEST_CASE("vanilla Colonist and Mercenary_Gunner pawn kinds") {
  const DataPack& pack = *vanilla().pack;
  const PawnKindDef& colonist = pack.get<PawnKindDef>("Colonist");
  CHECK(colonist.race == pack.find<ThingDef>("Human"));
  REQUIRE(colonist.race_props() != nullptr);
  CHECK(colonist.race_props()->humanlike());
  CHECK_EQ(colonist.combat_power, 30.0f);
  CHECK(colonist.default_faction_def == pack.find<FactionDef>("PlayerColony"));
  CHECK(!colonist.is_fighter);
  REQUIRE(colonist.apparel_tags.size() == 1u);
  CHECK_EQ(colonist.apparel_tags[0], "IndustrialBasic");
  REQUIRE(colonist.initial_resistance_range.has_value());
  CHECK_EQ(colonist.initial_resistance_range->min, 13.0f);
  CHECK_EQ(colonist.initial_resistance_range->max, 21.0f);
  CHECK(colonist.backstory_filters.empty());

  const PawnKindDef& gunner = pack.get<PawnKindDef>("Mercenary_Gunner");
  CHECK_EQ(gunner.label, "mercenary gunner");
  CHECK(gunner.race == pack.find<ThingDef>("Human"));
  CHECK_EQ(gunner.combat_power, 85.0f);
  CHECK(gunner.is_fighter);
  CHECK(gunner.default_faction_def == pack.find<FactionDef>("Pirate"));
  CHECK_EQ(gunner.weapon_money.min, 330.0f);
  CHECK_EQ(gunner.weapon_money.max, 650.0f);
  REQUIRE(gunner.weapon_tags.size() == 1u);
  CHECK_EQ(gunner.weapon_tags[0], "Gun");
  CHECK_EQ(gunner.apparel_money.min, 1000.0f);
  CHECK_EQ(gunner.apparel_money.max, 1500.0f);
  REQUIRE(gunner.apparel_tags.size() == 5u);
  CHECK_EQ(gunner.apparel_tags[4], "BeltDefensePop");
  CHECK_EQ(gunner.gear_health_range.min, 0.7f);
  CHECK_EQ(gunner.gear_health_range.max, 3.2f);
  CHECK_NEAR(gunner.tech_hediffs_chance, 0.15f, 1e-7f);
  CHECK_EQ(gunner.apparel_allow_headgear_chance, 0.5f);
  REQUIRE(gunner.inventory_options.has_value());
  CHECK_NEAR(gunner.inventory_options->skip_chance, 0.9f, 1e-7f);
  REQUIRE(gunner.inventory_options->sub_options_choose_one.size() == 1u);
  const PawnInventoryOption& medicine = gunner.inventory_options->sub_options_choose_one[0];
  CHECK(medicine.thing_def == pack.find<ThingDef>("MedicineIndustrial"));
  CHECK_EQ(medicine.count_range.min, 1);
  CHECK_EQ(medicine.count_range.max, 1);
}

TEST_CASE("vanilla Pirate faction pawn group makers") {
  const DataPack& pack = *vanilla().pack;
  const FactionDef& pirate = pack.get<FactionDef>("Pirate");
  CHECK(pirate.tech_level == TechLevel::Spacer);
  CHECK(pirate.permanent_enemy);
  CHECK(!pirate.hidden);
  REQUIRE(pirate.backstory_filters.size() == 1u);
  REQUIRE(pirate.backstory_filters[0].categories.size() == 1u);
  CHECK_EQ(pirate.backstory_filters[0].categories[0], "Pirate");

  REQUIRE(pirate.pawn_group_makers.size() == 7u);
  const PawnGroupKindDef* combat = pack.find<PawnGroupKindDef>("Combat");
  REQUIRE(combat != nullptr);
  const PawnGroupMaker& main = pirate.pawn_group_makers[0];
  CHECK(main.kind_def == combat);
  CHECK_EQ(main.commonality, 100.0f);
  REQUIRE(main.options.size() == 13u);
  for (const PawnGenOption& option : main.options) {
    REQUIRE(option.kind != nullptr);
    CHECK(option.selection_weight > 0.0f);
    CHECK(option.cost() > 0.0f);
  }
  CHECK_EQ(pirate.pawn_group_makers[5].commonality, 2.5f);
  const PawnGroupMaker& settlement = pirate.pawn_group_makers[6];
  CHECK(settlement.kind_def == pack.find<PawnGroupKindDef>("Settlement"));
  // No commonality in the XML: the C# initializer.
  CHECK_EQ(settlement.commonality, 100.0f);
  CHECK_EQ(settlement.options.size(), 8u);
  CHECK(settlement.traders.empty());
}

TEST_CASE("vanilla BossDefs name the bossgroup kinds and their appearance ticks") {
  const DataPack& pack = *vanilla().pack;
  REQUIRE(pack.defs<BossDef>().size() == 3u);
  const BossDef& diabolus = pack.get<BossDef>("Diabolus");
  CHECK(diabolus.kind_def == &pack.get<PawnKindDef>("Mech_Diabolus"));
  CHECK_EQ(diabolus.appear_after_ticks, 7200000);
  CHECK(pack.get<BossDef>("Warqueen").kind_def == &pack.get<PawnKindDef>("Mech_Warqueen"));
  CHECK_EQ(pack.get<BossDef>("Apocriton").appear_after_ticks, 21600000);
}

TEST_CASE("vanilla AssaultColony duty think nodes") {
  const DataPack& pack = *vanilla().pack;
  const DutyDef& duty = pack.get<DutyDef>("AssaultColony");
  CHECK(duty.always_show_weapon);
  REQUIRE(duty.think_node.has_value());
  CHECK_EQ(duty.think_node->class_name, "ThinkNode_Priority");
  REQUIRE(duty.think_node->sub_nodes.size() == 8u);
  CHECK_EQ(duty.think_node->sub_nodes[0].class_name, "JobGiver_TakeCombatEnhancingDrug");
  const ThinkNodeSpec& subtree = duty.think_node->sub_nodes[1];
  CHECK_EQ(subtree.class_name, "ThinkNode_Subtree");
  REQUIRE(subtree.params.find("treeDef") != nullptr);
  CHECK_EQ(subtree.params.find("treeDef")->as_string(), "Abilities_Aggressive");
  CHECK(pack.find<ThinkTreeDef>("Abilities_Aggressive") != nullptr);
  const ThinkNodeSpec& fight = duty.think_node->sub_nodes[2];
  CHECK_EQ(fight.class_name, "JobGiver_AIFightEnemies");
  REQUIRE(fight.params.find("targetAcquireRadius") != nullptr);
  CHECK_EQ(fight.params.find("targetAcquireRadius")->as_string(), "65");
  REQUIRE(fight.params.find("targetKeepRadius") != nullptr);
  CHECK_EQ(fight.params.find("targetKeepRadius")->as_string(), "72");
  const ThinkNodeSpec& sapper = duty.think_node->sub_nodes[7];
  CHECK_EQ(sapper.class_name, "JobGiver_AISapper");
  REQUIRE(sapper.params.find("canMineNonMineables") != nullptr);
  CHECK_EQ(sapper.params.find("canMineNonMineables")->as_string(), "false");
  REQUIRE(duty.constant_think_node.has_value());
  CHECK_EQ(duty.constant_think_node->class_name, "ThinkNode_ConditionalCanPickupOpportunisticWeapon");
  REQUIRE(duty.constant_think_node->sub_nodes.size() == 1u);
  CHECK_EQ(duty.constant_think_node->sub_nodes[0].class_name, "JobGiver_PickUpOpportunisticWeapon");
}

TEST_CASE("vanilla PanicFlee mental state") {
  const DataPack& pack = *vanilla().pack;
  const MentalStateDef& panic = pack.get<MentalStateDef>("PanicFlee");
  CHECK_EQ(panic.label, "panic fleeing");
  CHECK_EQ(panic.source, "Core/Defs/MentalStateDefs/MentalStates_Special.xml");
  CHECK_EQ(panic.state_class, "MentalState_PanicFlee");
  CHECK_EQ(panic.worker_class, "MentalStateWorker");
  CHECK(panic.category == MentalStateCategory::Misc);
  CHECK(!panic.is_aggro());
  CHECK_EQ(panic.min_ticks_before_recovery, 10000);
  CHECK_NEAR(panic.recovery_mtb_days, 0.3f, 1e-7f);
  CHECK(panic.block_normal_thoughts);
  CHECK(panic.in_caravan_can_do);
  CHECK(panic.stops_jobs);
  CHECK(pack.get<MentalStateDef>("Berserk").is_aggro());
}

TEST_CASE("vanilla RaceProperties.roamMtbDays") {
  const DataPack& pack = *vanilla().pack;
  // Races_Animal_SheepGroup.xml: Sheep 5, Alpaca 3; the Human race leaves it null.
  CHECK(pack.get<ThingDef>("Sheep").race->roam_mtb_days == 5.0f);
  CHECK(pack.get<ThingDef>("Alpaca").race->roam_mtb_days == 3.0f);
  CHECK(!pack.get<ThingDef>("Human").race->roam_mtb_days.has_value());
}

TEST_CASE("vanilla BuildingProperties maxItemsInCell and sowTag after inheritance") {
  const DataPack& pack = *vanilla().pack;
  // Buildings_Furniture.xml: ShelfBase sets 3 (Shelf inherits it through StorageShelfBase), BookcaseBase
  // overrides it with 5; a wall keeps the default of 1.
  CHECK_EQ(pack.get<ThingDef>("Shelf").building->max_items_in_cell, 3);
  CHECK_EQ(pack.get<ThingDef>("Bookcase").building->max_items_in_cell, 5);
  CHECK_EQ(pack.get<ThingDef>("Wall").building->max_items_in_cell, 1);
  CHECK(pack.get<ThingDef>("HydroponicsBasin").building->sow_tag == "Hydroponic");
  CHECK(pack.get<ThingDef>("PlantPot").building->sow_tag == "Decorative");
  CHECK(!pack.get<ThingDef>("Wall").building->sow_tag.has_value());
}

TEST_CASE("vanilla ThingDef spawn and plant fields after inheritance") {
  const DataPack& pack = *vanilla().pack;
  // Ideology FloorCoverings.xml: BuildingFloorCoveringBase wipes plants and blocks its own altitude layer.
  const ThingDef& slab = pack.get<ThingDef>("MorbidSlab_Medium");
  CHECK(slab.wipes_plants);
  REQUIRE(slab.blocks_altitudes.size() == 1u);
  CHECK(slab.blocks_altitudes[0] == AltitudeLayer::FloorCoverings);
  CHECK(!pack.get<ThingDef>("Wall").wipes_plants);
  CHECK(pack.get<ThingDef>("Wall").blocks_altitudes.empty());
  // Various_Stone.xml: ChunkBase randomizes the rotation for its child ChunkSlagSteel and, through ChunkRockBase,
  // for ChunkGranite; Anomaly's MonolithFragment sets it itself.
  CHECK(pack.get<ThingDef>("ChunkSlagSteel").randomize_rotation_on_spawn);
  CHECK(pack.get<ThingDef>("ChunkGranite").randomize_rotation_on_spawn);
  CHECK(pack.get<ThingDef>("MonolithFragment").randomize_rotation_on_spawn);
  CHECK(!pack.get<ThingDef>("Steel").randomize_rotation_on_spawn);
  // Buildings_Furniture.xml: TableBase sets Eat (Table1x2c inherits it through TableGatherSpotBase), EndTable
  // overrides it with Item, ShelfBase sets Item and BookcaseBase overrides it with None.
  CHECK(pack.get<ThingDef>("Table1x2c").surface_type == SurfaceType::Eat);
  CHECK(pack.get<ThingDef>("EndTable").surface_type == SurfaceType::Item);
  CHECK(pack.get<ThingDef>("Shelf").surface_type == SurfaceType::Item);
  CHECK(pack.get<ThingDef>("Bookcase").surface_type == SurfaceType::None);
  // Buildings_Natural.xml: SteamGeyser blocks plants.
  CHECK(pack.get<ThingDef>("SteamGeyser").block_plants);
  CHECK(!pack.get<ThingDef>("Wall").block_plants);
  // Buildings_Production.xml: HydroponicsBasin is placed facing east; no door def sets defaultPlacingRot.
  CHECK(pack.get<ThingDef>("HydroponicsBasin").default_placing_rot == Rot4::east());
  CHECK(pack.get<ThingDef>("OrnateDoor").default_placing_rot == Rot4::north());
}

TEST_CASE("vanilla glow fields on terrain and CompProperties_Glower") {
  const DataPack& pack = *vanilla().pack;
  // Odyssey Terrain_Natural.xml: LavaBase glows at radius 3 with (214,94,4,0) for LavaDeep and LavaShallow.
  for (const char* lava : {"LavaDeep", "LavaShallow"}) {
    const TerrainDef& terrain = pack.get<TerrainDef>(lava);
    CHECK_EQ(terrain.glow_radius, 3.0f);
    CHECK(terrain.glow_color == ColorInt(214, 94, 4, 0));
  }
  CHECK_EQ(pack.get<TerrainDef>("Soil").glow_radius, 0.0f);
  CHECK(pack.get<TerrainDef>("Soil").glow_color == ColorInt(0, 0, 0, 0));
  // Buildings_Furniture.xml: StandingLamp (12, (214,148,94,0)) and SunLamp (14, (370,370,370,0)).
  const CompProperties_Glower* lamp = pack.get<ThingDef>("StandingLamp").comp_properties<CompProperties_Glower>();
  REQUIRE(lamp != nullptr);
  CHECK_EQ(lamp->glow_radius, 12.0f);
  CHECK(lamp->glow_color == ColorInt(214, 148, 94, 0));
  const CompProperties_Glower* sun = pack.get<ThingDef>("SunLamp").comp_properties<CompProperties_Glower>();
  REQUIRE(sun != nullptr);
  CHECK_EQ(sun->glow_radius, 14.0f);
  CHECK(sun->glow_color == ColorInt(370, 370, 370, 0));
}

TEST_CASE("vanilla plant properties bind cavePlant") {
  const DataPack& pack = *vanilla().pack;
  // Plants_Cave.xml: CavePlantBase sets cavePlant, so Glowstool is a cave plant; Plants_Special.xml sets it
  // on Plant_Timbershroom. PlantBase leaves it false, and a building has no plant properties.
  for (const char* cave : {"Glowstool", "Plant_Timbershroom"}) {
    const ThingDef& def = pack.get<ThingDef>(cave);
    REQUIRE(def.plant.has_value());
    CHECK(def.plant->cave_plant);
  }
  REQUIRE(pack.get<ThingDef>("Plant_Potato").plant.has_value());
  CHECK(!pack.get<ThingDef>("Plant_Potato").plant->cave_plant);
  CHECK(!pack.get<ThingDef>("Wall").plant.has_value());
}

TEST_CASE("vanilla power and mannable comps bind as their own classes") {
  const Vanilla& v = vanilla();
  const DataPack& pack = *v.pack;
  for (const char* known : {"CompProperties_Power", "CompProperties_Battery", "CompProperties_Mannable"}) {
    CHECK(!v.report.unknown_classes.contains("ThingDef.comps[](" + std::string(known) + ")"));
  }
  // Turret_MiniTurret names CompPowerTrader in XML and draws 80 W; the wood-fired generator's CompPowerPlant
  // gives 1000 W (basePowerConsumption -1000). The Battery's class names CompPowerBattery in its constructor
  // and is a CompProperties_Power; the mortar's CompProperties_Mannable names CompMannable.
  const CompProperties_Power* turret_power =
      pack.get<ThingDef>("Turret_MiniTurret").comp_properties<CompProperties_Power>();
  REQUIRE(turret_power != nullptr);
  CHECK_EQ(turret_power->comp_class, "CompPowerTrader");
  CHECK_EQ(turret_power->base_power_consumption, 80.0f);
  CHECK(turret_power->is_consumer());
  CHECK(!turret_power->transmits_power);
  const CompProperties_Power* generator =
      pack.get<ThingDef>("WoodFiredGenerator").comp_properties<CompProperties_Power>();
  REQUIRE(generator != nullptr);
  CHECK_EQ(generator->comp_class, "CompPowerPlant");
  CHECK_EQ(generator->base_power_consumption, -1000.0f);
  CHECK(generator->is_producer());
  CHECK(generator->transmits_power);
  const auto* generator_fuel = pack.get<ThingDef>("WoodFiredGenerator").comp_properties<CompProperties_Refuelable>();
  REQUIRE(generator_fuel != nullptr);
  CHECK_EQ(generator_fuel->fuel_consumption_rate, 22.0f);
  CHECK(!generator_fuel->consume_fuel_only_when_used);
  const CompProperties_Battery* battery = pack.get<ThingDef>("Battery").comp_properties<CompProperties_Battery>();
  REQUIRE(battery != nullptr);
  CHECK_EQ(battery->class_name, "CompProperties_Battery");
  CHECK(battery->is_battery());
  CHECK(battery->transmits_power);
  CHECK(battery->short_circuit_in_rain);
  CHECK_EQ(battery->stored_energy_max, 600.0f);
  CHECK_EQ(battery->efficiency, 0.5f);

  for (const char* name : {"PowerConduit", "HiddenConduit", "WaterproofConduit"}) {
    const ThingDef& def = pack.get<ThingDef>(name);
    const CompProperties_Power* power = def.comp_properties<CompProperties_Power>();
    REQUIRE(power != nullptr);
    CHECK(power->is_transmitter());
    CHECK(power->transmits_power);
    REQUIRE(def.building.has_value());
    CHECK(def.building->is_power_conduit);
    CHECK(def.ever_transmits_power());
  }
  // HiddenConduit inherits the conduit comp and ThingDef flags. Its own
  // BuildingProperties block target selection and damage by attacks.
  const ThingDef& hidden = pack.get<ThingDef>("HiddenConduit");
  REQUIRE(hidden.building.has_value());
  CHECK(hidden.selectable && hidden.use_hit_points && hidden.destroyable);
  CHECK(!hidden.building->is_targetable);
  CHECK(!hidden.building->can_be_damaged_by_attacks);
  CHECK(hidden.building->ai_never_trash_this);

  const ThingDef& mortar = pack.get<ThingDef>("Turret_Mortar");
  const CompProperties_Mannable* mannable = mortar.comp_properties<CompProperties_Mannable>();
  REQUIRE(mannable != nullptr);
  CHECK_EQ(mannable->comp_class, "CompMannable");
  CHECK(mortar.comp_properties<CompProperties_Power>() == nullptr);
}

TEST_CASE("vanilla stunnable comps bind their affected damage types") {
  const Vanilla& v = vanilla();
  const DataPack& pack = *v.pack;
  CHECK(!v.report.unknown_classes.contains("ThingDef.comps[](CompProperties_Stunnable)"));
  // Buildings_Security_Turrets.xml: the mini-turret and the AutocannonTurret parent list Stun and EMP and
  // adapt to neither.
  for (const char* turret : {"Turret_MiniTurret", "Turret_Autocannon", "Turret_Sniper"}) {
    const CompProperties_Stunnable* stunnable = pack.get<ThingDef>(turret).comp_properties<CompProperties_Stunnable>();
    REQUIRE(stunnable != nullptr);
    CHECK_EQ(stunnable->comp_class, "CompStunnable");
    REQUIRE(stunnable->affected_damage_defs.size() == 2u);
    CHECK(stunnable->affected_damage_defs[0] == &pack.get<DamageDef>("Stun"));
    CHECK(stunnable->affected_damage_defs[1] == &pack.get<DamageDef>("EMP"));
    CHECK(stunnable->adaptable_damage_defs.empty());
  }
  CHECK(pack.get<ThingDef>("Wall").comp_properties<CompProperties_Stunnable>() == nullptr);
}

namespace {

template <class Props>
std::string comp_class_of(const DataPack& pack, const char* def_name) {
  const Props* props = pack.get<ThingDef>(def_name).comp_properties<Props>();
  return props == nullptr ? std::string("no comp") : props->comp_class;
}

}  // namespace

TEST_CASE("vanilla art comps bind as their own class") {
  const Vanilla& v = vanilla();
  const DataPack& pack = *v.pack;
  CHECK(!v.report.unknown_classes.contains("ThingDef.comps[](CompProperties_Art)"));
  // Core Weapons_Guns.xml (BaseHumanMakeableGun): a gun's art needs Excellent
  // quality. Buildings_Art.xml: the small sculpture names no quality, the
  // field's default Awful.
  const CompProperties_Art* gun = pack.get<ThingDef>("Gun_Revolver").comp_properties<CompProperties_Art>();
  REQUIRE(gun != nullptr);
  CHECK_EQ(gun->comp_class, "CompArt");
  CHECK_EQ(gun->min_quality_for_artistic, QualityCategory::Excellent);
  CHECK(!gun->must_be_full_grave);
  const CompProperties_Art* sculpture = pack.get<ThingDef>("SculptureSmall").comp_properties<CompProperties_Art>();
  REQUIRE(sculpture != nullptr);
  CHECK_EQ(sculpture->min_quality_for_artistic, QualityCategory::Awful);
  CHECK(sculpture->can_be_enjoyed_as_art);
}

TEST_CASE("vanilla refuelable and glower state comps bind as their own classes") {
  const Vanilla& v = vanilla();
  const DataPack& pack = *v.pack;
  for (const char* known : {"CompProperties_Refuelable", "CompProperties_Lightball", "CompProperties_Loudspeaker",
                            "CompProperties_RitualSignalSender", "CompProperties_MechGestatorTank",
                            "CompProperties_SendSignalOnCountdown", "CompProperties_SendSignalOnMotion",
                            "CompProperties_DisruptorFlare"}) {
    CHECK(!v.report.unknown_classes.contains("ThingDef.comps[](" + std::string(known) + ")"));
  }
  // Core Buildings_Furniture.xml: TorchBase holds 20 fuel and starts full. Royalty Buildings_Furniture.xml:
  // the Brazier holds 30 and starts empty. Buildings_Security_Turrets.xml: Turret_RocketswarmLauncher holds 12
  // and has fuel only when full.
  const CompProperties_Refuelable* torch = pack.get<ThingDef>("TorchLamp").comp_properties<CompProperties_Refuelable>();
  REQUIRE(torch != nullptr);
  CHECK_EQ(torch->comp_class, "CompRefuelable");
  CHECK_EQ(torch->fuel_capacity, 20.0f);
  CHECK_EQ(torch->initial_fuel_percent, 1.0f);
  CHECK_EQ(torch->minimum_fueled_threshold, 0.0f);
  const CompProperties_Refuelable* brazier = pack.get<ThingDef>("Brazier").comp_properties<CompProperties_Refuelable>();
  REQUIRE(brazier != nullptr);
  CHECK_EQ(brazier->fuel_capacity, 30.0f);
  CHECK_EQ(brazier->initial_fuel_percent, 0.0f);
  const CompProperties_Refuelable* rockets =
      pack.get<ThingDef>("Turret_RocketswarmLauncher").comp_properties<CompProperties_Refuelable>();
  REQUIRE(rockets != nullptr);
  CHECK_EQ(rockets->fuel_capacity, 12.0f);
  CHECK_EQ(rockets->minimum_fueled_threshold, 12.0f);
  CHECK(!rockets->fuel_is_mortar_barrel);
  CHECK(rockets->consume_fuel_only_when_used);
  // Buildings_Security_Turrets.xml: the mortar's 20 barrel shots are a mortar barrel, which classic mortars
  // never wear down (CompRefuelable.ConsumeFuel). No vanilla def destroys itself on running out.
  const CompProperties_Refuelable* barrel =
      pack.get<ThingDef>("Turret_Mortar").comp_properties<CompProperties_Refuelable>();
  REQUIRE(barrel != nullptr);
  CHECK_EQ(barrel->fuel_capacity, 20.0f);
  CHECK(barrel->fuel_is_mortar_barrel);
  CHECK(!barrel->destroy_on_no_fuel);
  // The other classes name their comp in the constructor; the XML gives no compClass.
  CHECK_EQ(comp_class_of<CompProperties_Lightball>(pack, "LightBall"), "CompLightball");
  CHECK_EQ(comp_class_of<CompProperties_Loudspeaker>(pack, "Loudspeaker"), "CompLoudspeaker");
  CHECK_EQ(comp_class_of<CompProperties_RitualSignalSender>(pack, "ChristmasTree"), "CompRitualSignalSender");
  CHECK_EQ(comp_class_of<CompProperties_MechGestatorTank>(pack, "AncientMechGestatorTank"), "CompMechGestatorTank");
  CHECK_EQ(comp_class_of<CompProperties_SendSignalOnCountdown>(pack, "ActivatorCountdown"),
           "CompSendSignalOnCountdown");
  CHECK_EQ(comp_class_of<CompProperties_SendSignalOnMotion>(pack, "ActivatorProximity"), "CompSendSignalOnMotion");
  CHECK_EQ(comp_class_of<CompProperties_DisruptorFlare>(pack, "DisruptorFlare"), "CompDisruptorFlare");
}

TEST_CASE("vanilla stat parts bind as their own classes, highest priority first") {
  const Vanilla& v = vanilla();
  const DataPack& pack = *v.pack;
  for (const char* known : {"StatPart_Quality", "StatPart_Stuff", "StatPart_Age", "StatPart_Glow",
                            "StatPart_ShamblerCrawling", "StatPart_GearStatOffset", "StatPart_Health"}) {
    CHECK(!v.report.unknown_classes.contains("StatDef.parts[](" + std::string(known) + ")"));
  }
  // Parts no evaluated stat carries stay unknown and keep their class name.
  CHECK(v.report.unknown_classes.contains("StatDef.parts[](StatPart_Outdoors)"));

  // Stats.xml lists ArmorRating_Sharp's StatPart_Quality before its StatPart_Stuff
  // (priority 100); StatDef.PostLoad moves the stuff part first.
  const StatDef& sharp = pack.get<StatDef>("ArmorRating_Sharp");
  REQUIRE(sharp.parts.size() == 2u);
  const StatPart_Stuff* stuff = sharp.parts[0]->as<StatPart_Stuff>();
  REQUIRE(stuff != nullptr);
  CHECK_EQ(stuff->priority, 100.0f);
  CHECK_EQ(stuff->stuff_power_stat->def_name, "StuffPower_Armor_Sharp");
  CHECK_EQ(stuff->multiplier_stat->def_name, "StuffEffectMultiplierArmor");
  const StatPart_Quality* quality = sharp.parts[1]->as<StatPart_Quality>();
  REQUIRE(quality != nullptr);
  CHECK_EQ(quality->factor(QualityCategory::Good), 1.15f);
  CHECK_EQ(quality->factor(QualityCategory::Legendary), 1.8f);
  CHECK_EQ(quality->max_gain(QualityCategory::Legendary), 9999999.0f);
  CHECK(!quality->apply_to_negative_values);

  // MoveSpeed: StatPart_Glow with curve (0, 0.8) (0.3, 1), then the two parts without fields.
  const StatDef& move = pack.get<StatDef>("MoveSpeed");
  REQUIRE(move.parts.size() == 3u);
  const StatPart_Glow* glow = move.parts[0]->as<StatPart_Glow>();
  REQUIRE(glow != nullptr);
  CHECK(glow->pawn_only);
  CHECK(glow->humanlike_only);
  CHECK(glow->ignore_if_incapable_of_sight);
  CHECK(glow->ignore_if_prefers_darkness);
  CHECK_EQ(glow->factor_from_glow_curve.evaluate(0.0f), 0.8f);
  CHECK_EQ(glow->factor_from_glow_curve.evaluate(0.3f), 1.0f);
  CHECK(move.parts[1]->as<StatPart_RevenantSpeed>() != nullptr);
  CHECK(move.parts[2]->as<StatPart_TerrainMoveSpeed>() != nullptr);
}

TEST_CASE("vanilla cost lists, quality stuff modifiers and the nudity flag bind") {
  const DataPack& pack = *vanilla().pack;
  // Weapons_Guns.xml: the bolt-action rifle costs 60 steel and 3 components.
  const ThingDef& rifle = pack.get<ThingDef>("Gun_BoltActionRifle");
  REQUIRE(rifle.cost_list.size() == 2u);
  CHECK_EQ(rifle.cost_list[0].thing_def->def_name, "Steel");
  CHECK_EQ(rifle.cost_list[0].count, 60);
  CHECK_EQ(rifle.cost_list[1].thing_def->def_name, "ComponentIndustrial");
  CHECK_EQ(rifle.cost_list[1].count, 3);
  CHECK_EQ(rifle.cost_stuff_count, 0);
  CHECK(!rifle.cost_list_for_difficulty.has_value());
  const ThingDef& sword = pack.get<ThingDef>("MeleeWeapon_LongSword");
  CHECK(sword.cost_list.empty());
  CHECK_EQ(sword.cost_stuff_count, 100);
  // Buildings_Security.xml: the mortar's classic cost applies when classicMortars is off.
  const ThingDef& mortar = pack.get<ThingDef>("Turret_Mortar");
  REQUIRE(mortar.cost_list_for_difficulty.has_value());
  const CostListForDifficulty& classic = *mortar.cost_list_for_difficulty;
  CHECK_EQ(classic.difficulty_var, "classicMortars");
  CHECK(classic.invert);
  CHECK_EQ(classic.cost_stuff_count, 50);
  REQUIRE(classic.cost_list.size() == 2u);
  CHECK_EQ(classic.cost_list[1].thing_def->def_name, "ReinforcedBarrel");
  CHECK_EQ(classic.cost_list[1].count, 1);

  // Anomaly Items_Resource_Stuff.xml: bioferrite's psychic sensitivity factor by quality.
  const StuffProperties& bioferrite = *pack.get<ThingDef>("Bioferrite").stuff_props;
  REQUIRE(bioferrite.stat_factors_quality.size() == 1u);
  CHECK_EQ(bioferrite.stat_factors_quality[0].stat->def_name, "PsychicSensitivityFactor");
  CHECK_EQ(bioferrite.stat_factors_quality[0].value(QualityCategory::Awful), 1.06f);
  CHECK_EQ(bioferrite.stat_factors_quality[0].value(QualityCategory::Legendary), 1.2f);
  CHECK_EQ(bioferrite.stat_offsets_quality.size(), 2u);

  CHECK(!pack.get<ThingDef>("Apparel_ShieldBelt").apparel->counts_as_clothing_for_nudity);
  CHECK(pack.get<ThingDef>("Apparel_FlakVest").apparel->counts_as_clothing_for_nudity);
}

TEST_CASE("vanilla aptitudes bind as skill and level pairs") {
  const DataPack& pack = *vanilla().pack;
  // Anomaly Hediffs_Global_Misc.xml: Inhumanized takes 12 levels from Animals,
  // Social and Artistic, in that order.
  const HediffDef& inhumanized = pack.get<HediffDef>("Inhumanized");
  REQUIRE(inhumanized.aptitudes.size() == 3u);
  CHECK_EQ(inhumanized.aptitudes[0].skill, &pack.get<SkillDef>("Animals"));
  CHECK_EQ(inhumanized.aptitudes[1].skill, &pack.get<SkillDef>("Social"));
  CHECK_EQ(inhumanized.aptitudes[2].skill, &pack.get<SkillDef>("Artistic"));
  for (const Aptitude& aptitude : inhumanized.aptitudes) CHECK_EQ(aptitude.level, -12);
  CHECK(pack.get<HediffDef>("Gunshot").aptitudes.empty());
}

TEST_CASE("vanilla implied genes follow GeneDefGenerator.GetFromTemplate") {
  const DataPack& pack = *vanilla().pack;
  // AptitudeRemarkable over Shooting, SkillDef 0: display order 0 * 1000 + 30.
  const GeneDef& shooting = pack.get<GeneDef>("AptitudeRemarkable_Shooting");
  CHECK_EQ(pack.get<SkillDef>("Shooting").index, 0u);
  CHECK_EQ(shooting.gene_class, "Gene");
  CHECK_EQ(shooting.display_category, &pack.get<GeneCategoryDef>("Aptitudes"));
  CHECK_EQ(shooting.display_order_in_category, 30.0f);
  CHECK_EQ(shooting.selection_weight, 0.2f);
  CHECK_EQ(shooting.biostat_cpx, 2);
  CHECK_EQ(shooting.biostat_met, -3);
  REQUIRE(shooting.aptitudes.size() == 1u);
  CHECK_EQ(shooting.aptitudes[0].skill, &pack.get<SkillDef>("Shooting"));
  CHECK_EQ(shooting.aptitudes[0].level, 8);
  REQUIRE(shooting.passion_mod.has_value());
  CHECK_EQ(shooting.passion_mod->skill, &pack.get<SkillDef>("Shooting"));
  CHECK(shooting.passion_mod->mod_type == PassionModType::AddOneLevel);
  REQUIRE(shooting.exclusion_tags.size() == 1u);
  CHECK_EQ(shooting.exclusion_tags[0], "Aptitude_Shooting");
  CHECK(!shooting.is_random_chosen());
  CHECK(pack.get<GeneDef>("AptitudePoor_Melee").passion_mod == std::nullopt);
  CHECK(pack.get<GeneDef>("AptitudeTerrible_Melee").passion_mod->mod_type == PassionModType::DropAll);

  // ChemicalDependency over GoJuice, ChemicalDef 2: the template's minimum age
  // and biostats, no overdose or tolerance change for a dependency gene.
  const GeneDef& dependency = pack.get<GeneDef>("ChemicalDependency_GoJuice");
  CHECK_EQ(dependency.gene_class, "Gene_ChemicalDependency");
  CHECK(dependency.chemical == &pack.get<ChemicalDef>("GoJuice"));
  CHECK(dependency.chemical->addiction_hediff == &pack.get<HediffDef>("GoJuiceAddiction"));
  CHECK(pack.get<ChemicalDef>("Psychite").tolerance_hediff == &pack.get<HediffDef>("PsychiteTolerance"));
  CHECK_EQ(dependency.addiction_chance_factor, 0.0f);
  CHECK_EQ(dependency.min_age_active, 13.0f);
  CHECK_EQ(dependency.display_order_in_category, 2000.0f);
  CHECK_EQ(dependency.biostat_met, 4);
  CHECK_EQ(dependency.tolerance_buildup_factor, 1.0f);
  // AddictionResistant over Alcohol: the template's Alcohol override sets met
  // to -1, and Alcohol's geneToleranceBuildupFactorResist is 0.5.
  const GeneDef& resistant = pack.get<GeneDef>("AddictionResistant_Alcohol");
  CHECK_EQ(resistant.biostat_met, -1);
  CHECK_EQ(resistant.addiction_chance_factor, 0.5f);
  CHECK_EQ(resistant.tolerance_buildup_factor, 0.5f);

  // The xenotypes keep the implied genes they list (Biotech Xenotypes_Hussar.xml).
  const XenotypeDef& hussar = pack.get<XenotypeDef>("Hussar");
  CHECK(std::ranges::find(hussar.genes, &shooting) != hussar.genes.end());
  CHECK(std::ranges::find(hussar.genes, &pack.get<GeneDef>("ChemicalDependency_GoJuice")) != hussar.genes.end());
}

TEST_CASE("vanilla genes resolve their display category and RandomChosen") {
  const DataPack& pack = *vanilla().pack;
  // GeneDef.ResolveReferences: MoveSpeed_Space names no category.
  CHECK_EQ(pack.get<GeneDef>("MoveSpeed_Space").display_category, &pack.get<GeneCategoryDef>("Miscellaneous"));
  CHECK_EQ(pack.get<GeneCategoryDef>("Archite").display_priority_in_xenotype, 1000.0f);
  CHECK_EQ(pack.get<GeneCategoryDef>("Drugs").display_priority_in_xenotype, 0.0f);
  // GeneDef.RandomChosen: the flag wins over biostats (Tail_Furry has
  // complexity 1); biostats rule a gene out (FireSpew); otherwise any look
  // member, or render nodes, make it random (Hair_SnowWhite, Hair_BaldOnly,
  // Eyes_Red).
  CHECK(pack.get<GeneDef>("Tail_Furry").is_random_chosen());
  CHECK(!pack.get<GeneDef>("FireSpew").is_random_chosen());
  CHECK(pack.get<GeneDef>("Hair_SnowWhite").is_random_chosen());
  CHECK(pack.get<GeneDef>("Hair_BaldOnly").is_random_chosen());
  CHECK(pack.get<GeneDef>("Eyes_Red").is_random_chosen());
  CHECK(pack.get<GeneDef>("Skin_Melanin1").endogene_category == EndogeneCategory::Melanin);
  std::size_t random_chosen = 0;
  for (const GeneDef& gene : pack.defs<GeneDef>()) random_chosen += gene.is_random_chosen() ? 1u : 0u;
  CHECK_EQ(random_chosen, 74u);
}

TEST_CASE("vanilla recipes resolve their ingredient filters as ThingFilter.ResolveReferences does") {
  const DataPack& pack = *vanilla().pack;
  const ThingDef& steel = pack.get<ThingDef>("Steel");
  const ThingDef& plasteel = pack.get<ThingDef>("Plasteel");
  const ThingDef& component = pack.get<ThingDef>("ComponentSpacer");

  // Odyssey Recipes_Production.xml: three fixed ingredients, no workAmount.
  const RecipeDef& graser = pack.get<RecipeDef>("Make_BeamGraser");
  CHECK_EQ(graser.worker_class, "RecipeWorker");
  CHECK_EQ(graser.work_amount, -1.0f);
  CHECK_EQ(graser.ingredient_value_getter_class, "IngredientValueGetter_Volume");
  CHECK(graser.work_speed_stat == &pack.get<StatDef>("GeneralLaborSpeed"));
  // RecipeDef.ResolveReferences fills the work table stats the XML leaves out.
  CHECK(graser.work_table_speed_stat == &pack.get<StatDef>("WorkTableWorkSpeedFactor"));
  CHECK(graser.work_table_efficiency_stat == &pack.get<StatDef>("WorkTableEfficiencyFactor"));
  REQUIRE(graser.ingredients.size() == 3u);
  CHECK(graser.ingredients[0].is_fixed_ingredient());
  CHECK(graser.ingredients[0].fixed_ingredient() == &plasteel);
  CHECK_EQ(graser.ingredients[0].count, 30.0f);
  CHECK(graser.ingredients[1].fixed_ingredient() == &steel);
  CHECK_EQ(graser.ingredients[1].count, 30.0f);
  CHECK(graser.ingredients[2].fixed_ingredient() == &component);
  CHECK_EQ(graser.ingredients[2].count, 4.0f);
  CHECK_EQ(graser.fixed_ingredient_filter.allowed_def_count(), 3);
  REQUIRE(graser.products.size() == 1u);
  CHECK(graser.products[0].thing_def == &pack.get<ThingDef>("Gun_BeamGraser"));
  CHECK_EQ(graser.products[0].count, 1);
  REQUIRE(graser.skill_requirements.size() == 1u);
  CHECK(graser.skill_requirements[0].skill == &pack.get<SkillDef>("Crafting"));
  CHECK_EQ(graser.skill_requirements[0].min_level, 8);
  REQUIRE(graser.recipe_users.size() == 1u);
  CHECK(graser.recipe_users[0] == &pack.get<ThingDef>("FabricationBench"));
  CHECK(graser.is_ingredient(steel));
  CHECK(!graser.is_ingredient(pack.get<ThingDef>("Gold")));

  // ExciseCarcinoma's fixed filter: the Medicine category (MedicineHerbal,
  // MedicineIndustrial, MedicineUltratech in ThingDef order) minus
  // MedicineHerbal. Removing the first slot leaves the industrial medicine
  // first in the set's order, so it is AnyAllowedDef.
  const ThingFilter& medicine = pack.get<RecipeDef>("ExciseCarcinoma").fixed_ingredient_filter;
  CHECK_EQ(medicine.allowed_def_count(), 2);
  CHECK(!medicine.allows(pack.get<ThingDef>("MedicineHerbal")));
  CHECK(medicine.allows(pack.get<ThingDef>("MedicineUltratech")));
  CHECK(medicine.any_allowed_def() == &pack.get<ThingDef>("MedicineIndustrial"));
}

TEST_CASE("vanilla thing categories and recipe lists are derived in database order") {
  const DataPack& pack = *vanilla().pack;
  // ThingCategoryNodeDatabase.FinalizeInit: the BodyParts children in
  // ThingCategoryDef order, and BodyPartsBionic's things in ThingDef order.
  const ThingCategoryDef& body_parts = pack.get<ThingCategoryDef>("BodyParts");
  REQUIRE(body_parts.child_categories.size() == 8u);
  CHECK_EQ(body_parts.child_categories[0]->def_name, "BodyPartsNatural");
  CHECK_EQ(body_parts.child_categories[3]->def_name, "BodyPartsBionic");
  CHECK_EQ(body_parts.child_categories[7]->def_name, "BodyPartsGhoul");
  const ThingCategoryDef& bionic = pack.get<ThingCategoryDef>("BodyPartsBionic");
  CHECK(bionic.parent == &body_parts);
  REQUIRE(bionic.child_thing_defs.size() >= 7u);
  CHECK_EQ(bionic.child_thing_defs[0]->def_name, "BionicEye");
  CHECK_EQ(bionic.child_thing_defs[1]->def_name, "BionicArm");
  CHECK_EQ(bionic.child_thing_defs[6]->def_name, "DeathAcidifier");

  // ThingDef.AllRecipes: Human's 22 own recipes, then the 92 recipes listing
  // Human in recipeUsers, in RecipeDef order.
  const ThingDef& human = pack.get<ThingDef>("Human");
  REQUIRE(human.recipes.size() == 22u);
  REQUIRE(human.all_recipes.size() == 114u);
  CHECK_EQ(human.all_recipes[0]->def_name, "ExciseCarcinoma");
  CHECK_EQ(human.all_recipes[21]->def_name, "RemovePorcupineQuill");
  CHECK_EQ(human.all_recipes[22]->def_name, "InstallArchotechEye");

  const ThingDef& arm = pack.get<ThingDef>("BionicArm");
  REQUIRE(arm.tech_hediffs_tags.size() == 1u);
  CHECK_EQ(arm.tech_hediffs_tags[0], "Advanced");
  REQUIRE(arm.trade_tags.size() == 2u);
  CHECK_EQ(arm.trade_tags[1], "Bionic");
  CHECK(!pack.get<ThingDef>("Metalhorror").race->has_meat);
  CHECK(pack.get<ThingDef>("Human").race->has_meat);
}

TEST_CASE("vanilla work types and birthday hediff givers bind") {
  const DataPack& pack = *vanilla().pack;
  const WorkTypeDef& hunting = pack.get<WorkTypeDef>("Hunting");
  CHECK_EQ(hunting.natural_priority, 950);
  CHECK(hunting.disabled_for_slaves);
  REQUIRE(hunting.relevant_skills.size() == 2u);
  CHECK(hunting.relevant_skills[0] == &pack.get<SkillDef>("Shooting"));
  CHECK(hunting.relevant_skills[1] == &pack.get<SkillDef>("Animals"));
  CHECK(hunting.work_tags == (WorkTags::Violent | WorkTags::Hunting | WorkTags::Commoner | WorkTags::Shooting |
                              WorkTags::AllWork));
  // Human lifeStageWorkSettings, written <WorkTypeDefName>minAge</...>.
  const std::vector<LifeStageWorkSettings>& child_work = pack.get<ThingDef>("Human").race->life_stage_work_settings;
  REQUIRE(child_work.size() == 22u);
  CHECK(child_work[0].work_type == &pack.get<WorkTypeDef>("Firefighter"));
  CHECK_EQ(child_work[0].min_age, 7);
  CHECK(child_work[2].work_type == &pack.get<WorkTypeDef>("Doctor"));
  CHECK_EQ(child_work[2].min_age, 10);

  // OrganicStandard's seventh giver: carcinoma on birthdays.
  const HediffGiverSetDef& organic = pack.get<HediffGiverSetDef>("OrganicStandard");
  REQUIRE(organic.hediff_givers.size() > 6u);
  const auto* carcinoma = dynamic_cast<const HediffGiver_Birthday*>(organic.hediff_givers[6].get());
  REQUIRE(carcinoma != nullptr);
  CHECK(carcinoma->hediff == &pack.get<HediffDef>("Carcinoma"));
  CHECK(carcinoma->can_affect_any_live_part);
  CHECK_NEAR(carcinoma->average_severity_per_day_before_generation, 0.0005f, 1e-9f);
  REQUIRE(carcinoma->age_fraction_chance_curve.points().size() == 3u);
  CHECK_NEAR(carcinoma->age_fraction_chance_curve.evaluate(1.0f), 0.0011f, 1e-9f);
  CHECK(dynamic_cast<const HediffGiver_RandomAgeCurved*>(organic.hediff_givers[5].get()) != nullptr);
}

TEST_CASE("vanilla kind missing parts and the implant use effect bind") {
  const Vanilla& v = vanilla();
  const DataPack& pack = *v.pack;
  // Anomaly PawnKinds: the cult escapee may lack an arm and each eye; the blindhealer lacks both eyes.
  const std::vector<MissingPart>& escapee = pack.get<PawnKindDef>("CultEscapee").missing_parts;
  REQUIRE(escapee.size() == 3u);
  CHECK(escapee[0].body_part == &pack.get<BodyPartDef>("Arm"));
  CHECK(escapee[0].chance == std::optional<float>(0.5f));
  CHECK(escapee[0].injury == nullptr);
  CHECK(escapee[2].body_part == &pack.get<BodyPartDef>("Eye"));
  const std::vector<MissingPart>& blindhealer = pack.get<PawnKindDef>("Blindhealer").missing_parts;
  REQUIRE(blindhealer.size() == 2u);
  CHECK(!blindhealer[1].chance.has_value());
  CHECK(pack.get<PawnKindDef>("Colonist").missing_parts.empty());

  // Biotech Hediffs_Mechanitor.xml: the Mechlink installs MechlinkImplant on the brain, under the subclass
  // comp class it names.
  CHECK(!v.report.unknown_classes.contains("ThingDef.comps[](CompProperties_UseEffectInstallImplant)"));
  const auto* mechlink = pack.get<ThingDef>("Mechlink").comp_properties<CompProperties_UseEffectInstallImplant>();
  REQUIRE(mechlink != nullptr);
  CHECK(mechlink->hediff_def == &pack.get<HediffDef>("MechlinkImplant"));
  CHECK(mechlink->body_part == &pack.get<BodyPartDef>("Brain"));
  CHECK(mechlink->comp_class == "CompUseEffect_InstallImplantMechlink");
}

TEST_CASE("vanilla projectile interceptors and destroy-after-delay comps bind as their own classes") {
  const Vanilla& v = vanilla();
  const DataPack& pack = *v.pack;
  CHECK(!v.report.unknown_classes.contains("ThingDef.comps[](CompProperties_ProjectileInterceptor)"));
  CHECK(!v.report.unknown_classes.contains("ThingDef.comps[](CompProperties_DestroyAfterDelay)"));
  // Royalty Buildings_Exotic.xml: the burnout low-shield blocks ground projectiles in 4.9 cells, lets its own
  // side's shots out, is disarmed 600 ticks by EMP and burns out (KillFinalize) 1800 ticks after it spawns.
  const ThingDef& broadshield = pack.get<ThingDef>("BroadshieldProjector");
  const auto* low = broadshield.comp_properties<CompProperties_ProjectileInterceptor>();
  REQUIRE(low != nullptr);
  CHECK_EQ(low->comp_class, "CompProjectileInterceptor");
  CHECK_EQ(low->radius, 4.9f);
  CHECK(low->intercept_ground_projectiles);
  CHECK(!low->intercept_air_projectiles);
  CHECK(low->intercept_non_hostile_projectiles);
  CHECK(!low->intercept_outgoing_projectiles);
  CHECK_EQ(low->disarmed_by_emp_for_ticks, 600);
  CHECK_EQ(low->hit_points, -1);
  CHECK(!low->activated);
  const auto* burnout = broadshield.comp_properties<CompProperties_DestroyAfterDelay>();
  REQUIRE(burnout != nullptr);
  CHECK_EQ(burnout->delay_ticks, 1800);
  CHECK(burnout->destroy_mode == DestroyMode::KillFinalize);
  // Royalty Ethereal_Various.xml: the skipshield also stops outgoing projectiles, has no EMP rule and vanishes
  // after 900 ticks.
  const ThingDef& skipshield = pack.get<ThingDef>("BulletShieldPsychic");
  const auto* psychic = skipshield.comp_properties<CompProperties_ProjectileInterceptor>();
  REQUIRE(psychic != nullptr);
  CHECK_EQ(psychic->radius, 4.9f);
  CHECK(psychic->intercept_outgoing_projectiles);
  CHECK_EQ(psychic->disarmed_by_emp_for_ticks, 0);
  const auto* vanish = skipshield.comp_properties<CompProperties_DestroyAfterDelay>();
  REQUIRE(vanish != nullptr);
  CHECK_EQ(vanish->delay_ticks, 900);
  CHECK(vanish->destroy_mode == DestroyMode::Vanish);
  // Biotech Races_Mechanoids_Medium.xml: the legionary's shield has 200 hit points, restored at once after a
  // 5400-tick charge, and is disarmed 1500 ticks by EMP.
  const auto* legionary = pack.get<ThingDef>("Mech_Legionary").comp_properties<CompProperties_ProjectileInterceptor>();
  REQUIRE(legionary != nullptr);
  CHECK_EQ(legionary->radius, 3.0f);
  CHECK_EQ(legionary->hit_points, 200);
  CHECK(legionary->hit_points_restore_instantly_after_charge);
  CHECK_EQ(legionary->charge_duration_ticks, 5400);
  CHECK_EQ(legionary->recharge_hit_points_interval_ticks, 240);
  CHECK_EQ(legionary->disarmed_by_emp_for_ticks, 1500);
  CHECK(!legionary->intercept_non_hostile_projectiles);
}

TEST_CASE("vanilla path grid defs in database order") {
  const DataPack& pack = *vanilla().pack;
  // Core PathGridDefs/PathGrids.xml: Normal and Flying pass fences, FenceBlocked does not; only Flying flies.
  REQUIRE(pack.defs<PathGridDef>().size() == 3u);
  const PathGridDef& normal = pack.defs<PathGridDef>().at(0);
  const PathGridDef& fence_blocked = pack.defs<PathGridDef>().at(1);
  const PathGridDef& flying = pack.defs<PathGridDef>().at(2);
  CHECK_EQ(normal.def_name, "Normal");
  CHECK(normal.fence_passable);
  CHECK(!normal.flying);
  CHECK_EQ(fence_blocked.def_name, "FenceBlocked");
  CHECK(!fence_blocked.fence_passable);
  CHECK(!fence_blocked.flying);
  CHECK_EQ(flying.def_name, "Flying");
  CHECK(flying.fence_passable);
  CHECK(flying.flying);
  CHECK_EQ(normal.worker_type, "PathGrid");
}

TEST_CASE("vanilla utility packs bind their verb owner comps, the AI pack comp and the flyer properties") {
  const Vanilla& v = vanilla();
  const DataPack& pack = *v.pack;
  for (const char* known : {"CompProperties_ApparelReloadable", "CompProperties_ApparelVerbOwnerCharged",
                            "CompProperties_AIUSablePack", "CompProperties_MechPowerCell"}) {
    CHECK(!v.report.unknown_classes.contains("ThingDef.comps[](" + std::string(known) + ")"));
  }
  // Core Apparel_Packs.xml: the smokepop pack reloads 3 charges with 10 chemfuel.
  const auto* smokepop = pack.get<ThingDef>("Apparel_SmokepopBelt").comp_properties<CompProperties_ApparelReloadable>();
  REQUIRE(smokepop != nullptr);
  CHECK_EQ(smokepop->comp_class, "CompApparelReloadable");
  CHECK_EQ(smokepop->max_charges, 3);
  CHECK(!smokepop->destroy_on_empty);
  CHECK(smokepop->ammo_def == &pack.get<ThingDef>("Chemfuel"));
  CHECK_EQ(smokepop->ammo_count_to_refill, 10);
  CHECK(!smokepop->display_gizmo_while_undrafted);
  CHECK(smokepop->display_gizmo_while_drafted);
  // Royalty: the low-shield pack's one charge destroys it; the jump pack has 5 at 20 chemfuel each.
  const auto* broadshield =
      pack.get<ThingDef>("Apparel_PackBroadshield").comp_properties<CompProperties_ApparelVerbOwnerCharged>();
  REQUIRE(broadshield != nullptr);
  CHECK_EQ(broadshield->max_charges, 1);
  CHECK(broadshield->destroy_on_empty);
  CHECK(broadshield->as<CompProperties_ApparelReloadable>() != nullptr);
  const auto* jump = pack.get<ThingDef>("Apparel_PackJump").comp_properties<CompProperties_ApparelReloadable>();
  REQUIRE(jump != nullptr);
  CHECK_EQ(jump->max_charges, 5);
  CHECK_EQ(jump->ammo_count_per_charge, 20);
  // Anomaly: the turret pack is charged but not reloadable.
  const ThingDef& turret_pack = pack.get<ThingDef>("Apparel_PackTurret");
  const auto* turret_charges = turret_pack.comp_properties<CompProperties_ApparelVerbOwnerCharged>();
  REQUIRE(turret_charges != nullptr);
  CHECK_EQ(turret_charges->comp_class, "CompApparelVerbOwner_Charged");
  CHECK(turret_charges->as<CompProperties_ApparelReloadable>() == nullptr);
  CHECK(turret_charges->destroy_on_empty);
  CHECK(turret_charges->display_gizmo_while_undrafted);
  // The firefoam pop pack: its AI comp is CompFirefoamPack, checked every 60 ticks.
  const auto* firefoam = pack.get<ThingDef>("Apparel_FirefoampopPack").comp_properties<CompProperties_AIUSablePack>();
  REQUIRE(firefoam != nullptr);
  CHECK_EQ(firefoam->comp_class, "CompFirefoamPack");
  CHECK_EQ(firefoam->check_interval, 60);
  // The tactical turret's battery lasts 12500 ticks and does not kill it.
  const auto* cell = pack.get<ThingDef>("Turret_TacticalTurret").comp_properties<CompProperties_MechPowerCell>();
  REQUIRE(cell != nullptr);
  CHECK_EQ(cell->total_power_ticks, 12500);
  CHECK(!cell->kill_when_depleted);
  // Core Ethereal_Various.xml: PawnFlyer flies 12 cells a second for at least half a second, a fifth of the
  // flight ahead after a tenth of the time; Anomaly's consume leap only flies lower.
  const ThingDef& flyer = pack.get<ThingDef>("PawnFlyer");
  REQUIRE(flyer.pawn_flyer.has_value());
  CHECK_EQ(flyer.pawn_flyer->worker_class, "PawnFlyerWorker");
  CHECK_EQ(flyer.pawn_flyer->flight_speed, 12.0f);
  CHECK_EQ(flyer.pawn_flyer->flight_duration_min, 0.5f);
  CHECK_EQ(flyer.pawn_flyer->height_factor, 2.0f);
  CHECK_EQ(flyer.pawn_flyer->stun_duration_ticks_range.min, 0);
  CHECK_EQ(flyer.pawn_flyer->stun_duration_ticks_range.max, 0);
  CHECK_EQ(flyer.pawn_flyer->progress_curve.evaluate(0.1f), 0.15f);
  CHECK_EQ(pack.get<ThingDef>("PawnFlyer_ConsumeLeap").pawn_flyer->height_factor, 0.5f);
}

namespace {

// PolyBase::as for every class T of the object's family against dynamic_cast.
template <class... Ts>
bool as_matches_dynamic_cast(const PolyBase& object, TypeList<Ts...>) {
  return ((object.as<Ts>() == dynamic_cast<const Ts*>(&object)) && ...);
}

template <class Base>
int check_family(const std::vector<Poly<Base>>& objects) {
  int checked = 0;
  for (const Poly<Base>& object : objects) {
    if (object == nullptr) continue;
    REQUIRE(object->poly_type == &typeid(*object));
    CHECK(as_matches_dynamic_cast(*object, typename PolyClasses<Base>::type{}));
    ++checked;
  }
  return checked;
}

}  // namespace

TEST_CASE("PolyBase::as answers every class of each bound object's family as dynamic_cast does") {
  const DataPack& pack = *vanilla().pack;
  int checked = 0;
  for (const ThingDef& def : pack.defs<ThingDef>()) {
    checked += check_family(def.comps);
    if (def.race.has_value()) checked += check_family(std::vector<Poly<DeathActionProperties>>{def.race->death_action});
  }
  for (const HediffDef& def : pack.defs<HediffDef>()) {
    checked += check_family(def.comps);
    checked += check_family(def.hediff_givers);
  }
  for (const HediffGiverSetDef& def : pack.defs<HediffGiverSetDef>()) checked += check_family(def.hediff_givers);
  for (const StatDef& def : pack.defs<StatDef>()) {
    checked += check_family(def.parts);
    checked += check_family(def.skill_need_offsets);
    checked += check_family(def.skill_need_factors);
  }
  for (const AbilityDef& def : pack.defs<AbilityDef>()) checked += check_family(def.comps);
  CHECK(checked > 1000);
}

TEST_CASE("PolyBase::as asks dynamic_cast for an object the binder did not make or a copy sliced to its base") {
  const DataPack& pack = *vanilla().pack;
  // Made outside the binder: no class record.
  const CompProperties_Shield fresh;
  CHECK(fresh.poly_type == nullptr);
  CHECK(fresh.as<CompProperties_Shield>() == &fresh);
  CHECK(fresh.as<CompProperties_Explosive>() == nullptr);
  // A copy of the same class keeps a record that is still its own.
  const CompProperties_Shield* belt = pack.get<ThingDef>("Apparel_ShieldBelt").comp_properties<CompProperties_Shield>();
  REQUIRE(belt != nullptr);
  const CompProperties_Shield copy = *belt;
  CHECK(copy.as<CompProperties_Shield>() == &copy);
  // A copy sliced to the base keeps the shield's record, which is not its type: the base is no shield.
  const CompProperties sliced = *belt;
  CHECK(sliced.poly_type == &typeid(CompProperties_Shield));
  CHECK(sliced.as<CompProperties_Shield>() == nullptr);
  CHECK(sliced.as<CompProperties>() == &sliced);
  // CompProperties_ApparelReloadable derives from ApparelVerbOwnerCharged and ApparelVerbOwner.
  const auto* jump = pack.get<ThingDef>("Apparel_PackJump").comp_properties<CompProperties_ApparelVerbOwner>();
  REQUIRE(jump != nullptr);
  CHECK(jump->as<CompProperties_ApparelReloadable>() == jump);
  CHECK(jump->as<CompProperties_ApparelVerbOwnerCharged>() == jump);
}

TEST_CASE("vanilla comp properties resolve the ThingComp class they name") {
  const DataPack& pack = *vanilla().pack;
  const auto comp_classes = [&](std::string_view def_name) {
    std::vector<ThingCompClass> result;
    for (const Poly<CompProperties>& comp : pack.get<ThingDef>(def_name).comps) result.push_back(comp->comp);
    return result;
  };
  const auto has = [](const std::vector<ThingCompClass>& comps, ThingCompClass comp) {
    return std::ranges::find(comps, comp) != comps.end();
  };
  // Core Races_Humanlike.xml: CompAttachBase (fire) among the pawn's comps.
  CHECK(has(comp_classes("Human"), ThingCompClass::AttachBase));
  // Core Apparel_Packs.xml: the firefoam pack's CompProperties_AIUSablePack names CompFirefoamPack; Biotech's tox
  // pack names CompToxPack beside its reloadable charges.
  CHECK(has(comp_classes("Apparel_FirefoampopPack"), ThingCompClass::FirefoamPack));
  CHECK(has(comp_classes("Apparel_PackTox"), ThingCompClass::ToxPack));
  CHECK(has(comp_classes("Apparel_PackTox"), ThingCompClass::ApparelReloadable));
  // Core Weapons_Grenades.xml: a frag grenade is equippable; Royalty's low-shield projector intercepts and burns out.
  CHECK(has(comp_classes("Weapon_GrenadeFrag"), ThingCompClass::Equippable));
  CHECK(has(comp_classes("BroadshieldProjector"), ThingCompClass::ProjectileInterceptor));
  CHECK(has(comp_classes("BroadshieldProjector"), ThingCompClass::DestroyAfterDelay));
  // No tick dispatches on the shield belt's five comps (CompShield is found by its properties' class).
  const std::vector<ThingCompClass> belt = comp_classes("Apparel_ShieldBelt");
  CHECK_EQ(belt.size(), 5u);
  CHECK(std::ranges::all_of(belt, [](ThingCompClass comp) { return comp == ThingCompClass::Other; }));
}
