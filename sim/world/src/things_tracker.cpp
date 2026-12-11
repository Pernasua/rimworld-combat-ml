#include "rwsim/world/things_tracker.hpp"

#include <cstdlib>
#include <utility>

#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/thing.hpp"

namespace rwsim {

namespace {

// ThingPositionInfo.IsValid: spawned on its map and in bounds.
bool valid_entry(const Thing& thing) { return thing.spawned && thing.position.in_bounds(thing.map->size()); }

}  // namespace

ThingsTracker::Category ThingsTracker::category(const ThingDef& def) {
  // The constructor's assignments, the later winning: pawns, weapons,
  // apparel, flares, medicine, ammunition, attachments. An AmmoDef (a round,
  // a grenade) is in the ammunition model; a weapon that is no round and no
  // apparel (ThingDef.IsWeapon excludes apparel) is a weapon unless a later
  // model takes it, which no weapon of the pack is (medicine, a Flare, an
  // AttachmentDef).
  if (def.ammo != nullptr) return Category::Ammo;
  if (def.is_weapon()) return Category::Weapons;
  if (def.race.has_value() || def.category == ThingCategory::Pawn) return Category::Pawns;
  return Category::None;
}

bool ThingsTracker::tracks(const Thing& thing) { return category(*thing.def) == Category::Pawns; }

ThingsTracker::Model* ThingsTracker::model_for(const Thing& thing) {
  switch (category(*thing.def)) {
    case Category::Pawns: return &pawns_;
    case Category::Weapons: return &weapons_;
    case Category::Ammo: return &ammo_;
    case Category::None: break;
  }
  return nullptr;
}

void ThingsTracker::Model::swap_entries(std::size_t a, std::size_t b) {
  std::swap(sorted_[a], sorted_[b]);
  index_by_thing_[sorted_[a].thing->id] = a;
  index_by_thing_[sorted_[b].thing->id] = b;
}

void ThingsTracker::Model::register_thing(Thing& thing, int ticks_game) {
  // ThingsTrackingModel.Register: a thing already in the model only moves.
  if (index_by_thing_.contains(thing.id)) {
    position_changed(thing, ticks_game);
    return;
  }
  sorted_.push_back(Entry{&thing, ticks_game});
  std::size_t index = sorted_.size() - 1;
  index_by_thing_[thing.id] = index;
  while (index >= 1 && sorted_[index].thing->position.x < sorted_[index - 1].thing->position.x) {
    swap_entries(index - 1, index);
    --index;
  }
}

void ThingsTracker::Model::position_changed(Thing& thing, int ticks_game) {
  // ThingsTrackingModel.Notify_ThingPositionChanged. The leftward pass starts
  // again at the thing's old index, whatever the rightward pass moved there.
  const auto found = index_by_thing_.find(thing.id);
  if (found == index_by_thing_.end()) {
    register_thing(thing, ticks_game);
    return;
  }
  const std::size_t index = found->second;
  std::size_t i = index;
  while (i + 1 < sorted_.size() && sorted_[i].thing->position.x > sorted_[i + 1].thing->position.x) {
    swap_entries(i + 1, i);
    ++i;
  }
  i = index;
  while (i >= 1 && sorted_[i].thing->position.x < sorted_[i - 1].thing->position.x) {
    swap_entries(i - 1, i);
    --i;
  }
}

void ThingsTracker::Model::remove_clean(std::size_t index) {
  // ThingsTrackingModel.RemoveClean: the entries after the index shift left
  // over it, dropping any that is no longer valid on the way.
  std::size_t offset = 1;
  for (std::size_t i = index + 1; i < sorted_.size() && i >= offset; ++i) {
    const Entry current = sorted_[i];
    if (!valid_entry(*current.thing)) {
      ++offset;
      index_by_thing_.erase(current.thing->id);
    } else {
      index_by_thing_[current.thing->id] = i - offset;
      sorted_[i - offset] = current;
    }
  }
  sorted_.resize(sorted_.size() - offset);
}

void ThingsTracker::Model::deregister(Thing& thing) {
  // ThingsTrackingModel.DeRegister.
  const auto found = index_by_thing_.find(thing.id);
  if (found == index_by_thing_.end()) return;
  const std::size_t index = found->second;
  remove_clean(index);
  index_by_thing_.erase(thing.id);
}

void ThingsTracker::notify_spawned(Thing& thing, int ticks_game) {
  if (Model* model = model_for(thing)) model->register_thing(thing, ticks_game);
}

void ThingsTracker::notify_position_changed(Thing& thing, int ticks_game) {
  if (Model* model = model_for(thing)) model->position_changed(thing, ticks_game);
}

void ThingsTracker::notify_despawned(Thing& thing) {
  // ThingsTracker.Remove.
  if (Model* model = model_for(thing)) model->deregister(thing);
}

std::vector<Thing*> ThingsTracker::pawns_in_range_of(Cell cell, float range) const {
  return pawns_.things_in_range_of(cell, range);
}

std::vector<Thing*> ThingsTracker::weapons_in_range_of(Cell cell, float range) const {
  return weapons_.things_in_range_of(cell, range);
}

std::vector<Thing*> ThingsTracker::ammo_in_range_of(Cell cell, float range) const {
  return ammo_.things_in_range_of(cell, range);
}

std::vector<Thing*> ThingsTracker::pawns_near_segment(Cell origin, Cell destination, float range, bool behind,
                                                      bool infront) const {
  return pawns_.things_near_segment(origin, destination, range, behind, infront);
}

std::vector<const Thing*> ThingsTracker::sorted_pawns() const { return pawns_.sorted(); }

std::vector<Thing*> ThingsTracker::Model::things_in_range_of(Cell cell, float range) const {
  // ThingsTrackingModel.ThingsInRangeOf.
  std::vector<Thing*> result;
  const float range_sq = range * range;
  const int count = static_cast<int>(sorted_.size());
  int bottom = 0;
  int top = count;
  int mid = (top + bottom) / 2;
  int limiter = 0;
  while (top != bottom && limiter++ < 20) {
    mid = (top + bottom) / 2;
    const Cell mid_position = sorted_[static_cast<std::size_t>(mid)].thing->position;
    if (static_cast<float>(mid_position.distance_to_squared(cell)) <= range_sq) break;
    if (mid_position.x > cell.x) {
      top = mid - 1;
    } else if (mid_position.x < cell.x) {
      bottom = mid + 1;
    } else {
      break;
    }
  }
  for (int index = mid; index < count; ++index) {
    Thing* t = sorted_[static_cast<std::size_t>(index)].thing;
    const Cell position = t->position;
    if (static_cast<float>(std::abs(position.x - cell.x)) > range) break;
    if (static_cast<float>(position.distance_to_squared(cell)) <= range_sq) result.push_back(t);
  }
  for (int index = mid - 1; index >= 0; --index) {
    Thing* t = sorted_[static_cast<std::size_t>(index)].thing;
    const Cell position = t->position;
    if (static_cast<float>(std::abs(position.x - cell.x)) > range) break;
    if (static_cast<float>(position.distance_to_squared(cell)) <= range_sq) result.push_back(t);
  }
  return result;
}

std::vector<Thing*> ThingsTracker::Model::things_near_segment(Cell origin, Cell destination, float range, bool behind,
                                                              bool infront) const {
  // ThingsTrackingModel.ThingsNearSegment, its two walks as written: the
  // rightward one divides the projection by the length before comparing it
  // with the squared length, the leftward one does not, and both compare the
  // squared cross product with (length + range) squared.
  const Cell direction = destination - origin;
  const auto length_sq = static_cast<float>(direction.x * direction.x + direction.z * direction.z);
  if (length_sq == 0.0f) {
    if (!infront && !behind) return {};
    return things_in_range_of(origin, range);
  }
  int min_x = -mathf::round_to_int(range);
  int max_x = mathf::round_to_int(range);
  if (origin.x > destination.x) {
    min_x += destination.x;
    max_x += origin.x;
  } else {
    min_x += origin.x;
    max_x += destination.x;
  }
  const int count = static_cast<int>(sorted_.size());
  int bottom = 0;
  int mid = 0;
  int top = count;
  int limiter = 0;
  while (top != bottom && limiter++ < 20) {
    mid = (top + bottom) / 2;
    const int mid_x = sorted_[static_cast<std::size_t>(mid)].thing->position.x;
    if (mid_x > min_x && mid_x < max_x) break;
    if (mid_x > max_x) {
      top = mid - 1;
    } else if (mid_x < min_x) {
      bottom = mid + 1;
    } else {
      break;
    }
  }
  const float length = mathf::sqrt(length_sq);
  const float r_length = length + range;
  const float range_sq = range * range;
  const float range_sq_length_sq = r_length * r_length;
  std::vector<Thing*> result;
  for (int index = mid; index < count; ++index) {
    Thing* t = sorted_[static_cast<std::size_t>(index)].thing;
    const Cell position = t->position;
    if (position.x < min_x || position.x > max_x) break;
    const Cell relative = position - origin;
    const float dot =
        static_cast<float>(relative.x * direction.x + relative.z * direction.z) / length;
    if (dot < 0.0f) {
      if (behind && static_cast<float>(relative.length_horizontal_squared()) <= range_sq) result.push_back(t);
      continue;
    }
    if (dot > length_sq) {
      if (infront && static_cast<float>(destination.distance_to_squared(position)) <= range_sq) result.push_back(t);
      continue;
    }
    const auto cross = static_cast<float>(relative.x * direction.z - relative.z * direction.x);
    if (cross * cross <= range_sq_length_sq) result.push_back(t);
  }
  for (int index = mid - 1; index >= 0; --index) {
    Thing* t = sorted_[static_cast<std::size_t>(index)].thing;
    const Cell position = t->position;
    if (position.x < min_x || position.x > max_x) break;
    const Cell relative = position - origin;
    const auto dot = static_cast<float>(relative.x * direction.x + relative.z * direction.z);
    if (dot < 0.0f) {
      if (behind && static_cast<float>(relative.length_horizontal_squared()) <= range_sq) result.push_back(t);
      continue;
    }
    if (dot > length_sq) {
      if (infront && static_cast<float>(destination.distance_to_squared(position)) <= range_sq) result.push_back(t);
      continue;
    }
    const auto cross = static_cast<float>(relative.x * direction.z - relative.z * direction.x);
    if (cross * cross <= range_sq_length_sq) result.push_back(t);
  }
  return result;
}

std::vector<const Thing*> ThingsTracker::Model::sorted() const {
  std::vector<const Thing*> result;
  result.reserve(sorted_.size());
  for (const Entry& entry : sorted_) result.push_back(entry.thing);
  return result;
}

}  // namespace rwsim
