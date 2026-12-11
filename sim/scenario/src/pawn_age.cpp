#include "rwsim/scenario/pawn_age.hpp"

#include <algorithm>
#include <cstdint>
#include <stdexcept>

#include "rwsim/core/ranges.hpp"
#include "rwsim/core/rng.hpp"
#include "rwsim/core/simple_curve.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/pawn_kind_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/scenario/pawn_request.hpp"

namespace rwsim::scenario {

namespace {

constexpr float kTicksPerYear = 3600000.0f;
constexpr std::int64_t kTicksPerYearLong = 3600000;

// PawnGenerator.DefaultAgeGenerationCurve: the age as a fraction of the
// race's life expectancy.
const SimpleCurve& default_age_generation_curve() {
  static const SimpleCurve curve({{0.05f, 0.0f},
                                  {0.1f, 100.0f},
                                  {0.675f, 100.0f},
                                  {0.75f, 30.0f},
                                  {0.875f, 18.0f},
                                  {1.0f, 10.0f},
                                  {1.125f, 3.0f},
                                  {1.25f, 0.0f}});
  return curve;
}

// Pawn_AgeTracker.NewPawnAgeReversalDemandInDays.
constexpr IntRange kNewPawnAgeReversalDemandInDays{20, 40};

bool age_allowed(const PawnGenerationRequest& request, const RaceProperties& race, float years) {
  const PawnKindDef& kind = *request.kind;
  if (years > static_cast<float>(kind.max_generation_age)) return false;
  if (years < static_cast<float>(kind.min_generation_age)) return false;
  if ((request.allowed_developmental_stages & developmental_stage_for_age(race, years)) == DevelopmentalStage::None) {
    return false;
  }
  if (request.exclude_biological_age_range.has_value() && request.exclude_biological_age_range->includes(years)) {
    return false;
  }
  if (request.biological_age_range.has_value() && !request.biological_age_range->includes(years)) return false;
  return true;
}

}  // namespace

DevelopmentalStage developmental_stage_for_age(const RaceProperties& race, float years) {
  if (race.life_stage_ages.empty()) throw std::logic_error("developmental_stage_for_age: race has no life stages");
  std::size_t index = 0;
  for (std::size_t i = 1; i < race.life_stage_ages.size() && race.life_stage_ages[i].min_age < years; ++i) ++index;
  return race.life_stage_ages[index].def->developmental_stage;
}

float max_baby_age(const RaceProperties& race) {
  for (const LifeStageAge& stage : race.life_stage_ages) {
    if ((stage.def->developmental_stage & DevelopmentalStage::Baby) == DevelopmentalStage::None) return stage.min_age;
  }
  return 0.0f;
}

GeneratedAge generate_random_age(Rand& rand, const PawnGenerationRequest& request, int ticks_game) {
  const PawnKindDef& kind = *request.kind;
  const RaceProperties& race = *kind.race->race;
  const bool newborn = (request.allowed_developmental_stages & DevelopmentalStage::Newborn) != DevelopmentalStage::None;
  GeneratedAge age;
  if (newborn) {
    age.biological_ticks = 0;
  } else if (request.fixed_biological_age.has_value()) {
    age.biological_ticks = static_cast<std::int64_t>(*request.fixed_biological_age * kTicksPerYear);
  } else {
    float years = 0.0f;
    int tries = 0;
    do {
      if (request.allowed_developmental_stages == DevelopmentalStage::Baby) {
        years = rand.range(0.0f, max_baby_age(race));
      } else if (!race.age_generation_curve.empty()) {
        years = rand.by_curve(race.age_generation_curve);
      } else if (race.is_mechanoid()) {
        years = rand.range(0.0f, 2500.0f);
      } else {
        years = rand.by_curve(default_age_generation_curve()) * race.life_expectancy;
      }
      if (++tries > 300) break;
    } while (!age_allowed(request, race, years));
    age.biological_ticks = static_cast<std::int64_t>(years * kTicksPerYear);
  }

  if (newborn) {
    age.chronological_ticks = 0;
  } else if (request.fixed_chronological_age.has_value()) {
    age.chronological_ticks = static_cast<std::int64_t>(*request.fixed_chronological_age * kTicksPerYear);
  } else if (kind.chronological_age_range.has_value()) {
    age.chronological_ticks =
        static_cast<std::int64_t>(kind.chronological_age_range->random_in_range(rand) * kTicksPerYear);
  } else {
    int sleep_years = 0;
    if (request.certainly_been_in_cryptosleep || rand.value() < kind.backstory_cryptosleep_commonality) {
      const float value = rand.value();
      if (value < 0.7f) {
        sleep_years = rand.range(0, 100);
      } else if (value < 0.95f) {
        sleep_years = rand.range(100, 1000);
      } else {
        // GenDate.Year(GenTicks.TicksAbs, 0) minus 2026 minus the biological years.
        const int year = 5500 + mathf::floor_to_int(static_cast<float>(ticks_game) / kTicksPerYear);
        const int biological_years = static_cast<int>(age.biological_ticks / kTicksPerYearLong);
        sleep_years = rand.range(1000, year - 2026 - biological_years);
      }
    }
    // Pawn_AgeTracker.BirthAbsTicks: TicksAbs less the biological age and the
    // sleep, so the chronological age is their sum.
    age.chronological_ticks = age.biological_ticks + static_cast<std::int64_t>(sleep_years) * kTicksPerYearLong;
  }
  age.chronological_ticks = std::max(age.chronological_ticks, age.biological_ticks);
  // Pawn_AgeTracker.ResetAgeReversalDemand(Initial).
  static_cast<void>(kNewPawnAgeReversalDemandInDays.random_in_range(rand));
  return age;
}

}  // namespace rwsim::scenario
