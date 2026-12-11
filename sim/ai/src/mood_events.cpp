// The memories a fight's events give (ai/needs.hpp):
// PawnDiedOrDownedThoughtsUtility.TryGiveThoughts for a death,
// Pawn.UpdatePyroVerbThought and the traversed terrain's thought of
// Pawn_MindState.MindStateTickInterval.

#include <vector>

#include "needs_internal.hpp"
#include "rwsim/ai/needs.hpp"
#include "rwsim/combat/combat.hpp"
#include "rwsim/core/gen_hash.hpp"
#include "rwsim/data/damage_defs.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/need_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/world/faction.hpp"
#include "rwsim/world/gen_grid.hpp"
#include "rwsim/world/gen_radial.hpp"
#include "rwsim/world/gen_sight.hpp"
#include "rwsim/world/hostility.hpp"
#include "rwsim/world/invisibility.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/map_pawns.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim {

namespace {

using namespace needs;

// ThoughtUtility.Witnessed's reach.
constexpr float kWitnessRadius = 12.0f;
// Pawn_MindState.MindStateTickInterval's thought check and
// CanGainGainThoughtNow's swim window.
constexpr int kThoughtCheckInterval = 120;

// IndividualThoughtToAdd: the memory to gain, the pawn that gains it and the
// pawn it is about.
struct IndividualThought {
  const ThoughtDef* def;
  Pawn* add_to;
  const Pawn* other_pawn;
};

// Pawn.IsWorldPawn: a living pawn that is neither spawned nor held by a
// spawned thing has left the map.
bool is_world_pawn(const Pawn& pawn) { return !pawn.spawned_or_any_parent_spawned(); }

// PawnUtility.ShouldGetThoughtAbout (no pawn of a fight is subhuman).
bool should_get_thought_about(const Pawn& pawn, const Pawn& subject) {
  if (pawn.faction != subject.faction) return !is_world_pawn(subject) && !is_world_pawn(pawn);
  return true;
}

// ThoughtUtility.Witnessed for a living pawn of the map (no caravans).
bool witnessed(const World& world, const Pawn& observer, const Pawn& victim) {
  if (!combat::awake(world, observer) || biologically_or_artificially_blind(world, observer)) return false;
  if (!victim.spawned || !observer.spawned) return false;
  if (!observer.position.in_hor_dist_of(victim.position, kWitnessRadius)) return false;
  return gen_sight::line_of_sight(victim.position, observer.position, world.map());
}

bool faction_hostile_to(const World& world, FactionId a, FactionId b) {
  return hostile_to(world.find_faction(a), world.find_faction(b));
}

bool of_player(const World& world, FactionId faction) {
  const Faction* player = world.player_faction();
  return player != nullptr && faction != kNoFaction && faction == player->id;
}

// PawnDiedOrDownedThoughtsUtility.AppendThoughts_ForHumanlike for a death.
void append_thoughts_for_humanlike(World& world, Pawn& victim, const DamageInfo* dinfo,
                                   std::vector<IndividualThought>& out) {
  const MoodDefs& defs = MoodDefs::of(world.pack());
  const bool execution = dinfo != nullptr && dinfo->def != nullptr && dinfo->def->execution;
  if (dinfo != nullptr && dinfo->def != nullptr && health::external_violence_for(*dinfo->def, victim) &&
      dinfo->instigator != nullptr) {
    if (Pawn* killer = as_pawn(*dinfo->instigator); killer != nullptr && !killer->dead() &&
                                                      killer->ai.needs.mood.has_value() && humanlike(*killer) &&
                                                      killer != &victim && should_get_thought_about(*killer, victim)) {
      out.push_back({&defs.killed_humanlike_bloodlust, killer, nullptr});
      // PawnUtility.IsFactionLeader: the factions of a fight have no leader
      // (Faction.leader is the world's), so DefeatedHostileFactionLeader
      // never follows.
      if (developmental_stage(victim) != DevelopmentalStage::Adult &&
          developmental_stage(*killer) == DevelopmentalStage::Adult) {
        out.push_back({&defs.killed_child, killer, &victim});
      }
    }
  }
  if (execution) return;
  // PawnsFinder.AllMapsCaravansAndTravellingTransporters_Alive: the map's
  // pawns, spawned then held, the victim among them until SetDead.
  for (Pawn* item : world.map().map_pawns().all_pawns()) {
    if (item == &victim || item->dead() || !item->ai.needs.mood.has_value() ||
        !should_get_thought_about(*item, victim)) {
      continue;
    }
    // A social fight with the victim is outside a fight's mental states.
    if (witnessed(world, *item, victim)) {
      // Pawn.IsQuestLodger: no pawn of a fight is one.
      if (item->faction == victim.faction && !victim.is_slave()) {
        out.push_back({&defs.witnessed_death_ally, item, nullptr});
      } else if (victim.faction == kNoFaction || !faction_hostile_to(world, victim.faction, item->faction) ||
                 victim.is_slave()) {
        out.push_back({&defs.witnessed_death_non_ally, item, nullptr});
      }
      // WitnessedDeathFamily needs Pawn_RelationsTracker.FamilyByBlood:
      // relations are out of scope.
      out.push_back({&defs.witnessed_death_bloodlust, item, nullptr});
    } else if (of_player(world, victim.faction) && victim.faction == item->faction &&
               victim.host_faction != item->faction && !victim.is_slave()) {
      out.push_back({&defs.know_colonist_died, item, &victim});
    }
  }
  // A guilty victim (Pawn_GuiltTracker) ends here; the thoughts after it are
  // for banishment and loss, not a death.
}

// Pawn.UpdatePyroVerbThought's IsValidPyroThoughtTarget.
bool valid_pyro_thought_target(const World& world, const Thing& thing) {
  const Pawn* pawn = as_pawn(thing);
  if (pawn == nullptr || pawn->downed() || is_psychologically_invisible(world, *pawn) || gen_grid::fogged(*pawn)) {
    return false;
  }
  return hostile_to(world, *pawn, world.player_faction());
}

}  // namespace

void try_give_died_thoughts(World& world, Pawn& victim, const DamageInfo* dinfo) {
  // PawnGenerator.IsBeingGenerated and wasLeftBehindStartingPawn: neither in
  // a fight. GetThoughts: the humanlike's thoughts; its relations' thoughts
  // (family, friends, rivals, bonds; Pawn_RelationsTracker.everSeenByPlayer)
  // are out of scope.
  std::vector<IndividualThought> thoughts;
  if (humanlike(victim)) append_thoughts_for_humanlike(world, victim, dinfo, thoughts);
  // IndividualThoughtToAdd.Add, in order.
  for (const IndividualThought& thought : thoughts) {
    if (thought.add_to->ai.needs.mood.has_value()) {
      try_gain_memory(world, *thought.add_to, *thought.def, thought.other_pawn);
    }
  }
  // The colony-wide thoughts are for banishment, loss and denied joining; a
  // prisoner's death records history events (out of scope).
}

void update_pyro_verb_thought(World& world, Pawn& pawn, VerbRef verb, const LocalTarget& target) {
  const MoodDefs& defs = MoodDefs::of(world.pack());
  if (!humanlike(pawn) || !has_trait(pawn, defs.pyromaniac) || !combat::verb_is_incendiary(world, pawn, verb)) return;
  if (target.thing != nullptr && as_pawn(*target.thing) != nullptr && target.thing->spawned &&
      valid_pyro_thought_target(world, *target.thing)) {
    try_gain_memory(world, pawn, defs.pyro_used);
    return;
  }
  const std::optional<combat::VerbInfo> info = combat::verb_info(world, pawn, verb, target);
  if (!info) return;
  const Map& map = world.map();
  // GenRadial.RadialCellsAround the target's cell within the verb's
  // EffectiveRange: a memory for each cell that holds a valid target (the
  // break leaves only the cell's thing list).
  for (const Cell cell : gen_radial::radial_cells_around(target.cell_of(), info->effective_range, true)) {
    if (!cell.in_bounds(map.size())) continue;
    for (const Thing* thing : map.thing_grid().things_at(cell)) {
      if (valid_pyro_thought_target(world, *thing)) {
        try_gain_memory(world, pawn, defs.pyro_used);
        break;
      }
    }
  }
}

void mind_state_thoughts_interval(World& world, Pawn& pawn, int delta) {
  if (!pawn.spawned || !race_props(pawn).is_flesh() || !pawn.ai.needs.mood.has_value() ||
      !gen::is_hash_interval_tick(world.tick(), pawn.id, kThoughtCheckInterval, delta)) {
    return;
  }
  const TerrainDef& terrain = gen_grid::get_terrain(pawn.position, world.map());
  // CanGainGainThoughtNow: SoakingWet waits 7500 ticks after a swim, and no
  // pawn of a fight swims (JobDriver_GoSwimming is recreation).
  if (terrain.traversed_thought != nullptr) try_gain_memory_fast(world, pawn, *terrain.traversed_thought);
  // WeatherManager.CurWeatherLerped's weatherThought: no weather is in effect
  // on the sim's map (Clear has none). The rot stink tick: no fight makes
  // rot stink.
}

}  // namespace rwsim
