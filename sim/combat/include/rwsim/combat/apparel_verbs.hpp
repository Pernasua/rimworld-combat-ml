#pragma once

// Apparel verbs: RimWorld.CompApparelVerbOwner with CompApparelVerbOwner_Charged
// and CompApparelReloadable (Thing::apparel_charges), the casts of the
// utility packs' verbs (Verb_SmokePop, Verb_DeployBroadshield,
// Verb_FirefoamPop, Verb_Jump through pawn_flyer.hpp, Verb_LaunchProjectileStatic
// and Verb_LaunchProjectileStaticOneUse, whose turret pack capsule is a
// Projectile_SpawnsThing), and the vanilla AI's own uses of them: the
// SmokepopBelt and BroadshieldPack reactions to a bullet landing near their
// wearer (Bullet.NotifyImpact), CompAIUsablePack with CompFirefoamPack, and
// Pawn.TryGetAttackVerb's FirstApparelVerb for a non-colonist whose primary
// is unavailable (combat.hpp).
//
// The explicit-use contract (a controller's pack use, in the shape of the
// ability runtime's cast_refusal and queue_casting_job): pack_verbs lists a
// pawn's packs in a stable order, pack_info describes one, and
// pack_use_refusal is exactly the sequence of checks the player's order path
// runs before ai's use_pack (ai/orders.hpp) orders the use, so a mask built
// from it never disagrees with the execution.

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "rwsim/combat/combat_state.hpp"
#include "rwsim/world/target.hpp"

namespace rwsim {

class World;
struct Thing;
struct Pawn;
struct Projectile;
struct VerbProperties;

namespace combat {

// ---- CompApparelVerbOwner -----------------------------------------------------

// Pawn_ApparelTracker.AllApparelVerbs: each worn apparel with a verb owner
// comp, in worn order, then its verbs in VerbTracker order.
std::vector<VerbRef> apparel_verbs(const World& world, const Pawn& pawn);
// Pawn_ApparelTracker.FirstApparelVerb: the first verb of the first worn
// apparel with a verb owner comp and any verb.
std::optional<VerbRef> first_apparel_verb(const World& world, const Pawn& pawn);
// The worn apparel that owns an apparel verb of the pawn; null when the ref
// is not an apparel verb or the apparel is no longer worn.
Thing* apparel_of_verb(const Pawn& pawn, VerbRef verb);
// Pawn_ApparelTracker.Notify_ApparelAdded's verb step: the verbs of a
// CompApparelVerbOwner_Charged (CompApparelReloadable's among them) take the
// pawn as their caster (Thing::verb_caster), which nothing clears, and are
// reset (Verb.Notify_PickedUp: the pawn's instances go back to Idle). A job
// naming one of them still casts it once the apparel is gone (used up,
// destroyed or taken off); Verb.Available then refuses it unless the apparel
// can still be used (apparel_can_be_used).
void notify_apparel_added(Pawn& pawn, Thing& apparel);

// CompApparelVerbOwner_Charged.RemainingCharges and MaxCharges; 0 for
// apparel without charges.
int remaining_charges(const Thing& apparel);
int max_charges(const Thing& apparel);
// CompApparelVerbOwner.CanBeUsed with CompApparelReloadable's override: a
// reloadable needs a charge left (a charged pack that is not reloadable
// checks none), and the pack must be on a map (worn by a spawned pawn, or by
// one in flight over it). Pocket maps and vacuum are not modelled.
bool apparel_can_be_used(const Thing& apparel);
// CompApparelVerbOwner_Charged.UsedOnce with CompApparelReloadable's: a charge
// goes (never below 0); at 0 a destroyOnEmpty pack is destroyed, and a pack
// with replenishAfterCooldown starts counting baseReloadTicks.
void apparel_used_once(World& world, Thing& apparel);

// ---- The packs' casts -----------------------------------------------------------

// Verb_SmokePop.Pop: a pack that can be used pops a BlindSmoke explosion of
// its PackRadius stat at its wearer's cell, then spends a charge.
void smoke_pop(World& world, Thing& apparel);
// Verb_DeployBroadshield.Deploy: a pack that can be used spawns a factionless
// BroadshieldProjector on the first in-bounds cell within 4 of its wearer
// (the wearer's own cell), then spends a charge. False when it cannot be
// used or no cell was in bounds.
bool deploy_broadshield(World& world, Thing& apparel);
// Verb_FirefoamPop.Pop: a pack that can be used lights its CompExplosive
// wick (wickTicks 0: the Extinguish explosion of ExplosiveRadius goes off at
// the pack's next CompTick, at its wearer's cell) with the caster as the
// instigator, then spends a charge.
bool firefoam_pop(World& world, Thing& caster, Thing& apparel);
// Verb_DeployToxPack.TryDeploy: a pack that can be used spends a charge and
// starts its CompReleaseGas releasing tox gas over its duration.
bool deploy_tox_pack(World& world, Thing& apparel);
// CompReleaseGas.Notify_WearerDied: stops releasing gas and resets remainingGas.
void release_gas_notify_wearer_died(Thing& apparel);
// CompHunterDrone.Detonate: destroys the drone and explodes (plus CE fragments
// under Combat Extended). Safe to call once per drone.
void hunter_drone_detonate(World& world, Pawn& drone);

// ---- The vanilla AI's uses ---------------------------------------------------------

// Bullet.NotifyImpact, after the bullet's base impact: Thing.Notify_BulletImpactNearby
// for the thing hit, then for every other thing in the 9 cells around the
// impact cell, in radial and thing grid order. A pawn passes it to its worn
// apparel in order (Pawn_ApparelTracker.Notify_BulletImpactNearby): a
// SmokepopBelt pops when the bullet is not explosive, came from a hostile
// Building_Turret, and its wearer is no colonist, spawned and not in blind
// smoke; a BroadshieldPack deploys when the bullet is not explosive, its
// projector would intercept the bullet's kind (InterceptsProjectile), it came
// from a hostile launcher, its wearer is no colonist and spawned, and no
// active projector stands within the projector's radius.
void bullet_notify_impact(World& world, const Projectile& bullet, Thing* hit_thing, Cell position);
// The same for a bullet of the def and launcher that is not a Verse.Projectile:
// Combat Extended's BulletCE.NotifyImpact passes a vanilla Bullet made with
// them (GenerateVanillaBullet), and after each pawn's own notification tells
// its CompTacticalManager (Notify_BulletImpactNearby, the listener's
// ce_bullet_impact_nearby), the hit pawn's too.
void bullet_notify_impact(World& world, const ThingDef& bullet, Thing* launcher, Thing* hit_thing, Cell position);

// ---- Explicit use ------------------------------------------------------------------

// What a pack's verb is aimed at: the wearer itself (targetable false: a
// nonInterruptingSelfCast pop), a cell (targetParams.canTargetLocations), or
// a pawn (no vanilla pack).
enum class PackTargetMode : std::uint8_t { Self, Cell, Pawn };
// What the pack does, by its verb's class: blind smoke (Verb_SmokePop), a
// projectile shield bubble (Verb_DeployBroadshield), a jump (Verb_Jump, the
// jump pack's and the Royalty locust armor's), a turret it spawns (a
// Verb_LaunchProjectileStatic or its OneUse whose projectile is a
// Projectile_SpawnsThing spawning a Building_TurretGun; under Combat Extended
// the turret pack's Verb_ShootCEOneUseStatic whose ProjectileCE_SpawnsThing
// spawns a Building_TurretGunCE), firefoam (Verb_FirefoamPop) or, under
// Combat Extended, a round it launches (Launch: the grenadier and phoenix
// armors' Verb_LaunchProjectileStaticCE). The other apparel verbs (vanilla's
// Royalty grenadier and phoenix armors' grenade launchers, the lances,
// targeters and Anomaly's flare and deadlife packs) are no pack here; the
// vanilla AI still reaches the armors' launchers through
// Pawn.TryGetAttackVerb. Combat Extended's deadlife pack launches a round
// whose cast is refused (ce::projectile_refusal: the deadlife releaser), so
// it is no pack either.
enum class PackEffect : std::uint8_t {
  Smoke,
  ShieldBubble,
  Jump,
  SpawnTurret,
  Firefoam,
  Launch,
  SpawnDrone,
  DisruptorFlare,
  ToxGas,
};

// The pack family of an apparel verb whose cast is ported, by its verb class
// (and, for a launch, the Building_TurretGun its Projectile_SpawnsThing
// capsule spawns, or under Combat Extended the round being one whose flight
// and hit are ported); none for every other apparel verb.
std::optional<PackEffect> pack_effect(const VerbProperties& verb);
// Why an apparel verb is no pack when it launches a Combat Extended round
// whose cast is refused (ce::projectile_refusal); empty otherwise.
std::string pack_refusal_reason(const VerbProperties& verb);

// One pack verb as a controller sees it.
struct PackInfo {
  VerbRef verb;
  ThingId apparel = kNoThing;
  int charges_left = 0;
  int max_charges = 0;
  // Verb.WarmupTime times the pawn's AimingDelayFactor, in ticks (0 casts at once).
  int warmup_ticks = 0;
  // Verb.EffectiveRange (the jump pack's JumpRange stat); 0 for a self pop.
  float range = 0.0f;
  // The area the pack affects: PackRadius for smoke, the projector's
  // interceptor radius, the firefoam pack's ExplosiveRadius or the turret pack
  // capsule's explosionRadius (the deployed turret's gun range); 0 for a jump.
  float effect_radius = 0.0f;
  // VerbProperties.requireLineOfSight for an aimed verb; false for a self pop.
  bool needs_line_of_sight = false;
  PackTargetMode target_mode = PackTargetMode::Self;
  PackEffect effect = PackEffect::Smoke;
};

// The pawn's pack verbs a controller can use: apparel_verbs whose cast is
// ported (the effects above), in worn order and VerbTracker order. The order
// changes only when a pack is put on or destroyed (an empty destroyOnEmpty
// pack).
std::vector<VerbRef> pack_verbs(World& world, const Pawn& pawn);
// The pack verb's description; empty when the ref is not one of pack_verbs.
std::optional<PackInfo> pack_info(World& world, const Pawn& pawn, VerbRef verb);

// Why a pack use is refused, in the order the player's order path checks.
enum class PackRefusal : std::uint8_t {
  None,
  // The pawn is dead, downed or not spawned, or the ref is not one of its
  // pack verbs.
  CasterUnable,
  // Command_VerbOwner's gizmo: a violent verb (the turret pack's) and a pawn
  // incapable of violence.
  IncapableOfViolence,
  // Command_VerbOwner's gizmo: CompApparelVerbOwner.CanBeUsed (no charge left).
  NoCharges,
  // The targeter's ConfirmStillValid: Verb.Available (Verb_LaunchProjectile's
  // melee threat rule for a non-player pawn).
  Unavailable,
  // Verb.TryStartCastOn of a self pop: the verb is still bursting.
  Busy,
  // The targeter: a self pop takes the wearer itself; an aimed verb a target
  // its TargetingParameters accept (a cell for every vanilla pack).
  InvalidTarget,
  // Verb.ValidateTarget and the targeter's CanHitTarget: out of the verb's
  // range, or in range with no line of fire.
  OutOfRange,
  NoLineOfSight,
  // Verb_Jump.ValidateTarget: JumpUtility.ValidJumpTarget refuses the cell.
  InvalidJumpTarget,
  // Verb_LaunchProjectileStaticOneUse.ValidateTarget: a building on the cell,
  // or a cell that is not standable.
  CellBlocked,
};
std::string_view pack_refusal_name(PackRefusal refusal);

// The legality query: what the player's use path checks, in its order, for
// the pack verb aimed at the target (the pawn itself for a self pop). None
// means the use is accepted: a self pop goes off at once (Verb.TryStartCastOn
// from Targeter.BeginTargeting); an aimed verb's order becomes the pawn's job
// (CastJump to RCellFinder.BestOrderedGotoDestNear's cell for a jump,
// UseVerbOnThingStatic or UseVerbOnThingStaticReserve for a launch), which
// waits for a busy stance or a stun, as in the game.
PackRefusal pack_use_refusal(World& world, Pawn& pawn, VerbRef verb, LocalTarget target);

}  // namespace combat
}  // namespace rwsim
