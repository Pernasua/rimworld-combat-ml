#pragma once

// The simulator speed bench (the playbook's sim_bench; app rwsim_bench):
// single-thread throughput of whole fights, each fight's build and run timed
// with std::chrono::steady_clock. Three ways to run a fight:
//
//   sim     pure simulation: scenario's make_simulation, then Simulation::tick
//           under the vanilla AI until the soak's stop rule
//           (scenario/soak.hpp fight_decided) or the scenario's timeout;
//   env     Env::step with the case's controls (scripted bots on both sides,
//           or vanilla), one step call running the episode to its outcome;
//   policy  Env::step decision by decision, the policy team answered by a
//           seeded uniform pick of a legal kind, then of a legal argument
//           (env's sample_legal_action, Use ability included), one
//           observation built per decision, the rollout truncated after
//           truncate_after_ticks.
//
// A case runs `warmup` repetitions that are not measured, then `repeats`
// repetitions of the same seeds (1 to episodes). The work is deterministic:
// every repetition runs the same ticks, steps and decisions (run_bench_case
// throws std::logic_error when one differs), so the spread between
// repetitions is the machine's. Ticks per second count the run time only;
// episodes per second count the build (Env construction and reset, or
// make_simulation) and the run. Env and policy cases run with the Env's
// observation cache (EnvConfig::observation_cache) unless a case turns it
// off, which plays the same fights: the before and after of the cache.

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace rwsim {
class DataPack;
}

namespace rwsim::tools {

enum class BenchMode : std::uint8_t { Sim, Env, Policy };
std::string_view bench_mode_name(BenchMode mode);
// Throws std::invalid_argument for a name other than sim, env and policy.
BenchMode parse_bench_mode(std::string_view name);

struct BenchCase {
  // The fight's label ("1v1", "5v5", "killbox", "full_suite", "raids" for
  // the realistic raids, "ce" for the Combat Extended library) and its
  // scenario, a file stem under
  // <data>/scenarios, which runs on the pack set it names.
  std::string fight;
  std::string scenario;
  BenchMode mode = BenchMode::Sim;
  // Per team, env and policy modes: "vanilla", "bot:<name>", and in policy
  // mode one "policy" team.
  std::vector<std::string> controls;
  // Fights per repetition, seeds 1 to episodes.
  int episodes = 1;
  // Policy mode: the rollout's truncate_after_ticks (0 runs to the outcome).
  int truncate_after_ticks = 0;
  // Env and policy modes: EnvConfig::observation_cache.
  bool observation_cache = true;
  std::string observation_schema{};
};

// One repetition: what ran and how long it took.
struct BenchSample {
  int episodes = 0;
  std::int64_t ticks = 0;
  // Policy mode: Env::step calls and policy decisions answered.
  std::int64_t steps = 0;
  std::int64_t decisions = 0;
  double build_seconds = 0.0;
  double run_seconds = 0.0;
};

// The median, minimum and maximum over the repetitions.
struct BenchSpread {
  double median = 0.0;
  double min = 0.0;
  double max = 0.0;
};

struct BenchResult {
  BenchCase bench;
  int warmup = 0;
  std::vector<BenchSample> samples;

  BenchSpread ticks_per_second() const;
  BenchSpread episodes_per_second() const;
  // Policy mode only (zero otherwise).
  BenchSpread steps_per_second() const;
};

// The fights the playbook names, each in the three modes: a 1v1 duel
// (duel_pistols), a 5v5 rifle fight on an open 60 by 60 map
// (bench_5v5_open), the killbox raid (raid_killbox_8v5); scripted bots on
// both sides in env mode, the vanilla AI in sim mode. An env case with the
// vanilla AI on both sides follows each fight's sim case, so the env's own
// cost shows beside the pure simulation. The full suite (the full-suite
// squad fight squad_4v4_full_suite and raid raid_killbox_full_suite, with
// psycasts, genes, packs and drugs) runs the vanilla AI in env mode and
// against the policy, since the scripted bots use none of it; so do the
// realistic raids (raid_walls_outlanders, raid_killbox_tribals and
// raid_bunker_imperials, the policy on the colonists) and the Combat
// Extended library.
std::vector<BenchCase> default_bench_cases();

// The case's scenario file, <data_dir>/scenarios/<scenario>.json.
std::filesystem::path bench_scenario_path(const std::filesystem::path& data_dir, const BenchCase& bench);

// Runs the case on the pack, which must be the pack set its scenario names.
// Throws std::invalid_argument for a case that cannot run (no repetitions, a
// policy case without exactly one policy team, a sim case with controls).
BenchResult run_bench_case(std::shared_ptr<const DataPack> pack, const std::filesystem::path& data_dir,
                           const BenchCase& bench, int warmup, int repeats);

// A Markdown table, one row per case: the fight, mode, controls, episodes and
// ticks per repetition, the median ticks/s with the spread (maximum minus
// minimum over the median), the median episodes/s, and the policy's steps/s.
// A case without the observation cache says so in its controls.
std::string bench_table(const std::vector<BenchResult>& results);

}  // namespace rwsim::tools
