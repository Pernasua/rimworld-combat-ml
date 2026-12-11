#pragma once

// PawnGenerator.IsBeingGenerated: the game adds the pawn to
// pawnsBeingGenerated right after PawnGenerator.TryGenerateNewPawnInternal
// makes it and removes it when the attempt ends; a step that runs on its own
// (GenerateInitialHediffs from a test) sets it for its own span.

#include "rwsim/world/pawn.hpp"

namespace rwsim::scenario::detail {

// Sets HealthState::generating for the scope and restores what the caller had.
class GeneratingScope {
 public:
  explicit GeneratingScope(Pawn& pawn) : pawn_(pawn), previous_(pawn.health.generating) {
    pawn.health.generating = true;
  }
  ~GeneratingScope() { pawn_.health.generating = previous_; }
  GeneratingScope(const GeneratingScope&) = delete;
  GeneratingScope& operator=(const GeneratingScope&) = delete;

 private:
  Pawn& pawn_;
  bool previous_;
};

}  // namespace rwsim::scenario::detail
