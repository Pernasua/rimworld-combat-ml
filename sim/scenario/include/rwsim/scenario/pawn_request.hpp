#pragma once

// Verse.PawnGenerationRequest: the properties the ported pawn generator reads,
// with the constructor's defaults. World pawns, redressing, relations, names,
// ideoligions and pregnancy are outside a combat scenario. Mutants come from
// the pawn kind. Explicit creepjoiner requests bypass random selection.

#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

#include "rwsim/core/ranges.hpp"
#include "rwsim/data/common_enums.hpp"
#include "rwsim/data/def_fwd.hpp"

namespace rwsim {

struct Faction;
struct Pawn;

namespace scenario {

// RimWorld.PawnGenerationContext.
enum class PawnGenerationContext : std::uint8_t { All, PlayerStarter, NonPlayer };

// RimWorld.CustomXenotype as GenerateGenes reads it: the genes, xenogenes
// unless inheritable.
struct CustomXenotype {
  std::vector<const GeneDef*> genes;
  bool inheritable = false;
};

struct PawnGenerationRequest {
  const PawnKindDef* kind = nullptr;
  const Faction* faction = nullptr;
  PawnGenerationContext context = PawnGenerationContext::NonPlayer;
  bool is_creep_joiner = false;
  bool allow_dead = false;
  bool allow_downed = false;
  bool must_be_capable_of_violence = false;
  // PawnApparelGenerator.GenerateStartingApparelFor's free warm layer.
  bool force_add_free_warm_layer_if_needed = false;
  bool allow_gay = true;
  // PawnInventoryGenerator.GiveRandomFood, which is out of scope, reads it.
  bool allow_food = true;
  // The addiction steps, which are deferred, read it.
  bool allow_addictions = true;
  bool certainly_been_in_cryptosleep = false;
  float biocode_weapon_chance = 0.0f;
  float biocode_apparel_chance = 0.0f;
  bool dont_give_weapon = false;
  bool only_use_forced_backstories = false;
  std::function<bool(const Pawn&)> validator_pre_gear;
  std::function<bool(const Pawn&)> validator_post_gear;
  std::optional<float> fixed_biological_age;
  std::optional<float> fixed_chronological_age;
  std::optional<Gender> fixed_gender;
  bool force_no_backstory = false;
  bool force_dead = false;
  std::vector<const TraitDef*> forced_traits;
  std::vector<const TraitDef*> prohibited_traits;
  std::vector<const GeneDef*> forced_xenogenes;
  std::vector<const GeneDef*> forced_endogenes;
  const XenotypeDef* forced_xenotype = nullptr;
  std::vector<const XenotypeDef*> allowed_xenotypes;
  float force_baseliner_chance = 0.0f;
  std::optional<CustomXenotype> forced_custom_xenotype;
  DevelopmentalStage allowed_developmental_stages = DevelopmentalStage::Adult;
  std::optional<FloatRange> exclude_biological_age_range;
  std::optional<FloatRange> biological_age_range;
  int minimum_age_traits = 0;
  int maximum_age_traits = -1;
  bool force_no_gear = false;
  // The royal title the pawn is given instead of its kind's, and whether it
  // is given none (pawn_royalty.hpp).
  const RoyalTitleDef* fixed_title = nullptr;
  bool forbid_any_title = false;
};

// PawnGenerationRequest.ValidateAndFix. The game logs each inconsistency it
// finds as an error and rewrites the request; here a request the game would
// rewrite is a caller defect and throws std::invalid_argument: context All, a
// newborn together with other stages, a fixed biological age with an age range
// or an excluded range, both ranges, and a disallowed downed pawn whose stages
// include an alwaysDowned life stage of the race (AlwaysDownedLifeStages, which
// counts Baby when Newborn is allowed). The ideoligion checks have nothing to
// check.
void validate_request(const PawnGenerationRequest& request);

}  // namespace scenario
}  // namespace rwsim
