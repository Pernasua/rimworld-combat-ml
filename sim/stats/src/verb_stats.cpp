#include "rwsim/stats/verb_stats.hpp"

#include <algorithm>
#include <stdexcept>
#include <utility>

#include "rwsim/core/ticks.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/damage_defs.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/job_defs.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/data/verb_properties.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/stats/stat_def_of.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/stat_source.hpp"

namespace rwsim::stats {
namespace {

// DamageDef.armorCategory.multStat, which the game dereferences unchecked.
const StatDef& armor_category_mult_stat(const DamageDef& damage) {
  if (damage.armor_category == nullptr || damage.armor_category->mult_stat == nullptr) {
    throw std::logic_error("DamageDef " + damage.def_name + " has no armorCategory.multStat");
  }
  return *damage.armor_category->mult_stat;
}

// Pawn_AgeTracker.CurLifeStage, which the game dereferences unchecked.
const LifeStageDef& life_stage_of(const Pawn& pawn) {
  const LifeStageDef* stage = cur_life_stage(pawn);
  if (stage == nullptr) throw std::logic_error(describe(pawn) + " has no life stage");
  return *stage;
}

bool below_min_intelligence(const VerbProperties& verb, const Pawn* attacker) {
  return attacker != nullptr &&
         static_cast<int>(race_props(*attacker).intelligence) < static_cast<int>(verb.min_intelligence);
}

}  // namespace

namespace {

// VerbUtility.GetAllVerbProperties' order: each entry with its index, until
// visit returns true; whether it did.
template <class F>
bool visit_verb_properties(const DataPack& pack, const std::vector<VerbProperties>& verbs,
                           const std::vector<Tool>& tools, F&& visit) {
  int index = 0;
  for (const VerbProperties& verb : verbs) {
    if (visit(index++, VerbPropertiesWithSource{&verb, nullptr})) return true;
  }
  for (const Tool& tool : tools) {
    for (const ManeuverDef& maneuver : pack.defs<ManeuverDef>()) {
      if (std::find(tool.capacities.begin(), tool.capacities.end(), maneuver.required_capacity) ==
          tool.capacities.end()) {
        continue;
      }
      if (!maneuver.verb.has_value()) throw std::logic_error("ManeuverDef " + maneuver.def_name + " has no verb");
      if (visit(index++, VerbPropertiesWithSource{&*maneuver.verb, &tool})) return true;
    }
  }
  return false;
}

}  // namespace

std::vector<VerbPropertiesWithSource> all_verb_properties(const DataPack& pack,
                                                          const std::vector<VerbProperties>& verbs,
                                                          const std::vector<Tool>& tools) {
  std::vector<VerbPropertiesWithSource> result;
  visit_verb_properties(pack, verbs, tools, [&](int, const VerbPropertiesWithSource& entry) {
    result.push_back(entry);
    return false;
  });
  return result;
}

std::optional<VerbPropertiesWithSource> verb_properties_at(const DataPack& pack,
                                                           const std::vector<VerbProperties>& verbs,
                                                           const std::vector<Tool>& tools, int index) {
  std::optional<VerbPropertiesWithSource> found;
  if (index < 0) return found;
  visit_verb_properties(pack, verbs, tools, [&](int i, const VerbPropertiesWithSource& entry) {
    if (i != index) return false;
    found = entry;
    return true;
  });
  return found;
}

std::optional<std::pair<int, VerbPropertiesWithSource>> first_primary_verb_properties(
    const DataPack& pack, const std::vector<VerbProperties>& verbs, const std::vector<Tool>& tools) {
  std::optional<std::pair<int, VerbPropertiesWithSource>> found;
  visit_verb_properties(pack, verbs, tools, [&](int i, const VerbPropertiesWithSource& entry) {
    if (!entry.verb_props->is_primary) return false;
    found.emplace(i, entry);
    return true;
  });
  return found;
}

float VerbStats::tool_base_melee_damage(const Tool& tool, const Thing* equipment, const DamageDef* damage) const {
  float num = tool.power;
  if (equipment != nullptr) {
    num *= stats_.stat_value(*equipment, defs_.melee_weapon_damage_multiplier, true);
    if (equipment->stuff != nullptr && damage != nullptr) {
      num *= stats_.stat_value_abstract(*equipment->stuff, armor_category_mult_stat(*damage), nullptr);
    }
  }
  return num;
}

float VerbStats::tool_base_melee_damage(const Tool& tool, const ThingDef* equipment, const ThingDef* stuff,
                                        const DamageDef* damage) const {
  float num = tool.power;
  if (stuff != nullptr) {
    if (equipment == nullptr) throw std::logic_error("Tool.AdjustedBaseMeleeDamageAmount: stuff without equipment");
    num *= stats_.stat_value_abstract(*equipment, defs_.melee_weapon_damage_multiplier, stuff);
    if (damage != nullptr) num *= stats_.stat_value_abstract(*stuff, armor_category_mult_stat(*damage), nullptr);
  }
  return num;
}

float VerbStats::tool_cooldown(const Tool& tool, const Thing* equipment) const {
  return tool.cooldown_time *
         (equipment != nullptr ? stats_.stat_value(*equipment, defs_.melee_weapon_cooldown_multiplier, true) : 1.0f);
}

float VerbStats::tool_cooldown(const Tool& tool, const ThingDef* equipment, const ThingDef* stuff) const {
  return tool.cooldown_time *
         (equipment != nullptr ? stats_.stat_value_abstract(*equipment, defs_.melee_weapon_cooldown_multiplier, stuff)
                               : 1.0f);
}

float VerbStats::melee_damage_amount(const VerbProperties& verb, const Tool* tool, const Pawn* attacker,
                                     const Thing* equipment, const HediffVerbSource* hediff_source) const {
  float num = tool != nullptr ? tool_base_melee_damage(*tool, equipment, verb.melee_damage_def)
                              : static_cast<float>(verb.melee_damage_base_amount);
  if (attacker != nullptr) num *= damage_factor_for(verb, tool, attacker, hediff_source);
  return num;
}

float VerbStats::melee_damage_amount(const VerbProperties& verb, const Tool* tool, const Pawn* attacker,
                                     const ThingDef* equipment, const ThingDef* stuff,
                                     const HediffVerbSource* hediff_source) const {
  float num = tool != nullptr ? tool_base_melee_damage(*tool, equipment, stuff, verb.melee_damage_def)
                              : static_cast<float>(verb.melee_damage_base_amount);
  if (attacker != nullptr) num *= damage_factor_for(verb, tool, attacker, hediff_source);
  return num;
}

float VerbStats::armor_penetration(const VerbProperties& verb, const Tool* tool, const Pawn* attacker,
                                   const Thing* equipment, const HediffVerbSource* hediff_source) const {
  float num = tool != nullptr ? tool->armor_penetration : verb.melee_armor_penetration_base;
  if (num < 0.0f) {
    num = melee_damage_amount(verb, tool, attacker, equipment, hediff_source) * 0.015f;
  } else if (equipment != nullptr) {
    num *= stats_.stat_value(*equipment, defs_.melee_weapon_damage_multiplier, true);
  }
  return num;
}

float VerbStats::armor_penetration(const VerbProperties& verb, const Tool* tool, const Pawn* attacker,
                                   const ThingDef* equipment, const ThingDef* stuff,
                                   const HediffVerbSource* hediff_source) const {
  float num = tool != nullptr ? tool->armor_penetration : verb.melee_armor_penetration_base;
  if (num < 0.0f) {
    num = melee_damage_amount(verb, tool, attacker, equipment, stuff, hediff_source) * 0.015f;
  } else if (equipment != nullptr) {
    num *= stats_.stat_value_abstract(*equipment, defs_.melee_weapon_damage_multiplier, stuff);
  }
  return num;
}

float VerbStats::selection_weight_from_damage(const VerbProperties& verb, const Tool* tool, float expected_damage,
                                              bool comes_from_pawn_native_verbs) {
  float num = 1.0f;
  if (expected_damage >= 0.001f || verb.verb_class != "Verb_MeleeApplyHediff") num *= expected_damage * expected_damage;
  num *= verb.commonality;
  if (tool != nullptr) num *= tool->chance_factor;
  if (comes_from_pawn_native_verbs && (tool == nullptr || !tool->always_treat_as_weapon)) num *= 0.3f;
  return num;
}

float VerbStats::melee_selection_weight(const VerbProperties& verb, const Tool* tool, const Pawn* attacker,
                                        const Thing* equipment, const HediffVerbSource* hediff_source,
                                        bool comes_from_pawn_native_verbs) const {
  if (!verb.is_melee_attack() || below_min_intelligence(verb, attacker)) return 0.0f;
  return selection_weight_from_damage(verb, tool, melee_damage_amount(verb, tool, attacker, equipment, hediff_source),
                                      comes_from_pawn_native_verbs);
}

float VerbStats::melee_selection_weight(const VerbProperties& verb, const Tool* tool, const Pawn* attacker,
                                        const ThingDef* equipment, const ThingDef* stuff,
                                        const HediffVerbSource* hediff_source,
                                        bool comes_from_pawn_native_verbs) const {
  if (!verb.is_melee_attack() || below_min_intelligence(verb, attacker)) return 0.0f;
  return selection_weight_from_damage(
      verb, tool, melee_damage_amount(verb, tool, attacker, equipment, stuff, hediff_source),
      comes_from_pawn_native_verbs);
}

float VerbStats::cooldown(const VerbProperties& verb, const Tool* tool, const Pawn* attacker,
                          const Thing* equipment) const {
  float num = verb.default_cooldown_time;
  if (tool != nullptr) {
    num = tool_cooldown(*tool, equipment);
  } else if (equipment != nullptr && !verb.is_melee_attack()) {
    num = stats_.stat_value(*equipment, defs_.ranged_weapon_cooldown, true);
  }
  if (attacker != nullptr) {
    num *= stats_.stat_value(*attacker, verb.is_melee_attack() ? defs_.melee_cooldown_factor
                                                               : defs_.ranged_cooldown_factor, true);
  }
  return num;
}

float VerbStats::cooldown(const VerbProperties& verb, const Tool* tool, const Pawn* attacker,
                          const ThingDef* equipment, const ThingDef* stuff) const {
  float num = verb.default_cooldown_time;
  if (tool != nullptr) {
    num = tool_cooldown(*tool, equipment, stuff);
  } else if (equipment != nullptr && !verb.is_melee_attack()) {
    num = stats_.stat_value_abstract(*equipment, defs_.ranged_weapon_cooldown, stuff);
  }
  if (attacker != nullptr) {
    num *= stats_.stat_value(*attacker, verb.is_melee_attack() ? defs_.melee_cooldown_factor
                                                               : defs_.ranged_cooldown_factor, true);
  }
  return num;
}

int VerbStats::cooldown_ticks(const VerbProperties& verb, const Tool* tool, const Pawn* attacker,
                              const Thing* equipment) const {
  return ticks::seconds_to_ticks(cooldown(verb, tool, attacker, equipment));
}

float VerbStats::damage_factor_for(const VerbProperties& verb, const Tool* tool, const Pawn* attacker,
                                   const HediffVerbSource* hediff_source) const {
  float num = 1.0f;
  if (attacker == nullptr) return num;
  if (hediff_source != nullptr && hediff_source->part != nullptr) {
    num *= health::part_efficiency(*hediff_source->pawn, *hediff_source->part, /*ignore_added_parts=*/true);
  } else {
    // VerbProperties.AdjustedLinkedBodyPartsGroup and
    // AdjustedEnsureLinkedBodyPartsGroupAlwaysUsable: the tool's, else the verb's.
    const BodyPartGroupDef* group = tool != nullptr ? tool->linked_body_parts_group : verb.linked_body_parts_group;
    if (group != nullptr) {
      float average = health::natural_parts_average_efficiency(*attacker, *group);
      bool ensure_usable = tool != nullptr ? tool->ensure_linked_body_parts_group_always_usable
                                           : verb.ensure_linked_body_parts_group_always_usable;
      if (ensure_usable) average = mathf::max(average, 0.4f);
      num *= average;
    }
  }
  if (verb.is_melee_attack()) {
    num *= life_stage_of(*attacker).melee_damage_factor;
    num *= stats_.stat_value(*attacker, defs_.melee_damage_factor, true);
  }
  return num;
}

}  // namespace rwsim::stats
