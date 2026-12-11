// DataPack::load on a synthetic pack: the three passes, the binder's value
// rules and the load report.

#include <stdexcept>
#include <string>

#include "rwsim/core/json.hpp"
#include "rwsim/data/bind.hpp"
#include "rwsim/data/body_defs.hpp"
#include "rwsim/data/damage_defs.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/faction_defs.hpp"
#include "rwsim/data/hediff_defs.hpp"
#include "rwsim/data/job_defs.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/pawn_kind_defs.hpp"
#include "rwsim/data/stat_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/data/verb_properties.hpp"
#include "rwsim/test/test.hpp"

using namespace rwsim;

namespace {

// Types are listed so that ThingDef comes before every type it references:
// pass 1 creates all defs before pass 2 binds any.
constexpr const char* kPack = R"json({
  "format": "rwsim-defs-1",
  "game_version": "1.6.test",
  "assembly_version": "1.6.0.0",
  "mods": ["ludeon.rimworld", "test.mod"],
  "defs": {
    "ResearchProjectDef": [{"defName": "Research_Thing"}],
    "ThingDef": [
      {
        "@source": "Test/Weapons.xml",
        "defName": "Gun_Test",
        "label": "test gun",
        "description": "A gun.",
        "thingClass": "ThingWithComps",
        "category": "Item",
        "tickerType": "Rare",
        "size": "(2,3)",
        "startingHpRange": "0.5~1",
        "statBases": {"ShootingAccuracyPawn": "0.96", "MarketValue": "100", "ShootingAccuracyPawn": "0.5"},
        "weaponTags": ["TestGun", "Industrial"],
        "defaultStuff": {"@IsNull": "true"},
        "apparel": {"@IsNull": "True"},
        "someUnknownMember": "1",
        "verbs": [
          {
            "verbClass": "Verb_Shoot",
            "range": "37",
            "warmupTime": "1.7",
            "defaultCooldownTime": "1.5",
            "burstShotCount": "3",
            "defaultProjectile": "Bullet_Test",
            "accuracyLong": "0.6"
          }
        ],
        "tools": [
          {"label": "stock", "capacities": ["Blunt"], "power": "9", "cooldownTime": "2", "hediff": "TestHediff"},
          {"label": "barrel", "capacities": ["Blunt", "NoSuchCapacity"], "power": "9", "hediff": "Missing_Hediff"}
        ],
        "comps": [
          {"@Class": "CompProperties_Explosive", "explosiveRadius": "2.5"},
          {"@Class": "RimWorld.CompProperties_Forbiddable", "allowNonPlayer": "true"},
          {"@Class": "CompProperties_Glower", "glowRadius": "12", "glowColor": "(214,148,94,0)"},
          {"@Class": "CompProperties_Power", "compClass": "CompPowerTrader", "basePowerConsumption": "30"}
        ]
      },
      {
        "defName": "Bullet_Test",
        "label": "test bullet",
        "thingClass": "Bullet",
        "category": "Projectile",
        "projectile": {
          "damageDef": "Bullet",
          "damageAmountBase": "11",
          "armorPenetrationBase": "0.2",
          "speed": "70",
          "stoppingPower": "1.5"
        }
      },
      {
        "defName": "TestRace",
        "label": "tester",
        "thingClass": "Pawn",
        "category": "Pawn",
        "someUnknownMember": "2",
        "race": {
          "body": "TestBody",
          "baseHealthScale": "1.5",
          "intelligence": "Humanlike",
          "thinkTreeMain": "TestTree",
          "foodType": "OmnivoreHuman",
          "lifeStageAges": [{"def": "TestStage", "minAge": "0"}, {"def": "TestStage", "minAge": "18"}]
        }
      },
      {
        "defName": "Wall_Test",
        "label": "test wall",
        "thingClass": "Building",
        "category": "Building",
        "altitudeLayer": "Building",
        "passability": "Impassable",
        "fillPercent": "1"
      },
      {
        "defName": "Turret_Test",
        "label": "test turret",
        "thingClass": "Building_TurretGun",
        "category": "Building",
        "building": {"isInert": "true", "turretGunDef": "Gun_Test"}
      },
      {
        "defName": "Steel_Test",
        "label": "test steel",
        "category": "Item",
        "stuffProps": {
          "categories": ["Metallic"],
          "statFactors": {"MarketValue": "1.9"},
          "statOffsets": {"MarketValue": "5"}
        }
      },
      {
        "defName": "Vest_Test",
        "label": "test vest",
        "category": "Item",
        "statBases": {"ArmorRating_Sharp": "1.0"},
        "apparel": {"bodyPartGroups": ["Torso", "Neck"], "layers": ["Middle"], "tags": ["Soldier"]}
      }
    ],
    "HediffDef": [
      {
        "defName": "TestHediff",
        "label": "test hediff",
        "hediffClass": "Hediff_Injury",
        "initialSeverity": "0.3",
        "comps": [{"@Class": "HediffCompProperties_Infecter", "infectionChance": "0.15"}],
        "injuryProps": {"bleedRate": "0.06", "canMerge": "false"}
      }
    ],
    "StatDef": [
      {"defName": "ShootingAccuracyPawn", "label": "shooting accuracy"},
      {"defName": "MarketValue"},
      {"defName": "ArmorRating_Sharp"}
    ],
    "ToolCapacityDef": [{"defName": "Blunt"}],
    "StuffCategoryDef": [{"defName": "Metallic"}],
    "ApparelLayerDef": [{"defName": "Middle", "drawOrder": "20"}],
    "DamageDef": [{"defName": "Bullet", "defaultDamage": "10"}],
    "BodyPartTagDef": [{"defName": "ConsciousnessSource", "vital": "true"}, {"defName": "ManipulationLimbCore"}],
    "BodyPartGroupDef": [{"defName": "Torso"}, {"defName": "Neck"}],
    "BodyPartDef": [
      {"defName": "TestTorso", "hitPoints": "40", "tags": ["ConsciousnessSource"]},
      {"defName": "TestArm", "hitPoints": "30", "tags": ["ManipulationLimbCore"], "frostbiteVulnerability": "1"},
      {"defName": "TestHead", "hitPoints": "25", "frostbiteVulnerability": "1"}
    ],
    "BodyDef": [
      {
        "defName": "TestBody",
        "corePart": {
          "def": "TestTorso",
          "height": "Middle",
          "depth": "Outside",
          "groups": ["Torso"],
          "parts": [
            {"def": "TestArm", "customLabel": "left arm", "coverage": "0.3", "groups": ["Torso"]},
            {"def": "TestHead", "coverage": "0.2", "height": "Top", "groups": ["Neck"]}
          ]
        }
      }
    ],
    "LifeStageDef": [{"defName": "TestStage"}],
    "SkillDef": [{"defName": "Shooting", "disablingWorkTags": ["Violent", "Shooting"]}],
    "ThinkTreeDef": [
      {
        "defName": "TestTree",
        "thinkRoot": {
          "@Class": "ThinkNode_Priority",
          "subNodes": [
            {"@Class": "JobGiver_AIFightEnemies", "targetAcquireRadius": "65", "targetKeepRadius": "72"},
            {
              "@Class": "ThinkNode_Tagger",
              "tagToGive": "Idle",
              "priority": "3",
              "subNodes": [{"@Class": "JobGiver_Wander"}]
            }
          ]
        }
      }
    ],
    "PawnKindDef": [
      {
        "defName": "TestKind",
        "race": "TestRace",
        "combatPower": "35",
        "backstoryCategories": ["Offworld"],
        "gearHealthRange": "0.7~2.3"
      }
    ],
    "FactionDef": [
      {
        "defName": "TestFaction",
        "backstoryCategories": ["Pirate"],
        "raidCommonalityFromPointsCurve": {"points": ["(0, 1)", "(1000, 2)"]},
        "backstoryFilters": [{"categories": ["Outlander"], "commonality": "0.5"}]
      }
    ],
    "TerrainDef": [{"defName": "Lava_Test", "glowRadius": "3", "glowColor": "(214,94,4)"}],
    "MentalStateDef": [
      {
        "defName": "TestPanic",
        "stateClass": "MentalState_PanicFlee",
        "category": "Misc",
        "ticksBetweenRamblingRange": "100~200",
        "nameColor": "(0.65, 0.9, 0.93)"
      }
    ]
  }
})json";

struct Loaded {
  BindReport report;
  std::shared_ptr<const DataPack> pack;
};

Loaded load_synthetic() {
  Loaded loaded;
  loaded.pack = DataPack::load(Json::parse(kPack), &loaded.report);
  return loaded;
}

}  // namespace

TEST_CASE("DataPack reads the pack header and skips unregistered def types") {
  Loaded loaded = load_synthetic();
  const DataPack& pack = *loaded.pack;
  CHECK_EQ(pack.game_version(), "1.6.test");
  CHECK_EQ(pack.assembly_version(), "1.6.0.0");
  REQUIRE(pack.mods().size() == 2u);
  CHECK_EQ(pack.mods()[0], "ludeon.rimworld");
  CHECK_EQ(pack.mods()[1], "test.mod");
  REQUIRE(loaded.report.skipped_def_types.size() == 1u);
  CHECK_EQ(loaded.report.skipped_def_types[0], "ResearchProjectDef");

  // Without a report the skipped types are simply dropped.
  std::shared_ptr<const DataPack> quiet = DataPack::load(Json::parse(kPack));
  CHECK(quiet != nullptr);
  CHECK_EQ(quiet->defs<ThingDef>().size(), 7u);
}

TEST_CASE("DataPack rejects packs it cannot load") {
  CHECK_THROWS_AS(DataPack::load(Json::parse(R"({"format": "other", "defs": {}})")), BindError);
  CHECK_THROWS_AS(DataPack::load(Json::parse(R"({"format": "rwsim-defs-1"})")), BindError);
  CHECK_THROWS_AS(DataPack::load(Json::parse(R"({"format": "rwsim-defs-1", "defs": {"StatDef": [{"label": "x"}]}})")),
                  BindError);
  CHECK_THROWS_AS(DataPack::load(Json::parse(
                      R"({"format": "rwsim-defs-1", "defs": {"StatDef": [{"defName": "A"}, {"defName": "A"}]}})")),
                  BindError);
  CHECK_THROWS_AS(DataPack::load_file(test::source_path("build/no-such-pack.json")), std::runtime_error);
}

TEST_CASE("Def::index follows list order and lookups find defs by name") {
  Loaded loaded = load_synthetic();
  const DataPack& pack = *loaded.pack;
  const Registry<StatDef>& stats = pack.defs<StatDef>();
  REQUIRE(stats.size() == 3u);
  CHECK_EQ(stats.at(0).def_name, "ShootingAccuracyPawn");
  CHECK_EQ(stats.at(0).index, 0);
  CHECK_EQ(stats.at(1).index, 1);
  CHECK_EQ(stats.at(2).def_name, "ArmorRating_Sharp");
  CHECK_EQ(stats.at(2).index, 2);
  CHECK_EQ(pack.get<ThingDef>("Gun_Test").index, 0);
  CHECK_EQ(pack.get<ThingDef>("Vest_Test").index, 6);
  CHECK(pack.find<ThingDef>("Nope") == nullptr);
  CHECK_THROWS_AS(pack.get<ThingDef>("Nope"), std::out_of_range);
  // Types the pack does not list have empty registries.
  CHECK_EQ(pack.defs<JobDef>().size(), 0u);
}

namespace {

// Derived data that counts how often it is made and resolves a def by name;
// a derived type may ask the pack for another while it is made.
struct DerivedStats {
  static inline int made = 0;
  const StatDef& accuracy;
  explicit DerivedStats(const DataPack& pack) : accuracy(pack.get<StatDef>("ShootingAccuracyPawn")) { ++made; }
};
struct DerivedNested {
  static inline int made = 0;
  const DerivedStats& stats;
  explicit DerivedNested(const DataPack& pack) : stats(pack.derived<DerivedStats>()) { ++made; }
};
struct DerivedMissing {
  explicit DerivedMissing(const DataPack& pack) { pack.get<StatDef>("NoSuchStat"); }
};

}  // namespace

TEST_CASE("DataPack makes each derived type once per pack and keeps it") {
  Loaded first = load_synthetic();
  Loaded second = load_synthetic();
  DerivedStats::made = 0;
  DerivedNested::made = 0;
  const DerivedNested& nested = first.pack->derived<DerivedNested>();
  CHECK_EQ(DerivedNested::made, 1);
  CHECK_EQ(DerivedStats::made, 1);
  CHECK(&nested.stats == &first.pack->derived<DerivedStats>());
  CHECK(&nested == &first.pack->derived<DerivedNested>());
  CHECK_EQ(DerivedStats::made, 1);
  CHECK(&nested.stats.accuracy == &first.pack->get<StatDef>("ShootingAccuracyPawn"));
  // Another pack makes its own.
  const DerivedStats& other = second.pack->derived<DerivedStats>();
  CHECK_EQ(DerivedStats::made, 2);
  CHECK(&other != &nested.stats);
  CHECK(&other.accuracy == &second.pack->get<StatDef>("ShootingAccuracyPawn"));
  // A type whose making throws is not kept: every call throws.
  CHECK_THROWS_AS(first.pack->derived<DerivedMissing>(), std::out_of_range);
  CHECK_THROWS_AS(first.pack->derived<DerivedMissing>(), std::out_of_range);
}

TEST_CASE("DataPack binds scalars, ranges, keyed lists, li lists and IsNull") {
  Loaded loaded = load_synthetic();
  const DataPack& pack = *loaded.pack;
  const ThingDef& gun = pack.get<ThingDef>("Gun_Test");
  CHECK_EQ(gun.source, "Test/Weapons.xml");
  CHECK_EQ(gun.label, "test gun");
  CHECK_EQ(gun.thing_class, "ThingWithComps");
  CHECK(gun.category == ThingCategory::Item);
  CHECK(gun.ticker_type == TickerType::Rare);
  CHECK_EQ(gun.size.x, 2);
  CHECK_EQ(gun.size.z, 3);
  CHECK_EQ(gun.starting_hp_range.min, 0.5f);
  CHECK_EQ(gun.starting_hp_range.max, 1.0f);

  // Keyed list: the duplicate stat is kept in document order.
  REQUIRE(gun.stat_bases.size() == 3u);
  CHECK(gun.stat_bases[0].stat == pack.find<StatDef>("ShootingAccuracyPawn"));
  CHECK_EQ(gun.stat_bases[0].value, 0.96f);
  CHECK(gun.stat_bases[1].stat == pack.find<StatDef>("MarketValue"));
  CHECK_EQ(gun.stat_bases[1].value, 100.0f);
  CHECK(gun.stat_bases[2].stat == pack.find<StatDef>("ShootingAccuracyPawn"));
  CHECK_EQ(gun.stat_bases[2].value, 0.5f);

  REQUIRE(gun.weapon_tags.size() == 2u);
  CHECK_EQ(gun.weapon_tags[0], "TestGun");
  CHECK_EQ(gun.weapon_tags[1], "Industrial");

  // IsNull on a def reference and on a nested class, in either letter case.
  CHECK(gun.default_stuff == nullptr);
  CHECK(!gun.apparel.has_value());
  CHECK(!gun.is_apparel());
  CHECK(gun.is_weapon());
  CHECK(gun.is_ranged_weapon());

  const SkillDef& shooting = pack.get<SkillDef>("Shooting");
  CHECK(shooting.disabling_work_tags == (WorkTags::Violent | WorkTags::Shooting));

  const MentalStateDef& panic = pack.get<MentalStateDef>("TestPanic");
  CHECK_EQ(panic.state_class, "MentalState_PanicFlee");
  CHECK(panic.category == MentalStateCategory::Misc);
  CHECK_EQ(panic.ticks_between_rambling_range.min, 100);
  CHECK_EQ(panic.ticks_between_rambling_range.max, 200);

  const PawnKindDef& kind = pack.get<PawnKindDef>("TestKind");
  CHECK_EQ(kind.gear_health_range.min, 0.7f);
  CHECK_EQ(kind.gear_health_range.max, 2.3f);
  CHECK_EQ(kind.combat_power, 35.0f);
}

TEST_CASE("DataPack binds verbs, tools, comps and references to defs listed later") {
  Loaded loaded = load_synthetic();
  const DataPack& pack = *loaded.pack;
  const ThingDef& gun = pack.get<ThingDef>("Gun_Test");

  REQUIRE(gun.verbs.size() == 1u);
  const VerbProperties& verb = gun.verbs[0];
  CHECK_EQ(verb.verb_class, "Verb_Shoot");
  CHECK_EQ(verb.range, 37.0f);
  CHECK_EQ(verb.warmup_time, 1.7f);
  CHECK_EQ(verb.default_cooldown_time, 1.5f);
  CHECK_EQ(verb.burst_shot_count, 3);
  CHECK_EQ(verb.accuracy_long, 0.6f);
  CHECK_EQ(verb.accuracy_touch, 1.0f);
  CHECK(verb.default_projectile == pack.find<ThingDef>("Bullet_Test"));
  // ThingDef.PostLoad: a lone verb is named after its weapon.
  CHECK_EQ(verb.label, "test gun");

  REQUIRE(gun.tools.size() == 2u);
  // ThingDef.PostLoad: tool ids are the tool indices.
  CHECK_EQ(gun.tools[0].id, "0");
  CHECK_EQ(gun.tools[1].id, "1");
  CHECK_EQ(gun.tools[0].label, "stock");
  CHECK_EQ(gun.tools[0].power, 9.0f);
  CHECK_EQ(gun.tools[0].cooldown_time, 2.0f);
  REQUIRE(gun.tools[0].capacities.size() == 1u);
  CHECK(gun.tools[0].capacities[0] == pack.find<ToolCapacityDef>("Blunt"));
  // HediffDef is listed after ThingDef in the pack; pass 1 created it first.
  CHECK(gun.tools[0].hediff == pack.find<HediffDef>("TestHediff"));
  // A missing list entry is dropped and a missing field reference stays null,
  // both counted rather than thrown.
  REQUIRE(gun.tools[1].capacities.size() == 1u);
  CHECK(gun.tools[1].hediff == nullptr);
  CHECK_EQ(loaded.report.missing_refs.size(), 2u);
  CHECK_EQ(loaded.report.missing_refs.at("ToolCapacityDef:NoSuchCapacity at ThingDef.tools[].capacities[]"), 1);
  CHECK_EQ(loaded.report.missing_refs.at("HediffDef:Missing_Hediff at ThingDef.tools[].hediff"), 1);

  REQUIRE(gun.comps.size() == 4u);
  const CompProperties_Explosive* explosive = gun.comps[0]->as<CompProperties_Explosive>();
  REQUIRE(explosive != nullptr);
  CHECK_EQ(explosive->class_name, "CompProperties_Explosive");
  CHECK_EQ(explosive->explosive_radius, 2.5f);
  CHECK(gun.comp_properties<CompProperties_Explosive>() == explosive);
  // An unknown Class binds as the base, keeps its name without the namespace
  // and is counted; its own members are not reported as unbound.
  CHECK(gun.comps[1]->as<CompProperties_Explosive>() == nullptr);
  CHECK_EQ(gun.comps[1]->class_name, "CompProperties_Forbiddable");
  CHECK_EQ(loaded.report.unknown_classes.size(), 1u);
  CHECK_EQ(loaded.report.unknown_classes.at("ThingDef.comps[](CompProperties_Forbiddable)"), 1);
  const CompProperties_Glower* glower = gun.comps[2]->as<CompProperties_Glower>();
  REQUIRE(glower != nullptr);
  CHECK_EQ(glower->glow_radius, 12.0f);
  CHECK(glower->glow_color == ColorInt(214, 148, 94, 0));
  const CompProperties_Power* power = gun.comps[3]->as<CompProperties_Power>();
  REQUIRE(power != nullptr);
  CHECK_EQ(power->comp_class, "CompPowerTrader");
  CHECK_EQ(power->base_power_consumption, 30.0f);
  // ParseHelper.ParseColorInt fills alpha with 255 when the text has three parts.
  const TerrainDef& lava = pack.get<TerrainDef>("Lava_Test");
  CHECK_EQ(lava.glow_radius, 3.0f);
  CHECK(lava.glow_color == ColorInt(214, 94, 4, 255));

  const HediffDef& hediff = pack.get<HediffDef>("TestHediff");
  CHECK_EQ(hediff.hediff_class, "Hediff_Injury");
  CHECK_EQ(hediff.initial_severity, 0.3f);
  REQUIRE(hediff.comps.size() == 1u);
  const HediffCompProperties_Infecter* infecter = hediff.comps[0]->as<HediffCompProperties_Infecter>();
  REQUIRE(infecter != nullptr);
  CHECK_EQ(infecter->infection_chance, 0.15f);
  REQUIRE(hediff.injury_props.has_value());
  CHECK_EQ(hediff.injury_props->bleed_rate, 0.06f);
  CHECK(!hediff.injury_props->can_merge);
}

TEST_CASE("ParseHelper.ParseColorInt reads each part permissively and alpha only from a fourth part") {
  // ParseColorInt trims leading '(', 'R', 'G', 'B', 'A' and trailing ')', splits on commas and reads each part
  // with ParseIntPermissive (an int, else a float truncated toward zero). Alpha is 255 unless there are exactly
  // four parts, so a fifth part leaves it at 255; fewer than three parts index past the split array.
  const auto glow_color = [](const std::string& text) {
    const std::string pack = R"({"format": "rwsim-defs-1", "defs": {"TerrainDef": [{"defName": "TestGlowFloor", )"
                             R"("glowColor": ")" + text + R"("}]}})";
    return DataPack::load(Json::parse(pack))->get<TerrainDef>("TestGlowFloor").glow_color;
  };
  CHECK(glow_color("RGBA(1.9,-2.5,30,4)") == ColorInt(1, -2, 30, 4));
  CHECK(glow_color("(10, 20, 30)") == ColorInt(10, 20, 30, 255));
  CHECK(glow_color("(1,2,3,4,5)") == ColorInt(1, 2, 3, 255));
  CHECK_THROWS_AS(glow_color("(1,2)"), BindError);
  CHECK_THROWS_AS(glow_color("(1,x,3)"), BindError);
}

TEST_CASE("DataPack binds the nested property classes") {
  Loaded loaded = load_synthetic();
  const DataPack& pack = *loaded.pack;

  const ThingDef& bullet = pack.get<ThingDef>("Bullet_Test");
  REQUIRE(bullet.projectile.has_value());
  CHECK(bullet.projectile->damage_def == pack.find<DamageDef>("Bullet"));
  CHECK_EQ(bullet.projectile->damage_amount_base, 11);
  CHECK_EQ(bullet.projectile->armor_penetration_base, 0.2f);
  CHECK_EQ(bullet.projectile->speed, 70.0f);
  CHECK_EQ(bullet.projectile->stopping_power, 1.5f);

  const ThingDef& race = pack.get<ThingDef>("TestRace");
  REQUIRE(race.race.has_value());
  CHECK(race.race->body == pack.find<BodyDef>("TestBody"));
  CHECK_EQ(race.race->base_health_scale, 1.5f);
  CHECK(race.race->intelligence == Intelligence::Humanlike);
  CHECK(race.race->humanlike());
  CHECK(race.race->think_tree_main == pack.find<ThinkTreeDef>("TestTree"));
  CHECK(race.race->food_type == FoodTypeFlags::OmnivoreHuman);
  REQUIRE(race.race->life_stage_ages.size() == 2u);
  CHECK(race.race->life_stage_ages[1].def == pack.find<LifeStageDef>("TestStage"));
  CHECK_EQ(race.race->life_stage_ages[1].min_age, 18.0f);

  // ThingDef.PostLoad: a Building without <building> gets the defaults.
  const ThingDef& wall = pack.get<ThingDef>("Wall_Test");
  REQUIRE(wall.building.has_value());
  CHECK(wall.building->is_edifice);
  CHECK(wall.is_edifice());
  CHECK(wall.passability == Traversability::Impassable);
  CHECK(wall.altitude_layer == AltitudeLayer::Building);
  CHECK(wall.fillage() == FillCategory::Full);

  const ThingDef& turret = pack.get<ThingDef>("Turret_Test");
  REQUIRE(turret.building.has_value());
  CHECK(turret.building->is_inert);
  CHECK(turret.building->turret_gun_def == pack.find<ThingDef>("Gun_Test"));

  const ThingDef& steel = pack.get<ThingDef>("Steel_Test");
  REQUIRE(steel.stuff_props.has_value());
  CHECK(steel.is_stuff());
  REQUIRE(steel.stuff_props->categories.size() == 1u);
  CHECK(steel.stuff_props->categories[0] == pack.find<StuffCategoryDef>("Metallic"));
  REQUIRE(steel.stuff_props->stat_factors.size() == 1u);
  CHECK(steel.stuff_props->stat_factors[0].stat == pack.find<StatDef>("MarketValue"));
  CHECK_EQ(steel.stuff_props->stat_factors[0].value, 1.9f);
  REQUIRE(steel.stuff_props->stat_offsets.size() == 1u);
  CHECK_EQ(steel.stuff_props->stat_offsets[0].value, 5.0f);

  const ThingDef& vest = pack.get<ThingDef>("Vest_Test");
  REQUIRE(vest.apparel.has_value());
  CHECK(vest.is_apparel());
  REQUIRE(vest.apparel->body_part_groups.size() == 2u);
  CHECK(vest.apparel->body_part_groups[0] == pack.find<BodyPartGroupDef>("Torso"));
  CHECK(vest.apparel->body_part_groups[1] == pack.find<BodyPartGroupDef>("Neck"));
  REQUIRE(vest.apparel->layers.size() == 1u);
  CHECK_EQ(vest.apparel->layers[0]->draw_order, 20);
  REQUIRE(vest.apparel->tags.size() == 1u);
  CHECK_EQ(vest.apparel->tags[0], "Soldier");
  REQUIRE(vest.stat_bases.size() == 1u);
  CHECK(vest.stat_bases[0].stat == pack.find<StatDef>("ArmorRating_Sharp"));
  CHECK_EQ(vest.stat_bases[0].value, 1.0f);
}

TEST_CASE("DataPack binds think trees with nested sub nodes and keeps node parameters") {
  Loaded loaded = load_synthetic();
  const ThinkTreeDef& tree = loaded.pack->get<ThinkTreeDef>("TestTree");
  REQUIRE(tree.think_root.has_value());
  const ThinkNodeSpec& root = *tree.think_root;
  CHECK_EQ(root.class_name, "ThinkNode_Priority");
  CHECK_EQ(root.priority, -1.0f);
  REQUIRE(root.sub_nodes.size() == 2u);

  const ThinkNodeSpec& fight = root.sub_nodes[0];
  CHECK_EQ(fight.class_name, "JobGiver_AIFightEnemies");
  CHECK(fight.sub_nodes.empty());
  REQUIRE(fight.params.is_object());
  CHECK_EQ(fight.params.size(), 2u);
  REQUIRE(fight.params.find("targetAcquireRadius") != nullptr);
  CHECK_EQ(fight.params.find("targetAcquireRadius")->as_string(), "65");
  CHECK_EQ(fight.params.find("targetKeepRadius")->as_string(), "72");
  CHECK(fight.params.find("@Class") == nullptr);

  const ThinkNodeSpec& tagger = root.sub_nodes[1];
  CHECK_EQ(tagger.class_name, "ThinkNode_Tagger");
  CHECK_EQ(tagger.priority, 3.0f);
  REQUIRE(tagger.params.find("tagToGive") != nullptr);
  CHECK_EQ(tagger.params.find("tagToGive")->as_string(), "Idle");
  CHECK(tagger.params.find("subNodes") == nullptr);
  REQUIRE(tagger.sub_nodes.size() == 1u);
  CHECK_EQ(tagger.sub_nodes[0].class_name, "JobGiver_Wander");
  CHECK(tagger.sub_nodes[0].params.is_object());
  CHECK_EQ(tagger.sub_nodes[0].params.size(), 0u);
}

TEST_CASE("DataPack resolves bodies the way BodyDef.ResolveReferences does") {
  Loaded loaded = load_synthetic();
  const DataPack& pack = *loaded.pack;
  const BodyDef& body = pack.get<BodyDef>("TestBody");
  REQUIRE(body.all_parts.size() == 3u);

  const BodyPartRecord& torso = *body.all_parts[0];
  CHECK(torso.def == pack.find<BodyPartDef>("TestTorso"));
  CHECK(torso.is_core_part());
  CHECK(torso.body == &body);
  CHECK_EQ(torso.index, 0);
  CHECK_EQ(torso.coverage_abs_with_children, 1.0f);
  // 1 - 0.3 - 0.2 of the whole body is the torso itself.
  CHECK_NEAR(torso.coverage_abs, 0.5f, 1e-6f);
  CHECK(torso.height == BodyPartHeight::Middle);
  CHECK(torso.depth == BodyPartDepth::Outside);

  const BodyPartRecord& arm = *body.all_parts[1];
  CHECK(arm.def == pack.find<BodyPartDef>("TestArm"));
  CHECK_EQ(arm.custom_label, "left arm");
  CHECK(arm.parent == &torso);
  CHECK(arm.body == &body);
  CHECK_EQ(arm.index, 1);
  CHECK_NEAR(arm.coverage_abs_with_children, 0.3f, 1e-6f);
  CHECK_NEAR(arm.coverage_abs, 0.3f, 1e-6f);
  // Undefined height and depth are inherited from the parent.
  CHECK(arm.height == BodyPartHeight::Middle);
  CHECK(arm.depth == BodyPartDepth::Outside);
  CHECK(arm.is_in_group(pack.find<BodyPartGroupDef>("Torso")));
  CHECK(!arm.is_in_group(pack.find<BodyPartGroupDef>("Neck")));

  const BodyPartRecord& head = *body.all_parts[2];
  CHECK(head.def == pack.find<BodyPartDef>("TestHead"));
  CHECK(head.height == BodyPartHeight::Top);
  CHECK_NEAR(head.coverage_abs, 0.2f, 1e-6f);
  CHECK_EQ(head.index, 2);

  const BodyPartTagDef* consciousness = pack.find<BodyPartTagDef>("ConsciousnessSource");
  const BodyPartTagDef* manipulation = pack.find<BodyPartTagDef>("ManipulationLimbCore");
  REQUIRE(body.parts_with_tag(consciousness).size() == 1u);
  CHECK(body.parts_with_tag(consciousness)[0] == &torso);
  CHECK(body.has_part_with_tag(manipulation));
  REQUIRE(body.parts_with_def(pack.find<BodyPartDef>("TestArm")).size() == 1u);
  CHECK(body.parts_with_def(pack.find<BodyPartDef>("TestArm"))[0] == &arm);
  REQUIRE(body.parts_vulnerable_to_frostbite.size() == 2u);
  CHECK(body.parts_vulnerable_to_frostbite[0] == &arm);
  CHECK(body.parts_vulnerable_to_frostbite[1] == &head);
}

TEST_CASE("DataPack folds backstoryCategories and binds curves") {
  Loaded loaded = load_synthetic();
  const DataPack& pack = *loaded.pack;

  const PawnKindDef& kind = pack.get<PawnKindDef>("TestKind");
  CHECK(kind.race == pack.find<ThingDef>("TestRace"));
  REQUIRE(kind.race_props() != nullptr);
  CHECK_EQ(kind.race_props()->base_health_scale, 1.5f);
  REQUIRE(kind.backstory_filters.size() == 1u);
  REQUIRE(kind.backstory_filters[0].categories.size() == 1u);
  CHECK_EQ(kind.backstory_filters[0].categories[0], "Offworld");
  CHECK_EQ(kind.backstory_filters[0].commonality, 1.0f);

  const FactionDef& faction = pack.get<FactionDef>("TestFaction");
  REQUIRE(faction.backstory_filters.size() == 2u);
  CHECK_EQ(faction.backstory_filters[0].categories[0], "Outlander");
  CHECK_EQ(faction.backstory_filters[0].commonality, 0.5f);
  CHECK_EQ(faction.backstory_filters[1].categories[0], "Pirate");
  CHECK_NEAR(faction.raid_commonality_from_points(500.0f), 1.5f, 1e-6f);
}

TEST_CASE("BindReport counts unbound members and prints a summary") {
  Loaded loaded = load_synthetic();
  // Everything else in the synthetic pack is bound or ignored.
  CHECK_EQ(loaded.report.unbound_members.size(), 1u);
  CHECK_EQ(loaded.report.unbound_members.at("ThingDef.someUnknownMember"), 2);
  CHECK(loaded.report.load_errors.empty());
  const std::string summary = loaded.report.summary();
  CHECK(summary.find("unbound members: 1 distinct, 2 total") != std::string::npos);
  CHECK(summary.find("ThingDef.someUnknownMember") != std::string::npos);
  CHECK(summary.find("skipped def types: 1") != std::string::npos);
}

TEST_CASE("power comp settings reject malformed authored values") {
  const Json pack = Json::parse(R"json({
    "format": "rwsim-defs-1",
    "defs": {"ThingDef": [{"defName": "GridWire", "comps": [
      {"@Class": "CompProperties_Power", "compClass": "CompPowerTransmitter", "transmitsPower": "maybe"}
    ]}]}
  })json");
  CHECK_THROWS_AS(DataPack::load(pack), BindError);
}
