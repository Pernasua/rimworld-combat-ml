#pragma once

// RimWorld.Fire and RimWorld.FireUtility. A fire is a spawned world Fire
// (world/thing.hpp) whose FireState combat owns: on the ground it burns the
// cell's terrain and things, attached to a pawn (AttachableThing.parent, the
// pawn's CompAttachBase in CombatState::attachments) it burns the pawn and
// follows it. Fire.TickInterval runs every UpdateRateTicks (15) through
// tick_thing_interval.

#include "rwsim/core/types.hpp"
#include "rwsim/world/thing.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim {
class Map;
class SimpleCurve;
}  // namespace rwsim

namespace rwsim::combat {

// Fire.UpdateRateTicks.
inline constexpr int kFireUpdateRateTicks = 15;
// Fire.MinFireSize: DamageWorker_Extinguish puts out a fire shrunk below it.
inline constexpr float kMinFireSize = 0.1f;
// The size Fire.DoComplexCalcs grows a fire to at most.
inline constexpr float kMaxFireSize = 1.75f;

// Thing.FlammableNow: a Flammability of at least 0.01, and no fire bulwark in
// the thing's cell (Thing.FireBulwark: a full fillage, an open door excepted)
// unless the thing is one itself or is not spawned.
bool flammable_now(const World& world, const Thing& thing);
// FireUtility.TerrainFlammableNow and TerrainFlammability: the terrain's
// Flammability (StatExtension.GetStatValueAbstract) when it is flammable (above
// 0.01) and no fire bulwark stands on the cell, else 0. Without Odyssey
// substructure no cell has a foundation.
bool terrain_flammable_now(const World& world, Cell c);
float terrain_flammability(const World& world, Cell c);

// FireUtility.ChanceToStartFireIn: 0 on a cell with a fire; else the highest of
// the terrain's flammability and that of each flammable non-pawn thing, through
// the curve when given, and 0 inside an impassable edifice's footprint (not on
// its border).
float chance_to_start_fire_in(const World& world, Cell c, const SimpleCurve* flammability_chance_curve = nullptr);
// FireUtility.TryStartFireIn: a Fire of the size spawned on the cell when the
// chance above is positive (no draw), with Fire.SpawnSetup's ticksSinceSpread
// draw on the new fire's kFire stream.
bool try_start_fire_in(World& world, Cell c, float fire_size, Thing* instigator,
                       const SimpleCurve* flammability_chance_curve = nullptr);

// FireUtility.CanEverAttachFire: a pawn, not destroyed, flammable now, with a
// CompAttachBase.
bool can_ever_attach_fire(const World& world, const Thing& thing);
// FireUtility.ChanceToAttachFireCumulative and ChanceToAttachFireFromEvent
// (60 ticks): 0 when the thing cannot catch fire or already burns, else
// 1 - (1 - p)^(ticks / 60) for the per-second chance p on the Flammability curve
// (0, 0), (0.1, 0.07), (0.3, 1), (1, 1).
float chance_to_attach_fire_cumulative(const World& world, const Thing& thing, float freq_in_ticks);
float chance_to_attach_fire_from_event(const World& world, const Thing& thing);
// FireUtility.TryAttachFire: a fire of the size attached to the thing
// (AttachableThing.AttachTo) and spawned on its cell, then for a pawn
// Pawn_JobTracker.StopAll (the jobs_stop_all hook); nothing when the thing
// cannot catch fire or already burns.
void try_attach_fire(World& world, Thing& thing, float fire_size, Thing* instigator);

// AttachmentUtility.GetAttachment(ThingDefOf.Fire): the fire attached to the
// thing, null when none (or the thing has no CompAttachBase). JobDriver_ExtinguishSelf
// destroys it.
Fire* attached_fire(const Thing& thing);
// FireUtility.IsBurning: a spawned pawn with a fire attached, or a spawned
// thing with a fire on the ground on one of its cells.
bool is_burning(const Thing& thing);
// FireUtility.ContainsStaticFire: a fire with no parent on the cell.
bool contains_static_fire(const Map& map, Cell c);

// Fire.SpreadInterval: 150 - (size - 1) * 40 ticks, at least 75.
float spread_interval(const Fire& fire);

// Fire.TickInterval: the smoke and spark draws, spreading once a fire above
// size 1 has burnt SpreadInterval ticks (Fire.TrySpread), DoComplexCalcs on its
// 150-tick hash interval (burn damage, growth by flammability, attaching to
// pawns in the cell, burnout when nothing flammable is left). Its draws use the
// fire's kFire stream.
void fire_tick_interval(World& world, Fire& fire, int delta);

}  // namespace rwsim::combat
