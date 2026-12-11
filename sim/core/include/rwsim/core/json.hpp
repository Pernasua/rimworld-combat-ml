#pragma once

// A small JSON document model for data packs, records and replays. Objects keep
// their members in insertion order and dump() is deterministic, so the same
// document always serializes to the same bytes.

#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <variant>
#include <vector>

namespace rwsim {

class Json;
struct JsonMember;
using JsonArray = std::vector<Json>;
using JsonObject = std::vector<JsonMember>;

class JsonParseError : public std::runtime_error {
 public:
  JsonParseError(const std::string& message, int line, int column);
  int line() const { return line_; }
  int column() const { return column_; }

 private:
  int line_;
  int column_;
};

// A value read as the wrong type, a missing member, or a number JSON cannot hold.
class JsonTypeError : public std::runtime_error {
 public:
  using std::runtime_error::runtime_error;
};

class Json {
 public:
  enum class Type { Null, Bool, Int, Double, String, Array, Object };

  // The constructors are defined below JsonMember, which must be complete
  // before the variant can be built.
  Json() = default;
  Json(std::nullptr_t);
  // Constrained so pointers do not silently become booleans.
  template <class T>
    requires std::is_same_v<T, bool>
  Json(T b);
  template <class T>
    requires(std::is_integral_v<T> && !std::is_same_v<T, bool>)
  Json(T v);
  Json(double d);
  // Stores the shortest decimal that reads back to f through double, so
  // records stay readable and float fields round-trip exactly.
  Json(float f);
  Json(const char* s);
  Json(std::string s);
  Json(std::string_view s);
  Json(JsonArray a);
  Json(JsonObject o);

  static Json array();
  static Json object();
  // Throws JsonParseError with the line and column of the first problem.
  static Json parse(std::string_view text);

  Type type() const { return static_cast<Type>(value_.index()); }
  bool is_null() const { return type() == Type::Null; }
  bool is_bool() const { return type() == Type::Bool; }
  bool is_int() const { return type() == Type::Int; }
  bool is_number() const { return type() == Type::Int || type() == Type::Double; }
  bool is_string() const { return type() == Type::String; }
  bool is_array() const { return type() == Type::Array; }
  bool is_object() const { return type() == Type::Object; }

  bool as_bool() const;
  // An integer, or a double holding an exact integer.
  std::int64_t as_int64() const;
  int as_int() const;
  double as_double() const;
  // as_double narrowed, which is how the game reads a float.
  float as_float() const { return static_cast<float>(as_double()); }
  const std::string& as_string() const;
  const JsonArray& as_array() const;
  JsonArray& as_array();
  const JsonObject& as_object() const;
  JsonObject& as_object();

  // The first member with this key; nullptr when missing or not an object.
  const Json* find(std::string_view key) const;
  Json* find(std::string_view key);
  const Json& at(std::string_view key) const;
  const Json& at(std::size_t index) const;
  // Replaces the member's value or appends a member. A null becomes an object.
  Json& set(std::string_view key, Json value);
  // Appends an element. A null becomes an array.
  Json& push_back(Json value);
  // Elements of an array or members of an object; 0 for anything else.
  std::size_t size() const;

  // indent < 0 writes a single line; otherwise nested values are indented.
  std::string dump(int indent = -1) const;

  friend bool operator==(const Json& a, const Json& b);

 private:
  template <class T>
  static std::int64_t checked_int64(T v) {
    if constexpr (std::is_unsigned_v<T> && sizeof(T) >= sizeof(std::int64_t)) {
      if (v > static_cast<T>(std::numeric_limits<std::int64_t>::max())) {
        throw JsonTypeError("integer too large for JSON; store it as a string");
      }
    }
    return static_cast<std::int64_t>(v);
  }

  void write(std::string& out, int indent, int depth) const;

  std::variant<std::nullptr_t, bool, std::int64_t, double, std::string, JsonArray, JsonObject> value_;
};

struct JsonMember {
  std::string key;
  Json value;
};

inline bool operator==(const JsonMember& a, const JsonMember& b) { return a.key == b.key && a.value == b.value; }

inline Json::Json(std::nullptr_t) {}
template <class T>
  requires std::is_same_v<T, bool>
Json::Json(T b) : value_(b) {}
template <class T>
  requires(std::is_integral_v<T> && !std::is_same_v<T, bool>)
Json::Json(T v) : value_(checked_int64(v)) {}
inline Json::Json(double d) : value_(d) {}
inline Json::Json(const char* s) : value_(std::string(s)) {}
inline Json::Json(std::string s) : value_(std::move(s)) {}
inline Json::Json(std::string_view s) : value_(std::string(s)) {}
inline Json::Json(JsonArray a) : value_(std::move(a)) {}
inline Json::Json(JsonObject o) : value_(std::move(o)) {}
inline Json Json::array() { return Json(JsonArray{}); }
inline Json Json::object() { return Json(JsonObject{}); }

}  // namespace rwsim
