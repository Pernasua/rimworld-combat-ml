#pragma once

// Verse.ThingMaker, Verse.GenSpawn and the SpawnSetup, DeSpawn and Destroy
// chains of Thing, ThingWithComps, Building and Pawn: the steps that keep the
// map's grids, listers, attack targets and tick lists in step with a thing.
// The game's defect paths (Log.Error and Log.Warning) throw; the steps of
// systems the sim has not ported are listed in docs/ARCHITECTURE.md.

#include <vector>

#include "rwsim/core/types.hpp"
#include "rwsim/data/common_enums.hpp"
#include "rwsim/data/def_fwd.hpp"
#include "rwsim/data/enum_util.hpp"
#include "rwsim/world/ids.hpp"

namespace rwsim {

class Rand;
class World;
struct Thing;

// Verse.DestroyMode is data's (data/common_enums.hpp).
// Verse.WipeMode.
RWSIM_ENUM(WipeMode, Vanish, FullRefund, VanishOrMoveAside)

// ThingMaker.MakeThing: a new thing of the def's thingClass family with the
// next id. Thing.PostMake draws the starting hit points (Mathf.RoundToInt of
// MaxHitPoints times startingHpRange.RandomInRange clamped to [0, 1]) from the
// kWorldStartingHitPoints stream; a CompQuality starts at Normal; a door
// starts closed. The game's defaults for a wrong stuff are defects here.
Thing& make_thing(World& world, const ThingDef* def, const ThingDef* stuff = nullptr,
                  ThingId recorded_id = kNoThing);

// GenSpawn.Spawn(Thing, IntVec3, Map, Rot4, WipeMode) on the world's map:
// Rot4.Random for randomizeRotationOnSpawn, WipeExistingThings, an item into
// a full cell moving the cell's first other item aside (through
// GenPlace.TryPlaceThing Near off the new thing's cells, else destroyed), the
// holder removal, SpawnSetup, then the pawns under a new impassable thing
// move off it. Only WipeMode.Vanish is ported.
void spawn(World& world, Thing& thing, Cell loc, Rot4 rot = Rot4::north(), WipeMode wipe_mode = WipeMode::Vanish);

// GenSpawn.Spawn's step for an item spawning at loc: when the cell's items
// fill it (GridsUtility.GetItemCount against GetMaxItemsAllowedInCell), its
// first other item (spawning excepted) leaves the map and
// GenPlace.TryPlaceThing (Near) puts it back off the new thing's footprint,
// else it is destroyed. spawn runs it; the game's listener runs it for the
// corpse Pawn.Kill places, which the sim does not make.
void move_item_aside_for(World& world, Cell loc, const CellRect& footprint, const Thing* spawning = nullptr);

// The Thing.Position setter: a spawned thing leaves its regions' listers, the
// thing grid and the cover grid at its old cell, joins the thing grid, the
// cover grid and its regions' listers at the new one, and clears the
// reachability cache when its def AffectsReachability; nothing happens when
// the cell does not change. The gas grid step is not ported.
void set_position(Thing& thing, Cell value);

// Thing.DeSpawn with the Building and Pawn overrides. Only steps not ported
// yet read the mode (Building.DeSpawn's attached buildings, fog and roof
// collapse).
void despawn(World& world, Thing& thing, DestroyMode mode = DestroyMode::Vanish);

// Thing.Destroy with the Building and Pawn overrides: despawns a spawned
// thing, removes it from a holder that drops destroyed things, and, for a pawn
// destroyed other than by KillFinalize, destroys its equipment, inventory and
// apparel.
void destroy(World& world, Thing& thing, DestroyMode mode = DestroyMode::Vanish);

// ThingOwner.ClearAndDestroyContents over one of a pawn's holdings
// (equipment, inventory, apparel): the last thing first, each destroyed with
// the mode, which takes it out of the list.
void clear_and_destroy_contents(World& world, const std::vector<Thing*>& contents,
                                DestroyMode mode = DestroyMode::Vanish);

// Thing.Kill: Destroy(KillFinalize). Pawn.Kill belongs to health, so a pawn throws.
void kill(World& world, Thing& thing);

// Thing.SetFaction with Building's override: a spawned building leaves the
// building lister, takes the faction, then an attack target is registered
// again with the attack targets cache (UpdateTarget) and the building rejoins
// the lister under its new faction. The listers the sim does not keep
// (repairable, meditation, tag proximity) and the quest signals are left out.
// Pawn.SetFaction (recruiting, the guest and lord steps) is deferred: a pawn
// throws std::logic_error, as does a def that cannot have a faction.
void set_faction(World& world, Thing& thing, FactionId faction);

// GenSpawn.SpawningWipes: whether spawning a thing of new_def destroys a thing
// of old_def in its cells. ignore_destroyable skips the test of old_def's
// destroyable flag (GenSpawn.CanSpawnAt asks it that way).
bool spawning_wipes(const ThingDef& new_def, const ThingDef& old_def, bool ignore_destroyable = false);

// CompQuality.SetQuality(quality, ArtGenerationContext.Outsider), as the
// generator gives gear its quality: then CompArt.InitializeArt, which leaves
// art already set up and sets it up (`art_active`) at a quality
// CompArt.CanShowArt takes (minQualityForArtistic and up), drawing
// TaleReference.Taleless's seed from rand. The thing must have a CompQuality.
void set_quality_outsider(Thing& thing, QualityCategory quality, Rand& rand);

// Thing.CanStackWith with the ThingWithComps, Book and MinifiedThing
// overrides: both alive, thing an item of other's def and stuff, and every
// comp of thing allowing it (CompQuality: the same quality; CompArt: art not
// set up; CompIngredients: sim meals have empty ingredient lists so same-def
// meals share FoodKind.Any and stack cleanly). No thing is a relic
// (ReliquaryUtility.IsRelic reads ideoligion precepts, out of scope). The
// remaining comps whose AllowStackWith reads state the sim does not keep
// (CompTemperatureRuinable's ruin, CompHatcher, the sources of
// CompHasPawnSources) and a MinifiedThing's inner thing throw std::logic_error
// when they would decide.
bool can_stack_with(const Thing& thing, const Thing& other);

// Thing.TryAbsorbStack with ThingWithComps' override: when can_stack_with,
// thing takes min(other's count, the room left below the stack limit) of
// other (all of it without respect_stack_limit), its hit points becoming the
// count-weighted mean rounded up (Mathf.CeilToInt), and other is destroyed
// once empty, which is when the result is true. The comps' PreAbsorbStack
// move state the sim does not keep (rot, ingredients, hatching, sources).
bool try_absorb_stack(World& world, Thing& thing, Thing& other, bool respect_stack_limit);

// Thing.SplitOff with ThingWithComps' override: for a count below the stack a
// new thing of the def and stuff (the next id) takes the count and thing's hit
// points, and CompQuality.PostSplitOff copies the quality; for the whole stack
// thing itself leaves the map (DeSpawnOrDeselect) and its holder. A count of
// zero or less throws std::invalid_argument, one above the stack
// std::logic_error (the game logs an error).
Thing& split_off(World& world, Thing& thing, int count);

}  // namespace rwsim
