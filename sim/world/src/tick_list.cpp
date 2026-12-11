#include "rwsim/world/tick_list.hpp"

#include <algorithm>
#include <stdexcept>

#include "rwsim/core/ticks.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/world/thing_class.hpp"

namespace rwsim {

namespace {

int interval_of(TickerType ticker_type) {
  switch (ticker_type) {
    case TickerType::Normal:
      return 1;
    case TickerType::Rare:
      return ticks::kRareInterval;
    case TickerType::Long:
      return ticks::kLongInterval;
    case TickerType::Never:
      break;
  }
  throw std::logic_error("TickerType::Never has no tick list");
}

}  // namespace

TickList::TickList(TickerType ticker_type)
    : ticker_type_(ticker_type), buckets_(static_cast<std::size_t>(interval_of(ticker_type))) {}

void TickList::apply_pending() {
  for (Thing* thing : to_register_) bucket_of(*thing).push_back(thing);
  to_register_.clear();
  for (Thing* thing : to_deregister_) {
    std::vector<Thing*>& bucket = bucket_of(*thing);
    const auto it = std::ranges::find(bucket, thing);
    if (it != bucket.end()) bucket.erase(it);
  }
  to_deregister_.clear();
}

std::vector<Thing*>& TickList::bucket_of(const Thing& thing) {
  // Thing.GetHashCode is thingIDNumber once the thing has one, and every
  // thing the World makes does.
  if (thing.id < 0) throw std::logic_error("a thing without an id cannot tick");
  return buckets_[static_cast<std::size_t>(thing.id % tick_interval())];
}

TickManager::TickManager() : normal_(TickerType::Normal), rare_(TickerType::Rare), long_(TickerType::Long) {}

TickList* TickManager::tick_list_for(const Thing& thing) {
  if (implements(thing, ThingInterface::kThingHolder)) return &normal_;
  switch (thing.def->ticker_type) {
    case TickerType::Never:
      return nullptr;
    case TickerType::Normal:
      return &normal_;
    case TickerType::Rare:
      return &rare_;
    case TickerType::Long:
      return &long_;
  }
  throw std::logic_error("unknown ticker type");
}

void TickManager::register_all_tickability_for(Thing& thing) {
  if (TickList* list = tick_list_for(thing)) list->register_thing(thing);
}

void TickManager::deregister_all_tickability_for(Thing& thing) {
  if (TickList* list = tick_list_for(thing)) list->deregister_thing(thing);
}

}  // namespace rwsim
