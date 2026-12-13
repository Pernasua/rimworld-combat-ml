#pragma once

// The typed, bounded targets of the Attack action (DESIGN.md "Actions";
// SIM-BUILD-PLAYBOOK Override 3): enemy pawns (the context's enemy rows),
// structures, and ground cells for verbs that target cells. Structures are
// symmetric for both sides: a raider sees the colony's turrets, doors, walls
// and power as hostile and a colonist sees the same buildings as friendly,
// so one brain plays either seat.

#include <cstdint>
#include <vector>

#include "rwsim/env/context.hpp"
#include "rwsim/world/path_finder.hpp"
#include "rwsim/world/power_net.hpp"

namespace rwsim::env {

// A thing's owner seen from the deciding pawn: its team's (a faction of a
// teammate or its own), hostile to it (GenHostility.HostileTo), or neither.
enum class Relation : std::uint8_t { Friendly, Hostile, Neutral };
Relation relation_of(const DecisionContext& ctx, const Thing& thing);

struct StructureInfo {
  Thing* thing = nullptr;
  Relation relation = Relation::Neutral;
  // Building_TurretGun, Building_Door, an impassable edifice (walls), a cover
  // building (fillPercent at least kCoverFillPercent next to a pawn), a
  // building with power (CompPowerTrader, a battery) or CompExplosive, a
  // spawned ground item with CompExplosive (Chemfuel, mortar shells), one
  // that can burn now (Thing.FlammableNow), one the scenario tagged
  // high_value.
  bool turret = false;
  bool door = false;
  bool wall = false;
  bool cover = false;
  bool power_or_explosive = false;
  bool flammable = false;
  bool high_value = false;
  // Exposed hostile infrastructure on a net with powered hostile turrets.
  PowerRole power_role = PowerRole::None;
  int powered_defenses = 0;
  // PawnPathUtility.FirstBlockingBuilding on the PassAllDestroyableThings
  // path to an objective: the wall or door the game's sapper would breach.
  bool path_blocker = false;
};

// A ground target for a verb that targets cells, with how many standing
// enemies and teammates (the pawn included) are in the projectile's blast.
struct CellTarget {
  Cell cell = Cell::invalid();
  int enemies_in_blast = 0;
  int allies_in_blast = 0;
};

struct Targets {
  // In priority order: turrets and path blockers, powered hostile
  // infrastructure, doors, then others, each nearest first, ties by id. The first
  // kMaxStructureTargets are the structure rows; the candidate generators
  // read them all.
  std::vector<StructureInfo> structures;
  // At most kMaxCellTargets, enemy cells then exposed power cells, when the
  // verb slot takes cell targets.
  std::vector<CellTarget> cells;
  // The blast radius of the cell targets' verb.
  float cell_blast_radius = 0.0f;

  int structure_rows() const;
};

// The fillPercent from which a passable building counts as cover (sandbags,
// barricades, embrasures).
inline constexpr float kCoverFillPercent = 0.2f;

void collect_targets(const DecisionContext& ctx, Targets& out);

// PawnPathUtility.FirstBlockingBuilding, defined in rwsim/world/path_finder.hpp.
using rwsim::first_blocking_building;

}  // namespace rwsim::env
