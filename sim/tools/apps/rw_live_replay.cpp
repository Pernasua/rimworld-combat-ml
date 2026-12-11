#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "rwsim/core/io.hpp"
#include "rwsim/core/json.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/pack_set.hpp"
#include "rwsim/tools/live_replay.hpp"

using namespace rwsim;

namespace {

Json read_json(const std::filesystem::path& path) {
  return Json::parse(io::read_file(path));
}

void print_usage() {
  std::cerr << "Usage:\n"
            << "  rw_live_replay ARCHIVE --pack PACK [--overlay OVERLAY ...] [--lock-stochastic] "
               "[--dump-decisions FILE]\n"
            << "  rw_live_replay --export-scenario SCENARIO --seed SEED --pack PACK [--overlay OVERLAY ...] "
               "[--data-dir DIR] [--out FILE]\n";
}

}  // namespace

int main(int argc, char** argv) {
  if (argc < 4) {
    print_usage();
    return 2;
  }
  try {
    std::filesystem::path archive_path;
    std::filesystem::path scenario_path;
    std::filesystem::path base;
    std::filesystem::path data_dir;
    std::filesystem::path out_path;
    std::vector<ModPack> overlays;
    tools::LiveReplayOptions options;
    std::uint64_t seed = 1;
    bool export_mode = false;

    int start = 1;
    if (std::string_view(argv[1]) != "--export-scenario") {
      archive_path = argv[1];
      start = 2;
    }
    for (int i = start; i < argc; ++i) {
      std::string_view flag = argv[i];
      if (flag == "--lock-stochastic") {
        options.lock_stochastic = true;
        continue;
      }
      if (++i >= argc) throw std::invalid_argument("missing value after " + std::string(flag));
      const std::string_view val = argv[i];
      if (flag == "--pack" && base.empty()) {
        base = val;
      } else if (flag == "--overlay") {
        const std::filesystem::path path = val;
        overlays.push_back({path.filename().string(), read_json(path)});
      } else if (flag == "--export-scenario") {
        export_mode = true;
        scenario_path = val;
      } else if (flag == "--seed") {
        seed = std::stoull(std::string(val));
      } else if (flag == "--data-dir") {
        data_dir = val;
      } else if (flag == "--out") {
        out_path = val;
      } else if (flag == "--dump-decisions") {
        options.dump_decisions_path = val;
      } else {
        throw std::invalid_argument("unexpected argument " + std::string(flag));
      }
    }
    if (base.empty()) throw std::invalid_argument("--pack is required");
    auto pack = DataPack::load(read_json(base), overlays);

    if (export_mode) {
      if (scenario_path.empty()) throw std::invalid_argument("--export-scenario requires a scenario path");
      if (data_dir.empty()) {
        data_dir = base.parent_path().parent_path();
      }
      const Json blueprint = tools::export_scenario_blueprint(scenario_path, seed, std::move(pack), data_dir);
      const std::string dumped = blueprint.dump() + "\n";
      if (out_path.empty()) {
        std::cout << dumped;
        if (!std::cout) throw std::runtime_error("writing scenario blueprint failed");
      } else {
        std::ofstream file(out_path, std::ios::binary | std::ios::trunc);
        if (!file) throw std::runtime_error("cannot open output file " + out_path.string());
        file << dumped;
        if (!file) throw std::runtime_error("writing output file failed");
      }
      return 0;
    }

    if (archive_path.empty()) throw std::invalid_argument("ARCHIVE is required");
    tools::replay_live_fight(read_json(archive_path), std::move(pack), std::cout, options);
    if (!std::cout) throw std::runtime_error("writing replay JSONL failed");
  } catch (const std::exception& error) {
    std::cerr << "rw_live_replay: " << error.what() << '\n';
    return 1;
  }
}
