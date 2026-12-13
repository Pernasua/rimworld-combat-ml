#pragma once

// The observation cache's partitions (observation_cache.hpp) and the reads the
// builders make through them: each read goes through the context's cache when
// it has one and computes the value directly otherwise, so both paths run the
// same call.

#include <cstdint>
#include <memory>
#include <vector>

#include "env_internal.hpp"
#include "rwsim/env/context.hpp"
#include "rwsim/env/observation_cache.hpp"
#include "rwsim/world/stat_source.hpp"

namespace rwsim::env::detail {

// ShootLeanUtility.CellCanSeeCell from a source cell, and the cover a cell has
// against a shot from it (CoverUtility.CalculateOverallBlockChance of the cell
// as a target), per cell of the map, filled as asked.
class SightTable {
 public:
  Cell source() const { return source_; }
  bool sees(const Map& map, Cell to, ObservationCache::Counters& counters);
  float cover_at(const Map& map, Cell to, ObservationCache::Counters& counters);

 private:
  friend class SharedWork;
  // Packed generation stamp in upper 29 bits (gen_ increments by 8 on reset),
  // status flags in low 3 bits: avoids O(W*H) zeroing of state_ and cover_.
  static constexpr std::uint32_t kFlagMask = 7u;
  static constexpr std::uint32_t kGenMask = ~kFlagMask;
  static constexpr std::uint32_t kSeesKnown = 1u;
  static constexpr std::uint32_t kSees = 2u;
  static constexpr std::uint32_t kCoverKnown = 4u;

  void reset(Cell source, std::size_t cells);

  Cell source_ = Cell::invalid();
  std::vector<std::uint32_t> state_;
  std::vector<float> cover_;
  std::uint32_t gen_ = 8u;
  // The build that used the table last: a table a build still uses is never
  // reused for another source.
  std::uint64_t last_build_ = 0;
};

// StatExtension.GetStatValue for the per-state partition: what the source it
// replaced answered, per thing, stat and post-processing flag.
class StatMemo final : public StatSource {
 public:
  explicit StatMemo(ObservationCache::Counters& counters) : counters_(counters) {}

  const StatSource* inner = nullptr;
  float stat_value(const Thing& thing, const StatDef& stat, bool apply_post_process) const override;
  float stat_value_abstract(const ThingDef& def, const StatDef& stat, const ThingDef* stuff) const override;
  // Ability stats (the ability rows' warmup, range and duration) pass through
  // unmemoized.
  float stat_value_ability(const AbilityDef& def, const StatDef& stat, const Pawn* for_pawn) const override;
  void drop();

 private:
  struct Slot {
    std::uint64_t key = 0;
    float value = 0.0f;
    // The generation that wrote the slot; another generation's slot is empty.
    std::uint32_t generation = 0;
  };
  std::size_t find(std::uint64_t key) const;
  void grow() const;

  ObservationCache::Counters& counters_;
  mutable std::vector<Slot> slots_ = std::vector<Slot>(1024);
  mutable std::size_t size_ = 0;
  std::uint32_t generation_ = 1;
};

class SharedWork {
 public:
  SharedWork() : memo(counters) {}

  // Brings the partitions to the world's state: the sight tables follow the
  // map's sight version, the per-state partition the tick and the epoch.
  void sync(const World& world);
  void invalidate() { ++epoch_; }
  void clear();

  // The table of the source cell, null for a cell off the map.
  SightTable* sight_from(const Map& map, Cell source);
  // Whether the turret's attack verb can hit the cell from the turret's cell
  // (Verb.CanHitTargetFrom, a cell target), the verb and the effective range
  // the caller read for the turret now.
  bool turret_can_hit(World& world, const Building& turret, VerbRef verb, float range, Cell c);
  const WeaponSummary& weapon_summary(World& world, const Pawn& pawn);
  const Armor& armor(const World& world, const Pawn& pawn);
  int ready_usables(World& world, Pawn& pawn);
  // Combat Extended's crouch cover around a cell
  // (combat::ce::highest_partial_cover_around), kept with the sight tables:
  // it reads only the cover grid and its things' fill.
  float crouch_cover_height(const World& world, Cell c);

  ObservationCache::Counters counters;
  StatMemo memo;

 private:
  struct TurretArc {
    ThingId turret = kNoThing;
    Cell cell = Cell::invalid();
    Rot4 rotation;
    VerbRef verb;
    float range = 0.0f;
    // 0 unknown, 1 no, 2 yes, per map cell.
    std::vector<std::uint8_t> state;
  };
  template <class T>
  struct PerPawn {
    // Indexed by thing id; a value counts when its stamp is the partition's.
    std::vector<T> values;
    std::vector<std::uint64_t> stamps;
  };
  template <class T, class Make>
  const T& per_pawn(PerPawn<T>& store, ThingId id, Make make);

  const Map* map_ = nullptr;
  std::size_t cells_ = 0;
  std::uint64_t sight_version_ = 0;
  std::uint64_t build_ = 0;
  std::vector<std::unique_ptr<SightTable>> tables_;
  std::vector<TurretArc> arcs_;
  // Per map cell: the crouch cover height and whether it is known.
  std::vector<float> crouch_;
  std::vector<std::uint8_t> crouch_known_;
  int tick_ = -1;
  std::uint64_t epoch_ = 0;
  std::uint64_t synced_epoch_ = 0;
  // The per-state partition's stamp, new after each drop.
  std::uint64_t state_ = 1;
  PerPawn<WeaponSummary> weapons_;
  PerPawn<Armor> armors_;
  PerPawn<int> ready_usables_;
};

// Lines of sight and cover from one source cell: through the context's cache
// when it has one, else computed on each call.
class SightView {
 public:
  SightView() = default;
  SightView(const DecisionContext& ctx, Cell source);
  bool sees(Cell to) const;
  float cover_at(Cell to) const;

 private:
  const Map* map_ = nullptr;
  Cell source_ = Cell::invalid();
  SightTable* table_ = nullptr;
  ObservationCache::Counters* counters_ = nullptr;
};

// The pawn's weapon summary, overall armor and ready usables through the
// context's cache (a usable's readiness changes inside a tick, or with a use
// the Env applies, which invalidates the partition).
WeaponSummary weapon_summary(const DecisionContext& ctx, const Pawn& pawn);
Armor armor_of(const DecisionContext& ctx, const Pawn& pawn);
int ready_usables(const DecisionContext& ctx, Pawn& pawn);
// Verb.CanHitTargetFrom of the cell from the turret's cell with its attack
// verb, through the context's cache; range is the turret's effective range.
bool turret_can_hit_cell(const DecisionContext& ctx, const Building& turret, VerbRef verb, float range, Cell c);
// Combat Extended's crouch cover around the cell, through the context's
// cache (schema v3_ce's crouch_cover_height).
float crouch_cover_height(const DecisionContext& ctx, Cell c);

}  // namespace rwsim::env::detail
