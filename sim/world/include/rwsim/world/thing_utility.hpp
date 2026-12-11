#pragma once

// Verse.ThingUtility's interaction cells (Thing.InteractionCell).

#include "rwsim/core/types.hpp"

namespace rwsim {

class Map;
struct Thing;
struct ThingDef;

// ThingUtility.InteractionCellWhenAt: a def with an interaction cell uses its
// offset rotated by rot (ThingUtility.InteractionCell); a one-cell def
// without one the first of the eight GenAdj.AdjacentCells around the centre
// that is standable, holds no door and can touch the centre
// (ReachabilityImmediate.CanReachImmediate with Touch), then the first
// standable one that can touch it, then the first walkable one, else the
// centre. A bigger def without an interaction cell (GenAdjFast.AdjacentCells8Way
// around its rect) has no caller in the sim and throws std::logic_error.
Cell interaction_cell_when_at(const ThingDef& def, Cell center, Rot4 rot, const Map& map);
// Thing.InteractionCell: InteractionCellWhenAt at the thing's position and
// rotation. A pawn's is a free cell next to it (Beckon walks its target there).
Cell interaction_cell(const Thing& thing);

}  // namespace rwsim
