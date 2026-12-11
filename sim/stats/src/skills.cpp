#include "rwsim/stats/skills.hpp"

#include <algorithm>
#include <stdexcept>
#include <vector>

#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/hediff_defs.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/pawn_kind_defs.hpp"
#include "rwsim/data/royalty_defs.hpp"
#include "rwsim/data/stat_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/world/pawn.hpp"

namespace rwsim::stats {
namespace {

// GeneDef.AptitudeFor, TraitDegreeData.AptitudeFor and HediffDef.AptitudeFor
// all sum the levels of the entries naming the skill.
int aptitude_for(const std::vector<Aptitude>& aptitudes, const SkillDef& skill) {
  int sum = 0;
  for (const Aptitude& entry : aptitudes) {
    if (entry.skill == &skill) sum += entry.level;
  }
  return sum;
}

const SkillRecord* find_record(const Pawn& pawn, const SkillDef& skill) {
  for (const SkillRecord& record : pawn.skills) {
    if (record.def == &skill) return &record;
  }
  return nullptr;
}

}  // namespace

bool has_skills(const Pawn& pawn) { return humanlike(pawn); }

int aptitude(const Pawn& pawn, const SkillDef& skill) {
  int sum = 0;
  for (const GeneRecord& gene : pawn.genes) {
    if (gene_active(pawn, gene)) sum += aptitude_for(gene.def->aptitudes, skill);
  }
  for (const TraitRecord& trait : pawn.traits) {
    if (trait.suppressed) continue;
    const TraitDegreeData* data = trait.def->data_at_degree(trait.degree);
    if (data == nullptr) throw std::logic_error("trait " + trait.def->def_name + " has no degree data");
    sum += aptitude_for(data->aptitudes, skill);
  }
  for (const HediffRecord& hediff : pawn.health.hediffs) sum += aptitude_for(hediff.def->aptitudes, skill);
  return sum;
}

bool work_type_disabled(const Pawn& pawn, const WorkTypeDef& work_type, bool permanent_only) {
  const auto disables = [&](WorkTags tags) { return (tags & work_type.work_tags) != WorkTags::None; };
  // BackstoryDef.DisabledWorkTypes and Trait.GetDisabledWorkTypes, read only
  // for a pawn that is not a slave.
  if (!pawn.is_slave()) {
    if (pawn.childhood != nullptr && disables(pawn.childhood->work_disables)) return true;
    if (pawn.adulthood != nullptr && disables(pawn.adulthood->work_disables)) return true;
    for (const TraitRecord& trait : pawn.traits) {
      if (trait.suppressed) continue;
      if (std::ranges::find(trait.def->disabled_work_types, &work_type) != trait.def->disabled_work_types.end()) {
        return true;
      }
      if (disables(trait.def->disabled_work_tags)) return true;
    }
  }
  if (permanent_only) return false;
  // Pawn_HealthTracker.DisabledWorkTypes.
  for (const HediffRecord& hediff : pawn.health.hediffs) {
    if (const HediffStage* stage = health::hediff_stage(hediff); stage != nullptr && disables(stage->disabled_work_tags)) {
      return true;
    }
  }
  // RoyalTitleDef.DisabledWorkTypes of each conceited title, for a pawn that
  // is not a slave.
  if (!pawn.is_slave()) {
    for (const RoyalTitleRecord& title : pawn.royal_titles) {
      if (title.conceited && disables(title.def->disabled_work_tags)) return true;
    }
  }
  // Gene.DisabledWorkTypes.
  for (const GeneRecord& gene : pawn.genes) {
    if (gene_active(pawn, gene) && disables(gene.def->disabled_work_tags)) return true;
  }
  // GuestUtility.GetDisabledWorkTypes.
  if (pawn.is_slave() && work_type.disabled_for_slaves) return true;
  // LifeStageWorkSettings.IsDisabled.
  for (const LifeStageWorkSettings& settings : pawn.def->race->life_stage_work_settings) {
    if (settings.work_type == &work_type && age_biological_years(pawn) < settings.min_age) return true;
  }
  return false;
}

bool skill_disabled_by(const DataPack& pack, const SkillDef& skill, WorkTags disabled_tags, const Pawn& pawn,
                       bool permanent_only) {
  if ((disabled_tags & skill.disabling_work_tags) != WorkTags::None) return true;
  if (skill.never_disabled_based_on_work_types) return false;
  bool relevant_to_any = false;
  for (const WorkTypeDef& work_type : pack.defs<WorkTypeDef>()) {
    for (const SkillDef* relevant : work_type.relevant_skills) {
      if (relevant != &skill) continue;
      if (!work_type_disabled(pawn, work_type, permanent_only)) return false;
      relevant_to_any = true;
    }
  }
  return relevant_to_any;
}

bool skill_totally_disabled(const DataPack& pack, const Pawn& pawn, const SkillDef& skill) {
  return skill_disabled_by(pack, skill, combined_disabled_work_tags(pawn), pawn, false);
}

bool skill_permanently_disabled(const DataPack& pack, const Pawn& pawn, const SkillDef& skill) {
  return skill_disabled_by(pack, skill, combined_disabled_work_tags(pawn), pawn, true);
}

int skill_level(const DataPack& pack, const Pawn& pawn, const SkillDef& skill, bool include_aptitudes) {
  if (skill_totally_disabled(pack, pawn, skill)) return 0;
  const SkillRecord* record = find_record(pawn, skill);
  int level = record != nullptr ? record->level : 0;
  if (include_aptitudes) level += aptitude(pawn, skill);
  return std::clamp(level, 0, 20);
}

}  // namespace rwsim::stats
