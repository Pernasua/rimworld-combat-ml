#include "rwsim/ai/pawn_util.hpp"

#include <algorithm>
#include <cstdlib>
#include <stdexcept>

#include "rwsim/ai/ai_context.hpp"
#include "rwsim/ai/lord.hpp"
#include "rwsim/ai/mind_state.hpp"
#include "rwsim/ai/rng_purposes.hpp"
#include "rwsim/combat/ce_ammo.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/job_defs.hpp"
#include "rwsim/data/hediff_defs.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/stats/stat_def_of.hpp"
#include "rwsim/world/faction.hpp"
#include "rwsim/world/forbiddable.hpp"
#include "rwsim/world/gen_place.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/path_follower.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/stat_source.hpp"
#include "rwsim/world/thing_lifecycle.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim {

namespace {

// CE's Harmony_ThingOwner patches after a pawn's inventory or carry tracker
// gained or lost a thing: CompInventory.UpdateInventory.
void update_ce_inventory(World& world, Pawn& pawn) {
  if (world.ruleset() == Ruleset::CombatExtended && combat::ce::has_inventory(pawn)) {
    combat::ce::update_inventory(world, pawn);
  }
}

}  // namespace

Rand& pawn_rand(World& world, Pawn& pawn) {
  if (!pawn.ai.rand.has_value() || pawn.ai.rand_tick != world.tick()) {
    pawn.ai.rand.emplace(world.rand(rng_purpose::kAiPawn, pawn.id, 0));
    pawn.ai.rand_tick = world.tick();
  }
  return *pawn.ai.rand;
}

bool pawn_can_reach(const Pawn& pawn, LocalTarget dest, PathEndMode end_mode, Danger max_danger, bool can_bash_doors,
                    bool can_bash_fences, TraverseMode mode) {
  if (!pawn.spawned) return false;
  const TraverseParms parms =
      TraverseParms::for_pawn(pawn.map->world(), pawn, max_danger, mode, can_bash_doors, false, can_bash_fences);
  return pawn.map->reachability().can_reach(pawn.position, dest, end_mode, parms);
}

bool pawn_can_reach_immediate(const Pawn& pawn, LocalTarget dest, PathEndMode end_mode) {
  return can_reach_immediate(pawn, dest, end_mode);
}

void pather_start_path(World& world, Pawn& pawn, LocalTarget dest, PathEndMode end_mode) {
  start_path(world, pawn, dest, end_mode);
}

bool is_exit_cell(const World&, Cell) { return false; }

void pawn_exit_map(World& world, AiContext& ctx, Pawn& pawn) {
  lord_notify_pawn_lost(world, ctx, pawn, PawnLostCondition::ExitedMap);
  // The carried thing goes with the pawn: a pawn of its own faction is
  // taken out of its hands and leaves the map too (a pawn of another faction
  // is kidnapped, deferred with kidnapping); anything else is destroyed.
  if (pawn.carried != nullptr) {
    if (Pawn* carried = as_pawn(*pawn.carried)) {
      if (pawn.faction != kNoFaction && pawn.faction != carried->faction) {
        throw std::logic_error(describe(pawn) + " leaves the map carrying " + describe(*carried) +
                               " of another faction (KidnappedPawnsTracker.Kidnap), which is deferred with kidnapping");
      }
      pawn.carried = nullptr;
      carried->holder = nullptr;
      update_ce_inventory(world, pawn);
      pawn_exit_map(world, ctx, *carried);
    } else {
      destroy(world, *pawn.carried);
    }
  }
  // DeSpawnOrDeselect: a carried pawn leaving with its carrier is not spawned.
  if (pawn.spawned) despawn(world, pawn);
  clear_mind(world, ctx, pawn);
}

Thing* take_from_inventory_to_carrier(World& world, Pawn& pawn, Thing& item, int count) {
  const auto slot = std::ranges::find(pawn.inventory, &item);
  if (slot == pawn.inventory.end()) throw std::logic_error(describe(item) + " is not in the inventory of " + describe(pawn));
  // ThingOwner.TryTransferToContainer: nothing moves for a count of 0 or less.
  if (count <= 0) return nullptr;
  if (pawn.carried != nullptr) throw std::logic_error(describe(pawn) + " already carries a thing");
  Thing* moved = &item;
  if (count < item.stack_count) {
    // Thing.SplitOff makes the new stack with the next thing id.
    moved = &split_off(world, item, count);
  } else {
    pawn.inventory.erase(slot);
  }
  moved->holder = &pawn;
  pawn.carried = moved;
  update_ce_inventory(world, pawn);
  return moved;
}

void return_carried_to_inventory(World& world, Pawn& pawn) {
  Thing* carried = pawn.carried;
  if (carried == nullptr) return;
  pawn.carried = nullptr;
  // ThingOwner.TryAdd merges into a stack of the same def and stuff
  // (Thing.TryAbsorbStack destroys the absorbed thing).
  for (Thing* held : pawn.inventory) {
    if (held->def == carried->def && held->stuff == carried->stuff) {
      held->stack_count += carried->stack_count;
      carried->holder = nullptr;
      destroy(world, *carried);
      update_ce_inventory(world, pawn);
      return;
    }
  }
  pawn.inventory.push_back(carried);
  update_ce_inventory(world, pawn);
}

Thing* transfer_inventory_thing(World& world, Pawn& holder, Thing& item, Pawn& taker, int count) {
  if (std::ranges::find(holder.inventory, &item) == holder.inventory.end()) {
    throw std::logic_error("Can't transfer " + describe(item) + " because it's not in the inventory of " +
                           describe(holder));
  }
  if (&holder == &taker && count > 0) return &item;
  // ThingOwner.CanAcceptAnyOf: an inventory takes any count.
  if (count <= 0) return nullptr;
  Thing& thing = split_off(world, item, std::min(item.stack_count, count));
  // ThingOwner<Thing>.TryAdd(thing, canMergeWithExistingStacks: true).
  for (std::size_t i = 0; i < taker.inventory.size(); ++i) {
    Thing& stack = *taker.inventory[i];
    if (!can_stack_with(stack, thing)) continue;
    const int num = std::min(thing.stack_count, stack.def->stack_limit - stack.stack_count);
    if (num <= 0) continue;
    Thing& other = split_off(world, thing, num);
    const int before = stack.stack_count;
    try_absorb_stack(world, stack, other, true);
    // NotifyAddedAndMergedWith.
    if (stack.stack_count > before) update_ce_inventory(world, taker);
    if (thing.destroyed || thing.stack_count == 0) return &thing;
  }
  thing.holder = &taker;
  taker.inventory.push_back(&thing);
  // NotifyAdded.
  update_ce_inventory(world, taker);
  return &thing;
}

int max_stack_space_ever(const World& world, const Pawn& pawn, const ThingDef& def) {
  const float capacity = world.stats->stat_value(pawn, stats::StatDefOf::of(world.pack()).carrying_capacity, true);
  return std::min(def.stack_limit, mathf::round_to_int(capacity / def.volume_per_unit()));
}

int available_stack_space(const World& world, const Pawn& pawn, const ThingDef& def) {
  int space = max_stack_space_ever(world, pawn, def);
  if (pawn.carried != nullptr) space -= pawn.carried->stack_count;
  return space;
}

int try_start_carry(World& world, Pawn& pawn, Thing& item, int count) {
  if (pawn.dead() || pawn.downed()) {
    throw std::logic_error("dead or downed " + describe(pawn) + " tried to start carry " + describe(item));
  }
  if (pawn.carried != nullptr && !can_stack_with(*pawn.carried, item)) {
    throw std::logic_error(describe(pawn) + " carries " + describe(*pawn.carried) + " and starts to carry " +
                           describe(item) + ", which does not stack with it: the stack the carry tracker then loses "
                                            "is not ported");
  }
  count = std::min(count, available_stack_space(world, pawn, *item.def));
  count = std::min(count, item.stack_count);
  // ThingOwner.TryAdd(thing, count): the split-off thing joins the empty
  // carry tracker whole, or merges into the stack the pawn carries
  // (Thing.TryAbsorbStack; AvailableStackSpace kept it within the stack
  // limit). CompInventory leaves carried things out of its sums, so CE's
  // update after it changes nothing.
  Thing& piece = split_off(world, item, count);
  if (pawn.carried != nullptr) {
    try_absorb_stack(world, *pawn.carried, piece, true);
    return count;
  }
  piece.holder = &pawn;
  pawn.carried = &piece;
  return count;
}

bool of_player(const World& world, const Pawn& pawn) {
  const Faction* faction = world.find_faction(pawn.faction);
  return faction != nullptr && is_player(*faction);
}

bool try_drop_carried_thing(World& world, Pawn& pawn, Cell drop_loc,
                            const std::function<bool(Cell)>& near_place_validator) {
  Thing* carried = pawn.carried;
  if (carried == nullptr) throw std::logic_error(describe(pawn) + " tried to drop a carried thing but carries none");
  // A pawn Pawn.Kill drops its carried thing for lies in its corpse in the
  // game (MapHeld); the sim makes none, so the dead pawn passes.
  if (!pawn.spawned_or_any_parent_spawned() && !pawn.dead()) {
    throw std::logic_error("Dropped " + describe(*carried) + " in a null map");
  }
  // ThingOwner.TryDrop: the thing stays held while GenPlace places it;
  // GenSpawn.Spawn and Thing.Destroy (a merge) take it out of the hands, so
  // ThingOwner.Remove finds nothing left to remove.
  Thing* resulting = nullptr;
  if (!try_drop_spawn(world, *carried, drop_loc, ThingPlaceMode::Near, &resulting, {}, near_place_validator)) {
    return false;
  }
  const Faction* faction = world.find_faction(pawn.faction);
  if (resulting != nullptr && faction != nullptr && hostile_to(faction, world.player_faction())) {
    set_forbidden(*resulting, true);
  }
  return true;
}

const JobDef& job_def(const World& world, std::string_view name) { return world.pack().get<JobDef>(name); }

const MentalStateDef& mental_state_def(const World& world, std::string_view name) {
  return world.pack().get<MentalStateDef>(name);
}

bool is_tick_interval_delta(const World& world, int offset, int period, int delta) {
  return std::abs(world.tick() + offset) % period < delta;
}

bool deathresting(const World& world, const Pawn& pawn) {
  return health::has_hediff(pawn, world.pack().get<HediffDef>("Deathrest"));
}

bool is_teetotaler(const Pawn& pawn) {
  // TraitSet.DegreeOfTrait: the first unsuppressed DrugDesire trait.
  for (const TraitRecord& trait : pawn.traits) {
    if (trait.def->def_name == "DrugDesire" && !trait.suppressed) return trait.degree < 0;
  }
  return false;
}

}  // namespace rwsim
