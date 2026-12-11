#pragma once

#include <cstdint>
#include <filesystem>
#include <iosfwd>
#include <memory>

namespace rwsim {

class DataPack;
class Json;

namespace tools {

struct LiveReplayOptions {
  // When true, verify deterministic combat probability formulas and lock
  // recorded stochastic combat outcomes so replay stays synchronized past the
  // first shot.
  bool lock_stochastic = false;
  // Optional path to write reconstructed observation buffers and recorded live
  // actions as JSONL for downstream model-action parity verification.
  std::filesystem::path dump_decisions_path;
};

// Restore the archive and write one JSONL sample per observed tick, then a
// coverage record. The observations select times to read, never state to apply.
void replay_live_fight(const Json& archive, std::shared_ptr<const DataPack> pack, std::ostream& out,
                       const LiveReplayOptions& options = {});

// Build a scenario at tick 0 with the given seed and export its concrete map,
// buildings, factions, teams, and pawns as a JSON blueprint for live RimWorld.
Json export_scenario_blueprint(const std::filesystem::path& scenario_path, std::uint64_t seed,
                               std::shared_ptr<const DataPack> pack, const std::filesystem::path& data_dir);

}  // namespace tools
}  // namespace rwsim
