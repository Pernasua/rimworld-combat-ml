#pragma once

// Combat Extended's suppression (CE 1.6.7.4.0) under its ruleset:
// CombatExtended.CompSuppressable on a pawn whose def has the comp (CE's
// Human), with its state in CePawnState::suppressable
// (combat/combat_state.hpp): the suppression a pawn takes and sheds, the
// threshold it is suppressed above and hunkers at ten times, crouch walking
// and the long hunker's mental break; the suppression a ProjectileCE spreads
// (ProjectileCE.RayCastSuppression along each tick of its flight,
// ApplySuppression on each pawn, which CE's explosions call too); the
// projectile shield zones that keep a pawn inside them from being suppressed
// from outside (SuppressionUtility.InterceptorZonesFor); and the
// DangerTracker CE's bullets and blasts mark. The reactions (running for
// cover, hunkering down, the mental break) are jobs and mental states, ai's:
// combat asks for them through the WorldListener (suppression_reaction,
// suppression_mental_break). Every function here belongs to the Combat
// Extended ruleset.

#include <vector>

#include "rwsim/core/types.hpp"
#include "rwsim/data/def_fwd.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim {
class DataPack;
}

namespace rwsim::combat::ce {

// ProjectileCE.SuppressionRadius: the reach of a bullet's suppression from
// its flight, added to a blast's radius for an explosion's.
inline constexpr int kSuppressionRadius = 3;
// CompSuppressable's constants: maxSuppression, SuppressionMultiplier,
// TicksForDecayStart, SuppressionDecayRate, hunkeringMinDuration,
// MinTicksUntilMentalBreak, ChanceBreakPerTick and HelpRequestCooldown.
inline constexpr float kMaxSuppression = 1050.0f;
inline constexpr float kSuppressionMultiplier = 2.0f;
inline constexpr int kTicksForDecayStart = 30;
inline constexpr float kSuppressionDecayRate = 4.0f;
inline constexpr int kHunkeringMinDuration = 240;
inline constexpr int kMinTicksUntilMentalBreak = 600;
inline constexpr float kChanceBreakPerTick = 0.001f;
inline constexpr int kHelpRequestCooldown = 2400;
// DangerTracker.DANGER_TICKS_MAX.
inline constexpr int kDangerTicksMax = 300;

// The defs the suppression rules name: CE_JobDefOf.RunForCover and
// HunkerDown, JobDefOf.ManTurret, CE_StatDefOf.Suppressability and
// AverageSharpArmor, TraitDefOf.Bloodlust and CE_TraitDefOf.Bravery, and
// the breaks SuppressionUtility.GetPossibleBreaks offers
// (MentalStateDefOf.Wander_OwnRoom and PanicFlee, CE_MentalStateDefOf.ShellShock
// and CombatFrenzy). Resolved once per pack; only the Combat Extended pack
// set has them (DataPack::get names a missing one).
struct SuppressionDefOf {
  explicit SuppressionDefOf(const DataPack& pack);
  static const SuppressionDefOf& of(const DataPack& pack);

  const JobDef& run_for_cover;
  const JobDef& hunker_down;
  const JobDef& man_turret;
  const StatDef& suppressability;
  const StatDef& average_sharp_armor;
  const TraitDef& bloodlust;
  const TraitDef& bravery;
  const MentalStateDef& wander_own_room;
  const MentalStateDef& panic_flee;
  const MentalStateDef& shell_shock;
  const MentalStateDef& combat_frenzy;
};

// Whether the pawn has CompSuppressable (its def's comps).
bool suppressable(const Pawn& pawn);
// The comp's state; throws std::logic_error for a pawn without the comp.
CompSuppressableState& suppressable_state(Pawn& pawn);
const CompSuppressableState& suppressable_state(const Pawn& pawn);

// CompSuppressable.SuppressionThreshold: the square root of how far the
// pawn's mood (CurrentMoodCached: Need_Mood.CurLevel, ai's mood need, 0.5
// for a pawn without one) stands above its major break threshold
// (MentalBreaker's MentalBreakThreshold * 4 / 7), each read at most once per
// 30 ticks, times maxSuppression / 8.
float suppression_threshold(const World& world, Pawn& pawn);
// CompSuppressable.CanReactToSuppression: not downed, in no mental state, and
// not in a busy stance whose verb is a melee attack.
bool can_react_to_suppression(const World& world, const Pawn& pawn);
// CompSuppressable.IsHunkering: suppressed, and either above ten times the
// threshold or in the first hunkeringMinDuration ticks of a hunker. A pawn
// found hunkering while not suppressed CE repairs, zeroing its suppression
// and hunker and clearing a current HunkerDown job in place (Job.Clear,
// through WorldListener::ce_clear_current_job), and answers false.
bool is_hunkering(const World& world, Pawn& pawn);
// CompSuppressable.IsCrouchWalking: isCrouchWalking while the pawn can react.
bool is_crouch_walking(const World& world, const Pawn& pawn);
// What suppression_threshold and is_hunkering return now, read without
// refreshing the comp's cache of the break threshold (an observer's read: the
// cached value while it is fresh, else the value the refresh would store) and
// without is_hunkering's repair of a pawn hunkering while not suppressed,
// whose answer is false.
float observed_suppression_threshold(const World& world, const Pawn& pawn);
bool observed_hunkering(const World& world, const Pawn& pawn);
// CompSuppressable.IgnoreSuppresion: no compatibility callback is registered,
// so a pawn inside a projectile shield zone (InterceptorZonesFor) that does
// not hold the origin.
bool ignore_suppression(const World& world, const Pawn& pawn, Cell origin);
// CompSuppressable.AddSuppression: a pawn that cannot react loses all its
// suppression; else the amount times its Suppressability stat and
// SuppressionMultiplier joins its suppression (capped at maxSuppression) and
// its origin's, restarting the decay timer. Above the threshold the pawn is
// suppressed: unless it runs for cover, ai starts its reaction job
// (WorldListener::suppression_reaction) or the pawn crouch-walks; then the
// suppressed taunt's chance is drawn (the taunt is a mote).
void add_suppression(World& world, Pawn& pawn, float amount, Cell origin);
// CompSuppressable.CompTickInterval (ThingWithComps.TickInterval's comp
// pass): the hunker counter and its mental break chance after
// MinTicksUntilMentalBreak (GetPossibleBreaks, through
// WorldListener::suppression_mental_break), the decay of SuppressionDecayRate
// a tick once the timer ran out, and the help request of a suppressed pawn
// not of the player's faction every 120 hash ticks
// (SuppressionUtility.TryRequestHelp). The suppression motes are drawing.
void suppressable_tick_interval(World& world, Pawn& pawn, int delta);

// ProjectileCE.ApplySuppression: nothing for a projectile without
// suppressionFactor (or airborneSuppressionFactor while it flies), a pawn of
// the launcher's faction, one with an active personal shield, one without
// the comp or one IgnoreSuppresion covers; else the projectile's
// damageAmountBase times the multiplier, suppressionFactor and (in flight)
// airborneSuppressionFactor, then for a projectile without a blast
// (explosionRadius 0 and no CompExplosiveCE) times how far its sharp
// penetration beats half the pawn's AverageSharpArmor, or for one with a
// blast (whose CompExplosiveCE's damageAmountBase replaces the amount) times
// the share of the squared reach left between the projectile and the pawn's
// draw position. The projectile's ExactPosition, landed flag and OriginIV3
// are its ProjectileCeState's. CE's explosions (ProjectileCE.Impact's blast
// and ProjectileCE_Explosive's fuse) call it with the pawns
// ThingsTracker.pawns_in_range_of gives around the blast.
void apply_suppression(World& world, Thing& projectile, Pawn& pawn, float suppression_multiplier = 1.0f);

// SuppressionUtility.InterceptorZonesFor: the cells within the radius of
// each projectile shield that is active and intercepts non-hostile
// projectiles or is not hostile to the pawn (map.listerThings' order), each
// zone in GenRadial.RadialCellsAround's order and in bounds. No
// compatibility callback adds a zone.
std::vector<std::vector<Cell>> interceptor_zones_for(const World& world, const Pawn& pawn);

// CombatExtended.DangerTracker. Notify_BulletAt raises the cell and its eight
// neighbours (weights 1, 0.8 cardinal, 0.5 diagonal) by the ceiling of the
// weight times the amount times PROJECTILE_DANGER_FACTOR 0.5;
// Notify_DangerRadiusAt raises each cell within the radius (cells off the
// map, whose line of sight GenSight denies, are skipped) by the ceiling of
// an amount that, with reduce_over_distance, shrinks by
// Clamp01(1 - d^2 / r^2 * 0.1) at each cell in GenRadial's order (CE
// multiplies the running amount); a raise keeps the cell's expiry between
// the tick plus the raise and the tick plus DANGER_TICKS_MAX. DangerAt is the
// ticks of danger left at the cell over DANGER_TICKS_MAX, 0 off the map.
void notify_bullet_at(World& world, Cell pos, float danger_amount);
void notify_danger_radius_at(World& world, Cell pos, float radius, float danger_amount,
                             bool reduce_over_distance = true);
// DangerTracker.Notify_SmokeAt (CE's black smoke, combat/ce_smoke.hpp): the
// cell and its eight neighbours are set to at least (int)(DANGER_TICKS_SMOKE_STEP
// 150 * weight * concentration) ticks of danger from now (SetAt: never below
// the danger they hold, never past DANGER_TICKS_MAX from now).
void notify_smoke_at(World& world, Cell pos, float concentration);
float danger_at(const World& world, Cell pos);

}  // namespace rwsim::combat::ce
