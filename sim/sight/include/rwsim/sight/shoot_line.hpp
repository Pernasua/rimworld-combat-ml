#pragma once

// Verse.ShootLine, ShootLeanUtility and Verb.TryFindShootLineFromTo.

#include <optional>
#include <vector>

#include "rwsim/core/rng.hpp"
#include "rwsim/core/types.hpp"
#include "rwsim/data/verb_properties.hpp"
#include "rwsim/world/target.hpp"

namespace rwsim {

class Map;
class World;
struct Thing;

struct ShootLine {
  Cell source = Cell::invalid();
  Cell dest = Cell::invalid();

  constexpr bool is_valid() const { return source.is_valid() && dest.is_valid(); }
  std::vector<Cell> points() const;
  friend constexpr bool operator==(const ShootLine&, const ShootLine&) = default;
};

namespace shoot_lean {

// ShootLeanUtility.LeanShootingSourcesFromTo, in game order.
std::vector<Cell> sources_from_to(Cell shooter, Cell target, const Map& map);

// ShootLeanUtility.CalcShootableCellsOf.
std::vector<Cell> shootable_cells_of(const Thing& target, Cell shooter);

// ShootLeanUtility.CellCanSeeCell.
bool cell_can_see_cell(Cell source, Cell dest, const Map& map);

}  // namespace shoot_lean

// Verb.CanHitFromCellIgnoringRange: a thing target from the first of its
// shootable cells (ShootLeanUtility.CalcShootableCellsOf) the source sees, its
// corners included for a full-fill thing; a cell target from itself. The
// verb's mustCastOnOpenGround and requireLineOfSight apply.
bool can_hit_from_cell_ignoring_range(const Map& map, Cell source, LocalTarget target, const VerbProperties& verb,
                                      Cell& good_dest);

// Verb.TryFindShootLineFromTo. Effective range and minimum range come from the
// active verb, including its equipment multipliers and target-specific
// adjacent-shot rule; sight owns only the map geometry and line selection.
std::optional<ShootLine> find_shoot_line_from_to(const World& world, const Thing& caster, Cell root, LocalTarget target,
                                                 const VerbProperties& verb, float effective_range,
                                                 float effective_min_range, bool ignore_range = false);

// VerbUtility.CalculateAdjustedForcedMiss.
float adjusted_forced_miss_radius(float forced_miss, Cell shot_vector);

// ShootLine.ChangeDestToMissWild, including the direction rejection and the
// first filled cell stop when the miss destination is not visible.
Cell change_dest_to_miss_wild(Cell source, Cell target, float aim_on_chance, bool fly_overhead, const Map& map,
                              Rand& rand);

}  // namespace rwsim
