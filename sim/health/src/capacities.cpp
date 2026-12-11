// Verse.PawnCapacityUtility, the PawnCapacityWorker classes and
// Verse.PawnCapacitiesHandler.

#include <algorithm>
#include <limits>
#include <stdexcept>
#include <string>

#include "health_internal.hpp"
#include "rwsim/core/ranges.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/thing_defs.hpp"

namespace rwsim::health {

namespace {

constexpr float kNoMaximum = std::numeric_limits<float>::max();

bool has_tag_ptr(const BodyPartRecord& part, const BodyPartTagDef* tag) {
  if (tag == nullptr) return false;
  for (const BodyPartTagDef* t : part.def->tags) {
    if (t == tag) return true;
  }
  return false;
}

// PawnCapacityUtility.CalculateImmediatePartEfficiencyAndRecord.
float immediate_part_efficiency(const Pawn& pawn, const BodyPartRecord& part) {
  if (ancestor_has_directly_added_parts(pawn, part)) return 1.0f;
  return part_efficiency(pawn, part);
}

// Zero-allocation pre-order walk multiplying immediate_part_efficiency over
// every part carrying `tag` below `part` (mirrors GetConnectedParts' traversal).
void mul_child_tag_efficiency(const Pawn& pawn, const BodyPartRecord& part, const BodyPartTagDef* tag,
                              float& efficiency) {
  if (has_tag_ptr(part, tag)) efficiency *= immediate_part_efficiency(pawn, part);
  for (const BodyPartRecord& child : part.parts) mul_child_tag_efficiency(pawn, child, tag, efficiency);
}

// Zero-allocation pre-order walk summing immediate_part_efficiency for digits.
void sum_child_tag_efficiency(const Pawn& pawn, const BodyPartRecord& part, const BodyPartTagDef* tag,
                              double& total, int& count) {
  if (has_tag_ptr(part, tag)) {
    total += immediate_part_efficiency(pawn, part);
    ++count;
  }
  for (const BodyPartRecord& child : part.parts) sum_child_tag_efficiency(pawn, child, tag, total, count);
}

float tag_efficiency_cached(const detail::HealthDefOf& defs, const Pawn& pawn, const BodyPartTagDef* tag,
                            float maximum = kNoMaximum, const FloatRange* lerp = nullptr,
                            float best_part_weight = -1.0f) {
  const auto& parts = defs.parts_with_tag(body(pawn), tag);
  if (parts.empty()) return 1.0f;
  if (pawn.health.hediffs.empty()) {
    float efficiency = 1.0f;
    if (lerp != nullptr) efficiency = lerp->lerp_through_range(efficiency);
    return mathf::min(efficiency, maximum);
  }
  float sum = 0.0f;
  float best = 0.0f;
  for (const BodyPartRecord* part : parts) {
    const float efficiency = part_efficiency(pawn, *part);
    sum += efficiency;
    best = mathf::max(best, efficiency);
  }
  const int count = static_cast<int>(parts.size());
  float efficiency = (!(best_part_weight >= 0.0f) || count < 2)
                         ? sum / static_cast<float>(count)
                         : best * best_part_weight +
                               (sum - best) / static_cast<float>(count - 1) * (1.0f - best_part_weight);
  if (lerp != nullptr) efficiency = lerp->lerp_through_range(efficiency);
  return mathf::min(efficiency, maximum);
}

struct LimbEfficiency {
  float efficiency = 0.0f;
  float functional_percentage = 0.0f;
};

// PawnCapacityUtility.CalculateLimbEfficiency.
LimbEfficiency limb_efficiency(const detail::HealthDefOf& defs, const Pawn& pawn, const BodyPartTagDef* core_tag,
                               const BodyPartTagDef* segment_tag, const BodyPartTagDef* digit_tag,
                               float appendage_weight) {
  const auto& cores = defs.parts_with_tag(body(pawn), core_tag);
  if (cores.empty()) return {};
  if (pawn.health.hediffs.empty()) return {1.0f, 1.0f};
  float sum = 0.0f;
  int functional = 0;
  for (const BodyPartRecord* core : cores) {
    float efficiency = immediate_part_efficiency(pawn, *core);
    const BodyPartRecord* top = core;
    while (top->parent != nullptr && has_tag_ptr(*top->parent, segment_tag)) top = top->parent;
    mul_child_tag_efficiency(pawn, *top, segment_tag, efficiency);
    double digit_total = 0.0;
    int digit_count = 0;
    sum_child_tag_efficiency(pawn, *core, digit_tag, digit_total, digit_count);
    if (digit_count > 0) {
      // Enumerable.Average over floats sums in double and rounds once.
      const float average = static_cast<float>(digit_total / static_cast<double>(digit_count));
      efficiency = mathf::lerp(efficiency, efficiency * average, appendage_weight);
    }
    sum += efficiency;
    if (efficiency > 0.0f) ++functional;
  }
  const auto count = static_cast<float>(cores.size());
  return {sum / count, static_cast<float>(functional) / count};
}

// PawnCapacityWorker.CalculateCapacityLevel and its overrides, chosen by
// PawnCapacityDef.workerClass.
float worker_level(const World& world, const Pawn& pawn, const PawnCapacityDef& capacity) {
  const detail::HealthDefOf& defs = detail::HealthDefOf::of(world);
  const std::string& worker = capacity.worker_class;
  if (worker == "PawnCapacityWorker_Consciousness") {
    float level = tag_efficiency_cached(defs, pawn, defs.tag_consciousness_source);
    const float pain = mathf::clamp(genmath::lerp_double(0.1f, 1.0f, 0.0f, 0.4f, pain_total(pawn)), 0.0f, 0.4f);
    if (static_cast<double>(pain) >= 0.01) level -= pain;
    level = mathf::lerp(level, level * mathf::min(capacity_level(world, pawn, defs.blood_pumping), 1.0f), 0.2f);
    level = mathf::lerp(level, level * mathf::min(capacity_level(world, pawn, defs.breathing), 1.0f), 0.2f);
    return mathf::lerp(level, level * mathf::min(capacity_level(world, pawn, defs.blood_filtration), 1.0f), 0.1f);
  }
  if (worker == "PawnCapacityWorker_Moving") {
    if (cur_life_stage(pawn)->always_downed) return 0.0f;
    const LimbEfficiency limbs = limb_efficiency(defs, pawn, defs.tag_moving_limb_core, defs.tag_moving_limb_segment,
                                                 defs.tag_moving_limb_digit, 0.4f);
    if (limbs.functional_percentage < 0.4999f) return 0.0f;
    float level = limbs.efficiency * tag_efficiency_cached(defs, pawn, defs.tag_pelvis);
    level = level * tag_efficiency_cached(defs, pawn, defs.tag_spine);
    level = mathf::lerp(level, level * capacity_level(world, pawn, defs.breathing), 0.2f);
    level = mathf::lerp(level, level * capacity_level(world, pawn, defs.blood_pumping), 0.2f);
    return level * mathf::min(capacity_level(world, pawn, defs.consciousness), 1.0f);
  }
  if (worker == "PawnCapacityWorker_Manipulation") {
    const LimbEfficiency limbs = limb_efficiency(defs, pawn, defs.tag_manipulation_limb_core,
                                                 defs.tag_manipulation_limb_segment, defs.tag_manipulation_limb_digit,
                                                 0.8f);
    return limbs.efficiency * capacity_level(world, pawn, defs.consciousness);
  }
  if (worker == "PawnCapacityWorker_Talking") {
    const float level = tag_efficiency_cached(defs, pawn, defs.tag_talking_source) *
                        tag_efficiency_cached(defs, pawn, defs.tag_talking_pathway, 1.0f);
    return level * tag_efficiency_cached(defs, pawn, defs.tag_tongue, 1.0f) *
           capacity_level(world, pawn, defs.consciousness);
  }
  if (worker == "PawnCapacityWorker_Eating") {
    constexpr FloatRange kTongueLerp{0.5f, 1.0f};
    const float level = tag_efficiency_cached(defs, pawn, defs.tag_eating_source);
    return level * tag_efficiency_cached(defs, pawn, defs.tag_eating_pathway, 1.0f) *
           tag_efficiency_cached(defs, pawn, defs.tag_tongue, kNoMaximum, &kTongueLerp) *
           capacity_level(world, pawn, defs.consciousness);
  }
  // PawnCapacityWorker_Sight.PartEfficiencySpecialWeight, and the same weight
  // written into PawnCapacityWorker_Hearing.
  if (worker == "PawnCapacityWorker_Sight") {
    return tag_efficiency_cached(defs, pawn, defs.tag_sight_source, kNoMaximum, nullptr, 0.75f);
  }
  if (worker == "PawnCapacityWorker_Hearing") {
    return tag_efficiency_cached(defs, pawn, defs.tag_hearing_source, kNoMaximum, nullptr, 0.75f);
  }
  if (worker == "PawnCapacityWorker_Breathing") {
    const float level = tag_efficiency_cached(defs, pawn, defs.tag_breathing_source) *
                        tag_efficiency_cached(defs, pawn, defs.tag_breathing_pathway, 1.0f);
    return level * tag_efficiency_cached(defs, pawn, defs.tag_breathing_source_cage, 1.0f);
  }
  if (worker == "PawnCapacityWorker_BloodFiltration") {
    if (!defs.parts_with_tag(body(pawn), defs.tag_blood_filtration_kidney).empty()) {
      return tag_efficiency_cached(defs, pawn, defs.tag_blood_filtration_kidney) *
             tag_efficiency_cached(defs, pawn, defs.tag_blood_filtration_liver);
    }
    return tag_efficiency_cached(defs, pawn, defs.tag_blood_filtration_source);
  }
  if (worker == "PawnCapacityWorker_BloodPumping") {
    return tag_efficiency_cached(defs, pawn, defs.tag_blood_pumping_source);
  }
  if (worker == "PawnCapacityWorker_Metabolism") {
    return tag_efficiency_cached(defs, pawn, defs.tag_metabolism_source);
  }
  if (worker == "PawnCapacityWorker") return 1.0f;
  throw std::invalid_argument("capacity worker " + worker + " is outside the model");
}

// PawnCapacityModifier.EvaluateSetMax.
float evaluate_set_max(const World& world, const Pawn& pawn, const PawnCapacityModifier& mod) {
  if (mod.set_max_curve_override.empty() || mod.set_max_curve_evaluate_stat == nullptr) return mod.set_max;
  return mod.set_max_curve_override.evaluate(detail::pawn_stat(world, pawn, *mod.set_max_curve_evaluate_stat));
}

// PawnCapacityUtility.CalculateCapacityLevel.
float calculate_capacity_level(const World& world, const Pawn& pawn, const PawnCapacityDef& capacity) {
  if (capacity.zero_if_cannot_be_awake && !can_be_awake(world, pawn)) return 0.0f;
  float level = worker_level(world, pawn, capacity);
  if (level > 0.0f) {
    float set_max = 99999.0f;
    float factor = 1.0f;
    for (const HediffRecord& hediff : pawn.health.hediffs) {
      const HediffStage* stage = hediff_stage(hediff);
      if (stage == nullptr) continue;
      for (const PawnCapacityModifier& mod : stage->cap_mods) {
        if (mod.capacity != &capacity) continue;
        level += mod.offset;
        float post_factor = mod.post_factor;
        if (stage->capacity_factor_effect_multiplier != nullptr) {
          // StatWorker.ScaleFactor.
          post_factor =
              1.0f - (1.0f - post_factor) * detail::pawn_stat(world, pawn, *stage->capacity_factor_effect_multiplier);
        }
        factor *= post_factor;
        set_max = mathf::min(set_max, evaluate_set_max(world, pawn, mod));
      }
    }
    for (const GeneRecord& gene : pawn.genes) {
      if (!gene_active(pawn, gene)) continue;
      for (const PawnCapacityModifier& mod : gene.def->cap_mods) {
        if (mod.capacity != &capacity) continue;
        level += mod.offset;
        factor *= mod.post_factor;
        set_max = mathf::min(set_max, evaluate_set_max(world, pawn, mod));
      }
    }
    level *= factor;
    level = mathf::min(level, set_max);
  }
  level = mathf::max(level, capacity.min_value);
  // GenMath.RoundedHundredth.
  return mathf::round(level * 100.0f) / 100.0f;
}

}  // namespace

// PawnCapacityUtility.CalculatePartEfficiency.
float part_efficiency(const Pawn& pawn, const BodyPartRecord& part, bool ignore_added_parts) {
  for (const BodyPartRecord* ancestor = part.parent; ancestor != nullptr; ancestor = ancestor->parent) {
    if (const HediffRecord* added = detail::first_on_part(pawn, *ancestor, HediffClass::AddedPart)) {
      return added->def->added_part_props->part_efficiency;
    }
  }
  if (part.parent != nullptr && part_is_missing(pawn, *part.parent)) return 0.0f;
  float efficiency = 1.0f;
  if (!ignore_added_parts) {
    for (const HediffRecord& hediff : pawn.health.hediffs) {
      if (is_added_part(hediff) && hediff.part_index == part.index) {
        efficiency *= hediff.def->added_part_props->part_efficiency;
      }
    }
  }
  float offset = 0.0f;
  bool ignore_missing_hp = false;
  for (const HediffRecord& hediff : pawn.health.hediffs) {
    if (hediff.part_index != part.index) continue;
    const HediffStage* stage = hediff_stage(hediff);
    if (stage == nullptr) continue;
    offset += stage->part_efficiency_offset;
    ignore_missing_hp |= stage->part_ignore_missing_hp;
  }
  if (!ignore_missing_hp) {
    float health = get_part_health(pawn, &part) / part_max_health(pawn, part);
    if (health != 1.0f) {
      if (should_reduce_damage_to_preserve_part(part)) health = mathf::inverse_lerp(0.1f, 1.0f, health);
      efficiency *= health;
    }
  }
  efficiency += offset;
  return mathf::max(efficiency, 0.0f);
}

// PawnCapacitiesHandler.GetLevel. A capacity asked for while it is being
// computed reads 0, as the game's recursion guard does.
// PawnCapacityUtility.CalculateTagEfficiency over BodyDef.GetPartsWithTag,
// which lists the tagged parts in AllParts order.
float tag_efficiency(const Pawn& pawn, std::string_view tag, float maximum, const FloatRange* lerp,
                     float best_part_weight) {
  float sum = 0.0f;
  int count = 0;
  float best = 0.0f;
  for (const BodyPartRecord* part : body(pawn).all_parts) {
    if (!detail::has_tag(*part, tag)) continue;
    const float efficiency = part_efficiency(pawn, *part);
    sum += efficiency;
    best = mathf::max(best, efficiency);
    ++count;
  }
  if (count == 0) return 1.0f;
  float efficiency = (!(best_part_weight >= 0.0f) || count < 2)
                         ? sum / static_cast<float>(count)
                         : best * best_part_weight +
                               (sum - best) / static_cast<float>(count - 1) * (1.0f - best_part_weight);
  if (lerp != nullptr) efficiency = lerp->lerp_through_range(efficiency);
  return mathf::min(efficiency, maximum);
}

// PawnCapacityUtility.CalculateNaturalPartsAverageEfficiency: parts under an
// added part count with efficiency 0.
float natural_parts_average_efficiency(const Pawn& pawn, const BodyPartGroupDef& group) {
  if (pawn.health.ruleset == Ruleset::CombatExtended) {
    // Combat Extended's prefix (Harmony_PawnCapacityUtility): a group that
    // a tool of the primary weapon is linked to is fully efficient.
    if (const Thing* weapon = primary(pawn)) {
      for (const Tool& tool : weapon->def->tools) {
        if (tool.linked_body_parts_group == &group) return 1.0f;
      }
    }
  }
  const auto& parts = body(pawn).parts_in_group(group);
  if (parts.empty()) return 0.0f;
  if (pawn.health.hediffs.empty()) return 1.0f;
  float sum = 0.0f;
  int count = 0;
  // HediffSet.GetNotMissingParts in BodyDef.AllParts order, of the group.
  for (const BodyPartRecord* part : parts) {
    if (part_is_missing(pawn, *part)) continue;
    if (!part_or_any_ancestor_has_directly_added_parts(pawn, *part)) sum += part_efficiency(pawn, *part);
    ++count;
  }
  if (count == 0 || sum < 0.0f) return 0.0f;
  return sum / static_cast<float>(count);
}

float capacity_level(const World& world, const Pawn& pawn, const PawnCapacityDef& capacity) {
  if (pawn.dead()) return 0.0f;
  std::vector<CapacityCacheEntry>& cache = pawn.health.capacity_cache;
  // Sized to the whole registry up front so that the recursion below never
  // moves the entry being computed.
  const std::size_t count = world.pack().defs<PawnCapacityDef>().size();
  if (cache.size() < count) cache.resize(count);
  const std::size_t index = capacity.index;
  if (cache[index].status == CapacityCacheStatus::Caching) return 0.0f;
  if (cache[index].status == CapacityCacheStatus::Uncached) {
    cache[index].status = CapacityCacheStatus::Caching;
    const float value = calculate_capacity_level(world, pawn, capacity);
    cache[index].value = value;
    cache[index].status = CapacityCacheStatus::Cached;
  }
  return cache[index].value;
}

// PawnCapacitiesHandler.CapableOf.
bool capable_of(const World& world, const Pawn& pawn, const PawnCapacityDef& capacity) {
  return capacity_level(world, pawn, capacity) > capacity.min_for_capable;
}

// PawnCapacitiesHandler.CanBeAwake (no deactivated mechanoids).
bool can_be_awake(const World& world, const Pawn& pawn) {
  return detail::race(pawn).always_awake ||
         capacity_level(world, pawn, detail::HealthDefOf::of(world).consciousness) >= 0.3f;
}

}  // namespace rwsim::health
