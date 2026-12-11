#include "rwsim/env/observation_log.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <stdexcept>

#include "format_fields.hpp"

namespace rwsim::env {

namespace {

using format_fields::Field;
using format_fields::named;

constexpr std::string_view kAlphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

std::string base64(const std::vector<std::uint8_t>& bytes) {
  std::string out;
  out.reserve((bytes.size() + 2) / 3 * 4);
  for (std::size_t i = 0; i < bytes.size(); i += 3) {
    const std::size_t n = std::min<std::size_t>(3, bytes.size() - i);
    std::uint32_t chunk = static_cast<std::uint32_t>(bytes[i]) << 16;
    if (n > 1) chunk |= static_cast<std::uint32_t>(bytes[i + 1]) << 8;
    if (n > 2) chunk |= static_cast<std::uint32_t>(bytes[i + 2]);
    for (std::size_t k = 0; k < 4; ++k) {
      out += k <= n ? kAlphabet[(chunk >> (18 - 6 * k)) & 0x3f] : '=';
    }
  }
  return out;
}

std::vector<std::uint8_t> unbase64(const Field& field) {
  const std::string text = field.string();
  if (text.size() % 4 != 0) field.fail("base64 text has a length that is not a multiple of 4");
  std::vector<std::uint8_t> out;
  out.reserve(text.size() / 4 * 3);
  for (std::size_t i = 0; i < text.size(); i += 4) {
    std::uint32_t chunk = 0;
    int padding = 0;
    for (std::size_t k = 0; k < 4; ++k) {
      const char c = text[i + k];
      std::uint32_t value = 0;
      if (c == '=' && i + 4 == text.size() && k >= 2) {
        ++padding;
      } else {
        const std::size_t at = kAlphabet.find(c);
        if (at == std::string_view::npos || padding > 0) field.fail("not base64");
        value = static_cast<std::uint32_t>(at);
      }
      chunk = (chunk << 6) | value;
    }
    out.push_back(static_cast<std::uint8_t>(chunk >> 16));
    if (padding < 2) out.push_back(static_cast<std::uint8_t>(chunk >> 8));
    if (padding < 1) out.push_back(static_cast<std::uint8_t>(chunk));
  }
  return out;
}

// Little-endian float32, whatever the host's byte order.
std::vector<std::uint8_t> float_bytes(const std::vector<float>& values) {
  std::vector<std::uint8_t> bytes;
  bytes.reserve(values.size() * 4);
  for (const float v : values) {
    const std::uint32_t bits = std::bit_cast<std::uint32_t>(v);
    for (int k = 0; k < 4; ++k) bytes.push_back(static_cast<std::uint8_t>(bits >> (8 * k)));
  }
  return bytes;
}

std::vector<float> floats_from(const Field& field) {
  const std::vector<std::uint8_t> bytes = unbase64(field);
  if (bytes.size() % 4 != 0) field.fail("float32 data has a length that is not a multiple of 4");
  std::vector<float> values(bytes.size() / 4);
  for (std::size_t i = 0; i < values.size(); ++i) {
    std::uint32_t bits = 0;
    for (int k = 0; k < 4; ++k) bits |= static_cast<std::uint32_t>(bytes[i * 4 + static_cast<std::size_t>(k)]) << (8 * k);
    values[i] = std::bit_cast<float>(bits);
  }
  return values;
}

Json action_json(const std::optional<Action>& action) {
  if (!action) return Json();
  Json out = Json::object();
  out.set("kind", action_kind_name(action->kind));
  out.set("argument", action->argument);
  out.set("target", action->target);
  out.set("destination", action->destination);
  return out;
}

// An rwsim-obs-1 action holds the kind and the argument; rwsim-obs-2 adds
// the Use ability's target and destination.
std::optional<Action> action_from(const Field& field, bool v1) {
  if (field.json().is_null()) return std::nullopt;
  if (v1) {
    field.expect_object({"kind", "argument"});
  } else {
    field.expect_object({"kind", "argument", "target", "destination"});
  }
  Action action;
  action.kind = named(field.at("kind"), kActionKinds, &action_kind_name, "action kind");
  action.argument = field.at("argument").integer();
  if (!v1) {
    action.target = field.at("target").integer();
    action.destination = field.at("destination").integer();
  }
  return action;
}

// A recorded column run and where it goes in the target's row.
struct Columns {
  int from = 0;
  int to = 0;
  int width = 0;
};

// A family as the recorded schema describes it, mapped onto the target's.
struct RecordedFamily {
  std::string name;
  int max_rows = 0;
  int width = 0;
  // The target family's index.
  int target = -1;
  // Each recorded field's columns in the target's row, by field name.
  std::vector<Columns> columns;
};

// An action mask part of the recorded layout and of the target's.
struct MaskPart {
  int from = -1;
  int to = -1;
  int size = 0;
};

}  // namespace

ObservationRecord observation_record(const ObservationSchema& schema, int tick, ThingId pawn, int team,
                                     const ObservationBuffers& in) {
  ObservationRecord record;
  record.tick = tick;
  record.pawn = pawn;
  record.team = team;
  for (const TokenFamily& family : schema.families) {
    ObservedFamily observed;
    observed.name = family.name;
    const auto present = [&](int row) { return in.token_mask[static_cast<std::size_t>(family.mask_offset + row)] != 0; };
    for (int row = 0; row < family.max_rows; ++row) {
      if (present(row)) observed.rows = row + 1;
    }
    for (int row = 0; row < observed.rows; ++row) {
      if (!present(row)) observed.absent.push_back(row);
    }
    const auto begin = in.features.begin() + family.feature_offset;
    observed.features.assign(begin, begin + observed.rows * family.width);
    record.families.push_back(std::move(observed));
  }
  record.action_mask.assign(in.action_mask.begin(), in.action_mask.begin() + schema.action_mask_size);
  return record;
}

void fill_observation(const ObservationSchema& schema, const ObservationRecord& record, const ObservationBuffers& out) {
  if (out.features.size() < static_cast<std::size_t>(schema.feature_size) ||
      out.token_mask.size() < static_cast<std::size_t>(schema.token_mask_size) ||
      out.action_mask.size() < static_cast<std::size_t>(schema.action_mask_size)) {
    throw std::invalid_argument("fill_observation: buffers smaller than the schema's sizes");
  }
  if (record.families.size() != schema.families.size() ||
      record.action_mask.size() != static_cast<std::size_t>(schema.action_mask_size)) {
    throw std::invalid_argument("fill_observation: the record follows another schema");
  }
  std::fill_n(out.features.begin(), schema.feature_size, 0.0f);
  std::fill_n(out.token_mask.begin(), schema.token_mask_size, std::uint8_t{0});
  for (std::size_t f = 0; f < schema.families.size(); ++f) {
    const TokenFamily& family = schema.families[f];
    const ObservedFamily& observed = record.families[f];
    if (observed.name != family.name || observed.rows > family.max_rows ||
        observed.features.size() != static_cast<std::size_t>(observed.rows * family.width) ||
        std::ranges::any_of(observed.absent, [&](int row) { return row < 0 || row >= observed.rows; })) {
      throw std::invalid_argument("fill_observation: the record's " + observed.name + " rows do not fit the schema");
    }
    std::ranges::copy(observed.features, out.features.begin() + family.feature_offset);
    std::fill_n(out.token_mask.begin() + family.mask_offset, observed.rows, std::uint8_t{1});
    for (const int row : observed.absent) out.token_mask[static_cast<std::size_t>(family.mask_offset + row)] = 0;
  }
  std::ranges::copy(record.action_mask, out.action_mask.begin());
}

std::string write_observation_log(const ObservationLog& log) {
  Json header = Json::object();
  header.set("format", kObservationLogFormat);
  header.set("schema", log.schema);
  std::string out = header.dump();
  out += '\n';
  for (const ObservationRecord& record : log.records) {
    Json line = Json::object();
    line.set("tick", record.tick);
    line.set("pawn", record.pawn);
    line.set("team", record.team);
    Json families = Json::object();
    for (const ObservedFamily& family : record.families) {
      if (family.rows == 0) continue;
      Json entry = Json::object();
      entry.set("rows", family.rows);
      entry.set("features", base64(float_bytes(family.features)));
      if (!family.absent.empty()) {
        Json absent = Json::array();
        for (const int row : family.absent) absent.push_back(row);
        entry.set("absent", std::move(absent));
      }
      families.set(family.name, std::move(entry));
    }
    line.set("families", std::move(families));
    line.set("action_mask", base64(record.action_mask));
    line.set("action", action_json(record.action));
    line.set("executed", action_json(record.executed));
    out += line.dump();
    out += '\n';
  }
  return out;
}

ObservationLog read_observation_log(std::string_view text, const ObservationSchema& target) {
  std::vector<std::string_view> lines;
  for (std::size_t at = 0; at < text.size();) {
    const std::size_t end = std::min(text.find('\n', at), text.size());
    if (end > at) lines.push_back(text.substr(at, end - at));
    at = end + 1;
  }
  if (lines.empty()) throw std::invalid_argument("rwsim-obs-2: no header line");
  const Json header_json = Json::parse(lines.front());
  const Field header(kObservationLogFormat, "header", header_json);
  header.expect_object({"format", "schema"});
  const std::string format = header.at("format").string();
  if (format != kObservationLogFormat && format != kObservationLogFormatV1) {
    header.at("format").fail("expected \"rwsim-obs-2\" or \"rwsim-obs-1\"");
  }
  const bool v1 = format == kObservationLogFormatV1;

  const Json target_json = schema_json(target);
  const Field schema = header.at("schema");
  // The action layout: the same kinds, Move and Attack parts, and the
  // ability parts the log has, each mapped onto the target's offsets.
  const Field actions = schema.at("actions");
  const Json& target_actions = target_json.at("actions");
  for (const char* member : {"kinds", "move_size", "move_family", "attack_size", "verb_slots",
                             "attack_target_slots", "attack_option"}) {
    if (!actions.has(member) || actions.at(member).json() != target_actions.at(member)) {
      actions.fail(std::string("the action layout's ") + member + " differs from the target schema's");
    }
  }
  std::vector<MaskPart> parts{
      {actions.at("kind_offset").integer(), target.kind_mask_offset, kActionKinds},
      {actions.at("move_offset").integer(), target.move_mask_offset, kMaxCandidates},
      {actions.at("attack_offset").integer(), target.attack_mask_offset, target.attack_options()}};
  if (actions.has("ability_offset")) {
    if (!target.has_abilities()) actions.fail("the target schema has no ability parts");
    for (const char* member : {"ability_size", "ability_target1_size", "ability_target1_slots",
                               "ability_target2_size"}) {
      if (actions.at(member).json() != target_actions.at(member)) {
        actions.fail(std::string("the action layout's ") + member + " differs from the target schema's");
      }
    }
    parts.push_back({actions.at("ability_offset").integer(), target.ability_mask_offset, kMaxAbilities});
    parts.push_back({actions.at("ability_target1_offset").integer(), target.ability_target1_mask_offset,
                     kMaxAbilities * kAbilityTargets});
    parts.push_back({actions.at("ability_target2_offset").integer(), target.ability_target2_mask_offset,
                     kMaxAbilities * kMaxAbilityCells});
  }
  const int recorded_mask_size = schema.at("action_mask_size").integer();
  for (const MaskPart& part : parts) {
    if (part.from < 0 || part.from + part.size > recorded_mask_size) actions.fail("a part lies outside the mask");
  }

  // The families: each recorded field goes to the target's field of its name
  // and width; the target's other fields stay zero.
  std::vector<RecordedFamily> recorded;
  const Field families = schema.at("families");
  for (std::size_t i = 0; i < families.size(); ++i) {
    RecordedFamily family;
    family.name = families[i].at("name").string();
    family.max_rows = families[i].at("max_rows").integer();
    family.width = families[i].at("width").integer();
    const TokenFamily* into = target.find_family(family.name);
    if (into == nullptr) families[i].fail("the target schema has no family " + family.name);
    family.target = static_cast<int>(into - target.families.data());
    const Field fields = families[i].at("fields");
    for (std::size_t k = 0; k < fields.size(); ++k) {
      const std::string name = fields[k].at("name").string();
      const int width = fields[k].at("width").integer();
      const auto found = std::ranges::find_if(into->fields, [&](const FeatureField& f) { return f.name == name; });
      if (found == into->fields.end() || found->width != width) {
        fields[k].fail("the target's " + family.name + " rows have no field " + name + " of width " +
                       std::to_string(width));
      }
      family.columns.push_back({fields[k].at("offset").integer(), found->offset, width});
    }
    recorded.push_back(std::move(family));
  }

  ObservationLog log;
  log.schema = target_json;
  for (std::size_t n = 1; n < lines.size(); ++n) {
    const Json line_json = Json::parse(lines[n]);
    const Field line(kObservationLogFormat, "line " + std::to_string(n + 1), line_json);
    line.expect_object({"tick", "pawn", "team", "families", "action_mask", "action", "executed"});
    ObservationRecord record;
    record.tick = line.at("tick").integer();
    record.pawn = line.at("pawn").integer();
    record.team = line.at("team").integer();
    for (const TokenFamily& family : target.families) record.families.push_back(ObservedFamily{family.name, 0, {}, {}});
    const Field observed = line.at("families");
    if (!observed.json().is_object()) observed.fail("expected an object");
    for (const JsonMember& member : observed.json().as_object()) {
      const Field entry = observed.at(member.key);
      const auto family = std::ranges::find_if(recorded, [&](const RecordedFamily& f) { return f.name == member.key; });
      if (family == recorded.end()) entry.fail("not a family of the log's schema");
      entry.expect_object({"rows", "features", "absent"});
      const int rows = entry.at("rows").integer();
      const TokenFamily& into = target.families[static_cast<std::size_t>(family->target)];
      if (rows < 1 || rows > family->max_rows || rows > into.max_rows) entry.at("rows").fail("out of range");
      const std::vector<float> features = floats_from(entry.at("features"));
      if (features.size() != static_cast<std::size_t>(rows * family->width)) {
        entry.at("features").fail("holds " + std::to_string(features.size()) + " floats for " + std::to_string(rows) +
                                  " rows");
      }
      ObservedFamily& out = record.families[static_cast<std::size_t>(family->target)];
      out.rows = rows;
      if (entry.has("absent")) {
        // The rows before the last present one the token mask left out,
        // ascending.
        const Field absent = entry.at("absent");
        for (std::size_t k = 0; k < absent.size(); ++k) {
          const int row = absent[k].integer();
          if (row < 0 || row >= rows - 1 || (!out.absent.empty() && row <= out.absent.back())) {
            absent[k].fail("out of range");
          }
          out.absent.push_back(row);
        }
      }
      out.features.assign(static_cast<std::size_t>(rows * into.width), 0.0f);
      for (int row = 0; row < rows; ++row) {
        for (const Columns& columns : family->columns) {
          const auto from = features.begin() + row * family->width + columns.from;
          std::copy(from, from + columns.width, out.features.begin() + row * into.width + columns.to);
        }
      }
    }
    const std::vector<std::uint8_t> mask = unbase64(line.at("action_mask"));
    if (mask.size() != static_cast<std::size_t>(recorded_mask_size)) {
      line.at("action_mask").fail("holds " + std::to_string(mask.size()) + " bytes");
    }
    record.action_mask.assign(static_cast<std::size_t>(target.action_mask_size), 0);
    for (const MaskPart& part : parts) {
      std::copy_n(mask.begin() + part.from, part.size, record.action_mask.begin() + part.to);
    }
    record.action = action_from(line.at("action"), v1);
    record.executed = action_from(line.at("executed"), v1);
    log.records.push_back(std::move(record));
  }
  return log;
}

}  // namespace rwsim::env
