#pragma once

// Verse.GenClamor.DoClamor with a ClamorDef: a noise made by a thing at a
// cell reaches every pawn in the regions a breadth-first walk from that cell
// enters through open doors (RegionTraverser.BreadthFirstTraverse, 15 regions
// that are not doorways at most) whose cell lies within the radius times its
// Hearing (PawnCapacitiesHandler.GetLevel, clamped to 0..1) of the noise, a
// deaf pawn excepted. Each such pawn hears it through the world listener's
// clamor_heard (Pawn.HearClamor), which the game forwards to
// ai_on_clamor_heard.
//
// The game's listener calls it from the three call sites the sim models:
// Projectile.Impact (impact_clamor, radius 12, Impact),
// Pawn_HealthTracker.PreApplyDamage (harm_clamor, 18, Harm) and
// Pawn_PathFollower.TryEnterNextPathCell (pawn_made_movement_clamor, 7,
// Movement). It lives in ai rather than world because it reads health's
// Hearing capacity. Each region's pawns are heard in its lister's order
// (Region.ListerThings), and a pawn listed in several regions the walk
// reaches hears the noise once for each, as in the game.

#include "rwsim/core/types.hpp"

namespace rwsim {

class World;
struct Thing;
struct ClamorDef;

// GenClamor.DoClamor(source, position, radius, type). Nothing happens when
// the source is on no map (MapHeld) or the cell has no passable region.
void do_clamor(World& world, Thing& source, Cell position, float radius, const ClamorDef& type);
// GenClamor.DoClamor(source, radius, type): from the source's position.
void do_clamor(World& world, Thing& source, float radius, const ClamorDef& type);

}  // namespace rwsim
