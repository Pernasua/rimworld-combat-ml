#pragma once

// System.Linq.Enumerable where the game's class library (Unity's Mono
// System.Core) gives float results that a plain float loop would not.

#include <ranges>

namespace rwsim::linq {

// Enumerable.Sum over floats, directly or through a selector: the accumulator
// is a double and the total is rounded to float once, at the end.
template <std::ranges::input_range R, class Selector>
float sum(R&& items, Selector&& selector) {
  double total = 0.0;
  for (auto&& item : items) total += static_cast<double>(static_cast<float>(selector(item)));
  return static_cast<float>(total);
}

}  // namespace rwsim::linq
