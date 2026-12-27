#include "rwsim/scenario/pawn_generator.hpp"

#include <optional>
#include <stdexcept>
#include <string>
#include <utility>

#include "rwsim/ai/needs.hpp"
#include "rwsim/combat/ability.hpp"
#include "rwsim/core/rng.hpp"
#include "rwsim/data/ability_defs.hpp"
#include "rwsim/data/common_enums.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/faction_defs.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/pawn_kind_defs.hpp"
#include "rwsim/data/stat_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/scenario/pawn_age.hpp"
#include "rwsim/scenario/pawn_bio.hpp"
#include "rwsim/scenario/pawn_genes.hpp"
#include "rwsim/scenario/pawn_hediffs.hpp"
#include "rwsim/scenario/pawn_royalty.hpp"
#include "rwsim/scenario/pawn_skills.hpp"
#include "rwsim/scenario/pawn_traits.hpp"
#include "rwsim/scenario/pawn_traits_and_genes.hpp"
#include "rwsim/stats/skills.hpp"
#include "rwsim/world/faction.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/thing_lifecycle.hpp"
#include "rwsim/world/world.hpp"

#include "pawn_gear.hpp"
#include "pawn_generating_scope.hpp"

namespace rwsim::scenario {
namespace {

// GenerateNewPawnInternal: the tries, and the try from which the validators
// are ignored. Its other relaxation, from the 70th try, skips the scenario's
// AllowPlayerStartingPawn check, which the sim has no scenario parts to fail.
constexpr int kMaxTries = 120;
constexpr int kIgnoreValidatorFromTry = 100;

// TryGenerateNewPawnInternal's gender.
Gender generated_gender(Rand& rand, const PawnGenerationRequest& request, const RaceProperties& race) {
  if (request.fixed_gender.has_value()) return *request.fixed_gender;
  if (request.kind->fixed_gender.has_value()) return *request.kind->fixed_gender;
  if (!race.has_genders) return Gender::None;
  if (race.force_gender != Gender::None) return race.force_gender;
  return rand.value() < 0.5f ? Gender::Male : Gender::Female;
}

// TryGenerateNewPawnInternal's checks of violence and skills: the error of
// the first that fails.
std::optional<std::string> violence_or_skill_failure(const World& world, const Pawn& pawn,
                                                     const PawnGenerationRequest& request) {
  const DataPack& pack = world.pack();
  const PawnKindDef& kind = *request.kind;
  const RaceProperties& race = race_props(pawn);
  if (request.must_be_capable_of_violence && !race.always_violent) {
    // Pawn.story exists for a humanlike only (PawnComponentsUtility.CreateInitialComponents).
    const bool story_disables_violence = race.humanlike() && work_tag_is_disabled(pawn, WorkTags::Violent);
    const bool cannot_manipulate = !race.is_mechanoid() && race.tool_user() &&
                                   !health::capable_of(world, pawn, pack.get<PawnCapacityDef>("Manipulation"));
    if (story_disables_violence || cannot_manipulate) return "Generated pawn incapable of violence.";
  }
  for (const SkillRange& range : kind.skills) {
    if (stats::skill_totally_disabled(pack, pawn, *range.skill)) {
      return "Generated pawn incapable of required skill: " + range.skill->def_name;
    }
  }
  if (kind.required_work_tags != WorkTags::None &&
      (combined_disabled_work_tags(pawn) & kind.required_work_tags) != WorkTags::None) {
    return "Generated pawn with disabled requiredWorkTags.";
  }
  if (!has_correct_min_best_skill_level(pack, pawn, kind)) return "Generated pawn with too low best skill level.";
  if (!has_correct_min_total_skill_levels(pack, pawn, kind)) return "Generated pawn with bad skills.";
  return std::nullopt;
}

// One TryGenerateNewPawnInternal: the pawn, or null with the reason in error
// after discarding the pawn (PawnGenerator.DiscardGeneratedPawn destroys it).
Pawn* try_generate_new_pawn(World& world, const PawnGenerationRequest& request, Rand& rand,
                            const GenesInOrder* genes_in_order, bool ignore_validator, std::string& error) {
  const DataPack& pack = world.pack();
  const PawnKindDef& kind = *request.kind;
  Pawn& pawn = *as_pawn(make_thing(world, kind.race));
  const detail::GeneratingScope generating(pawn);
  pawn.kind_def = &kind;
  pawn.faction = request.faction != nullptr ? request.faction->id : kNoFaction;
  const RaceProperties& race = race_props(pawn);
  // PawnComponentsUtility.CreateInitialComponents: a humanlike's
  // Pawn_SkillTracker holds a record of every SkillDef, in database order.
  if (race.humanlike()) {
    for (const SkillDef& skill : pack.defs<SkillDef>()) pawn.skills.push_back(SkillRecord{&skill});
  }
  pawn.gender = generated_gender(rand, request, race);
  pawn.age_biological_ticks = generate_random_age(rand, request, world.tick()).biological_ticks;
  // CreateInitialComponents made the needs tracker (its constructor's
  // AddOrRemoveNeedsAsAppropriate), and Pawn_NeedsTracker.SetInitialLevels
  // follows the age. The sim models the mood need (ai/needs.hpp), which no
  // trait, gene or hediff of the packs adds or removes, so the later calls
  // of AddOrRemoveNeedsAsAppropriate change nothing; the other needs, and the
  // draws of their initial levels, are out of scope.
  add_or_remove_needs_as_appropriate(world, pawn);
  set_initial_need_levels(pawn);
  if (race.humanlike()) {
    const FactionDef* bio_faction = bio_faction_def(rand, world, request);
    const XenotypeDef* xenotype = &get_xenotype_for_generated_pawn(rand, pack, request);
    if (request.faction == nullptr && xenotype == &pack.get<XenotypeDef>("Baseliner") &&
        request.forced_xenotype == nullptr && !request.forced_custom_xenotype.has_value()) {
      xenotype = &adjust_xenotype_for_factionless_pawn(rand, pack, *xenotype);
    }
    give_appropriate_bio(rand, world, pawn, bio_faction, request);
    TraitsAndGenes story(*genes_in_order, pawn);
    generate_traits(rand, world, story, request);
    generate_genes(rand, world, story, *xenotype, request);
    generate_skills(rand, pack, pawn, request);
  }
  generate_royal_title(rand, world, pawn, request);
  generate_initial_hediffs(rand, world, pawn, request);
  if (request.force_dead && !pawn.dead()) health::kill(world, pawn, nullptr);
  // The kind's abilities, after the hair and style (cosmetic).
  for (const AbilityDef* ability : kind.abilities) combat::gain_ability(pawn, *ability);

  const auto discard = [&](std::string reason) -> Pawn* {
    // WorldPawns.PassToWorld with PawnDiscardDecideMode.Discard destroys a
    // pawn that is not destroyed yet.
    if (!pawn.destroyed) destroy(world, pawn);
    error = std::move(reason);
    return nullptr;
  };
  if (!request.allow_dead && !request.force_dead && (pawn.dead() || pawn.destroyed)) {
    return discard("Generated dead pawn.");
  }
  if (!request.allow_downed && !request.force_dead && pawn.downed()) return discard("Generated downed pawn.");
  if (std::optional<std::string> failure = violence_or_skill_failure(world, pawn, request)) {
    return discard(std::move(*failure));
  }
  if (!ignore_validator && request.validator_pre_gear && !request.validator_pre_gear(pawn)) {
    return discard("Generated pawn didn't pass validator check (pre-gear).");
  }
  if (!request.force_no_gear &&
      ((request.allowed_developmental_stages & DevelopmentalStage::Newborn) == DevelopmentalStage::None ||
       race.is_mechanoid())) {
    detail::generate_gear(world, pawn, request, rand);
  }
  if (!ignore_validator && request.validator_post_gear && !request.validator_post_gear(pawn)) {
    return discard("Generated pawn didn't pass validator check (post-gear).");
  }
  // MutantUtility.SetFreshPawnAsMutant. Turning adds the mutant's abilities. A shambler
  // retains its old abilities, but JobGiver_ShamblerFight never uses them.
  if (kind.mutant != nullptr) {
    pawn.mutant = kind.mutant;
    const MutantDef& mutant = *pawn.mutant;
    for (const AbilityDef* ability : mutant.abilities) combat::gain_ability(pawn, *ability);
    for (const HediffDef* def : mutant.removes_hediffs) {
      if (const auto* hediff = health::first_hediff_of_def(pawn, *def)) {
        health::remove_hediff(world, pawn, hediff->load_id);
      }
    }
    health::add_hediff(world, pawn, *mutant.hediff);
    if (!mutant.gives_hediffs.empty()) health::add_starting_hediffs(world, pawn, mutant.gives_hediffs);
  }
  // Faction.Notify_PawnJoined permits mutant humanlikes in an entity faction.
  if (request.faction != nullptr && race.humanlike() && pawn.mutant == nullptr &&
      !request.faction->def->humanlike_faction && !pawn.dead()) {
    throw std::logic_error("Humanlike pawn of " + kind.def_name + " was added to non-humanlike faction " +
                           request.faction->def->def_name);
  }
  apply_misc_damage(rand, world, pawn, kind);
  return &pawn;
}

}  // namespace

PawnGenerationError::PawnGenerationError(const std::string& last_error, const PawnGenerationRequest& request)
    : std::runtime_error("Pawn generation error: " + last_error + " Too many tries (" + std::to_string(kMaxTries) +
                         "), returning null. Generation request: " + request.kind->def_name),
      last_error_(last_error) {}

Pawn& generate_pawn(World& world, const PawnGenerationRequest& request, Rand& rand) {
  validate_request(request);
  const PawnKindDef& kind = *request.kind;
  // Pawn_CreepJoinerTracker exists for a CreepJoinerFormKindDef, and every
  // try fails before drawing without the request's IsCreepJoiner.
  if (kind.class_name == "CreepJoinerFormKindDef" && !request.is_creep_joiner) {
    throw PawnGenerationError(
        "Attempted to generate creepjoiner kindDef (" + kind.def_name + ") when request didn't enable creepjoiners",
        request);
  }
  std::optional<GenesInOrder> genes_in_order;
  if (kind.race->race->humanlike()) genes_in_order.emplace(world.pack());
  std::string error;
  for (int i = 0; i < kMaxTries; ++i) {
    Pawn* pawn = try_generate_new_pawn(world, request, rand, genes_in_order ? &*genes_in_order : nullptr,
                                       i >= kIgnoreValidatorFromTry, error);
    if (pawn == nullptr) continue;
    // GeneratePawn: a pawn with hediffs that may not die is rechecked; the
    // game logs an error and resets the health of one found dead.
    if (!request.allow_dead && !request.force_dead && !pawn->health.hediffs.empty()) {
      health::check_for_state_change(world, *pawn, nullptr);
      if (pawn->dead()) {
        throw std::logic_error("Pawn was generated dead but the pawn generation request specified the pawn must be "
                               "alive: " + kind.def_name);
      }
    }
    return *pawn;
  }
  throw PawnGenerationError(error, request);
}

}  // namespace rwsim::scenario
