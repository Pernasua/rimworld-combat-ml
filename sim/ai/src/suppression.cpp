// Combat Extended's reactions to suppression (ai/suppression.hpp):
// SuppressionUtility.GetRunForCoverJob with GetCoverPositionFrom,
// GetCellCoverRatingForPawn, CalculateShieldRating, IsOccupiedByEnemies and
// GetCoverRating, and CompSuppressable.AddSuppression's reaction.

#include "rwsim/ai/suppression.hpp"

#include <algorithm>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

#include "rwsim/ai/ai_context.hpp"
#include "rwsim/ai/job_tracker.hpp"
#include "rwsim/ai/mental_state.hpp"
#include "rwsim/ai/pawn_util.hpp"
#include "rwsim/ai/think_tree.hpp"
#include "rwsim/combat/ce_collision.hpp"
#include "rwsim/combat/ce_lighting.hpp"
#include "rwsim/combat/ce_suppression.hpp"
#include "rwsim/combat/fire.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/job_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/sight/gen_sight.hpp"
#include "rwsim/world/game_null_reference.hpp"
#include "rwsim/world/gen_grid.hpp"
#include "rwsim/world/gen_radial.hpp"
#include "rwsim/world/gen_sight.hpp"
#include "rwsim/world/hostility.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/region.hpp"
#include "rwsim/world/region_grid.hpp"
#include "rwsim/world/thing_class.hpp"
#include "rwsim/world/world.hpp"
#include "think_internal.hpp"

namespace rwsim {

namespace {

// SuppressionUtility's constants: maxCoverDist, linearDangerAmountFactor,
// squaredDangerAmountFactor, pathCostFactor, obstaclePathCostFactor and
// distanceFromThreatFactor.
constexpr float kMaxCoverDist = 10.0f;
constexpr float kLinearDangerAmountFactor = 0.2f;
constexpr float kSquaredDangerAmountFactor = 0.01f;
constexpr float kPathCostFactor = 2.0f;
constexpr float kObstaclePathCostFactor = 2.0f;
constexpr float kDistanceFromThreatFactor = 0.5f;
// The rating of a cell the pawn cannot use.
constexpr float kInvalidRating = -1000.0f;

// `thing is Gas` (CE's black smoke, a Gas thing): the sim makes no Gas thing
// (the class table refuses the class), so no cover is one.
bool is_gas(const Thing& thing) { return is_a(thing, "Gas"); }
bool is_plant_class(const Thing& thing) { return is_a(thing, "Plant"); }

// CE_Utility.ToVec3Gridified: the vector scaled so its larger horizontal
// component of the normalized vector is 1, unchanged when that is 0.6 or less.
Vector3 to_vec3_gridified(Vector3 v) {
  const Vector3 n = v.normalized();
  const float factor = mathf::max(mathf::abs(n.x), mathf::abs(n.z));
  if (factor <= 0.6f) return v;
  return Vector3(v.x / factor, v.y, v.z / factor);
}

// SuppressionUtility.GetCoverRating: smoke 0.2, a plant 0.45 of its fill,
// anything else 0.
float cover_rating(const Thing& cover) {
  if (is_gas(cover)) return 0.2f;
  if (cover.def->category == ThingCategory::Plant) return 0.45f * cover.def->fill_percent;
  return 0.0f;
}

// GenSightCE.PartialLineOfSights(map, source, target): the cells on the line
// from the source to a quarter of the way to the target, up to the first
// cover of full fillage.
std::vector<Cell> partial_line_of_sights(const Map& map, Cell source, Cell target) {
  const Cell quarter(static_cast<int>(static_cast<float>(source.x * 3 + target.x) / 4.0f),
                     static_cast<int>(static_cast<float>(source.z * 3 + target.z) / 4.0f));
  std::vector<Cell> cells;
  for (const Cell cell : gen_sight::points_on_line_of_sight(source, quarter)) {
    const Thing* cover = gen_grid::get_cover(cell, map);
    if (cover != nullptr && cover->def->fillage() == FillCategory::Full) break;
    cells.push_back(cell);
  }
  return cells;
}

// SuppressionUtility.IsOccupiedByEnemies: a thing hostile to the pawn on a
// cell of the zone.
bool is_occupied_by_enemies(const World& world, const std::vector<Cell>& zone, const Pawn& pawn) {
  const Map& map = world.map();
  for (const Cell cell : zone) {
    for (const Thing* thing : gen_grid::get_thing_list(cell, map)) {
      if (hostile_to(world, *thing, pawn)) return true;
    }
  }
  return false;
}

// SuppressionUtility.CalculateShieldRating: 15 for each projectile shield
// zone holding the cell with no enemy inside.
float shield_rating(const World& world, Cell cell, const Pawn& pawn) {
  int rating = 0;
  for (const std::vector<Cell>& zone : combat::ce::interceptor_zones_for(world, pawn)) {
    if (std::ranges::find(zone, cell) == zone.end()) continue;
    if (!is_occupied_by_enemies(world, zone, pawn)) rating += 15;
  }
  return static_cast<float>(rating);
}

// SuppressionUtility.GetCellCoverRatingForPawn.
float cell_cover_rating(World& world, Pawn& pawn, Cell cell, Cell shooter_pos) {
  const Map& map = world.map();
  // ReservationUtility.CanReserveAndReach: the physical reservation always
  // holds (docs/ARCHITECTURE.md, Approximations (ai)).
  if (!gen_grid::standable(cell, map) || !pawn_can_reach(pawn, LocalTarget(cell), PathEndMode::OnCell, Danger::Deadly) ||
      combat::contains_static_fire(map, cell)) {
    return kInvalidRating;
  }
  // A cell not reachable in a straight walk is no cover.
  for (const Cell path_cell : gen_sight::points_on_line_of_sight(pawn.position, cell)) {
    if (!gen_grid::walkable(path_cell, map)) return kInvalidRating;
  }
  float cell_rating = 0.0f;
  float bonus_cell_rating = 1.0f;
  const float pawn_height_factor = combat::ce::collision_body_factors(world, pawn).y;
  const float pawn_visible_over_cover_fill_percent =
      pawn_height_factor * (1.0f - combat::ce::kBodyRegionMiddleHeight) + 0.01f;
  const float pawn_lowest_crouch_fill_percent =
      pawn_height_factor * combat::ce::kBodyRegionBottomHeight + pawn_visible_over_cover_fill_percent;
  float pawn_crouch_fill_percent = pawn_lowest_crouch_fill_percent;
  const Vector3 cover_vec = (shooter_pos - cell).to_vector3().normalized();
  // Line of sight weighs most.
  if (!gen_sight::line_of_sight(shooter_pos, cell, map)) {
    cell_rating = 20.0f;
  } else {
    // The cover toward the shooter, again with the diagonal first.
    Cell cover_cell = (cell.to_vector3_shifted() + cover_vec).to_cell();
    const Thing* cover = gen_grid::get_cover(cover_cell, map);
    if (cover == nullptr || is_plant_class(*cover) || is_gas(*cover)) {
      cover_cell = (cell.to_vector3_shifted() + to_vec3_gridified(cover_vec)).to_cell();
      cover = gen_grid::get_cover(cover_cell, map);
    }
    if (cover != nullptr) {
      // No one takes cover behind a landmine.
      if (is_a(*cover, "Building_TrapExplosive")) return kInvalidRating;
      if (!(is_plant_class(*cover) || is_gas(*cover))) {
        const float fill = cover->def->fill_percent;
        pawn_crouch_fill_percent = mathf::clamp(fill + pawn_visible_over_cover_fill_percent,
                                                pawn_lowest_crouch_fill_percent, pawn_height_factor);
        const float rating = 1.0f - ((pawn_crouch_fill_percent - fill) / pawn_height_factor);
        cell_rating = mathf::min(rating, 1.0f) * 10.0f;
      }
    }
  }
  for (const Cell pos : partial_line_of_sights(map, cell, shooter_pos)) {
    const Thing* cover = gen_grid::get_cover(pos, map);
    if (cover == nullptr) continue;
    if (!(is_gas(*cover) || is_plant_class(*cover))) {
      // A pawn crouches only beside its cover, so higher cover farther along
      // the line hides it too.
      const float distanced_cover_rating = cover->def->fill_percent / pawn_crouch_fill_percent;
      if (distanced_cover_rating * 10.0f > cell_rating) cell_rating = mathf::min(distanced_cover_rating, 1.0f) * 10.0f;
    } else {
      bonus_cell_rating *= 1.0f - cover_rating(*cover);
    }
  }
  cell_rating += 10.0f - (bonus_cell_rating * 10.0f);
  cell_rating += shield_rating(world, cell, pawn);
  // Danger lowers a cell, less so a well covered one.
  const float danger_amount = combat::ce::danger_at(world, cell) * static_cast<float>(combat::ce::kDangerTicksMax);
  cell_rating -= (danger_amount * kLinearDangerAmountFactor + danger_amount * danger_amount * kSquaredDangerAmountFactor) /
                 (cell_rating + 1.0f);
  if (pawn.position != cell) {
    cell_rating -= combat::ce::combat_glow_at_for(world, shooter_pos, cell) * 5.0f;
    float path_cost = (pawn.position - cell).length_horizontal();
    // Climbing over cover or through a door on the way costs double.
    for (const Cell path_cell : gen_sight::points_on_line_of_sight(pawn.position, cell)) {
      if (!gen_grid::standable(path_cell, map) || gen_grid::get_door(path_cell, map) != nullptr) {
        path_cost *= kObstaclePathCostFactor;
        break;
      }
    }
    cell_rating -= path_cost * kPathCostFactor;
    // Moving away from the threat is preferred.
    cell_rating += ((cell - shooter_pos).length_horizontal() - (pawn.position - shooter_pos).length_horizontal()) *
                   kDistanceFromThreatFactor;
  }
  // Settings.DebugDisplayCellCoverRating (off) flashes the cell.
  return cell_rating;
}

// SuppressionUtility.GetCoverPositionFrom: the pawn's own cell unless it
// rates 0 or less, then the best rated cell within maxDist whose region is
// the pawn's, a neighbour of it or a neighbour of one.
bool cover_position_from(World& world, Pawn& pawn, Cell from_position, float max_dist, Cell& cover_position) {
  const Map& map = world.map();
  Cell best_pos = pawn.position;
  float best_rating = cell_cover_rating(world, pawn, pawn.position, from_position);
  if (best_rating <= 0.0f) {
    const Region* pawn_region = region_at(pawn.position, map);
    if (pawn_region == nullptr) {
      // The game dereferences the null region (NullReferenceException).
      throw GameNullReference("SuppressionUtility.GetCoverPositionFrom: " + describe(pawn) + " stands in no region");
    }
    std::vector<const Region*> adjacent;
    pawn_region->for_each_neighbor([&](const Region& region) { adjacent.push_back(&region); });
    adjacent.push_back(pawn_region);
    const std::vector<const Region*> first_ring = adjacent;
    for (const Region* region : first_ring) {
      region->for_each_neighbor([&](const Region& neighbor) {
        if (std::ranges::find(adjacent, &neighbor) == adjacent.end()) adjacent.push_back(&neighbor);
      });
    }
    for (const Cell cell : gen_radial::radial_cells_around(pawn.position, max_dist, true)) {
      if (!cell.in_bounds(map.size())) continue;
      // Adjacency keeps the search off the far side of a wall.
      if (std::ranges::find(adjacent, region_at(cell, map)) == adjacent.end()) continue;
      const float rating = cell_cover_rating(world, pawn, cell, from_position);
      if (rating > best_rating) {
        best_rating = rating;
        best_pos = cell;
      }
    }
  }
  cover_position = best_pos;
  return best_rating >= -999.0f && pawn.position != cover_position;
}

// CombatExtended.ThinkNode_ConditionalSuppressed: a pawn with the comp that
// can react to suppression and is suppressed.
class ThinkNode_ConditionalSuppressed final : public ThinkNode_Conditional {
 public:
  bool satisfied(World& world, AiContext&, Pawn& pawn) const override {
    return combat::ce::suppressable(pawn) && combat::ce::can_react_to_suppression(world, pawn) &&
           combat::ce::suppressable_state(pawn).is_suppressed;
  }
};

// CombatExtended.ThinkNode_ConditionalHunkering: a pawn with the comp that can
// react to suppression and hunkers.
class ThinkNode_ConditionalHunkering final : public ThinkNode_Conditional {
 public:
  bool satisfied(World& world, AiContext&, Pawn& pawn) const override {
    return combat::ce::suppressable(pawn) && combat::ce::can_react_to_suppression(world, pawn) &&
           combat::ce::is_hunkering(world, pawn);
  }
};

// CombatExtended.JobGiver_ReactToSuppression: for a pawn with the comp, the
// run-for-cover job, else HunkerDown at the pawn (checkOverrideOnExpire)
// while it hunkers. Its smoke screen is commented out in CE.
class JobGiver_ReactToSuppression final : public ThinkNode_JobGiver {
 public:
  std::optional<Job> try_give_job(World& world, AiContext& ctx, Pawn& pawn) const override {
    if (!combat::ce::suppressable(pawn)) return std::nullopt;
    std::optional<Job> react = get_run_for_cover_job(world, ctx, pawn);
    if (!react.has_value() && combat::ce::is_hunkering(world, pawn)) {
      Job job = make_job(ctx, combat::ce::SuppressionDefOf::of(world.pack()).hunker_down, LocalTarget(&pawn));
      job.check_override_on_expire = true;
      return job;
    }
    // The lessons are tutorials.
    return react;
  }
};

// CombatExtended.JobGiver_HunkerDown: HunkerDown at the pawn, unless its cell
// is neither standable nor on fire (CE's own test).
class JobGiver_HunkerDown final : public ThinkNode_JobGiver {
 public:
  std::optional<Job> try_give_job(World& world, AiContext& ctx, Pawn& pawn) const override {
    const Map& map = *pawn.map;
    if (!gen_grid::standable(pawn.position, map) && !combat::contains_static_fire(map, pawn.position)) {
      return std::nullopt;
    }
    return make_job(ctx, combat::ce::SuppressionDefOf::of(world.pack()).hunker_down, LocalTarget(&pawn));
  }
};

template <class Node>
std::unique_ptr<ThinkNode> conditional(ThinkNodeFields& fields, ThinkTreeBuilder&) {
  auto node = std::make_unique<Node>();
  node->invert = fields.boolean("invert", false);
  return node;
}

// ThinkNode_JobGiver's report text fields, which the sim does not keep.
template <class Node>
std::unique_ptr<ThinkNode> job_giver(ThinkNodeFields& fields, ThinkTreeBuilder&) {
  static_cast<void>(fields.string("reportStringOverride"));
  static_cast<void>(fields.string("crawlingReportStringOverride"));
  return std::make_unique<Node>();
}

}  // namespace

void add_suppression_think_node_factories(std::map<std::string, ThinkNodeFactory, std::less<>>& table) {
  table["ThinkNode_ConditionalSuppressed"] = &conditional<ThinkNode_ConditionalSuppressed>;
  table["ThinkNode_ConditionalHunkering"] = &conditional<ThinkNode_ConditionalHunkering>;
  table["JobGiver_ReactToSuppression"] = &job_giver<JobGiver_ReactToSuppression>;
  table["JobGiver_HunkerDown"] = &job_giver<JobGiver_HunkerDown>;
}

std::optional<Job> get_run_for_cover_job(World& world, AiContext& ctx, Pawn& pawn) {
  if (!combat::ce::suppressable(pawn)) return std::nullopt;
  Cell cover_position;
  if (!cover_position_from(world, pawn, combat::ce::suppressable_state(pawn).suppressor_loc, kMaxCoverDist,
                           cover_position)) {
    return std::nullopt;
  }
  if (pawn.position == cover_position) return std::nullopt;
  Job job = make_job(ctx, combat::ce::SuppressionDefOf::of(world.pack()).run_for_cover, LocalTarget(cover_position));
  job.locomotion_urgency = LocomotionUrgency::Sprint;
  job.player_forced = true;
  return job;
}

bool ai_on_suppression_reaction(World& world, AiContext& ctx, Pawn& pawn) {
  const combat::ce::SuppressionDefOf& defs = combat::ce::SuppressionDefOf::of(world.pack());
  const JobDef* cur_def = cur_job_def(pawn);
  std::optional<Job> react;
  // Settings.suppressionCausesRunning (on) runs every pawn the game's AI
  // drives for cover; a pawn an insert drives moves as its controller says.
  if (ctx.trees == nullptr || !ctx.trees->externally_driven(world, ctx, pawn)) {
    react = get_run_for_cover_job(world, ctx, pawn);
  }
  if (!react.has_value() && combat::ce::is_hunkering(world, pawn)) {
    // No cell gives better cover: hunker down (the lesson is a tutorial).
    react = make_job(ctx, defs.hunker_down, LocalTarget(&pawn));
  }
  if (!react.has_value() || react->def == cur_def) return false;
  // The destination claim is made only once the pawn is known not to run for
  // cover already.
  pawn.map->pawn_destination_reservation_manager().reserve(pawn, job_target(*react, TargetIndex::A).cell_of());
  StartJobParams params;
  params.last_job_end_condition = JobCondition::InterruptForced;
  params.resume_cur_job_afterwards = cur_def == &defs.man_turret;
  start_job(world, ctx, pawn, std::move(*react), params);
  return true;
}

void ai_on_suppression_mental_break(World& world, AiContext& ctx, Pawn& pawn, const MentalStateDef& state) {
  try_start_mental_state(world, ctx, pawn, state, MentalStateStart{});
}

}  // namespace rwsim
