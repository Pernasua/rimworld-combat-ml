#include "pawn_gear.hpp"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "rwsim/combat/ability.hpp"
#include "rwsim/combat/apparel_verbs.hpp"
#include "rwsim/combat/ce_ammo.hpp"
#include "rwsim/combat/equipment.hpp"
#include "rwsim/core/rng.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/body_defs.hpp"
#include "rwsim/data/ce_comp_properties.hpp"
#include "rwsim/data/ce_defs.hpp"
#include "rwsim/data/common_enums.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/damage_defs.hpp"
#include "rwsim/data/faction_defs.hpp"
#include "rwsim/data/hediff_defs.hpp"
#include "rwsim/data/job_defs.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/pawn_kind_defs.hpp"
#include "rwsim/data/recipe_defs.hpp"
#include "rwsim/data/stat_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/data/verb_properties.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/scenario/pawn_age.hpp"
#include "rwsim/scenario/pawn_request.hpp"
#include "rwsim/scenario/pawn_royalty.hpp"
#include "rwsim/scenario/rng_purposes.hpp"
#include "rwsim/world/apparel_utility.hpp"
#include "rwsim/world/faction.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/stat_source.hpp"
#include "rwsim/world/thing_class.hpp"
#include "rwsim/world/thing_lifecycle.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim::scenario::detail {
namespace {

void hold_item(Pawn& pawn, Thing& item, std::vector<Thing*>& tracker) {
  tracker.push_back(&item);
  item.holder = &pawn;
  // Pawn_EquipmentTracker.AddEquipment's Notify_EquipmentAdded: a weapon's
  // CompEquippableAbility gives its ability to the holder; Pawn_ApparelTracker's
  // Notify_ApparelAdded: a pack's verbs take the wearer as their caster.
  if (&tracker == &pawn.equipment) combat::notify_equipped(pawn, item);
  if (&tracker == &pawn.apparel) combat::notify_apparel_added(pawn, item);
}

void destroy_contents(World& world, std::vector<Thing*>& tracker) {
  while (!tracker.empty()) destroy(world, *tracker.back());
}

bool contains_name(const std::vector<std::string>& values, std::string_view name) {
  return std::ranges::find(values, name) != values.end();
}

bool contains_group(const std::vector<const BodyPartGroupDef*>& groups, std::string_view name) {
  return std::ranges::any_of(groups, [name](const BodyPartGroupDef* group) { return group->def_name == name; });
}

bool has_comp(const ThingDef& def, std::string_view comp_class) { return has_comp_class(def, comp_class); }

bool is_derp_apparel(const ThingDef& thing, const ThingDef* stuff) {
  if (stuff == nullptr || !thing.apparel.has_value()) return false;
  bool has_other_stuff_category = false;
  for (const StuffCategoryDef* category : thing.stuff_categories) {
    if (category->def_name != "Woody" && category->def_name != "Stony") {
      has_other_stuff_category = true;
      break;
    }
  }
  if (!has_other_stuff_category) return false;
  bool is_wood_or_stone = false;
  for (const StuffCategoryDef* category : stuff->stuff_props->categories) {
    if (category->def_name == "Woody" || category->def_name == "Stony") {
      is_wood_or_stone = true;
      break;
    }
  }
  return is_wood_or_stone &&
         (contains_group(thing.apparel->body_part_groups, "Torso") ||
          contains_group(thing.apparel->body_part_groups, "Legs"));
}

// How make_pairs scales each weapon's pairs to the weapon's
// generateCommonality: not at all (ThingStuffPair.AllWith), as
// PawnWeaponGenerator.Reset does (skipping a weapon whose pairs sum to 0 and
// a factor approximately 1), or as Combat Extended's copy of it in
// LoadoutPropertiesExtension.Reset does (every factor not exactly 1).
enum class WeaponCommonality : std::uint8_t { Keep, Vanilla, CombatExtended };

template <class IsCandidate>
std::vector<GearPair> make_pairs(World& world, IsCandidate is_candidate, WeaponCommonality normalization) {
  if (world.stats == nullptr) throw std::logic_error("Pawn gear generation needs the world's StatSource");
  const DataPack& pack = world.pack();
  const StatDef& market_value = pack.get<StatDef>("MarketValue");
  std::vector<GearPair> pairs;
  for (const ThingDef& thing : pack.defs<ThingDef>()) {
    if (!is_candidate(thing)) continue;
    if (!thing.made_from_stuff()) {
      pairs.push_back(GearPair{&thing, nullptr, 1.0f,
                               world.stats->stat_value_abstract(thing, market_value, nullptr), false});
      continue;
    }
    std::vector<const ThingDef*> usable_stuffs;
    float total_commonality = 0.0f;
    for (const ThingDef& stuff : pack.defs<ThingDef>()) {
      if (!stuff.is_stuff() || !stuff.stuff_props->can_make(thing)) continue;
      usable_stuffs.push_back(&stuff);
      total_commonality += stuff.stuff_props->commonality;
    }
    if (usable_stuffs.empty()) {
      throw std::logic_error("No stuff can make " + thing.def_name + " during pawn gear generation");
    }
    const float mean_commonality = total_commonality / static_cast<float>(usable_stuffs.size());
    const float multiplier = mathf::approximately(mean_commonality, 0.0f)
                                 ? 1.0f
                                 : 1.0f / static_cast<float>(usable_stuffs.size()) / mean_commonality;
    for (const ThingDef* stuff : usable_stuffs) {
      const bool derp = is_derp_apparel(thing, stuff) || combat::is_derp_weapon(world, thing, stuff);
      pairs.push_back(GearPair{&thing, stuff, multiplier,
                               world.stats->stat_value_abstract(thing, market_value, stuff), derp});
    }
  }
  std::stable_sort(pairs.begin(), pairs.end(),
                   [](const GearPair& a, const GearPair& b) { return a.price > b.price; });
  if (normalization != WeaponCommonality::Keep) {
    const bool vanilla = normalization == WeaponCommonality::Vanilla;
    for (const ThingDef& thing : pack.defs<ThingDef>()) {
      if (!is_candidate(thing)) continue;
      float total = 0.0f;
      for (const GearPair& pair : pairs) {
        if (pair.thing == &thing) total += pair.commonality();
      }
      if (vanilla && mathf::approximately(total, 0.0f)) continue;
      const float correction = thing.generate_commonality / total;
      if (vanilla ? mathf::approximately(correction, 1.0f) : correction == 1.0f) continue;
      for (GearPair& pair : pairs) {
        if (pair.thing == &thing) pair.commonality_multiplier *= correction;
      }
    }
  }
  return pairs;
}

bool has_any_tag(const std::vector<std::string>& wanted, const std::vector<std::string>& tags) {
  for (const std::string& tag : wanted) {
    if (contains_name(tags, tag)) return true;
  }
  return false;
}

bool chance_seeded(const World& world, std::uint32_t seed, float chance) {
  if (chance <= 0.0f) return false;
  if (chance >= 1.0f) return true;
  return world.rand(rng_purpose::kPawnSeededChance, static_cast<ThingId>(seed)).chance(chance);
}

bool apparel_requirement_handles(const SpecificApparelRequirement& requirement, const ThingDef& thing) {
  if (!thing.apparel.has_value()) return false;
  if (requirement.body_part_group != nullptr &&
      std::ranges::find(thing.apparel->body_part_groups, requirement.body_part_group) ==
          thing.apparel->body_part_groups.end()) {
    return false;
  }
  if (requirement.apparel_layer != nullptr &&
      std::ranges::find(thing.apparel->layers, requirement.apparel_layer) == thing.apparel->layers.end()) {
    return false;
  }
  return requirement.apparel_def == nullptr || requirement.apparel_def == &thing;
}

bool apparel_requirement_tags_match(Rand& rand, const SpecificApparelRequirement& requirement,
                                    const ThingDef& thing) {
  if (!requirement.required_tag.empty() && contains_name(thing.apparel->tags, requirement.required_tag)) return true;
  for (const SpecificApparelRequirement::TagChance& choice : requirement.alternate_tag_choices) {
    if (contains_name(thing.apparel->tags, choice.tag) && rand.value() < choice.chance) return true;
  }
  return false;
}

bool requirement_allows_stuff(const SpecificApparelRequirement& requirement, const GearPair& pair) {
  if (requirement.stuff == nullptr || !apparel_requirement_handles(requirement, *pair.thing)) return true;
  return pair.stuff == requirement.stuff;
}

bool apparel_age_matches(const Pawn& pawn, const ThingDef& apparel) {
  const DevelopmentalStage stage = developmental_stage_for_age(race_props(pawn), age_biological_years_float(pawn));
  return (apparel.apparel->developmental_stage_filter & stage) != DevelopmentalStage::None;
}

bool apparel_can_wear(const Pawn& pawn, const ThingDef& apparel) {
  if (apparel.apparel->gender != Gender::None && pawn.gender != Gender::None &&
      apparel.apparel->gender != pawn.gender) {
    return false;
  }
  return apparel_age_matches(pawn, apparel);
}

bool can_use_apparel_stuff(const World& world, const Pawn& pawn, const GearPair& pair) {
  if (pair.stuff != nullptr && !pair.stuff->stuff_props->allowed_in_stuff_generation) return false;
  for (const SpecificApparelRequirement& requirement : kind_def_of(pawn).specific_apparel_requirements) {
    if (!requirement_allows_stuff(requirement, pair)) return false;
  }
  if (pair.stuff != nullptr && !kind_def_of(pawn).ignore_faction_apparel_stuff_requirements) {
    const Faction* faction = world.find_faction(pawn.faction);
    if (faction != nullptr && faction->def->apparel_stuff_filter.has_value() &&
        !faction->def->apparel_stuff_filter->allows(*pair.stuff)) {
      return false;
    }
  }
  return true;
}

bool overlaps_any(const DataPack& pack, const std::vector<GearPair>& selected, const GearPair& candidate,
                  const BodyDef& body) {
  return std::ranges::any_of(selected, [&](const GearPair& existing) {
    return !can_wear_together(pack, *existing.thing, *candidate.thing, body);
  });
}

bool has_parts_to_wear(const Pawn& pawn, const ThingDef& apparel) {
  for (const BodyPartGroupDef* group : apparel.apparel->body_part_groups) {
    for (const BodyPartRecord* part : race_props(pawn).body->all_parts) {
      if (health::part_is_missing(pawn, *part)) continue;
      if (std::ranges::find(part->groups, group) != part->groups.end()) return true;
    }
  }
  return false;
}

template <class Predicate, class Weight>
const GearPair* try_random_from_filtered_pairs(Rand& rand, const std::vector<GearPair>& pairs, Predicate predicate,
                                               Weight weight) {
  // Enumerable TryRandomElementByWeight consumes predicate draws as each item
  // passes through Where, then reservoir draws for later matching items.
  const GearPair* selected = nullptr;
  float total = 0.0f;
  for (const GearPair& pair : pairs) {
    if (!predicate(pair)) continue;
    float current_weight = weight(pair);
    if (current_weight < 0.0f) current_weight = 0.0f;
    if (total == 0.0f) {
      selected = &pair;
      total = current_weight;
      continue;
    }
    if (rand.range(0.0f, total + current_weight) >= total) selected = &pair;
    total += current_weight;
  }
  return total > 0.0f ? selected : nullptr;
}

const GearPair* pick_specific_apparel(Rand& rand, const std::vector<GearPair>& pairs,
                                     const SpecificApparelRequirement& requirement, const Pawn& pawn,
                                     const World& world, const BodyDef& body,
                                     const std::vector<GearPair>& selected, bool only_generate_ignore_naked) {
  const bool has_tags = !requirement.required_tag.empty() || !requirement.alternate_tag_choices.empty();
  if (!has_tags || (only_generate_ignore_naked && requirement.required_tag.empty() && !requirement.ignore_naked)) {
    return nullptr;
  }
  return try_random_from_filtered_pairs(
      rand, pairs,
      [&](const GearPair& pair) {
        return apparel_requirement_tags_match(rand, requirement, *pair.thing) &&
               apparel_requirement_handles(requirement, *pair.thing) && can_use_apparel_stuff(world, pawn, pair) &&
               apparel_can_wear(pawn, *pair.thing) && !overlaps_any(world.pack(), selected, pair, body);
      },
      [](const GearPair& pair) { return pair.commonality(); });
}

float generate_specific_required_apparel(Rand& rand, const std::vector<GearPair>& pairs, const Pawn& pawn,
                                         const World& world, const BodyDef& body,
                                             std::vector<GearPair>& selected, float money_left,
                                         bool only_generate_ignore_naked) {
  for (const SpecificApparelRequirement& requirement : kind_def_of(pawn).specific_apparel_requirements) {
    const GearPair* pair =
        pick_specific_apparel(rand, pairs, requirement, pawn, world, body, selected, only_generate_ignore_naked);
    if (pair == nullptr) continue;
    selected.push_back(*pair);
    money_left -= pair->price;
  }
  return money_left;
}

bool can_use_pair(const World& world, const GearPair& pair, const Pawn& pawn, float money_left, bool allow_headgear,
                  std::int32_t fixed_seed) {
  const ApparelProperties& apparel = *pair.thing->apparel;
  const PawnKindDef& kind = kind_def_of(pawn);
  if (pair.price > money_left) return false;
  if (!allow_headgear &&
      (contains_group(apparel.body_part_groups, "FullHead") || contains_group(apparel.body_part_groups, "UpperHead") ||
       contains_group(apparel.body_part_groups, "Eyes"))) {
    return false;
  }
  if (!apparel_can_wear(pawn, *pair.thing)) return false;
  if (!kind.apparel_tags.empty() && !has_any_tag(kind.apparel_tags, apparel.tags)) return false;
  if (has_any_tag(kind.apparel_disallow_tags, apparel.tags)) return false;
  if (!kind.ignore_apparel_allow_chance && pair.thing->generate_allow_chance < 1.0f) {
    const std::uint32_t seed = static_cast<std::uint32_t>(fixed_seed) ^ pair.thing->short_hash ^ 0x3D28557u;
    if (!chance_seeded(world, seed, pair.thing->generate_allow_chance)) return false;
  }
  return true;
}

float generate_apparel_set(Rand& rand, const std::vector<GearPair>& all_pairs,
                           const std::vector<GearPair>& candidate_pairs, const Pawn& pawn, const World& world,
                           const BodyDef& body, std::vector<GearPair>& selected, float money) {
  selected.clear();
  float money_left = generate_specific_required_apparel(rand, all_pairs, pawn, world, body, selected, money, false);
  const PawnKindDef& kind = kind_def_of(pawn);
  for (const ThingDef* required : kind.apparel_required) {
    if (!apparel_age_matches(pawn, *required)) continue;
    const GearPair* pair = try_random_from_filtered_pairs(
        rand, all_pairs,
        [&](const GearPair& candidate) {
          return candidate.thing == required && can_use_apparel_stuff(world, pawn, candidate) &&
                 !overlaps_any(world.pack(), selected, candidate, body);
        },
        [](const GearPair& candidate) { return candidate.commonality(); });
    if (pair == nullptr) continue;
    selected.push_back(*pair);
    money_left -= pair->price;
  }

  std::vector<GearPair> usable_apparel;
  for (const GearPair& pair : candidate_pairs) {
    if (!overlaps_any(world.pack(), selected, pair, body)) usable_apparel.push_back(pair);
  }
  const bool nude_prefers = std::ranges::any_of(pawn.traits, [](const TraitRecord& trait) {
    return !trait.suppressed && trait.def->def_name == "Nudist";
  });
  if (nude_prefers) return money_left;
  while (true) {
    if (money < 9999999.0f && rand.value() < 0.1f) break;
    const GearPair* pair = rand.try_random_element_by_weight_enumerable(
        usable_apparel, [&](const GearPair& candidate) {
          return can_use_apparel_stuff(world, pawn, candidate) ? candidate.commonality() : 0.0f;
        });
    if (pair == nullptr) break;
    selected.push_back(*pair);
    money_left -= pair->price;
    for (std::size_t i = usable_apparel.size(); i > 0; --i) {
      const GearPair& candidate = usable_apparel[i - 1];
      if (candidate.price > money_left || overlaps_any(world.pack(), selected, candidate, body)) {
        usable_apparel.erase(usable_apparel.begin() + static_cast<std::ptrdiff_t>(i - 1));
      }
    }
  }
  return money_left;
}

bool set_covers(const std::vector<GearPair>& set, std::string_view group) {
  return std::ranges::any_of(set, [group](const GearPair& pair) {
    if (group == "Legs" && pair.thing->apparel->legs_naked_unless_covered_by_something_else) return false;
    return contains_group(pair.thing->apparel->body_part_groups, group);
  });
}

bool coat_but_no_shirt(const std::vector<GearPair>& set) {
  bool coat = false;
  bool shirt = false;
  for (const GearPair& pair : set) {
    if (!contains_group(pair.thing->apparel->body_part_groups, "Torso")) continue;
    for (const ApparelLayerDef* layer : pair.thing->apparel->layers) {
      if (layer->def_name == "OnSkin") shirt = true;
      if (layer->def_name == "Shell" || layer->def_name == "Middle") coat = true;
    }
  }
  return coat && !shirt;
}

bool set_is_naked(const std::vector<GearPair>& set, Gender gender) {
  switch (gender) {
    case Gender::Male: return !set_covers(set, "Legs");
    case Gender::Female: return !set_covers(set, "Legs") || !set_covers(set, "Torso");
    case Gender::None: return false;
  }
  return false;
}

QualityCategory gear_quality(Rand& rand, const Pawn& pawn, const ThingDef& gear) {
  const PawnKindDef& kind = kind_def_of(pawn);
  if (kind.force_normal_gear_quality) return QualityCategory::Normal;
  if (gear.is_weapon() && kind.force_weapon_quality.has_value()) return *kind.force_weapon_quality;
  if (!gear.is_weapon()) {
    for (const SpecificApparelRequirement& requirement : kind.specific_apparel_requirements) {
      if (requirement.quality.has_value() && apparel_requirement_handles(requirement, gear)) return *requirement.quality;
    }
  }
  int quality = static_cast<int>(kind.item_quality);
  const float value = rand.value();
  if (value < 0.1f) {
    --quality;
  } else if (value < 0.2f) {
    ++quality;
  }
  quality = mathf::clamp(quality, static_cast<int>(kind.min_apparel_quality),
                         static_cast<int>(kind.max_apparel_quality));
  return static_cast<QualityCategory>(quality);
}

void post_process_generated_gear(World& world, Thing& gear, const Pawn& pawn, Rand& rand) {
  if (has_comp(*gear.def, "CompQuality")) {
    set_quality_outsider(gear, title_gear_quality(pawn, gear_quality(rand, pawn, *gear.def)), rand);
  }
  if (gear.def->use_hit_points) {
    const float health_fraction = kind_def_of(pawn).gear_health_range.random_in_range(rand);
    if (health_fraction < 1.0f) {
      if (world.defs().max_hit_points == nullptr) throw std::logic_error("Missing StatDefOf.MaxHitPoints");
      const int max_hit_points = mathf::round_to_int(world.stats->stat_value(gear, *world.defs().max_hit_points, true));
      gear.hit_points = mathf::max(1, mathf::round_to_int(health_fraction * static_cast<float>(max_hit_points)));
    }
  }
}

// Pawn_ApparelTracker.Wear(apparel) of a made apparel the pawn has parts to
// wear, for a pawn off the map: the worn apparel it cannot be worn with comes
// off, last first (removed from a pawn with no map, it is held nowhere, so it
// is destroyed), and the apparel is worn last.
void wear_made(World& world, Pawn& pawn, Thing& made) {
  const BodyDef& body = *race_props(pawn).body;
  for (std::size_t i = pawn.apparel.size(); i-- > 0;) {
    Thing& worn = *pawn.apparel[i];
    if (!can_wear_together(world.pack(), *made.def, *worn.def, body)) destroy(world, worn);
  }
  hold_item(pawn, made, pawn.apparel);
  if (world.ruleset() == Ruleset::CombatExtended) combat::ce::notify_apparel_added(world, pawn, made);
}

void create_apparel(World& world, Pawn& pawn, const GearPair& pair, const PawnGenerationRequest& request, Rand& rand) {
  Thing& gear = make_thing(world, pair.thing, pair.stuff);
  post_process_generated_gear(world, gear, pawn, rand);
  // The scenario map has no tile, temperature or pollution state. With the
  // invalid request tile, ApparelWarmthNeededNow returns NeededWarmth.Any.
  if (has_parts_to_wear(pawn, *gear.def)) {
    hold_item(pawn, gear, pawn.apparel);
    if (world.ruleset() == Ruleset::CombatExtended) combat::ce::notify_apparel_added(world, pawn, gear);
  }
  // CompBiocodable.CodeFor on the request's chance (Thing::biocoded_for).
  if (has_comp(*gear.def, "CompBiocodable") && rand.chance(request.biocode_apparel_chance)) {
    gear.biocoded_for = &pawn;
  }
}

void generate_starting_apparel(World& world, Pawn& pawn, const PawnGenerationRequest& request, Rand& rand) {
  const RaceProperties& race = race_props(pawn);
  if (!race.tool_user() || !race.is_flesh() || race.is_anomaly_entity()) return;

  destroy_contents(world, pawn.apparel);
  const PawnKindDef& kind = kind_def_of(pawn);
  std::vector<GearPair> pairs =
      make_pairs(world, [](const ThingDef& thing) { return thing.is_apparel(); }, WeaponCommonality::Keep);
  const float money = kind.apparel_money.random_in_range(rand);
  const bool allow_headgear = rand.value() < kind.apparel_allow_headgear_chance;
  const std::int32_t fixed_seed = rand.next_int();
  std::vector<GearPair> candidates;
  for (const GearPair& pair : pairs) {
    if (can_use_pair(world, pair, pawn, money, allow_headgear, fixed_seed)) candidates.push_back(pair);
  }
  const BodyDef& body = *race.body;
  std::vector<GearPair> selected;
  if (!is_colonist(world, pawn) && rand.chance(kind.naked_chance)) {
    generate_specific_required_apparel(rand, pairs, pawn, world, body, selected, money, true);
  } else if (money < 0.001f) {
    generate_apparel_set(rand, pairs, candidates, pawn, world, body, selected, money);
  } else {
    for (int attempt = 0;; ++attempt) {
      const float money_left = generate_apparel_set(rand, pairs, candidates, pawn, world, body, selected, money);
      bool retry = false;
      if (attempt < 10 && rand.value() < 0.85f && money < 9999999.0f) {
        const float min_spent_fraction = rand.range(0.45f, 0.8f);
        retry = money - money_left < money * min_spent_fraction;
      }
      if (!retry && attempt < 20 && rand.value() < 0.97f && !set_covers(selected, "Torso")) retry = true;
      if (!retry && attempt < 30 && rand.value() < 0.8f && coat_but_no_shirt(selected)) retry = true;
      if (!retry && attempt < 80 && set_is_naked(selected, pawn.gender)) retry = true;
      if (!retry) break;
    }
  }

  for (const GearPair& pair : selected) create_apparel(world, pawn, pair, request, rand);
}

void add_inventory_item(World& world, Pawn& pawn, const ThingDef* def, const ThingDef* stuff, int count) {
  if (def == nullptr) return;
  Thing& item = make_thing(world, def, stuff);
  item.stack_count = count;
  hold_item(pawn, item, pawn.inventory);
}

void add_fixed_inventory_item(World& world, Pawn& pawn, const ThingDefCountClass& item, Rand& rand) {
  if (item.thing_def == nullptr) return;
  Thing& gear = make_thing(world, item.thing_def, item.stuff);
  gear.stack_count = item.count;
  if (has_comp(*item.thing_def, "CompQuality")) set_quality_outsider(gear, item.quality, rand);
  // ThingWithComps.TryGetComp<CompEquippable>: the comp or a subclass
  // (CompEquippableAbility and its reloadable).
  if (has_comp(*item.thing_def, "CompEquippable") ||
      item.thing_def->comp_properties<CompProperties_EquippableAbility>() != nullptr) {
    hold_item(pawn, gear, pawn.equipment);
  } else if (item.thing_def->is_apparel()) {
    if (has_parts_to_wear(pawn, *item.thing_def)) {
      hold_item(pawn, gear, pawn.apparel);
      if (world.ruleset() == Ruleset::CombatExtended) combat::ce::notify_apparel_added(world, pawn, gear);
    }
  } else {
    hold_item(pawn, gear, pawn.inventory);
  }
}

void generate_inventory_option(World& world, Pawn& pawn, const PawnInventoryOption& option, Rand& rand) {
  if (rand.value() < option.skip_chance) return;
  if (option.thing_def != nullptr && option.count_range.max > 0) {
    add_inventory_item(world, pawn, option.thing_def, nullptr, option.count_range.random_in_range(rand));
  }
  for (const PawnInventoryOption& child : option.sub_options_take_all) {
    generate_inventory_option(world, pawn, child, rand);
  }
  if (option.sub_options_choose_one.empty()) return;
  const PawnInventoryOption* choice = rand.random_element_by_weight(
      option.sub_options_choose_one,
      [](const PawnInventoryOption& child) { return child.choice_chance; });
  if (choice != nullptr) generate_inventory_option(world, pawn, *choice, rand);
}

void give_random_food(World& world, Pawn& pawn, const PawnGenerationRequest& request, Rand& rand) {
  if (!request.allow_food || kind_def_of(pawn).inv_nutrition <= 0.001f) return;
  const DataPack& pack = world.pack();
  const ThingDef* food = kind_def_of(pawn).inv_food_def;
  if (food == nullptr) {
    const float value = rand.value();
    food = &pack.get<ThingDef>(value < 0.5f ? "MealSimple" : value < 0.75f ? "MealFine" : "MealSurvivalPack");
  }
  Thing& item = make_thing(world, food);
  const StatDef& nutrition = pack.get<StatDef>("Nutrition");
  const float nutrition_per_item = world.stats->stat_value(item, nutrition, true);
  item.stack_count = rand.round_random(kind_def_of(pawn).inv_nutrition / nutrition_per_item);
  hold_item(pawn, item, pawn.inventory);
}

bool is_teetotaler(const Pawn& pawn) {
  return std::ranges::any_of(pawn.traits, [](const TraitRecord& trait) {
    return trait.def->def_name == "DrugDesire" && trait.degree < 0;
  });
}

void give_combat_drugs(World& world, Pawn& pawn, Rand& rand) {
  const PawnKindDef& kind = kind_def_of(pawn);
  if (rand.value() >= kind.combat_enhancing_drugs_chance || is_teetotaler(pawn)) return;
  for (const Thing* item : pawn.inventory) {
    const CompProperties_Drug* drug = item->def->comp_properties<CompProperties_Drug>();
    if (drug != nullptr && drug->is_combat_enhancing_drug) return;
  }
  const int count = kind.combat_enhancing_drugs_count.random_in_range(rand);
  if (count <= 0) return;

  std::vector<const ThingDef*> candidates;
  for (const ThingDef& thing : world.pack().defs<ThingDef>()) {
    if (thing.category != ThingCategory::Item) continue;
    if (pawn.faction != kNoFaction) {
      const Faction* faction = world.find_faction(pawn.faction);
      if (faction != nullptr && static_cast<int>(thing.tech_level) > static_cast<int>(faction->def->tech_level)) continue;
    }
    const CompProperties_Drug* drug = thing.comp_properties<CompProperties_Drug>();
    if (drug != nullptr && drug->is_combat_enhancing_drug) candidates.push_back(&thing);
  }
  for (int i = 0; i < count && !candidates.empty(); ++i) {
    const int index = rand.range(0, static_cast<int>(candidates.size()));
    add_inventory_item(world, pawn, candidates[static_cast<std::size_t>(index)], nullptr, 1);
  }
}

void generate_inventory(World& world, Pawn& pawn, const PawnGenerationRequest& request, Rand& rand) {
  destroy_contents(world, pawn.inventory);
  for (const ThingDefCountClass& item : kind_def_of(pawn).fixed_inventory) {
    add_fixed_inventory_item(world, pawn, item, rand);
  }
  if (kind_def_of(pawn).inventory_options.has_value()) {
    generate_inventory_option(world, pawn, *kind_def_of(pawn).inventory_options, rand);
  }
  give_random_food(world, pawn, request, rand);
  give_combat_drugs(world, pawn, rand);
}

bool weapon_tag_matches(const PawnKindDef& kind, const ThingDef& weapon) {
  for (const std::string& tag : kind.weapon_tags) {
    if (contains_name(weapon.weapon_tags, tag)) return true;
  }
  return false;
}

void generate_weapon(World& world, Pawn& pawn, const PawnGenerationRequest& request, Rand& rand) {
  const PawnKindDef& kind = kind_def_of(pawn);
  const RaceProperties& race = race_props(pawn);
  if (kind.weapon_tags.empty() || !race.tool_user() ||
      !health::capable_of(world, pawn, world.pack().get<PawnCapacityDef>("Manipulation")) ||
      work_tag_is_disabled(pawn, WorkTags::Violent)) {
    return;
  }
  const float budget = kind.weapon_money.random_in_range(rand);
  std::vector<GearPair> all_weapons = make_pairs(
      world,
      [](const ThingDef& thing) { return thing.equipment_type == EquipmentType::Primary && !thing.weapon_tags.empty(); },
      WeaponCommonality::Vanilla);
  std::vector<GearPair> candidates;
  for (const GearPair& pair : all_weapons) {
    if (pair.price > budget || !weapon_tag_matches(kind, *pair.thing)) continue;
    if (kind.weapon_stuff_override != nullptr && pair.stuff != kind.weapon_stuff_override) continue;
    if (pair.thing->is_ranged_weapon() && work_tag_is_disabled(pawn, WorkTags::Shooting)) continue;
    if (pair.stuff != nullptr && !pair.stuff->stuff_props->allowed_in_stuff_generation) continue;
    if (pair.thing->generate_allow_chance < 1.0f) {
      const std::uint32_t seed = static_cast<std::uint32_t>(pawn.id) ^ pair.thing->short_hash ^ 0x1B3B648u;
      if (!chance_seeded(world, seed, pair.thing->generate_allow_chance)) continue;
    }
    candidates.push_back(pair);
  }
  if (candidates.empty()) return;
  destroy_contents(world, pawn.equipment);
  const GearPair* selected = rand.try_random_element_by_weight(candidates, [](const GearPair& pair) {
    return pair.commonality() * pair.price;
  });
  if (selected == nullptr) return;

  Thing& weapon = make_generated_weapon(world, pawn, request, *selected, rand);
  hold_item(pawn, weapon, pawn.equipment);
}

// ---- Combat Extended's loadouts ------------------------------------------------------

// DefUtility.ProcessLoadoutPropertiesExenstionCE (CE's Controller long event
// DefUtility.Initialize) resolves each kind's shieldMaterialFilter. The pack
// keeps its extensions immutable, so the resolved copies are derived once per
// pack.
struct ResolvedShieldMaterialFilters {
  explicit ResolvedShieldMaterialFilters(const DataPack& pack) {
    for (const PawnKindDef& kind : pack.defs<PawnKindDef>()) {
      const auto* props = kind.mod_extension<LoadoutPropertiesExtension>();
      if (props == nullptr || !props->shield_material_filter.has_value()) continue;
      ThingFilter filter = *props->shield_material_filter;
      filter.resolve_references(pack);
      filters.emplace(props, std::move(filter));
    }
  }

  // Looked up by the extension, never walked.
  std::unordered_map<const LoadoutPropertiesExtension*, ThingFilter> filters;
};

// Rand.ValueSeeded: the first value of the stream Rand.PushState(seed) opens.
float value_seeded(const World& world, std::uint32_t seed) {
  return world.rand(rng_purpose::kPawnSeededChance, static_cast<ThingId>(seed)).value();
}

// CompEquippable.PrimaryVerb's properties: the def's first primary verb (its
// own verbs come before its tools'), null for a weapon with tools alone.
const VerbProperties* primary_verb_props(const ThingDef& def) {
  for (const VerbProperties& verb : def.verbs) {
    if (verb.is_primary) return &verb;
  }
  return nullptr;
}

// LoadoutPropertiesExtension.LoadWeaponWithRandAmmo: a gun with CompAmmoUser
// that uses no ammunition gets a full magazine; one that does loads a full
// magazine (CompAmmoUser.ResetAmmoCount) of the first round of its set of the
// forced ammunition category, else of a weighted category picked by chance,
// else a round picked by generateAllowChance, among the set's rounds that
// are always haulable and shown and that generate (or match those
// categories). RandomElementByWeight logs an error and answers null for a
// total weight of 0, so ResetAmmoCount loads the selected round then.
void load_weapon_with_rand_ammo(World& world, const LoadoutPropertiesExtension& props, Thing& gun, Rand& rand) {
  if (!combat::ce::has_ammo_user(gun)) return;
  if (!combat::ce::use_ammo(gun)) {
    combat::ce::reset_ammo_count(world, gun);
    return;
  }
  const auto weighted_category = [&props](const AmmoCategoryDef* category) {
    return std::ranges::any_of(props.weighted_ammo_categories,
                               [category](const WeightedAmmoCategory& w) { return w.ammo_category == category; });
  };
  std::vector<const ThingDef*> available;
  for (const AmmoLink& link : combat::ce::ammo_user_props(gun)->ammo_set->ammo_types) {
    const ThingDef* ammo = link.ammo;
    if (ammo == nullptr || !ammo->always_haulable || ammo->ammo->menu_hidden) continue;
    if (ammo->generate_allow_chance > 0.0f || ammo->ammo->ammo_class == props.forced_ammo_category ||
        weighted_category(ammo->ammo->ammo_class)) {
      available.push_back(ammo);
    }
  }
  const auto first_of_category = [&available](const AmmoCategoryDef* category) -> const ThingDef* {
    for (const ThingDef* ammo : available) {
      if (ammo->ammo->ammo_class == category) return ammo;
    }
    return nullptr;
  };
  const ThingDef* to_load = nullptr;
  if (props.forced_ammo_category != nullptr) to_load = first_of_category(props.forced_ammo_category);
  if (to_load == nullptr && !props.weighted_ammo_categories.empty()) {
    std::vector<const WeightedAmmoCategory*> weighted;
    for (const WeightedAmmoCategory& w : props.weighted_ammo_categories) {
      if (first_of_category(w.ammo_category) != nullptr) weighted.push_back(&w);
    }
    if (!weighted.empty()) {
      const WeightedAmmoCategory* const* selection =
          rand.random_element_by_weight(weighted, [](const WeightedAmmoCategory* w) { return w->chance; });
      // The game reads the null selection's category and throws.
      if (selection == nullptr) {
        throw std::logic_error(describe(gun) + ": every weighted ammunition category of its kind has chance 0");
      }
      to_load = first_of_category((*selection)->ammo_category);
    }
  }
  if (to_load == nullptr) {
    const ThingDef* const* pick =
        rand.random_element_by_weight(available, [](const ThingDef* ammo) { return ammo->generate_allow_chance; });
    to_load = pick != nullptr ? *pick : nullptr;
  }
  combat::ce::reset_ammo_count(world, gun, to_load);
}

// LoadoutPropertiesExtension.TryGenerateAmmoFor: ammo_count magazines of the
// gun's loaded round (a unit is the magazine, AmmoGenPerMagOverride when set),
// at least the kind's minAmmoCount, the forced category's first round
// instead when the set has one; a one-use weapon (Verb_ShootCEOneUse, or
// tagged CE_AmmoGen_Disposable) gets copies of itself. What fits in the
// inventory, in whole units, joins it (ThingOwner.TryAdd).
void try_generate_ammo_for(World& world, Pawn& pawn, const LoadoutPropertiesExtension& props, Thing& gun,
                           int ammo_count) {
  if (ammo_count <= 0) return;
  const ThingDef* to_add = nullptr;
  int unit_count = 1;
  if (!combat::ce::has_ammo_user(gun) || !combat::ce::use_ammo(gun)) {
    const VerbProperties* verb = primary_verb_props(*gun.def);
    if (!((verb != nullptr && verb->verb_class == "Verb_ShootCEOneUse") ||
          contains_name(gun.def->weapon_tags, "CE_AmmoGen_Disposable"))) {
      return;
    }
    to_add = gun.def;
  } else {
    to_add = combat::ce::current_ammo(gun);
    const int override_count = combat::ce::mag_size_override(world, gun);
    unit_count = std::max(1, override_count > 0 ? override_count : combat::ce::mag_size(world, gun));
    if (props.forced_ammo_category != nullptr) {
      for (const AmmoLink& link : combat::ce::ammo_user_props(gun)->ammo_set->ammo_types) {
        const ThingDef* ammo = link.ammo;
        if (ammo->always_haulable && !ammo->ammo->menu_hidden && ammo->ammo->ammo_class == props.forced_ammo_category) {
          to_add = ammo;
          break;
        }
      }
    }
  }
  Thing& ammo = make_thing(world, to_add, to_add->made_from_stuff() ? gun.stuff : nullptr);
  ammo.stack_count = std::max(ammo_count * unit_count, props.min_ammo_count);
  const int max_count = combat::ce::can_fit_in_inventory(world, pawn, ammo);
  if (max_count > 0) {
    if (max_count < ammo.stack_count) ammo.stack_count = max_count - max_count % unit_count;
    // ThingOwner.TryAdd refuses an empty stack (CanAcceptAnyOf), which room
    // for less than one unit leaves.
    if (ammo.stack_count > 0) combat::ce::inventory_add(world, pawn, ammo);
  }
}

// LoadoutPropertiesExtension.TryGenerateWeaponWithAmmoFor: on the option's
// chance, a weapon of its tags within its money (PawnWeaponGenerator's pick
// over the extension's own weapon pairs), biocoded on the chance
// (CompBiocodable.CodeFor: Thing::biocoded_for), loaded (LoadWeaponWithRandAmmo) and,
// when it fits, generated as gear (PostProcessGeneratedGear) into the
// inventory with its ammunition (TryGenerateAmmoFor). No weapon of the pack is
// a WeaponPlatform, so attachments never generate.
void try_generate_weapon_with_ammo_for(World& world, Pawn& pawn, const LoadoutPropertiesExtension& props,
                                       const SidearmOption& option, const std::vector<GearPair>& weapon_pairs,
                                       float biocode_chance, Rand& rand) {
  if (option.weapon_tags.empty() || !rand.chance(option.generate_chance)) return;
  const float money = option.sidearm_money.random_in_range(rand);
  std::vector<GearPair> working;
  for (const GearPair& pair : weapon_pairs) {
    if (pair.price > money || !has_any_tag(option.weapon_tags, pair.thing->weapon_tags)) continue;
    const std::uint32_t seed = static_cast<std::uint32_t>(pawn.id) ^ pair.thing->short_hash ^ 0x1B3B648u;
    if (pair.thing->generate_allow_chance >= 1.0f || chance_seeded(world, seed, pair.thing->generate_allow_chance)) {
      working.push_back(pair);
    }
  }
  if (working.empty()) return;
  const GearPair* selected =
      rand.try_random_element_by_weight(working, [](const GearPair& pair) { return pair.commonality() * pair.price; });
  if (selected == nullptr) return;
  Thing& weapon = make_thing(world, selected->thing, selected->stuff);
  if (rand.value() < biocode_chance && has_comp(*weapon.def, "CompBiocodable")) weapon.biocoded_for = &pawn;
  load_weapon_with_rand_ammo(world, props, weapon, rand);
  if (combat::ce::can_fit_in_inventory(world, pawn, weapon) <= 0) return;
  post_process_generated_gear(world, weapon, pawn, rand);
  combat::ce::inventory_add(world, pawn, weapon);
  try_generate_ammo_for(world, pawn, props, weapon, mathf::round_to_int(option.magazine_count.random_in_range(rand)));
  combat::ce::update_inventory(world, pawn);
}

// LoadoutPropertiesExtension.TryGenerateShieldFor: with a one-handed primary
// (CE_OneHandedWeapon) or none, shield tags and the shield chance, a shield
// pair of the tags within the shield money (allowed by generateAllowChance on
// the pawn's seeded value), wearable with what the pawn wears, with parts to
// wear it on and of an allowed material when the kind forces one, picked by
// commonality times price and worn when its worn bulk and mass fit. Its
// colour is cosmetic.
void try_generate_shield_for(World& world, Pawn& pawn, const LoadoutPropertiesExtension& props,
                             const Thing* primary_gun, Rand& rand) {
  if ((primary_gun != nullptr && !contains_name(primary_gun->def->weapon_tags, "CE_OneHandedWeapon")) ||
      props.shield_tags.empty() || !rand.chance(props.shield_chance)) {
    return;
  }
  const float money = props.shield_money.random_in_range(rand);
  const std::vector<GearPair> shield_pairs = make_pairs(
      world, [](const ThingDef& thing) { return thing.thing_class == "Apparel_Shield"; }, WeaponCommonality::Keep);
  const BodyDef& body = *race_props(pawn).body;
  const ThingFilter* material = nullptr;
  if (props.force_shield_material && props.shield_material_filter.has_value()) {
    material = &world.pack().derived<ResolvedShieldMaterialFilters>().filters.at(&props);
  }
  std::vector<GearPair> working;
  for (const GearPair& pair : shield_pairs) {
    if (!(pair.price < money) || !has_any_tag(props.shield_tags, pair.thing->apparel->tags)) continue;
    if (!(pair.thing->generate_allow_chance >= 1.0f ||
          value_seeded(world, static_cast<std::uint32_t>(pawn.id) ^ 68715844u) <= pair.thing->generate_allow_chance)) {
      continue;
    }
    // Pawn_ApparelTracker.CanWearWithoutDroppingAnything.
    if (!std::ranges::all_of(pawn.apparel, [&](const Thing* worn) {
          return can_wear_together(world.pack(), *pair.thing, *worn->def, body);
        })) {
      continue;
    }
    if (!has_parts_to_wear(pawn, *pair.thing)) continue;
    if (props.force_shield_material && (material == nullptr || pair.stuff == nullptr || !material->allows(*pair.stuff))) {
      continue;
    }
    working.push_back(pair);
  }
  if (working.empty()) return;
  const GearPair* selected =
      rand.try_random_element_by_weight(working, [](const GearPair& pair) { return pair.commonality() * pair.price; });
  if (selected == nullptr) return;
  Thing& shield = make_thing(world, selected->thing, selected->stuff);
  if (combat::ce::can_fit_in_inventory(world, pawn, shield, false, true) > 0) {
    wear_made(world, pawn, shield);
    combat::ce::update_inventory(world, pawn);
  }
}

// Harmony_PawnWeaponGenerator_TryGenerateWeaponFor, the postfix of
// PawnWeaponGenerator.TryGenerateWeaponFor: LoadoutPropertiesExtension.GenerateLoadoutFor
// for a kind with the extension and the request's (else the kind's) biocode
// chance. A pawn incapable of manipulation or violence, or no tool user, gets
// nothing; then the forced sidearm, the primary's rounds (loaded, then
// primaryMagazineCount magazines carried), the shield and the sidearms in
// order. CE's ThingOwner patches have kept CompInventory current through the
// gear so far (update_inventory first).
void generate_ce_loadout(World& world, Pawn& pawn, const PawnGenerationRequest& request, Rand& rand) {
  const PawnKindDef& kind = kind_def_of(pawn);
  const auto* props = kind.mod_extension<LoadoutPropertiesExtension>();
  if (props == nullptr) return;
  const float biocode_chance = request.biocode_weapon_chance > 0.0f ? request.biocode_weapon_chance
                                                                    : kind.biocode_weapon_chance;
  if (!health::capable_of(world, pawn, world.pack().get<PawnCapacityDef>("Manipulation")) ||
      work_tag_is_disabled(pawn, WorkTags::Violent) || !race_props(pawn).tool_user()) {
    return;
  }
  // The game logs an error and gives nothing.
  if (!combat::ce::has_inventory(pawn)) {
    throw std::logic_error("CE tried generating loadout for " + describe(pawn) + " without CompInventory");
  }
  combat::ce::update_inventory(world, pawn);
  // LoadoutPropertiesExtension.Reset's weapon pairs: PawnWeaponGenerator's,
  // with its own commonality normalization.
  std::vector<GearPair> weapon_pairs;
  if (props->forced_sidearm.has_value() || !props->sidearms.empty()) {
    weapon_pairs = make_pairs(
        world,
        [](const ThingDef& thing) { return thing.equipment_type == EquipmentType::Primary && !thing.weapon_tags.empty(); },
        WeaponCommonality::CombatExtended);
  }
  if (props->forced_sidearm.has_value()) {
    try_generate_weapon_with_ammo_for(world, pawn, *props, *props->forced_sidearm, weapon_pairs, biocode_chance, rand);
  }
  Thing* primary_gun = primary(pawn);
  if (primary_gun != nullptr) {
    load_weapon_with_rand_ammo(world, *props, *primary_gun, rand);
    combat::ce::update_inventory(world, pawn);
    try_generate_ammo_for(world, pawn, *props, *primary_gun,
                          mathf::round_to_int(props->primary_magazine_count.random_in_range(rand)));
  }
  try_generate_shield_for(world, pawn, *props, primary_gun, rand);
  for (const SidearmOption& option : props->sidearms) {
    try_generate_weapon_with_ammo_for(world, pawn, *props, option, weapon_pairs, biocode_chance, rand);
  }
}

}  // namespace

float GearPair::commonality() const {
  float value = commonality_multiplier * thing->generate_commonality;
  if (stuff != nullptr) value *= stuff->stuff_props->commonality;
  return derp ? value * 0.01f : value;
}

std::vector<GearPair> sidearm_pairs(World& world) {
  // GettersFilters.getValidWeapons uses ThingStuffPair.AllWith directly.
  return make_pairs(world, [](const ThingDef& def) {
    return def.is_weapon() && !def.weapon_tags.empty() && !def.destroy_on_drop;
  }, WeaponCommonality::Keep);
}

Thing& make_generated_weapon(World& world, Pawn& pawn, const PawnGenerationRequest& request, const GearPair& pair,
                             Rand& rand) {
  Thing& weapon = make_thing(world, pair.thing, pair.stuff);
  post_process_generated_gear(world, weapon, pawn, rand);
  const float biocode_chance = request.biocode_weapon_chance > 0.0f ? request.biocode_weapon_chance
                                                                    : kind_def_of(pawn).biocode_weapon_chance;
  // CompBiocodable.CodeFor (Thing::biocoded_for) of a weapon with the comp.
  if (rand.value() < biocode_chance && has_comp(*weapon.def, "CompBiocodable")) weapon.biocoded_for = &pawn;
  return weapon;
}

void remove_shields_from_two_handed_pawn(World& world, Pawn& pawn) {
  const Thing* weapon = primary(pawn);
  if (weapon == nullptr || contains_name(weapon->def->weapon_tags, "CE_OneHandedWeapon")) return;
  for (std::size_t i = pawn.apparel.size(); i-- > 0;) {
    Thing& worn = *pawn.apparel[i];
    if (is_a(worn, "Apparel_Shield") && !worn.destroyed) destroy(world, worn);
  }
}

// MechRepairUtility.GenerateWeapon restores the weapon from the kind's
// weapon tags, without granting another set of clothing or inventory.
void replace_mech_weapon(World& world, Pawn& pawn, Rand& rand) {
  const PawnKindDef& kind = kind_def_of(pawn);
  if (kind.weapon_tags.empty()) return;
  for (const Thing* weapon : pawn.equipment) {
    if (weapon_tag_matches(kind, *weapon->def)) return;
  }
  PawnGenerationRequest request;
  request.kind = &kind;
  request.faction = world.find_faction(pawn.faction);
  generate_weapon(world, pawn, request, rand);
  if (world.ruleset() == Ruleset::CombatExtended) {
    generate_ce_loadout(world, pawn, request, rand);
  }
}

void generate_gear(World& world, Pawn& pawn, const PawnGenerationRequest& request, Rand& rand) {
  generate_starting_apparel(world, pawn, request, rand);
  generate_inventory(world, pawn, request, rand);
  const bool ce = world.ruleset() == Ruleset::CombatExtended;
  if (!request.dont_give_weapon) {
    generate_weapon(world, pawn, request, rand);
    if (ce) generate_ce_loadout(world, pawn, request, rand);
  }
  if (ce) remove_shields_from_two_handed_pawn(world, pawn);
  if (world.simple_sidearms) generate_sidearms(world, pawn, request, rand);
}

bool body_has_parts_to_wear(const BodyDef& body, const ThingDef& apparel) {
  for (const BodyPartGroupDef* group : apparel.apparel->body_part_groups) {
    for (const BodyPartRecord* part : body.all_parts) {
      if (std::ranges::find(part->groups, group) != part->groups.end()) return true;
    }
  }
  return false;
}

bool wear(World& world, Pawn& pawn, const ThingDef& apparel, const ThingDef* stuff) {
  Thing& made = make_thing(world, &apparel, stuff);
  if (!has_parts_to_wear(pawn, apparel)) {
    destroy(world, made);
    return false;
  }
  wear_made(world, pawn, made);
  return true;
}

}  // namespace rwsim::scenario::detail
