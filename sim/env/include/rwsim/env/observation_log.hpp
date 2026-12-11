#pragma once

// rwsim-obs-2 (docs/formats.md): the policy decisions of a fight as the
// policy saw them (DESIGN.md "Network", "Growing inputs"), so old
// observations replay through a migrated encoder. JSON Lines: a header line
// with the format and the schema the log was written under (schema_json),
// then one line per decision with the tick, the pawn, its team, per token
// family its row count and the rows' floats (little-endian float32, base64),
// the action mask (base64 bytes), the policy's action and the action that
// executed after the tier's execution noise (null when the decision was never
// answered). rwsim-obs-1, the format before Use ability, held an action as
// its kind and argument only; the reader takes both.
//
// A reader given a newer schema maps the log onto it by name: a family the
// log does not hold is absent (no rows) in every decision; a recorded family
// keeps its rows, each recorded field in the target's columns of the field of
// its name (a schema that appends fields to a family, as v2 does to v1's,
// leaves the new columns zero); the action mask's kinds, Move and Attack
// parts go to the target's offsets and ability parts the log lacks stay
// masked. A recorded family or field the target lacks (or of another width),
// more rows than the target allows, or kinds, Move or Attack parts that
// differ throw std::invalid_argument: those changes need a migration of their
// own.

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "rwsim/core/json.hpp"
#include "rwsim/env/mask.hpp"
#include "rwsim/env/observation.hpp"
#include "rwsim/world/ids.hpp"

namespace rwsim::env {

inline constexpr std::string_view kObservationLogFormat = "rwsim-obs-2";
inline constexpr std::string_view kObservationLogFormatV1 = "rwsim-obs-1";

struct ObservedFamily {
  std::string name;
  // The family's rows up to its last present one and their floats (rows *
  // the family's width), and the rows among them the token mask leaves out,
  // ascending: a verb row sits at its slot, so a pawn without a primary
  // verb (or, under Combat Extended, without an aim mode) leaves rows
  // before its melee row out.
  int rows = 0;
  std::vector<float> features;
  std::vector<int> absent;
  friend bool operator==(const ObservedFamily&, const ObservedFamily&) = default;
};

struct ObservationRecord {
  int tick = 0;
  ThingId pawn = kNoThing;
  int team = -1;
  // Every family of the schema, in its order.
  std::vector<ObservedFamily> families;
  std::vector<std::uint8_t> action_mask;
  // The policy's action, and the one that ran after execution noise.
  std::optional<Action> action;
  std::optional<Action> executed;
  friend bool operator==(const ObservationRecord&, const ObservationRecord&) = default;
};

struct ObservationLog {
  // schema_json of the schema the records follow.
  Json schema;
  std::vector<ObservationRecord> records;
  friend bool operator==(const ObservationLog&, const ObservationLog&) = default;
};

// A decision's record from one slot of flat buffers of the schema.
ObservationRecord observation_record(const ObservationSchema& schema, int tick, ThingId pawn, int team,
                                     const ObservationBuffers& in);
// Writes a record read under the schema into one slot of flat buffers:
// zeros past each family's rows, the token mask from the row counts less the
// absent rows, the action mask. Throws std::invalid_argument for buffers
// smaller than the schema's sizes or a record of another schema.
void fill_observation(const ObservationSchema& schema, const ObservationRecord& record, const ObservationBuffers& out);

std::string write_observation_log(const ObservationLog& log);
// Reads a log onto the target schema; the result's schema is the target's
// schema_json and its records follow the target's families.
ObservationLog read_observation_log(std::string_view text, const ObservationSchema& target);

}  // namespace rwsim::env
