#pragma once

// RimWorld.CompForbiddable and the setters of RimWorld.ForbidUtility.
// Thing::forbidden (thing.hpp) holds CompForbiddable.forbiddenInt of a thing
// whose def has CompProperties_Forbiddable; the drops at downing and death
// (Pawn.DropAndForbidEverything) set it, the player's orders on a thing clear
// it. Only a pawn of the player's faction minds it (thing_is_forbidden).
// CompProperties_Forbiddable.forbidOnMake, set only by
// three Anomaly items no fight makes (GrayFleshSample, FleshmassNeuralLump,
// RevenantFleshChunk), is left out: the pack binds the properties as the
// CompProperties base.

namespace rwsim {

class World;
struct Building;
struct Pawn;
struct Thing;
struct ThingDef;

// Whether the def has CompForbiddable (CompProperties_Forbiddable, which
// sets compClass in its constructor, so the class name decides).
bool has_forbiddable(const ThingDef& def);

// ForbidUtility.SetForbidden(thing, value, warnOnFail: false): the
// CompForbiddable.Forbidden setter of a thing that has the comp; nothing for
// one without (the game's warning is off). A spawned door clears its map's
// reachability cache when the flag changes; the haulable and mergeable
// listers and the overlay are outside a fight.
void set_forbidden(Thing& thing, bool value);

// ForbidUtility.CaresAboutForbidden for a humanlike: not a guest or prisoner
// (a host faction: the fight's map is the player's home), not drafted unless
// bypass_drafted_check, in no mental state. Slave rebellions, following a
// master (an animal's), colony mechs and the revenant are outside a fight.
bool cares_about_forbidden(const Pawn& pawn, bool bypass_drafted_check = false);
// ForbidUtility.IsForbiddenToPass: a pawn that cares about forbidden things,
// drafted or not, may not pass a door forbidden to its faction
// (Thing.IsForbidden(Faction)). Pawn_PathFollower reads it.
bool is_forbidden_to_pass(const World& world, const Building& door, const Pawn& pawn);
// ForbidUtility.IsForbidden(thing, pawn), for a pawn that cares about
// forbidden things: a thing on the map, or held by another than the pawn,
// whose cell is forbidden to it (the listener's cell_is_forbidden, ai's), or
// a thing forbidden to the pawn's faction or host faction
// (Thing.IsForbidden(Faction): the player's faction and the thing's
// Thing::forbidden). The lords' extra forbidden things and the rituals'
// reserved things are outside a fight.
bool thing_is_forbidden(const World& world, const Thing& thing, const Pawn& pawn);

// ForbidUtility.SetForbiddenIfOutsideHomeArea: forbids a thing on a cell
// outside the home area. Area_Home has no cell on a sim map (the game's
// AutoHomeAreaMaker marks cells only in play), so a spawned thing is always
// forbidden; an unspawned one throws std::logic_error (the game's error).
void set_forbidden_if_outside_home_area(Thing& thing);

}  // namespace rwsim
