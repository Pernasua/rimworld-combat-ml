#pragma once

// Candidate cells: the destinations a Move may choose (DESIGN.md "Candidate
// cells"; SIM-BUILD-PLAYBOOK Override 3). Up to kMaxCandidates standable cells
// the pawn reaches (world's path cost flood), row 0 always its current cell.
// Twelve generators propose cells; the rows take each generator's best cell
// in generator order, then each one's second best, and so on, so a tier that
// considers few cells still sees several kinds. A cell two generators propose
// is one row carrying both generators' bits. The generators:
//   - Current: the pawn's cell.
//   - Cover: the best cover from the threats (the kCandidateThreats nearest
//     standing enemies): their shots' cover block chance at the cell, full
//     where a threat has no line to it (CoverUtility.CalculateOverallBlockChance,
//     ShootLeanUtility.CellCanSeeCell).
//   - FiringLine: cells a threat stands within the primary verb's range of and
//     can be seen from, best where the weapon is most accurate
//     (VerbProperties.accuracy* bands) and the threat has the least cover.
//   - Peek: cells no threat sees, a step from a cell that sees one (corner
//     peeks and staging), including a cell behind a door the pawn opens.
//   - Kite: cells inside the pawn's range of the nearest threat and outside
//     the threat's, else as far from it as the pawn's range allows.
//   - Support: cells within 5 cells behind a teammate that fights a threat in
//     melee, where VerbUtility.InterceptChanceFactorFromDistance for the
//     teammate is 0, so the pawn's shots cannot hit it.
//   - Crossfire: cells that see the enemy the most teammates aim at, with the
//     widest angle from their firing lines (the pawn's own line when no
//     teammate aims), so directional cover stops fewer shots.
//   - Breach: cells beside a hostile door or a path-blocking wall, cells near
//     a hostile turret its verb cannot hit (blind spots), and cells inside a
//     friendly turret's arc.
//   - Retreat: cells far from the threats that few of them see.
//   - Guard: cells beside a VIP or objective-carrying teammate (a downed one
//     when there is none), toward the nearest threat.
//   - Objective: the reached cell nearest the team's objective, and one about
//     half as far along.
//   - Random: reachable cells drawn uniformly from world.rand
//     (rng_purpose::kEnvRandomCandidates), so a policy that prefers them shows
//     the generators miss something.
// Cells outside the pawn's allowed area, and cells another standing pawn
// occupies, are never proposed. The generators scan cells within
// kCandidateRadius of the pawn; Objective and Random take any reached cell.

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

#include "rwsim/env/context.hpp"
#include "rwsim/env/targets.hpp"

namespace rwsim::env {

enum class Generator : std::uint8_t {
  Current,
  Cover,
  FiringLine,
  Peek,
  Kite,
  Support,
  Crossfire,
  Breach,
  Retreat,
  Guard,
  Objective,
  Random,
};
std::string_view generator_name(Generator generator);
constexpr std::uint16_t generator_bit(Generator generator) {
  return static_cast<std::uint16_t>(1u << static_cast<unsigned>(generator));
}

// The enemies candidate features are scored against.
inline constexpr int kCandidateThreats = 4;
inline constexpr float kCandidateRadius = 12.0f;

struct Candidate {
  Cell cell = Cell::invalid();
  // The generator whose proposal made the row, and every generator that
  // proposed the cell.
  Generator generator = Generator::Current;
  std::uint16_t generators = 0;
  // The path cost from the pawn's cell (world's path_cost_flood).
  int travel_ticks = 0;
  // Mean over the threats of the cover their shots meet at the cell, 1 for a
  // threat with no line to it; 0 without threats.
  float cover = 0.0f;
  // Standing enemy rows whose cell sees the cell (CellCanSeeCell).
  int enemy_los = 0;
  // The best ShotReport.TotalEstimatedHitChance of the primary ranged verb
  // from the cell at a threat, and the best a threat's primary ranged verb
  // has at the pawn on the cell; 0 without a shot line. Under Combat
  // Extended a CE gun's is combat::ce::burst_hit_chance in its aim mode, the
  // pawn crouched on the cell as it holds or shoots there (Wait_Combat and
  // AttackStatic are CE's crouch jobs).
  float my_hit_chance = 0.0f;
  float their_hit_chance = 0.0f;
  // To the nearest standing enemy row; -1 without one.
  float nearest_enemy_distance = -1.0f;
  // The pawn's ranged verb reaches a threat the cell sees while the cell is
  // beyond that threat's own range.
  bool range_advantage = false;
  // The smallest angle in degrees between the line from the crossfire
  // target to the cell and the lines from it to the teammates aiming at it;
  // 0 without such a target.
  float crossfire_angle = 0.0f;
  bool friendly_fire_free = false;
  // A turret of that relation shoots now (Building_TurretGun.Tick's gates)
  // and its attack verb can hit the cell (Verb.CanHitTargetFrom).
  bool in_friendly_turret_arc = false;
  bool in_hostile_turret_arc = false;
  // A door of that relation is a cardinal neighbour.
  bool adjacent_to_friendly_door = false;
  bool adjacent_to_hostile_door = false;
  // A hostile door or a path-blocking structure is a cardinal neighbour.
  bool adjacent_to_breach = false;
  // To the nearest teammate on the map, the nearest VIP or objective
  // carrier, the nearest objective cell; -1 without one.
  float nearest_teammate_distance = -1.0f;
  float nearest_vip_distance = -1.0f;
  float objective_distance = -1.0f;
  // Another pawn reserved the cell as its destination
  // (PawnDestinationReservationManager), or a visible teammate order points there.
  bool reserved = false;
  // AvoidGrid weight of the cell, 0 to 255.
  int avoid_weight = 0;
};

// Scratch the generators reuse between decisions.
struct CandidateScratch {
  struct PoolCell {
    Cell cell;
    int travel = 0;
    float distance = 0.0f;
    bool near = false;
    std::uint8_t seen_by = 0;
    std::array<float, kCandidateThreats> cover{};
  };
  std::vector<PoolCell> pool;
  // The pool row of each map cell (CellIndices order), valid only when
  // pool_stamp[idx] == pool_gen (avoids O(W*H) zeroing per decision).
  std::vector<int> pool_index;
  std::vector<std::uint32_t> pool_stamp;
  std::uint32_t pool_gen = 0;
  std::vector<std::pair<float, int>> ranked;
  std::array<std::vector<int>, kCandidateGenerators> ranked_lists;
  std::vector<Cell> crossfire_refs;
  std::vector<Cell> objectives;

  void reset_pool_index(std::size_t num_cells) {
    if (pool_index.size() < num_cells) {
      pool_index.resize(num_cells, -1);
      pool_stamp.resize(num_cells, 0);
    }
    ++pool_gen;
    if (pool_gen == 0) [[unlikely]] {
      std::fill(pool_stamp.begin(), pool_stamp.end(), 0u);
      pool_gen = 1;
    }
  }

  int lookup_pool_index(std::size_t cell_idx) const {
    return (cell_idx < pool_stamp.size() && pool_stamp[cell_idx] == pool_gen) ? pool_index[cell_idx] : -1;
  }

  void set_pool_index(std::size_t cell_idx, int row) {
    pool_stamp[cell_idx] = pool_gen;
    pool_index[cell_idx] = row;
  }
};

// Fills out with the pawn's candidate rows (at most the tier's max_candidates
// and kMaxCandidates; only row 0 for a pawn that cannot act). When
// override_random_candidates is supplied (live replay), the Random generator
// uses those recorded cells in order instead of drawing from world.rand.
void generate_candidates(const DecisionContext& ctx, const Targets& targets, CandidateScratch& scratch,
                         std::vector<Candidate>& out,
                         std::optional<std::span<const Cell>> override_random_candidates = std::nullopt);

}  // namespace rwsim::env
