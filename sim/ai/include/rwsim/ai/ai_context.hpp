#pragma once

// The ai area's per-simulation state: the think trees every pawn shares, the
// lords, the id counters of the game's UniqueIDsManager that the area draws
// from, and the few values the game keeps in static or map fields that ai
// rules read back. The game owns one AiContext and passes it to every ai
// entry point; tests make their own.
//
// Randomness (docs/ARCHITECTURE.md, ai): pawn-level draws (job expiries,
// think node chances, ThinkNode_PrioritySorter's insertion draws, the
// attack target pick, mental state recovery MTB, the cell searches of the job
// givers) continue the pawn's stream for the tick, rng_purpose::kAiPawn keyed
// by the pawn (pawn_rand). A lord's runtime draws continue the lord's stream
// (lord_rand, rng_purpose::kAiLord); Lord.SetJob's graph draws use the game's
// own generator reseeded with loadID * 193 (SeededRand), as the game does.

#include <array>
#include <memory>
#include <utility>
#include <vector>

#include "rwsim/ai/lord.hpp"
#include "rwsim/core/types.hpp"
#include "rwsim/world/ids.hpp"

namespace rwsim {

class ThinkTrees;

struct AiContext {
  // The resolved think trees (build_think_trees). A pawn without a tree for
  // its race's thinkTreeMain throws from the job tracker when it looks for a
  // job.
  const ThinkTrees* trees = nullptr;
  // During an input replay, recorded StartJob events replace think tree
  // selection. The jobs still run their own drivers and normal game hooks.
  bool replay_recorded_jobs = false;
  // Map.lordManager.lords, in creation order.
  std::vector<std::unique_ptr<Lord>> lords;
  // Lords the manager removed, kept so references held while they were
  // removed stay valid (the C# objects outlive their removal).
  std::vector<std::unique_ptr<Lord>> removed_lords;
  // UniqueIDsManager.GetNextLordID and GetNextJobID.
  LordId next_lord_id = 0;
  int next_job_id = 0;
  // JobUtility.startingErrorRecoverJob, a static in the game.
  bool starting_error_recover_job = false;
  // WealthWatcher.totalHealth and lastCountTick (colony_health_total).
  int wealth_total_health = 0;
  float wealth_last_count_tick = -99999.0f;
  // CastPositionFinder.rangeFromCasterToCellSquared, a static the game sets
  // only for a request with maxRangeFromCaster and reads in every search.
  float cast_position_range_from_caster_to_cell_squared = 0.0f;
  // Toils_Ingest.cardinals and diagonals: GenAdj.CardinalDirections and
  // DiagonalDirections, which TryFindAdjacentIngestionPlaceSpot shuffles in
  // place on each call that finds no eat surface.
  std::array<Cell, 4> ingest_place_cardinals = gen_adj::kCardinalDirections;
  std::array<Cell, 4> ingest_place_diagonals = gen_adj::kDiagonalDirections;
  // The pawns with a controller's carry waiting for its Drop
  // (AiState::carry_order), in the order the carries were ordered:
  // carry_orders_tick looks only at them.
  std::vector<ThingId> carry_orders;
  // CombatExtended.AI.CompOpportunisticSwitch.factionLastFlare, a static
  // keyed by faction (the game's CacheClearComponent empties it with each new
  // game): the tick a pawn of the faction last fired a flare.
  std::vector<std::pair<FactionId, int>> ce_faction_last_flare;
};

}  // namespace rwsim
