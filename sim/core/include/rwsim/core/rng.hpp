#pragma once

// Counter-based randomness (docs/adr/0001). Every draw is a pure function of
// the fight seed and a stream key (tick, acting entity, purpose, sub) plus the
// draw index inside the stream, so a draw added in one area never moves the
// numbers another area sees. The Rand methods mirror Verse.Rand's semantics
// (which calls draw, which skip drawing), not its generator.

#include <array>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <ranges>
#include <type_traits>

namespace rwsim {

class SimpleCurve;

// Philox4x32-10 (Salmon, Moraes, Dror, Shaw 2011).
std::array<std::uint32_t, 4> philox4x32_10(std::array<std::uint32_t, 4> counter, std::array<std::uint32_t, 2> key);

// Purpose ranges per area. Each area defines its own purpose constants inside
// its range in its own header.
namespace rng_purpose {
inline constexpr std::uint16_t kWorld = 0x0100;
inline constexpr std::uint16_t kSight = 0x0200;
inline constexpr std::uint16_t kHealth = 0x0300;
inline constexpr std::uint16_t kStats = 0x0400;
inline constexpr std::uint16_t kCombat = 0x0500;
inline constexpr std::uint16_t kAi = 0x0600;
inline constexpr std::uint16_t kEnv = 0x0700;
inline constexpr std::uint16_t kScenario = 0x0800;
inline constexpr std::uint16_t kData = 0x0900;
}  // namespace rng_purpose

struct RngStreamKey {
  std::uint32_t tick = 0;
  // thingIDNumber of the thing whose action draws (the projectile for an
  // impact, not the victim), or another stable entity number.
  std::uint32_t entity = 0;
  std::uint16_t purpose = 0;
  // Distinguishes several streams with the same purpose in one tick.
  std::uint16_t sub = 0;
};

// Verse.MurmurHash.GetInt: the hash behind the game's own generator.
std::int32_t murmur_hash_get_int(std::uint32_t seed, std::uint32_t input);

// Verse.Rand.ValueSeeded and Verse.Rand.RangeSeeded(float, float, int): one
// value of the game's generator reseeded with the given seed (its first draw,
// MurmurHash of the seed and 0), with no Philox stream involved. The game uses
// them for values fixed by a thing id, such as Pawn_DrawTracker.SeededYOffset.
float rand_value_seeded(std::int32_t special_seed);
float rand_range_seeded(float min_inclusive, float max_inclusive, std::int32_t special_seed);

// Verse.Rand between Rand.PushState(seed) (or Rand.Seed = seed after a push)
// and Rand.PopState: the game's own generator, whose n-th draw after the
// reseed is MurmurHash.GetInt(seed, n). The game reseeds it where a value must
// depend only on an id, as Lord.SetJob does around LordJob.CreateGraph with
// the lord's loadID * 193. The draws follow Verse.Rand's formulas, so the
// numbers are the game's exactly.
class SeededRand {
 public:
  explicit SeededRand(std::int32_t seed) : seed_(static_cast<std::uint32_t>(seed)) {}

  // Rand.Int and Rand.Value (which can return exactly 1, as the game's does).
  std::int32_t next_int() { return murmur_hash_get_int(seed_, iterations_++); }
  float value();
  // Rand.Range(float, float), Rand.Range(int, int) and Rand.RangeInclusive.
  float range(float min_inclusive, float max_inclusive);
  int range(int min_inclusive, int max_exclusive);
  int range_inclusive(int min_inclusive, int max_inclusive) {
    return max_inclusive <= min_inclusive ? min_inclusive : range(min_inclusive, max_inclusive + 1);
  }

  std::uint32_t draws() const { return iterations_; }

 private:
  std::uint32_t seed_;
  std::uint32_t iterations_ = 0;
};

class Rand {
 public:
  Rand(std::uint64_t seed, RngStreamKey key);

  // Uniform in [0, 1). Verse's Rand.Value can return exactly 1; this never does.
  float value();
  // Uniform in (0, 1) with 53 bits.
  double value_double();
  std::uint32_t next_u32();
  // Rand.Int: any int32.
  std::int32_t next_int();

  // Rand.Chance: no draw when p <= 0 or p >= 1.
  bool chance(float p);
  // Rand.Range(float, float): returns min without drawing when max <= min.
  float range(float min, float max);
  // Rand.Range(int, int), max exclusive: min + Abs(Int % (max - min)).
  int range(int min, int max_exclusive);
  // Rand.RangeInclusive: min without drawing when max <= min, else
  // Range(min, max + 1).
  int range_inclusive(int min, int max) { return max <= min ? min : range(min, max + 1); }
  // Rand.RoundRandom: (int)f + (Value < f % 1 ? 1 : 0); always draws.
  int round_random(float f);
  // Rand.Bool: Value < 0.5.
  bool boolean() { return value() < 0.5f; }
  // Rand.Gaussian (Box-Muller with two draws).
  float gaussian(float center_x = 0.0f, float width_factor = 1.0f);

  // Rand.ByCurve: a value distributed like the area under the curve, which
  // needs three or more points, y 0 at both ends and no negative y (throws
  // std::invalid_argument otherwise). One draw picks the segment by twice its
  // area and a second draw reflects the offset when it falls above the line.
  float by_curve(const SimpleCurve& curve);

  // Rand.MTBEventOccurs: whether an event with mean time between occurrences
  // mtb * mtb_unit ticks happens within ticks_since_last_check. Draws nothing
  // for an infinite or non-positive mtb or a non-positive unit or window. A
  // chance below 0.0001 is scaled up by powers of 8 behind a coarse gate draw,
  // so it takes one draw when the gate fails and two when it passes.
  bool mtb_event_occurs(float mtb, float mtb_unit, float ticks_since_last_check);

  // GenCollection.RandomElementByWeight, the same for an IList and a lazy
  // enumerable: one pass sums the weights (negatives count as 0), a single
  // element with positive total is returned without drawing, a total of 0
  // returns nullptr without drawing, and otherwise one draw sets the threshold
  // Value * total and a second pass returns the first element whose running
  // sum of positive weights reaches it (nullptr when float rounding leaves
  // none).
  template <std::ranges::forward_range R, class Weight>
  auto random_element_by_weight(R& items, Weight&& weight)
      -> std::remove_reference_t<std::ranges::range_reference_t<R>>*;

  // GenCollection.TryRandomElementByWeight over an IList: the same draws as
  // random_element_by_weight, but it subtracts each positive weight from
  // Value * total and picks where the remainder reaches 0, so float rounding
  // can move a pick across a boundary. When rounding leaves no pick, C#
  // carries on into its enumerable path over the same list, and so does this.
  template <std::ranges::forward_range R, class Weight>
  auto try_random_element_by_weight(R& items, Weight&& weight)
      -> std::remove_reference_t<std::ranges::range_reference_t<R>>*;

  // GenCollection.TryRandomElementByWeight over a lazy enumerable (a Where or
  // a yield iterator in C#), a one-pass reservoir: leading zero weights are
  // skipped without drawing, the first positive weight is the provisional
  // pick, and every later element draws Range(0, total + weight), weight 0
  // included, and replaces the pick when the draw reaches the old total.
  template <std::ranges::forward_range R, class Weight>
  auto try_random_element_by_weight_enumerable(R& items, Weight&& weight)
      -> std::remove_reference_t<std::ranges::range_reference_t<R>>*;

  std::uint32_t draws() const { return draw_; }

 private:
  std::array<std::uint32_t, 4> next_block();

  std::array<std::uint32_t, 2> key_;
  std::array<std::uint32_t, 3> prefix_;
  std::uint32_t draw_ = 0;
};

template <std::ranges::forward_range R, class Weight>
auto Rand::random_element_by_weight(R& items, Weight&& weight)
    -> std::remove_reference_t<std::ranges::range_reference_t<R>>* {
  float total = 0.0f;
  std::size_t count = 0;
  for (auto& item : items) {
    const float w = weight(item);
    total += w < 0.0f ? 0.0f : w;
    ++count;
  }
  if (count == 1 && total > 0.0f) return &*std::ranges::begin(items);
  if (total <= 0.0f) return nullptr;
  const float threshold = value() * total;
  float sum = 0.0f;
  for (auto& item : items) {
    const float w = weight(item);
    if (!(w <= 0.0f)) {
      sum += w;
      if (sum >= threshold) return &item;
    }
  }
  return nullptr;
}

template <std::ranges::forward_range R, class Weight>
auto Rand::try_random_element_by_weight(R& items, Weight&& weight)
    -> std::remove_reference_t<std::ranges::range_reference_t<R>>* {
  float total = 0.0f;
  std::size_t count = 0;
  for (auto& item : items) {
    const float w = weight(item);
    total += w < 0.0f ? 0.0f : w;
    ++count;
  }
  if (count == 1 && total > 0.0f) return &*std::ranges::begin(items);
  if (total == 0.0f) return nullptr;
  float remaining = total * value();
  for (auto& item : items) {
    const float w = weight(item);
    if (!(w <= 0.0f)) {
      remaining -= w;
      if (remaining <= 0.0f) return &item;
    }
  }
  return try_random_element_by_weight_enumerable(items, weight);
}

template <std::ranges::forward_range R, class Weight>
auto Rand::try_random_element_by_weight_enumerable(R& items, Weight&& weight)
    -> std::remove_reference_t<std::ranges::range_reference_t<R>>* {
  using Element = std::remove_reference_t<std::ranges::range_reference_t<R>>;
  auto it = std::ranges::begin(items);
  const auto end = std::ranges::end(items);
  Element* pick = nullptr;
  float total = 0.0f;
  while (total == 0.0f && it != end) {
    pick = &*it;
    total = weight(*it);
    if (total < 0.0f) total = 0.0f;
    ++it;
  }
  if (total == 0.0f) return nullptr;
  for (; it != end; ++it) {
    float w = weight(*it);
    if (w < 0.0f) w = 0.0f;
    if (range(0.0f, total + w) >= total) pick = &*it;
    total += w;
  }
  return pick;
}

}  // namespace rwsim
