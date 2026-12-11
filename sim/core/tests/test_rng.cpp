#include <array>
#include <cstdint>
#include <limits>
#include <ranges>
#include <vector>

#include "rwsim/core/rng.hpp"
#include "rwsim/core/simple_curve.hpp"
#include "rwsim/test/test.hpp"

using namespace rwsim;

TEST_CASE("Philox4x32-10 matches the Random123 known answers") {
  using Block = std::array<std::uint32_t, 4>;
  CHECK(philox4x32_10({0, 0, 0, 0}, {0, 0}) == (Block{0x6627e8d5, 0xe169c58d, 0xbc57ac4c, 0x9b00dbd8}));
  CHECK(philox4x32_10({0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff}, {0xffffffff, 0xffffffff}) ==
        (Block{0x408f276d, 0x41c83b0e, 0xa20bc7c6, 0x6d5451fd}));
  CHECK(philox4x32_10({0x243f6a88, 0x85a308d3, 0x13198a2e, 0x03707344}, {0xa4093822, 0x299f31d0}) ==
        (Block{0xd16cfe09, 0x94fdcceb, 0x5001e420, 0x24126ea1}));
}

TEST_CASE("A stream is a pure function of the seed and its key") {
  Rand a(42, {7, 3, rng_purpose::kCombat, 1});
  Rand b(42, {7, 3, rng_purpose::kCombat, 1});
  for (int i = 0; i < 16; ++i) CHECK_EQ(a.next_u32(), b.next_u32());
  const std::uint32_t base = Rand(42, {7, 3, rng_purpose::kCombat, 1}).next_u32();
  CHECK(Rand(43, {7, 3, rng_purpose::kCombat, 1}).next_u32() != base);
  CHECK(Rand(42 + (1ull << 32), {7, 3, rng_purpose::kCombat, 1}).next_u32() != base);
  CHECK(Rand(42, {8, 3, rng_purpose::kCombat, 1}).next_u32() != base);
  CHECK(Rand(42, {7, 4, rng_purpose::kCombat, 1}).next_u32() != base);
  CHECK(Rand(42, {7, 3, rng_purpose::kSight, 1}).next_u32() != base);
  CHECK(Rand(42, {7, 3, rng_purpose::kCombat, 2}).next_u32() != base);
}

TEST_CASE("Rand skips draws exactly where Verse.Rand does") {
  Rand r(1, {0, 0, rng_purpose::kCombat, 0});
  CHECK(!r.chance(0.0f));
  CHECK(r.chance(1.0f));
  CHECK(!r.chance(-1.0f));
  CHECK_EQ(r.range(5.0f, 5.0f), 5.0f);
  CHECK_EQ(r.range(3, 3), 3);
  CHECK_EQ(r.range(3, 1), 3);
  CHECK_EQ(r.range_inclusive(4, 4), 4);
  CHECK_EQ(r.range_inclusive(4, 2), 4);
  CHECK_EQ(r.draws(), 0);
  r.chance(0.5f);
  CHECK_EQ(r.draws(), 1);
  r.round_random(2.0f);
  CHECK_EQ(r.draws(), 2);
  r.gaussian();
  CHECK_EQ(r.draws(), 4);
}

TEST_CASE("Rand values stay inside their ranges") {
  Rand r(99, {1, 2, rng_purpose::kWorld, 0});
  double sum = 0.0;
  for (int i = 0; i < 20000; ++i) {
    const float v = r.value();
    REQUIRE(v >= 0.0f && v < 1.0f);
    sum += v;
    const int k = r.range(-3, 4);
    REQUIRE(k >= -3 && k < 4);
    const int j = r.range_inclusive(1, 6);
    REQUIRE(j >= 1 && j <= 6);
    const float f = r.range(2.0f, 3.0f);
    REQUIRE(f >= 2.0f && f <= 3.0f);
  }
  CHECK_NEAR(sum / 20000.0, 0.5, 0.01);
}

TEST_CASE("round_random rounds up with the fractional probability") {
  Rand r(5, {0, 0, rng_purpose::kHealth, 0});
  int ups = 0;
  for (int i = 0; i < 20000; ++i) {
    const int v = r.round_random(2.25f);
    REQUIRE(v == 2 || v == 3);
    if (v == 3) ++ups;
  }
  CHECK_NEAR(ups / 20000.0, 0.25, 0.015);
}

TEST_CASE("Gaussian has the requested centre and width") {
  Rand r(3, {0, 0, rng_purpose::kStats, 0});
  double sum = 0.0;
  double squares = 0.0;
  for (int i = 0; i < 20000; ++i) {
    const double g = r.gaussian(1.0f, 2.0f);
    sum += g;
    squares += g * g;
  }
  const double mean = sum / 20000.0;
  CHECK_NEAR(mean, 1.0, 0.05);
  CHECK_NEAR(squares / 20000.0 - mean * mean, 4.0, 0.2);
}

TEST_CASE("The IList weighted pick follows TryRandomElementByWeight") {
  Rand r(11, {0, 0, rng_purpose::kAi, 0});
  const auto identity = [](float w) { return w; };
  std::vector<float> one{2.0f};
  CHECK(r.try_random_element_by_weight(one, identity) == &one[0]);
  std::vector<float> none{0.0f, -1.0f};
  CHECK(r.try_random_element_by_weight(none, identity) == nullptr);
  CHECK_EQ(r.draws(), 0);
  std::vector<float> weights{1.0f, 0.0f, 3.0f, -2.0f};
  std::array<int, 4> counts{};
  for (int i = 0; i < 20000; ++i) {
    const float* pick = r.try_random_element_by_weight(weights, identity);
    REQUIRE(pick != nullptr);
    ++counts[static_cast<std::size_t>(pick - weights.data())];
  }
  CHECK_EQ(counts[1], 0);
  CHECK_EQ(counts[3], 0);
  CHECK_NEAR(counts[0] / 20000.0, 0.25, 0.015);
}

TEST_CASE("RandomElementByWeight draws once and picks by running sum") {
  Rand r(15, {0, 0, rng_purpose::kAi, 0});
  const auto identity = [](float w) { return w; };
  std::vector<float> one{2.0f};
  CHECK(r.random_element_by_weight(one, identity) == &one[0]);
  std::vector<float> none{0.0f, -1.0f};
  CHECK(r.random_element_by_weight(none, identity) == nullptr);
  CHECK_EQ(r.draws(), 0);
  // A lazy filter is enumerated twice with one draw, unlike the reservoir of
  // TryRandomElementByWeight. The pick is the first element whose running sum
  // of positive weights reaches Value * total, here total 6.
  std::vector<float> weights{1.0f, 0.0f, 2.0f, -2.0f, 3.0f, 7.0f};
  auto below_five = weights | std::views::filter([](float w) { return w < 5.0f; });
  for (int i = 0; i < 2000; ++i) {
    const RngStreamKey key{static_cast<std::uint32_t>(i), 0, rng_purpose::kAi, 0};
    Rand pick_rand(16, key);
    const float* pick = pick_rand.random_element_by_weight(below_five, identity);
    CHECK_EQ(pick_rand.draws(), 1);
    const float threshold = Rand(16, key).value() * 6.0f;
    const float* expected = threshold <= 1.0f ? &weights[0] : threshold <= 3.0f ? &weights[2] : &weights[4];
    CHECK(pick == expected);
  }
}

TEST_CASE("The enumerable weighted pick is the C# reservoir") {
  Rand r(12, {0, 0, rng_purpose::kAi, 0});
  const auto identity = [](float w) { return w; };
  std::vector<float> none{0.0f, -1.0f, 0.0f};
  CHECK(r.try_random_element_by_weight_enumerable(none, identity) == nullptr);
  CHECK_EQ(r.draws(), 0);
  // The leading zero costs nothing; the zero after the first positive weight
  // still draws, and the last element wins a draw in [0, 5) at or above 2.
  std::vector<float> weights{0.0f, 2.0f, 0.0f, 3.0f};
  int last = 0;
  for (int i = 0; i < 20000; ++i) {
    Rand pick_rand(13, {static_cast<std::uint32_t>(i), 0, rng_purpose::kAi, 0});
    const float* pick = pick_rand.try_random_element_by_weight_enumerable(weights, identity);
    REQUIRE(pick == &weights[1] || pick == &weights[3]);
    CHECK_EQ(pick_rand.draws(), 2);
    if (pick == &weights[3]) ++last;
  }
  CHECK_NEAR(last / 20000.0, 0.6, 0.015);
}

TEST_CASE("mtb_event_occurs draws as Rand.MTBEventOccurs does") {
  Rand r(14, {0, 0, rng_purpose::kAi, 0});
  const float inf = std::numeric_limits<float>::infinity();
  CHECK(!r.mtb_event_occurs(inf, 60000.0f, 60.0f));
  CHECK(r.mtb_event_occurs(0.0f, 60000.0f, 60.0f));
  CHECK(r.mtb_event_occurs(-1.0f, 60000.0f, 60.0f));
  CHECK(!r.mtb_event_occurs(1.0f, 0.0f, 60.0f));
  CHECK(!r.mtb_event_occurs(1.0f, 60000.0f, 0.0f));
  CHECK_EQ(r.draws(), 0);
  // A chance of at least 1 always fires on one draw.
  CHECK(r.mtb_event_occurs(1.0f, 60.0f, 60.0f));
  CHECK_EQ(r.draws(), 1);
  // 60 / (100 * 60000) = 1e-5 scales by 8 twice to 6.4e-4 behind a gate of
  // 1/64: one draw when the gate fails, two when it passes.
  for (std::uint32_t i = 0; i < 200; ++i) {
    const RngStreamKey key{i, 0, rng_purpose::kAi, 0};
    Rand twin(15, key);
    Rand rand(15, key);
    const bool fired = rand.mtb_event_occurs(100.0f, 60000.0f, 60.0f);
    const double gate_draw = twin.value();
    if (gate_draw > 1.0 / 64.0) {
      CHECK(!fired);
      CHECK_EQ(rand.draws(), 1);
    } else {
      CHECK_EQ(fired, static_cast<double>(twin.value()) < 1e-5 * 64.0);
      CHECK_EQ(rand.draws(), 2);
    }
  }
}

TEST_CASE("by_curve samples the curve area as Rand.ByCurve does") {
  // Rand.ByCurve over the triangle (0,0) (1,1) (2,0): the doubled segment areas
  // are 1 and 1, so the first draw u picks segment 0 when 2u <= 1 and leaves
  // 2u (or 2u - 1 in segment 1) as the offset over y0 + y1 = 1. The second
  // draw v reflects the offset when Range(0, 0.5) = 0.5v lies above the
  // segment's line at that offset.
  const SimpleCurve triangle({{0.0f, 0.0f}, {1.0f, 1.0f}, {2.0f, 0.0f}});
  int below_half = 0;
  for (std::uint32_t i = 0; i < 4000; ++i) {
    const RngStreamKey key{i, 0, rng_purpose::kScenario, 0};
    Rand r(21, key);
    const float x = r.by_curve(triangle);
    CHECK_EQ(r.draws(), 2);
    Rand replay(21, key);
    float remaining = replay.value() * 2.0f;
    const bool first = !(1.0f < remaining);
    if (!first) remaining -= 1.0f;
    float offset = remaining;
    const float line = first ? offset : 1.0f - offset;
    if (replay.value() * 0.5f > line) offset = 1.0f - offset;
    CHECK_EQ(x, offset + (first ? 0.0f : 1.0f));
    if (x < 0.5f) ++below_half;
  }
  // The area left of 0.5 is 0.125 of the total 1 (sd of the count about 21).
  CHECK(below_half > 400 && below_half < 600);
}

TEST_CASE("by_curve rejects the curves Rand.ByCurve rejects") {
  Rand r(22, {0, 0, rng_purpose::kScenario, 0});
  CHECK_THROWS(r.by_curve(SimpleCurve({{0.0f, 0.0f}, {1.0f, 0.0f}})));
  CHECK_THROWS(r.by_curve(SimpleCurve({{0.0f, 1.0f}, {1.0f, 1.0f}, {2.0f, 0.0f}})));
  CHECK_THROWS(r.by_curve(SimpleCurve({{0.0f, 0.0f}, {1.0f, -1.0f}, {2.0f, 0.0f}})));
  CHECK_EQ(r.draws(), 0);
}

TEST_CASE("Seeded values follow Verse.MurmurHash and Rand.RangeSeeded") {
  // MurmurHash.GetInt(seed, 0) computed by hand from Verse.MurmurHash with
  // uint32 wrapping; Rand.Value maps it as (hash - int.MinValue) / uint.MaxValue.
  CHECK_EQ(murmur_hash_get_int(0u, 0u), 467335754);
  CHECK_EQ(murmur_hash_get_int(12u, 0u), -997633225);
  CHECK_NEAR(rand_value_seeded(5), 0.95550221f, 1e-7f);
  // Pawn_DrawTracker.SeededYOffset for thing id 12: Range(-0.03658537, 0.03658537).
  CHECK_NEAR(rand_range_seeded(-0.03658537f, 0.03658537f, 12), -0.016996069f, 1e-8f);
  CHECK_EQ(rand_range_seeded(1.0f, 1.0f, 7), 1.0f);
}

TEST_CASE("SeededRand continues the game's generator after a reseed") {
  // After Rand.Seed = 5 the draws are MurmurHash.GetInt(5, 0), (5, 1), ...:
  // 1956366987 then -345770990, so the first Value is rand_value_seeded(5).
  SeededRand five(5);
  CHECK_EQ(five.value(), rand_value_seeded(5));
  CHECK_EQ(five.next_int(), -345770990);
  CHECK_EQ(five.draws(), 2U);
  // Lord.SetJob for loadID 1 seeds 193: GetInt(193, 0) = -2109069034, and
  // RangeInclusive(26000, 38000) = 26000 + Abs(-2109069034 % 12001) = 26000 +
  // 1293. The next Value maps GetInt(193, 1) = 492233627 to 0.6146071.
  SeededRand lord(193);
  CHECK_EQ(lord.range_inclusive(26000, 38000), 27293);
  CHECK_NEAR(lord.range(0.0f, 1.0f), 0.6146071f, 1e-7f);
  // No draw for an empty range.
  CHECK_EQ(lord.range_inclusive(4, 4), 4);
  CHECK_EQ(lord.range(2.0f, 2.0f), 2.0f);
  CHECK_EQ(lord.draws(), 2U);
}
