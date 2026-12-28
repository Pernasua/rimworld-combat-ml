#pragma once

// The combat runtime: Verse.Verb and Pawn_StanceTracker, melee and ranged
// attack selection and execution, damage application, and the Thing ticks
// for projectiles, explosions and fires (projectile.hpp, explosion.hpp,
// explosive.hpp and fire.hpp hold their rules).

#include <optional>
#include <vector>

#include "rwsim/combat/combat_state.hpp"
#include "rwsim/core/types.hpp"
#include "rwsim/data/verb_properties.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/stats/melee_verb_source.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/thing.hpp"
#include "rwsim/world/thing_lifecycle.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim::combat {

// Pawn_StanceTracker.CancelBusyStanceSoft and CancelBusyStanceHard.
enum class BusyCancelMode : std::uint8_t { Soft, Hard };

// ---- Verbs -------------------------------------------------------------

// Every verb the pawn has, in the native source order (the pawn's own
// VerbTracker, equipment, verb-giving apparel, hediff verb givers), syncing
// CombatState::verbs with it.
std::vector<VerbRef> available_verbs(World& world, Pawn& pawn);
bool verb_is_melee(const Pawn& pawn, VerbRef verb);

// Pawn.TryGetAttackVerb checks the mounted gun only when allow_turrets is set:
// the primary weapon's primary verb when it is available, else with
// allow_manual_cast_weapons the worn apparel's first verb when it is
// available (Pawn_ApparelTracker.FirstApparelVerb: a pack or an armor's
// launcher, apparel_verbs.hpp), else a melee verb through
// Pawn_MeleeVerbs.TryGetMeleeVerb when the kind can melee.
std::optional<VerbRef> try_get_attack_verb(World& world, Pawn& pawn, Thing* target,
                                           bool allow_manual_cast_weapons = false, bool allow_turrets = false);
// Pawn.CurrentEffectiveVerb for a pawn that mans no turret.
std::optional<VerbRef> current_effective_verb(World& world, Pawn& pawn);
// Pawn_MeleeVerbs.TryGetMeleeVerb: the cached melee verb, chosen again
// (ChooseMeleeVerb) for a new target, after 60 ticks or when it is no longer
// usable.
std::optional<VerbRef> try_get_melee_verb(World& world, Pawn& pawn, Thing* target);
// Pawn_MeleeVerbs.Notify_PawnKilled and Notify_PawnDespawned: forget the
// current melee verb.
void clear_cur_melee_verb(World& world, Pawn& pawn);

// Pawn_NativeVerbs.BeatFireVerb and IgniteVerb: the pawn's verb of
// VerbDefsHardcodedNative (BeatFire for a tool user or a race given it,
// Ignite for a tool user that is no mechanoid and whose race allows it), none
// when the race has no such verb.
std::optional<VerbRef> beat_fire_verb(const Pawn& pawn);
std::optional<VerbRef> ignite_verb(const Pawn& pawn);

// Base hit for both an attack and an unequipped weapon. The caller resolves
// the projectile, including any ammunition currently loaded.
struct RangedHit {
  const DamageDef* type = nullptr;
  float damage = 0.0f;
  float armor_penetration = 0.0f;
};
RangedHit ranged_hit(const World& world, const VerbProperties& verb, const Thing* weapon, const ThingDef* projectile);

struct VerbInfo {
  VerbRef ref;
  VerbSource source = VerbSource::Native;
  ThingId owner = kNoThing;
  const VerbProperties* properties = nullptr;
  const Tool* tool = nullptr;
  const Thing* equipment_source = nullptr;
  // VerbUtility.GetProjectile for a verb that launches a projectile: the
  // defaultProjectile, or under Combat Extended the loaded round's
  // projectile of a Verb_ShootCE (damage_amount and armor_penetration are
  // its); null for any other verb.
  const ThingDef* projectile = nullptr;
  float effective_range = 0.0f;
  float effective_min_range = 0.0f;
  float damage_amount = 0.0f;
  float armor_penetration = 0.0f;
  int warmup_ticks = 0;
  int cooldown_ticks = 0;
  int ticks_between_burst_shots = 0;
  int burst_shot_count = 1;
  // Verb.verbProps.range as the verb holds it: the def's, or the clone a
  // Combat Extended gun's BipodComp assigned (CastPositionFinder and
  // Toils_Combat.GotoCastPosition read it).
  float verb_props_range = 0.0f;
  const DamageDef* damage_def = nullptr;
};

// Resolves the runtime verb data shared by AI scoring and target legality.
std::optional<VerbInfo> verb_info(World& world, const Pawn& pawn, VerbRef verb, LocalTarget target);

// Verb.CanHitTargetFrom for the verb of a caster (Verb.caster: a pawn, or a
// turret for its gun's verbs): the self-target rule, ApparelPreventsShooting,
// then a legal shot line (sight) within the verb's effective ranges.
bool can_hit_target_from(World& world, const Thing& caster, VerbRef verb, Cell root, LocalTarget target);
// Verb.ApparelPreventsShooting: a projectile verb of a pawn wearing apparel
// whose shield blocks ranged weapons; false for a ref that no longer resolves.
bool apparel_prevents_shooting(World& world, const Thing& caster, VerbRef verb);
// Verb.CanHitTarget: from the caster's cell, for a spawned caster.
bool can_hit_target(World& world, const Thing& caster, VerbRef verb, LocalTarget target);
// Verb.Available (with the caster's CompRefuelable against consumeFuelPerShot
// and Verb_LaunchProjectile.Available's melee threat rule) and
// Verb.IsStillUsableBy; false for a ref that no longer resolves.
bool verb_available(const World& world, const Thing& caster, VerbRef verb);
bool verb_is_still_usable_by(World& world, const Pawn& pawn, VerbRef verb);
// VerbUtility.IsIncendiary_Ranged or IsIncendiary_Melee of the caster's
// verb: properties that say ai_BeamIsIncendiary, a Verb_LaunchProjectile
// (Combat Extended's launch verbs are not) whose projectile is
// ai_IsIncendiary, or a melee tool with Flame among its extra melee damages;
// false for a ref that no longer resolves.
bool verb_is_incendiary(const World& world, const Thing& caster, VerbRef verb);
// ThoughtWorker_IsCarryingIncendiaryWeapon's test of a weapon: one of its
// CompEquippable verbs is incendiary, or the ability of its
// CompEquippableAbility is (AbilityUtility.IsIncendiary).
bool equipment_is_incendiary(const World& world, Thing& equipment);

// ---- Attacks -------------------------------------------------------------

// The arguments of Verb.TryStartCastOn after the cast target.
struct CastOptions {
  LocalTarget destination;
  bool surprise_attack = false;
  bool can_hit_non_target_pawns = true;
  bool prevent_friendly_fire = false;
  bool non_interrupting_self_cast = false;
};

// Verb.TryStartCastOn for the verb of a caster (a pawn, or a turret for its
// gun's verbs): false for an unspawned caster, a bursting verb, a target the
// verb cannot hit or, with a warmup, no shot line. A pawn's verb with a
// warmup puts the pawn in Stance_Warmup for WarmupTime * AimingDelayFactor;
// otherwise the verb fires at once (Verb.WarmupComplete). The burst then runs
// from the caster's ticks (a pawn's pawn_tick, equipment_tick and tick_thing,
// a turret's turret_tick): a pawn gets Stance_Cooldown of
// TicksBetweenBurstShots + 1 between shots and the verb's adjusted cooldown
// after the last; a turret's gun ends its burst with Building_TurretGun's
// BurstComplete. Throws std::logic_error for a verb class or projectile class
// whose cast is deferred (docs/ARCHITECTURE.md, Combat).
bool start_attack(World& world, Thing& caster, VerbRef verb, LocalTarget target, const CastOptions& options = {});
// Pawn.TryStartAttack: not while full-body busy or incapable of violence;
// the verb from TryGetAttackVerb(target, !IsColonist), cast at the target's
// cell when the verb always shoots the ground below its target.
bool try_start_attack(World& world, Pawn& pawn, LocalTarget target);
// Pawn_MeleeVerbs.TryMeleeAttack: true once a melee verb was asked to cast,
// whether or not the cast started, as in the game.
bool try_melee_attack(World& world, Pawn& pawn, Thing& target, VerbRef verb_to_use = {},
                      bool surprise_attack = false);

// Pawn_NativeVerbs.TryBeatFire and TryStartIgnite: false while the pawn is
// full-body busy, else the native verb's TryStartCastOn at the target.
// Verb_BeatFire has no warmup and beats the fire at once (Extinguish 32,
// nothing on a fire spawned this tick); Verb_Ignite aims 3 seconds, then
// starts a fire of 0.3 in the target's cell closest to the pawn. Throws
// std::logic_error for a pawn without the verb (the game logs an error).
bool try_beat_fire(World& world, Pawn& pawn, Fire& fire);
bool try_start_ignite(World& world, Pawn& pawn, Thing& target);

// Pawn_MindState.MeleeThreatStillThreat over the ai's plain mind state.
bool melee_threat_still_threat(const World& world, const Pawn& pawn);
// RestUtility.Awake.
bool awake(const World& world, const Pawn& pawn);

// ---- Damage, shields, stun and stagger -----------------------------------

// Thing.TakeDamage with the Pawn, ThingWithComps and Building overrides of
// PreApplyDamage and PostApplyDamage, the DamageWorker for the def, and the
// DamageWatcher notification.
health::DamageResult take_damage(World& world, Thing& thing, DamageInfo dinfo);
// The shield and stun callbacks from Pawn_HealthTracker.PreApplyDamage.
bool pre_absorb_damage(World& world, Pawn& pawn, DamageInfo& dinfo);
void stun_damage_applied(World& world, Pawn& pawn, const DamageInfo& dinfo);

// StaggerHandler.StaggerFor and Notify_BulletImpact.
bool stagger_for(World& world, Pawn& pawn, int ticks, float move_speed_factor = 0.17f);
void notify_bullet_impact(World& world, Pawn& pawn, float stopping_power);
// StunHandler.StunFor (the battle log and mote arguments do nothing here).
void stun_for(Pawn& pawn, int ticks, bool disable_rotation = false);

// Soft cancellation ends only a warmup. Hard cancellation always replaces a
// busy stance with Mobile; an already-running burst still ticks as in the
// game. Neither changes a verb's last-shot tick.
void cancel_busy_stance(World& world, Pawn& pawn, BusyCancelMode mode);

// ---- Ticks ---------------------------------------------------------------

// Pawn.Tick's combat portion between Pawn_PathFollower.PatherTick and
// Pawn_JobTracker.JobTrackerTick, for a spawned pawn: the pawn's own
// VerbTracker.VerbsTick, Pawn_NativeVerbs.NativeVerbsTick, then
// Pawn_StanceTracker.StanceTrackerTick
// (StunHandlerTick, StaggerHandlerTick, the stance's StanceTick, then
// lastTickFullBodyBusy).
void pawn_tick(World& world, Pawn& pawn);
// Pawn_EquipmentTracker.EquipmentTrackerTick, which Pawn.Tick runs after
// Pawn_HealthTracker.HealthTick: VerbsTick for each equipment whose def does
// not tick (tickerType other than Normal). Equipment of tickerType Normal
// ticks its verbs as a held thing (tick_thing).
void equipment_tick(World& world, Pawn& pawn);

// The CompShield portion of pawn equipment ticking, which follows Pawn.HealthTick.
void gear_tick(World& world, Pawn& pawn);

// ThingWithComps.Tick's comp pass over the comps combat models, in the def's
// comp order: CompAttachBase (the attached fires move to the pawn's cell),
// CompExplosive (the burning wick, which detonates at 0), CompStunnable (a
// building's StunHandlerTick) and CompEquippable (a held weapon's verbs). Pawn.Tick runs it first (its base.Tick), before
// TickRare and the path follower; tick_thing runs it for the other things.
void comps_tick(World& world, Thing& thing);

// Thing.Tick for the things combat runs other than pawns and doors: an
// Explosion affects the cells whose tick has come (Explosion.Tick); an
// incinerator's spray ages its motions (incinerator_spray_tick); a turret
// runs Building_TurretGun.Tick (turret_tick, turret.hpp); a fire's and a
// projectile's Tick play sounds only; any other ThingWithComps runs
// comps_tick (a held grenade's verbs, a chemfuel stack's wick), as
// Thing.DoTick of a pawn ticks its held things. Pawns and things of no combat
// kind do nothing.
void tick_thing(World& world, Thing& thing);
// IncineratorSpray.Tick: each of its motions ages a tick, and the spray is
// destroyed once all of them have completed (tick_thing runs it).
void incinerator_spray_tick(World& world, Thing& spray);

// Thing.TickInterval for the same things: a projectile flies
// (Projectile.TickInterval, with Projectile_Explosive's fuse) and a fire burns
// (Fire.TickInterval, every Fire.UpdateRateTicks).
void tick_thing_interval(World& world, Thing& thing, int delta);
// ThingWithComps.TickInterval's comp pass: each comp's CompTickInterval, of
// which Combat Extended's CompArmorDurability (natural armor regrowing) and
// CompSuppressable (combat/ce_suppression.hpp) are the ones modelled, in the
// def's comp order. Pawn.TickInterval runs it first.
void comps_tick_interval(World& world, Thing& thing, int delta);

// The comp steps of ThingWithComps.DeSpawn and Destroy that game forwards from
// the thing_comps_post_despawn and thing_comps_post_destroy hooks:
// CompExplosive.PostDeSpawn stops the wick, and a turret drops its target
// after them (Building_TurretGun.DeSpawn's ResetCurrentTarget); CompExplosive.PostDestroy
// detonates a thing killed with explodeOnKilled or destroyed with
// explodeOnDestroyed (unless the detonation destroyed it), CompAttachBase.PostDestroy
// destroys the fires on a pawn, and AttachableThing.Destroy detaches a fire
// from its pawn.
void notify_comps_post_despawn(World& world, Thing& thing, DestroyMode mode);
void notify_comps_post_destroy(World& world, Thing& thing, DestroyMode mode);

// Installed on stats::StatWorkerSource so its melee DPS and armor
// penetration workers read the same available verbs and selection weights as
// Pawn_MeleeVerbs.
class CombatMeleeVerbSource final : public stats::MeleeVerbSource {
 public:
  explicit CombatMeleeVerbSource(World& world) : world_(world) {}
  std::vector<stats::MeleeVerbEntry> available_melee_verbs(const Pawn& pawn) const override;

 private:
  World& world_;
};

}  // namespace rwsim::combat
