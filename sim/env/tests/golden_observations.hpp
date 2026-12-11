#pragma once

#include <cinttypes>
#include <cstdint>
#include <cstdio>
#include <string_view>
#include <vector>

#if defined(__linux__)
#include <bit>
#include <cmath>
#include <map>
#include <optional>
#include <utility>

#include "rwsim/core/io.hpp"
#include "rwsim/core/json.hpp"
#endif

#include "env_fixture.hpp"
#include "rwsim/core/hashing.hpp"
#include "rwsim/game/simulation.hpp"
#include "rwsim/test/test.hpp"

namespace rwsim::env_test {

struct GoldenDigests {
  std::vector<std::uint64_t> states;
  std::vector<std::uint64_t> observations;
};

class GoldenObservations {
 public:
  explicit GoldenObservations(std::string_view name) {
#if defined(__linux__)
    static const Json reference =
        Json::parse(io::read_file(test::source_path("sim/env/tests/data/golden_linux_observations.json")));
    if (const Json* fight = reference.find(name)) {
      for (const Json& entry : fight->as_array()) {
        const auto& row = entry.as_array();
        // Tick, pawn, column and Apple bits. A fifth entry pins a discrete Linux value.
        REQUIRE(row.size() == 4 || row.size() == 5);
        std::optional<std::uint32_t> linux_bits;
        if (row.size() == 5) linux_bits = static_cast<std::uint32_t>(row[4].as_int64());
        const auto pawn = static_cast<ThingId>(row[1].as_int64());
        references_[{row[0].as_int(), pawn}].push_back(
            {static_cast<std::size_t>(row[2].as_int64()), static_cast<std::uint32_t>(row[3].as_int64()), linux_bits});
      }
    }
#endif
  }

  void participant(const Pawn& pawn) {
    fold_.i32(static_cast<std::int32_t>(pawn.id));
    fold_.boolean(pawn.spawned);
#if defined(__linux__)
    raw_fold_.i32(static_cast<std::int32_t>(pawn.id));
    raw_fold_.boolean(pawn.spawned);
#endif
  }

  void observation(int tick, ThingId pawn, const Buffers& buffers) {
#if defined(__linux__)
    fold_observation(raw_fold_, buffers.features, buffers);
    const auto it = references_.find({tick, pawn});
    if (it != references_.end()) {
      // Substitute only the recorded libm-sensitive values in the reference
      // digest. Every other feature and both masks must still match byte for byte.
      auto features = buffers.features;
      for (const auto& [column, bits, linux_bits] : it->second) {
        const float expected = std::bit_cast<float>(bits);
        float& actual = features.at(column);
        if (linux_bits) {
          CHECK_EQ(std::bit_cast<std::uint32_t>(actual), *linux_bits);
        } else {
          constexpr float kTolerance = 1e-6f;
          const float limit = kTolerance * (1.0f + std::abs(expected));
          const float diff = std::abs(actual - expected);
          if (!(diff <= limit)) {
            std::printf("tick %d pawn %" PRIu32 " observation column %zu: %.9g vs %.9g (limit %.9g)\n",
                        tick, static_cast<std::uint32_t>(pawn), column, actual, expected, limit);
          }
          CHECK(diff <= limit);
        }
        actual = expected;
      }
      references_.erase(it);
      fold_observation(fold_, features, buffers);
      return;
    }
#endif
    fold_observation(fold_, buffers.features, buffers);
  }

  void checkpoint() {
    digests.push_back(fold_.value());
#if defined(__linux__)
    raw_digests.push_back(raw_fold_.value());
#endif
  }

  std::vector<std::uint64_t> digests;
#if defined(__linux__)
  std::vector<std::uint64_t> raw_digests;

  void check_references_used() const { CHECK(references_.empty()); }
#endif

 private:
  static void fold_observation(Fnv1a64& fold, const std::vector<float>& features, const Buffers& buffers) {
    fold.bytes(features.data(), features.size() * sizeof(float));
    fold.bytes(buffers.token_mask.data(), buffers.token_mask.size());
    fold.bytes(buffers.action_mask.data(), buffers.action_mask.size());
  }

  Fnv1a64 fold_;
#if defined(__linux__)
  struct ReferenceFeature {
    std::size_t column;
    std::uint32_t bits;
    std::optional<std::uint32_t> linux_bits;
  };
  std::map<std::pair<int, ThingId>, std::vector<ReferenceFeature>> references_;
  Fnv1a64 raw_fold_;
#endif
};

template <class Observe>
std::vector<std::uint64_t> run_golden(game::Simulation& sim, int ticks, GoldenObservations& observations,
                                      Observe observe) {
  constexpr int kCheckpointEvery = 500;
  std::vector<std::uint64_t> digests;
  Fnv1a64 states;
  states.u64(sim.state_hash());
  observe();
  observations.checkpoint();
  for (int i = 1; i <= ticks; ++i) {
    sim.tick();
    states.u64(sim.state_hash());
    if (i % kCheckpointEvery != 0) continue;
    digests.push_back(states.value());
    observe();
    observations.checkpoint();
  }
  return digests;
}

inline void print_golden_digests(const char* label, const std::vector<std::uint64_t>& values) {
  std::printf("  %s {", label);
  for (std::size_t i = 0; i < values.size(); ++i) std::printf("%s0x%016" PRIx64 "ull", i == 0 ? "" : ", ", values[i]);
  std::printf("}\n");
}

template <class Run>
void check_golden(std::string_view name, Run run, const GoldenDigests& expected, Ruleset ruleset = Ruleset::Vanilla) {
  GoldenObservations observations(name);
  const auto states = run(observations);
  bool states_match = states == expected.states;
#if defined(__linux__)
  observations.check_references_used();
  GoldenObservations replay(name);
  const auto replayed_states = run(replay);
  CHECK(states == replayed_states);
  CHECK(observations.raw_digests == replay.raw_digests);
  if (ruleset == Ruleset::CombatExtended) states_match = states == replayed_states;
#endif
  const bool observations_match = observations.digests == expected.observations;
  CHECK(states_match);
  CHECK(observations_match);
  if (states_match && observations_match) return;
  std::printf("golden %.*s:\n", static_cast<int>(name.size()), name.data());
  print_golden_digests("states", states);
  print_golden_digests("observations", observations.digests);
}

}  // namespace rwsim::env_test
