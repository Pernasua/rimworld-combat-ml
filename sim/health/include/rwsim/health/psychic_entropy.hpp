#pragma once

// RimWorld.Pawn_PsychicEntropyTracker over HealthState::psychic_entropy:
// psyfocus, neural heat (entropy) and its limit, recovery and gain stats,
// psychic sensitivity, and the psylink the psycasts read
// (PawnUtility.GetMainPsylinkSource and GetPsylinkLevel). The game makes the
// tracker for flesh pawns only (PawnComponentsUtility); the sim's state is on
// every pawn and these rules run for flesh pawns (has_psychic_entropy_tracker).
// Over the limit, the PsychicEntropy hediff's stages give psychic breakdown
// and psychic shock (HediffGiver_AddSeverity, HediffGiver_Refresh).

#include "rwsim/health/health_state.hpp"

namespace rwsim {

class World;
struct Pawn;

namespace health {

// Pawn_PsychicEntropyTracker.EntropyThresholds, by PsychicEntropySeverity.
inline constexpr float kEntropyThresholds[] = {0.0f, 1.0f, 1.33f, 1.66f, 2.0f};
// Pawn_PsychicEntropyTracker.PsyfocusBandPercentages, FallRatePerPsyfocusBand
// and MaxAbilityLevelPerPsyfocusBand.
inline constexpr float kPsyfocusBandPercentages[] = {0.0f, 0.25f, 0.5f, 1.0f};
inline constexpr float kFallRatePerPsyfocusBand[] = {0.035f, 0.055f, 0.075f};
inline constexpr int kMaxAbilityLevelPerPsyfocusBand[] = {2, 4, 6};
// Pawn_PsychicEntropyTracker.PercentageAfterGainingPsylink,
// PsyfocusUpdateInterval and PsyfocusCostTolerance.
inline constexpr float kPercentageAfterGainingPsylink = 0.75f;
inline constexpr int kPsyfocusUpdateInterval = 150;
inline constexpr float kPsyfocusCostTolerance = 0.0005f;

// Pawn.psychicEntropy != null: a flesh pawn (Royalty is active).
bool has_psychic_entropy_tracker(const Pawn& pawn);
// PawnUtility.GetMainPsylinkSource: the first PsychicAmplifier hediff, or null.
const HediffRecord* main_psylink_source(const World& world, const Pawn& pawn);
// PawnUtility.GetPsylinkLevel: the levels of every Hediff_Psylink summed.
int psylink_level(const Pawn& pawn);
// Hediff_Level.SetLevelTo on the main psylink source, through
// Hediff_Psylink.ChangeLevel: each level gained (up to the def's
// maxSeverity) gives a random psycast of that level when the pawn has none
// (TryGiveAbilityOfLevel, on the kStateChange stream) and raises the
// psyfocus (Notify_GainedPsylink); then the level, clamped to the def's
// severity range. PawnGenerator gives a titled pawn its psylink this way:
// AddHediff at level 1, then SetLevelTo(the title's maxPsylinkLevel), so a
// psycaster of level L holds one random psycast of each level up to L.
// Throws std::logic_error for a pawn without a psylink.
void set_psylink_level(World& world, Pawn& pawn, int level);
// PawnUtility.ChangePsylinkLevel: a pawn without a psylink gets a
// PsychicAmplifier on its brain at level 1 (the offset is not applied, as
// in the game); otherwise set_psylink_level by the offset.
void change_psylink_level(World& world, Pawn& pawn, int level_offset);

// Pawn_PsychicEntropyTracker.MaxEntropy (the PsychicEntropyMax stat),
// MaxPotentialEntropy, RecoveryRate (PsychicEntropyRecoveryRate),
// EntropyValue and CurrentPsyfocus.
float max_entropy(const World& world, const Pawn& pawn);
float max_potential_entropy(const World& world, const Pawn& pawn);
float recovery_rate(const World& world, const Pawn& pawn);
float entropy_value(const Pawn& pawn);
float current_psyfocus(const Pawn& pawn);
// Pawn_PsychicEntropyTracker.PsychicSensitivity: the PsychicSensitivity stat,
// kept for the tick it was read on.
float psychic_sensitivity(const World& world, const Pawn& pawn);
// Pawn_PsychicEntropyTracker.EntropyToRelativeValue, EntropyRelativeValue
// and Severity.
float entropy_to_relative_value(const World& world, const Pawn& pawn, float value);
float entropy_relative_value(const World& world, const Pawn& pawn);
PsychicEntropySeverity entropy_severity(const World& world, const Pawn& pawn);
// Pawn_PsychicEntropyTracker.PsyfocusBand and MaxAbilityLevel.
int psyfocus_band(const Pawn& pawn);
int max_ability_level(const Pawn& pawn);
// Pawn_PsychicEntropyTracker.NeedsPsyfocus: a psylink, not suspended (a pawn
// is never suspended in the sim) and spawned (no caravans).
bool needs_psyfocus(const World& world, const Pawn& pawn);

// Pawn_PsychicEntropyTracker.WouldOverflowEntropy: with limitEntropyAmount,
// whether entropy + value * PsychicEntropyGain exceeds MaxEntropy.
bool would_overflow_entropy(const World& world, const Pawn& pawn, float value);
// Pawn_PsychicEntropyTracker.TryAddEntropy: value scaled by
// PsychicEntropyGain (when scale), refused when WouldOverflowEntropy of the
// scaled value (which scales it again, as the game does) unless over_limit.
// No modelled hediff reacts to Hediff.Notify_EntropyGained; the threshold
// sounds and the message are presentation.
bool try_add_entropy(World& world, Pawn& pawn, float value, bool scale = true, bool over_limit = false);
// Pawn_PsychicEntropyTracker.OffsetPsyfocusDirectly: clamped to 0..1.
void offset_psyfocus_directly(Pawn& pawn, float offset);
// Pawn_PsychicEntropyTracker.Notify_GainedPsylink: psyfocus at least 0.75.
void notify_gained_psylink(Pawn& pawn);
// Pawn_PsychicEntropyTracker.Notify_PawnDied: entropy and psyfocus to 0.
void notify_psychic_entropy_pawn_died(Pawn& pawn);
// Pawn_PsychicEntropyTracker.PsychicEntropyTrackerTickInterval, from
// Pawn.TickInterval for a flesh pawn: the entropy falls by RecoveryRate per
// second of delta; a pawn with entropy gets the PsychicEntropy hediff; every
// 150 hash ticks a pawn that needs psyfocus loses its band's fall rate / 400
// (no pawn meditates in a fight). The heat pulse motes are drawing, and the
// meditation tutor is a lesson.
void psychic_entropy_tick_interval(World& world, Pawn& pawn, int delta);

}  // namespace health
}  // namespace rwsim
