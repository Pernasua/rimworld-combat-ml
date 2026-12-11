#include "rwsim/scenario/lords.hpp"

#include <stdexcept>
#include <string>

#include "rwsim/ai/ai_context.hpp"
#include "rwsim/ai/lord_jobs.hpp"
#include "rwsim/core/rng.hpp"
#include "rwsim/data/faction_defs.hpp"
#include "rwsim/scenario/placement.hpp"
#include "rwsim/world/faction.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim::scenario {

std::unique_ptr<LordJob> make_raid_lord_job(const World& world, RaidStrategy strategy, const Faction& faction,
                                            bool can_timeout_or_flee, std::optional<Cell> stage_cell, int raid_seed) {
  if (strategy == RaidStrategy::StageThenAttack) {
    if (!stage_cell.has_value()) {
      throw std::invalid_argument("a staging raid needs a stage cell: RCellFinder.FindSiegePositionFrom is deferred");
    }
    return std::make_unique<LordJob_StageThenAttack>(faction, *stage_cell, raid_seed, true, false, false);
  }
  if (!hostile_to(&faction, world.player_faction())) {
    throw std::invalid_argument("faction " + faction.def->def_name +
                                " is not hostile to the player: LordJob_AssistColony is deferred");
  }
  return std::make_unique<LordJob_AssaultColony>(&faction, false, can_timeout_or_flee, false, false, false);
}

std::vector<LordId> make_raid_lords(World& world, AiContext& ctx, RaidStrategy strategy, const Faction& faction,
                                    std::span<Pawn* const> pawns, const std::vector<int>& pawn_groups,
                                    bool can_timeout_or_flee, std::optional<Cell> stage_cell, Rand& rand) {
  const int raid_seed = rand.next_int();
  std::vector<LordId> lords;
  for (const std::vector<int>& group : split_into_groups(static_cast<int>(pawns.size()), pawn_groups)) {
    std::vector<Pawn*> members;
    for (const int p : group) members.push_back(pawns[static_cast<std::size_t>(p)]);
    lords.push_back(make_lord(world, ctx, faction,
                              make_raid_lord_job(world, strategy, faction, can_timeout_or_flee, stage_cell, raid_seed),
                              members));
  }
  return lords;
}

LordId make_defend_point_lord(World& world, AiContext& ctx, const Faction& faction, Cell point,
                              std::span<Pawn* const> pawns) {
  return make_lord(world, ctx, faction, std::make_unique<LordJob_DefendPoint>(point), pawns);
}

LordId make_exit_map_best_lord(World& world, AiContext& ctx, const Faction& faction, std::span<Pawn* const> pawns) {
  return make_lord(world, ctx, faction, std::make_unique<LordJob_ExitMapBest>(), pawns);
}

}  // namespace rwsim::scenario
