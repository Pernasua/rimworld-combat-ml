// The healing usables of schemas v4 and v4_ce through the Env (usable.hpp's
// FieldTend, BeatFire and Carry, and Coagulate, which v2 and v3_ce hide):
// each is a Use ability row its own legality query masks and its own entry
// point carries out, as the drafted orders a player gives (ai/tend.hpp,
// ai/beat_fire.hpp, ai/carry.hpp) and Coagulate's cast. A policy pawn tends
// its own cut with carried medicine and without, tends a downed ally,
// stabilizes one under Combat Extended, coagulates an ally's wounds, beats an
// adjacent ally's fire and carries a downed ally to a cell, where it drops it.
// The masks refuse what the queries refuse; the self fields show the
// medicine, the Medicine skill, the fire and the hemogen; an env without
// observation_schema shows none of it, and a controller's pawns tend
// themselves in every env without moving a byte of v2 or v3_ce.
//
// Numbers from the Defs: industrial medicine's MedicalPotency is 1, herbal's
// 0.6; a tend waits (int)(600 / MedicalTendSpeed) ticks, a stabilize (int)(60
// / MedicalTendSpeed); Coagulate costs 0.2 hemogen (CompProperties_AbilityHemogenCost)
// and warms up 1 s; a Cut bleeds 0.06 a severity point and hurts 0.0125.

#include <algorithm>
#include <cmath>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "ce_env_fixture.hpp"
#include "env_run_fixture.hpp"
#include "rwsim/ai/ai_context.hpp"
#include "rwsim/ai/carry.hpp"
#include "rwsim/ai/mental_state.hpp"
#include "rwsim/ai/tend.hpp"
#include "rwsim/combat/ability.hpp"
#include "rwsim/combat/ce_ammo.hpp"
#include "rwsim/combat/fire.hpp"
#include "rwsim/core/hashing.hpp"
#include "rwsim/core/rng.hpp"
#include "rwsim/data/ability_defs.hpp"
#include "rwsim/data/body_defs.hpp"
#include "rwsim/data/hediff_defs.hpp"
#include "rwsim/data/job_defs.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/pawn_kind_defs.hpp"
#include "rwsim/data/stat_defs.hpp"
#include "rwsim/game/simulation.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/health/hemogen.hpp"
#include "rwsim/stats/skills.hpp"
#include "rwsim/world/gen_adj.hpp"
#include "rwsim/world/gen_grid.hpp"
#include "rwsim/world/thing_lifecycle.hpp"
#include "rwsim/world/path_follower.hpp"

using namespace rwsim;
using namespace rwsim::env;
using namespace rwsim::env_test;

namespace {

// Drafted colonists under the policy on the west of an open 40 x 40 map and a
// mercenary on the east, which a hold bot keeps idle: it never fires, so the
// fight runs on while the colonists heal. On the Combat Extended pack set with
// ce.
scenario::ScenarioSpec heal_arena(std::string_view colonists, bool ce = false) {
  const std::string json = std::string(R"({
    "format": "rwsim-scenario-1",
    "name": "heal_arena",
    "map": {"generator": "open", "size": 40},
    "teams": [
      {"faction": "PlayerColony", "side": "west", "squads": [
        {"pawns": [)") + std::string(colonists) + R"(], "lord": "none", "drafted": true}]},
      {"faction": "Pirate", "side": "east", "squads": [
        {"pawns": [{"kind": "Mercenary_Gunner", "weapon": "Gun_Revolver"}], "lord": "assault_colony"}]}
    ])" + (ce ? R"(, "ruleset": "combat_extended", "mod_packs": ["mods/combat_extended.json"])" : "") + "}";
  return ce ? ce_spec_from(json) : spec_from(json);
}

constexpr std::string_view kColonist = R"({"kind": "Colonist", "weapon": "Gun_Revolver"})";
constexpr std::string_view kSanguophage =
    R"({"kind": "Colonist", "weapon": "Gun_Revolver", "genes": ["Hemogenic", "Coagulate"]})";

struct HealFight {
  Env env;
  SlotBuffers buffers;
  std::vector<ThingId> mine;
  ThingId them = kNoThing;
  const StepResult* last = nullptr;

  static EnvConfig config(const scenario::ScenarioSpec& spec, std::string_view schema, bool record) {
    EnvConfig c = config_for(spec, {"policy", "bot:hold"});
    c.pack_set = spec.pack_set;
    c.observation_schema = std::string(schema);
    c.record_replay = record;
    return c;
  }

  HealFight(const scenario::ScenarioSpec& spec, std::string_view schema, bool record = false, std::uint64_t seed = 3)
      : env(spec.pack_set.ruleset == Ruleset::CombatExtended ? ce_pack() : world_test::vanilla_pack(),
            config(spec, schema, record)),
        buffers(env) {
    last = &env.reset(seed, buffers.view());
    mine = team_pawns(env, 0);
    them = team_pawns(env, 1).front();
  }

  World& world() { return env.simulation().world(); }
  AiContext& ai() { return env.simulation().ai(); }
  Pawn& pawn(ThingId id) { return pawn_of(env, id); }
  Pawn& me() { return pawn(mine[0]); }
  Pawn& ally() { return pawn(mine[1]); }
  void place(Pawn& pawn, Cell cell) {
    set_position(pawn, cell);
    notify_teleported(world(), pawn);
  }
  void wall(Cell cell) {
    Thing& thing = make_thing(world(), &world().pack().get<ThingDef>("Wall"), &world().pack().get<ThingDef>("Steel"));
    spawn(world(), thing, cell);
  }

  // Answers the pending decisions, the action for my first pawn's and
  // Continue for the rest, and runs a tick.
  void act(Action action) {
    std::vector<Action> actions(last->decisions.size(), Action{});
    REQUIRE(!actions.empty());
    REQUIRE(last->decisions.front().pawn == mine[0]);
    actions.front() = action;
    last = &env.step(actions, buffers.view(), 1);
  }
  // Continue (at least once) until my first pawn decides again.
  void next_decision() {
    for (int i = 0; i < 400; ++i) {
      std::vector<Action> actions(last->decisions.size(), Action{});
      last = &env.step(actions, buffers.view(), 1);
      REQUIRE(last->outcome.state == EpisodeState::Running);
      if (!last->decisions.empty() && last->decisions.front().pawn == mine[0]) return;
    }
    REQUIRE(false);
  }
  // Ticks with every decision answered Continue until the condition holds;
  // the ticks it took, or -1 after the limit.
  template <class Condition>
  int run_until(int limit, Condition condition) {
    for (int i = 0; i < limit && last->outcome.state == EpisodeState::Running; ++i) {
      std::vector<Action> actions(last->decisions.size(), Action{});
      last = &env.step(actions, buffers.view(), 1);
      if (condition()) return i + 1;
    }
    return -1;
  }

  float feature(std::string_view family, int row, std::string_view field, int column = 0) const {
    return slot_feature(env, buffers, 0, family, row, field, column);
  }
  std::uint8_t mask(int offset) const { return buffers.mask(env, 0)[static_cast<std::size_t>(offset)]; }
  std::uint8_t ability(int row) const { return mask(env.schema().ability_mask_offset + row); }
  std::uint8_t target1(int row, int slot) const {
    return mask(env.schema().ability_target1_mask_offset + row * kAbilityTargets + slot);
  }
  std::uint8_t target2(int row, int cell) const {
    return mask(env.schema().ability_target2_mask_offset + row * kMaxAbilityCells + cell);
  }
  std::vector<int> targets1(int row) const {
    std::vector<int> out;
    for (int slot = 0; slot < kAbilityTargets; ++slot) {
      if (target1(row, slot) != 0) out.push_back(slot);
    }
    return out;
  }
  int rows(std::string_view family) const {
    const TokenFamily& f = env.schema().family(family);
    int count = 0;
    for (int row = 0; row < f.max_rows; ++row) count += buffers.token_mask[static_cast<std::size_t>(f.mask_offset + row)];
    return count;
  }
  // The first ability row showing the effect family (of v2's effects field or
  // v4's effects_v4), -1 for none.
  int row_with(EffectFamily family) const {
    const int bit = static_cast<int>(family);
    for (int row = 0; row < rows("ability"); ++row) {
      const bool shown = bit < kV2EffectFamilies ? feature("ability", row, "effects", bit) != 0.0f
                                                 : feature("ability", row, "effects_v4", bit - kV2EffectFamilies) != 0.0f;
      if (shown) return row;
    }
    return -1;
  }
  // The first-target slot of my teammate's row, -1 when it shows none.
  int teammate_slot(const Pawn& mate) {
    const Pawn& self = me();
    for (int row = 0; row < rows("teammate"); ++row) {
      const int dx = static_cast<int>(std::lround(feature("teammate", row, "pos", 0) * 40.0f));
      const int dz = static_cast<int>(std::lround(feature("teammate", row, "pos", 1) * 40.0f));
      if (mate.position == Cell(self.position.x + dx, self.position.z + dz)) return kAbilityTargetTeammateBase + row;
    }
    return -1;
  }
  Cell cell_of(int row) {
    const Pawn& self = me();
    const int dx = static_cast<int>(std::lround(feature("ability_cell", row, "pos", 0) * 40.0f));
    const int dz = static_cast<int>(std::lround(feature("ability_cell", row, "pos", 1) * 40.0f));
    return {self.position.x + dx, self.position.z + dz};
  }
};

Action use(int row, int target, int destination = -1) { return Action{ActionKind::UseAbility, row, target, destination}; }

const BodyPartRecord& part(const Pawn& pawn, std::string_view label) {
  for (const BodyPartRecord* record : health::body(pawn).all_parts) {
    if (record->custom_label == label || (record->custom_label.empty() && record->def->def_name == label)) {
      return *record;
    }
  }
  throw std::invalid_argument("no body part " + std::string(label));
}

// A Cut of the severity on the part.
void cut(World& world, Pawn& pawn, std::string_view label, float severity) {
  const BodyPartRecord& target = part(pawn, label);
  HediffRecord injury = health::make_hediff(world, pawn, world.pack().get<HediffDef>("Cut"), &target);
  health::hediff_severity_set(world, pawn, injury, severity);
  health::add_hediff(world, pawn, std::move(injury), &target);
}

// Cuts enough to down a healthy adult human: 70 severity points of pain at
// 0.0125 each, 0.875 past its PainShockThreshold of 0.8.
void down(World& world, Pawn& pawn) {
  cut(world, pawn, "Torso", 30.0f);
  cut(world, pawn, "left leg", 20.0f);
  cut(world, pawn, "right leg", 20.0f);
  REQUIRE(pawn.downed());
}

bool on_job(const Pawn& pawn, std::string_view def) {
  return pawn.ai.cur_job.has_value() && pawn.ai.cur_job->def->def_name == def;
}

int medicine_carried(const Pawn& pawn) {
  int count = 0;
  for (const Thing* item : pawn.inventory) count += item->def->is_medicine() ? item->stack_count : 0;
  return count;
}

bool tended_all(const Pawn& pawn) { return !health::has_hediffs_needing_tend(pawn); }

// Industrial medicine in the pawn's inventory (ThingOwner.TryAdd; under
// Combat Extended its CompInventory updated), as the field tend's tests
// carry it.
void give_medicine(World& world, Pawn& pawn, int count) {
  Thing& stack = make_thing(world, &world.pack().get<ThingDef>("MedicineIndustrial"));
  stack.stack_count = count;
  if (world.ruleset() == Ruleset::CombatExtended) {
    combat::ce::inventory_add(world, pawn, stack);
  } else {
    pawn.inventory.push_back(&stack);
    stack.holder = &pawn;
  }
}

}  // namespace

TEST_CASE("healing: the self fields show the carried medicine, the Medicine skill, a fire and the hemogen") {
  HealFight fight(heal_arena(std::string(kColonist) + "," + std::string(kSanguophage)), "v4");
  Pawn& me = fight.me();
  give_medicine(fight.world(), me, 2);
  fight.next_decision();
  // Two industrial medicine: 2 x 0.2, MedicalPotency 1; Medicine over 20.
  CHECK_NEAR(fight.feature("self", 0, "medicine_count"), 0.4f, 1e-6f);
  CHECK_EQ(fight.feature("self", 0, "medicine_potency"), 1.0f);
  const int level = stats::skill_level(fight.world().pack(), me, fight.world().pack().get<SkillDef>("Medicine"));
  CHECK_NEAR(fight.feature("self", 0, "medical_tend_skill"), static_cast<float>(level) / 20.0f, 1e-6f);
  CHECK_EQ(fight.feature("self", 0, "is_on_fire"), 0.0f);
  CHECK_EQ(fight.feature("self", 0, "hemogen"), 0.0f);
  const int ally_row = fight.teammate_slot(fight.ally()) - kAbilityTargetTeammateBase;
  REQUIRE(ally_row >= 0);
  CHECK_EQ(fight.feature("teammate", ally_row, "is_on_fire"), 0.0f);
  // A fire on each of them, the medicine taken away for herbal: the best of
  // a herbal and an industrial is the industrial's.
  combat::try_attach_fire(fight.world(), me, 0.4f, nullptr);
  combat::try_attach_fire(fight.world(), fight.ally(), 0.4f, nullptr);
  Thing& herbal = make_thing(fight.world(), &fight.world().pack().get<ThingDef>("MedicineHerbal"));
  me.inventory.push_back(&herbal);
  herbal.holder = &me;
  fight.next_decision();
  CHECK_EQ(fight.feature("self", 0, "is_on_fire"), 1.0f);
  CHECK_EQ(fight.feature("teammate", fight.teammate_slot(fight.ally()) - kAbilityTargetTeammateBase, "is_on_fire"),
           1.0f);
  CHECK_NEAR(fight.feature("self", 0, "medicine_count"), 0.6f, 1e-6f);
  CHECK_EQ(fight.feature("self", 0, "medicine_potency"), 1.0f);
}

TEST_CASE("healing: a policy pawn tends its own cut with carried medicine, one dose a treatment") {
  HealFight fight(heal_arena(kColonist), "v4");
  Pawn& me = fight.me();
  give_medicine(fight.world(), me, 2);
  cut(fight.world(), me, "Torso", 8.0f);
  REQUIRE(health::bleed_rate_total(me) > 0.0f);
  fight.next_decision();
  const int row = fight.row_with(EffectFamily::HealOrTend);
  REQUIRE(row >= 0);
  // The field tend: pawn_ally, the heal_or_tend family, the two doses as its
  // charges, no range; legal on the pawn itself only (no teammate).
  CHECK_EQ(fight.feature("ability", row, "target_mode", static_cast<int>(TargetMode::PawnAlly)), 1.0f);
  CHECK_EQ(fight.feature("ability", row, "uses_charges"), 1.0f);
  CHECK_EQ(fight.feature("ability", row, "charges_left"), 1.0f);
  CHECK_EQ(fight.feature("ability", row, "range"), 0.0f);
  CHECK_EQ(fight.feature("ability", row, "available_now"), 1.0f);
  CHECK(fight.targets1(row) == std::vector<int>{kAbilityTargetSelf});
  // Its warmup is one treatment: (int)(600 / MedicalTendSpeed).
  const int ticks = field_tend_treatment_ticks(fight.world(), me, FieldTendOrder::Tend);
  CHECK_NEAR(fight.feature("ability", row, "warmup_ticks"), std::log1p(static_cast<float>(ticks) / 60.0f), 1e-6f);
  fight.act(use(row, kAbilityTargetSelf));
  CHECK(on_job(me, "TendPatient"));
  CHECK(fight.run_until(ticks + 60, [&] { return tended_all(me); }) > 0);
  CHECK_EQ(health::bleed_rate_total(me), 0.0f);
  CHECK_EQ(medicine_carried(me), 1);
}

TEST_CASE("healing: a policy pawn without medicine tends its own cut bare-handed") {
  HealFight fight(heal_arena(kColonist), "v4");
  Pawn& me = fight.me();
  cut(fight.world(), me, "Torso", 8.0f);
  fight.next_decision();
  const int row = fight.row_with(EffectFamily::HealOrTend);
  REQUIRE(row >= 0);
  // No medicine: the order's charges are spent, the row stays legal.
  CHECK_EQ(fight.feature("self", 0, "medicine_count"), 0.0f);
  CHECK_EQ(fight.feature("ability", row, "uses_charges"), 1.0f);
  CHECK_EQ(fight.feature("ability", row, "charges_left"), 0.0f);
  REQUIRE(fight.target1(row, kAbilityTargetSelf) != 0);
  const int ticks = field_tend_treatment_ticks(fight.world(), me, FieldTendOrder::Tend);
  fight.act(use(row, kAbilityTargetSelf));
  CHECK(on_job(me, "TendPatient"));
  CHECK(fight.run_until(ticks + 60, [&] { return tended_all(me); }) > 0);
  CHECK_EQ(medicine_carried(me), 0);
}

TEST_CASE("healing: a policy pawn tends a downed ally, which needs no tending of its own") {
  HealFight fight(heal_arena(std::string(kColonist) + "," + std::string(kColonist)), "v4");
  Pawn& ally = fight.ally();
  give_medicine(fight.world(), fight.me(), 2);
  down(fight.world(), ally);
  fight.next_decision();
  const int row = fight.row_with(EffectFamily::HealOrTend);
  REQUIRE(row >= 0);
  const int slot = fight.teammate_slot(ally);
  REQUIRE(slot >= kAbilityTargetTeammateBase);
  // Nothing on the pawn itself to tend: its own slot is refused.
  CHECK(fight.targets1(row) == std::vector<int>{slot});
  const int ticks = field_tend_treatment_ticks(fight.world(), fight.me(), FieldTendOrder::Tend);
  fight.act(use(row, slot));
  CHECK(on_job(fight.me(), "TendPatient"));
  // Three cuts, each its own treatment (with medicine the severities pass 20
  // together), after a walk to the ally.
  CHECK(fight.run_until(3 * ticks + 600, [&] { return tended_all(ally); }) > 0);
  CHECK_EQ(health::bleed_rate_total(ally), 0.0f);
  CHECK_EQ(medicine_carried(fight.me()), 0);
}

TEST_CASE("healing: under Combat Extended the field tend stabilizes a downed ally's bleeding") {
  HealFight fight(heal_arena(std::string(kColonist) + "," + std::string(kColonist), true), "v4_ce");
  REQUIRE(&fight.env.schema() == &ObservationSchema::v4_ce());
  Pawn& ally = fight.ally();
  give_medicine(fight.world(), fight.me(), 2);
  down(fight.world(), ally);
  fight.next_decision();
  const int row = fight.row_with(EffectFamily::HealOrTend);
  REQUIRE(row >= 0);
  const int slot = fight.teammate_slot(ally);
  REQUIRE(fight.target1(row, slot) != 0);
  // The row's warmup is its first allowed patient's: a stabilize, (int)(60 /
  // MedicalTendSpeed).
  const int ticks = field_tend_treatment_ticks(fight.world(), fight.me(), FieldTendOrder::Stabilize);
  CHECK_NEAR(fight.feature("ability", row, "warmup_ticks"), std::log1p(static_cast<float>(ticks) / 60.0f), 1e-6f);
  fight.act(use(row, slot));
  CHECK(on_job(fight.me(), "Stabilize"));
  const auto stabilized = [&] {
    return std::ranges::all_of(ally.health.hediffs, [&](const HediffRecord& hediff) {
      return !health::can_be_stabilized(ally, hediff);
    });
  };
  CHECK(fight.run_until(3 * ticks + 600, stabilized) > 0);
}

TEST_CASE("healing: a sanguophage coagulates an ally's wounds, spending hemogen; v2 hides Coagulate") {
  const scenario::ScenarioSpec spec = heal_arena(std::string(kSanguophage) + "," + std::string(kColonist));
  HealFight fight(spec, "v4");
  Pawn& ally = fight.ally();
  cut(fight.world(), ally, "Torso", 8.0f);
  fight.next_decision();
  // The sanguophage's hemogen, full at generation.
  const float hemogen = health::hemogen_value(fight.me());
  CHECK_EQ(fight.feature("self", 0, "hemogen"), hemogen);
  int coagulate = -1;
  for (int row = 0; row < fight.rows("ability"); ++row) {
    if (fight.feature("ability", row, "hemogen_cost") > 0.0f) coagulate = row;
  }
  REQUIRE(coagulate >= 0);
  CHECK_NEAR(fight.feature("ability", coagulate, "hemogen_cost"), 0.2f, 1e-6f);
  CHECK_EQ(fight.feature("ability", coagulate, "effects_v4", 0), 1.0f);
  CHECK_EQ(fight.feature("ability", coagulate, "target_mode", static_cast<int>(TargetMode::PawnAlly)), 1.0f);
  const int slot = fight.teammate_slot(ally);
  // Coagulate cannot target its caster (canTargetSelf false).
  CHECK(fight.target1(coagulate, kAbilityTargetSelf) == 0);
  REQUIRE(fight.target1(coagulate, slot) != 0);
  const int cast_tick = fight.world().tick();
  fight.act(use(coagulate, slot));
  CHECK(fight.run_until(600, [&] { return tended_all(ally); }) > 0);
  // The cast's 0.2, and Gene_Hemogen's drain of 0.02 a day (60000 ticks)
  // since, which the gene tracker's interval ticks apply up to 250 ticks
  // late.
  const float drain = 0.02f * static_cast<float>(fight.world().tick() - cast_tick + 250) / 60000.0f;
  const float left = health::hemogen_value(fight.me());
  CHECK(left <= hemogen - 0.2f + 1e-6f);
  CHECK(left >= hemogen - 0.2f - drain - 1e-6f);

  // Schema v2 shows no Coagulate row and no field tend.
  HealFight v2(spec, "");
  REQUIRE(&v2.env.schema() == &ObservationSchema::v2());
  cut(v2.world(), v2.ally(), "Torso", 8.0f);
  v2.next_decision();
  CHECK_EQ(v2.rows("ability"), 0);
}

TEST_CASE("healing: a policy pawn beats out the fire on an adjacent downed ally, never its own") {
  HealFight fight(heal_arena(std::string(kColonist) + "," + std::string(kColonist)), "v4");
  Pawn& me = fight.me();
  Pawn& ally = fight.ally();
  // The pawn's own fire offers no order: the option cannot target its pawn,
  // whose BurningResponse subtree answers it.
  combat::try_attach_fire(fight.world(), me, 0.3f, nullptr);
  fight.next_decision();
  CHECK_EQ(fight.feature("self", 0, "is_on_fire"), 1.0f);
  CHECK_EQ(fight.row_with(EffectFamily::ExtinguishFire), -1);
  destroy(fight.world(), *combat::attached_fire(me));
  // A downed ally burning beside it.
  fight.place(ally, me.position + Cell(1, 0));
  down(fight.world(), ally);
  combat::try_attach_fire(fight.world(), ally, 0.5f, nullptr);
  REQUIRE(combat::attached_fire(ally) != nullptr);
  fight.next_decision();
  const int row = fight.row_with(EffectFamily::ExtinguishFire);
  REQUIRE(row >= 0);
  CHECK_EQ(fight.feature("ability", row, "target_mode", static_cast<int>(TargetMode::PawnAlly)), 1.0f);
  CHECK_EQ(fight.feature("ability", row, "available_now"), 1.0f);
  CHECK(fight.targets1(row) == std::vector<int>{fight.teammate_slot(ally)});
  fight.act(use(row, fight.teammate_slot(ally)));
  CHECK(on_job(me, "BeatFire"));
  // One beat of Extinguish 32 shrinks the fire by 0.32, below
  // Fire.MinFireSize from 0.5 in two.
  CHECK(fight.run_until(300, [&] { return combat::attached_fire(ally) == nullptr; }) > 0);
}

TEST_CASE("healing: a policy pawn carries a downed ally to a cell and drops it there") {
  HealFight fight(heal_arena(std::string(kColonist) + "," + std::string(kColonist)), "v4", true);
  Pawn& me = fight.me();
  Pawn& ally = fight.ally();
  down(fight.world(), ally);
  fight.next_decision();
  const int row = fight.row_with(EffectFamily::CarryDowned);
  REQUIRE(row >= 0);
  CHECK_EQ(fight.feature("ability", row, "target_mode", static_cast<int>(TargetMode::DualPawnToCell)), 1.0f);
  const int slot = fight.teammate_slot(ally);
  CHECK(fight.targets1(row) == std::vector<int>{slot});
  // The carry asks for the Move candidate cells; the pick-up row the gun the
  // ally dropped makes asks for the weapon's cell. The mask allows each cell
  // the carry's query allows.
  int destination = -1;
  for (int cell = 0; cell < fight.rows("ability_cell"); ++cell) {
    const bool candidate =
        fight.feature("ability_cell", cell, "generators", static_cast<int>(AbilityCellGenerator::Candidate)) == 1.0f;
    CHECK((candidate || fight.feature("ability_cell", cell, "generators_v4", 0) == 1.0f));
    const bool legal = carry_to_cell_refusal(fight.world(), me, ally, fight.cell_of(cell)) == CarryRefusal::None;
    CHECK_EQ(fight.target2(row, cell) != 0, legal);
    if (legal && destination < 0 && fight.cell_of(cell).distance_to(me.position) >= 4.0f) destination = cell;
  }
  REQUIRE(destination >= 0);
  const Cell target = fight.cell_of(destination);
  fight.act(use(row, slot, destination));
  CHECK(on_job(me, "CarryDownedPawnDrafted"));
  CHECK(fight.run_until(900, [&] { return ally.spawned && !me.ai.carry_order.has_value() && me.carried == nullptr; }) > 0);
  // The carrier walked to the cell the move found near the target and dropped
  // the ally around it.
  CHECK(me.position.distance_to(target) <= 3.0f);
  CHECK(ally.position.adjacent_to_8way_or_inside(me.position));
  CHECK(ally.downed());
  // The replay names the carry.
  const Replay* replay = fight.env.replay();
  REQUIRE(replay != nullptr);
  bool named = false;
  for (const ReplayFrame& frame : replay->frames) {
    for (const ReplayEvent& event : frame.events) {
      const auto* decision = std::get_if<ReplayDecision>(&event);
      if (decision != nullptr && decision->use.has_value() && decision->use->usable == "carry") {
        named = decision->use->effects == std::vector<std::string>{"carry_downed"} && decision->use->def.empty();
      }
    }
  }
  CHECK(named);
}

TEST_CASE("healing: the masks refuse what the queries refuse") {
  // No Caring: a pit brawler's backstory disables the Doctor work type.
  {
    HealFight fight(heal_arena(std::string(kColonist) + "," + std::string(kColonist)), "v4");
    fight.me().adulthood = &fight.world().pack().get<BackstoryDef>("PitBrawler76");
    cut(fight.world(), fight.ally(), "Torso", 8.0f);
    fight.next_decision();
    const int row = fight.row_with(EffectFamily::HealOrTend);
    REQUIRE(row >= 0);
    CHECK_EQ(fight.feature("ability", row, "available_now"), 0.0f);
    CHECK_EQ(fight.ability(row), 0);
    CHECK(fight.targets1(row).empty());
  }
  // A mental state refuses every order (Pawn.CanTakeOrder).
  {
    HealFight fight(heal_arena(std::string(kColonist) + "," + std::string(kColonist)), "v4");
    down(fight.world(), fight.ally());
    REQUIRE(try_start_mental_state(fight.world(), fight.ai(), fight.me(),
                                   fight.world().pack().get<MentalStateDef>("WanderConfused")));
    fight.next_decision();
    for (const EffectFamily family : {EffectFamily::HealOrTend, EffectFamily::CarryDowned}) {
      const int row = fight.row_with(family);
      REQUIRE(row >= 0);
      CHECK_EQ(fight.feature("ability", row, "available_now"), 0.0f);
      CHECK_EQ(fight.ability(row), 0);
    }
  }
  // Nothing tendable: no field tend row at all; with only the ally hurt, the
  // pawn's own slot is refused (above).
  {
    HealFight fight(heal_arena(kColonist), "v4");
    give_medicine(fight.world(), fight.me(), 2);
    fight.next_decision();
    CHECK_EQ(fight.row_with(EffectFamily::HealOrTend), -1);
  }
  // No hemogen: Coagulate's HemogenCost refuses the cast.
  {
    HealFight fight(heal_arena(std::string(kSanguophage) + "," + std::string(kColonist)), "v4");
    cut(fight.world(), fight.ally(), "Torso", 8.0f);
    health::offset_hemogen(fight.world(), fight.me(), -1.0f);
    REQUIRE(health::hemogen_value(fight.me()) == 0.0f);
    fight.next_decision();
    int coagulate = -1;
    for (int row = 0; row < fight.rows("ability"); ++row) {
      if (fight.feature("ability", row, "hemogen_cost") > 0.0f) coagulate = row;
    }
    REQUIRE(coagulate >= 0);
    CHECK_EQ(fight.feature("self", 0, "hemogen"), 0.0f);
    CHECK_EQ(fight.feature("ability", coagulate, "available_now"), 0.0f);
    CHECK_EQ(fight.ability(coagulate), 0);
  }
  // An ally out of reach behind walls: no field tend, beat or carry on it.
  {
    HealFight fight(heal_arena(std::string(kColonist) + "," + std::string(kColonist)), "v4");
    Pawn& ally = fight.ally();
    const Cell at(30, 30);
    fight.place(ally, at);
    for (const Cell offset : gen_adj::kAdjacentCells) fight.wall(at + offset);
    down(fight.world(), ally);
    combat::try_attach_fire(fight.world(), ally, 0.5f, nullptr);
    fight.next_decision();
    const int slot = fight.teammate_slot(ally);
    REQUIRE(slot >= kAbilityTargetTeammateBase);
    for (const EffectFamily family :
         {EffectFamily::HealOrTend, EffectFamily::ExtinguishFire, EffectFamily::CarryDowned}) {
      const int row = fight.row_with(family);
      REQUIRE(row >= 0);
      CHECK_EQ(fight.target1(row, slot), 0);
    }
    CHECK(field_tend_refusal(fight.world(), fight.me(), ally) == TendRefusal::NoPath);
  }
  // A carry destination that is not standable: a cell inside a block of rock
  // with no standable cell within 2.9 (FloatMenuOptionProvider_DraftedMove).
  {
    HealFight fight(heal_arena(std::string(kColonist) + "," + std::string(kColonist)), "v4");
    down(fight.world(), fight.ally());
    const Cell centre(20, 30);
    for (int dx = -3; dx <= 3; ++dx) {
      for (int dz = -3; dz <= 3; ++dz) fight.wall(centre + Cell(dx, dz));
    }
    fight.next_decision();
    const Usable carry{UsableKind::Carry, -1, VerbRef{}, nullptr, nullptr};
    CHECK(carry_to_cell_refusal(fight.world(), fight.me(), fight.ally(), centre) ==
          CarryRefusal::DestinationNotStandable);
    CHECK(!usable_legal(fight.world(), fight.me(), carry, LocalTarget(&fight.ally()), LocalTarget(centre)));
    CHECK(usable_target_legal(fight.world(), fight.me(), carry, LocalTarget(&fight.ally())));
  }
}

TEST_CASE("healing: the replay names each healing use, the field tend with its medicine") {
  HealFight fight(heal_arena(std::string(kColonist) + "," + std::string(kSanguophage)), "v4", true);
  give_medicine(fight.world(), fight.me(), 2);
  cut(fight.world(), fight.me(), "Torso", 8.0f);
  cut(fight.world(), fight.ally(), "Torso", 8.0f);
  fight.next_decision();
  const int row = fight.row_with(EffectFamily::HealOrTend);
  REQUIRE(row >= 0);
  fight.act(use(row, kAbilityTargetSelf));
  const Replay& replay = *fight.env.replay();
  CHECK_EQ(replay.action_schema, 4);
  std::optional<ReplayUse> recorded;
  for (const ReplayFrame& frame : replay.frames) {
    for (const ReplayEvent& event : frame.events) {
      const auto* decision = std::get_if<ReplayDecision>(&event);
      if (decision != nullptr && decision->use.has_value()) recorded = decision->use;
    }
  }
  REQUIRE(recorded.has_value());
  CHECK_EQ(recorded->usable, "field_tend");
  CHECK_EQ(recorded->def, "MedicineIndustrial");
  CHECK(recorded->effects == std::vector<std::string>{"heal_or_tend"});
  CHECK(recorded->target.thing == fight.me().id);
  // It reads back equal.
  CHECK(replay_from_json(replay_to_json(replay)) == replay);
}

namespace {

// A fight's bytes: every policy observation, mask, reward, decision event
// and state hash, folded.
std::uint64_t play_hashes(const EnvConfig& config, const std::shared_ptr<const DataPack>& pack, std::uint64_t seed,
                          bool self_tend_off) {
  Env env(pack, config);
  SlotBuffers buffers(env);
  SeededRand rand(seed);
  Fnv1a64 fold;
  const StepResult* result = &env.reset(seed, buffers.view());
  // Taking the simulation for writing clears the cache in both runs.
  for (const Team& team : env.episode().teams) {
    for (const Participant& p : team.participants) {
      Pawn& pawn = pawn_of(env, p.pawn);
      CHECK_EQ(pawn.ai.self_tend, p.controller != ControllerKind::Vanilla);
      if (self_tend_off) set_self_tend(pawn, false);
    }
  }
  for (int step = 0; step < 250 && result->outcome.state == EpisodeState::Running; ++step) {
    fold.bytes(buffers.features.data(), buffers.features.size() * sizeof(float));
    fold.bytes(buffers.token_mask.data(), buffers.token_mask.size());
    fold.bytes(buffers.action_mask.data(), buffers.action_mask.size());
    std::vector<Action> actions;
    for (const DecisionRequest& d : result->decisions) {
      actions.push_back(sample_legal_action(rand, buffers.mask(env, d.slot), env.schema()));
    }
    result = &env.step(actions, buffers.view());
    fold.u64(env.simulation().state_hash());
    for (const RewardEvent& e : result->rewards) {
      fold.i32(e.tick);
      fold.i32(static_cast<std::int32_t>(e.pawn));
      fold.f32(e.value);
    }
    for (const DecisionEventRecord& e : result->decision_events) fold.i32(static_cast<std::int32_t>(e.event));
  }
  return fold.value();
}

}  // namespace

TEST_CASE("healing: a controller's pawns tend themselves in every env, which moves no byte of v2 or v3_ce") {
  // The env turns Pawn_PlayerSettings.selfTend on for the policy's and the
  // bots' pawns whatever the schema; only the field tend reads it, which v2
  // and v3_ce do not offer. Turned off again, the same fight gives the same
  // observations, masks, rewards, events and state hashes.
  EnvConfig vanilla = config_for(colonist_squads(), {"policy", "bot:rush"});
  CHECK_EQ(play_hashes(vanilla, world_test::vanilla_pack(), 5, false),
           play_hashes(vanilla, world_test::vanilla_pack(), 5, true));
  EnvConfig ce = ce_config_for(ce_rifles(), {"policy", "bot:hold"});
  CHECK_EQ(play_hashes(ce, ce_pack(), 6, false), play_hashes(ce, ce_pack(), 6, true));
}

TEST_CASE("healing: an env without observation_schema observes v2 or v3_ce; with it, v4 or v4_ce") {
  const scenario::ScenarioSpec spec = heal_arena(kColonist);
  CHECK(&HealFight(spec, "").env.schema() == &ObservationSchema::v2());
  CHECK(&HealFight(spec, "v2").env.schema() == &ObservationSchema::v2());
  CHECK(&HealFight(spec, "v4").env.schema() == &ObservationSchema::v4());
  const scenario::ScenarioSpec ce = heal_arena(kColonist, true);
  CHECK(&HealFight(ce, "").env.schema() == &ObservationSchema::v3_ce());
  CHECK(&HealFight(ce, "v4_ce").env.schema() == &ObservationSchema::v4_ce());
  // A schema of the other ruleset is the caller's error.
  CHECK_THROWS_AS(HealFight(spec, "v4_ce"), std::invalid_argument);
  CHECK_THROWS_AS(HealFight(ce, "v4"), std::invalid_argument);
  CHECK_THROWS_AS(HealFight(spec, "v3"), std::invalid_argument);
}
