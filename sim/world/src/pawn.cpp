#include "rwsim/world/pawn.hpp"

#include <algorithm>

#include <stdexcept>

#include "rwsim/core/ticks.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/faction_defs.hpp"
#include "rwsim/data/hediff_defs.hpp"
#include "rwsim/data/job_defs.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/pawn_kind_defs.hpp"
#include "rwsim/data/royalty_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/world/faction.hpp"
#include "rwsim/world/game_null_reference.hpp"
#include "rwsim/world/listener.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim {

namespace {

// A faction id names the player faction (Faction.IsPlayer); a null faction does not.
bool faction_is_player(const World& world, FactionId id) {
  const Faction* faction = world.find_faction(id);
  return faction != nullptr && is_player(*faction);
}

// Hediff.CurStage: the def's stage at the hediff's severity, null for a def
// without stages. The classes that override it (Hediff_BandNode,
// Hediff_DisruptorFlash) build stages with stat and capacity changes only, so
// the fields read here keep their defaults there.
const HediffStage* cur_stage(const HediffRecord& hediff) {
  const std::vector<HediffStage>& stages = hediff.def->stages;
  if (stages.empty()) return nullptr;
  return &stages[static_cast<std::size_t>(hediff.def->stage_at_severity(hediff.severity))];
}

}  // namespace

const RaceProperties& race_props(const Pawn& pawn) {
  if (pawn.def == nullptr || !pawn.def->race.has_value()) {
    throw std::logic_error("pawn " + std::to_string(pawn.id) + " has no race properties");
  }
  return *pawn.def->race;
}

const PawnKindDef& kind_def_of(const Pawn& pawn) {
  if (pawn.kind_def == nullptr) throw std::logic_error("pawn " + std::to_string(pawn.id) + " has no kindDef");
  return *pawn.kind_def;
}

bool humanlike(const Pawn& pawn) { return race_props(pawn).humanlike(); }

int age_biological_years(const Pawn& pawn) { return static_cast<int>(pawn.age_biological_ticks / ticks::kPerYear); }

float age_biological_years_float(const Pawn& pawn) {
  return static_cast<float>(pawn.age_biological_ticks) / static_cast<float>(ticks::kPerYear);
}

DevelopmentalStage developmental_stage(const Pawn& pawn) {
  const LifeStageDef* stage = cur_life_stage(pawn);
  return stage != nullptr ? stage->developmental_stage : DevelopmentalStage::Adult;
}

const LifeStageDef* cur_life_stage(const Pawn& pawn) {
  const RaceProperties& race = race_props(pawn);
  const std::vector<LifeStageAge>& ages = race.life_stage_ages;
  if (ages.empty()) throw std::logic_error(pawn.def->def_name + " has no lifeStageAges");
  // Pawn_AgeTracker.RecalculateLifeStageIndex: a humanlike compares whole years;
  // another race maps its growth fraction onto the last stage's minAge, with
  // the growth CalculateInitialGrowth derives from the age while the tracker
  // has not set one. lockedLifeStageIndex (mutants) is deferred.
  float age_years;
  if (race.humanlike()) {
    age_years = static_cast<float>(age_biological_years(pawn));
  } else {
    const float last_min_age = ages.back().min_age;
    const float growth =
        pawn.growth < 0.0f ? mathf::clamp01(age_biological_years_float(pawn) / last_min_age) : pawn.growth;
    age_years = mathf::lerp(0.0f, last_min_age, growth);
  }
  int index = 0;
  for (int i = static_cast<int>(ages.size()) - 1; i >= 0; --i) {
    if (ages[static_cast<std::size_t>(i)].min_age <= age_years + 1E-06f) {
      index = i;
      break;
    }
  }
  return ages[static_cast<std::size_t>(index)].def;
}

float body_size(const Pawn& pawn) { return cur_life_stage(pawn)->body_size_factor * race_props(pawn).base_body_size; }

float health_scale(const Pawn& pawn) {
  return cur_life_stage(pawn)->health_scale_factor * race_props(pawn).base_health_scale;
}

Thing* primary(const Pawn& pawn) {
  for (Thing* equipment : pawn.equipment) {
    if (equipment->def->equipment_type == EquipmentType::Primary) return equipment;
  }
  return nullptr;
}

bool in_aggro_mental_state(const Pawn& pawn) {
  const MentalStateDef* def = pawn.mental_state_def();
  return def != nullptr && def->is_aggro();
}

bool is_colonist(const World& world, const Pawn& pawn) {
  return faction_is_player(world, pawn.faction) && humanlike(pawn) && !is_subhuman(pawn) &&
         (!pawn.is_slave() || slave_is_secure(pawn));
}

bool is_free_colonist(const World& world, const Pawn& pawn) { return is_colonist(world, pawn) && pawn.is_freeman(); }

bool is_free_non_slave_colonist(const World& world, const Pawn& pawn) {
  return is_free_colonist(world, pawn) && !pawn.is_slave();
}

bool is_colonist_player_controlled(const World& world, const Pawn& pawn) {
  if (!pawn.spawned || !is_colonist(world, pawn) || pawn.mental_state_def() != nullptr) return false;
  return pawn.is_freeman() || pawn.is_slave();
}

bool affected_by_darkness(const World& world, const Pawn& pawn) {
  if (!pawn.spawned || !humanlike(pawn) || pawn.downed()) return false;
  const bool colony_mutant = is_subhuman(pawn) && faction_is_player(world, pawn.faction) && pawn.mutant->can_be_drafted;
  return colony_mutant || is_colonist_player_controlled(world, pawn);
}

bool is_prisoner_of_colony(const World& world, const Pawn& pawn) {
  return pawn.is_prisoner() && faction_is_player(world, pawn.host_faction);
}

bool is_slave_of_colony(const World& world, const Pawn& pawn) {
  return pawn.is_slave() && faction_is_player(world, pawn.faction);
}

bool slave_is_secure(const Pawn& pawn) {
  // Pawn_GuestTracker.SlaveIsSecure; the SlaveRebellionUtility.IsRebelling
  // check reads the pawn's lord job, which the sim does not model.
  if (pawn.released || pawn.in_mental_state()) return false;
  if (pawn.spawned && pawn.ai.cur_job.has_value() && pawn.ai.cur_job->exit_map_on_arrival) return false;
  return true;
}

bool roamer(const Pawn& pawn) {
  // Pawn.RoamMtbDays: the race's, null while any hediff's stage removes it
  // (HediffSet.RemoveRoamMtb).
  if (!race_props(pawn).roam_mtb_days.has_value()) return false;
  for (const HediffRecord& hediff : pawn.health.hediffs) {
    const HediffStage* stage = cur_stage(hediff);
    if (stage != nullptr && stage->remove_roam_mtb) return false;
  }
  return true;
}

bool fence_blocked(const Pawn& pawn) {
  if (!roamer(pawn)) return false;
  const JobDef* job = cur_job_def(pawn);
  return job == nullptr || !job->ignore_fence_blocked;
}

bool should_avoid_fences(const Pawn& pawn) {
  // Pawn.ShouldAvoidFences; Pawn_RopeTracker.AnyRopeesFenceBlocked is not
  // modelled (no roping in combat).
  return fence_blocked(pawn);
}

const JobDef* cur_job_def(const Pawn& pawn) { return pawn.ai.cur_job.has_value() ? pawn.ai.cur_job->def : nullptr; }

bool cur_job_cleared(const Pawn& pawn) { return pawn.ai.cur_job.has_value() && pawn.ai.cur_job->def == nullptr; }

void job_get_cached_driver(const World& world, const Job& job, const Pawn& pawn) {
  if (world.ruleset() != Ruleset::CombatExtended || job.cached_driver) return;
  // Job.MakeDriver: Activator.CreateInstance(def.driverClass).
  if (job.def == nullptr) throw GameNullReference("Job.GetCachedDriver of the cleared job of " + describe(pawn));
  job.cached_driver = true;
  job.current_driver_made_last = false;
}

bool is_fighting(const Pawn& pawn) {
  const JobDef* def = cur_job_def(pawn);
  if (def == nullptr) return false;
  const std::string& job = def->def_name;
  return job == "AttackMelee" || job == "AttackStatic" || job == "Wait_Combat" || job == "PredatorHunt" ||
         job == "ManTurret";
}

bool is_wild_man(const Pawn& pawn) {
  return !is_subhuman(pawn) && kind_def_of(pawn).def_name == "WildMan";
}

bool non_humanlike_or_wild_man(const Pawn& pawn) { return !humanlike(pawn) || is_wild_man(pawn); }

bool wild_man_should_reach_outside_now(const World& world, const Pawn& pawn) {
  if (!is_wild_man(pawn)) return false;
  if (world.listener != nullptr && world.listener->wild_man_ever_reached_outside(world, pawn)) return false;
  return !pawn.is_prisoner() || pawn.released;
}

const std::vector<Tool>& pawn_tools(const Pawn& pawn) {
  if (pawn.mutant != nullptr && !pawn.mutant->tools.empty()) return pawn.mutant->tools;
  return pawn.def->tools;
}

bool is_shambler(const Pawn& pawn) { return pawn.mutant != nullptr && pawn.mutant->def_name == "Shambler"; }

bool is_subhuman(const Pawn& pawn) { return pawn.mutant != nullptr && pawn.mutant->considered_subhuman; }

bool breathes_air(const Pawn& pawn) { return pawn.mutant == nullptr || pawn.mutant->breathes_air; }

bool can_attack_while_crawling(const Pawn& pawn) {
  return pawn.mutant != nullptr && pawn.mutant->can_attack_while_crawling;
}

bool can_open_doors(const Pawn& pawn) {
  if (pawn.mutant != nullptr) return pawn.mutant->can_open_doors;
  return kind_def_of(pawn).can_open_doors;
}

bool can_open_any_door(const World& world, const Pawn& pawn) {
  if (pawn.mutant != nullptr && pawn.mutant->can_open_any_door) return true;
  if (wild_man_should_reach_outside_now(world, pawn)) return true;
  if (world.listener != nullptr && world.listener->lord_can_open_any_door(world, pawn)) return true;
  return kind_def_of(pawn).can_open_any_door;
}

// Pawn_GeneTracker.AffectedByDarkness.
bool genes_ignore_darkness(const Pawn& pawn) {
  for (const GeneRecord& gene : pawn.genes) {
    if (gene_active(pawn, gene) && gene.def->ignore_darkness) return true;
  }
  return false;
}

bool gene_active(const Pawn& pawn, const GeneRecord& gene) {
  if (pawn.mutant != nullptr) {
    const auto& disabled = pawn.mutant->disables_genes;
    if (std::ranges::find(disabled, gene.def) != disabled.end()) return false;
  }
  return !gene.overridden && static_cast<float>(age_biological_years(pawn)) >= gene.def->min_age_active;
}

WorkTags combined_disabled_work_tags(const Pawn& pawn) {
  // Pawn.CombinedDisabledWorkTags with Pawn_StoryTracker.DisabledWorkTagsBackstoryTraitsAndGenes
  // and Pawn_GeneTracker.DisabledWorkTags expanded. Ideoligion roles, quest
  // parts are outside the scenario.
  WorkTags tags = pawn.mutant != nullptr ? pawn.mutant->work_disables : WorkTags::None;
  if (pawn.childhood != nullptr) tags |= pawn.childhood->work_disables;
  if (pawn.adulthood != nullptr) tags |= pawn.adulthood->work_disables;
  for (const TraitRecord& trait : pawn.traits) {
    if (!trait.suppressed) tags |= trait.def->disabled_work_tags;
  }
  for (const GeneRecord& gene : pawn.genes) {
    if (gene_active(pawn, gene)) tags |= gene.def->disabled_work_tags;
  }
  if (pawn.kind_def != nullptr) tags |= pawn.kind_def->disabled_work_tags;
  for (const RoyalTitleRecord& title : pawn.royal_titles) {
    if (title.conceited) tags |= title.def->disabled_work_tags;
  }
  for (const HediffRecord& hediff : pawn.health.hediffs) {
    if (const HediffStage* stage = cur_stage(hediff)) tags |= stage->disabled_work_tags;
  }
  return tags;
}

bool work_tag_is_disabled(const Pawn& pawn, WorkTags tag) {
  return (combined_disabled_work_tags(pawn) & tag) != WorkTags::None;
}

}  // namespace rwsim
