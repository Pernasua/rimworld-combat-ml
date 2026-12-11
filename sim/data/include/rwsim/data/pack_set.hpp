#pragma once

// The pack set a fight runs on (docs/data-pack.md, "Overlay packs"): the
// vanilla pack with rwsim-mod-pack-1 overlay packs layered on it in order,
// and the ruleset they need. Env configs and scenarios name theirs with two
// optional members, "ruleset" (default "vanilla") and "mod_packs" (default
// []), which read_pack_set and write_pack_set read and write for both
// formats; DataPack::load_set loads one.

#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "rwsim/core/json.hpp"
#include "rwsim/core/json_fields.hpp"
#include "rwsim/data/def_fwd.hpp"
#include "rwsim/data/ruleset.hpp"

namespace rwsim {

inline constexpr std::string_view kModPackFormat = "rwsim-mod-pack-1";

struct PackSet {
  Ruleset ruleset = Ruleset::Vanilla;
  // The overlay packs in load order, each a file named by its path relative
  // to the vanilla pack's folder (data/packs/): "mods/combat_extended.json".
  std::vector<std::string> mod_packs;

  friend bool operator==(const PackSet&, const PackSet&) = default;
};

// "ruleset combat_extended, mod packs [mods/combat_extended.json]", for
// messages.
std::string describe_pack_set(const PackSet& set);

// Why a name cannot name an overlay pack (it is empty, or an absolute path
// rather than one relative to the vanilla pack's folder); empty when it can.
std::string mod_pack_name_problem(std::string_view name);

// A ruleset name (kRulesetNames) at the field. Throws std::invalid_argument
// naming the field for anything else.
Ruleset read_ruleset(const json_fields::Field& field);

// The "ruleset" and "mod_packs" members of a document's root object, each
// optional: a name of kRulesetNames, and a list of overlay pack names. The
// root's other members are the caller's to read. Throws
// std::invalid_argument naming the member.
PackSet read_pack_set(const json_fields::Field& root);
// Sets the two members on out, each only when it differs from its default,
// so a document of the vanilla pack set writes neither.
void write_pack_set(Json& out, const PackSet& set);

// An rwsim-mod-pack-1 document and the name its pack set lists it by.
struct ModPack {
  std::string name;
  Json json;
};

// Pack sets loaded once each, for a tool that runs fights of several
// scenarios: every set shares the vanilla pack file and differs by its
// overlay packs.
class PackSetCache {
 public:
  explicit PackSetCache(std::filesystem::path vanilla_file) : vanilla_file_(std::move(vanilla_file)) {}

  // The pack set of these overlay packs (DataPack::load_set), loaded on the
  // first call that names them.
  std::shared_ptr<const DataPack> get(const std::vector<std::string>& mod_packs);

 private:
  std::filesystem::path vanilla_file_;
  std::vector<std::pair<std::vector<std::string>, std::shared_ptr<const DataPack>>> loaded_;
};

}  // namespace rwsim
