#pragma once

// The Combat Extended pack set (data/packs/vanilla.json with
// mods/combat_extended.json, which scripts/check.sh builds), loaded once per
// test binary, for the tests of the Combat Extended ruleset.

#include <filesystem>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

#include "rwsim/data/data_pack.hpp"
#include "rwsim/test/test.hpp"

namespace rwsim::world_test {

inline std::shared_ptr<const DataPack> combat_extended_pack() {
  static const std::shared_ptr<const DataPack> pack = [] {
    const std::string vanilla = test::source_path("data/packs/vanilla.json");
    const std::string overlay = test::source_path("data/packs/mods/combat_extended.json");
    for (const std::string& path : {vanilla, overlay}) {
      if (!std::filesystem::exists(path)) {
        throw std::runtime_error(path + " is missing: run RWSIM_JOBS=2 scripts/check.sh, which builds the packs "
                                        "before the tests");
      }
    }
    return DataPack::load_set(vanilla, std::vector<std::string>{"mods/combat_extended.json"});
  }();
  return pack;
}

}  // namespace rwsim::world_test
