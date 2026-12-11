#include "rwsim/core/parse.hpp"

#include <charconv>
#include <limits>
#include <string>

namespace rwsim::parse {

std::string_view trim(std::string_view text) {
  const auto is_space = [](char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; };
  while (!text.empty() && is_space(text.front())) text.remove_prefix(1);
  while (!text.empty() && is_space(text.back())) text.remove_suffix(1);
  return text;
}

bool to_double(std::string_view text, double& out) {
  text = trim(text);
  if (!text.empty() && text.front() == '+') text.remove_prefix(1);
  if (text.empty()) return false;
  double value = 0.0;
  const auto [ptr, ec] = std::from_chars(text.data(), text.data() + text.size(), value);
  if (ec != std::errc() || ptr != text.data() + text.size()) return false;
  out = value;
  return true;
}

bool to_float(std::string_view text, float& out) {
  double value = 0.0;
  if (!to_double(text, value)) return false;
  out = static_cast<float>(value);
  return true;
}

bool to_int64(std::string_view text, std::int64_t& out) {
  text = trim(text);
  if (!text.empty() && text.front() == '+') text.remove_prefix(1);
  if (text.empty()) return false;
  std::int64_t value = 0;
  const auto [ptr, ec] = std::from_chars(text.data(), text.data() + text.size(), value);
  if (ec != std::errc() || ptr != text.data() + text.size()) return false;
  out = value;
  return true;
}

bool to_int(std::string_view text, int& out) {
  std::int64_t value = 0;
  if (!to_int64(text, value)) return false;
  if (value < INT32_MIN || value > INT32_MAX) return false;
  out = static_cast<int>(value);
  return true;
}

bool to_bool(std::string_view text, bool& out) {
  text = trim(text);
  std::string lower(text);
  for (char& c : lower) c = static_cast<char>(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
  if (lower == "true") {
    out = true;
    return true;
  }
  if (lower == "false") {
    out = false;
    return true;
  }
  return false;
}

namespace {

template <class T, class Conv>
bool tuple(std::string_view text, T* out, int count, Conv conv) {
  text = trim(text);
  if (!text.empty() && text.front() == '(') text.remove_prefix(1);
  if (!text.empty() && text.back() == ')') text.remove_suffix(1);
  for (int i = 0; i < count; ++i) {
    const std::size_t comma = text.find(',');
    const bool last = i == count - 1;
    if (last != (comma == std::string_view::npos)) return false;
    const std::string_view part = last ? text : text.substr(0, comma);
    if (!conv(part, out[i])) return false;
    if (!last) text.remove_prefix(comma + 1);
  }
  return true;
}

}  // namespace

bool float_tuple(std::string_view text, float* out, int count) {
  return tuple(text, out, count, [](std::string_view s, float& v) { return to_float(s, v); });
}

bool int_tuple(std::string_view text, int* out, int count) {
  return tuple(text, out, count, [](std::string_view s, int& v) { return to_int(s, v); });
}

bool float_range(std::string_view text, float& min, float& max) {
  // FloatRange.FromString splits on '~' and reads the first two parts.
  const std::size_t sep = text.find('~');
  if (sep == std::string_view::npos) {
    if (!to_float(text, min)) return false;
    max = min;
    return true;
  }
  std::string_view rest = text.substr(sep + 1);
  return to_float(text.substr(0, sep), min) && to_float(rest.substr(0, rest.find('~')), max);
}

bool int_range(std::string_view text, int& min, int& max) {
  // IntRange.FromString splits on '~' and reads the first two parts; an empty
  // side is open (int.MinValue or int.MaxValue).
  const std::size_t sep = text.find('~');
  if (sep == std::string_view::npos) {
    if (!to_int(text, min)) return false;
    max = min;
    return true;
  }
  const std::string_view low = text.substr(0, sep);
  std::string_view high = text.substr(sep + 1);
  high = high.substr(0, high.find('~'));
  if (low.empty()) {
    min = std::numeric_limits<int>::min();
  } else if (!to_int(low, min)) {
    return false;
  }
  if (high.empty()) {
    max = std::numeric_limits<int>::max();
  } else if (!to_int(high, max)) {
    return false;
  }
  return true;
}

}  // namespace rwsim::parse
