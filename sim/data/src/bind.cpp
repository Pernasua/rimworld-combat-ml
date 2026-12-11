#include "rwsim/data/bind.hpp"

#include <algorithm>
#include <cmath>
#include <sstream>

#include "rwsim/core/parse.hpp"

namespace rwsim {

namespace {

bool equals_ignore_case(std::string_view a, std::string_view b) {
  if (a.size() != b.size()) return false;
  for (std::size_t i = 0; i < a.size(); ++i) {
    const auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; };
    if (lower(a[i]) != lower(b[i])) return false;
  }
  return true;
}

void write_counts(std::ostringstream& out, std::string_view title, const std::map<std::string, int>& counts,
                  std::size_t limit) {
  int total = 0;
  for (const auto& [key, count] : counts) total += count;
  out << title << ": " << counts.size() << " distinct, " << total << " total\n";
  std::vector<std::pair<std::string, int>> sorted(counts.begin(), counts.end());
  std::stable_sort(sorted.begin(), sorted.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
  for (std::size_t i = 0; i < sorted.size() && i < limit; ++i) {
    out << "  " << sorted[i].second << "  " << sorted[i].first << "\n";
  }
}

}  // namespace

std::string BindReport::summary() const {
  std::ostringstream out;
  write_counts(out, "unbound members", unbound_members, 40);
  write_counts(out, "missing def references", missing_refs, 40);
  write_counts(out, "unknown classes", unknown_classes, 40);
  out << "load errors: " << load_errors.size() << "\n";
  for (std::size_t i = 0; i < load_errors.size() && i < 20; ++i) out << "  " << load_errors[i] << "\n";
  out << "skipped def types: " << skipped_def_types.size() << "\n";
  return out.str();
}

BindContext::BindContext(const DataPack& pack, BindReport* report, std::string_view def_type,
                         std::string_view def_name)
    : pack_(pack), report_(report), def_type_(def_type), def_name_(def_name) {}

std::string BindContext::path() const {
  std::string out = def_type_;
  for (const std::string& segment : segments_) out += segment;
  return out;
}

void BindContext::fail(std::string_view message) const {
  throw BindError(def_type_ + " " + def_name_ + ": " + path() + ": " + std::string(message));
}

void BindContext::note_unbound(std::string_view member) {
  if (report_ != nullptr) ++report_->unbound_members[path() + "." + std::string(member)];
}

void BindContext::note_missing_ref(std::string_view def_type, std::string_view name) {
  if (report_ != nullptr) ++report_->missing_refs[std::string(def_type) + ":" + std::string(name) + " at " + path()];
}

void BindContext::note_unknown_class(std::string_view class_name) {
  if (report_ != nullptr) ++report_->unknown_classes[path() + "(" + std::string(class_name) + ")"];
}

void BindContext::note_load_error(std::string_view message) {
  if (report_ == nullptr) return;
  report_->load_errors.push_back(def_type_ + " " + def_name_ + ": " + path() + ": " + std::string(message));
}

FieldBinder::FieldBinder(BindContext& ctx, const JsonObject& object)
    : ctx_(ctx), object_(object), used_(object.size(), false) {}

bool FieldBinder::matches(std::string_view key, std::string_view name, std::string_view alias) {
  return key == name || (!alias.empty() && equals_ignore_case(key, alias));
}

void FieldBinder::type_name(std::string_view name, std::string& out) {
  std::string text;
  field(name, text);
  if (!text.empty()) out = std::string(bind_detail::strip_namespace(text));
}

void FieldBinder::ignore(std::initializer_list<std::string_view> names) {
  for (std::size_t i = 0; i < object_.size(); ++i) {
    if (std::find(names.begin(), names.end(), object_[i].key) != names.end()) used_[i] = true;
  }
}

void FieldBinder::remaining(Json& out) {
  JsonObject rest;
  for (std::size_t i = 0; i < object_.size(); ++i) {
    if (used_[i] || object_[i].key.starts_with("@")) continue;
    used_[i] = true;
    rest.push_back(object_[i]);
  }
  out = Json(std::move(rest));
}

void FieldBinder::finish(bool report_unused) {
  if (!report_unused || unknown_class_) return;
  for (std::size_t i = 0; i < object_.size(); ++i) {
    // DirectXmlToObject reads Class and IsNull (consumed by the reader that chose
    // to bind this object) and passes over every other attribute.
    const std::string& key = object_[i].key;
    if (!used_[i] && (!key.starts_with("@") || key == "@Class")) ctx_.note_unbound(key);
  }
}

void read_text(BindContext& ctx, std::string_view text, bool& out) {
  if (!parse::to_bool(text, out)) ctx.fail("not a bool: '" + std::string(text) + "'");
}

void read_text(BindContext& ctx, std::string_view text, int& out) {
  if (parse::to_int(text, out)) return;
  float value = 0.0f;
  if (!parse::to_float(text, value) || !std::isfinite(value)) ctx.fail("not an int: '" + std::string(text) + "'");
  // The game logs "Parsed ... as int" and truncates like a C# cast.
  out = static_cast<int>(value);
}

void read_text(BindContext& ctx, std::string_view text, std::int64_t& out) {
  if (!parse::to_int64(text, out)) ctx.fail("not a long: '" + std::string(text) + "'");
}

void read_text(BindContext& ctx, std::string_view text, float& out) {
  if (!parse::to_float(text, out)) ctx.fail("not a float: '" + std::string(text) + "'");
}

void read_text(BindContext& ctx, std::string_view text, double& out) {
  if (!parse::to_double(text, out)) ctx.fail("not a double: '" + std::string(text) + "'");
}

void read_text(BindContext& ctx, std::string_view text, std::string& out) {
  out.clear();
  for (std::size_t i = 0; i < text.size(); ++i) {
    if (text[i] == '\\' && i + 1 < text.size() && text[i + 1] == 'n') {
      out += '\n';
      ++i;
    } else {
      out += text[i];
    }
  }
}

void read_text(BindContext& ctx, std::string_view text, FloatRange& out) {
  if (!parse::float_range(text, out.min, out.max)) ctx.fail("not a FloatRange: '" + std::string(text) + "'");
}

void read_text(BindContext& ctx, std::string_view text, IntRange& out) {
  if (!parse::int_range(text, out.min, out.max)) ctx.fail("not an IntRange: '" + std::string(text) + "'");
}

void read_text(BindContext& ctx, std::string_view text, IntVec2& out) {
  int values[2];
  if (!parse::int_tuple(text, values, 2)) ctx.fail("not an IntVec2: '" + std::string(text) + "'");
  out = {values[0], values[1]};
}

void read_text(BindContext& ctx, std::string_view text, ColorInt& out) {
  // ParseHelper.ParseColorInt trims any leading run of '(', 'R', 'G', 'B', 'A'
  // and trailing ')', splits on commas and reads each part permissively. A part
  // past the third is read as alpha only when there are exactly four.
  const std::size_t start = text.find_first_not_of("(RGBA");
  std::string_view rest = start == std::string_view::npos ? std::string_view() : text.substr(start);
  while (!rest.empty() && rest.back() == ')') rest.remove_suffix(1);
  std::vector<std::string_view> parts;
  for (std::size_t comma = rest.find(','); comma != std::string_view::npos; comma = rest.find(',')) {
    parts.push_back(rest.substr(0, comma));
    rest.remove_prefix(comma + 1);
  }
  parts.push_back(rest);
  if (parts.size() < 3) ctx.fail("not a ColorInt: '" + std::string(text) + "'");
  ColorInt color(0, 0, 0, 255);
  read_text(ctx, parts[0], color.r);
  read_text(ctx, parts[1], color.g);
  read_text(ctx, parts[2], color.b);
  if (parts.size() == 4) read_text(ctx, parts[3], color.a);
  out = color;
}

void read_text(BindContext& ctx, std::string_view text, Cell& out) {
  int values[3];
  if (!parse::int_tuple(text, values, 3)) ctx.fail("not an IntVec3: '" + std::string(text) + "'");
  out = {values[0], values[2]};
}

void read_text(BindContext& ctx, std::string_view text, Vector3& out) {
  float values[3];
  if (!parse::float_tuple(text, values, 3)) ctx.fail("not a Vector3: '" + std::string(text) + "'");
  out = {values[0], values[1], values[2]};
}

void read_text(BindContext& ctx, std::string_view text, Rot4& out) {
  // Rot4.FromString: an integer, or one of the four names.
  int value = 0;
  if (parse::to_int(text, value)) {
    out = Rot4(value);
    return;
  }
  static constexpr std::string_view kNames[] = {"North", "East", "South", "West"};
  for (int i = 0; i < 4; ++i) {
    if (text == kNames[i]) {
      out = Rot4(i);
      return;
    }
  }
  // The game logs the error and uses North.
  ctx.note_load_error("not a Rot4: '" + std::string(text) + "'");
  out = Rot4::north();
}

void read_text(BindContext& ctx, std::string_view text, CurvePoint& out) {
  if (!SimpleCurve::parse_point(text, out)) ctx.fail("not a curve point: '" + std::string(text) + "'");
}

namespace bind_detail {

bool is_null(const Json& value) {
  if (!value.is_object()) return false;
  const Json* attribute = value.find("@IsNull");
  return attribute != nullptr && attribute->is_string() && equals_ignore_case(attribute->as_string(), "true");
}

const std::string& scalar_text(BindContext& ctx, const Json& value) {
  static const std::string kEmpty;
  if (value.is_string()) return value.as_string();
  if (value.is_object()) {
    const std::string* text = &kEmpty;
    for (const JsonMember& member : value.as_object()) {
      if (member.key == "#text" && member.value.is_string()) {
        text = &member.value.as_string();
      } else if (!member.key.starts_with("@")) {
        ctx.fail("expected text, found element <" + member.key + ">");
      }
    }
    return *text;
  }
  ctx.fail("expected text");
}

std::string_view strip_namespace(std::string_view type_name) {
  const std::size_t dot = type_name.rfind('.');
  return dot == std::string_view::npos ? type_name : type_name.substr(dot + 1);
}

}  // namespace bind_detail

}  // namespace rwsim
