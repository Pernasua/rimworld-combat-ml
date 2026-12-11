// Verse.HediffGiver, its modelled subclasses and HediffGiverUtility: the givers
// a race's HediffGiverSetDefs, a hediff's def or its stage list, run when a
// hediff is added and every 60 ticks.

#include <algorithm>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "health_internal.hpp"
#include "rwsim/core/gen_hash.hpp"
#include "rwsim/data/body_defs.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/pawn_kind_defs.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim::health::detail {

namespace {

enum class GiverKind {
  Bleeding,
  BrainInjury,
  AddSeverity,
  Refresh,
  // HediffGiver_Hypothermia, _Heat, _Terrain and _VacuumBurn act on the
  // temperature, the terrain and vacuum, none of which the model has: a pawn
  // stands at a comfortable temperature on ordinary ground, where they give
  // nothing and draw nothing.
  Environment,
  // HediffGiver_Random, _RandomDrugEffect, _RandomAgeCurved and _Birthday give
  // chronic conditions and diseases over days and years, out of scope because
  // rwsim covers combat only; their draws are skipped as well.
  OutOfScope,
};

GiverKind giver_kind(const HediffGiver& giver) {
  if (giver.as<HediffGiver_Bleeding>() != nullptr) return GiverKind::Bleeding;
  if (giver.as<HediffGiver_BrainInjury>() != nullptr) return GiverKind::BrainInjury;
  if (giver.as<HediffGiver_AddSeverity>() != nullptr) return GiverKind::AddSeverity;
  if (giver.as<HediffGiver_Refresh>() != nullptr) return GiverKind::Refresh;
  const std::string& name = giver.class_name;
  if (name == "HediffGiver_Hypothermia" || name == "HediffGiver_Heat" || name == "HediffGiver_Terrain" ||
      name == "HediffGiver_VacuumBurn") {
    return GiverKind::Environment;
  }
  if (name == "HediffGiver_Random" || name == "HediffGiver_RandomDrugEffect" ||
      name == "HediffGiver_RandomAgeCurved" || name == "HediffGiver_Birthday") {
    return GiverKind::OutOfScope;
  }
  throw std::logic_error("health: hediff giver class " + name + " is not modelled");
}

const HediffDef& giver_hediff(const HediffGiver& giver) {
  if (giver.hediff == nullptr) throw std::logic_error("health: " + giver.class_name + " names no hediff");
  return *giver.hediff;
}

// HediffGiverUtility.TryApply with useCoverage. The output list keeps the load
// ids of the added hediffs that are still in the set.
bool try_apply_to_parts(World& world, Pawn& pawn, Rand& rand, const HediffGiver& giver, std::vector<int>* added) {
  const HediffDef& def = giver_hediff(giver);
  // An empty partsToAffect stands for the C# null list.
  const bool listed_parts = !giver.parts_to_affect.empty();
  if (giver.can_affect_any_live_part || listed_parts) {
    bool applied = false;
    for (int i = 0; i < giver.count_to_affect; ++i) {
      std::vector<const BodyPartRecord*> candidates;
      for (const BodyPartRecord* part : not_missing_parts(pawn)) {
        if (listed_parts && std::ranges::find(giver.parts_to_affect, part->def) == giver.parts_to_affect.end()) {
          continue;
        }
        if (giver.can_affect_any_live_part && !part->def->alive) continue;
        if (has_hediff(pawn, def, part) || part_or_any_ancestor_has_directly_added_parts(pawn, *part)) continue;
        candidates.push_back(part);
      }
      if (candidates.empty()) break;
      // RandomElementByWeight returns null for a zero total, and the hediff
      // is then made without a part.
      const BodyPartRecord* const* pick =
          rand.random_element_by_weight(candidates, [](const BodyPartRecord* part) { return part->coverage_abs; });
      HediffRecord hediff = make_hediff(pawn, rand, def, pick != nullptr ? *pick : nullptr);
      const HediffRecord* in_set = add_hediff(world, pawn, rand, std::move(hediff), nullptr, nullptr, nullptr);
      if (added != nullptr && in_set != nullptr) added->push_back(in_set->load_id);
      applied = true;
    }
    return applied;
  }
  if (has_hediff(pawn, def)) return false;
  const HediffRecord* in_set = add_hediff(world, pawn, rand, make_hediff(pawn, rand, def, nullptr), nullptr, nullptr, nullptr);
  if (added != nullptr && in_set != nullptr) added->push_back(in_set->load_id);
  return true;
}

// HediffGiver.TryApply. Quest lodgers, quest pawns and mutants do not exist in
// the model, so their gates always pass.
bool try_apply(World& world, Pawn& pawn, Rand& rand, const HediffGiver& giver, std::vector<int>* added = nullptr) {
  const HediffDef& def = giver_hediff(giver);
  if (!giver.allow_on_beggars && kind_def_of(pawn).def_name == "Beggar") return false;
  if (cur_life_stage(pawn)->def_name == "HumanlikeBaby") {
    if (world.difficulty == nullptr) throw std::logic_error("health: HediffGiver.TryApply needs world.difficulty");
    if (world.difficulty->babies_are_healthy) return false;
  }
  // Pawn_GeneTracker.HediffGiversCanGive.
  for (const GeneRecord& gene : pawn.genes) {
    if (gene_active(pawn, gene) && std::ranges::find(gene.def->hediff_givers_cannot_give, &def) !=
                                       gene.def->hediff_givers_cannot_give.end()) {
      return false;
    }
  }
  return try_apply_to_parts(world, pawn, rand, giver, added);
}

// HediffGiver_BrainInjury.OnHediffAdded; Pawn.IsSubhuman holds only for
// mutants, so it never stops the roll. The letter is not modelled.
bool brain_injury_on_hediff_added(World& world, Pawn& pawn, Rand& rand, const HediffGiver_BrainInjury& giver,
                                  const HediffRecord& added) {
  if (!is_injury(added)) return false;
  const BodyPartRecord* part = part_of(pawn, added);
  if (part == nullptr || part != brain(pawn)) return false;
  const float fraction = added.severity / part_max_health(pawn, *part);
  return rand.value() < fraction * giver.chance_per_damage_pct && try_apply(world, pawn, rand, giver);
}

// HediffGiver.OnIntervalPassed with the subclass overrides.
void on_interval_passed(World& world, Pawn& pawn, Rand& rand, const HediffGiver& giver) {
  switch (giver_kind(giver)) {
    case GiverKind::Bleeding: {
      // HediffGiver_Bleeding.OnIntervalPassed.
      const float bleed_rate = bleed_rate_total(pawn);
      adjust_severity(world, pawn, rand, giver_hediff(giver), bleed_rate >= 0.1f ? bleed_rate * 0.001f : -0.00033333333f);
      return;
    }
    case GiverKind::AddSeverity: {
      // HediffGiver_AddSeverity.OnIntervalPassed: on the pawn's nested hash
      // tick (60, about 1200), the MTB in hours over 1200 ticks; then
      // TryApply (its letter is presentation) and the severity added to the
      // first hediff of the def.
      const auto& add = *giver.as<HediffGiver_AddSeverity>();
      if (!gen::is_nested_hash_interval_tick(world.tick(), pawn.id, 60, 1200) ||
          !rand.mtb_event_occurs(add.mtb_hours, 2500.0f, 1200.0f)) {
        return;
      }
      try_apply(world, pawn, rand, giver);
      HediffRecord* hediff = first_hediff_of_def(pawn, giver_hediff(giver));
      if (hediff == nullptr) throw std::logic_error("health: " + giver.class_name + " found no hediff to add severity to");
      severity_set(world, pawn, rand, *hediff, hediff->severity + add.severity_amount);
      return;
    }
    case GiverKind::Refresh:
      // HediffGiver_Refresh.OnIntervalPassed: the first hediff of the def
      // starts its age again, else TryApply (the letter is presentation).
      if (HediffRecord* hediff = first_hediff_of_def(pawn, giver_hediff(giver))) {
        hediff->age_ticks = 0;
      } else {
        try_apply(world, pawn, rand, giver);
      }
      return;
    case GiverKind::BrainInjury:
    case GiverKind::Environment:
    case GiverKind::OutOfScope:
      return;
  }
}

}  // namespace

void givers_on_hediff_added(World& world, Pawn& pawn, Rand& rand, HediffRecord added) {
  for (const HediffGiverSetDef* set : race(pawn).hediff_giver_sets) {
    for (const Poly<HediffGiver>& giver : set->hediff_givers) {
      // Only HediffGiver_BrainInjury overrides OnHediffAdded; the base
      // returns false.
      if (giver_kind(*giver) == GiverKind::BrainInjury) {
        brain_injury_on_hediff_added(world, pawn, rand, *giver->as<HediffGiver_BrainInjury>(), added);
      }
    }
  }
}

void givers_on_interval_passed(World& world, Pawn& pawn, Rand& rand, const std::vector<Poly<HediffGiver>>& givers) {
  for (const Poly<HediffGiver>& giver : givers) on_interval_passed(world, pawn, rand, *giver);
}

// The race's givers from Pawn_HealthTracker.HealthTickInterval, which stops
// once the pawn is dead.
void race_givers_on_interval_passed(World& world, Pawn& pawn, Rand& rand) {
  for (const HediffGiverSetDef* set : race(pawn).hediff_giver_sets) {
    for (const Poly<HediffGiver>& giver : set->hediff_givers) {
      on_interval_passed(world, pawn, rand, *giver);
      if (pawn.dead()) return;
    }
  }
}

}  // namespace rwsim::health::detail

namespace rwsim::health {

bool try_apply_giver(World& world, Pawn& pawn, const HediffGiver& giver, std::vector<int>* added_load_ids) {
  Rand rand = detail::open_rand(world, pawn, rng::kAddHediff);
  return detail::try_apply(world, pawn, rand, giver, added_load_ids);
}

}  // namespace rwsim::health
