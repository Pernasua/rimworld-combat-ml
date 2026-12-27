// The robustness soak runner (docs/soak.md): builds each library scenario and
// a raid around each rwsim-map-1 fixture under each dihedral transform, runs
// every fight of a seed range to its end, reports every exception a fight
// throws with its scenario, seed and tick, and prints per-scenario summaries:
// fights, throws by cause, outcomes, mean length, ticks per second, and what
// the fights used.
//
// Under the vanilla AI (--control vanilla, the default) each fight is built
// by make_simulation and run to the soak's stop rule (scenario/soak.hpp); its
// summary gives what the pawns used (UseCounter: ability activations, pack
// charges and combat drug doses, each per fight and the share of fights with
// one) and its mood census (MoodCensus: the share of the mental break checks
// whose mood sits below each break threshold, the pawns that do, and the mood
// breaks the game would draw on average; the sim draws none). Under the
// policy (--control policy) each fight runs through the Env with every squad
// under the seeded random legal policy to its episode outcome
// (tools/policy_soak.hpp); its summary adds the invalid masks by cause, the
// fights played twice whose state hashes differed, the actions the policy
// drew per kind, per Attack verb slot and target, and per Use ability
// usable, and the commands that raised the game's NullReferenceException,
// which the Env logs and goes on from (each also printed as COMMAND ERROR).
//
// Usage: rwsim_soak [--seeds N] [--first-seed S] [--only NAME[,NAME...]]
//                   [--transforms T[,T...]] [--control vanilla|policy]
//                   [--repeat-every N] [--schema base|v4|power|space|mount|gear|dlc] [--data DIR]
//                   [--pack FILE] [--scenario-dir DIR] [--check-path-requests]
//                   [--verbose] [--trace N]
// NAME is a scenario file stem (duel_pistols or ce_duel_cover, for example)
// or a fixture (sample_base, imported_prefab_base). A
// fixture runs under every listed transform.
// --scenario-dir runs the supplied scenario JSON files in place of the library
// and fixtures; --only matches their file stems.
// --repeat-every N plays every Nth policy fight of a scenario (the first of
// its seeds, then every Nth) a second time and compares the state hash after
// each step (default 10; 0 plays each once).
// --schema v4 has the policy's fights observed in their ruleset's opt-in
// schema (v4, or v4_ce under Combat Extended), whose usables add the healing
// and drafted orders and the weapon orders (default base: v2 or v3_ce).
// --schema power also includes the structure fields for power sabotage.
// --pack is the vanilla pack (default <data>/packs/vanilla.json); each
// scenario runs on the pack set it names, its mod packs read from that
// pack's folder, each set loaded once.
// --check-path-requests detects a pawn repeatedly replacing a request before
// the path finder can finish it, in both modes.
// --verbose prints each fight's outcome; --trace N prints every pawn's cell,
// health state, job and lord toil every N ticks (vanilla control).
// Exits 1 when any fight threw or, under the policy, met an invalid mask.

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "rwsim/ai/lord.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/job_defs.hpp"
#include "rwsim/data/pack_set.hpp"
#include "rwsim/scenario/scenario.hpp"
#include "rwsim/scenario/scenario_spec.hpp"
#include "rwsim/scenario/selection.hpp"
#include "rwsim/scenario/soak.hpp"
#include "rwsim/tools/policy_soak.hpp"

using namespace rwsim;
using namespace rwsim::scenario;

namespace {

enum class Control { Vanilla, Policy };

struct Options {
  int seeds = 100;
  std::uint64_t first_seed = 1;
  std::vector<std::string> only;
  std::vector<int> transforms = {0, 1, 2, 3, 4, 5, 6, 7};
  Control control = Control::Vanilla;
  int repeat_every = 10;
  tools::PolicySchema schema = tools::PolicySchema::Base;
  std::filesystem::path data_dir = std::filesystem::path(RWSIM_SOURCE_DIR) / "data";
  std::filesystem::path pack;
  std::filesystem::path scenario_dir;
  bool check_path_requests = false;
  bool verbose = false;
  int trace = 0;
};

// One line of the summary: a library scenario, or a fixture under one
// transform, and the pack set it runs on.
struct Fight {
  std::string label;
  std::shared_ptr<const DataPack> pack;
  ScenarioSpec spec;
};

// A use's total over the fights that ran and the fights with one.
struct UseTally {
  int total = 0;
  int fights = 0;
};

struct Summary {
  int fights = 0;
  int throws = 0;
  std::map<std::string, int> causes;
  std::map<std::string, int> outcomes;
  long long ticks = 0;
  double seconds = 0.0;
  // By kind (cast, pack, drug), then def name.
  std::map<std::string, std::map<std::string, UseTally>> uses;
  // The fights' mood censuses, summed.
  MoodTally mood;
  // Under the policy: the fights with an invalid mask and the masks by
  // cause, the fights played twice and those whose hashes differed, the
  // decisions and the actions drawn.
  int invalid_fights = 0;
  std::map<std::string, int> invalid_causes;
  // The commands that raised the game's NullReferenceException, which the
  // Env logged and went on from, by command and cause.
  std::map<std::string, int> command_errors;
  int repeated = 0;
  int differed = 0;
  long long decisions = 0;
  tools::PolicyActionCounts actions;
};

void add_mood(MoodTally& sum, const MoodTally& fight) {
  sum.pawns += fight.pawns;
  sum.checks += fight.checks;
  for (int i = 0; i < 3; ++i) {
    sum.below[i] += fight.below[i];
    sum.past[i] += fight.past[i];
    sum.pawns_below[i] += fight.pawns_below[i];
    sum.pawns_past[i] += fight.pawns_past[i];
  }
  sum.expected_breaks += fight.expected_breaks;
}

void add_uses(Summary& summary, const std::string& kind, const std::map<std::string, int>& counts) {
  for (const auto& [def, count] : counts) {
    UseTally& tally = summary.uses[kind][def];
    tally.total += count;
    if (count > 0) ++tally.fights;
  }
}

std::vector<std::string> split(std::string_view text) {
  std::vector<std::string> out;
  std::size_t start = 0;
  while (start <= text.size()) {
    const std::size_t comma = text.find(',', start);
    const std::size_t end = comma == std::string_view::npos ? text.size() : comma;
    if (end > start) out.emplace_back(text.substr(start, end - start));
    if (comma == std::string_view::npos) break;
    start = comma + 1;
  }
  return out;
}

[[noreturn]] void usage(const std::string& message) {
  std::fprintf(stderr, "rwsim_soak: %s\n", message.c_str());
  std::fprintf(stderr,
               "usage: rwsim_soak [--seeds N] [--first-seed S] [--only NAME[,NAME...]] [--transforms T[,T...]] "
               "[--control vanilla|policy] [--repeat-every N] [--schema base|v4|power|space|mount|gear|dlc] "
               "[--data DIR] [--pack FILE] "
               "[--scenario-dir DIR] [--check-path-requests] [--verbose] [--trace N]\n");
  std::exit(2);
}

Options parse(int argc, char** argv) {
  Options options;
  for (int i = 1; i < argc; ++i) {
    const std::string_view arg = argv[i];
    const auto value = [&]() -> std::string_view {
      if (i + 1 >= argc) usage("missing value");
      return argv[++i];
    };
    if (arg == "--seeds") {
      options.seeds = std::stoi(std::string(value()));
    } else if (arg == "--first-seed") {
      options.first_seed = std::stoull(std::string(value()));
    } else if (arg == "--only") {
      options.only = split(value());
      if (options.only.empty()) usage("--only needs a scenario name");
    } else if (arg == "--transforms") {
      options.transforms.clear();
      for (const std::string& t : split(value())) options.transforms.push_back(std::stoi(t));
    } else if (arg == "--control") {
      const std::string_view control = value();
      if (control == "vanilla") {
        options.control = Control::Vanilla;
      } else if (control == "policy") {
        options.control = Control::Policy;
      } else {
        usage("--control takes vanilla or policy");
      }
    } else if (arg == "--repeat-every") {
      options.repeat_every = std::stoi(std::string(value()));
    } else if (arg == "--schema") {
      const std::string_view schema = value();
      if (schema == "base") {
        options.schema = tools::PolicySchema::Base;
      } else if (schema == "v4") {
        options.schema = tools::PolicySchema::OptIn;
      } else if (schema == "power") {
        options.schema = tools::PolicySchema::Power;
      } else if (schema == "space") {
        options.schema = tools::PolicySchema::Space;
      } else if (schema == "mount") {
        options.schema = tools::PolicySchema::Mount;
      } else if (schema == "gear") {
        options.schema = tools::PolicySchema::Gear;
      } else if (schema == "dlc") {
        options.schema = tools::PolicySchema::Dlc;
      } else {
        usage("--schema takes base, v4, power, space, mount, gear or dlc");
      }
    } else if (arg == "--data") {
      options.data_dir = value();
    } else if (arg == "--pack") {
      options.pack = value();
    } else if (arg == "--scenario-dir") {
      options.scenario_dir = value();
    } else if (arg == "--check-path-requests") {
      options.check_path_requests = true;
    } else if (arg == "--verbose") {
      options.verbose = true;
    } else if (arg == "--trace") {
      options.trace = std::stoi(std::string(value()));
    } else {
      usage("unknown argument");
    }
  }
  if (options.seeds < 1) usage("--seeds must be at least 1");
  if (options.repeat_every < 0) usage("--repeat-every must be at least 0");
  if (options.trace > 0 && options.control == Control::Policy) usage("--trace needs --control vanilla");
  if (options.schema != tools::PolicySchema::Base && options.control != Control::Policy) {
    usage("--schema needs --control policy");
  }
  if (options.pack.empty()) options.pack = options.data_dir / "packs" / "vanilla.json";
  return options;
}

std::string stem(std::string_view path) { return std::filesystem::path(path).stem().string(); }

std::vector<Fight> fights_for(const Options& options, PackSetCache& packs) {
  std::vector<Fight> fights;
  const auto add_scenario = [&](const std::filesystem::path& path) {
    const std::string name = path.stem().string();
    const std::shared_ptr<const DataPack> pack = packs.get(scenario_file_pack_set(path).mod_packs);
    fights.push_back({name, pack, load_scenario_file(path, *pack)});
  };
  if (!options.scenario_dir.empty() && options.only.empty()) {
    std::vector<std::filesystem::path> paths;
    for (const auto& entry : std::filesystem::directory_iterator(options.scenario_dir)) {
      if (entry.is_regular_file() && entry.path().extension() == ".json") paths.push_back(entry.path());
    }
    std::ranges::sort(paths);
    for (const auto& path : paths) add_scenario(path);
    if (fights.empty()) usage("no matching scenario files in --scenario-dir");
    return fights;
  }
  const bool custom = !options.scenario_dir.empty();
  const auto directory = custom ? options.scenario_dir : options.data_dir / "scenarios";
  auto names = scenario_names(options.only);
  if (!custom && options.only.empty()) {
    for (const auto fixture : kMapFixtures) names.push_back(stem(fixture));
  }
  for (const auto& name : names) {
    const auto fixture = std::ranges::find(kMapFixtures, name, stem);
    if (custom || fixture == std::end(kMapFixtures)) {
      if (!has_scenario_file(directory, name)) usage("unknown scenario: " + name);
      add_scenario(directory / (name + ".json"));
      continue;
    }
    const auto pack = packs.get({});
    for (const int transform : options.transforms) {
      fights.push_back({name + "/t" + std::to_string(transform), pack, map_file_raid(*pack, *fixture, transform)});
    }
  }
  if (fights.empty()) usage("no scenario matches --only");
  return fights;
}

// A cause groups the messages that differ only in numbers (thing ids, cells,
// ticks).
std::string cause_of(std::string_view message) {
  std::string cause;
  bool in_number = false;
  for (const char c : message) {
    if (c >= '0' && c <= '9') {
      if (!in_number) cause += '#';
      in_number = true;
    } else {
      cause += c;
      in_number = false;
    }
  }
  return cause;
}

std::string outcome_of(const ScenarioInstance& instance, const FightResult& result) {
  if (result.timed_out) return "timeout";
  if (result.standing.empty()) return "none standing";
  std::string outcome;
  for (const int team : result.standing) {
    if (!outcome.empty()) outcome += "+";
    const std::string& label = instance.teams[static_cast<std::size_t>(team)].faction_def;
    outcome += label.empty() ? std::string("Manhunter") : label;
  }
  return outcome + " standing";
}

void trace(const game::Simulation& sim, const ScenarioInstance& instance) {
  const World& world = sim.world();
  for (const ThingId id : instance.pawns()) {
    const Pawn& pawn = *as_pawn(*world.find(id));
    const char* state = pawn.dead() ? "dead" : pawn.downed() ? "downed" : !pawn.spawned ? "gone" : "up";
    const Lord* lord = lord_of(sim.ai(), pawn);
    const std::string toil =
        lord != nullptr && lord->cur_lord_toil() != nullptr ? std::string(lord->cur_lord_toil()->class_name()) : "-";
    std::string job = "-";
    if (pawn.ai.cur_job) {
      job = cur_job_cleared(pawn) ? "(cleared)" : pawn.ai.cur_job->def->def_name;
      if (const Thing* target = pawn.ai.cur_job->target_a.thing) job += " " + describe(*target);
    }
    std::printf("  tick %d team %d %s (%d,%d) %s job %s toil %s\n", world.tick(), instance.team_of(id),
                describe(pawn).c_str(), pawn.position.x, pawn.position.z, state, job.c_str(), toil.c_str());
  }
}

using Clock = std::chrono::steady_clock;

void report_throw(Summary& summary, const Fight& fight, std::uint64_t seed, int tick, const char* message) {
  ++summary.throws;
  ++summary.causes[cause_of(message)];
  std::printf("THROW %s seed %llu tick %d: %s\n", fight.label.c_str(), static_cast<unsigned long long>(seed), tick,
              message);
  std::fflush(stdout);
}

void run_vanilla(const Options& options, const Fight& fight, std::uint64_t seed, Summary& summary) {
  std::unique_ptr<game::Simulation> sim;
  const Clock::time_point start = Clock::now();
  try {
    BuiltScenario built = make_simulation(fight.pack, fight.spec, seed, options.data_dir);
    sim = std::move(built.sim);
    const ScenarioInstance& instance = built.instance;
    UseCounter uses(*sim, instance);
    MoodCensus mood(*sim, instance);
    PathRequestCheck path_requests;
    sim->set_tap(&uses);
    const std::function<void(const game::Simulation&)> after_tick = [&](const game::Simulation& ticked) {
      uses.after_tick(ticked);
      mood.after_tick(ticked);
      if (options.check_path_requests) path_requests.after_tick(ticked);
      if (options.trace > 0 && ticked.world().tick() % options.trace == 0) trace(ticked, instance);
    };
    const FightResult result = run_to_end(*sim, instance, after_tick);
    sim->set_tap(nullptr);
    add_uses(summary, "casts", uses.counts().casts);
    add_uses(summary, "packs", uses.counts().packs);
    add_uses(summary, "drugs", uses.counts().drugs);
    add_mood(summary.mood, mood.tally());
    const double seconds = std::chrono::duration<double>(Clock::now() - start).count();
    summary.ticks += result.ticks;
    summary.seconds += seconds;
    const std::string outcome = outcome_of(built.instance, result);
    ++summary.outcomes[outcome];
    if (options.verbose) {
      std::printf("fight %s seed %llu: %s after %d ticks (%.2f s)\n", fight.label.c_str(),
                  static_cast<unsigned long long>(seed), outcome.c_str(), result.ticks, seconds);
      std::fflush(stdout);
    }
  } catch (const std::exception& error) {
    report_throw(summary, fight, seed, sim != nullptr ? sim->world().tick() : -1, error.what());
  }
}

void run_policy(const Options& options, const Fight& fight, std::uint64_t seed, bool repeat, Summary& summary) {
  const env::EnvConfig config = tools::policy_soak_config(fight.spec, options.data_dir, options.schema);
  std::vector<std::string> factions;
  for (const TeamSpec& team : fight.spec.teams) {
    factions.push_back(team.faction.empty() ? std::string("Manhunter") : team.faction);
  }
  tools::PolicyFight result;
  const Clock::time_point start = Clock::now();
  try {
    tools::play_policy_fight(fight.pack, config, seed, repeat, result, options.check_path_requests);
  } catch (const std::exception& error) {
    report_throw(summary, fight, seed, result.ticks, error.what());
    return;
  }
  const double seconds = std::chrono::duration<double>(Clock::now() - start).count();
  summary.ticks += result.ticks;
  summary.seconds += seconds;
  summary.decisions += result.decisions;
  summary.actions.add(result.actions);
  const std::string outcome = tools::policy_outcome_label(result.outcome, factions);
  ++summary.outcomes[outcome];
  if (!result.invalid.empty()) ++summary.invalid_fights;
  for (const std::string& invalid : result.invalid) {
    ++summary.invalid_causes[cause_of(invalid)];
    std::printf("INVALID %s seed %llu: %s\n", fight.label.c_str(), static_cast<unsigned long long>(seed),
                invalid.c_str());
  }
  for (const env::CommandError& error : result.command_errors) {
    ++summary.command_errors[error.command + ": " + cause_of(error.exception)];
    std::printf("COMMAND ERROR %s seed %llu tick %d pawn %d %s: %s\n", fight.label.c_str(),
                static_cast<unsigned long long>(seed), error.tick, error.pawn, error.command.c_str(),
                error.exception.c_str());
  }
  if (repeat) {
    ++summary.repeated;
    tools::PolicyFight again;
    try {
      tools::play_policy_fight(fight.pack, config, seed, true, again, options.check_path_requests);
    } catch (const std::exception& error) {
      report_throw(summary, fight, seed, again.ticks, error.what());
      return;
    }
    if (again.state_digest != result.state_digest || again.outcome != result.outcome) {
      ++summary.differed;
      ++summary.invalid_causes["a state hash that differs when the seed runs twice"];
      std::printf("INVALID %s seed %llu: the state hashes differ when the seed runs twice\n", fight.label.c_str(),
                  static_cast<unsigned long long>(seed));
    }
  }
  if (options.verbose) {
    std::printf("fight %s seed %llu: %s after %d ticks, %lld decisions (%.2f s)\n", fight.label.c_str(),
                static_cast<unsigned long long>(seed), outcome.c_str(), result.ticks,
                static_cast<long long>(result.decisions), seconds);
  }
  std::fflush(stdout);
}

// "name count (share%)" for each entry, the share of the given total.
std::string counted(const std::map<std::string, std::int64_t>& counts, std::int64_t total) {
  std::string line;
  for (const auto& [name, count] : counts) {
    char text[200];
    std::snprintf(text, sizeof text, "%s%s %lld (%.1f%%)", line.empty() ? "" : ", ", name.c_str(),
                  static_cast<long long>(count), total > 0 ? 100.0 * static_cast<double>(count) / total : 0.0);
    line += text;
  }
  return line.empty() ? "none" : line;
}

std::int64_t sum(const std::map<std::string, std::int64_t>& counts) {
  std::int64_t total = 0;
  for (const auto& [name, count] : counts) total += count;
  return total;
}

void print_summary(const Options& options, const Fight& fight, const Summary& summary) {
  const int ran = summary.fights - summary.throws;
  const double mean = ran > 0 ? static_cast<double>(summary.ticks) / ran : 0.0;
  const double rate = summary.seconds > 0.0 ? static_cast<double>(summary.ticks) / summary.seconds : 0.0;
  std::string outcomes;
  for (const auto& [outcome, count] : summary.outcomes) {
    if (!outcomes.empty()) outcomes += ", ";
    outcomes += outcome + " " + std::to_string(count);
  }
  std::printf("%-28s %6d %6d %7d %10.0f %12.0f  %s\n", fight.label.c_str(), summary.fights, summary.throws,
              summary.invalid_fights, mean, rate, outcomes.c_str());
  for (const auto& [cause, count] : summary.causes) std::printf("    %4d x %s\n", count, cause.c_str());
  for (const auto& [cause, count] : summary.invalid_causes) {
    std::printf("    %4d x invalid: %s\n", count, cause.c_str());
  }
  for (const auto& [kind, tallies] : summary.uses) {
    std::string line;
    for (const auto& [def, tally] : tallies) {
      char text[160];
      std::snprintf(text, sizeof text, "%s%s %.2f a fight (in %.0f%%)", line.empty() ? "" : ", ", def.c_str(),
                    ran > 0 ? static_cast<double>(tally.total) / ran : 0.0, ran > 0 ? 100.0 * tally.fights / ran : 0.0);
      line += text;
    }
    std::printf("    %s: %s\n", kind.c_str(), line.c_str());
  }
  if (summary.mood.checks > 0) {
    // The share of the break checks below each threshold, the pawns below
    // it at a check, and past the 2000 ticks that open the break draw.
    const MoodTally& mood = summary.mood;
    const char* names[3] = {"minor", "major", "extreme"};
    std::string line;
    for (int i = 0; i < 3; ++i) {
      char text[200];
      std::snprintf(text, sizeof text, "%s%s %.2f%% (%d pawns), past 2000 ticks %.2f%% (%d pawns)",
                    i == 0 ? "" : "; ", names[i], 100.0 * static_cast<double>(mood.below[i]) / mood.checks,
                    mood.pawns_below[i], 100.0 * static_cast<double>(mood.past[i]) / mood.checks, mood.pawns_past[i]);
      line += text;
    }
    std::printf("    mood: %lld break checks of %d pawns, below %s; %.4f mood breaks a fight expected\n",
                static_cast<long long>(mood.checks), mood.pawns, line.c_str(),
                ran > 0 ? mood.expected_breaks / ran : 0.0);
  }
  if (options.control != Control::Policy) return;
  const double decisions_per_second = summary.seconds > 0.0 ? summary.decisions / summary.seconds : 0.0;
  std::printf("    decisions: %lld (%.0f a second), %d fights played twice, %d differed\n",
              static_cast<long long>(summary.decisions), decisions_per_second, summary.repeated, summary.differed);
  std::printf("    kinds: %s\n", counted(summary.actions.kinds, sum(summary.actions.kinds)).c_str());
  std::printf("    attacks: %s\n", counted(summary.actions.attacks, sum(summary.actions.attacks)).c_str());
  std::printf("    uses: %s\n", counted(summary.actions.uses, sum(summary.actions.uses)).c_str());
  for (const auto& [cause, count] : summary.command_errors) {
    std::printf("    command errors: %d x %s\n", count, cause.c_str());
  }
}

}  // namespace

int main(int argc, char** argv) {
  const Options options = parse(argc, argv);
  PackSetCache packs(options.pack);
  const std::vector<Fight> fights = fights_for(options, packs);

  std::vector<Summary> summaries(fights.size());
  for (std::size_t f = 0; f < fights.size(); ++f) {
    for (int s = 0; s < options.seeds; ++s) {
      const std::uint64_t seed = options.first_seed + static_cast<std::uint64_t>(s);
      ++summaries[f].fights;
      if (options.control == Control::Vanilla) {
        run_vanilla(options, fights[f], seed, summaries[f]);
      } else {
        const bool repeat = options.repeat_every > 0 && s % options.repeat_every == 0;
        run_policy(options, fights[f], seed, repeat, summaries[f]);
      }
    }
  }

  int throws = 0;
  int invalid = 0;
  std::printf("\n%-28s %6s %6s %7s %10s %12s  outcomes\n", "scenario", "fights", "throws", "invalid", "mean ticks",
              "ticks/s");
  for (std::size_t f = 0; f < fights.size(); ++f) {
    print_summary(options, fights[f], summaries[f]);
    throws += summaries[f].throws;
    invalid += summaries[f].invalid_fights + summaries[f].differed;
  }
  std::printf("soak: %d throws, %d invalid\n", throws, invalid);
  return throws > 0 || invalid > 0 ? 1 : 0;
}
