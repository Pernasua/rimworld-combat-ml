// The simulator speed bench (docs/bench.md; bench.hpp): throughput of whole
// fights on one thread, pure simulation, Env::step with bots, and the policy
// path. Usage: rwsim_bench --help.

#include <chrono>
#include <cstdio>
#include <ctime>
#include <exception>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/pack_set.hpp"
#include "rwsim/scenario/scenario_spec.hpp"
#include "rwsim/tools/bench.hpp"
#include "rwsim/tools/cli.hpp"

using namespace rwsim;
using namespace rwsim::tools;

namespace {

// The first line a shell command prints, empty when it fails.
std::string first_line(const std::string& command) {
  FILE* pipe = popen((command + " 2>/dev/null").c_str(), "r");
  if (pipe == nullptr) return "";
  char buffer[256] = {};
  std::string line = std::fgets(buffer, sizeof buffer, pipe) != nullptr ? buffer : "";
  pclose(pipe);
  while (!line.empty() && (line.back() == '\n' || line.back() == '\r')) line.pop_back();
  return line;
}

std::string utc_now() {
  const std::time_t now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
  std::tm tm{};
  gmtime_r(&now, &tm);
  char text[32];
  std::strftime(text, sizeof text, "%Y-%m-%dT%H:%M:%SZ", &tm);
  return text;
}

}  // namespace

int main(int argc, char** argv) {
  BenchArgs args;
  try {
    args = parse_bench_args(ArgReader(argc, argv), std::filesystem::path(RWSIM_SOURCE_DIR) / "data");
  } catch (const UsageError& error) {
    std::fprintf(stderr, "rwsim_bench: %s\n\n%.*s", error.what(), static_cast<int>(kBenchUsage.size()),
                 kBenchUsage.data());
    return 2;
  }
  if (args.help) {
    std::fwrite(kBenchUsage.data(), 1, kBenchUsage.size(), stdout);
    return 0;
  }
  try {
    // Each case runs on the pack set its scenario names, each set loaded once.
    PackSetCache packs(pack_path(args.data_dir, args.pack));
    const std::string source = RWSIM_SOURCE_DIR;
    const std::string commit = first_line("git -C '" + source + "' rev-parse --short HEAD");
    const bool dirty = !first_line("git -C '" + source + "' status --porcelain --untracked-files=no").empty();
    const std::string model = first_line("sysctl -n hw.model");
    const std::string cpu = first_line("sysctl -n machdep.cpu.brand_string");
    const std::string os = first_line("uname -sr");
    std::printf("rwsim_bench %s\n", utc_now().c_str());
    std::printf("commit %s%s, build %s, compiler %s, one thread\n", commit.empty() ? "unknown" : commit.c_str(),
                dirty ? " with uncommitted changes" : "", RWSIM_BUILD_TYPE, __VERSION__);
    const std::string machine = first_line("uname -m") + (model.empty() ? "" : ", " + model) +
                                (cpu.empty() ? "" : ", " + cpu) + (os.empty() ? "" : ", " + os);
    std::printf("machine %s\n", machine.c_str());
    std::printf("warm-up %d, repeats %d (median and spread over the repeats)\n\n", args.warmup, args.repeats);
    std::fflush(stdout);
    std::vector<BenchResult> results;
    for (const BenchCase& bench : bench_cases(args)) {
      const std::shared_ptr<const DataPack> pack =
          packs.get(scenario::scenario_file_pack_set(bench_scenario_path(args.data_dir, bench)).mod_packs);
      const auto begin = std::chrono::steady_clock::now();
      results.push_back(run_bench_case(pack, args.data_dir, bench, args.warmup, args.repeats));
      const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - begin).count();
      std::fprintf(stderr, "rwsim_bench: %s %s %s done in %.1f s\n", bench.fight.c_str(), bench.scenario.c_str(),
                   std::string(bench_mode_name(bench.mode)).c_str(), seconds);
    }
    std::fputs(bench_table(results).c_str(), stdout);
  } catch (const std::exception& error) {
    std::fprintf(stderr, "rwsim_bench: %s\n", error.what());
    return 1;
  }
  return 0;
}
