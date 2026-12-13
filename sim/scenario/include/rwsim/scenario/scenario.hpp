#pragma once

// A scenario turned into a running Simulation: the factions and their
// relations, the map, the pawns (listed kinds and Combat groups from points),
// their placement and arrival, Simulation::start, then the lords, the drafts
// and the colonists' hostility responses. ScenarioInstance records what the
// env and tools need from the fight's setup.

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "rwsim/ai/ai_state.hpp"
#include "rwsim/ai/think_tree.hpp"
#include "rwsim/core/types.hpp"
#include "rwsim/game/simulation.hpp"
#include "rwsim/scenario/arena.hpp"
#include "rwsim/scenario/placement.hpp"
#include "rwsim/scenario/scenario_spec.hpp"
#include "rwsim/scenario/wealth.hpp"
#include "rwsim/world/ids.hpp"

namespace rwsim {

class DataPack;

namespace scenario {

// The part a team plays, which decides who owns the clock: with a defending
// team (defending_team), the teams not hostile to it defend and the others
// attack; without one every team skirmishes.
enum class TeamRole : std::uint8_t { Attacker, Defender, Skirmisher };

// The seat's rules: a player faction's pawns are colonists (drafted, under
// orders), a faction friendly to the player an ally, a hostile one raiders.
enum class TeamSeat : std::uint8_t { Raider, Ally, Colonist };

struct PawnInstance {
  ThingId pawn = kNoThing;
  // The pawn's PawnKindDef.
  std::string kind;
  // The spec's VIP value (0 for a pawn generated from points).
  float vip_value = 0.0f;
  // The lord that took the pawn, kNoLord for none.
  LordId lord = kNoLord;
  // The cell and rotation the pawn spawned with.
  PawnStart start;
};

struct SquadInstance {
  // "vanilla", "policy" or "bot:<name>", from the spec.
  std::string control;
  SquadLord lord = SquadLord::None;
  bool drafted = false;
  HostilityResponseMode hostility_response = HostilityResponseMode::Flee;
  // The lords holding the squad's pawns, in creation order. A raid's lords
  // follow its arrival groups, so a raid squad can span several lords and
  // share them with the raid's other squads.
  std::vector<LordId> lords;
  // LordJob_DefendPoint's point for a defend_point squad.
  std::optional<Cell> defend_point;
  // The start cell of the squad's pawns nearest to the mean of their starts
  // (the first on a tie).
  Cell center = Cell::invalid();
  // In the spec's order; a points squad in generation order.
  std::vector<PawnInstance> pawns;
};

struct TeamInstance {
  // The team's FactionDef and the Faction made for it (teams of one
  // FactionDef share one Faction).
  std::string faction_def;
  FactionId faction = kNoFaction;
  TeamSide side = TeamSide::West;
  TeamRole role = TeamRole::Skirmisher;
  TeamSeat seat = TeamSeat::Raider;
  std::vector<SquadInstance> squads;
  // The cells the team fights toward or for: an attacker's is the colony
  // centre (when the map has one); a defender's are its squads' defend
  // points (a defend_point squad's lord point, else the colony centre, else
  // the squad's centre); a skirmisher's are the points of its defend_point
  // squads. In squad order, each once.
  std::vector<Cell> objectives;
};

struct ScenarioInstance {
  std::string name;
  // The Simulation's seed (the caller's, not options.seed).
  std::uint64_t seed = 0;
  // The tick the fight starts at (0) and its length from the spec.
  int start_tick = 0;
  int timeout_ticks = 0;
  // The map: size, zones, colony centre, features and tagged things.
  ArenaLayout layout;
  std::vector<TeamInstance> teams;
  // The raid's arrival when the spec has a raid.
  std::optional<RaidArrival> raid;
  // RimWorld 1.7 wealth-driven threat points when any squad sets points_from_wealth.
  std::optional<ThreatPointsBreakdown> threat_points;

  // The team index of a pawn, -1 for none.
  int team_of(ThingId pawn) const;
  const PawnInstance* pawn(ThingId pawn) const;
  // Every pawn in team, squad and pawn order.
  std::vector<ThingId> pawns() const;
  // The map's things tagged "high_value" (generators, batteries, workbenches).
  std::vector<ThingId> high_value_things() const;
};

// The Simulation settings the spec's options give: the update rate and the
// difficulty.
game::SimulationSettings settings_for(const ScenarioSpec& spec);

// Builds the scenario on a fresh Simulation (no map, no factions, not
// started), in this order:
//   1. one Faction per distinct FactionDef in team order, then the player's
//      (kPlayerFactionDef) when no team is a player faction, with a relation
//      for every pair: Ally (goodwill 100) when both are on the player's side
//      (the player faction and the factions friendly to it, which are neither
//      naturalEnemy nor FactionDef.PermanentlyHostileTo the player's def),
//      otherwise Hostile (goodwill -100);
//   2. the map (generate_arena with the kArena stream), owned by the
//      defending and attacking teams' factions (ArenaOwners);
//   3. the pawns, team by team and squad by squad: generate_pawn for each
//      listed pawn (kPawnGen, entity the pawn's index among the listed pawns
//      of the scenario) with PawnGroupKindWorker_Normal's request
//      (group_member_request: the squad's raid strategy for assault_colony
//      and stage_then_attack squads, none otherwise) and the pawn's forced
//      xenotype and genes (force_genes), then its overrides (apply_loadout:
//      the psylink and psycasts, the apparel, the drugs, the weapon); or
//      generate_pawn_group (kPawnGroup, entity the squad's index among the
//      scenario's squads) with the Combat group kind and the squad's points
//      times options.threat_scale, drawn again from the same stream while the
//      group comes out empty (the game's raid incident then fails and the
//      storyteller fires another), up to 100 times; then the squad's
//      hostility response on each pawn, and for a player faction's squad its
//      gear as a saved colony holds it (load_colony_gear);
//   4. place_teams (kSidePlacement) and Simulation::spawn of every team not
//      on the edge, in team, squad and pawn order;
//   5. arrive_raid (kRaidArrival) and the raid spawned group by group with
//      the arrival's rotation (the raid's entry must reach the colony, which
//      stands by now);
//   6. Simulation::start (Map.FinalizeInit and the first MapUpdate);
//   7. the lords (lords.hpp), their ids from a first id drawn on kLordIds,
//      team by team (kRaidSeed): the raid team's
//      through MakeLords over its arrival groups, then for each squad of the
//      other teams its own: a one-group MakeLords for assault_colony and
//      stage_then_attack (IncidentParms.canTimeoutOrFlee keeps its default,
//      true), LordJob_DefendPoint at the squad's defend point (the colony
//      centre for a squad on the defender side when the map has one, else the
//      squad's centre), LordJob_ExitMapBest;
//   8. the drafted squads drafted (set_drafted, which sets fire at will).
// Throws std::invalid_argument for a stage cell off a map file's map, an
// assault_colony squad or raid of a faction not hostile to the player
// (LordJob_AssistColony is deferred), and whatever the steps throw;
// std::logic_error for a Simulation that is not fresh.
//
// before_lords, when given, runs between steps 6 and 7 with the instance's
// pawns made and placed: a controller fills what its think tree insert reads
// (the env's control table), so the insert holds its pawns from the first
// job the lords give them.
using BeforeLords = std::function<void(game::Simulation&, const ScenarioInstance&)>;
ScenarioInstance build_scenario(game::Simulation& sim, const ScenarioSpec& spec, const std::filesystem::path& data_dir,
                                const BeforeLords& before_lords = {});

// A Simulation built for the spec with the caller's seed (options.seed is only
// the default the env and tools use when the caller gives none), with
// settings_for(spec) and the given think tree inserts (the env's external
// control), and the instance build_scenario returned (with before_lords).
struct BuiltScenario {
  std::unique_ptr<game::Simulation> sim;
  ScenarioInstance instance;
};
BuiltScenario make_simulation(std::shared_ptr<const DataPack> pack, const ScenarioSpec& spec, std::uint64_t seed,
                              const std::filesystem::path& data_dir, std::vector<ThinkTreeInsert> think_tree_inserts = {},
                              const BeforeLords& before_lords = {});

}  // namespace scenario
}  // namespace rwsim
