#include <vector>

#include "rwsim/core/linq.hpp"
#include "rwsim/test/test.hpp"

namespace rwsim {
namespace {

TEST_CASE("Enumerable.Sum over floats accumulates in double") {
  // 2^24 + 1 rounds back to 2^24 in float, so a float loop over these ends at
  // 16777216; the double accumulator holds 16777218, which a float can hold.
  const std::vector<float> values{16777216.0f, 1.0f, 1.0f};
  float in_float = 0.0f;
  for (float v : values) in_float += v;
  CHECK_EQ(in_float, 16777216.0f);
  CHECK_EQ(linq::sum(values, [](float v) { return v; }), 16777218.0f);
  CHECK_EQ(linq::sum(std::vector<float>{}, [](float v) { return v; }), 0.0f);
}

}  // namespace
}  // namespace rwsim
