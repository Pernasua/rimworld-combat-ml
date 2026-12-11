#pragma once

// Verse.LocalTargetInfo: a thing or a cell. Converts implicitly from either, as
// the C# struct does.

#include "rwsim/core/types.hpp"

namespace rwsim {

struct Thing;

struct LocalTarget {
  Thing* thing = nullptr;
  Cell cell = Cell::invalid();

  constexpr LocalTarget() = default;
  constexpr LocalTarget(Thing* t) : thing(t) {}
  constexpr LocalTarget(Cell c) : cell(c) {}
  static constexpr LocalTarget invalid() { return {}; }

  constexpr bool has_thing() const { return thing != nullptr; }
  // LocalTargetInfo.IsValid.
  constexpr bool is_valid() const { return thing != nullptr || cell.is_valid(); }
  // LocalTargetInfo.Cell: the thing's held position, else the cell.
  Cell cell_of() const;

  friend constexpr bool operator==(const LocalTarget&, const LocalTarget&) = default;
};

}  // namespace rwsim
