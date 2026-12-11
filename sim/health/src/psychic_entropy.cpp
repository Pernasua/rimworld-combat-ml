// RimWorld.Pawn_PsychicEntropyTracker and the psylink helpers of
// RimWorld.PawnUtility.

#include "rwsim/health/psychic_entropy.hpp"

#include <limits>
#include <stdexcept>

#include "health_internal.hpp"
#include "rwsim/core/gen_hash.hpp"
#include "rwsim/core/ticks.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/hediff_defs.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim::health {
namespace {

// float.Epsilon, the smallest positive float.
constexpr float kFloatEpsilon = std::numeric_limits<float>::denorm_min();

// PsyfocusFallPerDay.
float psyfocus_fall_per_day(const Pawn& pawn) {
  if (psylink_level(pawn) == 0) return 0.0f;
  return kFallRatePerPsyfocusBand[psyfocus_band(pawn)];
}

// The Psylink property: GetMainPsylinkSource kept for the tick it was read
// on, so only whether it was a hediff matters.
bool has_psylink_cached(const World& world, const Pawn& pawn) {
  const PsychicEntropyState& state = pawn.health.psychic_entropy;
  if (state.psylink_cached_for_tick != world.tick()) {
    state.psylink_cached = main_psylink_source(world, pawn) != nullptr;
    state.psylink_cached_for_tick = world.tick();
  }
  return state.psylink_cached;
}

}  // namespace

bool has_psychic_entropy_tracker(const Pawn& pawn) { return is_flesh(pawn); }

const HediffRecord* main_psylink_source(const World& world, const Pawn& pawn) {
  return first_hediff_of_def(pawn, detail::HealthDefOf::of(world).psychic_amplifier);
}

void set_psylink_level(World& world, Pawn& pawn, int level) {
  const HediffRecord* source = main_psylink_source(world, pawn);
  if (source == nullptr) throw std::logic_error("set_psylink_level needs a pawn with a psylink");
  const int load_id = source->load_id;
  // Hediff_Level.SetLevelTo.
  if (level == source->level) return;
  const int offset = level - source->level;
  Rand rand = detail::open_rand(world, pawn, rng::kStateChange);
  // Hediff_Psylink.ChangeLevel(offset, sendLetter: true); the letters are
  // presentation.
  if (offset > 0) {
    const float gained = mathf::min(static_cast<float>(offset), source->def->max_severity - static_cast<float>(source->level));
    for (int i = 0; static_cast<float>(i) < gained; ++i) {
      const int ability_level = find_hediff(pawn, load_id)->level + 1 + i;
      detail::try_give_ability_of_level(world, pawn, rand, ability_level);
      if (has_psychic_entropy_tracker(pawn)) notify_gained_psylink(pawn);
    }
  }
  // Hediff_Level.ChangeLevel: the level clamped to the def's severity range
  // (the severity follows on the hediff's next TickInterval).
  HediffRecord& psylink = *find_hediff(pawn, load_id);
  psylink.level = static_cast<int>(mathf::clamp(static_cast<float>(psylink.level + offset), psylink.def->min_severity,
                                                psylink.def->max_severity));
}

void change_psylink_level(World& world, Pawn& pawn, int level_offset) {
  // PawnUtility.ChangePsylinkLevel: a pawn without a psylink gets a new
  // PsychicAmplifier on its brain at level 1 (its PostAdd gives a level 1
  // psycast) and the offset is not applied; otherwise the main source
  // changes level.
  const HediffRecord* source = main_psylink_source(world, pawn);
  if (source == nullptr) {
    add_hediff(world, pawn, detail::hediff_def(world, "PsychicAmplifier"), brain(pawn));
    return;
  }
  set_psylink_level(world, pawn, source->level + level_offset);
}

int psylink_level(const Pawn& pawn) {
  int level = 0;
  for (const HediffRecord& hediff : pawn.health.hediffs) {
    if (hediff.hediff_class == HediffClass::Psylink) level += hediff.level;
  }
  return level;
}

float max_entropy(const World& world, const Pawn& pawn) {
  return detail::pawn_stat(world, pawn, "PsychicEntropyMax");
}

float max_potential_entropy(const World& world, const Pawn& pawn) {
  return mathf::max(detail::pawn_stat(world, pawn, "PsychicEntropyMax"), max_entropy(world, pawn));
}

float recovery_rate(const World& world, const Pawn& pawn) {
  return detail::pawn_stat(world, pawn, "PsychicEntropyRecoveryRate");
}

float entropy_value(const Pawn& pawn) { return pawn.health.psychic_entropy.current_entropy; }

float current_psyfocus(const Pawn& pawn) { return pawn.health.psychic_entropy.current_psyfocus; }

float psychic_sensitivity(const World& world, const Pawn& pawn) {
  const PsychicEntropyState& state = pawn.health.psychic_entropy;
  if (state.psychic_sensitivity_cached_tick != world.tick()) {
    state.psychic_sensitivity_cached = detail::pawn_stat(world, pawn, "PsychicSensitivity");
    state.psychic_sensitivity_cached_tick = world.tick();
  }
  return state.psychic_sensitivity_cached;
}

float entropy_to_relative_value(const World& world, const Pawn& pawn, float value) {
  if (value < kFloatEpsilon) return 0.0f;
  const float max = max_entropy(world, pawn);
  if (value < max) return max > kFloatEpsilon ? value / max : 0.0f;
  const float potential = max_potential_entropy(world, pawn);
  if (!(potential > kFloatEpsilon)) return 0.0f;
  return 1.0f + (value - max) / potential;
}

float entropy_relative_value(const World& world, const Pawn& pawn) {
  return entropy_to_relative_value(world, pawn, pawn.health.psychic_entropy.current_entropy);
}

PsychicEntropySeverity entropy_severity(const World& world, const Pawn& pawn) {
  // The dictionary's keys in insertion order: the last threshold below the
  // relative value, stopping at the first that is not.
  const float relative = entropy_relative_value(world, pawn);
  PsychicEntropySeverity result = PsychicEntropySeverity::Safe;
  for (int i = 0; i < 5; ++i) {
    if (!(kEntropyThresholds[i] < relative)) break;
    result = static_cast<PsychicEntropySeverity>(i);
  }
  return result;
}

int psyfocus_band(const Pawn& pawn) {
  const float psyfocus = pawn.health.psychic_entropy.current_psyfocus;
  if (psyfocus < kPsyfocusBandPercentages[1]) return 0;
  if (psyfocus < kPsyfocusBandPercentages[2]) return 1;
  return 2;
}

int max_ability_level(const Pawn& pawn) { return kMaxAbilityLevelPerPsyfocusBand[psyfocus_band(pawn)]; }

bool needs_psyfocus(const World& world, const Pawn& pawn) {
  return has_psylink_cached(world, pawn) && pawn.spawned;
}

bool would_overflow_entropy(const World& world, const Pawn& pawn, float value) {
  const PsychicEntropyState& state = pawn.health.psychic_entropy;
  if (!state.limit_entropy_amount) return false;
  return state.current_entropy + value * detail::pawn_stat(world, pawn, "PsychicEntropyGain") > max_entropy(world, pawn);
}

bool try_add_entropy(World& world, Pawn& pawn, float value, bool scale, bool over_limit) {
  const float amount = scale ? value * detail::pawn_stat(world, pawn, "PsychicEntropyGain") : value;
  if (would_overflow_entropy(world, pawn, amount) && !over_limit) return false;
  PsychicEntropyState& state = pawn.health.psychic_entropy;
  state.current_entropy = mathf::max(state.current_entropy + amount, 0.0f);
  return true;
}

void offset_psyfocus_directly(Pawn& pawn, float offset) {
  PsychicEntropyState& state = pawn.health.psychic_entropy;
  state.current_psyfocus = mathf::clamp(state.current_psyfocus + offset, 0.0f, 1.0f);
}

void notify_gained_psylink(Pawn& pawn) {
  PsychicEntropyState& state = pawn.health.psychic_entropy;
  state.current_psyfocus = mathf::max(state.current_psyfocus, kPercentageAfterGainingPsylink);
}

void notify_psychic_entropy_pawn_died(Pawn& pawn) {
  PsychicEntropyState& state = pawn.health.psychic_entropy;
  state.current_entropy = 0.0f;
  state.current_psyfocus = 0.0f;
}

void psychic_entropy_tick_interval(World& world, Pawn& pawn, int delta) {
  PsychicEntropyState& state = pawn.health.psychic_entropy;
  if (state.current_entropy > kFloatEpsilon) {
    state.current_entropy = mathf::max(
        state.current_entropy - ticks::ticks_to_seconds(1) * recovery_rate(world, pawn) * static_cast<float>(delta),
        0.0f);
  }
  if (state.current_entropy > kFloatEpsilon) {
    const HediffDef& heat = detail::HealthDefOf::of(world).psychic_entropy;
    if (!has_hediff(pawn, heat)) add_hediff(world, pawn, heat);
  }
  if (needs_psyfocus(world, pawn) && gen::is_hash_interval_tick(world.tick(), pawn.id, kPsyfocusUpdateInterval, delta)) {
    // IsCurrentlyMeditating: no pawn meditates in a fight.
    PsychicEntropyState& now = pawn.health.psychic_entropy;
    now.current_psyfocus = mathf::clamp(now.current_psyfocus - psyfocus_fall_per_day(pawn) / 400.0f, 0.0f, 1.0f);
  }
}

}  // namespace rwsim::health
