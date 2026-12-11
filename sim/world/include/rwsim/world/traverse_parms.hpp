#pragma once

// Verse.TraverseParms and Verse.TraverseMode: who traverses the map and what
// it may pass, for pathing (pathing.hpp) and the path finder.

#include <cstdint>

#include "rwsim/data/common_enums.hpp"

namespace rwsim {

class World;
struct Pawn;

// Verse.TraverseMode, in the game's order.
enum class TraverseMode : std::uint8_t {
  ByPawn,
  PassDoors,
  NoPassClosedDoors,
  PassAllDestroyableThings,
  PassAllDestroyablePlayerOwnedThings,
  NoPassClosedDoorsOrWater,
  PassAllDestroyableThingsNotWater,
};

// Verse.TraverseParms. A default-constructed value is C#'s default struct: no
// pawn, ByPawn, Danger.Unspecified and every flag false. avoidFog is deferred
// with the fog grid; targetBuildable, set for construction and hauling jobs,
// is out of scope.
struct TraverseParms {
  const Pawn* pawn = nullptr;
  TraverseMode mode = TraverseMode::ByPawn;
  Danger max_danger = Danger::Unspecified;
  bool can_bash_doors = false;
  bool can_bash_fences = false;
  bool always_use_avoid_grid = false;
  bool fence_blocked = false;
  bool avoid_persistent_danger = false;
  bool avoid_darkness_danger = false;

  // TraverseParms.For(Pawn, ...): fence_blocked is Pawn.ShouldAvoidFences and
  // avoid_darkness_danger GameCondition_UnnaturalDarkness.AffectedByDarkness
  // (pawn.hpp, affected_by_darkness). Under Combat Extended it then makes the
  // pawn's current job's cached driver (Job.GetCachedDriver), unless an
  // observer reads (World::observer_reads); for a cleared job that raises the
  // game's NullReferenceException (GameNullReference).
  static TraverseParms for_pawn(const World& world, const Pawn& pawn, Danger max_danger = Danger::Deadly,
                                TraverseMode mode = TraverseMode::ByPawn, bool can_bash_doors = false,
                                bool always_use_avoid_grid = false, bool can_bash_fences = false,
                                bool avoid_persistent_danger = true);
  // TraverseParms.For(TraverseMode, ...): no pawn and not fence-blocked. Its
  // fogBlocked parameter only sets avoidFog, and no caller passes it.
  static TraverseParms for_mode(TraverseMode mode, Danger max_danger = Danger::Deadly, bool can_bash_doors = false,
                                bool always_use_avoid_grid = false, bool can_bash_fences = false,
                                bool avoid_persistent_danger = true);
  // The implicit conversion from a TraverseMode, For(mode) with the defaults.
  // ByPawn throws std::logic_error (InvalidOperationException in the game).
  static TraverseParms from_mode(TraverseMode mode);

  // TraverseParms.WithFenceblockedOf and WithFenceblocked: a copy of the pawn,
  // mode, danger and bash and avoid-grid flags, fence-blocked when either this
  // is or the other pawn should avoid fences (force_fenceblocked is set),
  // with avoid_persistent_danger true and avoid_darkness_danger false.
  TraverseParms with_fenceblocked_of(const Pawn& other_pawn) const;
  TraverseParms with_fenceblocked(bool force_fenceblocked) const;

  // TraverseParms.Validate: ByPawn without a pawn throws std::logic_error,
  // where the game logs an error.
  void validate() const;

  // TraverseParms.operator==: every field but avoid_darkness_danger.
  bool operator==(const TraverseParms& other) const;
};

}  // namespace rwsim
