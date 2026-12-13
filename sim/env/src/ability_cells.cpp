#include "rwsim/env/ability_cells.hpp"

#include <algorithm>
#include <tuple>
#include <cmath>
#include <stdexcept>
#include <utility>
#include <vector>

#include "env_internal.hpp"
#include "shared_work.hpp"
#include "rwsim/combat/equipment.hpp"
#include "rwsim/combat/turret.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/common_enums.hpp"
#include "rwsim/env/usable.hpp"
#include "rwsim/world/gen_adj.hpp"
#include "rwsim/world/gen_grid.hpp"
#include "rwsim/world/gen_radial.hpp"
#include "rwsim/world/lister_things.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/path_finder.hpp"
#include "rwsim/world/path_follower.hpp"
#include "rwsim/world/thing_request.hpp"
#include "rwsim/world/thing_utility.hpp"
#include "rwsim/world/mannable.hpp"
#include "rwsim/ai/mannable_jobs.hpp"

namespace rwsim::env {

std::string_view ability_cell_generator_name(AbilityCellGenerator generator) {
  switch (generator) {
    case AbilityCellGenerator::Self: return "self";
    case AbilityCellGenerator::Enemy: return "enemy";
    case AbilityCellGenerator::BesideEnemy: return "beside_enemy";
    case AbilityCellGenerator::Cluster: return "cluster";
    case AbilityCellGenerator::FireLine: return "fire_line";
    case AbilityCellGenerator::BesideAlly: return "beside_ally";
    case AbilityCellGenerator::Choke: return "choke";
    case AbilityCellGenerator::Flank: return "flank";
    case AbilityCellGenerator::BeyondWall: return "beyond_wall";
    case AbilityCellGenerator::Candidate: return "candidate";
    case AbilityCellGenerator::Weapon: return "weapon";
    case AbilityCellGenerator::Mannable: return "mannable";
    case AbilityCellGenerator::Gear: return "gear";
  }
  throw std::logic_error("unknown ability cell generator");
}

void add_ability_cell_needs(const UsableMechanics& mechanics, bool dual, AbilityCellNeeds& needs) {
  using G = AbilityCellGenerator;
  const auto want = [&](std::initializer_list<G> generators) {
    for (const G g : generators) needs.generators |= ability_cell_bit(g);
  };
  if (mechanics.is_weapon_pickup || mechanics.is_pickup_to_inventory) {
    want({G::Weapon});
    return;
  }
  if (mechanics.is_man_turret) {
    want({G::Mannable});
    return;
  }
  if (mechanics.is_wear_apparel || mechanics.is_use_outfit_stand) {
    want({G::Gear});
    return;
  }
  if (mechanics.is_target_turret) needs.turret_targets = true;
  const std::uint16_t effects = mechanics.effects;
  const float effect_radius = mechanics.effect_radius;
  const float range = mechanics.range;
  const auto has = [&](EffectFamily family) { return (effects & effect_bit(family)) != 0; };
  // A carried teammate is dropped where the carrier walks: the Move
  // candidates (cover, retreat, a teammate's side), never beside an enemy.
  if (has(EffectFamily::CarryDowned)) {
    want({G::Candidate});
    return;
  }
  if (dual) {
    want({G::BesideAlly, G::BesideEnemy, G::Candidate});
    return;
  }
  bool known = false;
  if (has(EffectFamily::Damage) || has(EffectFamily::Stun) || has(EffectFamily::Debuff) || has(EffectFamily::Berserk)) {
    want({G::Enemy});
    if (effect_radius > 0.0f) want({G::Cluster});
    known = true;
  }
  if (has(EffectFamily::Smoke)) {
    want({G::Self, G::FireLine, G::Enemy});
    known = true;
  }
  if (has(EffectFamily::Wallraise)) {
    want({G::Choke, G::FireLine});
    known = true;
  }
  if (has(EffectFamily::TeleportOrJump)) {
    want({G::BeyondWall, G::Candidate, G::BesideEnemy});
    needs.jump_range = mathf::max(needs.jump_range, range);
    known = true;
  }
  if (has(EffectFamily::SpawnTurret)) {
    want({G::Flank, G::Candidate});
    known = true;
  }
  if (has(EffectFamily::ShieldBubble) || has(EffectFamily::Buff) || has(EffectFamily::Invisibility) ||
      has(EffectFamily::Firefoam)) {
    want({G::Self, G::BesideAlly});
    known = true;
  }
  if (!known) want({G::Self, G::Enemy});
  needs.area_radius = mathf::max(needs.area_radius, effect_radius);
}

namespace {

using G = AbilityCellGenerator;

// Ranked cells kept per generator, and how many rows of each a round of the
// selection takes before moving on.
constexpr std::size_t kRankedPerGenerator = 6;

struct Threat {
  const Pawn* pawn = nullptr;
  detail::SightView view;
};

struct Turret {
  const StructureInfo* info = nullptr;
  VerbRef verb;
  float range = 0.0f;
};

class CellGeneration {
 public:
  CellGeneration(const DecisionContext& ctx, const Targets& targets, const std::vector<Candidate>& candidates,
                 const AbilityCellNeeds& needs)
      : ctx_(ctx),
        targets_(targets),
        candidates_(candidates),
        needs_(needs),
        world_(*ctx.world),
        map_(ctx.map()),
        me_(*ctx.pawn) {}

  void run(std::vector<AbilityCell>& out);

 private:
  bool wants(G generator) const { return (needs_.generators & ability_cell_bit(generator)) != 0; }
  void add(G generator, Cell c) {
    std::vector<Cell>& list = ranked_[static_cast<std::size_t>(generator)];
    if (!c.in_bounds(map_.size()) || std::ranges::find(list, c) != list.end()) return;
    if (list.size() < kRankedPerGenerator) list.push_back(c);
  }
  // A standable cell no standing pawn but the deciding one occupies.
  bool free_standable(Cell c) const;
  bool occupied(Cell c) const;
  // The free standable cell nearest c within two cells (GenRadial order), or
  // invalid.
  Cell snap(Cell c) const;
  // The free standable 8-way neighbour of c nearest to toward (ties in
  // GenAdj order), or invalid.
  Cell beside(Cell c, Cell toward) const;

  void self();
  void enemy();
  void beside_enemy();
  void cluster();
  void fire_line();
  void beside_ally();
  void choke();
  void flank();
  void beyond_wall();
  void candidate();
  void weapon();
  void mannable();
  void gear();
  void features(AbilityCell& cell) const;

  const DecisionContext& ctx_;
  const Targets& targets_;
  const std::vector<Candidate>& candidates_;
  const AbilityCellNeeds& needs_;
  World& world_;
  const Map& map_;
  const Pawn& me_;
  std::vector<Pawn*> standing_;
  std::vector<Threat> threats_;
  std::vector<detail::SightView> enemy_views_;
  std::vector<Turret> turrets_;
  std::array<std::vector<Cell>, kAbilityCellGenerators> ranked_;
};

bool CellGeneration::occupied(Cell c) const {
  for (const Thing* thing : map_.thing_grid().things_at(c)) {
    const Pawn* pawn = as_pawn(*thing);
    if (pawn != nullptr && pawn != &me_ && pawn->spawned && !pawn->downed()) return true;
  }
  return false;
}

bool CellGeneration::free_standable(Cell c) const {
  return c.in_bounds(map_.size()) && gen_grid::standable(c, map_) && !occupied(c);
}

Cell CellGeneration::snap(Cell c) const {
  const int count = gen_radial::num_cells_in_radius(2.0f);
  for (int i = 0; i < count; ++i) {
    const Cell at = c + gen_radial::radial_pattern()[static_cast<std::size_t>(i)];
    if (free_standable(at)) return at;
  }
  return Cell::invalid();
}

Cell CellGeneration::beside(Cell c, Cell toward) const {
  Cell best = Cell::invalid();
  int best_distance = 0;
  for (const Cell offset : gen_adj::kAdjacentCells) {
    const Cell at = c + offset;
    if (!free_standable(at)) continue;
    const int distance = at.distance_to_squared(toward);
    if (!best.is_valid() || distance < best_distance) {
      best = at;
      best_distance = distance;
    }
  }
  return best;
}

void CellGeneration::self() { add(G::Self, me_.position); }

void CellGeneration::enemy() {
  if (needs_.turret_targets) {
    const Usable order{.kind = UsableKind::TargetTurret};
    for (const StructureInfo& target : targets_.structures) {
      if (target.relation == Relation::Hostile &&
          usable_legal(world_, *ctx_.pawn, order, LocalTarget(target.thing))) {
        add(G::Enemy, target.thing->position);
      }
    }
  }
  for (const Pawn* enemy : standing_) add(G::Enemy, enemy->position);
}

void CellGeneration::beside_enemy() {
  for (const Pawn* enemy : standing_) {
    if (const Cell at = beside(enemy->position, me_.position); at.is_valid()) add(G::BesideEnemy, at);
  }
}

void CellGeneration::cluster() {
  const float radius = needs_.area_radius;
  if (radius <= 0.0f) return;
  // Centres: each standing enemy's cell and the midpoint of each pair within
  // twice the radius, in row order.
  std::vector<Cell> centres;
  for (std::size_t i = 0; i < standing_.size(); ++i) {
    centres.push_back(standing_[i]->position);
    for (std::size_t j = i + 1; j < standing_.size(); ++j) {
      const Cell a = standing_[i]->position;
      const Cell b = standing_[j]->position;
      if (a.distance_to(b) <= 2.0f * radius) {
        centres.push_back(Cell(mathf::round_to_int(static_cast<float>(a.x + b.x) * 0.5f),
                               mathf::round_to_int(static_cast<float>(a.z + b.z) * 0.5f)));
      }
    }
  }
  std::vector<std::pair<int, std::size_t>> scored;
  for (std::size_t i = 0; i < centres.size(); ++i) {
    const Cell c = centres[i];
    int enemies = 0;
    for (const Pawn* enemy : standing_) enemies += enemy->position.in_hor_dist_of(c, radius) ? 1 : 0;
    int allies = me_.position.in_hor_dist_of(c, radius) ? 1 : 0;
    for (const Pawn* mate : ctx_.teammates) {
      if (!mate->downed() && mate->position.in_hor_dist_of(c, radius)) ++allies;
    }
    const int score = enemies - 2 * allies;
    if (score > 0) scored.emplace_back(score, i);
  }
  std::stable_sort(scored.begin(), scored.end(), [&](const auto& a, const auto& b) {
    if (a.first != b.first) return a.first > b.first;
    return centres[a.second].distance_to_squared(me_.position) < centres[b.second].distance_to_squared(me_.position);
  });
  for (const auto& [score, i] : scored) add(G::Cluster, centres[i]);
}

void CellGeneration::fire_line() {
  const Cell from = me_.position;
  for (const Threat& threat : threats_) {
    const Cell to = threat.pawn->position;
    add(G::FireLine, Cell(mathf::round_to_int(static_cast<float>(from.x + to.x) * 0.5f),
                          mathf::round_to_int(static_cast<float>(from.z + to.z) * 0.5f)));
    const float distance = from.distance_to(to);
    if (distance > 2.0f) {
      const float step = 2.0f / distance;
      add(G::FireLine, Cell(from.x + mathf::round_to_int(static_cast<float>(to.x - from.x) * step),
                            from.z + mathf::round_to_int(static_cast<float>(to.z - from.z) * step)));
    }
  }
}

void CellGeneration::beside_ally() {
  const Cell toward = standing_.empty() ? me_.position : standing_.front()->position;
  std::vector<const Pawn*> allies;
  for (const Pawn* mate : ctx_.teammates) {
    if (!mate->downed()) allies.push_back(mate);
  }
  // Melee teammates first (no ranged main attack), each group nearest first
  // as the teammate rows are.
  std::stable_partition(allies.begin(), allies.end(),
                        [&](const Pawn* mate) { return !detail::weapon_summary(ctx_, *mate).ranged; });
  for (const Pawn* mate : allies) {
    if (const Cell at = beside(mate->position, toward); at.is_valid()) add(G::BesideAlly, at);
  }
}

void CellGeneration::choke() {
  if (standing_.empty()) return;
  const Pawn& enemy = *standing_.front();
  const TraverseParms parms = TraverseParms::for_pawn(world_, enemy, Danger::Deadly, TraverseMode::ByPawn, false);
  const std::optional<PawnPath> path = find_path_now(map_, enemy.position, LocalTarget(me_.position),
                                                     PathEndMode::OnCell, parms);
  if (!path || !path->found()) return;
  // Nodes run from the destination (the pawn) back to the enemy: walk them
  // from the enemy's end. A narrow cell and the path cells on either side of
  // it (a corridor's mouths, where a raised wall fits) are proposed.
  const std::vector<Cell>& nodes = path->nodes;
  const auto narrow = [&](Cell c) {
    const Building* edifice = gen_grid::get_edifice(c, map_);
    if (edifice != nullptr && edifice->door.has_value()) return true;
    int open = 0;
    for (const Cell offset : gen_adj::kAdjacentCells) open += gen_grid::standable(c + offset, map_) ? 1 : 0;
    return open <= 4;
  };
  const auto propose = [&](std::size_t k) {
    const Cell c = nodes[k];
    if (c != enemy.position && c != me_.position) add(G::Choke, c);
  };
  for (std::size_t k = nodes.size(); k-- > 0;) {
    if (!narrow(nodes[k])) continue;
    if (k + 1 < nodes.size()) propose(k + 1);
    propose(k);
    if (k > 0) propose(k - 1);
  }
}

void CellGeneration::flank() {
  if (threats_.empty()) return;
  const Cell centre = threats_.front().pawn->position;
  const float dx = static_cast<float>(me_.position.x - centre.x);
  const float dz = static_cast<float>(me_.position.z - centre.z);
  // Turned by 45 and 90 degrees either way, nearest turn first.
  constexpr float kTurns[] = {45.0f, -45.0f, 90.0f, -90.0f};
  for (const float degrees : kTurns) {
    const float radians = degrees * mathf::kDeg2Rad;
    const float c = mathf::cos(radians);
    const float s = mathf::sin(radians);
    const Cell at(centre.x + mathf::round_to_int(dx * c - dz * s), centre.z + mathf::round_to_int(dx * s + dz * c));
    if (const Cell snapped = snap(at); snapped.is_valid()) add(G::Flank, snapped);
  }
}

void CellGeneration::beyond_wall() {
  const float range = needs_.jump_range;
  if (range <= 0.0f) return;
  const detail::SightView mine(ctx_, me_.position);
  struct Scored {
    Cell cell;
    float cover = 0.0f;
    float distance = 0.0f;
  };
  std::vector<Scored> scored;
  const int count = gen_radial::num_cells_in_radius(range);
  for (int i = 1; i < count; ++i) {
    const Cell c = me_.position + gen_radial::radial_pattern()[static_cast<std::size_t>(i)];
    if (!free_standable(c) || !mine.sees(c)) continue;
    // Walking reaches it late or never: beyond twice the straight walk at the
    // pawn's ticks per cell, which a wall or barricade in between forces.
    const int travel = ctx_.travel_ticks(c);
    const float straight = c.distance_to(me_.position) * ticks_per_move(world_, me_, false);
    if (travel >= 0 && static_cast<float>(travel) <= 2.0f * straight) continue;
    float cover = 0.0f;
    for (const Threat& threat : threats_) cover += threat.view.sees(c) ? threat.view.cover_at(c) : 1.0f;
    if (!threats_.empty()) cover /= static_cast<float>(threats_.size());
    scored.push_back({c, cover, c.distance_to(me_.position)});
  }
  std::stable_sort(scored.begin(), scored.end(), [](const Scored& a, const Scored& b) {
    if (a.cover != b.cover) return a.cover > b.cover;
    return a.distance < b.distance;
  });
  for (const Scored& s : scored) add(G::BeyondWall, s.cell);
}

void CellGeneration::candidate() {
  for (std::size_t row = 1; row < candidates_.size(); ++row) add(G::Candidate, candidates_[row].cell);
}

void CellGeneration::weapon() {
  std::vector<std::pair<int, Cell>> found;
  for (const Thing* thing : map_.lister_things().things_in_group(ThingRequestGroup::Weapon)) {
    if (!combat::has_comp_equippable(*thing->def) || ctx_.travel_ticks(thing->position) < 0) continue;
    found.emplace_back(thing->position.distance_to_squared(me_.position), thing->position);
  }
  std::ranges::stable_sort(found, [](const auto& a, const auto& b) { return a.first < b.first; });
  for (const auto& [distance, c] : found) add(G::Weapon, c);
}

void CellGeneration::mannable() {
  const auto& area = ctx_.self->allowed_area;
  if (const Building* own = crewed_turret(me_)) add(G::Mannable, own->position);
  std::vector<std::tuple<bool, int, Cell>> found;
  for (Thing* thing : map_.lister_things().things_in_group(ThingRequestGroup::BuildingArtificial)) {
    Building* turret = as_building(*thing);
    if (turret == nullptr || !turret->mannable || !turret->turret || turret->faction != me_.faction) continue;
    const Cell seat = interaction_cell(*turret);
    if ((area && !area->contains(seat)) ||
        (ctx_.travel_ticks(seat) < 0 && !can_man_turret(world_, me_, *turret))) continue;
    const bool available = can_crew_turret(world_, me_, *turret) &&
                           turret_has_supply(world_, *ctx_.pawn, *turret);
    found.emplace_back(!available, seat.distance_to_squared(me_.position), turret->position);
  }
  std::stable_sort(found.begin(), found.end(), [](const auto& a, const auto& b) {
    return std::tie(std::get<0>(a), std::get<1>(a)) < std::tie(std::get<0>(b), std::get<1>(b));
  });
  for (const auto& [unavailable, distance, cell] : found) add(G::Mannable, cell);
}

void CellGeneration::gear() {
  // (not an upgrade, squared distance), stable over ListerThings order.
  std::vector<std::tuple<bool, int, Cell>> found;
  for (const Thing* thing : map_.lister_things().things_in_group(ThingRequestGroup::Apparel)) {
    if (ctx_.travel_ticks(thing->position) < 0) continue;
    const GearDescription gear = describe_gear(world_, me_, thing->position);
    found.emplace_back(!gear.upgrade, thing->position.distance_to_squared(me_.position), thing->position);
  }
  for (const Thing* thing : map_.lister_things().things_in_group(ThingRequestGroup::BuildingArtificial)) {
    const Building* stand = as_building(*thing);
    if (stand == nullptr || !stand->outfit_stand.has_value() || stand->outfit_stand->held.empty()) continue;
    const Cell seat = interaction_cell(*stand);
    if (ctx_.travel_ticks(seat) < 0) continue;
    const GearDescription gear = describe_gear(world_, me_, stand->position);
    found.emplace_back(!gear.upgrade, seat.distance_to_squared(me_.position), stand->position);
  }
  std::stable_sort(found.begin(), found.end(), [](const auto& a, const auto& b) {
    return std::tie(std::get<0>(a), std::get<1>(a)) < std::tie(std::get<0>(b), std::get<1>(b));
  });
  for (const auto& [ordinary, distance, cell] : found) add(G::Gear, cell);
}

void CellGeneration::features(AbilityCell& cell) const {
  const Cell c = cell.cell;
  if (ctx_.gear) cell.gear = describe_gear(world_, me_, c);
  if (const Thing* lying = weapon_at(world_, c)) cell.weapon = describe_weapon(world_, *lying);
  if (ctx_.mount) {
    if (Building* turret = mannable_at(me_, c)) {
      cell.friendly_mannable = true;
      cell.mannable_is_mortar = combat::is_mortar(*turret->def);
      const Pawn* crew = manning_pawn(world_, *turret);
      cell.mannable_is_manned_by_other = crew != nullptr && crew != &me_;
      cell.mannable_has_supply = turret_has_supply(world_, *ctx_.pawn, *turret);
      cell.mannable_in_range_of_enemy = std::ranges::any_of(standing_, [&](Pawn* enemy) {
        return combat::turret_can_target(world_, *turret, LocalTarget(enemy));
      });
    }
  }
  cell.travel_ticks = ctx_.travel_ticks(c);
  cell.standable = gen_grid::standable(c, map_);
  cell.occupied = occupied(c);
  if (!threats_.empty()) {
    float total = 0.0f;
    for (const Threat& threat : threats_) total += threat.view.sees(c) ? threat.view.cover_at(c) : 1.0f;
    cell.cover = total / static_cast<float>(threats_.size());
  }
  const float radius = needs_.area_radius;
  for (std::size_t i = 0; i < standing_.size(); ++i) {
    const Pawn& enemy = *standing_[i];
    if (enemy_views_[i].sees(c)) ++cell.enemy_los;
    if (enemy.position.in_hor_dist_of(c, radius)) ++cell.enemies_near;
    const float distance = c.distance_to(enemy.position);
    if (cell.nearest_enemy_distance < 0.0f || distance < cell.nearest_enemy_distance) {
      cell.nearest_enemy_distance = distance;
    }
  }
  cell.allies_near = me_.position.in_hor_dist_of(c, radius) ? 1 : 0;
  for (const Pawn* mate : ctx_.teammates) {
    if (!mate->downed() && mate->position.in_hor_dist_of(c, radius)) ++cell.allies_near;
    const float distance = c.distance_to(mate->position);
    if (cell.nearest_teammate_distance < 0.0f || distance < cell.nearest_teammate_distance) {
      cell.nearest_teammate_distance = distance;
    }
  }
  cell.in_smoke = map_.gas_grid().any_gas(c, GasType::BlindSmoke);
  for (const Turret& turret : turrets_) {
    const Building* turret_b = as_building(*turret.info->thing);
    const bool hits = turret_b != nullptr && c.distance_to(turret_b->position) <= turret.range &&
                      detail::turret_can_hit_cell(ctx_, *turret_b, turret.verb, turret.range, c);
    if (!hits) continue;
    if (turret.info->relation == Relation::Friendly) cell.in_friendly_turret_arc = true;
    if (turret.info->relation == Relation::Hostile) cell.in_hostile_turret_arc = true;
  }
}

void CellGeneration::run(std::vector<AbilityCell>& out) {
  for (Pawn* enemy : ctx_.enemies) {
    if (enemy->downed()) continue;
    standing_.push_back(enemy);
    enemy_views_.emplace_back(ctx_, enemy->position);
    if (static_cast<int>(threats_.size()) < kCandidateThreats) threats_.push_back({enemy, enemy_views_.back()});
  }
  for (const StructureInfo& info : targets_.structures) {
    const Building* b = as_building(*info.thing);
    if (!info.turret || b == nullptr || info.relation == Relation::Neutral || !detail::turret_can_fire(world_, *b)) {
      continue;
    }
    turrets_.push_back({&info, combat::turret_attack_verb(world_, *b), combat::turret_effective_range(world_, *b)});
  }
  if (wants(G::Self)) self();
  if (wants(G::Enemy)) enemy();
  if (wants(G::BesideEnemy)) beside_enemy();
  if (wants(G::Cluster)) cluster();
  if (wants(G::FireLine)) fire_line();
  if (wants(G::BesideAlly)) beside_ally();
  if (wants(G::Choke)) choke();
  if (wants(G::Flank)) flank();
  if (wants(G::BeyondWall)) beyond_wall();
  if (wants(G::Candidate)) candidate();
  if (wants(G::Weapon)) weapon();
  if (wants(G::Mannable)) mannable();
  if (wants(G::Gear)) gear();

  // Round robin over the generators, best first; a cell already taken gains
  // the generator's bit.
  for (std::size_t depth = 0; depth < kRankedPerGenerator && out.size() < static_cast<std::size_t>(kMaxAbilityCells);
       ++depth) {
    for (int g = 0; g < kAbilityCellGenerators && out.size() < static_cast<std::size_t>(kMaxAbilityCells); ++g) {
      const std::vector<Cell>& list = ranked_[static_cast<std::size_t>(g)];
      if (depth >= list.size()) continue;
      const Cell c = list[depth];
      const G generator = static_cast<G>(g);
      const auto taken = std::ranges::find_if(out, [&](const AbilityCell& cell) { return cell.cell == c; });
      if (taken != out.end()) {
        taken->generators |= ability_cell_bit(generator);
        continue;
      }
      AbilityCell cell;
      cell.cell = c;
      cell.generator = generator;
      cell.generators = ability_cell_bit(generator);
      out.push_back(cell);
    }
  }
  // A cell taken later may also be proposed deeper in another list.
  for (AbilityCell& cell : out) {
    for (int g = 0; g < kAbilityCellGenerators; ++g) {
      const std::vector<Cell>& list = ranked_[static_cast<std::size_t>(g)];
      if (std::ranges::find(list, cell.cell) != list.end()) cell.generators |= ability_cell_bit(static_cast<G>(g));
    }
    features(cell);
  }
}

}  // namespace

void generate_ability_cells(const DecisionContext& ctx, const Targets& targets,
                            const std::vector<Candidate>& candidates, const AbilityCellNeeds& needs,
                            std::vector<AbilityCell>& out) {
  out.clear();
  if (needs.generators == 0 || !ctx.can_act) return;
  CellGeneration(ctx, targets, candidates, needs).run(out);
}

}  // namespace rwsim::env
