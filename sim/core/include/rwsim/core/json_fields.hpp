#pragma once

// Strict readers for the repository's JSON formats (rwsim-scenario-1,
// rwsim-map-1, the env's config and records): every object names its allowed
// keys, every value is checked for its type, and every failure throws
// std::invalid_argument naming the format and the path of the value
// ("teams[1].squads[0].lord").

#include <cstdint>
#include <initializer_list>
#include <stdexcept>
#include <string>
#include <string_view>

#include "rwsim/core/json.hpp"
#include "rwsim/core/types.hpp"

namespace rwsim::json_fields {

[[noreturn]] inline void fail(std::string_view format, std::string_view path, std::string_view message) {
  throw std::invalid_argument(std::string(format) + ": " + std::string(path) + ": " + std::string(message));
}

// A reader for one JSON value at a path inside a document of a format.
class Field {
 public:
  Field(std::string_view format, std::string path, const Json& value)
      : format_(format), path_(std::move(path)), value_(&value) {}

  const std::string& path() const { return path_; }
  const Json& json() const { return *value_; }
  [[noreturn]] void fail(std::string_view message) const { json_fields::fail(format_, path_, message); }

  // An object whose keys are all among the allowed ones.
  void expect_object(std::initializer_list<std::string_view> allowed) const {
    if (!value_->is_object()) fail("expected an object");
    for (const JsonMember& member : value_->as_object()) {
      bool known = false;
      for (const std::string_view key : allowed) known = known || member.key == key;
      if (!known) json_fields::fail(format_, child_path(member.key), "unknown key");
    }
  }
  bool has(std::string_view key) const { return value_->find(key) != nullptr; }
  Field at(std::string_view key) const {
    const Json* child = value_->find(key);
    if (child == nullptr) json_fields::fail(format_, child_path(key), "missing");
    return Field(format_, child_path(key), *child);
  }
  std::size_t size() const {
    if (!value_->is_array()) fail("expected an array");
    return value_->as_array().size();
  }
  Field operator[](std::size_t index) const {
    return Field(format_, path_ + "[" + std::to_string(index) + "]", value_->as_array()[index]);
  }

  std::string string() const {
    if (!value_->is_string()) fail("expected a string");
    return value_->as_string();
  }
  bool boolean() const {
    if (!value_->is_bool()) fail("expected true or false");
    return value_->as_bool();
  }
  std::int64_t int64() const {
    if (!value_->is_int()) fail("expected an integer");
    return value_->as_int64();
  }
  int integer() const {
    const std::int64_t v = int64();
    if (v < INT32_MIN || v > INT32_MAX) fail("integer out of range");
    return static_cast<int>(v);
  }
  float number() const {
    if (!value_->is_number()) fail("expected a number");
    return value_->as_float();
  }
  // {"x": int, "z": int}.
  Cell cell() const {
    expect_object({"x", "z"});
    return {at("x").integer(), at("z").integer()};
  }
  // "north", "east", "south" or "west".
  Rot4 rot() const {
    const std::string name = string();
    if (name == "north") return Rot4::north();
    if (name == "east") return Rot4::east();
    if (name == "south") return Rot4::south();
    if (name == "west") return Rot4::west();
    fail("expected north, east, south or west");
  }

 private:
  std::string child_path(std::string_view key) const {
    return path_.empty() ? std::string(key) : path_ + "." + std::string(key);
  }

  std::string_view format_;
  std::string path_;
  const Json* value_;
};

inline const char* rot_name(Rot4 rot) {
  switch (rot.as_int()) {
    case 0: return "north";
    case 1: return "east";
    case 2: return "south";
    default: return "west";
  }
}

inline Json cell_json(Cell c) {
  Json out = Json::object();
  out.set("x", c.x);
  out.set("z", c.z);
  return out;
}

}  // namespace rwsim::json_fields
