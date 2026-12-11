#include "rwsim/data/data_pack.hpp"

#include <algorithm>
#include <bit>
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "rwsim/core/dotnet_sort.hpp"
#include "rwsim/core/io.hpp"
#include "rwsim/core/json.hpp"
#include "rwsim/core/json_fields.hpp"
#include "rwsim/data/ability_defs.hpp"
#include "rwsim/data/bind.hpp"
#include "rwsim/data/body_defs.hpp"
#include "rwsim/data/ce_defs.hpp"
#include "rwsim/data/damage_defs.hpp"
#include "rwsim/data/faction_defs.hpp"
#include "rwsim/data/hediff_defs.hpp"
#include "rwsim/data/job_defs.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/need_defs.hpp"
#include "rwsim/data/pawn_kind_defs.hpp"
#include "rwsim/data/recipe_defs.hpp"
#include "rwsim/data/royalty_defs.hpp"
#include "rwsim/data/stat_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/data/verb_properties.hpp"

namespace rwsim {

struct DataPack::Registries {
#define RWSIM_REGISTRY_MEMBER(T) Registry<T> for_##T;
  RWSIM_REGISTERED_DEF_TYPES(RWSIM_REGISTRY_MEMBER)
#undef RWSIM_REGISTRY_MEMBER
};

#define RWSIM_DEFINE_DEFS(T) \
  template <>                \
  const Registry<T>& DataPack::defs<T>() const { return registries_->for_##T; }
RWSIM_REGISTERED_DEF_TYPES(RWSIM_DEFINE_DEFS)
#undef RWSIM_DEFINE_DEFS

namespace {

constexpr std::string_view kFormat = "rwsim-defs-1";

const Json& require_member(const Json& object, std::string_view key, std::string_view what) {
  const Json* value = object.find(key);
  if (value == nullptr) throw BindError("pack: missing \"" + std::string(key) + "\" (" + std::string(what) + ")");
  return *value;
}

std::string read_string(const Json& object, std::string_view key) {
  const Json* value = object.find(key);
  if (value == nullptr || value->is_null()) return {};
  if (!value->is_string()) throw BindError("pack: \"" + std::string(key) + "\" is not a string");
  return value->as_string();
}

// The defs of one type in DefDatabase order, as the passes see them: objects of
// the pack's and the overlay packs' documents, which outlive the load.
struct DefList {
  std::string type;
  // The pack's value for the type, which pass 1 refuses unless it is a list;
  // null for a type only overlay packs list.
  const Json* value = nullptr;
  std::vector<const Json*> defs;
};

// A def's defName; empty for an entry without one, which pass 1 refuses.
std::string_view def_name_of(const Json& def) {
  const Json* name = def.is_object() ? def.find("defName") : nullptr;
  return name != nullptr && name->is_string() ? std::string_view(name->as_string()) : std::string_view();
}

// The pack's def lists in its type order. A type listed twice would misalign
// the passes.
std::vector<DefList> pack_def_lists(const Json& defs) {
  std::vector<DefList> lists;
  for (const JsonMember& member : defs.as_object()) {
    for (const DefList& seen : lists) {
      if (seen.type == member.key) throw BindError("pack: def type " + member.key + " is listed twice");
    }
    DefList& list = lists.emplace_back();
    list.type = member.key;
    list.value = &member.value;
    if (member.value.is_array()) {
      for (const Json& def : member.value.as_array()) list.defs.push_back(&def);
    }
  }
  return lists;
}

// An overlay pack checked against rwsim-mod-pack-1 and the vanilla pack it
// layers on. Its lists point into its document.
struct ModPackView {
  std::string where;
  std::string mod_id;
  Ruleset ruleset = Ruleset::Vanilla;
  std::vector<std::string> mods;
  // removed_defs and defs by type, in document order.
  std::vector<std::pair<std::string, std::vector<std::string_view>>> removed;
  std::vector<std::pair<std::string, std::vector<const Json*>>> defs;
};

using json_fields::Field;

std::string_view non_empty_string(const Field& field) {
  if (!field.json().is_string() || field.json().as_string().empty()) field.fail("expected a non-empty string");
  return field.json().as_string();
}

// An object's members; the core JSON keeps a key given twice, which a type
// list refuses.
const JsonObject& object_members(std::string_view where, const Field& field) {
  if (!field.json().is_object()) field.fail("expected an object");
  const JsonObject& members = field.json().as_object();
  for (std::size_t i = 0; i < members.size(); ++i) {
    for (std::size_t j = 0; j < i; ++j) {
      if (members[j].key == members[i].key) {
        json_fields::fail(where, field.path() + "." + members[i].key, "listed twice");
      }
    }
  }
  return members;
}

// Throws std::invalid_argument naming the overlay and the member.
ModPackView read_mod_pack(const ModPack& mod_pack, const std::string& vanilla_hash) {
  ModPackView view;
  view.where = std::string(kModPackFormat) + " " + mod_pack.name;
  const std::string_view where = view.where;
  const Field root(where, "", mod_pack.json);
  if (!mod_pack.json.is_object()) root.fail("expected an object");
  // The format first, so another document (the vanilla pack) says what it is.
  if (root.at("format").string() != kModPackFormat) {
    root.at("format").fail("expected \"" + std::string(kModPackFormat) + "\"");
  }
  root.expect_object({"format", "mod_id", "ruleset", "mods", "mod_version", "mod_commit", "base_source_hash",
                      "source_hash", "removed_defs", "defs", "skipped_def_types"});
  view.mod_id = non_empty_string(root.at("mod_id"));
  view.ruleset = read_ruleset(root.at("ruleset"));
  const Field mods = root.at("mods");
  for (std::size_t i = 0; i < mods.size(); ++i) view.mods.emplace_back(non_empty_string(mods[i]));
  if (root.has("mod_version")) static_cast<void>(root.at("mod_version").string());
  if (root.has("mod_commit")) static_cast<void>(root.at("mod_commit").string());
  const Field base = root.at("base_source_hash");
  if (non_empty_string(base) != vanilla_hash) {
    base.fail("the overlay was made against the vanilla pack " + base.string() + ", the loaded one is " +
              (vanilla_hash.empty() ? std::string("a pack without a source_hash") : vanilla_hash) +
              "; regenerate the overlay");
  }
  static_cast<void>(non_empty_string(root.at("source_hash")));
  if (root.has("removed_defs")) {
    const Field removed = root.at("removed_defs");
    for (const JsonMember& member : object_members(where, removed)) {
      const Field names(where, removed.path() + "." + member.key, member.value);
      auto& list = view.removed.emplace_back(member.key, std::vector<std::string_view>{}).second;
      for (std::size_t i = 0; i < names.size(); ++i) {
        const std::string_view name = non_empty_string(names[i]);
        if (std::ranges::find(list, name) != list.end()) names[i].fail(std::string(name) + " is listed twice");
        list.push_back(name);
      }
    }
  }
  const Field defs = root.at("defs");
  for (const JsonMember& member : object_members(where, defs)) {
    const Field items(where, defs.path() + "." + member.key, member.value);
    auto& list = view.defs.emplace_back(member.key, std::vector<const Json*>{}).second;
    std::unordered_set<std::string_view> names;
    for (std::size_t i = 0; i < items.size(); ++i) {
      const Field def = items[i];
      if (!def.json().is_object()) def.fail("expected a def object");
      const std::string_view name = non_empty_string(def.at("defName"));
      if (!names.insert(name).second) def.at("defName").fail(std::string(name) + " is defined twice");
      list.push_back(&def.json());
    }
  }
  if (root.has("skipped_def_types")) {
    const Field skipped = root.at("skipped_def_types");
    for (const JsonMember& member : object_members(where, skipped)) {
      const Field count(where, skipped.path() + "." + member.key, member.value);
      if (count.int64() < 0) count.fail("expected a count of at least 0");
    }
  }
  return view;
}

// Layers one overlay pack on the lists, type by type: its removed_defs leave
// the lists, then each of its defs takes the place of the def of its name, or
// joins the end of its type's list as a def of a mod loaded after the ones
// before it does in DefDatabase.AddAllInMods.
void apply_mod_pack(std::vector<DefList>& lists, const ModPackView& view) {
  const auto find_list = [&](std::string_view type) -> DefList* {
    const auto found = std::ranges::find(lists, type, &DefList::type);
    return found == lists.end() ? nullptr : &*found;
  };
  // Lookups only: the order of the map never reaches the lists.
  const auto positions = [](const DefList& list) {
    std::unordered_map<std::string_view, std::size_t> at;
    at.reserve(list.defs.size());
    for (std::size_t i = 0; i < list.defs.size(); ++i) at.emplace(def_name_of(*list.defs[i]), i);
    return at;
  };
  for (const auto& [type, names] : view.removed) {
    DefList* list = find_list(type);
    const auto at = list != nullptr ? positions(*list) : std::unordered_map<std::string_view, std::size_t>();
    for (const std::string_view name : names) {
      if (!at.contains(name)) {
        throw std::invalid_argument(view.where + ": removed_defs." + type + ": " + std::string(name) +
                                    " is not a def of the pack set the overlay layers on");
      }
    }
    const std::unordered_set<std::string_view> doomed(names.begin(), names.end());
    std::erase_if(list->defs, [&](const Json* def) { return doomed.contains(def_name_of(*def)); });
  }
  for (const auto& [type, defs] : view.defs) {
    DefList* list = find_list(type);
    if (list == nullptr) {
      list = &lists.emplace_back();
      list->type = type;
    }
    auto at = positions(*list);
    for (const Json* def : defs) {
      const std::string_view name = def_name_of(*def);
      if (const auto found = at.find(name); found != at.end()) {
        list->defs[found->second] = def;
      } else {
        at.emplace(name, list->defs.size());
        list->defs.push_back(def);
      }
    }
  }
}

// Pass 1: one def per list entry, in list order, so Def::index is the position
// in the pack (DefDatabase<T> load order).
template <class T>
void create_defs(Registry<T>& registry, const DefList& list) {
  if (list.value != nullptr && !list.value->is_array()) {
    throw BindError(std::string(T::kTypeName) + ": \"defs\" entry is not a list");
  }
  for (const Json* item : list.defs) {
    if (!item->is_object()) throw BindError(std::string(T::kTypeName) + ": a def is not an object");
    const Json* name = item->find("defName");
    if (name == nullptr || !name->is_string() || name->as_string().empty()) {
      throw BindError(std::string(T::kTypeName) + ": a def has no defName");
    }
    if (registry.find(name->as_string()) != nullptr) {
      throw BindError(std::string(T::kTypeName) + " " + name->as_string() + " is defined twice");
    }
    registry.create(name->as_string());
  }
}

// Pass 2: every def's fields, with every def of every type already created so
// references resolve regardless of list order (DirectXmlCrossRefLoader).
template <class T>
void bind_defs(const DataPack& pack, Registry<T>& registry, const DefList& list, BindReport* report) {
  std::size_t position = 0;
  for (const Json* item : list.defs) {
    T& def = registry.at(position++);
    BindContext ctx(pack, report, T::kTypeName, def.def_name);
    FieldBinder binder(ctx, item->as_object());
    def.bind(binder);
    binder.finish();
  }
}

// ThingDef.PostLoad: tool ids are the tool's index, a lone verb is named after
// its weapon, and every Building def has BuildingProperties.
void post_load(ThingDef& def) {
  for (std::size_t i = 0; i < def.tools.size(); ++i) def.tools[i].id = std::to_string(i);
  if (def.verbs.size() == 1 && def.verbs.front().label.empty()) def.verbs.front().label = def.label;
  if (def.category == ThingCategory::Building && !def.building.has_value()) def.building.emplace();
}

// BuildingProperties.FinalizeInit: each def's smoothedThing learns the def it
// is smoothed from. A smoothed thing that is not a building, or one two defs
// smooth into, throws BindError (the game logs an error).
void finalize_building_properties(Registry<ThingDef>& things) {
  for (const ThingDef& def : things) {
    if (!def.building.has_value() || def.building->smoothed_thing == nullptr) continue;
    ThingDef& smoothed = things.at(def.building->smoothed_thing->index);
    if (!smoothed.building.has_value()) {
      throw BindError(def.def_name + " is smoothable to non-building " + smoothed.def_name);
    }
    if (smoothed.building->unsmoothed_thing != nullptr && smoothed.building->unsmoothed_thing != &def) {
      throw BindError(def.def_name + " and " + smoothed.building->unsmoothed_thing->def_name + " both smooth to " +
                      smoothed.def_name);
    }
    smoothed.building->unsmoothed_thing = &def;
  }
}

// StatDef.PostLoad: parts transform the value highest priority first and in
// XML order among equal priorities.
void post_load(StatDef& def) {
  std::stable_sort(def.parts.begin(), def.parts.end(),
                   [](const Poly<StatPart>& a, const Poly<StatPart>& b) { return a->priority > b->priority; });
}

// PawnKindDef.PostLoad and FactionDef.PostLoad: backstoryCategories becomes one
// more BackstoryCategoryFilter.
template <class T>
void fold_backstory_categories(T& def) {
  if (def.backstory_categories.empty()) return;
  BackstoryCategoryFilter filter;
  filter.categories = def.backstory_categories;
  def.backstory_filters.push_back(std::move(filter));
}

// FactionDef.RoyalTitlesAwardableInSeniorityOrderForReading: the awardable
// titles in database order whose tags share an element with royalTitleTags
// (none without them), sorted by seniority with List.Sort (GenCollection.SortBy).
void resolve_royal_titles(FactionDef& faction, const Registry<RoyalTitleDef>& titles) {
  if (faction.royal_title_tags.empty()) return;
  for (const RoyalTitleDef& title : titles) {
    const bool shares_tag = std::ranges::any_of(title.tags, [&](const std::string& tag) {
      return std::ranges::find(faction.royal_title_tags, tag) != faction.royal_title_tags.end();
    });
    if (title.awardable() && shares_tag) faction.royal_titles_awardable_in_seniority_order.push_back(&title);
  }
  if (faction.royal_titles_awardable_in_seniority_order.size() > 1) {
    dotnet::sort(faction.royal_titles_awardable_in_seniority_order,
                 [](const RoyalTitleDef* a, const RoyalTitleDef* b) {
                   return dotnet::compare_to(a->seniority, b->seniority);
                 });
  }
}

// GeneDef.ResolveReferences: a gene without a display category is shown, and
// sorted by GeneUtility.GenesInOrder, as Miscellaneous.
void resolve_display_category(GeneDef& def, const Registry<GeneCategoryDef>& categories) {
  if (def.display_category == nullptr) def.display_category = categories.find("Miscellaneous");
}

// ThingCategoryNodeDatabase.FinalizeInit: the category tree, which the game
// builds before any ResolveReferences (PlayDataLoader.ResetStaticDataPre).
// Category names that are not defs are dropped, as the cross-reference loader
// drops them from ThingDef.thingCategories.
void finalize_thing_categories(Registry<ThingCategoryDef>& categories, const Registry<ThingDef>& things) {
  for (const ThingCategoryDef& category : categories) {
    if (category.parent != nullptr) categories.at(category.parent->index).child_categories.push_back(&category);
  }
  for (const ThingDef& thing : things) {
    for (const std::string& name : thing.thing_categories) {
      if (ThingCategoryDef* category = categories.find(name)) category->child_thing_defs.push_back(&thing);
    }
  }
}

// ThingDef.AllRecipes.
void collect_all_recipes(ThingDef& def, const Registry<RecipeDef>& recipes) {
  def.all_recipes = def.recipes;
  for (const RecipeDef& recipe : recipes) {
    if (std::ranges::find(recipe.recipe_users, &def) != recipe.recipe_users.end()) def.all_recipes.push_back(&recipe);
  }
}

// GenText.StableStringHash and ShortHashGiver.GiveShortHash. Hashes are
// assigned per DefDatabase type in ordinal defName order; collisions advance
// to the next nonzero ushort.
std::uint16_t stable_short_hash(std::string_view name, const std::vector<bool>& taken) {
  std::uint32_t bits = 23;
  for (const unsigned char c : name) bits = bits * 31u + c;
  const std::int32_t hash = std::bit_cast<std::int32_t>(bits);
  std::uint16_t result = static_cast<std::uint16_t>(hash % 65535);
  while (result == 0 || taken[result]) result = static_cast<std::uint16_t>(result + 1u);
  return result;
}

template <class T>
void give_short_hashes(Registry<T>& registry) {
  std::vector<T*> ordered;
  ordered.reserve(registry.size());
  for (T& def : registry) ordered.push_back(&def);
  std::ranges::sort(ordered, [](const T* a, const T* b) { return a->def_name < b->def_name; });
  std::vector<bool> taken(65536, false);
  for (T* def : ordered) {
    def->short_hash = stable_short_hash(def->def_name, taken);
    taken[def->short_hash] = true;
  }
}

}  // namespace

DataPack::DataPack() : registries_(std::make_unique<Registries>()) {}

DataPack::~DataPack() = default;

std::shared_ptr<const DataPack> DataPack::load(const Json& pack_json, BindReport* report) {
  return load(pack_json, std::span<const ModPack>(), report);
}

std::shared_ptr<const DataPack> DataPack::load(const Json& pack_json, std::span<const ModPack> mod_packs,
                                               BindReport* report) {
  if (!pack_json.is_object()) throw BindError("pack: not a JSON object");
  const std::string format = read_string(pack_json, "format");
  if (format != kFormat) {
    throw BindError("pack: format is \"" + format + "\", expected \"" + std::string(kFormat) + "\"");
  }
  std::shared_ptr<DataPack> pack(new DataPack());
  pack->game_version_ = read_string(pack_json, "game_version");
  pack->assembly_version_ = read_string(pack_json, "assembly_version");
  if (pack_json.find("source_hash") != nullptr) pack->source_hash_ = read_string(pack_json, "source_hash");
  if (const Json* mods = pack_json.find("mods")) {
    if (!mods->is_array()) throw BindError("pack: \"mods\" is not a list");
    for (const Json& mod : mods->as_array()) {
      if (!mod.is_string()) throw BindError("pack: a mod id is not a string");
      pack->mods_.push_back(mod.as_string());
    }
  }
  const Json& defs = require_member(pack_json, "defs", "the def lists by type");
  if (!defs.is_object()) throw BindError("pack: \"defs\" is not an object");
  Registries& registries = *pack->registries_;

  // The overlay packs, in order, on the pack's lists: the passes below see
  // one database.
  std::vector<DefList> lists = pack_def_lists(defs);
  std::vector<std::pair<std::string, std::string>> mod_ids;
  std::string ruleset_from;
  for (const ModPack& mod_pack : mod_packs) {
    const ModPackView view = read_mod_pack(mod_pack, pack->source_hash_);
    const auto same_id = std::ranges::find(mod_ids, view.mod_id, &std::pair<std::string, std::string>::first);
    if (same_id != mod_ids.end()) {
      throw std::invalid_argument(view.where + ": mod_id: " + view.mod_id + " is also the mod id of " +
                                  same_id->second);
    }
    mod_ids.emplace_back(view.mod_id, mod_pack.name);
    if (view.ruleset != Ruleset::Vanilla) {
      if (pack->ruleset_ != Ruleset::Vanilla && pack->ruleset_ != view.ruleset) {
        throw std::invalid_argument(view.where + ": ruleset: " + std::string(ruleset_name(view.ruleset)) +
                                    " contradicts " + std::string(ruleset_name(pack->ruleset_)) + ", which " +
                                    ruleset_from + " declares");
      }
      pack->ruleset_ = view.ruleset;
      ruleset_from = mod_pack.name;
    }
    apply_mod_pack(lists, view);
    for (const std::string& mod : view.mods) {
      if (std::ranges::find(pack->mods_, mod) == pack->mods_.end()) pack->mods_.push_back(mod);
    }
    pack->mod_packs_.push_back(mod_pack.name);
  }

  // Pass 1: create.
  for (const DefList& list : lists) {
    bool registered = false;
#define RWSIM_CREATE_DEFS(T)                \
  if (list.type == T::kTypeName) {          \
    create_defs(registries.for_##T, list);  \
    registered = true;                      \
  }
    RWSIM_REGISTERED_DEF_TYPES(RWSIM_CREATE_DEFS)
#undef RWSIM_CREATE_DEFS
    if (!registered && report != nullptr) report->skipped_def_types.push_back(list.type);
  }

  // Pass 2: bind.
  for (const DefList& list : lists) {
#define RWSIM_BIND_DEFS(T) \
  if (list.type == T::kTypeName) bind_defs(*pack, registries.for_##T, list, report);
    RWSIM_REGISTERED_DEF_TYPES(RWSIM_BIND_DEFS)
#undef RWSIM_BIND_DEFS
  }

  // Pass 3: resolve, bodies first (BodyDef.ResolveReferences fills the part
  // caches everything else reads), then the PostLoad derivations, then the
  // category tree the recipe filters read (PlayDataLoader resolves
  // ThingCategoryDef, then RecipeDef, before the other types).
  for (BodyDef& body : registries.for_BodyDef) body.resolve_references(*pack);
  for (ThingDef& def : registries.for_ThingDef) post_load(def);
  for (StatDef& def : registries.for_StatDef) post_load(def);
  for (PawnKindDef& def : registries.for_PawnKindDef) fold_backstory_categories(def);
  for (FactionDef& def : registries.for_FactionDef) fold_backstory_categories(def);
  for (GeneDef& def : registries.for_GeneDef) resolve_display_category(def, registries.for_GeneCategoryDef);
  finalize_thing_categories(registries.for_ThingCategoryDef, registries.for_ThingDef);
  for (RecipeDef& recipe : registries.for_RecipeDef) recipe.resolve_references(*pack);
  // Resolve the storage and fuel filters after the category tree is built.
  for (ThingDef& def : registries.for_ThingDef) {
    for (Poly<CompProperties>& comp : def.comps) {
      if (comp == nullptr) continue;
      const auto* refuelable = comp->as<CompProperties_Refuelable>();
      if (refuelable == nullptr || !refuelable->fuel_filter) continue;
      auto resolved = std::make_shared<CompProperties_Refuelable>(*refuelable);
      resolved->fuel_filter->resolve_references(*pack);
      comp = std::move(resolved);
    }
    if (!def.building.has_value()) continue;
    if (def.building->fixed_storage_settings.has_value()) {
      def.building->fixed_storage_settings->filter.resolve_references(*pack);
    }
    if (def.building->default_storage_settings.has_value()) {
      def.building->default_storage_settings->filter.resolve_references(*pack);
    }
  }
  for (FactionDef& faction : registries.for_FactionDef) {
    if (faction.apparel_stuff_filter.has_value()) faction.apparel_stuff_filter->resolve_references(*pack);
    resolve_royal_titles(faction, registries.for_RoyalTitleDef);
  }
  for (ThingDef& def : registries.for_ThingDef) collect_all_recipes(def, registries.for_RecipeDef);
  finalize_building_properties(registries.for_ThingDef);
#define RWSIM_GIVE_SHORT_HASHES(T) give_short_hashes(registries.for_##T);
  RWSIM_REGISTERED_DEF_TYPES(RWSIM_GIVE_SHORT_HASHES)
#undef RWSIM_GIVE_SHORT_HASHES
  return pack;
}

std::shared_ptr<const DataPack> DataPack::load_file(const std::string& path, BindReport* report) {
  return load(Json::parse(io::read_file(path)), report);
}

std::shared_ptr<const DataPack> DataPack::load_set(const std::filesystem::path& vanilla_file,
                                                   std::span<const std::string> mod_packs, BindReport* report) {
  std::vector<ModPack> overlays;
  for (const std::string& name : mod_packs) {
    if (const std::string problem = mod_pack_name_problem(name); !problem.empty()) {
      throw std::invalid_argument(std::string(kModPackFormat) + " \"" + name + "\": " + problem);
    }
    const std::string text = io::read_file(vanilla_file.parent_path() / name);
    try {
      overlays.push_back({name, Json::parse(text)});
    } catch (const JsonParseError& error) {
      throw std::invalid_argument(std::string(kModPackFormat) + " " + name + ": " + error.what());
    }
  }
  return load(Json::parse(io::read_file(vanilla_file)), overlays, report);
}

}  // namespace rwsim
