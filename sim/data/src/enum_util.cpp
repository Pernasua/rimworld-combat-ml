#include "rwsim/data/enum_util.hpp"

#include "rwsim/core/parse.hpp"

namespace rwsim {

namespace enum_detail {

std::vector<EnumEntry> sequential_entries(std::string_view names) {
  std::vector<EnumEntry> entries;
  std::int64_t value = 0;
  while (!names.empty()) {
    const std::size_t comma = names.find(',');
    const std::string_view name = parse::trim(names.substr(0, comma));
    if (!name.empty()) entries.push_back({name, value++});
    if (comma == std::string_view::npos) break;
    names.remove_prefix(comma + 1);
  }
  return entries;
}

}  // namespace enum_detail

bool parse_enum_value(std::span<const EnumEntry> entries, std::string_view text, std::int64_t& out) {
  text = parse::trim(text);
  if (text.empty()) return false;
  // Enum.Parse reads a leading digit or sign as a number.
  if ((text.front() >= '0' && text.front() <= '9') || text.front() == '-' || text.front() == '+') {
    return parse::to_int64(text, out);
  }
  std::int64_t result = 0;
  while (true) {
    const std::size_t comma = text.find(',');
    const std::string_view name = parse::trim(text.substr(0, comma));
    bool found = false;
    for (const EnumEntry& entry : entries) {
      if (entry.name == name) {
        result |= entry.value;
        found = true;
        break;
      }
    }
    if (!found) return false;
    if (comma == std::string_view::npos) break;
    text.remove_prefix(comma + 1);
  }
  out = result;
  return true;
}

std::string enum_value_name(std::span<const EnumEntry> entries, std::int64_t value) {
  for (const EnumEntry& entry : entries) {
    if (entry.value == value) return std::string(entry.name);
  }
  return std::to_string(value);
}

}  // namespace rwsim
