#pragma once

// Verse.TickList and the thing lists of Verse.TickManager. The World owns one
// TickManager; spawning registers a thing's tickability and despawning
// deregisters it (thing_lifecycle.hpp). Ticking a thing (Thing.DoTick and its
// dispatch on the ticker type) belongs to the game, which passes it in as
// do_tick.

#include <utility>
#include <vector>

#include "rwsim/data/common_enums.hpp"
#include "rwsim/world/thing.hpp"

namespace rwsim {

class TickList {
 public:
  // Throws std::logic_error for TickerType::Never, which has no list.
  explicit TickList(TickerType ticker_type);

  TickerType ticker_type() const { return ticker_type_; }
  // TickList.TickInterval: 1, 250 or 2000 ticks between a thing's ticks.
  int tick_interval() const { return static_cast<int>(buckets_.size()); }

  // TickList.RegisterThing and DeregisterThing: queued until the next tick().
  void register_thing(Thing& thing) { to_register_.push_back(&thing); }
  void deregister_thing(Thing& thing) { to_deregister_.push_back(&thing); }

  // TickList.Tick: applies the queued registrations, then the queued
  // deregistrations (each removes the first occurrence from its bucket), then
  // calls do_tick(Thing&) for each thing of bucket ticks_game % interval that
  // is not destroyed, in bucket order. ticks_game is TickManager.TicksGame
  // after DoSingleTick's increment. Things registered or deregistered by
  // do_tick wait for the next tick. The game logs and swallows an exception
  // from a thing's tick; here it propagates.
  template <class F>
  void tick(int ticks_game, F&& do_tick) {
    apply_pending();
    const std::vector<Thing*>& bucket = buckets_[static_cast<std::size_t>(ticks_game % tick_interval())];
    for (std::size_t i = 0; i < bucket.size(); ++i) {
      Thing& thing = *bucket[i];
      if (thing.destroyed) continue;
      do_tick(thing);
    }
  }

  // The things of one bucket, in tick order. TickList.BucketOf puts a thing in
  // bucket thingIDNumber % interval.
  const std::vector<Thing*>& bucket(int index) const { return buckets_.at(static_cast<std::size_t>(index)); }

 private:
  void apply_pending();
  std::vector<Thing*>& bucket_of(const Thing& thing);

  TickerType ticker_type_;
  std::vector<std::vector<Thing*>> buckets_;
  std::vector<Thing*> to_register_;
  std::vector<Thing*> to_deregister_;
};

class TickManager {
 public:
  TickManager();

  // TickManager.TickListFor: holders tick every tick whatever their ticker
  // type; otherwise the def's ticker type picks the list, and Never has none.
  TickList* tick_list_for(const Thing& thing);

  // TickManager.RegisterAllTickabilityFor and DeRegisterAllTickabilityFor.
  void register_all_tickability_for(Thing& thing);
  void deregister_all_tickability_for(Thing& thing);

  // The three TickList.Tick calls of TickManager.DoSingleTick, in its order.
  template <class F>
  void tick(int ticks_game, F&& do_tick) {
    normal_.tick(ticks_game, do_tick);
    rare_.tick(ticks_game, do_tick);
    long_.tick(ticks_game, do_tick);
  }

  const TickList& normal() const { return normal_; }
  const TickList& rare() const { return rare_; }
  const TickList& long_list() const { return long_; }

 private:
  TickList normal_;
  TickList rare_;
  TickList long_;
};

}  // namespace rwsim
