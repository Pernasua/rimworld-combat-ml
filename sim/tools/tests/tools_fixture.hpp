#pragma once

// Shared setup for the tools tests: the vanilla pack, configs for library
// scenarios with per team controls, and a temporary directory removed with
// its contents at the end of the case.

#include <unistd.h>

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "../../env/tests/env_run_fixture.hpp"
#include "rwsim/env/env_config.hpp"

namespace rwsim::tools_test {

inline std::shared_ptr<const DataPack> pack() { return world_test::vanilla_pack(); }

inline std::filesystem::path data_dir() { return test::source_path("data"); }

// A config for a library scenario with each team's squads under the given
// control (one entry per team) at the default tier.
inline env::EnvConfig library_config(std::string_view name, const std::vector<std::string>& controls) {
  env::EnvConfig config;
  config.scenario = env_test::library_spec(name);
  config.data_dir = data_dir();
  for (const std::string& control : controls) {
    env::TeamConfig team;
    team.control = control;
    config.teams.push_back(team);
  }
  return config;
}

class TempDir {
 public:
  explicit TempDir(std::string_view name)
      : path_(std::filesystem::temp_directory_path() /
              ("rwsim_tools_test_" + std::to_string(getpid()) + "_" + std::string(name))) {
    std::filesystem::remove_all(path_);
    std::filesystem::create_directories(path_);
  }
  ~TempDir() { std::filesystem::remove_all(path_); }
  TempDir(const TempDir&) = delete;
  TempDir& operator=(const TempDir&) = delete;

  const std::filesystem::path& path() const { return path_; }

 private:
  std::filesystem::path path_;
};

}  // namespace rwsim::tools_test
