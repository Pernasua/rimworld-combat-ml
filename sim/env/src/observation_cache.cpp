#include "rwsim/env/observation_cache.hpp"

#include <algorithm>

#include "shared_work.hpp"
#include "rwsim/combat/ce_collision.hpp"
#include "rwsim/combat/combat.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/sight/cover.hpp"
#include "rwsim/sight/shoot_line.hpp"
#include "rwsim/stats/verb_stats.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim::env {

namespace detail {

namespace {

// The sight tables kept hold about this many cells, within the table bounds.
// 1M cells holds 16 tables on 250x250 maps without thrashing across 16 enemies.
constexpr std::size_t kSightTableCells = 1u << 20;
constexpr std::size_t kMinSightTables = 16;
constexpr std::size_t kMaxSightTables = 64;

}  // namespace

void SightTable::reset(Cell source, std::size_t cells) {
  source_ = source;
  if (state_.size() != cells) {
    state_.assign(cells, 0u);
    cover_.resize(cells);
    gen_ = 8u;
    return;
  }
  gen_ += 8u;
  if (gen_ == 0u) [[unlikely]] {
    std::ranges::fill(state_, 0u);
    gen_ = 8u;
  }
}

bool SightTable::sees(const Map& map, Cell to, ObservationCache::Counters& counters) {
  if (!to.in_bounds(map.size())) return shoot_lean::cell_can_see_cell(source_, to, map);
  std::uint32_t& entry = state_[static_cast<std::size_t>(map.cell_indices().cell_to_index(to))];
  if ((entry & kGenMask) != gen_) entry = gen_;
  if ((entry & kSeesKnown) == 0u) {
    ++counters.sight_misses;
    const bool sees = shoot_lean::cell_can_see_cell(source_, to, map);
    entry |= kSeesKnown | (sees ? kSees : 0u);
  } else {
    ++counters.sight_hits;
  }
  return (entry & kSees) != 0u;
}

float SightTable::cover_at(const Map& map, Cell to, ObservationCache::Counters& counters) {
  if (!to.in_bounds(map.size())) return calculate_overall_block_chance(LocalTarget(to), source_, map);
  const std::size_t index = static_cast<std::size_t>(map.cell_indices().cell_to_index(to));
  std::uint32_t& entry = state_[index];
  if ((entry & kGenMask) != gen_) entry = gen_;
  if ((entry & kCoverKnown) == 0u) {
    ++counters.sight_misses;
    entry |= kCoverKnown;
    cover_[index] = calculate_overall_block_chance(LocalTarget(to), source_, map);
  } else {
    ++counters.sight_hits;
  }
  return cover_[index];
}

std::size_t StatMemo::find(std::uint64_t key) const {
  const std::size_t mask = slots_.size() - 1;
  // Fibonacci hashing of the key; linear probing.
  std::size_t i = static_cast<std::size_t>((key * 0x9E3779B97F4A7C15ull) >> 40) & mask;
  while (slots_[i].generation == generation_ && slots_[i].key != key) i = (i + 1) & mask;
  return i;
}

void StatMemo::grow() const {
  std::vector<Slot> old = std::move(slots_);
  slots_.assign(old.size() * 2, Slot{});
  for (const Slot& slot : old) {
    if (slot.generation == generation_) slots_[find(slot.key)] = slot;
  }
}

float StatMemo::stat_value(const Thing& thing, const StatDef& stat, bool apply_post_process) const {
  // A def outside a registry has no index to key it by.
  if (stat.index == 0xFFFF || thing.id < 0) return inner->stat_value(thing, stat, apply_post_process);
  const std::uint64_t key = (static_cast<std::uint64_t>(thing.id) << 17) |
                            (static_cast<std::uint64_t>(stat.index) << 1) | (apply_post_process ? 1u : 0u);
  std::size_t i = find(key);
  if (slots_[i].generation == generation_) {
    ++counters_.stat_hits;
    return slots_[i].value;
  }
  ++counters_.stat_misses;
  const float value = inner->stat_value(thing, stat, apply_post_process);
  if (2 * (size_ + 1) > slots_.size()) {
    grow();
    i = find(key);
  }
  slots_[i] = Slot{key, value, generation_};
  ++size_;
  return value;
}

float StatMemo::stat_value_abstract(const ThingDef& def, const StatDef& stat, const ThingDef* stuff) const {
  return inner->stat_value_abstract(def, stat, stuff);
}

float StatMemo::stat_value_ability(const AbilityDef& def, const StatDef& stat, const Pawn* for_pawn) const {
  return inner->stat_value_ability(def, stat, for_pawn);
}

void StatMemo::drop() {
  if (++generation_ == 0u) {
    for (Slot& slot : slots_) slot.generation = 0u;
    generation_ = 1u;
  }
  size_ = 0;
}

void SharedWork::clear() {
  map_ = nullptr;
  cells_ = 0;
  tables_.clear();
  arcs_.clear();
  crouch_.clear();
  crouch_known_.clear();
  tick_ = -1;
  ++epoch_;
}

void SharedWork::sync(const World& world) {
  ++build_;
  const Map& map = world.map();
  if (&map != map_ || map.sight_version() != sight_version_) {
    if (&map != map_) tables_.clear();
    for (const std::unique_ptr<SightTable>& table : tables_) table->source_ = Cell::invalid();
    arcs_.clear();
    crouch_known_.clear();
    map_ = &map;
    cells_ = static_cast<std::size_t>(map.cell_indices().num_grid_cells());
    sight_version_ = map.sight_version();
  }
  if (world.tick() != tick_ || epoch_ != synced_epoch_) {
    tick_ = world.tick();
    synced_epoch_ = epoch_;
    ++state_;
    memo.drop();
  }
}

SightTable* SharedWork::sight_from(const Map& map, Cell source) {
  if (&map != map_ || !source.in_bounds(map.size())) return nullptr;
  // A table of a dropped source first, else a new one up to the cap, else the
  // least recently used; never one the build in progress reads.
  SightTable* free = nullptr;
  SightTable* oldest = nullptr;
  for (const std::unique_ptr<SightTable>& table : tables_) {
    if (table->source_ == source) {
      table->last_build_ = build_;
      return table.get();
    }
    if (table->last_build_ == build_) continue;
    if (!table->source_.is_valid()) {
      if (free == nullptr) free = table.get();
    } else if (oldest == nullptr || table->last_build_ < oldest->last_build_) {
      oldest = table.get();
    }
  }
  const std::size_t cap =
      std::clamp(kSightTableCells / std::max<std::size_t>(cells_, 1), kMinSightTables, kMaxSightTables);
  SightTable* reuse = free != nullptr ? free : tables_.size() < cap ? nullptr : oldest;
  if (reuse == nullptr) {
    tables_.push_back(std::make_unique<SightTable>());
    reuse = tables_.back().get();
  }
  reuse->reset(source, cells_);
  reuse->last_build_ = build_;
  return reuse;
}

bool SharedWork::turret_can_hit(World& world, const Building& turret, VerbRef verb, float range, Cell c) {
  const auto direct = [&] { return combat::can_hit_target_from(world, turret, verb, turret.position, LocalTarget(c)); };
  if (&world.map() != map_ || !c.in_bounds(map_->size())) return direct();
  auto arc = std::ranges::find_if(arcs_, [&](const TurretArc& a) { return a.turret == turret.id; });
  if (arc == arcs_.end() || arc->cell != turret.position || arc->rotation != turret.rotation || arc->verb != verb ||
      arc->range != range) {
    // MustCastOnOpenGround reads the pawns on the target cell, and Combat
    // Extended's shot line (Verb_LaunchProjectileCE.CanHitCellFromCell) the
    // pawns along the line, a friend's blocking the shot, and the gun's aim
    // mode, none of which the sight version follows.
    const Thing* gun = world.find(verb.owner);
    const std::optional<stats::VerbPropertiesWithSource> props =
        gun != nullptr ? stats::verb_properties_at(world.pack(), gun->def->verbs, gun->def->tools, verb.index)
                       : std::nullopt;
    if (!props || props->verb_props->must_cast_on_open_ground || props->verb_props->is_ce_launch_verb()) {
      return direct();
    }
    if (arc == arcs_.end()) {
      arcs_.emplace_back();
      arc = arcs_.end() - 1;
    }
    arc->turret = turret.id;
    arc->cell = turret.position;
    arc->rotation = turret.rotation;
    arc->verb = verb;
    arc->range = range;
    arc->state.assign(cells_, 0);
  }
  std::uint8_t& state = arc->state[static_cast<std::size_t>(map_->cell_indices().cell_to_index(c))];
  if (state == 0) {
    ++counters.turret_arc_misses;
    state = direct() ? 2 : 1;
  } else {
    ++counters.turret_arc_hits;
  }
  return state == 2;
}

template <class T, class Make>
const T& SharedWork::per_pawn(PerPawn<T>& store, ThingId id, Make make) {
  const std::size_t index = static_cast<std::size_t>(id);
  if (index >= store.values.size()) {
    store.values.resize(index + 1);
    store.stamps.resize(index + 1, 0);
  }
  if (store.stamps[index] == state_) {
    ++counters.summary_hits;
  } else {
    ++counters.summary_misses;
    store.values[index] = make();
    store.stamps[index] = state_;
  }
  return store.values[index];
}

const WeaponSummary& SharedWork::weapon_summary(World& world, const Pawn& pawn) {
  return per_pawn(weapons_, pawn.id, [&] { return detail::weapon_summary(world, pawn); });
}

const Armor& SharedWork::armor(const World& world, const Pawn& pawn) {
  return per_pawn(armors_, pawn.id, [&] { return detail::armor_of(world, pawn); });
}

int SharedWork::ready_usables(World& world, Pawn& pawn) {
  return per_pawn(ready_usables_, pawn.id, [&] { return detail::ready_usables(world, pawn); });
}

float SharedWork::crouch_cover_height(const World& world, Cell c) {
  const Map& map = world.map();
  if (&map != map_ || !c.in_bounds(map.size())) return combat::ce::highest_partial_cover_around(world, map, c);
  if (crouch_known_.size() != cells_) {
    crouch_known_.assign(cells_, 0);
    crouch_.assign(cells_, 0.0f);
  }
  const std::size_t index = static_cast<std::size_t>(map.cell_indices().cell_to_index(c));
  if (crouch_known_[index] == 0) {
    ++counters.sight_misses;
    crouch_known_[index] = 1;
    crouch_[index] = combat::ce::highest_partial_cover_around(world, map, c);
  } else {
    ++counters.sight_hits;
  }
  return crouch_[index];
}

SightView::SightView(const DecisionContext& ctx, Cell source) : map_(&ctx.map()), source_(source) {
  if (ctx.cache != nullptr) {
    SharedWork& work = ctx.cache->work();
    table_ = work.sight_from(*map_, source);
    counters_ = &work.counters;
  }
}

bool SightView::sees(Cell to) const {
  return table_ != nullptr ? table_->sees(*map_, to, *counters_) : shoot_lean::cell_can_see_cell(source_, to, *map_);
}

float SightView::cover_at(Cell to) const {
  return table_ != nullptr ? table_->cover_at(*map_, to, *counters_)
                           : calculate_overall_block_chance(LocalTarget(to), source_, *map_);
}

WeaponSummary weapon_summary(const DecisionContext& ctx, const Pawn& pawn) {
  return ctx.cache != nullptr ? ctx.cache->work().weapon_summary(*ctx.world, pawn) : weapon_summary(*ctx.world, pawn);
}

Armor armor_of(const DecisionContext& ctx, const Pawn& pawn) {
  return ctx.cache != nullptr ? ctx.cache->work().armor(*ctx.world, pawn) : armor_of(*ctx.world, pawn);
}

int ready_usables(const DecisionContext& ctx, Pawn& pawn) {
  return ctx.cache != nullptr ? ctx.cache->work().ready_usables(*ctx.world, pawn) : ready_usables(*ctx.world, pawn);
}

bool turret_can_hit_cell(const DecisionContext& ctx, const Building& turret, VerbRef verb, float range, Cell c) {
  if (ctx.cache != nullptr) return ctx.cache->work().turret_can_hit(*ctx.world, turret, verb, range, c);
  return combat::can_hit_target_from(*ctx.world, turret, verb, turret.position, LocalTarget(c));
}

float crouch_cover_height(const DecisionContext& ctx, Cell c) {
  if (ctx.cache != nullptr) return ctx.cache->work().crouch_cover_height(*ctx.world, c);
  return combat::ce::highest_partial_cover_around(*ctx.world, ctx.map(), c);
}

}  // namespace detail

ObservationCache::ObservationCache() : work_(std::make_unique<detail::SharedWork>()) {}

ObservationCache::~ObservationCache() = default;

void ObservationCache::clear() { work_->clear(); }

void ObservationCache::invalidate() { work_->invalidate(); }

const ObservationCache::Counters& ObservationCache::counters() const { return work_->counters; }

ObservationCache::StatScope::StatScope(ObservationCache* cache, World& world) {
  if (cache == nullptr || world.stats == nullptr) return;
  detail::SharedWork& work = cache->work();
  if (world.stats == &work.memo) return;
  work.sync(world);
  world_ = &world;
  replaced_ = world.stats;
  work.memo.inner = world.stats;
  world.stats = &work.memo;
}

ObservationCache::StatScope::~StatScope() {
  if (world_ != nullptr) world_->stats = replaced_;
}

}  // namespace rwsim::env
