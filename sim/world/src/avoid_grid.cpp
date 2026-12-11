#include "rwsim/world/avoid_grid.hpp"

#include <algorithm>
#include <stdexcept>

#include "rwsim/data/faction_defs.hpp"
#include "rwsim/data/pawn_kind_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/data/verb_properties.hpp"
#include "rwsim/world/gen_adj.hpp"
#include "rwsim/world/gen_grid.hpp"
#include "rwsim/world/gen_radial.hpp"
#include "rwsim/world/gen_sight.hpp"
#include "rwsim/world/faction.hpp"
#include "rwsim/world/listener.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/thing.hpp"
#include "rwsim/world/thing_class.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim {

namespace {

// AvoidGrid.PrintAvoidGridAroundTurret's weight per turret (Combat Extended's
// transpiler, Harmony_AvoidGrid_PrintAvoidGridAroundTurret, lowers it to 8;
// its own turrets are Building_TurretGunCE, which Regenerate passes over, so
// that reaches only a dangerous Building_TurretGun, none of which the Combat
// Extended pack keeps) and its reach past the gun's range.
constexpr int kTurretAvoidWeight = 45;
constexpr int kCeTurretAvoidWeight = 8;
constexpr float kTurretRangeMargin = 4.0f;

constexpr int kMaxWeight = 255;

bool marks_avoid_grid_dirty(const Building& building) {
  return building.def->building.value().ai_combat_dangerous || !gen_grid::can_be_seen_over(building);
}

const VerbProperties& turret_primary_verb(const Building& turret) {
  const ThingDef* gun = turret.def->building.value().turret_gun_def;
  if (gun == nullptr) throw std::logic_error(describe(turret) + " is a turret without a turretGunDef");
  const auto primary = std::ranges::find_if(gun->verbs, [](const VerbProperties& v) { return v.is_primary; });
  if (primary == gun->verbs.end()) {
    throw std::logic_error("the turret gun " + gun->def_name + " has no primary verb among its verbs");
  }
  return *primary;
}

}  // namespace

AvoidGrid::AvoidGrid(const Map& map)
    : map_(&map), grid_(static_cast<std::size_t>(map.cell_indices().num_grid_cells()), 0) {}

const std::vector<std::uint8_t>& AvoidGrid::grid() {
  if (grid_dirty_) regenerate();
  return grid_;
}

std::uint8_t AvoidGrid::operator[](Cell c) const {
  return grid_.at(static_cast<std::size_t>(map_->cell_indices().cell_to_index(c)));
}

void AvoidGrid::regenerate() {
  grid_dirty_ = false;
  std::ranges::fill(grid_, 0);
  for (const Building* building : map_->lister_buildings().all_buildings_colonist()) {
    if (building->def->building.value().ai_combat_dangerous && is_a(*building, "Building_TurretGun")) {
      print_avoid_grid_around_turret(*building);
    }
  }
  expand_avoid_grid_into_edifices();
}

void AvoidGrid::notify_building_spawned(const Building& building) {
  if (marks_avoid_grid_dirty(building)) grid_dirty_ = true;
}

void AvoidGrid::notify_building_despawned(const Building& building) {
  if (marks_avoid_grid_dirty(building)) grid_dirty_ = true;
}

void AvoidGrid::print_avoid_grid_around_turret(const Building& turret) {
  const VerbProperties& verb = turret_primary_verb(turret);
  // VerbProperties.EffectiveMinRange(allowAdjacentShot: true) is minRange.
  const float min_range = verb.min_range;
  const int end = gen_radial::num_cells_in_radius(verb.range + kTurretRangeMargin);
  const int begin = min_range < 1.0f ? 0 : gen_radial::num_cells_in_radius(min_range);
  const int weight =
      map_->world().ruleset() == Ruleset::CombatExtended ? kCeTurretAvoidWeight : kTurretAvoidWeight;
  for (int i = begin; i < end; ++i) {
    const Cell c = turret.position + gen_radial::radial_pattern()[static_cast<std::size_t>(i)];
    if (c.in_bounds(map_->size()) && gen_grid::walkable_by_normal(c, *map_) &&
        gen_sight::line_of_sight(c, turret.position, *map_, true)) {
      increment_avoid_grid(c, weight);
    }
  }
}

void AvoidGrid::increment_avoid_grid(Cell c, int num) {
  std::uint8_t& weight = grid_.at(static_cast<std::size_t>(map_->cell_indices().cell_to_index(c)));
  weight = static_cast<std::uint8_t>(std::min(kMaxWeight, weight + num));
}

void AvoidGrid::expand_avoid_grid_into_edifices() {
  const CellIndices& indices = map_->cell_indices();
  for (int i = 0; i < indices.num_grid_cells(); ++i) {
    const std::uint8_t weight = grid_[static_cast<std::size_t>(i)];
    if (weight == 0 || map_->edifice_grid()[i] != nullptr) continue;
    for (const Cell offset : gen_adj::kAdjacentCells) {
      const Cell c = indices.index_to_cell(i) + offset;
      if (!c.in_bounds(map_->size()) || gen_grid::get_edifice(c, *map_) == nullptr) continue;
      std::uint8_t& edifice_weight = grid_[static_cast<std::size_t>(indices.cell_to_index(c))];
      edifice_weight = static_cast<std::uint8_t>(std::min<int>(kMaxWeight, std::max(edifice_weight, weight)));
    }
  }
}

bool try_get_avoid_grid(const World& world, const Pawn& pawn, bool only_if_lord_allows) {
  if (!pawn.spawned) return false;
  const Faction* faction = world.find_faction(pawn.faction);
  if (faction == nullptr || !faction->def->can_use_avoid_grid) return false;
  const Faction* player = world.player_faction();
  if (faction == player || player == nullptr || !hostile_to(faction, player)) return false;
  if (pawn.kind_def->can_use_avoid_grid) return true;
  if (only_if_lord_allows) return world.listener != nullptr && world.listener->lord_toil_uses_avoid_grid(world, pawn);
  return true;
}

}  // namespace rwsim
