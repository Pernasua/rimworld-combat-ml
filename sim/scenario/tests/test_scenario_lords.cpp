// The lords, drafts and options build_scenario applies: AssaultColony raiders
// hold their duty from the first tick, an allied faction's squad defends its
// centre, drafted colonists wait in Wait_Combat with fire at will, a raid
// gets one lord per arrival group (IncidentParmsUtility.SplitIntoGroups'
// order) with one raid seed, the player's defend_point and exit_map_best
// squads, points squads, weapon overrides, hostility responses, the
// factions' relations, and the refusals.

#include <algorithm>
#include <set>
#include <stdexcept>
#include <string>

#include "rwsim/ai/ai.hpp"
#include "rwsim/data/faction_defs.hpp"
#include "rwsim/data/job_defs.hpp"
#include "rwsim/data/pawn_kind_defs.hpp"
#include "rwsim/scenario/lords.hpp"
#include "rwsim/scenario/rng_purposes.hpp"
#include "scenario_run_fixture.hpp"

using namespace rwsim;
using namespace rwsim::scenario;
using namespace rwsim::scenario_test;

namespace {

ScenarioSpec spec_of(std::string_view json) { return ScenarioSpec::from_json(Json::parse(json), *vanilla_pack()); }

std::string duty_name(const Pawn& pawn) {
  return pawn.ai.mind.duty.has_value() ? pawn.ai.mind.duty->def->def_name : std::string("none");
}

std::string job_name(const Pawn& pawn) {
  return pawn.ai.cur_job.has_value() ? pawn.ai.cur_job->def->def_name : std::string("none");
}

const Lord& lord_with(game::Simulation& sim, LordId id) {
  const Lord* lord = find_lord(sim.ai(), id);
  REQUIRE(lord != nullptr);
  return *lord;
}

// The transition out of the lord's starting toil with a Trigger_TicksPassed,
// null without one.
const Trigger_TicksPassed* ticks_passed_from(const Lord& lord, std::string_view toil_class) {
  for (const auto& transition : lord.graph().transitions) {
    const bool from = std::ranges::any_of(
        transition->sources, [&](const LordToil* toil) { return toil->class_name() == toil_class; });
    if (!from) continue;
    for (const auto& trigger : transition->triggers) {
      if (const auto* ticks = dynamic_cast<const Trigger_TicksPassed*>(trigger.get())) return ticks;
    }
  }
  return nullptr;
}

constexpr std::string_view kSkirmishWithAllies = R"({
  "format": "rwsim-scenario-1", "name": "allies", "map": {"generator": "open", "size": 40},
  "teams": [
    {"faction": "PlayerColony", "side": "west", "squads": [
      {"pawns": [{"kind": "Colonist", "weapon": "Gun_AssaultRifle"}, {"kind": "Colonist", "weapon": "Gun_Revolver"}],
       "lord": "none", "drafted": true}]},
    {"faction": "OutlanderCivil", "side": "west", "squads": [
      {"pawns": [{"kind": "Town_Guard"}, {"kind": "Town_Guard"}, {"kind": "Town_Guard"}], "lord": "defend_point"}]},
    {"faction": "Pirate", "side": "east", "squads": [
      {"pawns": [{"kind": "Mercenary_Gunner"}, {"kind": "Mercenary_Gunner"}], "lord": "assault_colony"}]}]
})";

// A drafted colonist with a revolver on the west edge against a mercenary
// gunner with a revolver assaulting from the east.
constexpr std::string_view kColonistDuel = R"({
  "format": "rwsim-scenario-1", "name": "colonist_duel", "map": {"generator": "open", "size": 40},
  "teams": [
    {"faction": "PlayerColony", "side": "west", "squads": [
      {"pawns": [{"kind": "Colonist", "weapon": "Gun_Revolver"}], "lord": "none", "drafted": true}]},
    {"faction": "Pirate", "side": "east", "squads": [
      {"pawns": [{"kind": "Mercenary_Gunner", "weapon": "Gun_Revolver"}], "lord": "assault_colony"}]}]
})";

}  // namespace

TEST_CASE("lords: raiders assault from the first tick, allies defend their centre, colonists wait drafted") {
  const ScenarioSpec spec = spec_of(kSkirmishWithAllies);
  BuiltScenario built = build(spec, 3);
  game::Simulation& sim = *built.sim;
  World& world = sim.world();
  const ScenarioInstance& instance = built.instance;
  const TeamInstance& colonists = instance.teams[0];
  const TeamInstance& allies = instance.teams[1];
  const TeamInstance& raiders = instance.teams[2];

  // Relations: the outlanders are friendly to the player (neither naturalEnemy
  // nor permanently hostile), the pirates permanent enemies of everyone.
  const Faction& colony = *world.find_faction(colonists.faction);
  const Faction& outlanders = *world.find_faction(allies.faction);
  const Faction& pirates = *world.find_faction(raiders.faction);
  CHECK(relation_kind_with(colony, outlanders) == FactionRelationKind::Ally);
  CHECK_EQ(goodwill_with(colony, outlanders), 100);
  CHECK(relation_kind_with(colony, pirates) == FactionRelationKind::Hostile);
  CHECK(relation_kind_with(outlanders, pirates) == FactionRelationKind::Hostile);
  CHECK(colonists.seat == TeamSeat::Colonist);
  CHECK(allies.seat == TeamSeat::Ally);
  CHECK(raiders.seat == TeamSeat::Raider);
  // No team defends the map: every team skirmishes.
  for (const TeamInstance& team : instance.teams) CHECK(team.role == TeamRole::Skirmisher);

  // LordJob_AssaultColony starts in LordToil_AssaultColony, whose duties
  // reach every raider when the lord is made.
  const LordId raid_lord = raiders.squads[0].lords.at(0);
  CHECK_EQ(raiders.squads[0].lords.size(), 1u);
  CHECK_EQ(lord_with(sim, raid_lord).cur_lord_toil()->class_name(), std::string("LordToil_AssaultColony"));
  // The allies: LordJob_DefendPoint at their squad's centre, the start cell
  // nearest the mean of their starts.
  REQUIRE(allies.squads[0].defend_point.has_value());
  CHECK(*allies.squads[0].defend_point == allies.squads[0].center);
  CHECK(allies.objectives == std::vector<Cell>{allies.squads[0].center});
  const Lord& defend_lord = lord_with(sim, allies.squads[0].lords.at(0));
  CHECK_EQ(defend_lord.job().class_name(), std::string("LordJob_DefendPoint"));
  CHECK_EQ(defend_lord.cur_lord_toil()->class_name(), std::string("LordToil_DefendPoint"));
  CHECK(colonists.squads[0].lords.empty());

  sim.tick();
  for (const PawnInstance& raider : raiders.squads[0].pawns) {
    const Pawn& pawn = pawn_of(sim, raider.pawn);
    CHECK_EQ(duty_name(pawn), std::string("AssaultColony"));
    CHECK_EQ(raider.lord, raid_lord);
  }
  for (const PawnInstance& ally : allies.squads[0].pawns) {
    const Pawn& pawn = pawn_of(sim, ally.pawn);
    REQUIRE(pawn.ai.mind.duty.has_value());
    CHECK_EQ(duty_name(pawn), std::string("Defend"));
    CHECK(pawn.ai.mind.duty->focus.cell == allies.squads[0].center);
    // LordToil_DefendPoint: the kind's defendPointRadius when set, else 28.
    const float kind_radius = pawn.kind_def->defend_point_radius;
    CHECK_EQ(pawn.ai.mind.duty->radius, kind_radius >= 0.0f ? kind_radius : 28.0f);
  }
  // Drafting (Pawn_DraftController.Drafted) turns fire at will on and ends
  // the job; the drafted think gives Wait_Combat on the next tick.
  for (const PawnInstance& colonist : colonists.squads[0].pawns) {
    const Pawn& pawn = pawn_of(sim, colonist.pawn);
    CHECK(pawn.drafted);
    CHECK(pawn.fire_at_will);
    CHECK_EQ(job_name(pawn), std::string("Wait_Combat"));
    CHECK(!pawn.ai.mind.duty.has_value());
    // The game's default hostility response.
    CHECK(pawn.ai.hostility_response == HostilityResponseMode::Flee);
  }
  // The squad centre is one of the squad's start cells.
  const auto& ally_pawns = allies.squads[0].pawns;
  CHECK(std::ranges::any_of(ally_pawns, [&](const PawnInstance& p) { return p.start.cell == allies.squads[0].center; }));
}

TEST_CASE("lords: a raid makes one lord per arrival group, last pawn first, with its can_timeout_or_flee") {
  for (const bool can_flee : {true, false}) {
    const std::string json = std::string(R"({
      "format": "rwsim-scenario-1", "name": "groups", "map": {"generator": "open", "size": 50},
      "teams": [
        {"faction": "PlayerColony", "side": "west", "squads": [
          {"pawns": [{"kind": "Colonist"}], "lord": "none", "drafted": true}]},
        {"faction": "Pirate", "side": "edge", "squads": [
          {"pawns": [{"kind": "Pirate"}, {"kind": "Pirate"}, {"kind": "Pirate"}, {"kind": "Drifter"}],
           "lord": "assault_colony"},
          {"pawns": [{"kind": "Drifter"}, {"kind": "Pirate"}, {"kind": "Drifter"}], "lord": "assault_colony"}]}],
      "raid": {"edges": ["east"])") + (can_flee ? "" : R"(, "can_timeout_or_flee": false)") + "}}";
    const ScenarioSpec spec = spec_of(json);
    for (std::uint64_t seed = 1; seed <= 4; ++seed) {
      BuiltScenario built = build(spec, seed);
      game::Simulation& sim = *built.sim;
      const ScenarioInstance& instance = built.instance;
      REQUIRE(instance.raid.has_value());
      const RaidArrival& arrival = *instance.raid;
      // EdgeWalkInGroups for 7 pawns: Rand.RangeInclusive(2, 3) groups.
      CHECK(arrival.groups.size() >= 2u);
      CHECK(arrival.groups.size() <= 3u);
      // The raid's pawns in spec order, as the arrival indexes them.
      std::vector<ThingId> raid_pawns;
      for (const SquadInstance& squad : instance.teams[1].squads) {
        for (const PawnInstance& pawn : squad.pawns) raid_pawns.push_back(pawn.pawn);
      }
      const std::vector<std::vector<int>> groups =
          split_into_groups(static_cast<int>(raid_pawns.size()), arrival.pawn_groups);
      // The lords in creation order follow SplitIntoGroups; each lord's first
      // pawn is its group's last pawn in raid order.
      REQUIRE(sim.ai().lords.size() == groups.size());
      for (std::size_t g = 0; g < groups.size(); ++g) {
        const Lord& lord = *sim.ai().lords[g];
        REQUIRE(lord.owned_pawns.size() == groups[g].size());
        for (std::size_t i = 0; i < groups[g].size(); ++i) {
          CHECK_EQ(lord.owned_pawns[i]->id, raid_pawns[static_cast<std::size_t>(groups[g][i])]);
        }
        CHECK_EQ(lord.job().class_name(), std::string("LordJob_AssaultColony"));
        // canTimeoutOrFlee adds the give-up transition (Trigger_TicksPassed
        // over AssaultTimeBeforeGiveUp) out of the assault.
        const Trigger_TicksPassed* give_up = ticks_passed_from(lord, "LordToil_AssaultColony");
        CHECK_EQ(give_up != nullptr, can_flee);
        if (give_up != nullptr) {
          CHECK(give_up->duration() >= LordJob_AssaultColony::kAssaultTimeBeforeGiveUp.min);
          CHECK(give_up->duration() <= LordJob_AssaultColony::kAssaultTimeBeforeGiveUp.max);
        }
      }
      for (const ThingId id : raid_pawns) CHECK(instance.pawn(id)->lord != kNoLord);
    }
  }
}

TEST_CASE("lords: a staging raid's lords share one raid seed and stage at the spec's cell") {
  const ScenarioSpec spec = spec_of(R"({
    "format": "rwsim-scenario-1", "name": "staging", "map": {"generator": "open", "size": 50},
    "teams": [
      {"faction": "PlayerColony", "side": "west", "squads": [{"pawns": [{"kind": "Colonist"}], "lord": "none"}]},
      {"faction": "Pirate", "side": "edge", "squads": [
        {"pawns": [{"kind": "Pirate"}, {"kind": "Pirate"}, {"kind": "Pirate"}, {"kind": "Pirate"}, {"kind": "Pirate"}],
         "lord": "stage_then_attack", "stage_cell": {"x": 40, "z": 25}}]}],
    "raid": {"edges": ["east"]}})");
  BuiltScenario built = build(spec, 9);
  game::Simulation& sim = *built.sim;
  REQUIRE(sim.ai().lords.size() >= 2u);
  // RaidStrategyWorker.MakeLords draws raidSeed = Rand.Int once, from the
  // kRaidSeed stream at tick 0; LordJob_StageThenAttack's staging time is
  // Rand.RangeSeeded(5000, 15000, raidSeed), the same for every group.
  Rand rand = sim.world().rand(rng_purpose::kRaidSeed, ThingId{0});
  const int raid_seed = rand.next_int();
  const int expected = LordJob_StageThenAttack(*sim.world().find_faction(built.instance.teams[1].faction),
                                               Cell(40, 25), raid_seed)
                           .tick_limit();
  for (const auto& lord : sim.ai().lords) {
    CHECK_EQ(lord->cur_lord_toil()->class_name(), std::string("LordToil_Stage"));
    CHECK(lord->cur_lord_toil()->flag_loc() == Cell(40, 25));
    const Trigger_TicksPassed* stage_over = ticks_passed_from(*lord, "LordToil_Stage");
    REQUIRE(stage_over != nullptr);
    CHECK_EQ(stage_over->duration(), expected);
  }
  sim.tick();
  for (const PawnInstance& pawn : built.instance.teams[1].squads[0].pawns) {
    CHECK_EQ(duty_name(pawn_of(sim, pawn.pawn)), std::string("Defend"));
  }
}

TEST_CASE("lords: a player defend_point squad defends the colony centre and an exit_map_best squad leaves") {
  const ScenarioSpec spec = spec_of(R"({
    "format": "rwsim-scenario-1", "name": "base", "map": {"generator": "bunker_breach", "size": 60},
    "teams": [
      {"faction": "PlayerColony", "side": "defender", "squads": [
        {"pawns": [{"kind": "Colonist"}, {"kind": "Colonist"}], "lord": "defend_point",
         "hostility_response": "attack"}]},
      {"faction": "OutlanderCivil", "side": "west", "squads": [
        {"pawns": [{"kind": "Town_Guard"}], "lord": "exit_map_best"}]},
      {"faction": "Pirate", "side": "edge", "squads": [
        {"pawns": [{"kind": "Pirate"}, {"kind": "Pirate"}], "lord": "assault_colony"}]}],
    "raid": {"groups": "one"}})");
  BuiltScenario built = build(spec, 4);
  game::Simulation& sim = *built.sim;
  const ScenarioInstance& instance = built.instance;
  const Cell colony_center = instance.layout.colony_center;
  REQUIRE(colony_center.is_valid());
  const TeamInstance& colonists = instance.teams[0];
  REQUIRE(colonists.squads[0].defend_point.has_value());
  CHECK(*colonists.squads[0].defend_point == colony_center);
  CHECK(colonists.role == TeamRole::Defender);
  CHECK(colonists.objectives == std::vector<Cell>{colony_center});
  // The allies defend too (not hostile to the defending colony); the raid
  // attacks the colony centre.
  CHECK(instance.teams[1].role == TeamRole::Defender);
  CHECK(instance.teams[2].role == TeamRole::Attacker);
  CHECK(instance.teams[2].objectives == std::vector<Cell>{colony_center});
  const Lord& player_lord = lord_with(sim, colonists.squads[0].lords.at(0));
  CHECK_EQ(player_lord.faction, colonists.faction);
  CHECK_EQ(player_lord.job().class_name(), std::string("LordJob_DefendPoint"));
  const Lord& exit_lord = lord_with(sim, instance.teams[1].squads[0].lords.at(0));
  CHECK_EQ(exit_lord.job().class_name(), std::string("LordJob_ExitMapBest"));
  // EdgeWalkIn: one group, one lord.
  CHECK_EQ(instance.teams[2].squads[0].lords.size(), 1u);
  sim.tick();
  for (const PawnInstance& colonist : colonists.squads[0].pawns) {
    const Pawn& pawn = pawn_of(sim, colonist.pawn);
    CHECK(!pawn.drafted);
    CHECK(pawn.ai.hostility_response == HostilityResponseMode::Attack);
    REQUIRE(pawn.ai.mind.duty.has_value());
    CHECK_EQ(duty_name(pawn), std::string("Defend"));
    CHECK(pawn.ai.mind.duty->focus.cell == colony_center);
  }
  CHECK_EQ(duty_name(pawn_of(sim, instance.teams[1].squads[0].pawns[0].pawn)), std::string("ExitMapBest"));
}

TEST_CASE("scenario: points squads become Combat groups within their points times the threat scale") {
  const ScenarioSpec spec = spec_of(R"({
    "format": "rwsim-scenario-1", "name": "points", "map": {"generator": "open", "size": 60},
    "teams": [
      {"faction": "PlayerColony", "side": "west", "squads": [
        {"pawns": [{"kind": "Colonist", "weapon": "MeleeWeapon_LongSword", "weapon_stuff": "Plasteel"}],
         "lord": "none", "drafted": true}]},
      {"faction": "Pirate", "side": "edge", "squads": [{"points": 300, "lord": "assault_colony"}]},
      {"faction": "TribeRough", "side": "east", "squads": [{"points": 250, "lord": "defend_point"}]}],
    "raid": {"groups": "one"},
    "options": {"threat_scale": 2}})");
  std::set<std::string> raid_kinds;
  for (std::uint64_t seed = 1; seed <= 5; ++seed) {
    BuiltScenario built = build(spec, seed);
    game::Simulation& sim = *built.sim;
    const ScenarioInstance& instance = built.instance;
    // The weapon override with its stuff replaced the generated primary.
    const Pawn& colonist = pawn_of(sim, instance.teams[0].squads[0].pawns[0].pawn);
    REQUIRE(primary(colonist) != nullptr);
    CHECK_EQ(primary(colonist)->def->def_name, std::string("MeleeWeapon_LongSword"));
    CHECK_EQ(primary(colonist)->stuff->def_name, std::string("Plasteel"));
    for (std::size_t t = 1; t < 3; ++t) {
      const float budget = (t == 1 ? 300.0f : 250.0f) * 2.0f;
      const SquadInstance& squad = instance.teams[t].squads[0];
      REQUIRE(!squad.pawns.empty());
      float spent = 0.0f;
      for (const PawnInstance& member : squad.pawns) {
        const Pawn& pawn = pawn_of(sim, member.pawn);
        CHECK_EQ(pawn.faction, instance.teams[t].faction);
        CHECK(pawn.spawned);
        CHECK_EQ(member.vip_value, 0.0f);
        spent += pawn.kind_def->combat_power * (pawn.xenotype != nullptr ? pawn.xenotype->combat_power_factor : 1.0f);
        if (t == 1) raid_kinds.insert(pawn.kind_def->def_name);
      }
      CHECK(spent <= budget);
    }
    // The tribe's defend_point squad stands on the east side and defends its
    // centre.
    CHECK(instance.teams[2].squads[0].defend_point == instance.teams[2].squads[0].center);
  }
  CHECK(raid_kinds.size() >= 2u);
}

TEST_CASE("scenario: dementia's WanderConfused reaches a drafted colonist through the game listener") {
  BuiltScenario built = build(spec_of(kColonistDuel), 2);
  game::Simulation& sim = *built.sim;
  World& world = sim.world();
  Pawn& colonist = pawn_of(sim, built.instance.teams[0].squads[0].pawns[0].pawn);
  REQUIRE(colonist.drafted);
  // Hediff.TickInterval: a Dementia stage's mentalStateGivers fire
  // TryStartMentalState, which the game listener forwards to ai.
  const HediffDef& dementia = world.pack().get<HediffDef>("Dementia");
  REQUIRE(!dementia.stages.empty());
  REQUIRE(!dementia.stages.front().mental_state_givers.empty());
  const MentalStateDef& confused = *dementia.stages.front().mental_state_givers.front().mental_state;
  CHECK_EQ(confused.def_name, std::string("WanderConfused"));
  world.listener->hediff_mental_state(world, colonist, confused);
  CHECK(colonist.mental_state_def() == &confused);
  CHECK(!colonist.drafted);
  for (int i = 0; i < 400; ++i) {
    sim.tick();
    if (colonist.dead() || colonist.downed()) break;
    REQUIRE(colonist.mental_state_def() == &confused);
    const std::string job = job_name(colonist);
    CHECK(job == "GotoWander" || job == "Wait_Wander" || job == "Wait_MaintainPosture");
  }
}

TEST_CASE("scenario: settings follow the options and the build refuses what it does not support") {
  const ScenarioSpec duel = library_spec("duel_pistols");
  ScenarioSpec slow = duel;
  slow.options.update_rate_ticks = 4;
  slow.options.difficulty = "Hard";
  const game::SimulationSettings settings = settings_for(slow);
  CHECK_EQ(settings.update_rate_ticks, 4);
  CHECK_EQ(settings.difficulty, std::string("Hard"));
  CHECK(settings.think_tree_inserts.empty());

  // A Simulation is built once.
  BuiltScenario built = build(duel, 1);
  CHECK_THROWS_AS(build_scenario(*built.sim, duel, data_dir()), std::logic_error);
  // A map file's stage cell is checked against its map (30 by 24).
  ScenarioSpec staged = map_file_raid("maps/sample_base.json", 0);
  staged.teams[1].squads[0].lord = SquadLord::StageThenAttack;
  staged.teams[1].squads[0].stage_cell = Cell(40, 10);
  CHECK_THROWS_AS(build(staged, 1), std::invalid_argument);
  staged.teams[1].squads[0].stage_cell = Cell(25, 10);
  CHECK(build(staged, 1).sim->started());
  // A raid of a faction friendly to the player would assist the colony
  // (LordJob_AssistColony, deferred).
  ScenarioSpec friendly = map_file_raid("maps/sample_base.json", 0);
  friendly.teams[1].faction = "OutlanderCivil";
  for (PawnSpec& pawn : friendly.teams[1].squads[0].pawns) pawn.kind = "Town_Guard";
  CHECK_THROWS_AS(build(friendly, 1), std::invalid_argument);
  // One player faction per scenario.
  ScenarioSpec two_players = spec_of(kColonistDuel);
  two_players.teams[1].faction = "PlayerTribe";
  two_players.teams[1].squads[0].lord = SquadLord::None;
  CHECK_THROWS_AS(build(two_players, 1), std::invalid_argument);
}

TEST_CASE("scenario: a fight without a player team still has the player's faction, and its raids assault") {
  // duel_pistols: Pirate against CannibalPirate. The game always has
  // Faction.OfPlayer; both pirate factions are permanent enemies of it, so
  // RaidStrategyWorker_ImmediateAttack makes each squad a LordJob_AssaultColony
  // (not the friendly branch's LordJob_AssistColony).
  BuiltScenario built = build(library_spec("duel_pistols"), 1);
  World& world = built.sim->world();
  REQUIRE(world.factions().size() == 3u);
  const Faction* player = world.player_faction();
  REQUIRE(player != nullptr);
  CHECK_EQ(player->def->def_name, std::string(kPlayerFactionDef));
  // Made after the teams' factions, so theirs keep the ids they had.
  CHECK_EQ(&world.factions().back(), player);
  for (const TeamInstance& team : built.instance.teams) {
    CHECK(hostile_to(world.find_faction(team.faction), player));
    CHECK(team.seat == TeamSeat::Raider);
    CHECK(team.role == TeamRole::Skirmisher);
    const Lord& lord = lord_with(*built.sim, team.squads[0].lords.at(0));
    CHECK_EQ(std::string(lord.job().class_name()), std::string("LordJob_AssaultColony"));
  }
  CHECK(hostile_to(world.find_faction(built.instance.teams[0].faction),
                   world.find_faction(built.instance.teams[1].faction)));
}

TEST_CASE("scenario: a fight's lords take consecutive ids from a first id drawn for the fight") {
  // The n-th lord no longer has the same id, and with it the same panic
  // flight fraction (Trigger_FractionPawnsLost, RandomInRangeSeeded(loadID)),
  // in every fight; the same seed draws the same ids.
  const ScenarioSpec spec = library_spec("squad_4v4_rooms");
  const auto ids = [&](std::uint64_t seed) {
    BuiltScenario built = build(spec, seed);
    std::vector<LordId> out;
    for (const TeamInstance& team : built.instance.teams) {
      for (const SquadInstance& squad : team.squads) out.insert(out.end(), squad.lords.begin(), squad.lords.end());
    }
    return out;
  };
  const std::vector<LordId> first = ids(1);
  REQUIRE(first.size() == 4u);
  for (std::size_t i = 1; i < first.size(); ++i) CHECK_EQ(first[i], first[0] + static_cast<LordId>(i));
  CHECK(ids(1) == first);
  std::set<LordId> starts;
  for (std::uint64_t seed = 1; seed <= 8; ++seed) starts.insert(ids(seed).front());
  CHECK_EQ(starts.size(), 8u);
}

TEST_CASE("scenario: teams of one FactionDef share its faction") {
  const ScenarioSpec spec = spec_of(R"({
    "format": "rwsim-scenario-1", "name": "shared", "map": {"generator": "open", "size": 40},
    "teams": [
      {"faction": "PlayerColony", "side": "west", "squads": [{"pawns": [{"kind": "Colonist"}], "lord": "none"}]},
      {"faction": "Pirate", "side": "east", "squads": [{"pawns": [{"kind": "Pirate"}], "lord": "assault_colony"}]},
      {"faction": "Pirate", "side": "east", "squads": [{"pawns": [{"kind": "Pirate"}], "lord": "defend_point"}]}]})");
  BuiltScenario built = build(spec, 1);
  CHECK_EQ(built.instance.teams[1].faction, built.instance.teams[2].faction);
  CHECK_EQ(built.sim->world().factions().size(), 2u);
}

TEST_CASE("scenario: a caller's before_lords sees the pawns placed and no lord yet, the same fight either way") {
  const ScenarioSpec spec = library_spec("squad_4v4_full_suite");
  int calls = 0;
  BuiltScenario built = make_simulation(
      vanilla_pack(), spec, 1, data_dir(), {}, [&](game::Simulation& sim, const ScenarioInstance& instance) {
        ++calls;
        CHECK(sim.started());
        CHECK(sim.ai().lords.empty());
        for (const SquadInstance& squad : instance.teams[0].squads) {
          for (const PawnInstance& pawn : squad.pawns) {
            const Thing* thing = sim.world().find(pawn.pawn);
            REQUIRE(thing != nullptr);
            CHECK_EQ(thing->position, pawn.start.cell);
            CHECK(!as_pawn(*thing)->ai.cur_job.has_value());
          }
        }
      });
  CHECK_EQ(calls, 1);
  BuiltScenario plain = build(spec, 1);
  CHECK_EQ(built.instance.teams[0].squads[0].lords, plain.instance.teams[0].squads[0].lords);
  CHECK_EQ(job_name(*as_pawn(*built.sim->world().find(built.instance.teams[0].squads[0].pawns[0].pawn))),
           job_name(*as_pawn(*plain.sim->world().find(plain.instance.teams[0].squads[0].pawns[0].pawn))));
}
