#pragma once

// Combat Extended's combat rules (CE 1.6.7.4.0, Source/CombatExtended), shared
// by the combat sources under Ruleset::CombatExtended and not part of the
// area's public interface. Shooting dispatches here when a verb's class
// derives from Verb_LaunchProjectileCE (VerbProperties::is_ce_launch_verb),
// which only the Combat Extended pack names, a turret when it is a
// Building_TurretGunCE and a thing when it carries a ProjectileCeState.

#include <optional>

#include "internal.hpp"
#include "rwsim/core/rng.hpp"
#include "rwsim/core/types.hpp"
#include "rwsim/data/def_fwd.hpp"
#include "rwsim/sight/shoot_line.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/world/damage_info.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim {
class DataPack;
struct BodyPartGroupDef;
struct BodyPartTagDef;
struct DamageArmorCategoryDef;
struct ProjectilePropertiesCE;
struct SecondaryDamage;
}  // namespace rwsim

namespace rwsim::combat::ce {

// CombatExtended's DefOf handles (and the vanilla DefOf members the rules
// below compare against), resolved once per pack. Only a pack set with the
// Combat Extended overlay has them all: building it from another pack throws.
struct CeDefOf {
  explicit CeDefOf(const DataPack& pack);
  static const CeDefOf& of(const DataPack& pack);

  // DamageArmorCategoryDefOf.Sharp and CE_DamageArmorCategoryDefOf.Heat.
  const DamageArmorCategoryDef& sharp;
  const DamageArmorCategoryDef& heat;
  // DamageDefOf.Blunt, Stun, EMP, SurgicalCut and ExecutionCut, and
  // CE_DamageDefOf.Electrical.
  const DamageDef& blunt;
  const DamageDef& stun;
  const DamageDef& emp;
  const DamageDef& surgical_cut;
  const DamageDef& execution_cut;
  const DamageDef& electrical;
  // CE_BodyPartGroupDefOf.CoveredByNaturalArmor, LeftArm, RightArm and
  // LeftShoulder, and BodyPartGroupDefOf.FullHead.
  const BodyPartGroupDef& covered_by_natural_armor;
  const BodyPartGroupDef& left_arm;
  const BodyPartGroupDef& right_arm;
  const BodyPartGroupDef& left_shoulder;
  const BodyPartGroupDef& full_head;
  // BodyPartTagDefOf.ManipulationLimbCore, ManipulationLimbSegment and
  // ConsciousnessSource, and CE_BodyPartTagDefOf.OutsideSquishy.
  const BodyPartTagDef& manipulation_limb_core;
  const BodyPartTagDef& manipulation_limb_segment;
  const BodyPartTagDef& consciousness_source;
  const BodyPartTagDef& outside_squishy;
  // StuffCategoryDefOf.Fabric and Leathery (ArmorUtilityCE.softStuffs).
  const StuffCategoryDef& fabric;
  const StuffCategoryDef& leathery;
  // BodyPartDefOf.Head, Torso and Eye, and CE_BodyPartDefOf.Neck.
  const BodyPartDef& head;
  const BodyPartDef& torso;
  const BodyPartDef& eye;
  const BodyPartDef& neck;
};

// Verb_MeleeAttackCE.ArmorPenetrationSharp and ArmorPenetrationBlunt of a
// melee verb of the caster.
float melee_armor_penetration(const World& world, const Pawn& caster, const detail::VerbDefinition& definition,
                              bool sharp);

// Verb_MeleeAttackCE.TryCastShot.
bool try_cast_shot_melee(World& world, Pawn& caster, VerbRef ref);

// Verb_ShootCEOneUse.SelfConsume: the weapon is destroyed (unless
// destroy_weapon is false: its drop spawns it, see
// combat::notify_equipment_removed); a shooter with
// CompInventory that is not on an OpportunisticAttack job equips its next
// carried weapon of the same def (CompInventory.TrySwitchToWeapon), else the
// next viable one (SwitchToNextViableWeapon), both after stopping its jobs.
// Its TryCastShot and its Notify_EquipmentLost call it.
void self_consume(World& world, const Thing& caster, const detail::VerbDefinition& definition,
                  bool destroy_weapon = true);

// ArmorUtilityCE.GetAfterArmorDamage: the DamageInfo the armor lets through
// to the hit part, with the outs the transpiled DamageWorker_AddInjury reads.
struct AfterArmor {
  DamageInfo dinfo;
  bool armor_deflected = false;
  bool armor_reduced = false;
  bool shield_absorbed = false;
};
AfterArmor get_after_armor_damage(World& world, const DamageInfo& original, Pawn& pawn, const BodyPartRecord& hit_part,
                                  Rand& rand);

// ArmorUtilityCE.ApplyParryDamage: a blow at the defender parried onto the
// parrying thing (its weapon, its shield or the defender itself); the blow's
// hit part is one of the defender's.
void apply_parry_damage(World& world, DamageInfo dinfo, Thing& parry_thing, const Pawn& defender, Rand& rand);

// ApparelProperties.CoversBodyPart (ce_armor.cpp).
bool covers_body_part(const Thing& apparel, const BodyPartRecord& part);

// ArmorUtilityCE.GetFirstOuterPart.
const BodyPartRecord* first_outer_part(const BodyPartRecord* part);

// DamageWorker_AddInjury.ApplyToPawn with its subclasses' ChooseHitPart and
// ApplySpecialEffectsToPart and Combat Extended's patches on them
// (HarmonyCE.Harmony_DamageWorker_AddInjury_ApplyDamageToPart, the
// Patch_CheckDuplicateDamageToOuterParts family, Patch_ShouldReduceDamageToPreservePart).
void apply_to_pawn(World& world, Pawn& pawn, const DamageInfo& dinfo, health::DamageResult& result, Rand& rand);

// CombatExtended.SecondaryDamage.GetDinfo(primaryDinfo).
DamageInfo secondary_dinfo(const SecondaryDamage& secondary, const DamageInfo& primary);

// CE_Utility.IsCrouching: a humanlike, not downed, doing a job whose def's
// JobDefExtensionCE says it crouches.
bool is_crouching(const Pawn& pawn);

// Verb.ApparelPreventsShooting under Combat Extended (Apparel_Shield's
// AllowVerbCast and CompShield_PatchCompAllowVerbCast).
bool apparel_prevents_shooting(const Pawn& pawn, const VerbProperties& properties);

// ---- Shooting ------------------------------------------------------------------

// The defs Combat Extended's shooting reads by name beyond stats::StatDefOf
// and CeDefOf: CE_StatDefOf's, PawnCapacityDefOf.Sight and Hearing and
// JobDefOf.Hunt, resolved once per pack (DataPack::derived) and asked for only
// under the Combat Extended ruleset: a vanilla pack has none of the CE stats.
struct CeDefs {
  explicit CeDefs(const DataPack& pack);

  const StatDef& aiming_accuracy;
  const StatDef& sights_efficiency;
  const StatDef& sway_factor;
  const StatDef& shot_spread;
  const StatDef& recoil;
  const StatDef& burst_shot_count;
  const StatDef& recoil_multiplier;
  const StatDef& night_vision_efficiency;
  const PawnCapacityDef& sight;
  const PawnCapacityDef& hearing;
  const JobDef& hunt;

  static const CeDefs& of(const DataPack& pack);
};

// ---- Verb_LaunchProjectileCE and Verb_ShootCE (ce_shooting.cpp) ----------------

// The Verse.Verb members the CE verbs override, each for a definition whose
// properties are a CE launch verb's.
//
// The last test of Verb_LaunchProjectileCE.Available, whose melee threat rule
// is Verb_LaunchProjectile's (detail::available runs both): a projectile the
// verb allows (disallowedProjectileDefs). Verb_ShootCE.Available adds
// CompAmmoUser's reload check, which is the ce-ammo slice's.
bool allows_projectile(const detail::VerbDefinition& definition);
// Verb_LaunchProjectileCE.Projectile with Verb_ShootCE's override: the
// projectile a CE launch verb fires (the loaded round's for a Verb_ShootCE
// whose weapon has one), which CE's Harmony_VerbUtility makes
// VerbUtility.GetProjectile answer for it.
const ThingDef* verb_projectile(const detail::VerbDefinition& definition);
// Verb_ShootCE.Available's reload check: the shooter attacks (its job is
// AttackStatic, or the verb warms up) with a weapon whose CompAmmoUser cannot
// fire now. Available refuses then, and where the game's rules ask
// (Pawn.TryGetAttackVerb, Verb.TryCastNextBurstShot) the refusal starts the
// reload and resets the retarget (start_attack_reload).
bool needs_reload_to_attack(const World& world, const Thing& caster, const detail::VerbDefinition& definition);
void start_attack_reload(World& world, Thing& caster, const detail::VerbDefinition& definition);
// Combat Extended's Harmony_Verb_TryStartCastOn (CheckReload), which runs in
// Verb.TryStartCastOn before CausesTimeSlowdown for a Verb_ShootCE: a pawn
// with CompTacticalManager answers through the manager's TryStartCastChecks
// (the listener's ce_try_start_cast_checks, CE's tactical AI in ai); any
// other caster (a turret) whose weapon's CompAmmoUser has a magazine and no
// rounds starts the reload (CompAmmoUser.TryStartReload), and the cast does
// not start (false).
bool try_start_cast_reload_check(World& world, Thing& caster, const detail::VerbDefinition& definition,
                                 LocalTarget cast_target, LocalTarget destination);
// ProjectileCE.RayCast for local LaserBeamCE shots.
struct CeLaunchParams;
void ray_cast(World& world, Thing& projectile, const CeLaunchParams& params, float range, float spread_degrees,
              Rand& rand);

// The range, warmupTime and recoilAmount of a CE verb's properties as its
// gun's BipodComp assigned them to the gun's primary verb
// (BipodComp.AssignVerbProps, ce_bipod.cpp), else the def's.
float verb_props_range(const detail::VerbDefinition& definition);
float verb_props_warmup_time(const detail::VerbDefinition& definition);
float verb_props_recoil_amount(const detail::VerbDefinition& definition);
// Verb_LaunchProjectileCE.EffectiveRange and WarmupTime.
float effective_range(const World& world, const Thing& caster, const detail::VerbDefinition& definition);
float warmup_time(const World& world, const detail::VerbDefinition& definition);
// Verb_ShootCE.ShotsPerBurst for the weapon's fire mode (Verb_LaunchProjectileCE's
// for a verb that is no Verb_ShootCE).
int shots_per_burst(const World& world, const detail::VerbDefinition& definition);
// Verb.TryFindShootLineFromTo, which Harmony_Verb_LaunchProjectileCE reroutes
// to TryFindCEShootLineFromTo: the line, or the game's fallback line with
// false. target_pos is the out parameter targetPos, the point the cast aims
// at (a pawn's TrueCenter, a cell's centre).
bool try_find_shoot_line(const World& world, const Thing& caster, const detail::VerbDefinition& definition,
                         Cell root, LocalTarget target, ShootLine& line, Vector3& target_pos);
// Verb_ShootCE.CanHitTargetFrom over Verb_LaunchProjectileCE.CanHitTargetFrom.
bool can_hit_target_from(const World& world, const Thing& caster, const detail::VerbDefinition& definition, Cell root,
                         LocalTarget target);
// Verb_ShootCE.WarmupComplete (the aimed shot's second warmup) over
// Verb_LaunchProjectileCE.WarmupComplete and Verse.Verb's.
void warmup_complete(World& world, Thing& caster, const detail::VerbDefinition& definition);
// Verb_ShootCE.TryCastShot over Verb_LaunchProjectileCE.TryCastShot, with
// Verb_ShootCEOneUse's SelfConsume.
bool try_cast_shot(World& world, Thing& caster, const detail::VerbDefinition& definition);
// Verb_LaunchProjectileCE.Reset after Verse.Verb's: resetRetarget.
void reset(VerbInstance& verb);
// Verb_ShootCE.VerbTickCE, which Harmony_VerbTracker_Modify_VerbsTick runs
// after each CE verb's VerbTick, every tick, bursting or not.
void verb_tick_ce(World& world, Thing& caster, VerbRef ref);
// Verb_LaunchProjectileCE.TryStartCastOn after a cast the base started: an
// aimed repeat shortens the warmup (RecalculateWarmupTicks).
void cast_started(World& world, Thing& caster, const detail::VerbDefinition& definition);
// Throws std::logic_error unless casting the CE verb is ported.
void require_supported_cast(const detail::VerbDefinition& definition);

// ---- Building_TurretGunCE (ce_turret.cpp) --------------------------------------

// Whether the turret is a Building_TurretGunCE.
bool is_ce_turret(const Building& turret);
// Building_TurretGunCE.Tick with its base's comps. Its BurstComplete is
// Building_TurretGun's (detail::burst_complete) less the ammunition check.
void turret_tick(World& world, Building& turret);

// Building_TurretGunCE's ammunition parts (ce_turret.cpp): the turret's state,
// its Projectile (the loaded round's, else the gun's defaultProjectile),
// TryOrderReload, BurstComplete's empty magazine check.
TurretState& turret_state_of(Building& turret);
const ThingDef* turret_projectile(const Building& turret);
void turret_try_order_reload(World& world, Building& turret, bool forced);
void turret_burst_complete(World& world, Building& turret);

// ---- Ammunition (ce_ammo.cpp, ce_inventory.cpp) ----------------------------------

// Settings.secondsAfterFightToOpportunisticReload (5) in ticks
// (GenTicks.TicksPerRealSecond, 60): a turret's auto reload delay.
constexpr int kOpportunisticReloadDelayTicks = 5 * 60;

// CE_JobDefOf's reload, equip and opportunistic attack jobs and JobDefOf's
// Hunt and AttackStatic, which the ammunition rules compare against, resolved
// once per pack (DataPack::derived) and asked for only under the Combat
// Extended ruleset.
struct CeAmmoDefOf {
  explicit CeAmmoDefOf(const DataPack& pack);
  static const CeAmmoDefOf& of(const DataPack& pack);

  const JobDef& reload_weapon;
  const JobDef& reload_turret;
  const JobDef& equip_from_inventory;
  const JobDef& opportunistic_attack;
  const JobDef& hunt;
  const JobDef& attack_static;
};

// ThingOwner.Remove from a pawn's inventory (the thing is not destroyed),
// with the update.
void inventory_remove(World& world, Pawn& pawn, Thing& item);

// The weapon tags CompAmmoUser and CompInventory read: whether the def has
// the tag, and NoSwitch, which CompUnderBarrel.Initialize also adds to the
// def of every gun with an under-barrel launcher once one is made (the gun
// being asked about is one).
bool has_weapon_tag(const ThingDef& def, std::string_view tag);
bool no_switch(const ThingDef& def);

// ---- ProjectileCE (ce_projectile.cpp) -------------------------------------------

// The thing's ProjectileCeState; throws std::logic_error for any other thing.
ProjectileCeState& state_of(Thing& projectile);
const ProjectileCeState& state_of(const Thing& projectile);

}  // namespace rwsim::combat::ce
