// Usable things through the Env (env/usable.hpp, mask.hpp, ability_cells.hpp,
// observation.hpp's ability and ability_cell families): a psycaster's and a
// pack wearer's ability rows show each usable's mechanics from its Def, Use
// ability's targets follow the usable's legality query, and each legible use
// is one action the mask allows and the sim executes: Stun on an enemy row,
// Skip carrying an enemy sniper to a cell beside the pawn's melee teammate,
// Wallraise closing a choke, a jump pack over a wall line no path crosses, a
// turret pack on a flank cell, and a smokepop belt and a low-shield pack on
// the pawn itself. A pawn in a jump's flight stays active without deciding
// or leaving the map, a covered ability's cooldown ending is a decision
// event, and an invisible enemy is hidden.
//
// GoJuice (Core Drugs) takes baseIngestTicks 80 to swallow and gives
// GoJuiceHigh. Numbers from the Defs: Stun (Royalty Abilities.xml) warms up 0.25 s (15
// ticks at AimingDelayFactor 1), reaches 24.9 cells, costs 0.01 psyfocus and
// 12 neural heat, and lasts Ability_Duration 3 s (180 ticks); Painblock gives
// PsychicAnesthesia (isBad false) to the pawn itself or another; Skip reaches
// 27.9 cells from the caster and its destination 27.9 cells in sight from
// the target; Wallraise raises a cross of five rocks; the smokepop belt (Core
// Apparel_SmokepopBelt) holds 3 charges and pops at once; the jump pack's
// JumpRange is 23.9 and its warmup 0.5 s.

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "ce_env_fixture.hpp"
#include "env_fixture.hpp"
#include "env_run_fixture.hpp"
#include "rwsim/ai/abilities.hpp"
#include "rwsim/ai/drugs.hpp"
#include "rwsim/combat/ability.hpp"
#include "rwsim/combat/apparel_verbs.hpp"
#include "rwsim/combat/pawn_flyer.hpp"
#include "rwsim/data/ability_defs.hpp"
#include "rwsim/data/hediff_defs.hpp"
#include "rwsim/data/job_defs.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/health/drugs.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/health/psychic_entropy.hpp"
#include "rwsim/world/game_null_reference.hpp"
#include "rwsim/world/gas_grid.hpp"
#include "rwsim/world/gen_grid.hpp"
#include "rwsim/world/path_follower.hpp"
#include "rwsim/world/terrain_grid.hpp"
#include "rwsim/world/thing_lifecycle.hpp"

using namespace rwsim;
using namespace rwsim::env;
using namespace rwsim::env_test;

namespace {

// Drafted colonists under the policy on the west of an open 40 x 40 map, a
// mercenary holding on the east; the pawns as listed.
scenario::ScenarioSpec arena(std::string_view colonists, std::string_view pirate) {
  return spec_from(std::string(R"({
    "format": "rwsim-scenario-1",
    "name": "usable_arena",
    "map": {"generator": "open", "size": 40},
    "teams": [
      {"faction": "PlayerColony", "side": "west", "squads": [
        {"pawns": [)") + std::string(colonists) + R"(], "lord": "none", "drafted": true}]},
      {"faction": "Pirate", "side": "east", "squads": [
        {"pawns": [{"kind": "Mercenary_Gunner", "weapon": ")" + std::string(pirate) +
                   R"("}], "lord": "assault_colony"}]}
    ]
  })");
}

constexpr std::string_view kRevolver = R"({"kind": "Colonist", "weapon": "Gun_Revolver"})";

EnvConfig with_cache(EnvConfig config, bool cache) {
  config.observation_cache = cache;
  return config;
}

struct Fight {
  Env env;
  SlotBuffers buffers;
  std::vector<ThingId> mine;
  ThingId them = kNoThing;
  const StepResult* last = nullptr;

  explicit Fight(const scenario::ScenarioSpec& spec, bool record = false, std::uint64_t seed = 3, bool cache = true)
      : env(world_test::vanilla_pack(), with_cache(config_for(spec, {"policy", "bot:hold"}), cache)), buffers(env) {
    env.set_recording(record, false);
    last = &env.reset(seed, buffers.view());
    mine = team_pawns(env, 0);
    them = team_pawns(env, 1).front();
  }

  World& world() { return env.simulation().world(); }
  Pawn& pawn(ThingId id) { return pawn_of(env, id); }
  Pawn& me() { return pawn(mine.front()); }
  Pawn& enemy() { return pawn(them); }
  // Moves a pawn as a teleport does (Thing.Position, Pawn.Notify_Teleported).
  void place(Pawn& pawn, Cell cell) {
    set_position(pawn, cell);
    notify_teleported(world(), pawn);
  }
  void wall(Cell cell) {
    Thing& thing = make_thing(world(), &world().pack().get<ThingDef>("Wall"), &world().pack().get<ThingDef>("Steel"));
    spawn(world(), thing, cell);
  }

  // Answers the pending decisions, the action for the first and Continue for
  // the rest, and runs a tick.
  void act(Action action) {
    std::vector<Action> actions(last->decisions.size(), Action{});
    REQUIRE(!actions.empty());
    actions.front() = action;
    last = &env.step(actions, buffers.view(), 1);
  }
  // Continue (at least once) until the pawn decides again.
  void next_decision(ThingId pawn) {
    for (int i = 0; i < 400; ++i) {
      std::vector<Action> actions(last->decisions.size(), Action{});
      last = &env.step(actions, buffers.view(), 1);
      REQUIRE(last->outcome.state == EpisodeState::Running);
      if (!last->decisions.empty() && last->decisions.front().pawn == pawn) return;
    }
    REQUIRE(false);
  }
  void next_decision() { next_decision(mine.front()); }
  // Ticks with every decision answered Continue.
  void run(int ticks) {
    for (int i = 0; i < ticks && last->outcome.state == EpisodeState::Running; ++i) {
      std::vector<Action> actions(last->decisions.size(), Action{});
      last = &env.step(actions, buffers.view(), 1);
    }
  }

  float feature(std::string_view family, int row, std::string_view field, int column = 0) const {
    return slot_feature(env, buffers, 0, family, row, field, column);
  }
  std::uint8_t mask(int offset) const { return buffers.mask(env, 0)[static_cast<std::size_t>(offset)]; }
  std::uint8_t kind(ActionKind kind) const { return mask(static_cast<int>(kind)); }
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
    for (int row = 0; row < f.max_rows; ++row) {
      count += buffers.token_mask[static_cast<std::size_t>(f.mask_offset + row)];
    }
    return count;
  }
  // The first ability row whose effects hold the family, -1 for none.
  int row_with(EffectFamily family) const {
    for (int row = 0; row < rows("ability"); ++row) {
      if (feature("ability", row, "effects", static_cast<int>(family)) != 0.0f) return row;
    }
    return -1;
  }
  Cell cell_of(int row, const Pawn& self) const {
    const int dx = static_cast<int>(std::lround(feature("ability_cell", row, "pos", 0) * 40.0f));
    const int dz = static_cast<int>(std::lround(feature("ability_cell", row, "pos", 1) * 40.0f));
    return {self.position.x + dx, self.position.z + dz};
  }
  // The ability cell row of the cell, -1 for none.
  int cell_row(Cell cell) {
    const Pawn& self = me();
    for (int row = 0; row < rows("ability_cell"); ++row) {
      if (cell_of(row, self) == cell) return row;
    }
    return -1;
  }
  bool cell_from(int row, AbilityCellGenerator generator) const {
    return feature("ability_cell", row, "generators", static_cast<int>(generator)) != 0.0f;
  }
  bool decision_event(ThingId pawn, DecisionEvent event) const {
    return std::ranges::any_of(last->decision_events,
                               [&](const DecisionEventRecord& r) { return r.pawn == pawn && r.event == event; });
  }
};

// A psylink neuroformer's hediff of the level on the brain (as the game
// tests give it): Hediff_Psylink.PostAdd raises psyfocus to 0.75 and gives a
// psycast of the level the pawn lacks.
void give_psylink(World& world, Pawn& pawn, int level) {
  const HediffDef& def = world.pack().get<HediffDef>("PsychicAmplifier");
  const BodyPartRecord* brain = health::brain(pawn);
  HediffRecord hediff = health::make_hediff(world, pawn, def, brain);
  hediff.level = level;
  health::hediff_severity_set(world, pawn, hediff, static_cast<float>(level));
  health::add_hediff(world, pawn, std::move(hediff), brain);
}

int gain(World& world, Pawn& pawn, std::string_view name) {
  const AbilityDef& def = world.pack().get<AbilityDef>(name);
  combat::gain_ability(pawn, def);
  return combat::get_ability(pawn, def)->id;
}

Thing& wear(World& world, Pawn& pawn, std::string_view apparel) {
  Thing& thing = make_thing(world, &world.pack().get<ThingDef>(apparel));
  pawn.apparel.push_back(&thing);
  thing.holder = &pawn;
  combat::notify_apparel_added(pawn, thing);
  return thing;
}

Thing& carry(World& world, Pawn& pawn, std::string_view drug, int count) {
  Thing& stack = make_thing(world, &world.pack().get<ThingDef>(drug));
  stack.stack_count = count;
  pawn.inventory.push_back(&stack);
  stack.holder = &pawn;
  return stack;
}

Action use(int row, int target, int destination = -1) {
  return Action{ActionKind::UseAbility, row, target, destination};
}

// The first row of the area kind among the hazard rows, -1 for none.
int area_row(const Fight& fight, int kind) {
  for (int row = 0; row < fight.rows("hazard"); ++row) {
    if (fight.feature("hazard", row, "area_kind", kind) == 1.0f) return row;
  }
  return -1;
}

}  // namespace

TEST_CASE("usable: a psycaster's rows show each psycast's mechanics, and its targets follow the legality query") {
  Fight fight(arena(kRevolver, "Gun_Revolver"));
  fight.place(fight.me(), Cell(20, 7));
  give_psylink(fight.world(), fight.me(), 1);
  gain(fight.world(), fight.me(), "Stun");
  gain(fight.world(), fight.me(), "Painblock");
  fight.next_decision();
  REQUIRE(fight.enemy().position.distance_to(fight.me().position) < 24.9f);
  const int stun = fight.row_with(EffectFamily::Stun);
  const int painblock = fight.row_with(EffectFamily::Buff);
  REQUIRE(stun >= 0);
  REQUIRE(painblock >= 0);
  // Stun: ready, a legal use, no charges or cooldown, 15 warmup ticks, 24.9
  // cells, psyfocus 0.01, heat 12, 180 ticks of effect, a pawn_enemy target.
  CHECK_EQ(fight.feature("ability", stun, "available_now"), 1.0f);
  CHECK_EQ(fight.feature("ability", stun, "has_legal_use"), 1.0f);
  CHECK_EQ(fight.feature("ability", stun, "uses_charges"), 0.0f);
  CHECK_EQ(fight.feature("ability", stun, "charges_left"), 1.0f);
  CHECK_EQ(fight.feature("ability", stun, "cooldown_ticks_left", 1), 0.0f);
  CHECK_NEAR(fight.feature("ability", stun, "warmup_ticks"), std::log1p(15.0f / 60.0f), 1e-6f);
  CHECK_NEAR(fight.feature("ability", stun, "range"), 24.9f / 40.0f, 1e-6f);
  CHECK_NEAR(fight.feature("ability", stun, "psyfocus_cost"), 0.01f, 1e-6f);
  CHECK_NEAR(fight.feature("ability", stun, "entropy_gain"), 0.12f, 1e-6f);
  CHECK_NEAR(fight.feature("ability", stun, "effect_duration"), std::log1p(3.0f), 1e-6f);
  CHECK_EQ(fight.feature("ability", stun, "needs_los"), 1.0f);
  CHECK_EQ(fight.feature("ability", stun, "target_mode", static_cast<int>(TargetMode::PawnEnemy)), 1.0f);
  CHECK_EQ(fight.feature("ability", painblock, "target_mode", static_cast<int>(TargetMode::PawnAlly)), 1.0f);
  // Neither takes a cell: no ability cells.
  CHECK_EQ(fight.rows("ability_cell"), 0);
  // The query's targets: Stun not the pawn itself (canTargetSelf false) but
  // the enemy row; Painblock the pawn itself and the enemy.
  CHECK(fight.kind(ActionKind::UseAbility) != 0);
  CHECK(fight.ability(stun) != 0);
  CHECK(fight.targets1(stun) == std::vector<int>{kAbilityTargetEnemyBase});
  CHECK(fight.targets1(painblock) == (std::vector<int>{kAbilityTargetSelf, kAbilityTargetEnemyBase}));
  for (int c = 0; c < kMaxAbilityCells; ++c) CHECK_EQ(fight.target2(stun, c), 0);
  // Self: the psylink, psyfocus 0.75 less its fall since, no heat.
  CHECK_NEAR(fight.feature("self", 0, "psylink_level"), 1.0f / 6.0f, 1e-6f);
  CHECK(fight.feature("self", 0, "psyfocus") > 0.74f);
  CHECK_EQ(fight.feature("self", 0, "entropy_fraction"), 0.0f);
  CHECK(fight.feature("self", 0, "max_entropy") > 0.0f);
  // A use the mask forbids is refused before anything changes.
  CHECK_THROWS_AS(fight.act(use(stun, kAbilityTargetSelf)), std::invalid_argument);
  CHECK_THROWS_AS(fight.act(use(stun, kAbilityTargetEnemyBase, 0)), std::invalid_argument);
  CHECK_THROWS_AS(fight.act(Action{ActionKind::Move, 0, kAbilityTargetSelf, -1}), std::invalid_argument);
}

TEST_CASE("usable: Stun on the enemy row is one action the mask allows and the sim executes; the replay records it") {
  Fight fight(arena(kRevolver, "Gun_Revolver"), true);
  fight.place(fight.me(), Cell(20, 7));
  give_psylink(fight.world(), fight.me(), 1);
  gain(fight.world(), fight.me(), "Stun");
  fight.next_decision();
  const int stun = fight.row_with(EffectFamily::Stun);
  REQUIRE(stun >= 0);
  REQUIRE(fight.target1(stun, kAbilityTargetEnemyBase) != 0);
  fight.act(use(stun, kAbilityTargetEnemyBase));
  // The cast job's warmup of 15 ticks, then the enemy is stunned.
  bool stunned = false;
  for (int i = 0; i < 40 && !stunned; ++i) {
    fight.run(1);
    stunned = fight.enemy().combat.stunner.stun_ticks_left > 0;
  }
  CHECK(stunned);
  CHECK(health::entropy_value(fight.me()) > 11.0f);
  const Replay& replay = *fight.env.replay();
  bool ability_event = false;
  bool decision_use = false;
  for (const ReplayFrame& frame : replay.frames) {
    for (const ReplayEvent& event : frame.events) {
      if (const auto* a = std::get_if<ReplayAbility>(&event); a != nullptr && a->ability == "Stun") {
        ability_event = a->caster == fight.mine.front() && a->target.thing == fight.them &&
                        a->effects == std::vector<std::string>{"stun"};
      }
      if (const auto* d = std::get_if<ReplayDecision>(&event); d != nullptr && d->use) {
        decision_use = d->use->usable == "ability" && d->use->def == "Stun" && d->use->target.thing == fight.them &&
                       d->action == use(stun, kAbilityTargetEnemyBase) && !d->intent;
      }
    }
  }
  CHECK(ability_event);
  CHECK(decision_use);
  CHECK(replay_from_json(replay_to_json(replay)) == replay);
}

TEST_CASE("usable: Skip carries an enemy sniper to a cell beside the pawn's melee teammate") {
  const std::string knife = R"({"kind": "Colonist", "weapon": "MeleeWeapon_Knife", "weapon_stuff": "Steel"})";
  Fight fight(arena(std::string(kRevolver) + ", " + knife, "Gun_SniperRifle"));
  Pawn& caster = fight.me();
  Pawn& melee = fight.pawn(fight.mine[1]);
  Pawn& sniper = fight.enemy();
  fight.place(caster, Cell(12, 20));
  fight.place(melee, Cell(24, 20));
  fight.place(sniper, Cell(30, 26));
  give_psylink(fight.world(), caster, 4);
  const int skip_id = gain(fight.world(), caster, "Skip");
  fight.next_decision(caster.id);
  const int skip = fight.row_with(EffectFamily::TeleportOrJump);
  REQUIRE(skip >= 0);
  CHECK_EQ(fight.feature("ability", skip, "target_mode", static_cast<int>(TargetMode::DualPawnToCell)), 1.0f);
  // The skip's stunTicks: it also stuns.
  CHECK_EQ(fight.feature("ability", skip, "effects", static_cast<int>(EffectFamily::Stun)), 1.0f);
  // beside_ally: the melee teammate's free neighbour nearest the sniper.
  const Cell beside(25, 21);
  const int cell = fight.cell_row(beside);
  REQUIRE(cell >= 0);
  CHECK(fight.cell_from(cell, AbilityCellGenerator::BesideAlly));
  // The sniper is the first enemy row; the mask allows the pair.
  REQUIRE(fight.ability(skip) != 0);
  REQUIRE(fight.target1(skip, kAbilityTargetEnemyBase) != 0);
  REQUIRE(fight.target2(skip, cell) != 0);
  // Every pair the mask allows is legal (the conservative destination set).
  for (const int slot : fight.targets1(skip)) {
    const LocalTarget first = slot == kAbilityTargetSelf          ? LocalTarget(&caster)
                              : slot < kAbilityTargetEnemyBase ? LocalTarget(&melee)
                                                                 : LocalTarget(&sniper);
    for (int c = 0; c < fight.rows("ability_cell"); ++c) {
      if (fight.target2(skip, c) == 0) continue;
      CHECK(combat::cast_refusal(fight.world(), caster, skip_id, first, LocalTarget(fight.cell_of(c, caster))) ==
            combat::CastRefusal::None);
    }
  }
  fight.act(use(skip, kAbilityTargetEnemyBase, cell));
  fight.run(20);
  CHECK_EQ(sniper.position, beside);
  CHECK(sniper.position.adjacent_to_8way_or_inside(melee.position));
}

TEST_CASE("usable: Wallraise closes the mouth of a corridor the enemy walks through") {
  Fight fight(arena(kRevolver, "Gun_Revolver"));
  // A wall block x 19 to 21 across the map, open only along the corridor z 10.
  for (int z = 0; z < 40; ++z) {
    if (z == 10) continue;
    for (int x = 19; x <= 21; ++x) fight.wall(Cell(x, z));
  }
  fight.place(fight.me(), Cell(12, 10));
  fight.place(fight.enemy(), Cell(30, 10));
  give_psylink(fight.world(), fight.me(), 4);
  gain(fight.world(), fight.me(), "Wallraise");
  fight.next_decision();
  const int wallraise = fight.row_with(EffectFamily::Wallraise);
  REQUIRE(wallraise >= 0);
  CHECK_EQ(fight.feature("ability", wallraise, "target_mode", static_cast<int>(TargetMode::Cell)), 1.0f);
  // The corridor's cells are chokes, refused for the cross (its arms would
  // stand on the walls); its west mouth takes it.
  const int mouth = fight.cell_row(Cell(18, 10));
  REQUIRE(mouth >= 0);
  CHECK(fight.cell_from(mouth, AbilityCellGenerator::Choke));
  const int inside = fight.cell_row(Cell(20, 10));
  REQUIRE(inside >= 0);
  CHECK_EQ(fight.target1(wallraise, kAbilityTargetCellBase + inside), 0);
  REQUIRE(fight.target1(wallraise, kAbilityTargetCellBase + mouth) != 0);
  fight.act(use(wallraise, kAbilityTargetCellBase + mouth));
  fight.run(70);
  const Building* rock = gen_grid::get_edifice(Cell(19, 10), fight.world().map());
  REQUIRE(rock != nullptr);
  CHECK_EQ(rock->def->def_name, "RaisedRocks");
  // The next observation shows the raised wall as a hazard area.
  fight.next_decision();
  const int wall = area_row(fight, 2);
  REQUIRE(wall >= 0);
  CHECK_EQ(fight.feature("hazard", wall, "remaining_ticks", 1), 1.0f);
}

TEST_CASE("usable: a jump pack leaps a wall line no path crosses; in flight its pawn stays active and on the map") {
  Fight fight(arena(kRevolver, "Gun_Revolver"));
  World& world = fight.world();
  // A wall line along x = 10 with deep water at (10, 10), seen over.
  for (int z = 0; z < 40; ++z) {
    if (z == 10) {
      world.map().terrain_grid().set_terrain({10, z}, &world.pack().get<TerrainDef>("WaterDeep"));
    } else {
      fight.wall(Cell(10, z));
    }
  }
  fight.place(fight.me(), Cell(4, 10));
  Thing& pack = wear(fight.world(), fight.me(), "Apparel_PackJump");
  fight.next_decision();
  const int jump = fight.row_with(EffectFamily::TeleportOrJump);
  REQUIRE(jump >= 0);
  CHECK_EQ(fight.feature("ability", jump, "uses_charges"), 1.0f);
  CHECK_NEAR(fight.feature("ability", jump, "range"), 23.9f / 40.0f, 1e-6f);
  CHECK_NEAR(fight.feature("ability", jump, "warmup_ticks"), std::log1p(30.0f / 60.0f), 1e-6f);
  // A beyond_wall cell: the pawn sees it and walking never reaches it.
  int landing = -1;
  for (int c = 0; c < fight.rows("ability_cell") && landing < 0; ++c) {
    if (fight.cell_from(c, AbilityCellGenerator::BeyondWall)) landing = c;
  }
  REQUIRE(landing >= 0);
  const Cell target = fight.cell_of(landing, fight.me());
  CHECK(target.x > 10);
  CHECK_EQ(fight.feature("ability_cell", landing, "reachable"), 0.0f);
  REQUIRE(fight.target1(jump, kAbilityTargetCellBase + landing) != 0);
  fight.act(use(jump, kAbilityTargetCellBase + landing));
  bool flew = false;
  bool inactive = false;
  bool enemy_events = false;
  for (int i = 0; i < 120 && !(flew && fight.me().spawned); ++i) {
    fight.run(1);
    flew = flew || combat::flyer_of(fight.me()) != nullptr;
    inactive = inactive || std::ranges::find(fight.last->became_inactive, fight.mine.front()) !=
                               fight.last->became_inactive.end();
    enemy_events = enemy_events || fight.decision_event(fight.them, DecisionEvent::EnemyLeft) ||
                   fight.decision_event(fight.them, DecisionEvent::EnemyEntered);
  }
  CHECK(flew);
  CHECK(!inactive);
  CHECK(!enemy_events);
  CHECK(fight.last->outcome.state == EpisodeState::Running);
  CHECK_EQ(fight.me().position, target);
  CHECK_EQ(combat::remaining_charges(pack), 4);
}

TEST_CASE("usable: a turret pack deploys the pawn's tactical turret on a flank cell") {
  Fight fight(arena(kRevolver, "Gun_Revolver"));
  fight.place(fight.me(), Cell(14, 20));
  fight.place(fight.enemy(), Cell(30, 20));
  wear(fight.world(), fight.me(), "Apparel_PackTurret");
  fight.next_decision();
  const int turret = fight.row_with(EffectFamily::SpawnTurret);
  REQUIRE(turret >= 0);
  int flank = -1;
  for (int c = 0; c < fight.rows("ability_cell") && flank < 0; ++c) {
    if (fight.cell_from(c, AbilityCellGenerator::Flank) && fight.target1(turret, kAbilityTargetCellBase + c) != 0) {
      flank = c;
    }
  }
  REQUIRE(flank >= 0);
  const Cell cell = fight.cell_of(flank, fight.me());
  fight.act(use(turret, kAbilityTargetCellBase + flank));
  const Building* deployed = nullptr;
  for (int i = 0; i < 200 && deployed == nullptr; ++i) {
    fight.run(1);
    for (const Thing* thing : fight.world().map().lister_things().all_things()) {
      if (thing->spawned && thing->def->def_name == "Turret_TacticalTurret") deployed = as_building(*thing);
    }
  }
  REQUIRE(deployed != nullptr);
  CHECK(deployed->faction == fight.me().faction);
  CHECK(deployed->position.distance_to(cell) <= 2.0f);
}

TEST_CASE("usable: a smokepop belt pops on the pawn itself, which then stands in a smoke cloud") {
  Fight fight(arena(kRevolver, "Gun_Revolver"));
  fight.place(fight.me(), Cell(14, 20));
  Thing& belt = wear(fight.world(), fight.me(), "Apparel_SmokepopBelt");
  fight.next_decision();
  const int smoke = fight.row_with(EffectFamily::Smoke);
  REQUIRE(smoke >= 0);
  CHECK_EQ(fight.feature("ability", smoke, "target_mode", static_cast<int>(TargetMode::Self)), 1.0f);
  CHECK_EQ(fight.feature("ability", smoke, "charges_left"), 1.0f);
  CHECK(fight.targets1(smoke) == std::vector<int>{kAbilityTargetSelf});
  CHECK_EQ(fight.feature("self", 0, "in_smoke"), 0.0f);
  fight.act(use(smoke, kAbilityTargetSelf));
  // The pop went off with the decision.
  CHECK(fight.world().map().gas_grid().any_gas(fight.me().position, GasType::BlindSmoke));
  CHECK_EQ(combat::remaining_charges(belt), 2);
  fight.next_decision();
  CHECK_EQ(fight.feature("self", 0, "in_smoke"), 1.0f);
  CHECK_NEAR(fight.feature("ability", fight.row_with(EffectFamily::Smoke), "charges_left"), 2.0f / 3.0f, 1e-6f);
  const int cloud = area_row(fight, 1);
  REQUIRE(cloud >= 0);
  CHECK_EQ(fight.feature("hazard", cloud, "inside_area"), 1.0f);
  // About the 4.9 PackRadius disc's cells: a radius near 4.9.
  CHECK(fight.feature("hazard", cloud, "area_radius") > 0.4f);
  CHECK_EQ(fight.feature("hazard", cloud, "remaining_ticks", 1), 1.0f);
  // v1's hazard kind and damage columns stay empty for an area.
  for (int k = 0; k < 3; ++k) CHECK_EQ(fight.feature("hazard", cloud, "kind", k), 0.0f);
}

TEST_CASE("usable: a low-shield pack's bubble covers its pawn; a skipshield also traps its shots") {
  Fight fight(arena(kRevolver, "Gun_Revolver"));
  fight.place(fight.me(), Cell(14, 20));
  wear(fight.world(), fight.me(), "Apparel_PackBroadshield");
  fight.next_decision();
  const int shield = fight.row_with(EffectFamily::ShieldBubble);
  REQUIRE(shield >= 0);
  fight.act(use(shield, kAbilityTargetSelf));
  fight.next_decision();
  CHECK_EQ(fight.feature("self", 0, "inside_friendly_shield"), 1.0f);
  CHECK_EQ(fight.feature("self", 0, "inside_hostile_shield"), 0.0f);
  const int bubble = area_row(fight, 0);
  REQUIRE(bubble >= 0);
  CHECK_EQ(fight.feature("hazard", bubble, "inside_area"), 1.0f);
  CHECK_EQ(fight.feature("hazard", bubble, "area_active"), 1.0f);
  CHECK_EQ(fight.feature("hazard", bubble, "blocks_outgoing"), 0.0f);

  // The skipshield psycast on the pawn's own cell: it stops shots both ways.
  Fight skip(arena(kRevolver, "Gun_Revolver"));
  skip.place(skip.me(), Cell(14, 20));
  // The skipshield is a level 6 psycast.
  give_psylink(skip.world(), skip.me(), 6);
  gain(skip.world(), skip.me(), "BulletShield");
  skip.next_decision();
  const int skipshield = skip.row_with(EffectFamily::ShieldBubble);
  REQUIRE(skipshield >= 0);
  const int own = skip.cell_row(skip.me().position);
  REQUIRE(own >= 0);
  CHECK(skip.cell_from(own, AbilityCellGenerator::Self));
  REQUIRE(skip.target1(skipshield, kAbilityTargetCellBase + own) != 0);
  skip.act(use(skipshield, kAbilityTargetCellBase + own));
  skip.run(30);
  skip.next_decision();
  CHECK_EQ(skip.feature("self", 0, "inside_friendly_shield"), 1.0f);
  CHECK_EQ(skip.feature("self", 0, "inside_hostile_shield"), 1.0f);
  const int skip_bubble = area_row(skip, 0);
  REQUIRE(skip_bubble >= 0);
  CHECK_EQ(skip.feature("hazard", skip_bubble, "blocks_outgoing"), 1.0f);
}

TEST_CASE("usable: the rows take the usables with a legal use first, then the ready ones, at most eight") {
  Fight fight(arena(kRevolver, "Gun_Revolver"));
  fight.place(fight.me(), Cell(20, 7));
  give_psylink(fight.world(), fight.me(), 6);
  for (const std::string_view name : {"Painblock", "Stun", "Burden", "BlindingPulse", "Beckon", "Skip", "Wallraise",
                                      "Smokepop", "Focus", "Berserk", "BerserkPulse", "BulletShield", "ChaosSkip"}) {
    gain(fight.world(), fight.me(), name);
  }
  fight.next_decision();
  CHECK_EQ(fight.rows("ability"), kMaxAbilities);
  // The rows with a legal use come first.
  bool ended = false;
  for (int row = 0; row < kMaxAbilities; ++row) {
    const bool legal = fight.feature("ability", row, "has_legal_use") != 0.0f;
    CHECK_EQ(legal, fight.ability(row) != 0);
    if (!legal) ended = true;
    if (ended) CHECK(!legal);
  }
}

TEST_CASE("usable: a covered ability's cooldown ending is an AbilityReady decision event") {
  Fight fight(arena(kRevolver, "Gun_Revolver"));
  const int spew = gain(fight.world(), fight.me(), "FireSpew");
  fight.next_decision();
  combat::start_cooldown(fight.world(), *combat::find_ability(fight.me(), spew), 5);
  bool ready = false;
  for (int i = 0; i < 10 && !ready; ++i) {
    fight.run(1);
    ready = fight.decision_event(fight.mine.front(), DecisionEvent::AbilityReady);
  }
  CHECK(ready);
}

TEST_CASE("usable: an invisible enemy is no token and no target; an invisible teammate shows its invisibility") {
  Fight fight(arena(std::string(kRevolver) + ", " + std::string(kRevolver), "Gun_Revolver"));
  fight.place(fight.me(), Cell(20, 7));
  give_psylink(fight.world(), fight.me(), 1);
  gain(fight.world(), fight.me(), "Stun");
  fight.next_decision();
  CHECK_EQ(fight.rows("enemy"), 1);
  CHECK(fight.target1(fight.row_with(EffectFamily::Stun), kAbilityTargetEnemyBase) != 0);
  const HediffDef& invisibility = fight.world().pack().get<HediffDef>("PsychicInvisibility");
  for (Pawn* pawn : {&fight.enemy(), &fight.pawn(fight.mine[1])}) {
    HediffRecord hediff = health::make_hediff(fight.world(), *pawn, invisibility, nullptr);
    hediff.ticks_to_disappear = 900;
    health::add_hediff(fight.world(), *pawn, std::move(hediff));
  }
  fight.run(2);
  fight.next_decision();
  CHECK_EQ(fight.rows("enemy"), 0);
  CHECK_EQ(fight.feature("context", 0, "standing_enemies"), 0.0f);
  CHECK_EQ(fight.ability(fight.row_with(EffectFamily::Stun)), 0);
  REQUIRE(fight.rows("teammate") == 1);
  CHECK_EQ(fight.feature("teammate", 0, "is_invisible"), 1.0f);
  CHECK_EQ(fight.feature("teammate", 0, "buff_ticks_left", 1), 1.0f);
}

TEST_CASE("observation v2: shots to down both ways follow the pain shock model, and a drug high shows its time left") {
  // Naked 30-year-olds without traits: PainShockThreshold 0.8, no pain, no
  // armor, HealthScale 1. A Bullet hit's Gunshot injury adds 0.0125 pain a
  // point, so 64 points put a pawn in pain shock: the assault rifle's 11 a
  // shot needs ceil(64 / 11) = 6 hits, the sniper rifle's 25 ceil(64 / 25)
  // = 3.
  Scene scene({40, 20});
  Pawn& me = scene.spawn_human(scene.colony, Cell(5, 10));
  Pawn& them = scene.spawn_human(scene.pirates, Cell(25, 10));
  scene.equip(me, "Gun_AssaultRifle");
  scene.equip(them, "Gun_SniperRifle");
  const EpisodeView episode = skirmish({&me}, {&them});
  scene.observe(episode, me);
  REQUIRE(scene.valid_rows("enemy") == 1);
  CHECK_NEAR(scene.feature("enemy", 0, "shots_to_down_them"), std::log1p(6.0f), 1e-6f);
  CHECK_NEAR(scene.feature("enemy", 0, "shots_to_down_me"), std::log1p(3.0f), 1e-6f);
  CHECK_EQ(scene.feature("self", 0, "drug_buff_ticks_left"), 0.0f);
  CHECK_EQ(scene.feature("self", 0, "psychic_sensitivity"), 1.0f);
  CHECK_EQ(scene.feature("self", 0, "psylink_level"), 0.0f);

  // Go-juice's high at severity 0.5 falls 0.75 a day, in 200-tick hash
  // interval steps: health's drug_buff_ticks_left, near 0.5 / 0.75 of 60,000
  // ticks.
  HediffRecord high = health::make_hediff(scene.world, me, scene.pack->get<HediffDef>("GoJuiceHigh"));
  health::hediff_severity_set(scene.world, me, high, 0.5f);
  health::add_hediff(scene.world, me, std::move(high));
  const int left = health::drug_buff_ticks_left(scene.world, me);
  CHECK(std::abs(left - 40000) <= 200);
  const float encoded = std::log1p(static_cast<float>(left) / 60.0f);
  scene.observe(episode, me);
  CHECK_NEAR(scene.feature("self", 0, "drug_buff_ticks_left"), encoded, 1e-6f);
  CHECK_EQ(scene.feature("self", 0, "drug_buff_ticks_left", 1), 1.0f);
  // Its painFactor 0.1 makes each point of damage a tenth as painful: 640
  // points, ceil(640 / 25) = 26 sniper hits.
  CHECK_NEAR(scene.feature("enemy", 0, "shots_to_down_me"), std::log1p(26.0f), 1e-6f);
  scene.observe(episode, them);
  CHECK_NEAR(scene.feature("enemy", 0, "drug_buff_ticks_left"), encoded, 1e-6f);
}

TEST_CASE("observation v2: a shot at the pawn turns its incoming fire toward the shooter") {
  Fight fight(arena(kRevolver, "Gun_Revolver"));
  fight.place(fight.me(), Cell(26, 7));
  // The holding gunner on the east edge shoots within its revolver's range.
  bool shot_at = false;
  for (int i = 0; i < 400 && !shot_at; ++i) {
    fight.next_decision();
    shot_at = fight.feature("self", 0, "incoming_fire_dx") != 0.0f;
  }
  REQUIRE(shot_at);
  const Pawn& them = fight.enemy();
  const Pawn& me = fight.me();
  const float dx = static_cast<float>(them.position.x - me.position.x);
  const float dz = static_cast<float>(them.position.z - me.position.z);
  const float distance = std::sqrt(dx * dx + dz * dz);
  // From the shooter's cell, which it has not left.
  CHECK_NEAR(fight.feature("self", 0, "incoming_fire_dx"), dx / distance, 0.05f);
  CHECK_NEAR(fight.feature("self", 0, "incoming_fire_dz"), dz / distance, 0.05f);
}

TEST_CASE("observation cache: uses applied between ticks give the same observations with the cache on and off") {
  // A smokepop pops and a low-shield deploys inside the round of decisions,
  // outside any tick: the Env invalidates the cache's per-state partition.
  std::vector<std::unique_ptr<Fight>> fights;
  for (const bool cache : {true, false}) {
    fights.push_back(std::make_unique<Fight>(arena(kRevolver, "Gun_Revolver"), false, 5, cache));
    Fight& fight = *fights.back();
    fight.place(fight.me(), Cell(22, 7));
    wear(fight.world(), fight.me(), "Apparel_SmokepopBelt");
    wear(fight.world(), fight.me(), "Apparel_PackBroadshield");
    fight.next_decision();
  }
  for (const EffectFamily family : {EffectFamily::Smoke, EffectFamily::ShieldBubble}) {
    for (auto& fight : fights) {
      const int row = fight->row_with(family);
      REQUIRE(row >= 0);
      fight->act(use(row, kAbilityTargetSelf));
    }
    for (int round = 0; round < 6; ++round) {
      for (auto& fight : fights) fight->next_decision();
      CHECK(fights[0]->buffers.features == fights[1]->buffers.features);
      CHECK(fights[0]->buffers.token_mask == fights[1]->buffers.token_mask);
      CHECK(fights[0]->buffers.action_mask == fights[1]->buffers.action_mask);
      // The const view: taking the Simulation for writing would clear the cache.
      const Env& on = fights[0]->env;
      const Env& off = fights[1]->env;
      CHECK_EQ(on.simulation().state_hash(), off.simulation().state_hash());
    }
  }
}

TEST_CASE("usable: a carried go-juice is a self buff the pawn takes with one action, then its high shows") {
  Fight fight(arena(kRevolver, "Gun_Revolver"));
  fight.place(fight.me(), Cell(14, 20));
  carry(fight.world(), fight.me(), "GoJuice", 1);
  fight.next_decision();
  const int drug = fight.row_with(EffectFamily::Buff);
  REQUIRE(drug >= 0);
  CHECK_EQ(fight.feature("ability", drug, "is_drug"), 1.0f);
  CHECK_EQ(fight.feature("ability", drug, "target_mode", static_cast<int>(TargetMode::Self)), 1.0f);
  CHECK_EQ(fight.feature("ability", drug, "uses_charges"), 1.0f);
  CHECK_EQ(fight.feature("ability", drug, "charges_left"), 1.0f);
  CHECK_EQ(fight.feature("ability", drug, "range"), 0.0f);
  CHECK_EQ(fight.feature("ability", drug, "needs_los"), 0.0f);
  // ai's drug_info: the 80 base ingest ticks (go-juice does not use the
  // eating speed).
  const std::optional<DrugInfo> info =
      drug_info(fight.world(), fight.me(), fight.world().pack().get<ThingDef>("GoJuice"));
  REQUIRE(info.has_value());
  CHECK_EQ(info->ingest_ticks, 80);
  CHECK_NEAR(fight.feature("ability", drug, "warmup_ticks"), std::log1p(80.0f / 60.0f), 1e-6f);
  CHECK(fight.targets1(drug) == std::vector<int>{kAbilityTargetSelf});
  CHECK_EQ(fight.feature("self", 0, "drug_buff_ticks_left", 1), 0.0f);
  fight.act(use(drug, kAbilityTargetSelf));
  const HediffDef& high = fight.world().pack().get<HediffDef>("GoJuiceHigh");
  bool taken = false;
  for (int i = 0; i < 120 && !taken; ++i) {
    fight.run(1);
    taken = health::first_hediff_of_def(fight.me(), high) != nullptr;
  }
  REQUIRE(taken);
  CHECK(fight.me().inventory.empty());
  fight.next_decision();
  // The dose is gone with its row; the high's time left is health's.
  CHECK_EQ(fight.row_with(EffectFamily::Buff), -1);
  const int left = health::drug_buff_ticks_left(fight.world(), fight.me());
  CHECK(left > 30000);
  CHECK_NEAR(fight.feature("self", 0, "drug_buff_ticks_left"), std::log1p(static_cast<float>(left) / 60.0f), 1e-5f);
}

TEST_CASE("usable: the gene and equipment abilities' families, and a hellcat raider's burner is a row") {
  const DataPack& pack = *world_test::vanilla_pack();
  const auto families = [&](std::string_view name) { return ability_effects(pack.get<AbilityDef>(name)); };
  for (const std::string_view name : {"PiercingSpine", "AcidSpray", "FireBurst", "FireSpew", "HellcatBurner",
                                      "IncineratorBurner"}) {
    CHECK_EQ(families(name), effect_bit(EffectFamily::Damage));
    CHECK(ability_covered(pack.get<AbilityDef>(name)));
  }
  CHECK_EQ(families("FoamSpray"), effect_bit(EffectFamily::Firefoam));
  CHECK_EQ(families("Longjump"), effect_bit(EffectFamily::TeleportOrJump));
  CHECK(ability_covered(pack.get<AbilityDef>("Longjump")));
  CHECK(ability_target_mode(pack.get<AbilityDef>("Longjump")) == TargetMode::Cell);

  // A colonist whose only ability is its hellcat rifle's burner.
  Fight fight(arena(R"({"kind": "Colonist", "weapon": "Gun_HellcatRifle"})", "Gun_Revolver"));
  // Within the burner's 9.9 cells of the enemy.
  fight.place(fight.me(), Cell(fight.enemy().position.x - 6, fight.enemy().position.z));
  REQUIRE(fight.me().combat.abilities.abilities.empty());
  fight.next_decision();
  const int burner = fight.row_with(EffectFamily::Damage);
  REQUIRE(burner >= 0);
  CHECK_EQ(fight.feature("ability", burner, "uses_charges"), 1.0f);
  CHECK_EQ(fight.feature("ability", burner, "target_mode", static_cast<int>(TargetMode::Cell)), 1.0f);
  // Its cone takes the enemy cells.
  CHECK(fight.ability(burner) != 0);
}

TEST_CASE("usable: a policy raider times its own go-juice; a bot's raider takes it through its duty's drug step") {
  // Raiders under an assault lord (the duty's JobGiver_TakeCombatEnhancingDrug
  // with onlyIfInDanger false) carrying one go-juice each.
  const scenario::ScenarioSpec spec = spec_from(R"({
    "format": "rwsim-scenario-1",
    "name": "drug_raid",
    "map": {"generator": "open", "size": 40},
    "teams": [
      {"faction": "PlayerColony", "side": "west", "squads": [
        {"pawns": [{"kind": "Colonist", "weapon": "Gun_Revolver"}], "lord": "none", "drafted": true}]},
      {"faction": "Pirate", "side": "east", "squads": [
        {"pawns": [{"kind": "Mercenary_Gunner", "weapon": "Gun_Revolver"}], "lord": "assault_colony"}]}
    ]
  })");
  const HediffDef* high = nullptr;
  for (const std::string control : {"policy", "bot:rush"}) {
    Env env(world_test::vanilla_pack(), config_for(spec, {"bot:hold", control}));
    SlotBuffers buffers(env);
    const StepResult* last = &env.reset(4, buffers.view());
    World& world = env.simulation().world();
    Pawn& raider = pawn_of(env, team_pawns(env, 1).front());
    raider.inventory.clear();
    carry(world, raider, "GoJuice", 1);
    high = &world.pack().get<HediffDef>("GoJuiceHigh");
    bool taken = false;
    for (int i = 0; i < 600 && !taken && last->outcome.state == EpisodeState::Running; ++i) {
      std::vector<Action> actions(last->decisions.size(), Action{});
      last = &env.step(actions, buffers.view(), 1);
      taken = health::first_hediff_of_def(raider, *high) != nullptr;
    }
    // The policy answered Continue throughout: it took nothing.
    CHECK_EQ(taken, control != "policy");
  }
}

TEST_CASE("usable: a policy pawn starts the fight with its carried drugs, which the vanilla duty takes at once") {
  // squad_4v4_full_suite's first pawn carries a go-juice under an assault
  // lord, whose duty takes the drug as the pawn's first job: the vanilla
  // AI's own pawn starts ingesting, a policy pawn keeps it (the control
  // table holds it from its first job).
  const ThingDef& go_juice = world_test::vanilla_pack()->get<ThingDef>("GoJuice");
  for (const std::string control : {"policy", "vanilla"}) {
    Env env(world_test::vanilla_pack(), config_for(library_spec("squad_4v4_full_suite"), {control, control}));
    SlotBuffers buffers(env);
    env.reset(1, buffers.view());
    const Pawn& carrier = pawn_of(env, team_pawns(env, 0).front());
    const std::vector<const ThingDef*> drugs = usable_drugs(carrier);
    const bool carried = std::ranges::find(drugs, &go_juice) != drugs.end();
    CHECK_EQ(carried, control == "policy");
    if (control == "vanilla") {
      REQUIRE(carrier.ai.cur_job.has_value());
      CHECK_EQ(carrier.ai.cur_job->def->def_name, "Ingest");
    }
  }
}

TEST_CASE("usable: a bot's and a policy's carriers keep their go-juice and yayo through reset; a bot's carrier takes "
          "its dose on its duty's Ingest") {
  // squad_4v4_full_suite and ce_squad_4v4_fireteam list go-juice and yayo
  // carriers under assault lords, whose duty's JobGiver_TakeCombatEnhancingDrug
  // (onlyIfInDanger false) gives the Ingest as a carrier's first job. The
  // control table holds the participants before the lords' first jobs, so a
  // bot's carrier starts on that Ingest through the insert's drug step, whose
  // first toil (PrepareToIngestToils_ToolUser) takes the dose out of the
  // inventory into its hands; a policy's carrier gets no drug step and starts
  // on its intent's wait. Reset's takeover re-think
  // (Pawn_JobTracker.CheckForJobOverride) must leave both jobs alone: on the
  // Ingest it found no drug left in the inventory, so ShouldStartJobFromThinkTree
  // started the intent's Wait_Combat over it and the Ingest's cleanup dropped
  // the dose at the carrier's feet.
  const std::array<std::pair<std::string_view, bool>, 2> scenarios = {
      {{"squad_4v4_full_suite", false}, {"ce_squad_4v4_fireteam", true}}};
  for (const auto& [name, ce] : scenarios) {
    const std::shared_ptr<const DataPack> pack = ce ? ce_pack() : world_test::vanilla_pack();
    const scenario::ScenarioSpec spec = scenario::load_scenario_file(
        test::source_path("data/scenarios/" + std::string(name) + ".json"), *pack);
    const ThingDef& go_juice = pack->get<ThingDef>("GoJuice");
    const ThingDef& yayo = pack->get<ThingDef>("Yayo");
    const std::map<const ThingDef*, const HediffDef*> highs = {{&go_juice, &pack->get<HediffDef>("GoJuiceHigh")},
                                                                {&yayo, &pack->get<HediffDef>("YayoHigh")}};
    for (const std::string control : {"bot:hold", "policy"}) {
      const std::string label = std::string(name) + " " + control;
      const EnvConfig config = ce ? ce_config_for(spec, {control, control}) : config_for(spec, {control, control});
      Env env(pack, config);
      SlotBuffers buffers(env);
      const StepResult* last = &env.reset(1, buffers.view());
      World& world = env.simulation().world();
      for (const Thing* thing : world.map().lister_things().all_things()) {
        if (thing->def == &go_juice || thing->def == &yayo) test::fail(__FILE__, __LINE__, label + ": a dose lies on the map");
      }
      // The listed carriers and their doses, in team, squad and pawn order.
      std::vector<std::pair<ThingId, const ThingDef*>> carriers;
      for (std::size_t t = 0; t < spec.teams.size(); ++t) {
        for (std::size_t s = 0; s < spec.teams[t].squads.size(); ++s) {
          for (std::size_t p = 0; p < spec.teams[t].squads[s].pawns.size(); ++p) {
            const scenario::PawnSpec& listed = spec.teams[t].squads[s].pawns[p];
            if (!listed.drugs) continue;
            for (const scenario::DrugSpec& drug : *listed.drugs) {
              const ThingDef* def = &pack->get<ThingDef>(drug.def);
              if (def != &go_juice && def != &yayo) continue;
              carriers.emplace_back(env.instance().teams[t].squads[s].pawns[p].pawn, def);
            }
          }
        }
      }
      REQUIRE(carriers.size() >= 4);
      for (const auto& [id, dose] : carriers) {
        const Pawn& carrier = pawn_of(env, id);
        if (control == "policy") {
          // It keeps the dose to time it through Use ability.
          const std::vector<const ThingDef*> drugs = usable_drugs(carrier);
          CHECK(std::ranges::find(drugs, dose) != drugs.end());
        } else {
          // It is on its duty's Ingest, the dose in its hands.
          REQUIRE(carrier.ai.cur_job.has_value());
          CHECK_EQ(carrier.ai.cur_job->def->def_name, "Ingest");
          REQUIRE(carrier.carried != nullptr);
          CHECK(carrier.carried->def == dose);
        }
      }
      // A bot's carriers take their doses; the policy, answering Continue,
      // takes none.
      for (int i = 0; i < 400 && last->outcome.state == EpisodeState::Running; ++i) {
        std::vector<Action> actions(last->decisions.size(), Action{});
        last = &env.step(actions, buffers.view(), 1);
      }
      for (const auto& [id, dose] : carriers) {
        const bool high = health::first_hediff_of_def(pawn_of(env, id), *highs.at(dose)) != nullptr;
        if (high != (control != "policy")) {
          test::fail(__FILE__, __LINE__, label + ": pawn " + std::to_string(id) + (high ? " is" : " is not") + " high");
        }
      }
    }
  }
}

TEST_CASE("usable: Coagulate casts whole but has no family in schemas v2 and v3_ce, so it is no row") {
  const DataPack& pack = *world_test::vanilla_pack();
  const AbilityDef& coagulate = pack.get<AbilityDef>("Coagulate");
  // Verb_CastAbilityTouch with HemogenCost, Coagulate and RequiresCapacity:
  // the sim runs the whole cast, while the tend is no effect family the
  // schemas observe, so the ability stays hidden as before it was ported.
  CHECK(ability_cast_ported(coagulate));
  CHECK_EQ(ability_effects(coagulate), static_cast<std::uint16_t>(0));
  CHECK(!ability_covered(coagulate));
  // Bloodfeed and ReimplantXenogerm share RequiresCapacity, but their own
  // comps are outside the sim.
  for (const char* other : {"Bloodfeed", "ReimplantXenogerm"}) CHECK(!ability_cast_ported(pack.get<AbilityDef>(other)));
}

TEST_CASE("usable: hunter drone, disruptor flare and tox packs expose legal rows and execute cleanly") {
  // 1. Hunter drone pack spawns a hostile Drone_Hunter observed by the opponent.
  {
    Fight fight(arena(kRevolver, "Gun_Revolver"));
    fight.place(fight.me(), Cell(10, 20));
    fight.place(fight.enemy(), Cell(24, 20));
    wear(fight.world(), fight.me(), "Apparel_PackHunter");
    fight.next_decision();
    const int row = fight.row_with(EffectFamily::SpawnTurret);
    REQUIRE(row >= 0);
    CHECK_EQ(fight.feature("ability", row, "effects", static_cast<int>(EffectFamily::Damage)), 1.0f);
    CHECK_EQ(fight.feature("ability", row, "target_mode", static_cast<int>(TargetMode::Cell)), 1.0f);
    int target_cell = -1;
    for (const int t : fight.targets1(row)) {
      if (t >= kAbilityTargetCellBase) {
        target_cell = t;
        break;
      }
    }
    REQUIRE(target_cell >= kAbilityTargetCellBase);
    fight.act(use(row, target_cell));
    bool spawned_drone = false;
    for (int i = 0; i < 200 && !spawned_drone; ++i) {
      fight.run(1);
      for (const Pawn* p : fight.world().map().map_pawns().all_pawns_spawned()) {
        if (p->def->def_name == "Drone_Hunter") spawned_drone = true;
      }
    }
    CHECK(spawned_drone);
  }
  // 2. Disruptor flare pack exposes Stun | Debuff cell target and flashes on impact.
  {
    Fight fight(arena(kRevolver, "Gun_Revolver"));
    fight.place(fight.me(), Cell(10, 20));
    fight.place(fight.enemy(), Cell(24, 20));
    wear(fight.world(), fight.me(), "Apparel_DisruptorFlarePack");
    fight.next_decision();
    const int row = fight.row_with(EffectFamily::Stun);
    REQUIRE(row >= 0);
    CHECK_EQ(fight.feature("ability", row, "effects", static_cast<int>(EffectFamily::Debuff)), 1.0f);
    CHECK_EQ(fight.feature("ability", row, "target_mode", static_cast<int>(TargetMode::Cell)), 1.0f);
    int target_cell = -1;
    for (const int t : fight.targets1(row)) {
      if (t >= kAbilityTargetCellBase) {
        target_cell = t;
        break;
      }
    }
    REQUIRE(target_cell >= kAbilityTargetCellBase);
    fight.act(use(row, target_cell));
    bool flared = false;
    for (int i = 0; i < 160 && !flared; ++i) {
      fight.run(1);
      for (const Thing* t : fight.world().map().lister_things().all_things()) {
        if (t->spawned && t->def->def_name == "DisruptorFlare") flared = true;
      }
    }
    CHECK(flared);
  }
  // 3. Tox pack exposes Self Damage | Debuff and releases ToxGas on use.
  {
    Fight fight(arena(kRevolver, "Gun_Revolver"));
    fight.place(fight.me(), Cell(14, 20));
    fight.place(fight.enemy(), Cell(16, 20));
    wear(fight.world(), fight.me(), "Apparel_PackTox");
    fight.next_decision();
    const int row = fight.row_with(EffectFamily::Debuff);
    REQUIRE(row >= 0);
    CHECK_EQ(fight.feature("ability", row, "effects", static_cast<int>(EffectFamily::Damage)), 1.0f);
    CHECK_EQ(fight.feature("ability", row, "target_mode", static_cast<int>(TargetMode::Self)), 1.0f);
    CHECK(fight.targets1(row) == std::vector<int>{kAbilityTargetSelf});
    fight.act(use(row, kAbilityTargetSelf));
    fight.run(90);
    CHECK(fight.world().map().gas_grid().any_gas(fight.me().position, GasType::ToxGas));
  }
}

TEST_CASE("usable: a queued null job disables abilities cleanly during observation and mask queries") {
  Scene scene;
  Pawn& caster = scene.spawn_human(scene.colony, {8, 10});
  Pawn& target = scene.spawn_human(scene.pirates, {10, 10});
  give_psylink(scene.world, caster, 2);
  const int stun_id = gain(scene.world, caster, "Stun");
  GeneRecord bloodfeeder;
  bloodfeeder.def = &scene.pack->get<GeneDef>("Bloodfeeder");
  caster.genes.push_back(bloodfeeder);
  GeneRecord hemogen;
  hemogen.def = &scene.pack->get<GeneDef>("Hemogenic");
  hemogen.resource_cur = 0.8f;
  hemogen.resource_max = 1.0f;
  caster.genes.push_back(hemogen);
  const int spine_id = gain(scene.world, caster, "PiercingSpine");

  const Usable stun{UsableKind::Ability, stun_id};
  const Usable spine{UsableKind::Ability, spine_id};
  REQUIRE(usable_ready(scene.world, caster, stun));
  REQUIRE(usable_legal(scene.world, caster, stun, LocalTarget(&target)));
  REQUIRE(usable_ready(scene.world, caster, spine));
  REQUIRE(usable_legal(scene.world, caster, spine, LocalTarget(&target)));

  caster.ai.job_queue.push_back(QueuedJob{});
  REQUIRE(caster.ai.job_queue.front().null_job());

  // Direct combat::cast_refusal outside ObserverReads preserves NRE parity.
  CHECK_THROWS_AS(combat::cast_refusal(scene.world, caster, stun_id, LocalTarget(&target)), GameNullReference);

  // Env usable queries and standalone ObservationBuilder::build must not throw.
  CHECK(!usable_ready(scene.world, caster, stun));
  CHECK(!usable_legal(scene.world, caster, stun, LocalTarget(&target)));
  CHECK(!usable_target_legal(scene.world, caster, stun, LocalTarget(&target)));
  CHECK(!usable_ready(scene.world, caster, spine));
  CHECK(!usable_legal(scene.world, caster, spine, LocalTarget(&target)));
  CHECK(!usable_target_legal(scene.world, caster, spine, LocalTarget(&target)));

  const ObservationSchema& schema = ObservationSchema::v4();
  Buffers out(schema);
  scene.builder.build(scene.world, skirmish({&caster}, {&target}), caster, out.view(), nullptr, &schema);
  CHECK_EQ(scene.builder.mask().kinds[static_cast<int>(ActionKind::UseAbility)], 0);
}
