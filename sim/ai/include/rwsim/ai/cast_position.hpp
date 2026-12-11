#pragma once

// Verse.AI.CastPositionFinder: the cell a pawn moves to before casting a verb
// at a target. The preferred cell is tried first, then the caster's own cell
// (kept outright at a preference of 1 or more), then the cells of the search
// rect on the caster's side of the line through the target perpendicular to
// the caster-target line (kept when the best beats 0.33), then the rest. A
// cell must be walkable, within the ranges, in the marked regions when the
// request limits them, reachable, scored at least as well as the best so far,
// able to hit the target, reservable as a destination and free of known
// danger. The preference (CastPositionPreference): 0.3, minus the cover
// around the cell for kinds that avoid cover, plus 0.55 times the cell's
// cover from the target when cover is wanted, times 0.967 per cell from the
// caster, times the optimal range factor (0.7 to 1, halved within 5 cells of
// the target), times 0.4 for a pass-through-only thing in the cell, -1 for a
// fire on the ground, then times max(0.1, (37.5 - avoid grid) / 37.5).

#include <functional>
#include <optional>

#include "rwsim/combat/combat_state.hpp"
#include "rwsim/core/types.hpp"

namespace rwsim {

class World;
struct AiContext;
struct Pawn;
struct Thing;

// Verse.AI.CastPositionRequest.
struct CastPositionRequest {
  Pawn* caster = nullptr;
  Thing* target = nullptr;
  VerbRef verb;
  float max_range_from_caster = 0.0f;
  float max_range_from_target = 0.0f;
  Cell locus{0, 0};
  float max_range_from_locus = 0.0f;
  bool want_cover_from_target = false;
  std::optional<Cell> preferred_cast_position;
  std::function<bool(Cell)> validator;
  int max_regions = 0;
};

// CastPositionFinder.TryFindCastPosition. Its draws (Rand.Int for the region
// marks of a request with maxRegions) continue the caster's stream. Throws
// std::logic_error for a request without a verb or, with maxRegions, a caster
// or locus without a region (the game logs and fails).
bool try_find_cast_position(World& world, AiContext& ctx, CastPositionRequest request, Cell& dest);

}  // namespace rwsim
