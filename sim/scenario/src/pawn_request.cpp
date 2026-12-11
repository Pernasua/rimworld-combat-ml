#include "rwsim/scenario/pawn_request.hpp"

#include <stdexcept>
#include <string>

#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/pawn_kind_defs.hpp"
#include "rwsim/data/thing_defs.hpp"

namespace rwsim::scenario {

namespace {

[[noreturn]] void reject(const PawnGenerationRequest& request, const std::string& what) {
  throw std::invalid_argument("pawn request for " + request.kind->def_name + ": " + what);
}

// PawnGenerationRequest.AlwaysDownedLifeStages.
bool has_always_downed_life_stage(const PawnGenerationRequest& request) {
  DevelopmentalStage stages = request.allowed_developmental_stages;
  if ((stages & DevelopmentalStage::Newborn) != DevelopmentalStage::None) stages |= DevelopmentalStage::Baby;
  for (const LifeStageAge& stage : request.kind->race->race->life_stage_ages) {
    if (stage.def->always_downed && (stages & stage.def->developmental_stage) != DevelopmentalStage::None) return true;
  }
  return false;
}

}  // namespace

void validate_request(const PawnGenerationRequest& request) {
  if (request.kind == nullptr) throw std::invalid_argument("pawn request has no kind");
  if (request.kind->race == nullptr || !request.kind->race->race.has_value()) {
    reject(request, "the kind's race is not a pawn race");
  }
  if (request.context == PawnGenerationContext::All) reject(request, "context All");
  if (!request.allow_downed && has_always_downed_life_stage(request)) {
    reject(request, "an allowed developmental stage is always downed but downed pawns are not allowed");
  }
  const DevelopmentalStage stages = request.allowed_developmental_stages;
  if ((stages & DevelopmentalStage::Newborn) != DevelopmentalStage::None && stages != DevelopmentalStage::Newborn) {
    reject(request, "a newborn together with other developmental stages");
  }
  if (request.fixed_biological_age.has_value() &&
      (request.exclude_biological_age_range.has_value() || request.biological_age_range.has_value())) {
    reject(request, "a fixed biological age together with an age range");
  }
  if (request.biological_age_range.has_value() && request.exclude_biological_age_range.has_value()) {
    reject(request, "both an age range and an excluded age range");
  }
}

}  // namespace rwsim::scenario
