// Schemas v4_gear and v4_ce_gear: the wear and outfit-swap orders, their
// cell features, and the decision clock while a pawn suits up.

#include <algorithm>
#include <cmath>
#include <optional>
#include <stdexcept>
#include <string>

#include "ce_env_fixture.hpp"
#include "env_fixture.hpp"
#include "rwsim/ai/gear.hpp"
#include "rwsim/combat/combat.hpp"
#include "rwsim/core/io.hpp"
#include "rwsim/data/damage_defs.hpp"
#include "rwsim/data/job_defs.hpp"
#include "rwsim/world/damage_info.hpp"
#include "rwsim/env/usable.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/world/outfit_stand.hpp"
#include "rwsim/world/thing_lifecycle.hpp"
#include "rwsim/world/thing_utility.hpp"

using namespace rwsim;
using namespace rwsim::env;
using namespace rwsim::env_test;

namespace {

// A drafted colonist in a shirt and pants with a revolver on the west of an
// open 40 x 40 arena, and a raider the tests disarm and park in the far
// corner, both under the policy.
scenario::ScenarioSpec gear_duel() {
  return spec_from(R"({
    "format": "rwsim-scenario-1",
    "name": "gear_duel",
    "map": {"generator": "open", "size": 40},
    "teams": [
      {"faction": "PlayerColony", "side": "west", "squads": [
        {"pawns": [{"kind": "Colonist", "weapon": "Gun_Revolver",
                    "apparel": [{"def": "Apparel_BasicShirt", "stuff": "Cloth"},
                                 {"def": "Apparel_Pants", "stuff": "Cloth"}]}], "lord": "none", "drafted": true}]},
      {"faction": "Pirate", "side": "east", "squads": [
        {"pawns": [{"kind": "Mercenary_Gunner", "weapon": "Gun_Revolver"}], "lord": "assault_colony"}]}
    ]
  })");
}

struct GearFight {
  Env env;
  SlotBuffers buffers;
  const StepResult* step = nullptr;
  ThingId colonist = kNoThing;
  ThingId raider = kNoThing;

  GearFight() : env(world_test::vanilla_pack(), gear_config()), buffers(env) {
    step = &env.reset(5, buffers.view());
    colonist = team_pawns(env, 0)[0];
    raider = team_pawns(env, 1)[0];
    World& world = env.simulation().world();
    Pawn& enemy = pawn_of(env, raider);
    destroy(world, *primary(enemy));
    set_position(enemy, Cell(38, 38));
  }

  static EnvConfig gear_config() {
    EnvConfig config = config_for(gear_duel(), {"policy", "policy"});
    config.observation_schema = "v4_gear";
    return config;
  }

  World& world() { return env.simulation().world(); }
  Pawn& pawn() { return pawn_of(env, colonist); }

  std::optional<int> colonist_slot() const {
    const auto decision = std::ranges::find(step->decisions, colonist, &DecisionRequest::pawn);
    return decision != step->decisions.end() ? std::optional<int>(decision->slot) : std::nullopt;
  }

  // One step: the colonist takes the action, everyone else Continue.
  void answer(const Action& colonist_action, int max_ticks = 1) {
    std::vector<Action> actions;
    for (const DecisionRequest& decision : step->decisions) {
      actions.push_back(decision.pawn == colonist ? colonist_action : Action{ActionKind::Continue});
    }
    step = &env.step(actions, buffers.view(), max_ticks);
  }

  // Answers the pending decisions with Continue and steps until the
  // colonist decides again; returns its slot.
  int next_colonist_decision() {
    for (int i = 0; i < 400; ++i) {
      answer({ActionKind::Continue});
      if (const auto slot = colonist_slot()) return *slot;
    }
    throw std::logic_error("the colonist never decided");
  }

  // The cell dx, dz from the colonist, mirrored toward the map's middle.
  Cell near(int dx, int dz) {
    const Cell at = pawn().position;
    return at + Cell(at.x > 20 ? -dx : dx, at.z > 20 ? -dz : dz);
  }

  // The legal Use ability of the row with the flag at the cell, Continue
  // without one.
  Action use_at(int slot, std::string_view flag, Cell cell) const {
    const auto& s = env.schema();
    const auto mask = buffers.mask(env, slot);
    for (int row = 0; row < kMaxAbilities; ++row) {
      if (mask[static_cast<std::size_t>(s.ability_mask_offset + row)] == 0 ||
          slot_feature(env, buffers, slot, "ability", row, flag) == 0.0f) {
        continue;
      }
      for (int target = kAbilityTargetCellBase; target < kAbilityTargets; ++target) {
        if (mask[static_cast<std::size_t>(s.ability_target1_mask_offset + row * kAbilityTargets + target)] == 0) {
          continue;
        }
        const Action use{ActionKind::UseAbility, row, target};
        if (env.resolve(slot, use).target.cell_of() == cell) return use;
      }
    }
    return {ActionKind::Continue};
  }

  float cell_feature(int slot, const Action& use, std::string_view field) const {
    return slot_feature(env, buffers, slot, "ability_cell", use.target - kAbilityTargetCellBase, field);
  }

  // Runs with Continue until the colonist's gear job ends; returns whether
  // the colonist decided at the step its GearDone came, and counts the
  // colonist's decisions while the job ran.
  bool run_out_gear_job(int& decisions_while_suiting) {
    for (int i = 0; i < 2000; ++i) {
      answer({ActionKind::Continue});
      const bool done = std::ranges::any_of(step->decision_events, [&](const DecisionEventRecord& e) {
        return e.pawn == colonist && e.event == DecisionEvent::GearDone;
      });
      if (done) return colonist_slot().has_value();
      if (colonist_slot()) ++decisions_while_suiting;
    }
    return false;
  }

  bool has_legal_ranged_attack(int slot) {
    const auto& s = env.schema();
    const auto mask = buffers.mask(env, slot);
    for (int option = 0; option < s.attack_options(); ++option) {
      if (mask[static_cast<std::size_t>(s.attack_mask_offset + option)] == 0) continue;
      const ResolvedAction attack = env.resolve(slot, {ActionKind::Attack, option});
      if (!combat::verb_is_melee(pawn(), attack.verb)) return true;
    }
    return false;
  }

  // A graze on a leg from the raider, between steps: the colonist's Hit.
  void graze_colonist() {
    DamageInfo dinfo;
    dinfo.def = &world().pack().get<DamageDef>("Bullet");
    dinfo.amount = 1.0f;
    dinfo.ignore_armor = true;
    dinfo.instigator = &pawn_of(env, raider);
    const auto& parts = health::body(pawn()).all_parts;
    for (std::size_t i = 0; i < parts.size(); ++i) {
      if (parts[i]->def->def_name == "Leg") dinfo.hit_part = static_cast<int>(i);
    }
    if (combat::take_damage(world(), pawn(), dinfo).total_damage_dealt <= 0.0f) {
      throw std::logic_error("the graze dealt nothing");
    }
  }
};

// The item, of the stuff given or else its def's default stuff.
Thing& spawn_item(World& world, std::string_view name, Cell cell, std::string_view stuff = {}) {
  const DataPack& pack = world.pack();
  const ThingDef& def = pack.get<ThingDef>(name);
  Thing& thing = make_thing(world, &def, stuff.empty() ? def.default_stuff : &pack.get<ThingDef>(stuff));
  spawn(world, thing, cell);
  return thing;
}

bool wears(const Pawn& pawn, std::string_view def) {
  return std::ranges::any_of(pawn.apparel, [&](const Thing* apparel) { return apparel->def->def_name == def; });
}

}  // namespace

TEST_CASE("gear observations append the declared fields to both mount schema families") {
  CHECK_EQ(schema_format(12), "rwsim-obs-schema-12");
  CHECK_EQ(schema_format(13), "rwsim-obs-schema-13");
  CHECK(ObservationSchema::v4_gear().base == &ObservationSchema::v4_mount());
  CHECK(ObservationSchema::v4_ce_gear().base == &ObservationSchema::v4_ce_mount());
  for (const ObservationSchema* schema : {&ObservationSchema::v4_gear(), &ObservationSchema::v4_ce_gear()}) {
    const auto& base = *schema->base;
    CHECK_EQ(ObservationSchema::named(schema->name), schema);
    const std::string path = "sim/env/tests/data/schema_" + schema->name + ".json";
    CHECK_EQ(schema_json(*schema).dump() + "\n", io::read_file(test::source_path(path)));
    CHECK_EQ(schema->token_mask_size, base.token_mask_size);
    CHECK_EQ(schema->action_mask_size, base.action_mask_size);
    for (const auto& family : base.families) {
      const auto& extended = schema->family(family.name);
      CHECK_EQ(extended.max_rows, family.max_rows);
      REQUIRE(extended.fields.size() >= family.fields.size());
      for (std::size_t i = 0; i < family.fields.size(); ++i) {
        CHECK_EQ(extended.fields[i].name, family.fields[i].name);
        CHECK_EQ(extended.fields[i].offset, family.fields[i].offset);
        CHECK_EQ(extended.fields[i].width, family.fields[i].width);
      }
    }
    const auto appended = [&](std::string_view family) {
      std::vector<std::string> names;
      const auto& fields = schema->family(family).fields;
      for (std::size_t i = base.family(family).fields.size(); i < fields.size(); ++i) names.push_back(fields[i].name);
      return names;
    };
    CHECK((appended("ability") == std::vector<std::string>{"is_wear_apparel", "is_use_outfit_stand"}));
    CHECK((appended("self") == std::vector<std::string>{"is_suiting_up", "suit_up_ticks_left"}));
    CHECK((appended("ability_cell") ==
           std::vector<std::string>{"generator_gear", "cell_has_apparel", "cell_has_outfit_stand",
                                    "gear_sharp_armor_delta", "gear_blunt_armor_delta", "gear_heat_armor_delta",
                                    "gear_gives_shield_belt", "gear_gives_utility_pack", "gear_gives_vacsuit",
                                    "gear_equip_delay_norm", "gear_stand_weapon_dps_delta", "gear_stand_weapon_emp"}));
  }
}

TEST_CASE("a policy colonist wears a vest from the ground and decides again only when the wear ends") {
  GearFight fight;
  Pawn& pawn = fight.pawn();
  Thing& vest = spawn_item(fight.world(), "Apparel_FlakVest", fight.near(4, 0));
  const int slot = fight.next_colonist_decision();
  const Action wear = fight.use_at(slot, "is_wear_apparel", vest.position);
  REQUIRE(wear.kind == ActionKind::UseAbility);
  CHECK_EQ(fight.cell_feature(slot, wear, "generator_gear"), 1.0f);
  CHECK_EQ(fight.cell_feature(slot, wear, "cell_has_apparel"), 1.0f);
  CHECK_EQ(fight.cell_feature(slot, wear, "cell_has_outfit_stand"), 0.0f);
  CHECK(fight.cell_feature(slot, wear, "gear_sharp_armor_delta") > 0.0f);
  CHECK(fight.cell_feature(slot, wear, "gear_equip_delay_norm") > 0.0f);
  CHECK_EQ(fight.cell_feature(slot, wear, "gear_gives_shield_belt"), 0.0f);
  CHECK_EQ(fight.cell_feature(slot, wear, "gear_stand_weapon_dps_delta"), 0.0f);
  // The expected delta is the self family's overall sharp armor after the
  // wear less before, on the same half scale.
  const float sharp_before = slot_feature(fight.env, fight.buffers, slot, "self", 0, "armor_sharp");

  fight.answer(wear);
  REQUIRE(on_gear_job(pawn));
  // Mid-job the self row shows the suit-up and the wait ahead.
  std::vector<float> features(static_cast<std::size_t>(fight.env.schema().feature_size));
  std::vector<std::uint8_t> tokens(static_cast<std::size_t>(fight.env.schema().token_mask_size));
  std::vector<std::uint8_t> mask(static_cast<std::size_t>(fight.env.schema().action_mask_size));
  fight.env.observe(fight.colonist, ObservationBuffers{features, tokens, mask});
  const auto& self = fight.env.schema().family("self");
  CHECK_EQ(features[static_cast<std::size_t>(self.feature_offset + self.field("is_suiting_up").offset)], 1.0f);
  CHECK(features[static_cast<std::size_t>(self.feature_offset + self.field("suit_up_ticks_left").offset)] > 0.0f);

  int decisions_while_suiting = 0;
  CHECK(fight.run_out_gear_job(decisions_while_suiting));
  CHECK_EQ(decisions_while_suiting, 0);
  CHECK(wears(pawn, "Apparel_FlakVest"));
  const int after = *fight.colonist_slot();
  CHECK(slot_feature(fight.env, fight.buffers, after, "self", 0, "armor_sharp") > sharp_before);
  CHECK_EQ(slot_feature(fight.env, fight.buffers, after, "self", 0, "is_suiting_up"), 0.0f);
}

TEST_CASE("a new order ends a colonist's wear while Continue keeps it") {
  for (const ActionKind order : {ActionKind::Continue, ActionKind::Move}) {
    GearFight fight;
    Pawn& pawn = fight.pawn();
    Thing& helmet = spawn_item(fight.world(), "Apparel_PowerArmorHelmet", fight.near(3, 2));
    const int slot = fight.next_colonist_decision();
    const Action wear = fight.use_at(slot, "is_wear_apparel", helmet.position);
    REQUIRE(wear.kind == ActionKind::UseAbility);
    fight.answer(wear);
    REQUIRE(on_gear_job(pawn));
    // A hit wakes the colonist mid-job.
    fight.graze_colonist();
    const int woken = fight.next_colonist_decision();
    REQUIRE(on_gear_job(pawn));
    if (order == ActionKind::Continue) {
      fight.answer({ActionKind::Continue});
      CHECK(on_gear_job(pawn));
    } else {
      const auto mask = fight.buffers.mask(fight.env, woken);
      const int move = first_legal(mask, fight.env.schema().move_mask_offset, kMaxCandidates);
      REQUIRE(move >= 0);
      fight.answer({ActionKind::Move, move});
      CHECK(!on_gear_job(pawn));
      CHECK(pawn.ai.intent.kind == IntentKind::Move);
      CHECK(!wears(pawn, "Apparel_PowerArmorHelmet"));
    }
  }
}

TEST_CASE("a shield belt worn through the env masks the colonist's revolver and a jump pack adds its row") {
  GearFight fight;
  Pawn& pawn = fight.pawn();
  Thing& belt = spawn_item(fight.world(), "Apparel_ShieldBelt", fight.near(2, 0));
  int slot = fight.next_colonist_decision();
  const Action wear_belt = fight.use_at(slot, "is_wear_apparel", belt.position);
  REQUIRE(wear_belt.kind == ActionKind::UseAbility);
  CHECK_EQ(fight.cell_feature(slot, wear_belt, "gear_gives_shield_belt"), 1.0f);
  CHECK_EQ(fight.cell_feature(slot, wear_belt, "gear_gives_utility_pack"), 0.0f);
  // The raider stands in revolver range from here on, unarmed.
  set_position(pawn_of(fight.env, fight.raider), fight.near(12, 0));
  slot = fight.next_colonist_decision();
  CHECK(fight.has_legal_ranged_attack(slot));
  fight.answer(fight.use_at(slot, "is_wear_apparel", belt.position));
  int decisions_while_suiting = 0;
  REQUIRE(fight.run_out_gear_job(decisions_while_suiting));
  REQUIRE(wears(pawn, "Apparel_ShieldBelt"));
  CHECK(!fight.has_legal_ranged_attack(*fight.colonist_slot()));

  Thing& pack = spawn_item(fight.world(), "Apparel_PackJump", fight.near(0, 2));
  slot = fight.next_colonist_decision();
  const Action wear_pack = fight.use_at(slot, "is_wear_apparel", pack.position);
  REQUIRE(wear_pack.kind == ActionKind::UseAbility);
  CHECK_EQ(fight.cell_feature(slot, wear_pack, "gear_gives_utility_pack"), 1.0f);
  fight.answer(wear_pack);
  REQUIRE(fight.run_out_gear_job(decisions_while_suiting));
  REQUIRE(wears(pawn, "Apparel_PackJump"));
  const int after = *fight.colonist_slot();
  bool pack_row = false;
  const auto mask = fight.buffers.mask(fight.env, after);
  for (int row = 0; row < kMaxAbilities; ++row) {
    if (mask[static_cast<std::size_t>(fight.env.schema().ability_mask_offset + row)] == 0) continue;
    for (int target = 0; target < kAbilityTargets && !pack_row; ++target) {
      const auto at = static_cast<std::size_t>(fight.env.schema().ability_target1_mask_offset + row * kAbilityTargets +
                                               target);
      if (mask[at] == 0) continue;
      pack_row = fight.env.resolve(after, {ActionKind::UseAbility, row, target}).usable.kind == UsableKind::Pack;
    }
  }
  CHECK(pack_row);
}

TEST_CASE("a policy colonist swaps its outfit and revolver for a stand's vest, helmet and charge rifle") {
  GearFight fight;
  Pawn& pawn = fight.pawn();
  World& world = fight.world();
  Thing& stand_thing = spawn_item(world, "Building_OutfitStand", fight.near(4, 3), "WoodLog");
  Building& stand = *as_building(stand_thing);
  stand.outfit_stand->allowed_categories = {"Weapons"};
  const DataPack& pack = world.pack();
  stand_add(stand, make_thing(world, &pack.get<ThingDef>("Apparel_FlakVest"), nullptr));
  stand_add(stand, make_thing(world, &pack.get<ThingDef>("Apparel_SimpleHelmet"), &pack.get<ThingDef>("Steel")));
  stand_add(stand, make_thing(world, &pack.get<ThingDef>("Gun_ChargeRifle"), nullptr));
  const int slot = fight.next_colonist_decision();
  const Action swap = fight.use_at(slot, "is_use_outfit_stand", stand.position);
  REQUIRE(swap.kind == ActionKind::UseAbility);
  CHECK_EQ(fight.cell_feature(slot, swap, "cell_has_outfit_stand"), 1.0f);
  CHECK_EQ(fight.cell_feature(slot, swap, "cell_has_apparel"), 0.0f);
  CHECK(fight.cell_feature(slot, swap, "gear_sharp_armor_delta") > 0.0f);
  CHECK(fight.cell_feature(slot, swap, "gear_stand_weapon_dps_delta") > 0.0f);
  CHECK_EQ(fight.cell_feature(slot, swap, "gear_stand_weapon_emp"), 0.0f);
  fight.answer(swap);
  REQUIRE(on_gear_job(pawn));
  int decisions_while_suiting = 0;
  CHECK(fight.run_out_gear_job(decisions_while_suiting));
  CHECK_EQ(decisions_while_suiting, 0);
  CHECK(wears(pawn, "Apparel_FlakVest"));
  CHECK(wears(pawn, "Apparel_SimpleHelmet"));
  REQUIRE(primary(pawn) != nullptr);
  CHECK_EQ(primary(pawn)->def->def_name, "Gun_ChargeRifle");
  const Thing* held = stand_held_weapon(stand);
  REQUIRE(held != nullptr);
  CHECK_EQ(held->def->def_name, "Gun_Revolver");
}

TEST_CASE("a non-colonist raider does not receive UseOutfitStand orders or stand cell features") {
  GearFight fight;
  World& world = fight.world();
  Pawn& raider = pawn_of(fight.env, fight.raider);
  Thing& stand_thing = spawn_item(world, "Building_OutfitStand", raider.position + Cell(-3, 0), "WoodLog");
  Building& stand = *as_building(stand_thing);
  stand.faction = fight.pawn().faction;
  const DataPack& pack = world.pack();
  stand_add(stand, make_thing(world, &pack.get<ThingDef>("Apparel_FlakVest"), nullptr));
  stand_add(stand, make_thing(world, &pack.get<ThingDef>("Gun_ChargeRifle"), nullptr));

  // Stepping until the raider decides: UseOutfitStand is neither offered nor legal,
  // and describe_gear hides the colony stand from the non-colonist.
  CHECK(!can_swap_at_outfit_stand(world, raider, stand));
  CHECK(!describe_gear(world, raider, stand.position).outfit_stand);
  std::optional<int> raider_slot;
  for (int i = 0; i < 400 && !raider_slot; ++i) {
    fight.answer({ActionKind::Continue});
    const auto it = std::ranges::find(fight.step->decisions, fight.raider, &DecisionRequest::pawn);
    if (it != fight.step->decisions.end()) raider_slot = it->slot;
  }
  REQUIRE(raider_slot.has_value());
  CHECK(fight.use_at(*raider_slot, "is_use_outfit_stand", stand.position).kind == ActionKind::Continue);
  for (int row = 0; row < kMaxAbilities; ++row) {
    CHECK_EQ(slot_feature(fight.env, fight.buffers, *raider_slot, "ability", row, "is_use_outfit_stand"), 0.0f);
  }
}

TEST_CASE("a CE policy colonist sees a vest's armor in mm RHA and wears it") {
  auto spec = ce_spec_from(R"({
    "format": "rwsim-scenario-1",
    "name": "ce_gear_duel",
    "map": {"generator": "open", "size": 40},
    "teams": [
      {"faction": "PlayerColony", "side": "west", "squads": [
        {"pawns": [{"kind": "Colonist", "weapon": "Gun_Revolver",
                    "apparel": [{"def": "Apparel_BasicShirt", "stuff": "Cloth"},
                                 {"def": "Apparel_Pants", "stuff": "Cloth"}]}], "lord": "none", "drafted": true}]},
      {"faction": "Pirate", "side": "east", "squads": [
        {"pawns": [{"kind": "Mercenary_Gunner", "weapon": "Gun_Revolver"}], "lord": "assault_colony"}]}
    ],
    "ruleset": "combat_extended",
    "mod_packs": ["mods/combat_extended.json"]
  })");
  auto config = ce_config_for(spec, {"policy", "policy"});
  config.observation_schema = "v4_ce_gear";
  Env env(ce_pack(), config);
  SlotBuffers buffers(env);
  const StepResult* step = &env.reset(7, buffers.view());
  const ThingId colonist = team_pawns(env, 0)[0];
  Pawn& pawn = pawn_of(env, colonist);
  World& world = env.simulation().world();
  Pawn& raider = pawn_of(env, team_pawns(env, 1)[0]);
  destroy(world, *primary(raider));
  set_position(raider, Cell(38, 38));
  // Combat Extended makes the vest of a Steeled stuff.
  Thing& vest = spawn_item(world, "Apparel_FlakVest", pawn.position + Cell(pawn.position.x > 20 ? -3 : 3, 0), "Steel");
  const GearDescription gear = describe_gear(world, pawn, vest.position);
  CHECK(gear.apparel);
  CHECK(gear.sharp_delta > 0.0f);
  std::optional<Action> wear;
  for (int i = 0; i < 400 && !wear; ++i) {
    std::vector<Action> actions;
    for (const DecisionRequest& decision : step->decisions) {
      Action action{ActionKind::Continue};
      if (decision.pawn == colonist) {
        const auto& s = env.schema();
        const auto mask = buffers.mask(env, decision.slot);
        for (int row = 0; row < kMaxAbilities && !wear; ++row) {
          if (mask[static_cast<std::size_t>(s.ability_mask_offset + row)] == 0 ||
              slot_feature(env, buffers, decision.slot, "ability", row, "is_wear_apparel") == 0.0f) {
            continue;
          }
          for (int target = kAbilityTargetCellBase; target < kAbilityTargets && !wear; ++target) {
            if (mask[static_cast<std::size_t>(s.ability_target1_mask_offset + row * kAbilityTargets + target)] == 0) {
              continue;
            }
            const Action use{ActionKind::UseAbility, row, target};
            if (env.resolve(decision.slot, use).target.cell_of() != vest.position) continue;
            wear = use;
            // Combat Extended's armor is in mm RHA, on the self family's
            // kRhaScale.
            const float shown = slot_feature(env, buffers, decision.slot, "ability_cell",
                                             target - kAbilityTargetCellBase, "gear_sharp_armor_delta");
            CHECK(std::abs(shown - gear.sharp_delta * 0.05f) < 1e-6f);
          }
        }
        if (wear) action = *wear;
      }
      actions.push_back(action);
    }
    step = &env.step(actions, buffers.view(), 1);
  }
  REQUIRE(wear.has_value());
  REQUIRE(on_gear_job(pawn));
  for (int i = 0; i < 2000 && on_gear_job(pawn); ++i) {
    std::vector<Action> actions(step->decisions.size(), Action{ActionKind::Continue});
    step = &env.step(actions, buffers.view(), 1);
  }
  CHECK(wears(pawn, "Apparel_FlakVest"));
}

TEST_CASE("a gear observation projects onto its mount schema: whole without gear, outside the ability rows with it") {
  for (const bool ce : {false, true}) {
    Scene scene({30, 20}, 7, ce ? ce_pack() : world_test::vanilla_pack());
    Pawn& self = scene.spawn_human(scene.colony, {6, 8});
    scene.equip(self, "Gun_Revolver");
    Pawn& enemy = scene.spawn_human(scene.pirates, {24, 8});
    scene.equip(enemy, "Gun_Revolver");
    const ObservationSchema& schema = ce ? ObservationSchema::v4_ce_gear() : ObservationSchema::v4_gear();
    const ObservationSchema& base = *schema.base;
    const EpisodeView episode = skirmish({&self}, {&enemy});
    const auto compare = [&](bool whole) {
      Buffers gear(schema);
      scene.builder.build(scene.world, episode, self, gear.view(), nullptr, &schema);
      Buffers projected(base);
      project_observation(schema, base, gear.view(), projected.view());
      Buffers original(base);
      scene.builder.build(scene.world, episode, self, original.view(), nullptr, &base);
      // The parent's prefix columns hold what the parent schema writes, to
      // the weight surgery's 1e-5 and in fact exactly.
      float max_diff = 0.0f;
      for (const TokenFamily& family : base.families) {
        if (!whole && (family.name == "ability" || family.name == "ability_cell")) continue;
        const auto first = static_cast<std::size_t>(family.feature_offset);
        const auto size = static_cast<std::size_t>(family.max_rows * family.width);
        for (std::size_t i = first; i < first + size; ++i) {
          max_diff = std::max(max_diff, std::abs(projected.features[i] - original.features[i]));
        }
      }
      CHECK(max_diff < 1e-5f);
      CHECK_EQ(max_diff, 0.0f);
      if (whole) {
        CHECK(projected.token_mask == original.token_mask);
        CHECK(projected.action_mask == original.action_mask);
      } else {
        // The gear rows open Use ability; Move and Attack stay the parent's.
        for (int kind = 0; kind < kActionKinds; ++kind) {
          if (kind == static_cast<int>(ActionKind::UseAbility)) continue;
          const auto at = static_cast<std::size_t>(base.kind_mask_offset + kind);
          CHECK_EQ(projected.action_mask[at], original.action_mask[at]);
        }
        CHECK(std::equal(original.action_mask.begin() + base.move_mask_offset,
                         original.action_mask.begin() + base.ability_mask_offset,
                         projected.action_mask.begin() + base.move_mask_offset));
      }
    };
    compare(true);
    Thing& helmet = make_thing(scene.world, &scene.def("Apparel_SimpleHelmet"), &scene.def("Steel"));
    spawn(scene.world, helmet, {9, 8});
    compare(false);
  }
}
