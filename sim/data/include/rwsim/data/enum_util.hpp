#pragma once

// Enum names for binding and records. Parsing follows System.Enum.Parse as
// Verse.ParseHelper.FromString uses it: the text is trimmed, names are
// case-sensitive, a number is accepted, and a comma-separated list of names is
// ORed together.
//
// RWSIM_ENUM(Name, A, B, C) declares `enum class Name { A, B, C }` with the
// names found by ADL through enum_entries(Name). Flags enums and enums with
// explicit values or back-compatibility aliases define enum_entries by hand.

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

namespace rwsim {

struct EnumEntry {
  std::string_view name;
  std::int64_t value = 0;
};

namespace enum_detail {
// Entries for "A, B, C": the values count up from 0. The views point into the
// given text, which must outlive them (the macro passes a string literal).
std::vector<EnumEntry> sequential_entries(std::string_view names);
}  // namespace enum_detail

// Enum.Parse: a trimmed integer, or comma-separated names whose values are ORed.
bool parse_enum_value(std::span<const EnumEntry> entries, std::string_view text, std::int64_t& out);
// The first entry with this value, or the number as text.
std::string enum_value_name(std::span<const EnumEntry> entries, std::int64_t value);

template <class E>
concept NamedEnum = std::is_enum_v<E> && requires(E e) {
  { enum_entries(e) } -> std::convertible_to<std::span<const EnumEntry>>;
};

// A [Flags] enum loads from a list of names that are ORed
// (DirectXmlToObject.ObjectFromXml). Flags enums declare enum_is_flags(E).
template <class E>
concept FlagsEnum = NamedEnum<E> && requires(E e) {
  { enum_is_flags(e) } -> std::convertible_to<bool>;
};

template <NamedEnum E>
bool parse_enum(std::string_view text, E& out) {
  std::int64_t value = 0;
  if (!parse_enum_value(enum_entries(E{}), text, value)) return false;
  out = static_cast<E>(value);
  return true;
}

template <NamedEnum E>
std::string enum_name(E value) {
  return enum_value_name(enum_entries(E{}), static_cast<std::int64_t>(value));
}

template <FlagsEnum E>
constexpr bool has_flag(E value, E flag) {
  using U = std::underlying_type_t<E>;
  return (static_cast<U>(value) & static_cast<U>(flag)) != 0;
}

}  // namespace rwsim

#define RWSIM_ENUM(Name, ...)                                                                  \
  enum class Name { __VA_ARGS__ };                                                             \
  inline std::span<const ::rwsim::EnumEntry> enum_entries(Name) {                              \
    static const std::vector<::rwsim::EnumEntry> entries =                                     \
        ::rwsim::enum_detail::sequential_entries(#__VA_ARGS__);                                \
    return entries;                                                                            \
  }

// Bit operators for a flags enum.
#define RWSIM_FLAGS_OPERATORS(Name)                                                            \
  constexpr Name operator|(Name a, Name b) {                                                   \
    using U = std::underlying_type_t<Name>;                                                    \
    return static_cast<Name>(static_cast<U>(a) | static_cast<U>(b));                           \
  }                                                                                            \
  constexpr Name operator&(Name a, Name b) {                                                   \
    using U = std::underlying_type_t<Name>;                                                    \
    return static_cast<Name>(static_cast<U>(a) & static_cast<U>(b));                           \
  }                                                                                            \
  constexpr Name operator~(Name a) {                                                           \
    using U = std::underlying_type_t<Name>;                                                    \
    return static_cast<Name>(~static_cast<U>(a));                                              \
  }                                                                                            \
  constexpr Name& operator|=(Name& a, Name b) { return a = a | b; }                            \
  constexpr Name& operator&=(Name& a, Name b) { return a = a & b; }                            \
  constexpr bool enum_is_flags(Name) { return true; }
