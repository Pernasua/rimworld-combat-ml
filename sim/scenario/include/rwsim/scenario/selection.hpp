#pragma once

#include <algorithm>
#include <filesystem>
#include <string>
#include <vector>

#include "rwsim/scenario/scenario_spec.hpp"

namespace rwsim::scenario {

// The default suite is curated. An explicit selection can name any scenario
// file, including new maps that are outside the default suite.
inline std::vector<std::string> scenario_names(const std::vector<std::string>& only) {
  if (only.empty()) {
    const auto library = library_scenarios();
    return {library.begin(), library.end()};
  }
  std::vector<std::string> names;
  for (const auto& name : only) {
    if (std::ranges::find(names, name) == names.end()) names.push_back(name);
  }
  return names;
}

inline bool has_scenario_file(const std::filesystem::path& directory, const std::string& name) {
  return !name.empty() && std::filesystem::path(name).filename() == name &&
         std::filesystem::is_regular_file(directory / (name + ".json"));
}

}  // namespace rwsim::scenario
