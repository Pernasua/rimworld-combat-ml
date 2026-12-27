#include "rwsim/ai/nest.hpp"

#include <memory>
#include <optional>
#include <stdexcept>

#include "rwsim/ai/lord.hpp"
#include "rwsim/ai/rng_purposes.hpp"
#include "rwsim/combat/pawn_flyer.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/job_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/world/cell_finder.hpp"
#include "rwsim/world/gen_grid.hpp"
#include "rwsim/world/gen_sight.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/thing_lifecycle.hpp"
#include "rwsim/world/traverse_parms.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim {
namespace {

class LordToil_WanderNest final : public LordToil {
 public:
  std::string_view class_name() const override { return "LordToil_WanderNest"; }

  void update_all_duties(World& world, AiContext&) override {
    Duty duty;
    duty.def = &world.pack().get<DutyDef>("WanderNest");
    for (Pawn* pawn : lord->owned_pawns) pawn->ai.mind.duty = duty;
  }
};

class LordJob_WanderNest final : public LordJob {
 public:
  std::string_view class_name() const override { return "LordJob_WanderNest"; }

  StateGraph create_graph(World&, AiContext&, SeededRand&) override {
    StateGraph graph;
    graph.add_toil<LordToil_WanderNest>();
    return graph;
  }

  bool should_remove_pawn(const Pawn&, PawnLostCondition reason) const override {
    return reason != PawnLostCondition::Incapped;
  }
};

// CellFinder.TryFindRandomSpawnCellForPawnNear. The larva already occupies
// the root. Try visible, reachable landings first, then a close walk cell.
std::optional<Cell> landing_cell(const Map& map, Cell root, Rand& rand) {
  constexpr int first_radius = 5;
  const bool fogged = gen_grid::fogged(root, map);
  const auto valid = [&](Cell c) {
    return gen_grid::standable(c, map) && (fogged || !gen_grid::fogged(c, map)) &&
           !gen_grid::get_first_pawn(c, map) && gen_sight::line_of_sight(root, c, map, true);
  };
  const auto parms = TraverseParms::for_mode(TraverseMode::NoPassClosedDoors);
  for (int radius : {first_radius, first_radius * 2, first_radius * 4}) {
    auto cell = cell_finder::try_find_random_reachable_nearby_cell(
        root, map, static_cast<float>(radius), parms, valid, {}, rand);
    if (cell) return cell;
  }
  for (int radius = first_radius + 1;; radius *= 2) {
    if (auto cell = cell_finder::try_random_closewalk_cell_near(map, root, radius, rand)) return cell;
    if (radius > map.size().x / 2 && radius > map.size().z / 2) return std::nullopt;
  }
}

}  // namespace

void hatch_larva(World& world, AiContext& ctx, const Thing& sac, const CompProperties_SpawnPawnOnDestroyed& props) {
  if (!world.generate_reinforcement || !props.pawn_kind) {
    throw std::logic_error("CompSpawnLarva needs a pawn kind and the scenario pawn generator");
  }
  Rand rand = world.rand(rng_purpose::kAiHatch, sac.id);
  Pawn& larva = world.generate_reinforcement(world, *props.pawn_kind, sac.faction, SpawnAge::ZeroBiologicalAge, rand);
  // GenSpawn.CheckMoveItemsAside is a no-op for a standable pawn.
  spawn(world, larva, sac.position);
  if (auto cell = landing_cell(world.map(), sac.position, rand)) {
    const auto& flyer = world.pack().get<ThingDef>("PawnFlyer_Stun");
    combat::do_jump(world, larva, LocalTarget(*cell), nullptr, &flyer);
  }

  // CompSpawnLarva.JoinLord excludes player larvae. The destroyed sac
  // cannot supply an existing lord to CompSpawnerPawn.FindLordToJoin.
  const auto* faction = world.find_faction(sac.faction);
  if (!faction || faction == world.player_faction() || props.lord_job.empty()) return;
  if (props.lord_job != "LordJob_WanderNest") {
    throw std::logic_error("CompSpawnLarva cannot assign " + props.lord_job);
  }
  // AddPawn is valid during flight, when the larva is held by its flyer.
  const auto id = make_lord(world, ctx, *faction, std::make_unique<LordJob_WanderNest>(), {});
  find_lord(ctx, id)->add_pawn(world, ctx, larva);
}

}  // namespace rwsim
