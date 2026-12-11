#pragma once

// The robustness soak: fights built by make_simulation and run under vanilla
// control to their end, for the soak runner (sim/tools/apps/rwsim_soak.cpp)
// and the soak test check.sh runs. The fights are the library scenarios of
// data/scenarios and a raid around each rwsim-map-1 fixture under each
// dihedral transform (docs/soak.md).
//
// The end of a soak fight is the soak's own stop rule, not the env's episode
// outcome: the fight stops at the scenario's timeout_ticks, or earlier once no
// two teams whose factions are hostile both still have a pawn standing
// (spawned, alive and not downed; a pawn that left the map no longer stands).

#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "rwsim/game/simulation.hpp"
#include "rwsim/scenario/scenario.hpp"
#include "rwsim/scenario/scenario_spec.hpp"
#include "rwsim/world/listener.hpp"

namespace rwsim {

class DataPack;

namespace scenario {

// The rwsim-map-1 fixtures, relative to the data directory.
inline constexpr std::string_view kMapFixtures[] = {"maps/sample_base.json", "maps/samples/imported_prefab_base.json"};

// A raid on a map file (relative to the data directory) under a dihedral
// transform: two drafted colonists on the map's defender cells against three
// pirates walking in from its attacker edges in the game's random groups.
ScenarioSpec map_file_raid(const DataPack& pack, std::string_view map_file, int transform);

// A team is standing while one of its pawns is spawned, alive and not downed.
bool team_standing(const game::Simulation& sim, const TeamInstance& team);

// The soak stop rule: no two teams whose factions are hostile both stand.
bool fight_decided(const game::Simulation& sim, const ScenarioInstance& instance);

struct FightResult {
  // The ticks run.
  int ticks = 0;
  // Whether the fight reached its timeout_ticks undecided.
  bool timed_out = false;
  // The teams standing at the end, by index.
  std::vector<int> standing;
};

// Ticks the fight until fight_decided or timeout_ticks ticks have run,
// checking the state (check_state) every kStateCheckInterval ticks and at the
// end; after_tick, when given, runs after each tick (the runner's trace).
inline constexpr int kStateCheckInterval = 250;
FightResult run_to_end(game::Simulation& sim, const ScenarioInstance& instance,
                       const std::function<void(const game::Simulation&)>& after_tick = {});

// One check per tick detects sustained replacement of a pending request
// for the same destination without the pawn advancing.
class PathRequestCheck {
 public:
  void after_tick(const game::Simulation& sim);

 private:
  struct Wait {
    Cell position;
    Cell destination;
    Cell next_cell;
    float cost_left = 0.0f;
    int ticks = 0;
  };
  std::map<ThingId, Wait> waits_;
};

// What a fight's pawns used, by def name: each ability activation
// (Ability.Activate once it holds), each utility pack charge spent
// (CompApparelVerbOwner_Charged.UsedOnce, the last charge of a
// destroyOnEmpty pack included), each combat drug dose a standing pawn took
// out of its inventory and hands.
struct UseCounts {
  std::map<std::string, int> casts;
  std::map<std::string, int> packs;
  std::map<std::string, int> drugs;
};

// Counts a fight's uses: install it as the Simulation's tap (the ability
// activations) and call after_tick after every tick (the pack charges and
// the drugs, read from the fight's pawns and their gear).
class UseCounter : public WorldListener {
 public:
  UseCounter(const game::Simulation& sim, const ScenarioInstance& instance);
  void after_tick(const game::Simulation& sim);
  const UseCounts& counts() const { return counts_; }

  void ability_activated(World& world, Pawn& caster, const AbilityDef& ability, const LocalTarget& target,
                         const LocalTarget& destination) override;

 private:
  void read_drugs(const game::Simulation& sim);

  std::vector<ThingId> pawns_;
  // The worn packs with charges, by thing id, and their charges last seen.
  std::vector<std::pair<ThingId, int>> packs_;
  // Per pawn, the doses of each drug it held last tick.
  std::vector<std::map<std::string, int>> doses_;
  UseCounts counts_;
};

// The mood census: how often a fight's moods sit below the pawns' mental
// break thresholds, which the sim's mood need reaches (ai/needs.hpp) but no
// rule of a fight acts on (mental breaks are out of scope). At each pawn's
// 150-tick hash interval, where the game's
// MentalBreaker.MentalBreakerTickInterval tests a pawn that can break
// (CanDoRandomMentalBreaks, spawned, alive and in no mental state) against
// its mood before the need interval moves it, the census counts the check,
// the thresholds the mood is below (BreakThresholdMinor, Major and Extreme:
// the MentalBreakThreshold stat, 4/7 of it and 1/7 of it), the
// ticksBelowMinor, Major and Extreme that check adds 150 to or resets, and
// the chance TestMoodMentalBreak would give a mood break there
// (Rand.MTBEventOccurs over 4, 0.8 or 0.5 days once more than 2000 ticks
// lie below the threshold). The checks read the fight at update rate 1.
struct MoodTally {
  // The pawns with a mood need at the start, and the checks.
  int pawns = 0;
  std::int64_t checks = 0;
  // Per threshold, minor, major and extreme: the checks below it and those
  // past 2000 ticks below it, and the pawns with at least one of each.
  std::int64_t below[3] = {};
  std::int64_t past[3] = {};
  int pawns_below[3] = {};
  int pawns_past[3] = {};
  // The sum of the checks' break chances: the mood breaks the game's
  // MentalBreaker would draw on average.
  double expected_breaks = 0.0;
};

class MoodCensus {
 public:
  MoodCensus(const game::Simulation& sim, const ScenarioInstance& instance);
  // Call after every tick.
  void after_tick(const game::Simulation& sim);
  const MoodTally& tally() const { return tally_; }

 private:
  struct Tracked {
    ThingId id;
    float thresholds[3] = {};
    // The level after the last tick: the mood the breaker reads this tick.
    float level = 0.5f;
    int ticks_below[3] = {};
    bool was_below[3] = {};
    bool was_past[3] = {};
  };
  void check(Tracked& tracked);
  std::vector<Tracked> pawns_;
  MoodTally tally_;
};

// Throws std::logic_error naming the thing when the state breaks an
// invariant a fight relies on: a destroyed thing or a dead pawn still
// spawned, a spawned thing out of bounds or missing from the thing list of a
// cell it occupies, or a NaN or infinite float the fight reads (hediff
// severities, stagger, shield energy, path costs, fuel, a projectile's flight,
// a fire's size).
void check_state(const game::Simulation& sim);

}  // namespace scenario
}  // namespace rwsim
