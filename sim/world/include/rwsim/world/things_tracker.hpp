#pragma once

// CombatExtended.Utilities.ThingsTracker, the map component Combat Extended
// finds nearby things through (CE's GenClosest: PawnsNearSegment,
// PawnsInRange, AmmoInRange and WeaponsInRange). Each model
// (ThingsTrackingModel) keeps the spawned things of its category in an array
// sorted by x by insertion sort as they spawn, move and despawn (CE's
// Harmony patches on Thing.SpawnSetup, the Position setter and
// Thing.DeSpawn), and a query walks the array from a binary-searched start,
// so things that share an x come out in the order their registrations and
// moves left them. A def belongs to one category model, the last its
// constructor assigns: pawns (race properties or the Pawn category), then
// weapons (ThingDef.IsWeapon), apparel, flares, medicine, ammunition (an
// AmmoDef: CE's grenades are rounds, not weapons, here) and attachments. The
// Map makes the tracker under the Combat Extended ruleset only. The pawn,
// weapon and ammunition models are kept; the apparel, medicine, flare and
// attachment models and the per-def models serve rules the sim does not
// port, so their things are not tracked.

#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <vector>

#include "rwsim/core/types.hpp"
#include "rwsim/world/ids.hpp"

namespace rwsim {

struct Thing;
struct ThingDef;

class ThingsTracker {
 public:
  // CombatExtended.Utilities.TrackedThingsRequestCategory, for the models the
  // sim keeps.
  enum class Category : std::uint8_t { None, Pawns, Weapons, Ammo };

  // ThingsTracker.Notify_Spawned (Harmony_Thing_SpawnSetup, after
  // Thing.SpawnSetup), Notify_PositionChanged (Harmony_Thing_Position, once
  // positionInt holds the new cell of a spawned thing) and Notify_DeSpawned
  // (Harmony_Thing_DeSpawn, before Thing.DeSpawn). Things outside the kept
  // models are ignored.
  void notify_spawned(Thing& thing, int ticks_game);
  void notify_position_changed(Thing& thing, int ticks_game);
  void notify_despawned(Thing& thing);

  // ThingsTrackingModel.ThingsNearSegment over the pawn model: the pawns near
  // the segment from origin to destination, in the model's walk order.
  std::vector<Thing*> pawns_near_segment(Cell origin, Cell destination, float range, bool behind,
                                         bool infront) const;
  // ThingsTrackingModel.ThingsInRangeOf over the pawn, weapon and
  // ammunition models (GenClosest.PawnsInRange, WeaponsInRange and
  // AmmoInRange).
  std::vector<Thing*> pawns_in_range_of(Cell cell, float range) const;
  std::vector<Thing*> weapons_in_range_of(Cell cell, float range) const;
  std::vector<Thing*> ammo_in_range_of(Cell cell, float range) const;

  // The pawn model's array, for tests.
  std::vector<const Thing*> sorted_pawns() const;

  // The category model the def's things join (the constructor's last
  // assignment among the kept models), None for a def no kept model takes.
  // ThingsTracker.IsValidTrackableDef refuses buildings, projectiles, plants,
  // motes, filth, gas, ethereal things, psychic emitters and attachments,
  // none of which is a pawn, a weapon or a round; its quirk of marking the
  // ThingDefs whose index is below the count of FleckDefs invalid (it indexes
  // one array with both def types' indices) reaches only turret guns and
  // early items, which a fight never spawns loose (the first pawn or round
  // def of the Combat Extended pack set comes far after).
  static Category category(const ThingDef& def);
  // Whether the pawn model takes things of the def.
  static bool tracks(const Thing& thing);

 private:
  // CombatExtended.Utilities.ThingsTrackingModel: the sorted array and its
  // index.
  class Model {
   public:
    void register_thing(Thing& thing, int ticks_game);
    void position_changed(Thing& thing, int ticks_game);
    void deregister(Thing& thing);
    std::vector<Thing*> things_in_range_of(Cell cell, float range) const;
    std::vector<Thing*> things_near_segment(Cell origin, Cell destination, float range, bool behind,
                                            bool infront) const;
    std::vector<const Thing*> sorted() const;

   private:
    // ThingsTrackingModel.ThingPositionInfo: the thing and its registration
    // tick.
    struct Entry {
      Thing* thing = nullptr;
      int created_on = 0;
    };

    void remove_clean(std::size_t index);
    void swap_entries(std::size_t a, std::size_t b);

    std::vector<Entry> sorted_;
    // indexByThing, by thing id; only looked up, never iterated.
    std::unordered_map<ThingId, std::size_t> index_by_thing_;
  };

  Model* model_for(const Thing& thing);

  Model pawns_;
  Model weapons_;
  Model ammo_;
};

}  // namespace rwsim
