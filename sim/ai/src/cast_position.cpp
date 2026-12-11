#include "rwsim/ai/cast_position.hpp"

#include <algorithm>
#include <stdexcept>
#include <vector>

#include "rwsim/ai/ai_context.hpp"
#include "rwsim/ai/cell_finders.hpp"
#include "rwsim/ai/pawn_util.hpp"
#include "rwsim/combat/combat.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/faction_defs.hpp"
#include "rwsim/data/pawn_kind_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/data/verb_properties.hpp"
#include "rwsim/sight/cover.hpp"
#include "rwsim/world/avoid_grid.hpp"
#include "rwsim/world/faction.hpp"
#include "rwsim/world/gen_grid.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/pathing.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/thing.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim {

namespace {

// CastPositionFinder.BaseAIPreference, CoverPreferenceFactor and the
// optimal range terms.
constexpr float kBaseAiPreference = 0.3f;
constexpr float kCoverPreferenceFactor = 0.55f;
constexpr float kOptimalRangeFactor = 0.8f;
constexpr float kOptimalRangeFactorImportance = 0.3f;

// Verse.CellLine.
struct CellLine {
  float z_intercept = 0.0f;
  float slope = 0.0f;

  static CellLine between(Cell a, Cell b) {
    const float slope = a.x != b.x ? static_cast<float>(b.z - a.z) / static_cast<float>(b.x - a.x) : 100000000.0f;
    return {static_cast<float>(a.z) - static_cast<float>(a.x) * slope, slope};
  }
  static CellLine through(Cell cell, float slope) {
    return {static_cast<float>(cell.z) - static_cast<float>(cell.x) * slope, slope};
  }
  bool cell_is_above(Cell c) const { return static_cast<float>(c.z) > slope * static_cast<float>(c.x) + z_intercept; }
};

// The search state CastPositionFinder keeps in statics for one search.
class Search {
 public:
  Search(World& world, AiContext& ctx, const CastPositionRequest& req) : world_(world), ctx_(ctx), req_(req) {}

  bool run(Cell& dest);

 private:
  void evaluate_cell(Cell c);
  float cast_position_preference(Cell c);

  World& world_;
  AiContext& ctx_;
  CastPositionRequest req_;
  Pawn* caster_ = nullptr;
  Cell caster_loc_;
  Cell target_loc_;
  float effective_range_ = 0.0f;
  float verb_range_ = 0.0f;
  // CastPositionFinder.inRadiusMark.
  int in_radius_mark_ = 0;
  const std::vector<std::uint8_t>* avoid_grid_ = nullptr;
  // The caster's path grid (Pathing.For(Pawn), which IntVec3.WalkableBy asks
  // for each cell) and Reachability's TraverseParms.For(caster, Danger.Some):
  // nothing a search does changes them, so they are resolved once, the grid
  // at its first use.
  const PathGrid* path_grid_ = nullptr;
  TraverseParms traverse_parms_;
  float range_from_target_ = 0.0f;
  float range_from_target_squared_ = 0.0f;
  float optimal_range_squared_ = 0.0f;
  float max_range_from_caster_squared_ = 0.0f;
  float max_range_from_target_squared_ = 0.0f;
  float max_range_from_locus_squared_ = 0.0f;
  Cell best_spot_ = Cell::invalid();
  float best_spot_pref_ = 0.001f;
};

bool Search::run(Cell& dest) {
  caster_ = req_.caster;
  Pawn& caster = *caster_;
  caster_loc_ = caster.position;
  target_loc_ = req_.target->position;
  traverse_parms_ = TraverseParms::for_pawn(world_, caster, Danger::Some);
  if (try_get_avoid_grid(world_, caster, false)) avoid_grid_ = &caster.map->avoid_grid().grid();
  if (!req_.verb.is_valid()) {
    throw std::logic_error(describe(caster) + " tried to find a casting position without a verb");
  }
  const std::optional<combat::VerbInfo> info = combat::verb_info(world_, caster, req_.verb, LocalTarget::invalid());
  if (!info) throw std::logic_error(describe(caster) + " tried to find a casting position with a verb it lacks");
  effective_range_ = info->effective_range;
  verb_range_ = info->verb_props_range;
  const Map& map = *caster.map;
  if (req_.max_regions > 0) {
    Region* region = region_at(caster_loc_, map);
    if (region == nullptr) throw std::logic_error("TryFindCastPosition requiring region traversal but root region is null");
    Rand& rand = pawn_rand(world_, caster);
    in_radius_mark_ = rand.next_int();
    mark_regions_bfs(*region, req_.max_regions, in_radius_mark_);
    if (req_.max_range_from_locus > 0.01f) {
      const Region* locus_region = region_at(req_.locus, map);
      if (locus_region == nullptr) throw std::logic_error("the cast position locus has no region");
      if (locus_region->mark != in_radius_mark_) {
        in_radius_mark_ = rand.next_int();
        breadth_first_traverse(*region, pass_all, [&](Region& r) {
          r.mark = in_radius_mark_;
          ++req_.max_regions;
          return &r == locus_region;
        });
      }
    }
  }
  CellRect rect = CellRect::whole_map(map.size());
  if (req_.max_range_from_caster > 0.01f) {
    const int range = mathf::ceil_to_int(req_.max_range_from_caster);
    rect = rect.clip_inside_rect(CellRect(caster_loc_.x - range, caster_loc_.z - range, range * 2 + 1, range * 2 + 1));
  }
  const int target_range = mathf::ceil_to_int(req_.max_range_from_target);
  rect = rect.clip_inside_rect(
      CellRect(target_loc_.x - target_range, target_loc_.z - target_range, target_range * 2 + 1, target_range * 2 + 1));
  if (req_.max_range_from_locus > 0.01f) {
    // The game centres the locus box on the target, not the locus.
    const int range = mathf::ceil_to_int(req_.max_range_from_locus);
    rect = rect.clip_inside_rect(CellRect(target_loc_.x - range, target_loc_.z - range, range * 2 + 1, range * 2 + 1));
  }
  max_range_from_caster_squared_ = req_.max_range_from_caster * req_.max_range_from_caster;
  max_range_from_target_squared_ = req_.max_range_from_target * req_.max_range_from_target;
  max_range_from_locus_squared_ = req_.max_range_from_locus * req_.max_range_from_locus;
  range_from_target_ = (caster_loc_ - target_loc_).length_horizontal();
  range_from_target_squared_ = static_cast<float>((caster_loc_ - target_loc_).length_horizontal_squared());
  optimal_range_squared_ = effective_range_ * kOptimalRangeFactor * (verb_range_ * kOptimalRangeFactor);
  if (req_.preferred_cast_position.has_value() && req_.preferred_cast_position->is_valid()) {
    evaluate_cell(*req_.preferred_cast_position);
    if (best_spot_.is_valid() && best_spot_pref_ > 0.001f) {
      dest = *req_.preferred_cast_position;
      return true;
    }
  }
  evaluate_cell(caster_loc_);
  if (static_cast<double>(best_spot_pref_) >= 1.0) {
    dest = caster_loc_;
    return true;
  }
  const float slope = -1.0f / CellLine::between(target_loc_, caster_loc_).slope;
  const CellLine line = CellLine::through(target_loc_, slope);
  const bool caster_above = line.cell_is_above(caster_loc_);
  // CellRect's enumerator: rows bottom to top, each left to right.
  for (int z = rect.min_z; z <= rect.max_z; ++z) {
    for (int x = rect.min_x; x <= rect.max_x; ++x) {
      if (line.cell_is_above(Cell(x, z)) == caster_above) evaluate_cell(Cell(x, z));
    }
  }
  if (best_spot_.is_valid() && best_spot_pref_ > 0.33f) {
    dest = best_spot_;
    return true;
  }
  for (int z = rect.min_z; z <= rect.max_z; ++z) {
    for (int x = rect.min_x; x <= rect.max_x; ++x) {
      if (line.cell_is_above(Cell(x, z)) != caster_above) evaluate_cell(Cell(x, z));
    }
  }
  if (best_spot_.is_valid()) {
    dest = best_spot_;
    return true;
  }
  dest = caster_loc_;
  return false;
}

void Search::evaluate_cell(Cell c) {
  Pawn& caster = *caster_;
  const Map& map = *caster.map;
  if (req_.validator && !req_.validator(c)) return;
  if (max_range_from_target_squared_ > 0.01f && max_range_from_target_squared_ < 250000.0f &&
      static_cast<float>((c - target_loc_).length_horizontal_squared()) > max_range_from_target_squared_) {
    return;
  }
  if (static_cast<double>(max_range_from_locus_squared_) > 0.01 &&
      static_cast<float>((c - req_.locus).length_horizontal_squared()) > max_range_from_locus_squared_) {
    return;
  }
  if (max_range_from_caster_squared_ > 0.01f) {
    ctx_.cast_position_range_from_caster_to_cell_squared =
        static_cast<float>((c - caster_loc_).length_horizontal_squared());
    if (ctx_.cast_position_range_from_caster_to_cell_squared > max_range_from_caster_squared_) return;
  }
  // IntVec3.InAllowedArea: area restrictions are player settings, out of scope.
  if (path_grid_ == nullptr) path_grid_ = &map.pathing().for_pawn(&caster).path_grid;
  if (!path_grid_->walkable(c)) return;
  if (req_.max_regions > 0 && region_at(c, map)->mark != in_radius_mark_) return;
  if (!map.reachability().can_reach(caster_loc_, LocalTarget(c), PathEndMode::OnCell, traverse_parms_)) return;
  float preference = cast_position_preference(c);
  if (avoid_grid_ != nullptr) {
    const std::uint8_t weight = (*avoid_grid_)[static_cast<std::size_t>(map.cell_indices().cell_to_index(c))];
    preference *= mathf::max(0.1f, (37.5f - static_cast<float>(weight)) / 37.5f);
  }
  if (preference < best_spot_pref_) return;
  if (!combat::can_hit_target_from(world_, caster, req_.verb, c, LocalTarget(req_.target))) return;
  if (!map.pawn_destination_reservation_manager().can_reserve(c, caster)) return;
  if (known_danger_at(world_, ctx_, c, caster)) return;
  best_spot_ = c;
  best_spot_pref_ = preference;
}

float Search::cast_position_preference(Cell c) {
  Pawn& caster = *caster_;
  const Map& map = *caster.map;
  bool clear = true;
  for (const Thing* thing : gen_grid::get_thing_list(c, map)) {
    if (const Fire* fire = as_fire(*thing); fire != nullptr && fire->fire.parent == nullptr) return -1.0f;
    if (thing->def->passability == Traversability::PassThroughOnly) clear = false;
  }
  float preference = kBaseAiPreference;
  if (kind_def_of(caster).ai_avoid_cover) preference += 8.0f - total_surrounding_cover_score(c, map);
  if (req_.want_cover_from_target) {
    preference += calculate_overall_block_chance(LocalTarget(c), target_loc_, map) * kCoverPreferenceFactor;
  }
  float distance = (caster_loc_ - c).length_horizontal();
  if (range_from_target_ > 100.0f) {
    distance -= range_from_target_ - 100.0f;
    if (distance < 0.0f) distance = 0.0f;
  }
  preference *= mathf::pow(0.967f, distance);
  float factor = 1.0f;
  const float range_to_cell_squared = static_cast<float>((c - target_loc_).length_horizontal_squared());
  float optimal = mathf::abs(range_to_cell_squared - optimal_range_squared_) / optimal_range_squared_;
  optimal = 1.0f - optimal;
  optimal = 0.7f + kOptimalRangeFactorImportance * optimal;
  factor *= optimal;
  if (range_to_cell_squared < 25.0f) factor *= 0.5f;
  preference *= factor;
  // rangeFromCasterToCellSquared is the value the last search with a
  // maxRangeFromCaster left behind (none of the modelled givers sets one).
  if (ctx_.cast_position_range_from_caster_to_cell_squared > range_from_target_squared_) preference *= 0.4f;
  if (!clear) preference *= 0.4f;
  return preference;
}

}  // namespace

bool try_find_cast_position(World& world, AiContext& ctx, CastPositionRequest request, Cell& dest) {
  Search search(world, ctx, request);
  return search.run(dest);
}

}  // namespace rwsim
