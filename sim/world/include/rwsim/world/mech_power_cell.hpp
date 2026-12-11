#pragma once

// RimWorld.CompMechPowerCell: a battery that runs down one tick at a time from
// the moment its thing spawns (the Anomaly tactical turret's, which then stops
// shooting and stops being a threat; Building_TurretGun.Active and
// Building_Turret.ThreatDisabled read it). Spawning fills it (PostSpawnSetup,
// in world's spawn); its CompTick runs from combat's comps_tick, in the def's
// comp order.

namespace rwsim {

class World;
struct Thing;

// CompMechPowerCell.depleted; false for a thing without the comp.
bool mech_power_cell_depleted(const Thing& thing);

// CompMechPowerCell.CompTick: nothing once depleted; otherwise a tick of
// power goes, and at 0 the cell is depleted. A cell with killWhenDepleted
// kills its pawn (KillPowerProcessor), which only the dormant mechanoid
// cluster's pawns and Odyssey's drones carry: it throws std::logic_error as
// deferred (docs/ARCHITECTURE.md, Deferred (world)).
void mech_power_cell_comp_tick(World& world, Thing& thing);

}  // namespace rwsim
