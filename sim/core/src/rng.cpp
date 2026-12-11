#include "rwsim/core/rng.hpp"

#include <cmath>
#include <stdexcept>
#include <vector>

#include "rwsim/core/simple_curve.hpp"
#include "rwsim/core/unity_math.hpp"

namespace rwsim {

namespace {

constexpr std::uint32_t kPhiloxM0 = 0xD2511F53u;
constexpr std::uint32_t kPhiloxM1 = 0xCD9E8D57u;
constexpr std::uint32_t kPhiloxW0 = 0x9E3779B9u;
constexpr std::uint32_t kPhiloxW1 = 0xBB67AE85u;

constexpr float kBelowOne = 0.99999994f;  // the largest float below 1

}  // namespace

std::int32_t murmur_hash_get_int(std::uint32_t seed, std::uint32_t input) {
  std::uint32_t h = input * 3432918353u;
  h = (h << 15) | (h >> 17);
  h *= 461845907u;
  std::uint32_t mixed = seed ^ h;
  mixed = (mixed << 13) | (mixed >> 19);
  mixed = mixed * 5u + 3864292196u;
  mixed ^= 0xA8F3B65Au;
  mixed ^= mixed >> 16;
  mixed *= 2246822507u;
  mixed ^= mixed >> 13;
  mixed *= 3266489909u;
  return static_cast<std::int32_t>(mixed ^ (mixed >> 16));
}

float rand_value_seeded(std::int32_t special_seed) {
  const double hash = static_cast<double>(murmur_hash_get_int(static_cast<std::uint32_t>(special_seed), 0u));
  return static_cast<float>((hash - -2147483648.0) / 4294967295.0);
}

float rand_range_seeded(float min_inclusive, float max_inclusive, std::int32_t special_seed) {
  if (max_inclusive <= min_inclusive) return min_inclusive;
  return rand_value_seeded(special_seed) * (max_inclusive - min_inclusive) + min_inclusive;
}

float SeededRand::value() {
  const double hash = static_cast<double>(next_int());
  return static_cast<float>((hash - -2147483648.0) / 4294967295.0);
}

float SeededRand::range(float min_inclusive, float max_inclusive) {
  if (max_inclusive <= min_inclusive) return min_inclusive;
  return value() * (max_inclusive - min_inclusive) + min_inclusive;
}

int SeededRand::range(int min_inclusive, int max_exclusive) {
  if (max_exclusive <= min_inclusive) return min_inclusive;
  // Mathf.Abs(Int % span): C#'s remainder keeps the dividend's sign.
  const std::int32_t r = next_int() % (max_exclusive - min_inclusive);
  return min_inclusive + (r < 0 ? -r : r);
}

std::array<std::uint32_t, 4> philox4x32_10(std::array<std::uint32_t, 4> counter, std::array<std::uint32_t, 2> key) {
  for (int round = 0; round < 10; ++round) {
    const std::uint64_t product0 = static_cast<std::uint64_t>(kPhiloxM0) * counter[0];
    const std::uint64_t product1 = static_cast<std::uint64_t>(kPhiloxM1) * counter[2];
    const auto high0 = static_cast<std::uint32_t>(product0 >> 32);
    const auto low0 = static_cast<std::uint32_t>(product0);
    const auto high1 = static_cast<std::uint32_t>(product1 >> 32);
    const auto low1 = static_cast<std::uint32_t>(product1);
    counter = {high1 ^ counter[1] ^ key[0], low1, high0 ^ counter[3] ^ key[1], low0};
    key[0] += kPhiloxW0;
    key[1] += kPhiloxW1;
  }
  return counter;
}

Rand::Rand(std::uint64_t seed, RngStreamKey key)
    : key_{static_cast<std::uint32_t>(seed), static_cast<std::uint32_t>(seed >> 32)},
      prefix_{key.tick, key.entity, (static_cast<std::uint32_t>(key.purpose) << 16) | key.sub} {}

std::array<std::uint32_t, 4> Rand::next_block() {
  return philox4x32_10({prefix_[0], prefix_[1], prefix_[2], draw_++}, key_);
}

double Rand::value_double() {
  const auto words = next_block();
  const std::uint64_t mantissa = (static_cast<std::uint64_t>(words[0]) << 21) | (static_cast<std::uint64_t>(words[1]) >> 11);
  return (static_cast<double>(mantissa) + 0.5) * (1.0 / 9007199254740992.0);
}

float Rand::value() {
  const float f = static_cast<float>(value_double());
  return f >= 1.0f ? kBelowOne : f;
}

std::uint32_t Rand::next_u32() { return next_block()[0]; }

std::int32_t Rand::next_int() { return static_cast<std::int32_t>(next_u32()); }

bool Rand::chance(float p) {
  if (p <= 0.0f) return false;
  if (p >= 1.0f) return true;
  return value() < p;
}

float Rand::range(float min, float max) {
  if (max <= min) return min;
  return value() * (max - min) + min;
}

int Rand::range(int min, int max_exclusive) {
  if (max_exclusive <= min) return min;
  const std::int32_t span = max_exclusive - min;
  const std::int32_t r = next_int() % span;
  return min + (r < 0 ? -r : r);
}

float Rand::by_curve(const SimpleCurve& curve) {
  const std::vector<CurvePoint>& points = curve.points();
  if (points.size() < 3) throw std::invalid_argument("Rand::by_curve: the curve has fewer than 3 points");
  if (points.front().y != 0.0f || points.back().y != 0.0f) {
    throw std::invalid_argument("Rand::by_curve: the curve does not start and end at y 0");
  }
  float total = 0.0f;
  for (std::size_t i = 0; i + 1 < points.size(); ++i) {
    if (points[i].y < 0.0f) throw std::invalid_argument("Rand::by_curve: the curve has a point with y < 0");
    total += (points[i + 1].x - points[i].x) * (points[i].y + points[i + 1].y);
  }
  float remaining = range(0.0f, total);
  for (std::size_t j = 0; j + 1 < points.size(); ++j) {
    const float y0 = points[j].y;
    const float y1 = points[j + 1].y;
    const float width = points[j + 1].x - points[j].x;
    const float doubled_area = width * (y0 + y1);
    if (doubled_area < remaining) {
      remaining -= doubled_area;
      continue;
    }
    float offset = remaining / (y0 + y1);
    if (range(0.0f, (y0 + y1) / 2.0f) > mathf::lerp(y0, y1, offset / width)) offset = width - offset;
    return offset + points[j].x;
  }
  throw std::logic_error("Rand::by_curve: no segment was chosen");
}

bool Rand::mtb_event_occurs(float mtb, float mtb_unit, float ticks_since_last_check) {
  if (std::isinf(mtb) && mtb > 0.0f) return false;
  if (mtb <= 0.0f) return true;
  if (mtb_unit <= 0.0f || ticks_since_last_check <= 0.0f) return false;
  double chance = static_cast<double>(ticks_since_last_check) /
                  (static_cast<double>(mtb) * static_cast<double>(mtb_unit));
  if (chance <= 0.0) return false;
  // A small chance is split into a coarse gate and a scaled-up fine test.
  double gate = 1.0;
  if (chance < 0.0001) {
    while (chance < 0.0001) {
      chance *= 8.0;
      gate /= 8.0;
    }
    if (static_cast<double>(value()) > gate) return false;
  }
  return static_cast<double>(value()) < chance;
}

int Rand::round_random(float f) {
  const int whole = static_cast<int>(f);
  const float fraction = std::fmod(f, 1.0f);
  return whole + (value() < fraction ? 1 : 0);
}

float Rand::gaussian(float center_x, float width_factor) {
  const float v1 = value();
  const float v2 = value();
  return mathf::sqrt(-2.0f * mathf::log(v1)) * mathf::sin(mathf::kPi * 2.0f * v2) * width_factor + center_x;
}

}  // namespace rwsim
