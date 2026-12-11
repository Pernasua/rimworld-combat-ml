#pragma once

// Combat Extended's shooting verb (CombatExtended.Verb_LaunchProjectileCE,
// Verb_ShootCE and the one-use Verb_ShootCEOneUse and
// Verb_ShootCEOneUseStatic, Verb_LaunchProjectileStaticCE) under the Combat
// Extended ruleset. The cast lifecycle of combat.hpp runs these verbs; at
// each of Verse.Verb's virtual members CE overrides (Available,
// CanHitTargetFrom, TryFindShootLineFromTo through
// Harmony_Verb_LaunchProjectileCE, WarmupTime, EffectiveRange, ShotsPerBurst,
// WarmupComplete, TryCastShot, Reset, VerbTickCE) it dispatches here. A shot
// is aimed through a ShiftVecReport: the aim point drifts by the shooter's
// range estimate, its sight of the target (light, weather, smoke), the lead on
// a moving target, the weapon's sway (by the tick), the burst's recoil and the
// round's spread; each pellet then flies as a ProjectileCE (ce_projectile.hpp)
// with the angle and rotation of the arc to the aim point at the height the
// shooter aims at. The weapon's CompFireModes picks the burst and the aim
// mode: an aimed shot (AimedShot) spends a second warmup that steadies the
// sway.

#include <vector>

#include "rwsim/combat/ce_collision.hpp"
#include "rwsim/combat/ce_fire_modes.hpp"
#include "rwsim/combat/combat_state.hpp"
#include "rwsim/core/types.hpp"
#include "rwsim/core/unity_bounds.hpp"
#include "rwsim/world/target.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim::combat::ce {

// CombatExtended.ShiftVecReport: what moves a shot off its target, made by
// Verb_LaunchProjectileCE.ShiftVecReportFor for one burst shot. Distances are
// in cells, angles in degrees.
struct ShiftVecReport {
  LocalTarget target;
  float aiming_accuracy = 1.0f;
  float sights_efficiency = 1.0f;
  float circular_miss_radius = 0.0f;
  float indirect_fire_shift = 0.0f;
  float lighting_shift = 0.0f;
  float weather_shift = 0.0f;
  Vector2 shot_source;
  float shot_speed = 0.0f;
  float shot_dist = 0.0f;
  float shot_height = 0.0f;
  float target_height = 0.0f;
  float shot_angle = 0.0f;
  float max_range = 0.0f;
  bool is_aiming = false;
  float sway_degrees = 0.0f;
  float spread_degrees = 0.0f;
  Thing* cover = nullptr;
  float smoke_density = 0.0f;
  bool blind_firing = false;
  bool roofed = false;

  // ShiftVecReport.accuracyFactor: (1.5 - aimingAccuracy) / sightsEfficiency.
  float accuracy_factor() const;
  // ShiftVecReport.environmentShift: (darkness (1 when blind) * 7 + weather *
  // 1.5) * CE_Utility.LightingRangeMultiplier(shotDist) + smokeDensity.
  float environment_shift() const;
  // ShiftVecReport.visibilityShift: environmentShift * shotDist / 50 /
  // sightsEfficiency (at least 0.02) * (2 - aimingAccuracy).
  float visibility_shift() const;
  // ShiftVecReport.distShift: the range estimate's error.
  float dist_shift() const;
};

// CE_Utility.LightingRangeMultiplier: the lighting penalty's curve over range
// (5: 0.05, 10: 0.15, 22: 0.475, 35: 1, 60: 1.2, 90: 2).
float lighting_range_multiplier(float range);

// The members of a CE verb of a caster (a pawn, or a turret for its gun's
// verb), for observers and tests. Each throws std::logic_error for a ref that
// does not resolve or a verb that is not a CE launch verb. The ShiftVecReport
// holds the report's inputs; its draws (GetRandDist, GetRandCircularVec,
// GetRandLeadVec, GetRandSpreadVec) happen in the cast.
//
// Verb_LaunchProjectileCE.ShiftVecReportFor(target, targetCell).
ShiftVecReport shift_vec_report_for(const World& world, const Thing& caster, VerbRef verb, LocalTarget target,
                                    Cell target_cell);
// Verb_LaunchProjectileCE.ShootingAccuracy (the shooter's ShootingAccuracyPawn
// or ShootingAccuracyTurret, at most 4.5), AimingAccuracy (at most 1.5) and
// SightsEfficiency (the weapon's, 1 without one).
float shooting_accuracy(const World& world, const Thing& caster, VerbRef verb);
float aiming_accuracy(const World& world, const Thing& caster, VerbRef verb);
float sights_efficiency(const World& world, const Thing& caster, VerbRef verb);
// Verb_ShootCE.SwayAmplitude: (4.5 - ShootingAccuracy) * the weapon's
// SwayFactor, times (1 - AimingAccuracy) / max(1, SightsEfficiency) while it
// aims (ShouldAim) or 1.5 while suppressed.
float sway_amplitude(const World& world, const Thing& caster, VerbRef verb);
// Verb_LaunchProjectileCE.RecoilAmount.
float recoil_amount(const World& world, const Thing& caster, VerbRef verb);
// Verb_LaunchProjectileCE.ShotHeight (Verb_ShootCE's: 4 for an instant
// projectile that flies overhead): the caster's CollisionVertical shotHeight.
float shot_height(const World& world, const Thing& caster, VerbRef verb);
// Verb_ShootCE.ShotsPerBurst for the weapon's current fire mode.
int shots_per_burst(const World& world, const Thing& caster, VerbRef verb);

// Verb_LaunchProjectileCE.GetHighestCoverAndSmokeForTarget: along the near
// half of GenSight.PointsOnLineOfSight from the target to the caster (all of
// it for an instant projectile), not beside the caster, the blind smoke (0.7
// a cell), whether any cell is roofed, and the tallest partial cover (the
// cell's first pawn, else its cover; no plant, no explosive trap, not the
// target).
struct CoverAndSmoke {
  Thing* cover = nullptr;
  float smoke_density = 0.0f;
  bool roofed = false;
};
CoverAndSmoke highest_cover_and_smoke_for_target(const World& world, const Thing& caster, VerbRef verb,
                                                 LocalTarget target);

// GenSightCE.PointsOnLineOfSight(Vector3, Vector3): the cells a shot line
// between two points crosses, both ends' cells included, and at a corner the
// two cells beside it.
std::vector<Cell> points_on_line_of_sight_ce(Vector3 start, Vector3 end);

// ---- What CE expects of a shot (observers' reads) --------------------------
//
// Combat Extended's own expectations of a shot in an aim mode, read without
// changing the world or drawing a number: Verb_ShootCE's per-mode members
// (ShouldAimFor, SwayAmplitudeFor, which CE's fire selection reads), the aim
// a shot spends and the warmup a repeated cast keeps (WarmupComplete,
// RecalculateWarmupTicks), and the share of a burst expected to hit, from the
// error laws CE draws its shots from.

// Verb_ShootCE.ShouldAimFor: a hunting shooter aims, a suppressed or moving
// one does not, else a shot in AimedShot does. False for a verb that is not
// Verb_ShootCE (Verb_LaunchProjectileCE never aims).
bool should_aim_for(const World& world, const Thing& caster, VerbRef verb, AimMode mode);
// Verb_ShootCE.SwayAmplitudeFor: the sway of a shot in the aim mode, as
// sway_amplitude gives it for the gun's own mode.
float sway_amplitude_for(const World& world, const Thing& caster, VerbRef verb, AimMode mode);
// The ticks Verb_ShootCE.WarmupComplete aims before an aimed shot at a target
// the distance away: (int)Lerp(AimTicksMin 30, AimTicksMax 240, distance /
// 100).
int aim_ticks(float distance);
// The share of its warmup (and of an aimed shot's aim) a repeated cast in the
// aim mode keeps at the same still target (Verb_ShootCE.RecalculateWarmupTicks
// with Settings.fasterRepeatShots, on by default): the larger of the mode's
// least share (SuppressFire 0.1, else 0.25, the cast starting before any aim)
// and the last burst's recoil over 45 degrees, taken at its expectation (each
// shot adds its next recoil magnitude, (5 - ShootingAccuracy) ^ (min(10,
// shots fired + 1) / 6.25), times the vertical recoil draw's mean
// RecoilAmount / 3: GetRecoilVec); 1 once that reaches 1, for a gun with
// CompAmmoUser but no magazine and for a verb that is not Verb_ShootCE.
float repeat_warmup_share(const World& world, const Thing& caster, VerbRef verb, AimMode mode);

// The share of a burst's shots expected to hit the target thing standing on
// target_cell, fired from root in the aim mode, from CE's own error laws
// without a draw (CE's tooltip estimate, ShiftVecReport.HitChance through
// CE_Math.CalculateHitPercent, takes the box's footprint diagonal for its width
// and a normal for the sway's sine, and overstates snapshots two to five
// times): Verb_LaunchProjectileCE.ShiftVecReportFor from the root (its light,
// weather, smoke and cover on the line to target_cell; the cells beside the
// root skipped, the caster itself no cover) with SwayAmplitudeFor(mode).
// Sideways, the sway's sine (GetSwayVec: an arcsine law of amplitude
// SwayAmplitude degrees) under the spread (a uniform disk of spreadDegrees:
// half its radius each way), the aim point's circle (GetRandCircularVec: radius
// over sqrt 6) and a moving target's lead error across the line, these taken as
// normal; inside the box's width across the line (CE_Utility.GetBoundsFor's
// footprint seen along the bearing). Up, the quarter-amplitude sine, the spread
// and the rise the arc's slope makes of the range error (GetRandDist's
// +-distShift, the circle and the lead along the line), from the aim height
// (GetTargetHeight in the mode: suppressive fire aims above cover that hides
// the target and picks no body part) within the target's span above the cover.
// Each shot after the first adds its recoil (GetRecoilVec: rotation uniform
// over +-RecoilAmount / 2, angle over [-RecoilAmount / 3, RecoilAmount],
// degrees, times (5 - ShootingAccuracy) ^ (min(10, shots fired) / 6.25)) at its
// mean and variance; the mean over ShotsPerBurst of the gun's fire mode. The
// box and CollisionVertical are the target's (where it stands now, or where an
// observer places it).
float burst_hit_chance(const World& world, const Thing& caster, VerbRef verb, AimMode mode, Cell root,
                       const Thing& target, Cell target_cell, const Bounds& target_bounds,
                       const CollisionVertical& target_vertical);
// The same at the distance against a standing humanlike (BoundsInjector.
// ForPawn: 0.5 wide, 1 tall) square to the line in the open, aimed at the
// middle of GetTargetHeight's bottom-to-middle band (0.65), without darkness,
// weather, smoke, cover, lead or a range error: the shooter's own accuracy
// with the weapon in the mode.
float mechanical_hit_chance(const World& world, const Thing& caster, VerbRef verb, AimMode mode, float distance);

}  // namespace rwsim::combat::ce
