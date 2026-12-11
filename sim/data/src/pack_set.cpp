#include "rwsim/data/pack_set.hpp"

#include <algorithm>
#include <string>

#include "rwsim/data/data_pack.hpp"

namespace rwsim {

namespace {

using json_fields::Field;

std::string ruleset_choices() {
  std::string out;
  for (std::size_t i = 0; i < kRulesetNames.size(); ++i) {
    out += (i == 0 ? "" : i + 1 == kRulesetNames.size() ? " or " : ", ") + std::string(kRulesetNames[i]);
  }
  return out;
}

}  // namespace

std::string describe_pack_set(const PackSet& set) {
  std::string out = "ruleset " + std::string(ruleset_name(set.ruleset)) + ", mod packs [";
  for (std::size_t i = 0; i < set.mod_packs.size(); ++i) out += (i == 0 ? "" : ", ") + set.mod_packs[i];
  return out + "]";
}

std::string mod_pack_name_problem(std::string_view name) {
  if (name.empty()) return "expected the path of an overlay pack relative to data/packs";
  if (std::filesystem::path(name).is_absolute()) {
    return "expected a path relative to data/packs, not the absolute path \"" + std::string(name) + "\"";
  }
  return {};
}

Ruleset read_ruleset(const Field& field) {
  const std::optional<Ruleset> ruleset = ruleset_from_name(field.string());
  if (!ruleset.has_value()) field.fail("expected " + ruleset_choices());
  return *ruleset;
}

PackSet read_pack_set(const Field& root) {
  PackSet set;
  if (root.has("ruleset")) set.ruleset = read_ruleset(root.at("ruleset"));
  if (root.has("mod_packs")) {
    const Field list = root.at("mod_packs");
    for (std::size_t i = 0; i < list.size(); ++i) {
      std::string name = list[i].string();
      if (const std::string problem = mod_pack_name_problem(name); !problem.empty()) list[i].fail(problem);
      set.mod_packs.push_back(std::move(name));
    }
  }
  return set;
}

void write_pack_set(Json& out, const PackSet& set) {
  if (set.ruleset != Ruleset::Vanilla) out.set("ruleset", ruleset_name(set.ruleset));
  if (!set.mod_packs.empty()) {
    Json list = Json::array();
    for (const std::string& name : set.mod_packs) list.push_back(name);
    out.set("mod_packs", std::move(list));
  }
}

std::shared_ptr<const DataPack> PackSetCache::get(const std::vector<std::string>& mod_packs) {
  const auto found = std::ranges::find(loaded_, mod_packs, &decltype(loaded_)::value_type::first);
  if (found != loaded_.end()) return found->second;
  std::shared_ptr<const DataPack> pack = DataPack::load_set(vanilla_file_, mod_packs);
  loaded_.emplace_back(mod_packs, pack);
  return pack;
}

}  // namespace rwsim
