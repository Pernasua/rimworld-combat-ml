// RimWorld.StatWorker: GetValue, GetValueUnfinalized, FinalizeValue,
// StatOffsetFromGear and IsDisabledFor, with the StatDef.IsImmutable flag and
// the per-stat worker and part resolution.

#include <cmath>
#include <cstddef>
#include <functional>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/ability_defs.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/hediff_defs.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/stat_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/stats/skills.hpp"
#include "rwsim/stats/stat_source.hpp"
#include "rwsim/stats/traits.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/vacuum_grid.hpp"
#include "rwsim/world/world.hpp"
#include "stat_plan.hpp"

namespace rwsim::stats {

namespace {

// float.Epsilon, the smallest positive float.
constexpr float kFloatEpsilon = std::numeric_limits<float>::denorm_min();

// StatUtility.GetStatOffsetFromList and GetStatFactorFromList: the first entry
// for the stat, else 0 or 1.
float offset_from_list(const std::vector<StatModifier>& list, const StatDef& stat) {
  for (const StatModifier& modifier : list) {
    if (modifier.stat == &stat) return modifier.value;
  }
  return 0.0f;
}
float factor_from_list(const std::vector<StatModifier>& list, const StatDef& stat) {
  for (const StatModifier& modifier : list) {
    if (modifier.stat == &stat) return modifier.value;
  }
  return 1.0f;
}
// The StatModifierQuality overloads of the same lookups.
float offset_from_list(const std::vector<StatModifierQuality>& list, const StatDef& stat, QualityCategory quality) {
  for (const StatModifierQuality& modifier : list) {
    if (modifier.stat == &stat) return modifier.value(quality);
  }
  return 0.0f;
}
float factor_from_list(const std::vector<StatModifierQuality>& list, const StatDef& stat, QualityCategory quality) {
  for (const StatModifierQuality& modifier : list) {
    if (modifier.stat == &stat) return modifier.value(quality);
  }
  return 1.0f;
}

// StatWorker.GetBaseValueFor: the def's statBases entry, else the stat's
// defaultBaseValue.
float base_value_for(const StatRequest& req, const StatDef& stat) {
  for (const StatModifier& modifier : req.def->stat_bases) {
    if (modifier.stat == &stat) return modifier.value;
  }
  return stat.default_base_value;
}

// StatWorker.ScaleFactor.
float scale_factor(float factor, float scale) { return 1.0f - (1.0f - factor) * scale; }

// SkillNeed_BaseBonus.ValueFor and SkillNeed_Direct.ValueFor; the base
// SkillNeed.ValueFor throws NotImplementedException.
float skill_need_value_for(const DataPack& pack, const SkillNeed& need, const Pawn& pawn) {
  if (!has_skills(pawn)) return 1.0f;
  if (const auto* bonus = need.as<SkillNeed_BaseBonus>()) {
    return bonus->base_value + bonus->bonus_per_level * static_cast<float>(skill_level(pack, pawn, *need.skill));
  }
  if (const auto* direct = need.as<SkillNeed_Direct>()) {
    const std::vector<float>& values = direct->values_per_level;
    const auto level = static_cast<std::size_t>(skill_level(pack, pawn, *need.skill));
    if (values.size() > level) return values[level];
    if (!values.empty()) return values.back();
    return 1.0f;
  }
  throw std::logic_error("SkillNeed.ValueFor is not implemented for class " + need.class_name);
}

// PawnCapacityOffset.GetOffset.
float capacity_offset(const PawnCapacityOffset& offset, float level) {
  return (mathf::min(level, offset.max) - 1.0f) * offset.scale;
}

// PawnCapacityFactor.GetFactor.
float capacity_factor(const PawnCapacityFactor& factor, float level) {
  float num = level;
  if (factor.allowed_defect != 0.0f && num < 1.0f) num = mathf::inverse_lerp(0.0f, 1.0f - factor.allowed_defect, num);
  if (num > factor.max) num = factor.max;
  if (factor.use_reciprocal) num = std::fabs(num) < 0.001f ? 5.0f : mathf::min(1.0f / num, 5.0f);
  return num;
}

const LifeStageDef& life_stage(const Pawn& pawn) {
  const LifeStageDef* stage = cur_life_stage(pawn);
  if (stage == nullptr) throw std::logic_error(describe(pawn) + " has no life stage");
  return *stage;
}

// StatWorker.IsDisabledFor.
bool base_disabled_for(const DataPack& pack, const Thing* thing, const StatDef& stat) {
  if (stat.never_disabled) return false;
  if (stat.skill_need_factors.empty() && stat.skill_need_offsets.empty() && stat.disable_if_skill_disabled == nullptr) {
    return false;
  }
  const Pawn* pawn = thing != nullptr ? as_pawn(*thing) : nullptr;
  if (pawn == nullptr || !has_skills(*pawn)) return false;
  for (const Poly<SkillNeed>& need : stat.skill_need_factors) {
    if (need->required && skill_totally_disabled(pack, *pawn, *need->skill)) return true;
  }
  for (const Poly<SkillNeed>& need : stat.skill_need_offsets) {
    if (need->required && skill_totally_disabled(pack, *pawn, *need->skill)) return true;
  }
  return stat.disable_if_skill_disabled != nullptr &&
         skill_totally_disabled(pack, *pawn, *stat.disable_if_skill_disabled);
}

WorkerKind worker_kind(std::string_view worker_class) {
  // StatWorker_ShootingAccuracy and StatWorker_PsyfocusCost override only the
  // explanation and the label, Combat Extended's
  // StatWorker_TicksBetweenBurstShots only ValueToString.
  if (worker_class == "StatWorker" || worker_class == "StatWorker_ShootingAccuracy" ||
      worker_class == "StatWorker_PsyfocusCost" || worker_class == "StatWorker_TicksBetweenBurstShots") {
    return WorkerKind::Plain;
  }
  if (worker_class == "StatWorker_VacuumResistance") return WorkerKind::VacuumResistance;
  if (worker_class == "StatWorker_MarketValue") return WorkerKind::MarketValue;
  if (worker_class == "StatWorker_MeleeDPS") return WorkerKind::MeleeDps;
  if (worker_class == "StatWorker_MeleeArmorPenetration") return WorkerKind::MeleeArmorPenetration;
  if (worker_class == "StatWorker_MeleeAverageDPS") return WorkerKind::MeleeAverageDps;
  if (worker_class == "StatWorker_MeleeAverageArmorPenetration") return WorkerKind::MeleeAverageArmorPenetration;
  if (worker_class == "StatWorker_MeleeDamageAmountTrap") return WorkerKind::MeleeDamageAmountTrap;
  // Combat Extended's. StatWorker_ArmorPartial overrides only the explanation
  // and the draw entry label.
  if (worker_class == "StatWorker_ArmorPartial") return WorkerKind::Plain;
  if (worker_class == "StatWorker_MeleeStats") return WorkerKind::CeMeleeStats;
  if (worker_class == "StatWorker_BodyPartSharpArmor") return WorkerKind::CeBodyPartSharpArmor;
  if (worker_class == "StatWorker_BodyPartBluntArmor") return WorkerKind::CeBodyPartBluntArmor;
  if (worker_class == "StatWorker_WeaponToughness") return WorkerKind::CeWeaponToughness;
  if (worker_class == "StatWorker_MoveSpeed") return WorkerKind::CeMoveSpeed;
  if (worker_class == "StatWorker_Flammability") return WorkerKind::CeFlammability;
  if (worker_class == "StatWorker_ArmorCoverage") return WorkerKind::CeArmorCoverage;
  if (worker_class == "StatWorker_Magazine") return WorkerKind::CeMagazine;
  if (worker_class == "StatWorker_WorkSpeedGlobal") return WorkerKind::CeWorkSpeedGlobal;
  return WorkerKind::Unsupported;
}

// StatDef.PopulateMutableStats over the defs the pack binds. PreceptDef,
// WeaponTraitDef, InspirationDef and CompProperties_Facility are not in it
// (docs/ARCHITECTURE.md "Stats" lists what that changes).
std::vector<bool> mutable_stats(const DataPack& pack) {
  std::vector<bool> result(pack.defs<StatDef>().size(), false);
  const auto add = [&](const std::vector<StatModifier>& modifiers) {
    for (const StatModifier& modifier : modifiers) result[modifier.stat->index] = true;
  };
  for (const TraitDef& trait : pack.defs<TraitDef>()) {
    for (const TraitDegreeData& data : trait.degree_datas) {
      add(data.stat_offsets);
      add(data.stat_factors);
    }
  }
  for (const HediffDef& hediff : pack.defs<HediffDef>()) {
    for (const HediffStage& stage : hediff.stages) {
      add(stage.stat_offsets);
      add(stage.stat_factors);
      for (const StatDef* multiplier : {stage.stat_offset_effect_multiplier, stage.stat_factor_effect_multiplier,
                                        stage.capacity_factor_effect_multiplier}) {
        if (multiplier != nullptr) result[multiplier->index] = true;
      }
    }
  }
  for (const GeneDef& gene : pack.defs<GeneDef>()) {
    add(gene.stat_offsets);
    add(gene.stat_factors);
    for (const ConditionalStatAffecter& affecter : gene.conditional_stat_affecters) {
      add(affecter.stat_offsets);
      add(affecter.stat_factors);
    }
  }
  for (const ThingDef& thing : pack.defs<ThingDef>()) add(thing.equipped_stat_offsets);
  for (const LifeStageDef& stage : pack.defs<LifeStageDef>()) {
    add(stage.stat_factors);
    add(stage.stat_offsets);
  }
  return result;
}

// The stats a hediff stage's statOffsetsBySeverity or statFactorsBySeverity
// names: the sim reads those lists for any stat, and
// StatDef.PopulateMutableStats does not count them.
std::vector<bool> stats_by_severity(const DataPack& pack) {
  std::vector<bool> result(pack.defs<StatDef>().size(), false);
  for (const HediffDef& hediff : pack.defs<HediffDef>()) {
    for (const HediffStage& stage : hediff.stages) {
      for (const StatModifierBySeverity& modifier : stage.stat_offsets_by_severity) result[modifier.stat->index] = true;
      for (const StatModifierBySeverity& modifier : stage.stat_factors_by_severity) result[modifier.stat->index] = true;
    }
  }
  return result;
}

// StatDef.IsImmutable.
bool is_immutable(const StatDef& stat, const std::vector<bool>& mutable_by_index) {
  if (stat.worker_class != "StatWorker") return false;
  if (!stat.skill_need_offsets.empty() || !stat.skill_need_factors.empty() || !stat.capacity_offsets.empty() ||
      !stat.capacity_factors.empty() || !stat.stat_factors.empty() || !stat.parts.empty() ||
      !stat.post_process_stat_factors.empty()) {
    return false;
  }
  return !mutable_by_index[stat.index];
}

}  // namespace

StatWorkerSource::StatWorkerSource(const World& world)
    : world_(world), pack_(world.pack()), defs_(StatDefOf::of(pack_)), verbs_(*this, defs_) {
  const std::vector<bool> mutable_by_index = mutable_stats(pack_);
  const std::vector<bool> by_severity = stats_by_severity(pack_);
  plans_.reserve(pack_.defs<StatDef>().size());
  for (const StatDef& stat : pack_.defs<StatDef>()) {
    StatPlan& plan = plans_.emplace_back();
    plan.def = &stat;
    plan.worker = worker_kind(stat.worker_class);
    for (const Poly<StatPart>& part : stat.parts) {
      plan.parts.push_back(PartPlan{part_kind(part->class_name), part.get(), &stat});
    }
    plan.immutable = is_immutable(stat, mutable_by_index);
    plan.cached = plan.immutable && !by_severity[stat.index];
  }
}

StatWorkerSource::~StatWorkerSource() = default;

void StatWorkerSource::throw_unknown_stat(const StatDef& stat) {
  throw std::invalid_argument("stat " + stat.def_name + " is not a def of this source's pack");
}

const StatPlan& StatWorkerSource::plan(const StatDef& stat) const {
  if (stat.index >= plans_.size() || plans_[stat.index].def != &stat) [[unlikely]] {
    throw_unknown_stat(stat);
  }
  return plans_[stat.index];
}

bool StatWorkerSource::immutable(const StatDef& stat) const { return plan(stat).immutable; }

std::size_t StatWorkerSource::EquipmentStatKeyHash::operator()(const EquipmentStatKey& key) const noexcept {
  const std::size_t part = std::hash<const StatPart*>{}(key.part);
  const std::size_t def = std::hash<const ThingDef*>{}(key.def);
  return (part * 31u + def) * 31u + static_cast<std::size_t>(key.quality);
}

float StatWorkerSource::equipment_stat_cached(const StatPart& part, const Thing& equipment,
                                              const StatDef& stat) const {
  // EquipmentStatKey: the def and the quality, Normal without a CompQuality.
  const EquipmentStatKey key{&part, equipment.def, equipment.quality.value_or(QualityCategory::Normal)};
  if (const auto found = equipment_stats_.find(key); found != equipment_stats_.end()) return found->second;
  const float computed = stat_value(equipment, stat, true);
  equipment_stats_.emplace(key, computed);
  return computed;
}

float StatWorkerSource::stat_value(const Thing& thing, const StatDef& stat, bool apply_post_process) const {
  // StatWorker.GetValue(Thing, bool, int): only the immutable path passes the
  // flag on; a mutable stat evaluates GetValue(StatRequest.For(thing)) with
  // its default true.
  const StatPlan& stat_plan = plan(stat);
  if (!stat_plan.immutable) return value_with_plan(StatRequest::for_thing(thing), stat, stat_plan, true);
  if (!stat_plan.cached) return value_with_plan(StatRequest::for_thing(thing), stat, stat_plan, apply_post_process);
  // StatWorker.immutableStatCache, keyed by the thing (thing ids are never
  // reused) and the flag.
  const std::uint64_t key = (static_cast<std::uint64_t>(static_cast<std::uint32_t>(thing.id)) << 32) |
                            (static_cast<std::uint64_t>(stat.index) << 1) | (apply_post_process ? 1u : 0u);
  const auto found = immutable_values_.find(key);
  if (found != immutable_values_.end() && found->second.def == thing.def && found->second.stuff == thing.stuff &&
      found->second.quality == thing.quality) {
    return found->second.value;
  }
  const float computed = value_with_plan(StatRequest::for_thing(thing), stat, stat_plan, apply_post_process);
  immutable_values_[key] = ImmutableValue{thing.def, thing.stuff, thing.quality, computed};
  return computed;
}

float StatWorkerSource::stat_value_abstract(const ThingDef& def, const StatDef& stat, const ThingDef* stuff) const {
  return value(StatRequest::for_def(def, stuff), stat);
}

float StatWorkerSource::stat_value_ability(const AbilityDef& def, const StatDef& stat, const Pawn* for_pawn) const {
  const StatPlan& stat_plan = plan(stat);
  if (stat_plan.worker != WorkerKind::Plain) {
    throw std::logic_error("stat " + stat.def_name + " of ability " + def.def_name + " has worker class " +
                           stat.worker_class + ", which evaluates no ability request in the sim");
  }
  if (!stat_plan.parts.empty()) {
    throw std::logic_error("stat " + stat.def_name + " has parts, which the sim applies to no ability request");
  }
  // StatWorker.GetBaseValueFor reads StatRequest.StatBases, the ability's.
  float val = stat.default_base_value;
  for (const StatModifier& modifier : def.stat_bases) {
    if (modifier.stat == &stat) {
      val = modifier.value;
      break;
    }
  }
  // GetValueUnfinalized's ForAbility branch.
  for (const StatDef* factor : stat.stat_factors) {
    float base = 1.0f;
    for (const StatModifier& modifier : def.stat_bases) {
      if (modifier.stat == factor) {
        base = modifier.value;
        break;
      }
    }
    val *= base;
  }
  // FinalizeValue with applyPostProcess; the post-process stat factors need a thing.
  if (!stat.post_process_curve.empty()) val = stat.post_process_curve.evaluate(val);
  if (mathf::abs(val) > stat.round_to_five_over) val = mathf::round(val / 5.0f) * 5.0f;
  if (stat.round_value) val = static_cast<float>(mathf::round_to_int(val));
  return mathf::clamp(val, stat.min_value, stat.max_value);
}

float StatWorkerSource::value(const StatRequest& req, const StatDef& stat, bool apply_post_process) const {
  return value_with_plan(req, stat, plan(stat), apply_post_process);
}

float StatWorkerSource::value_with_plan(const StatRequest& req, const StatDef& stat, const StatPlan& stat_plan,
                                        bool apply_post_process) const {
  float val = value_unfinalized_with_plan(req, stat, stat_plan, apply_post_process);
  if (stat_plan.worker == WorkerKind::CeWeaponToughness) {
    ce_weapon_toughness_finalize(*this, req, stat_plan, val);
    return val;
  }

  // StatWorker.FinalizeValue. Find.Scenario.GetStatFactor is 1: the sim's
  // scenarios have no stat parts.
  for (const PartPlan& part : stat_plan.parts) transform_value(*this, part, req, val);
  if (apply_post_process && !stat.post_process_curve.empty()) val = stat.post_process_curve.evaluate(val);
  if (apply_post_process && !stat.post_process_stat_factors.empty() && req.has_thing()) {
    for (const StatDef* factor : stat.post_process_stat_factors) val *= stat_value(*req.thing, *factor, true);
  }
  if (mathf::abs(val) > stat.round_to_five_over) val = mathf::round(val / 5.0f) * 5.0f;
  if (stat.round_value) val = static_cast<float>(mathf::round_to_int(val));
  if (apply_post_process) val = mathf::clamp(val, stat.min_value, stat.max_value);
  return val;
}

float StatWorkerSource::value_unfinalized(const StatRequest& req, const StatDef& stat, bool apply_post_process) const {
  return value_unfinalized_with_plan(req, stat, plan(stat), apply_post_process);
}

float StatWorkerSource::value_unfinalized_with_plan(const StatRequest& req, const StatDef& stat,
                                                    const StatPlan& stat_plan, bool apply_post_process) const {
  switch (stat_plan.worker) {
    case WorkerKind::Plain: return plain_value_unfinalized(*this, req, stat);
    case WorkerKind::VacuumResistance:
      if (req.thing != nullptr) {
        if (const Pawn* pawn = as_pawn(*req.thing); pawn != nullptr && vacuum_immune_race(*pawn)) return 1.0f;
      }
      return plain_value_unfinalized(*this, req, stat);
    case WorkerKind::MarketValue: return market_value_unfinalized(*this, req, stat);
    case WorkerKind::MeleeDps: return melee_dps(*this, req, apply_post_process);
    case WorkerKind::MeleeArmorPenetration: return melee_armor_penetration(*this, req);
    case WorkerKind::MeleeAverageDps: return melee_average_dps(*this, req);
    case WorkerKind::MeleeAverageArmorPenetration: return melee_average_armor_penetration(*this, req);
    case WorkerKind::MeleeDamageAmountTrap: return melee_damage_amount_trap(*this, req, stat);
    case WorkerKind::CeMeleeStats:
    case WorkerKind::CeWeaponToughness: return plain_value_unfinalized(*this, req, stat);
    case WorkerKind::CeBodyPartSharpArmor: return ce_body_part_armor_unfinalized(req, true);
    case WorkerKind::CeBodyPartBluntArmor: return ce_body_part_armor_unfinalized(req, false);
    case WorkerKind::CeMoveSpeed: return ce_move_speed_unfinalized(*this, req, stat);
    case WorkerKind::CeFlammability: return ce_flammability_unfinalized(*this, req, stat);
    case WorkerKind::CeArmorCoverage: return ce_armor_coverage_unfinalized(*this, req);
    case WorkerKind::CeMagazine: return ce_magazine_unfinalized(req);
    case WorkerKind::CeWorkSpeedGlobal: return ce_work_speed_global_unfinalized(*this, req, stat);
    case WorkerKind::Unsupported: break;
  }
  throw std::logic_error("stat " + stat.def_name + " has worker class " + stat.worker_class +
                         ", which the sim does not model");
}

float plain_value_unfinalized(const StatWorkerSource& source, const StatRequest& req, const StatDef& stat) {
  const World& world = source.world();
  // The DevMode IsDisabledFor check only logs.
  float num = base_value_for(req, stat);
  const Pawn* pawn = req.thing != nullptr ? as_pawn(*req.thing) : nullptr;
  if (pawn != nullptr) {
    if (has_skills(*pawn)) {
      for (const Poly<SkillNeed>& need : stat.skill_need_offsets) {
        num += skill_need_value_for(source.pack(), *need, *pawn);
      }
    } else {
      num += stat.no_skill_offset;
    }
    for (const PawnCapacityOffset& offset : stat.capacity_offsets) {
      num += capacity_offset(offset, health::capacity_level(world, *pawn, *offset.capacity));
    }
    for (const TraitRecord& trait : pawn->traits) {
      num += trait_offset_of_stat(trait, stat);
    }
    for (const HediffRecord& hediff : pawn->health.hediffs) {
      const HediffStage* stage = health::hediff_stage(hediff);
      if (stage == nullptr) continue;
      // HediffStatsUtility.GetStatOffsetForSeverity.
      float offset = offset_from_list(stage->stat_offsets, stat);
      if (offset != 0.0f) {
        if (stage->stat_offset_effect_multiplier != nullptr) {
          offset *= source.stat_value(*pawn, *stage->stat_offset_effect_multiplier, true);
        }
        if (stage->multiply_stat_changes_by_severity) offset *= hediff.severity;
      } else {
        for (const StatModifierBySeverity& by_severity : stage->stat_offsets_by_severity) {
          if (by_severity.stat == &stat) {
            offset = by_severity.value_by_severity.evaluate(hediff.severity);
            break;
          }
        }
      }
      num += offset;
    }
    // Pawn.Ideo is null: the sim has no ideologies.
    for (const GeneRecord& gene : pawn->genes) {
      if (!gene_active(*pawn, gene)) continue;
      num += offset_from_list(gene.def->stat_offsets, stat);
      for (const ConditionalStatAffecter& affecter : gene.def->conditional_stat_affecters) {
        if (affecter_applies(affecter, req)) num += offset_from_list(affecter.stat_offsets, stat);
      }
    }
    const LifeStageDef& stage = life_stage(*pawn);
    num += offset_from_list(stage.stat_offsets, stat);
    for (const Thing* apparel : pawn->apparel) num += source.stat_offset_from_gear(*apparel, stat);
    if (const Thing* weapon = primary(*pawn)) num += source.stat_offset_from_gear(*weapon, stat);
    for (const TraitRecord& trait : pawn->traits) {
      num *= trait_multiplier_of_stat(trait, stat);
    }
    for (const HediffRecord& hediff : pawn->health.hediffs) {
      const HediffStage* hstage = health::hediff_stage(hediff);
      if (hstage == nullptr) continue;
      // HediffStatsUtility.GetStatFactorForSeverity.
      float factor = factor_from_list(hstage->stat_factors, stat);
      if (std::fabs(factor - 1.0f) > kFloatEpsilon) {
        if (hstage->stat_factor_effect_multiplier != nullptr) {
          factor = scale_factor(factor, source.stat_value(*pawn, *hstage->stat_factor_effect_multiplier, true));
        }
        if (hstage->multiply_stat_changes_by_severity) factor = scale_factor(factor, hediff.severity);
      } else {
        for (const StatModifierBySeverity& by_severity : hstage->stat_factors_by_severity) {
          if (by_severity.stat == &stat) {
            factor = by_severity.value_by_severity.evaluate(hediff.severity);
            break;
          }
        }
      }
      num *= factor;
    }
    for (const GeneRecord& gene : pawn->genes) {
      if (!gene_active(*pawn, gene)) continue;
      num *= factor_from_list(gene.def->stat_factors, stat);
      for (const ConditionalStatAffecter& affecter : gene.def->conditional_stat_affecters) {
        if (affecter_applies(affecter, req)) num *= factor_from_list(affecter.stat_factors, stat);
      }
    }
    num *= factor_from_list(stage.stat_factors, stat);
  }

  if (req.stuff != nullptr) {
    if (!req.stuff->stuff_props.has_value()) {
      throw std::logic_error("stuff " + req.stuff->def_name + " has no stuffProps");
    }
    const StuffProperties& stuff = *req.stuff->stuff_props;
    // Thing.TryGetQuality: only a thing with CompQuality has one.
    const bool has_quality = req.thing != nullptr && req.thing->quality.has_value();
    if (num > 0.0f || stat.apply_factors_if_negative) {
      num *= factor_from_list(stuff.stat_factors, stat);
      if (has_quality) num *= factor_from_list(stuff.stat_factors_quality, stat, *req.thing->quality);
    }
    num += offset_from_list(stuff.stat_offsets, stat);
    if (has_quality) num += offset_from_list(stuff.stat_offsets_quality, stat, *req.thing->quality);
  }

  if (req.has_thing()) {
    // ThingComp.GetStatOffset and GetStatFactor: only CompUniqueWeapon (weapon
    // traits) and CompAffectedByFacilities override them, and the sim models
    // neither.
    for (const StatDef* factor : stat.stat_factors) num *= source.stat_value(*req.thing, *factor, true);
    if (pawn != nullptr) {
      if (has_skills(*pawn)) {
        for (const Poly<SkillNeed>& need : stat.skill_need_factors) {
          num *= skill_need_value_for(source.pack(), *need, *pawn);
        }
      } else {
        num *= stat.no_skill_factor;
      }
      for (const PawnCapacityFactor& factor : stat.capacity_factors) {
        const float level_factor = capacity_factor(factor, health::capacity_level(world, *pawn, *factor.capacity));
        num = mathf::lerp(num, num * level_factor, factor.weight);
      }
      // Pawn.Inspired is false: the sim has no inspirations.
    }
  }
  return num;
}

float StatWorkerSource::stat_offset_from_gear(const Thing& gear, const StatDef& stat) const {
  // CompBladelinkWeapon traits are deferred with weapon traits.
  float val = offset_from_list(gear.def->equipped_stat_offsets, stat);
  if (std::fabs(val) > kFloatEpsilon) {
    const StatRequest gear_req = StatRequest::for_thing(gear);
    for (const PartPlan& part : plan(stat).parts) transform_value(*this, part, gear_req, val);
  }
  return val;
}

bool StatWorkerSource::is_disabled_for(const Thing* thing, const StatDef& stat) const {
  // CombatExtended.StatWorker_MeleeStats.IsDisabledFor: a thing with building
  // properties is disabled exactly when it is a turret; others ask the base.
  if (plan(stat).worker == WorkerKind::CeMeleeStats && thing != nullptr && thing->def->building.has_value()) {
    return thing->def->building->is_turret();
  }
  if (base_disabled_for(pack_, thing, stat)) return true;
  // StatWorker_MeleeDPS and StatWorker_MeleeArmorPenetration also defer to
  // MeleeHitChance.
  const WorkerKind worker = plan(stat).worker;
  if (worker == WorkerKind::MeleeDps || worker == WorkerKind::MeleeArmorPenetration) {
    return is_disabled_for(thing, defs_.melee_hit_chance);
  }
  return false;
}

}  // namespace rwsim::stats
