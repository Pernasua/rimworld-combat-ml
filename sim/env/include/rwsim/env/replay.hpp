#pragma once

// rwsim-replay-4 (docs/formats.md): one fight as the 2D viewer, the replay
// dump and debugging read it. A header (the pack's source hash and game
// versions, the seed, the scenario, the update rate, the start tick and the
// timeout), the map (size, terrain and roofs run-length encoded), the teams
// with their participants and controllers, every thing on the map at the
// start, then frames of events, one frame per tick that has any, then the
// reward events and the outcome.
//
// Pawn and turret state is change based: the first frame holds every
// participant's and every turret's full state, later "pawn" and "turret"
// events only the fields that changed, read after each tick (and a pawn's
// again after the decisions the Env applies on the tick). A pawn's state
// is its cell, rotation, summary health, downed, dead, stance with its ticks
// left, burst shots left and target, stun and stagger, job with its target,
// path destination, mental state, intent, lord and psychological
// invisibility; a turret's is whether it is active, powered and stunned, its
// warmup and cooldown, its target and the battery of a turret that runs on
// one. A shield bubble's state (a projectile interceptor: active, hit points,
// radius, charging, disarmed and the ticks until it burns out) and a
// participant's timed effects (hediffs that disappear, with their ticks left)
// are change based the same way. Counters the game lowers each tick
// (ReplayCountdown) are written only when they leave the count their last
// record gives. The gas grid is written as the cells whose densities
// changed: at once when a density rises or clears, every
// kGasRecordIntervalTicks ticks while it falls.
// The other events come from the game's tap as they happen: things spawned
// and despawned, shots (projectiles launched) and their impacts, melee blows
// and beam shots (attacks that launch nothing), explosions with the cells
// they affect, fires and their size, damage with the victim's hit points
// after it (and the wearer of damaged apparel), deaths where the pawn fell,
// doors opening and closing, lord toil changes, ability uses (an
// activation, with the caster, the ability, its effect families and its
// targets), jump flights (the flyer's start, landing cell and flight time),
// and the decisions of policy and bot pawns with the action, the candidate
// row a Move picked and the intent they chose. rwsim-replay-3, the format
// before the full suite's state, reads as a replay without gas, shields,
// flights, effects, invisibility and batteries; rwsim-replay-2, the format
// before ability uses and the Use ability's action arguments, reads as one
// without ability uses either.
//
// A fight of the Combat Extended ruleset adds its state (a vanilla fight
// writes none of it, byte for byte as before): each participant's
// suppression, suppressed, hunkering, crouch and crouch walk, reload with its
// wait, magazine and the gun's aim and fire modes, change based with the
// rest of its state; each building's embrasure flag; and its projectiles
// (ProjectileCE, which are not Verse.Projectiles) as shots with their
// impacts, each shot marking whether it is a pellet of a multi-pellet round
// or a fragment a blast threw. A Combat Extended replay recorded before them
// reads as one without that state; a vanilla fight's replay refuses it.
//
// The writer is the core JSON writer, so the same fight (pack, config, seed
// and actions) gives the same bytes; replay_from_json reads strictly and
// replay_from_json(replay_to_json(r)) == r. Recording reads the fight and
// never changes it.

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "rwsim/core/json.hpp"
#include "rwsim/core/types.hpp"
#include "rwsim/env/episode.hpp"
#include "rwsim/env/mask.hpp"
#include "rwsim/env/outcome.hpp"
#include "rwsim/env/reward.hpp"
#include "rwsim/world/ids.hpp"

namespace rwsim {
class DataPack;
class World;
struct AbilityDef;
struct AiContext;
struct DamageInfo;
struct Explosion;
struct LocalTarget;
struct PawnIntent;
enum class IntentKind : std::uint8_t;
enum class MeleeBlowResult : std::uint8_t;
namespace scenario {
struct ScenarioInstance;
struct ScenarioSpec;
}  // namespace scenario
}  // namespace rwsim

namespace rwsim::env {

inline constexpr std::string_view kReplayFormat = "rwsim-replay-4";
// The format before the full suite's state: it reads with no gas, shield,
// flight or effect event, no pawn's invisibility and no turret's battery.
inline constexpr std::string_view kReplayFormatV3 = "rwsim-replay-3";
// The format before ability uses; it reads with none (and none of the above).
inline constexpr std::string_view kReplayFormatV2 = "rwsim-replay-2";
// The format before the recorded stance, stun, stagger, destinations, job
// targets, lords, turrets, deaths, blows, beams, blast cells and fire sizes;
// the reader refuses it by name (its fights are re-recorded, not migrated:
// what it lacks cannot be rebuilt from what it holds).
inline constexpr std::string_view kReplayFormatV1 = "rwsim-replay-1";

// The period of the gas records of falling densities (GenTicks.TickRareInterval):
// a density that rises or clears is written on its tick, one that falls on the
// next tick divisible by this, so a falling density shows at most 249 ticks late
// (GasGrid's dissipation lowers a cell's blind smoke by 4, or 2 under a roof,
// about every 64 ticks).
inline constexpr int kGasRecordIntervalTicks = 250;

// A target (Verse.LocalTargetInfo) as the replay names it: a thing by id, else
// a cell, else none. JSON: the id, [x, z] for a cell, -1 for none.
struct ReplayTarget {
  ThingId thing = kNoThing;
  Cell cell = Cell::invalid();

  bool is_valid() const { return thing != kNoThing || cell.is_valid(); }
  friend bool operator==(const ReplayTarget&, const ReplayTarget&) = default;
};

// A counter the game lowers by one each tick it runs: a stance's ticks left,
// a stun, a stagger, a turret's burst warmup and cooldown. A record holds the
// value after its tick and whether it counts on (one less each later tick,
// not below 0) or is held (stays, as a stance does while its pawn is stunned
// or anything does on a pawn off the map). The recorder writes the counter
// whenever its value leaves what the last record gives. JSON: the value for a
// counting record, {"held": value} for a held one.
struct ReplayCountdown {
  int value = 0;
  bool held = false;

  // The counter at tick, for this record written at recorded (tick >= recorded).
  int at(int recorded, int tick) const;
  friend bool operator==(const ReplayCountdown&, const ReplayCountdown&) = default;
};

// A thing as it appears: on the map at the start, or spawned later.
struct ReplayThing {
  ThingId id = kNoThing;
  // The ThingKind: pawn, building, item, plant, corpse (fires, projectiles
  // and explosions have their own events).
  std::string type;
  std::string def;
  // Empty for a thing not made from stuff.
  std::string stuff;
  Cell cell = Cell::invalid();
  // Rot4 as 0 north, 1 east, 2 south, 3 west.
  int rot = 0;
  FactionId faction = kNoFaction;
  // Thing.HitPoints and MaxHitPoints; -1 for a pawn.
  int hit_points = -1;
  int max_hit_points = -1;
  // A pawn's PawnKindDef and primary weapon (empty for none).
  std::string kind;
  std::string weapon;
  // Under Combat Extended, for a building: it stops movement but not the
  // shots over its top (impassable with partial fillage, CE_Embrasure; the
  // observation's is_embrasure).
  std::optional<bool> embrasure;
  friend bool operator==(const ReplayThing&, const ReplayThing&) = default;
};

// A pawn's intent (ai's PawnIntent): native (the game's own AI), idle, move
// to a cell, or attack a thing or a cell with a melee or ranged verb.
struct ReplayIntent {
  std::string kind = "native";
  Cell cell = Cell::invalid();
  ThingId target = kNoThing;
  bool melee = false;
  friend bool operator==(const ReplayIntent&, const ReplayIntent&) = default;
};

// A participant's state; after the first frame only the changed fields.
struct ReplayPawn {
  ThingId id = kNoThing;
  std::optional<Cell> cell;
  std::optional<int> rot;
  // HealthUtility's SummaryHealthPercent.
  std::optional<float> health;
  std::optional<bool> downed;
  std::optional<bool> dead;
  // mobile, warmup or cooldown (Pawn_StanceTracker.curStance).
  std::optional<std::string> stance;
  // Stance_Busy.ticksLeft of a warmup or cooldown, 0 while mobile.
  std::optional<ReplayCountdown> stance_ticks;
  // Verb.burstShotsLeft of the verb the stance casts while it bursts, else 0
  // (the observation's burst_shots_left).
  std::optional<int> burst;
  // Stance_Busy.focusTarg of a warmup or cooldown, none while mobile.
  std::optional<ReplayTarget> aim;
  // StunHandler.stunTicksLeft.
  std::optional<ReplayCountdown> stun;
  // StaggerHandler.staggerTicksLeft and staggerMoveSpeedFactor (the factor of
  // the last stagger; it applies while staggerTicksLeft is above 0).
  std::optional<ReplayCountdown> stagger;
  std::optional<float> stagger_factor;
  // The current job's JobDef, empty for none, and its targetA.
  std::optional<std::string> job;
  std::optional<ReplayTarget> job_target;
  // Pawn_PathFollower.Destination while the pather is Moving, none otherwise.
  std::optional<ReplayTarget> destination;
  // The MentalStateDef the pawn is in (a panic flight, a berserk), empty for
  // none.
  std::optional<std::string> mental;
  std::optional<ReplayIntent> intent;
  // The Lord that owns the pawn (Lord.ownedPawns), -1 for none.
  std::optional<LordId> lord;
  // InvisibilityUtility.IsPsychologicallyInvisible (world/invisibility.hpp).
  std::optional<bool> invisible;
  // Combat Extended's state, recorded in a fight of its ruleset only:
  // CompSuppressable's currentSuppression over SuppressionThreshold (1
  // suppressed, 10 hunkering; at most 20), isSuppressed and IsHunkering (0,
  // false and false without the comp); CE_Utility.IsCrouching (a crouch job
  // lowers the pawn behind its cover) and CompSuppressable.isCrouchWalking;
  // whether the current job is CE's ReloadWeapon and the ticks its reload
  // wait has left (a counter, 0 outside the wait); the primary gun's
  // CompAmmoUser CurMagCount and MagSize (-1 and 0 without a magazine); and
  // its CompFireModes aim mode (aimed_shot, snapshot, suppress_fire) and fire
  // mode (auto_fire, burst_fire, single_fire), empty without the comp.
  std::optional<float> suppression;
  std::optional<bool> suppressed;
  std::optional<bool> hunkered;
  std::optional<bool> crouching;
  std::optional<bool> crouch_walking;
  std::optional<bool> reloading;
  std::optional<ReplayCountdown> reload;
  std::optional<int> magazine;
  std::optional<int> magazine_size;
  std::optional<std::string> aim_mode;
  std::optional<std::string> fire_mode;
  friend bool operator==(const ReplayPawn&, const ReplayPawn&) = default;
};

// A turret's state (Building_TurretGun); after its first record only the
// changed fields.
struct ReplayTurret {
  ThingId id = kNoThing;
  // Building_TurretGun.Active; CompPowerTrader.PowerOn (true for a turret
  // without the comp, which Active does not ask); Building_Turret.IsStunned.
  std::optional<bool> active;
  std::optional<bool> powered;
  std::optional<bool> stunned;
  // burstWarmupTicksLeft and burstCooldownTicksLeft.
  std::optional<ReplayCountdown> warmup;
  std::optional<ReplayCountdown> cooldown;
  // CurrentTarget (currentTargetInt), none without one.
  std::optional<ReplayTarget> target;
  // CompMechPowerCell.powerTicksLeft of a turret that runs on a battery (the
  // tactical turret); never written for one without the comp.
  std::optional<ReplayCountdown> battery;
  friend bool operator==(const ReplayTurret&, const ReplayTurret&) = default;
};

// A shield bubble's state (CompProjectileInterceptor, combat/
// projectile_interceptor.hpp) on the thing that carries it; after its first
// record only the changed fields.
struct ReplayShield {
  ThingId id = kNoThing;
  // CompProperties_ProjectileInterceptor.radius.
  std::optional<float> radius;
  // currentHitPoints and HitPointsMax, -1 for a shield without hit points.
  std::optional<int> hit_points;
  std::optional<int> max_hit_points;
  // CompProjectileInterceptor.Active.
  std::optional<bool> active;
  // ChargingTicksLeft (0 while not charging) and the comp's
  // StunHandler.stunTicksLeft (an EMP disarming it).
  std::optional<ReplayCountdown> charging;
  std::optional<ReplayCountdown> disarmed;
  // CompDestroyAfterDelay's ticks left (the burnout); never written for a
  // thing without the comp.
  std::optional<ReplayCountdown> expires;
  friend bool operator==(const ReplayShield&, const ReplayShield&) = default;
};

// The densities of one gas (GasType, by its C# name) in the cells the record
// writes: (cell index z * width + x, density 0 to 255) in ascending index.
struct ReplayGas {
  std::string gas;
  std::vector<std::pair<int, int>> cells;
  friend bool operator==(const ReplayGas&, const ReplayGas&) = default;
};

// A jump's flight (PawnFlyer): the flyer, the pawn it carries, its start on the
// ground plane (startVec), the landing cell (destCell), the flight time
// (ticksFlightTime) and ticksFlying when written. Written when the flyer spawns
// and again whenever CheckDestination moves its landing cell.
struct ReplayFlight {
  ThingId id = kNoThing;
  ThingId pawn = kNoThing;
  float origin_x = 0.0f;
  float origin_z = 0.0f;
  Cell cell = Cell::invalid();
  int ticks = 0;
  int flying = 0;
  friend bool operator==(const ReplayFlight&, const ReplayFlight&) = default;
};

// A participant's timed effect: a hediff with HediffComp_Disappears (the
// psycasts' PsychicBurden, PsychicInvisibility, PsychicFocus and the like),
// named by its Hediff.loadID on the pawn. The first record gives its
// HediffDef and effect family (usable.hpp's names: invisibility for a hediff
// with HediffComp_Invisibility, debuff for one the game marks bad, buff
// otherwise); every record its ticksToDisappear.
struct ReplayEffect {
  ThingId pawn = kNoThing;
  int hediff = -1;
  std::optional<std::string> def;
  std::optional<std::string> family;
  ReplayCountdown ticks;
  friend bool operator==(const ReplayEffect&, const ReplayEffect&) = default;
};

// The timed effect left the pawn (its hediff was removed).
struct ReplayEffectEnd {
  ThingId pawn = kNoThing;
  int hediff = -1;
  friend bool operator==(const ReplayEffectEnd&, const ReplayEffectEnd&) = default;
};

struct ReplaySpawn {
  ReplayThing thing;
  friend bool operator==(const ReplaySpawn&, const ReplaySpawn&) = default;
};

// A thing left the map: destroyed, dead or gone (a pawn's death also shows
// in its state).
struct ReplayDespawn {
  ThingId id = kNoThing;
  friend bool operator==(const ReplayDespawn&, const ReplayDespawn&) = default;
};

// A projectile launched (Projectile.Launch, ProjectileCE.Launch): its def,
// the launcher, the origin and destination on the ground plane, the intended
// target and the ticks to impact. Under Combat Extended a ProjectileCE's
// shot also says what it is (kind): a pellet of a round of several
// (ProjectilePropertiesCE.pelletCount above 1), a fragment a blast threw
// (CompFragments.FragRoutine), else a projectile.
struct ReplayShot {
  ThingId id = kNoThing;
  std::string def;
  ThingId launcher = kNoThing;
  float origin_x = 0.0f;
  float origin_z = 0.0f;
  float destination_x = 0.0f;
  float destination_z = 0.0f;
  ThingId target = kNoThing;
  int ticks_to_impact = 0;
  std::optional<std::string> kind;
  friend bool operator==(const ReplayShot&, const ReplayShot&) = default;
};

// A projectile that left the map: where it ended (Projectile.Impact, or its
// lifetime running out).
struct ReplayImpact {
  ThingId id = kNoThing;
  Cell cell = Cell::invalid();
  friend bool operator==(const ReplayImpact&, const ReplayImpact&) = default;
};

struct ReplayExplosion {
  ThingId id = kNoThing;
  Cell cell = Cell::invalid();
  float radius = 0.0f;
  std::string damage;
  ThingId instigator = kNoThing;
  friend bool operator==(const ReplayExplosion&, const ReplayExplosion&) = default;
};

// A fire started; it ends with a despawn.
struct ReplayFire {
  ThingId id = kNoThing;
  Cell cell = Cell::invalid();
  float size = 0.0f;
  // The pawn it burns on, kNoThing for a fire on the ground.
  ThingId attached = kNoThing;
  ThingId instigator = kNoThing;
  friend bool operator==(const ReplayFire&, const ReplayFire&) = default;
};

// The cells an explosion affected on one tick (Explosion.AffectCell), in the
// order it affected them; one event per explosion and tick.
struct ReplayBlast {
  ThingId id = kNoThing;
  std::vector<Cell> cells;
  friend bool operator==(const ReplayBlast&, const ReplayBlast&) = default;
};

// A fire's size changed (Fire.fireSize: its growth every 150 ticks, the
// damage that puts it out).
struct ReplayFireSize {
  ThingId id = kNoThing;
  float size = 0.0f;
  friend bool operator==(const ReplayFireSize&, const ReplayFireSize&) = default;
};

// Damage applied (Thing.TakeDamage after the worker): the victim, the
// DamageDef, DamageResult.totalDamageDealt, the instigator, the victim's hit
// points after it (-1 for a pawn) and, for worn apparel, the pawn wearing it
// (Apparel.Wearer; -1 otherwise).
struct ReplayDamage {
  ThingId victim = kNoThing;
  std::string damage;
  float amount = 0.0f;
  ThingId instigator = kNoThing;
  int hit_points = -1;
  ThingId wearer = kNoThing;
  friend bool operator==(const ReplayDamage&, const ReplayDamage&) = default;
};

// A melee blow (Verb_MeleeAttack.TryCastShot): the attacker, the target and
// how it went: hit (the damage follows), miss or dodge.
struct ReplayMelee {
  ThingId attacker = kNoThing;
  ThingId target = kNoThing;
  std::string result;
  friend bool operator==(const ReplayMelee&, const ReplayMelee&) = default;
};

// A beam shot (Verb_ShootBeam.TryCastShot): the caster, the verb's target, the
// shot line's source cell and the cell it hit (none when TryGetHitCell found
// none).
struct ReplayBeam {
  ThingId caster = kNoThing;
  ReplayTarget target;
  Cell source = Cell::invalid();
  ReplayTarget hit;
  friend bool operator==(const ReplayBeam&, const ReplayBeam&) = default;
};

// An ability use (Ability.Activate, once the activation holds, before its
// effects): the caster, the AbilityDef, its effect families (usable.hpp's
// effect_family_name, in bit order) and its target and destination (-1 for
// none).
struct ReplayAbility {
  ThingId caster = kNoThing;
  std::string ability;
  std::vector<std::string> effects;
  ReplayTarget target;
  ReplayTarget destination;
  friend bool operator==(const ReplayAbility&, const ReplayAbility&) = default;
};

// A pawn died (Pawn.Kill): where it was, its rotation, whether it died on the
// map (where the game lays its corpse; rwsim makes none) and the instigator
// of the damage that killed it (-1 for none).
struct ReplayDeath {
  ThingId id = kNoThing;
  Cell cell = Cell::invalid();
  int rot = 0;
  bool spawned = false;
  ThingId instigator = kNoThing;
  friend bool operator==(const ReplayDeath&, const ReplayDeath&) = default;
};

struct ReplayDoor {
  ThingId id = kNoThing;
  bool open = false;
  friend bool operator==(const ReplayDoor&, const ReplayDoor&) = default;
};

// A lord moved to a toil (Lord.GotoToil through a transition).
struct ReplayLord {
  LordId lord = kNoLord;
  std::string toil;
  std::string trigger;
  friend bool operator==(const ReplayLord&, const ReplayLord&) = default;
};

// The candidate row a policy's Move picked (env/candidates.hpp Candidate; the
// row is the action's argument): its cell, the generator whose proposal made
// the row and every generator that proposed the cell (generator_name, in bit
// order).
struct ReplayCandidate {
  Cell cell = Cell::invalid();
  std::string generator;
  std::vector<std::string> generators;
  friend bool operator==(const ReplayCandidate&, const ReplayCandidate&) = default;
};

// What a policy's or a bot's Use ability ordered: the usable's kind
// ("ability", "pack" or "drug", under Combat Extended also "reload" or
// "switch_ammo"; usable.hpp) and def (the AbilityDef, the pack's apparel, the
// carried drug's ThingDef, the reloaded gun's or the round switched to), its
// effect families and the target and destination its slots stood for.
struct ReplayUse {
  std::string usable;
  std::string def;
  std::vector<std::string> effects;
  ReplayTarget target;
  ReplayTarget destination;
  friend bool operator==(const ReplayUse&, const ReplayUse&) = default;
};

// A policy or bot decision: the policy's action (kind and arguments, as the
// policy gave it; nullopt for a bot), the candidate row a Move picked, the use
// a Use ability ordered (a policy's after the tier's execution noise, which
// never draws one; a bot's as it chose it), and the intent it resolved to
// (after the noise), nullopt for Continue and Use ability.
struct ReplayDecision {
  ThingId pawn = kNoThing;
  bool policy = false;
  std::optional<Action> action;
  std::optional<ReplayCandidate> candidate;
  std::optional<ReplayUse> use;
  std::optional<ReplayIntent> intent;
  friend bool operator==(const ReplayDecision&, const ReplayDecision&) = default;
};

// A decision's command the Env applied that raised the game's
// NullReferenceException (env.hpp CommandError): its pawn, what it ordered
// and the exception's message. What the command did before it stays.
struct ReplayCommandError {
  ThingId pawn = kNoThing;
  std::string command;
  std::string exception;
  friend bool operator==(const ReplayCommandError&, const ReplayCommandError&) = default;
};

using ReplayEvent =
    std::variant<ReplayPawn, ReplaySpawn, ReplayDespawn, ReplayShot, ReplayImpact, ReplayExplosion, ReplayFire,
                 ReplayDamage, ReplayDoor, ReplayLord, ReplayDecision, ReplayTurret, ReplayDeath, ReplayMelee,
                 ReplayBeam, ReplayBlast, ReplayFireSize, ReplayAbility, ReplayShield, ReplayGas, ReplayFlight,
                 ReplayEffect, ReplayEffectEnd, ReplayCommandError>;

struct ReplayFrame {
  int tick = 0;
  std::vector<ReplayEvent> events;
  friend bool operator==(const ReplayFrame&, const ReplayFrame&) = default;
};

struct ReplayParticipant {
  ThingId pawn = kNoThing;
  // "vanilla", "policy" or "bot:<name>".
  std::string controller;
  float vip_value = 0.0f;
  friend bool operator==(const ReplayParticipant&, const ReplayParticipant&) = default;
};

struct ReplayTeam {
  // The team's FactionDef and the Faction made for it.
  std::string name;
  FactionId faction = kNoFaction;
  // attacker, defender or skirmisher; raider, ally or colonist.
  std::string role;
  std::string seat;
  std::vector<ReplayParticipant> participants;
  friend bool operator==(const ReplayTeam&, const ReplayTeam&) = default;
};

// The ground: per cell (index z * width + x) an index into terrain_defs, and
// into roof_defs or -1 for no roof.
struct ReplayMap {
  int width = 0;
  int height = 0;
  std::vector<std::string> terrain_defs;
  std::vector<int> terrain;
  std::vector<std::string> roof_defs;
  std::vector<int> roofs;
  friend bool operator==(const ReplayMap&, const ReplayMap&) = default;
};

struct Replay {
  std::string pack_source_hash;
  std::string game_version;
  std::string assembly_version;
  std::uint64_t seed = 0;
  // The rwsim-scenario-1 document of the fight.
  Json scenario;
  int update_rate_ticks = 1;
  int start_tick = 0;
  int timeout_ticks = 0;
  // The rwsim-obs-schema version the policy actions' arguments (candidate
  // rows, attack options) refer to.
  int action_schema = 0;
  ReplayMap map;
  std::vector<ReplayTeam> teams;
  // Every thing on the map at the start but fires, projectiles and
  // explosions, in id order.
  std::vector<ReplayThing> things;
  // Ascending ticks, each once.
  std::vector<ReplayFrame> frames;
  // Every reward event of the fight in the order the Env returned them.
  std::vector<RewardEvent> rewards;
  Outcome outcome;
  friend bool operator==(const Replay&, const Replay&) = default;
};

// The replay's name of an intent's kind: native, idle, move or attack.
std::string_view intent_kind_name(IntentKind kind);

Json replay_to_json(const Replay& replay);
// Throws std::invalid_argument naming the path of a value that does not
// belong to the format.
Replay replay_from_json(const Json& json);

// Writes a Replay from the Env's hooks. begin() records the start; the Env
// forwards the tap's spawn, despawn, damage, death, melee blow, beam shot,
// explosion cell and ability events, calls after_tick after each
// Simulation::tick, decision for each decision it applies, and finish with
// the rewards and the outcome. Every hook only reads the world.
class ReplayRecorder {
 public:
  void begin(const World& world, const AiContext& ai, const DataPack& pack, const scenario::ScenarioSpec& spec,
             const scenario::ScenarioInstance& instance, const EpisodeView& episode, int action_schema);
  void thing_spawned(const World& world, const Thing& thing);
  void thing_despawned(const World& world, const Thing& thing);
  void damage_applied(const World& world, const Thing& victim, const DamageInfo& dinfo, float total_damage_dealt);
  // Pawn.Kill, after the pawn is dead and off the map; was_spawned tells
  // whether it died on the map.
  void pawn_died(const World& world, const Pawn& pawn, const DamageInfo* dinfo, bool was_spawned);
  void melee_blow(const World& world, const Pawn& attacker, const Thing& target, MeleeBlowResult result);
  void beam_shot(const World& world, const Thing& caster, const LocalTarget& target, Cell source, Cell hit);
  void explosion_cell(const World& world, const Explosion& explosion, Cell cell);
  void ability_activated(const World& world, const Pawn& caster, const AbilityDef& def, const LocalTarget& target,
                         const LocalTarget& destination);
  // Polls the participants (with their timed effects), the doors, the
  // turrets, the shields, the flights, the fires, the gas and the lords; ends
  // the tick.
  void after_tick(const World& world, const AiContext& ai);
  // Polls the participants and the gas again after a round of decisions the
  // Env applied on the tick (their intents start jobs and paths before the
  // next tick; a pack's pop goes off at once).
  void after_decisions(const World& world);
  // A policy decision gives its action and, for a Move, the candidate row,
  // for a Use ability the use; a bot's gives no action or row, and its use
  // when it chose one.
  void decision(const World& world, const Pawn& pawn, bool policy, const std::optional<Action>& action,
                std::optional<ReplayCandidate> candidate, std::optional<ReplayUse> use,
                const std::optional<PawnIntent>& intent);
  // A decision's command raised the game's NullReferenceException (env.hpp
  // CommandError).
  void command_error(const World& world, ThingId pawn, std::string command, std::string exception);
  void rewards(std::span<const RewardEvent> events);
  void finish(const Outcome& outcome);

  const Replay& replay() const { return replay_; }

 private:
  // A counter's last record and that record's tick.
  struct CountdownTrack {
    ReplayCountdown record;
    int tick = 0;
  };
  struct PawnTrack {
    // The last value of every field but the counters.
    ReplayPawn last;
    CountdownTrack stance_ticks;
    CountdownTrack stun;
    CountdownTrack stagger;
    // Combat Extended's reload wait, in a fight of its ruleset.
    std::optional<CountdownTrack> reload;
  };
  struct TurretTrack {
    ReplayTurret last;
    CountdownTrack warmup;
    CountdownTrack cooldown;
    std::optional<CountdownTrack> battery;
  };
  struct ShieldTrack {
    ReplayShield last;
    CountdownTrack charging;
    CountdownTrack disarmed;
    std::optional<CountdownTrack> expires;
  };
  struct EffectTrack {
    ThingId pawn = kNoThing;
    int hediff = -1;
    CountdownTrack ticks;
  };

  // The record a live counter needs at tick, nullopt while the last record
  // still gives its value.
  static std::optional<ReplayCountdown> observe(CountdownTrack& track, int live, int tick);

  ReplayFrame& frame(int tick);
  void flush(const World& world);
  ReplayPawn pawn_state(const World& world, const Pawn& pawn) const;
  ReplayTurret turret_state(const World& world, const Building& turret) const;
  void start_turret(const World& world, const Building& turret, ReplayFrame& frame);
  void start_shield(const World& world, const Thing& thing, ReplayFrame& frame);
  void start_flight(const World& world, const Thing& flyer, ReplayFrame& frame);
  void poll_pawns(const World& world);
  void poll_effects(const World& world, const Pawn& pawn);
  void poll_shields(const World& world);
  void poll_flights(const World& world);
  // Writes the gas cells due: those that rose or cleared, and every change
  // when all is set (the first frame, a tick divisible by
  // kGasRecordIntervalTicks).
  void poll_gas(const World& world, bool all);
  void poll_lords(const World& world, const AiContext& ai);

  Replay replay_;
  // Things spawned whose event waits for their state (a projectile is
  // launched and an explosion filled after it spawns).
  std::vector<ThingId> pending_;
  std::vector<PawnTrack> pawns_;
  std::vector<TurretTrack> turrets_;
  std::vector<ShieldTrack> shields_;
  // The participants' timed effects, in the order they were first written.
  std::vector<EffectTrack> effects_;
  // The flyers in flight with their last written landing cell.
  std::vector<std::pair<ThingId, Cell>> flights_;
  // The packed gas densities (GasGrid.GetDirect) of each cell as last written.
  std::vector<std::uint32_t> gas_;
  std::vector<std::pair<ThingId, float>> fires_;
  std::vector<std::pair<ThingId, bool>> doors_;
  std::vector<std::pair<LordId, std::string>> lords_;
};

}  // namespace rwsim::env
