#pragma once

// The combat sub purposes of rng_purpose::kCombat. Each stream is opened with
// the acting thing as its entity and the thing's next combat sub for the tick
// (CombatRngCounter), and draws in the game's order within the call.

#include <cstdint>

#include "rwsim/core/rng.hpp"

namespace rwsim::combat::rng {

// Pawn_MeleeVerbs.ChooseMeleeVerb: the terrain tool chance and the weighted
// pick; entity the pawn.
inline constexpr std::uint16_t kMeleeVerbSelection = rng_purpose::kCombat + 0;
// Verb_MeleeAttack.TryCastShot (hit and dodge rolls) and
// Verb_MeleeAttackDamage.DamageInfosToApply (damage range, DamageInfo
// angles, extra damage chances); entity the attacker.
inline constexpr std::uint16_t kMeleeAttack = rng_purpose::kCombat + 1;
// Thing.TakeDamage and what it causes in combat (armor rolls, the damage
// workers' special effects with DamageWorker_Flame's fire chance and size, the
// hit point RoundRandom of a thing, the igniteChanceByTargetFlammability roll
// and fire size, the blood chance of Pawn.PostApplyDamage); entity the victim.
// Health's own draws (part choice, hediffs) use health's streams.
inline constexpr std::uint16_t kDamageApplication = rng_purpose::kCombat + 2;
// Verb_LaunchProjectile.TryCastShot (forced miss cell, the cover pick, the
// aim, wild miss and cover rolls, the hit flag coin flips) and the
// Projectile.Launch destination offset; entity the caster.
inline constexpr std::uint16_t kProjectileShot = rng_purpose::kCombat + 3;
// Projectile flight and impact (the free intercept rolls, ImpactSomething's
// lying-target roll, shuffle and hit rolls, Bullet.Impact's extra damage
// chances and igniteCellChance, FireArrow's fire size,
// Projectile_DoomsdayRocket's fire explosion cells, Projectile_Explosive's
// single filth chance); entity the projectile.
inline constexpr std::uint16_t kProjectileImpact = rng_purpose::kCombat + 4;
// Explosion.Tick's cells (Explosion.AffectCell's spawn and fire chances and
// fire sizes, DamageWorker.ExplosionAffectCell's cell effecter chance and
// DamageWorker_Flame's fire chance and size, ExplosionDamageThing's angle at
// the centre, GetDamageAmountAt's RoundRandom); entity the explosion.
inline constexpr std::uint16_t kExplosion = rng_purpose::kCombat + 5;
// Fire.TickInterval (smoke and spark draws, TrySpread, DoComplexCalcs with
// DoFireDamage's DamageInfo angles and the random burning thing and apparel)
// and Fire.SpawnSetup's ticksSinceSpread; entity the fire. FireUtility.TryStartFireIn
// and TryAttachFire take the size their caller drew on its own stream.
inline constexpr std::uint16_t kFire = rng_purpose::kCombat + 6;
// Building_TurretGun.TryStartShootSomething: TryFindNewTarget's discarded
// Rand.Value, AttackTargetFinder's weighted pick among the shootable targets
// and turretBurstWarmupTime.RandomInRange (Combat Extended's
// Building_TurretGunCE draws the same without the warmup range); entity the
// turret.
inline constexpr std::uint16_t kTurret = rng_purpose::kCombat + 7;
// Pawn.Notify_UsedVerb's attack sound chance (CurLifeStage.soundAttackChance),
// drawn after every cast that went off; entity the caster.
inline constexpr std::uint16_t kVerbUse = rng_purpose::kCombat + 8;
// CompExplosive.StartWick's wickTicks.RandomInRange; entity the thing with the comp.
inline constexpr std::uint16_t kExplosive = rng_purpose::kCombat + 9;
// Verb_BeatFire.TryCastShot's DamageInfo angle (the constructor's draw for
// its -1 argument); entity the caster.
inline constexpr std::uint16_t kNativeVerb = rng_purpose::kCombat + 10;
// Verb_ShootBeam: CalculatePath's deviations at the warmup's end; each
// TryCastShot's pick among the cell's things, the attach and start fire
// chances and fire sizes, and Verb_ArcSprayIncinerator's spray motion end
// scale; entity the caster.
inline constexpr std::uint16_t kBeam = rng_purpose::kCombat + 11;
// Abilities: Ability.Activate's cooldown (cooldownTicksRange.RandomInRange in
// PreActivate) and the effect comps' draws on the caster's side (a duration
// override's RandomInRange), and Ability.CooldownTick's next cooldown for a
// charge; entity the caster.
inline constexpr std::uint16_t kAbility = rng_purpose::kCombat + 12;
// CompAIUsablePack.CompTick's Rand.Value against ChanceToUse; entity the pack.
inline constexpr std::uint16_t kAiUsablePack = rng_purpose::kCombat + 13;
// PawnFlyer.RespawnPawn's stunDurationTicksRange.RandomInRange (no vanilla
// flyer stuns: PawnFlyer's range is zero and draws nothing); entity the flyer.
inline constexpr std::uint16_t kPawnFlyer = rng_purpose::kCombat + 14;
// Combat Extended's Verb_LaunchProjectileCE.TryCastShot: each pellet's
// ShiftTarget (the burst's range estimate, the circular aim error, the lead
// error, the recoil ranges and the spread) and ProjectileCE.Launch's
// RandomInRange of the ballistic coefficient, mass and diameter (no draw for
// a fixed range); entity the caster.
inline constexpr std::uint16_t kCeShot = rng_purpose::kCombat + 15;
// Verb_LaunchProjectileCE.WarmupComplete's attack taunt chance; entity the caster.
inline constexpr std::uint16_t kCeWarmup = rng_purpose::kCombat + 16;
// ProjectileCE's flight and impact: CheckIntercept's EMP, secondary damage and
// hit point rolls with its DamageInfo angles, a negative yaw's DamageInfo
// angle, BulletCE.Impact's secondary and extra damage chances and the
// pre-explosion spawn roll; entity the projectile. A plant's hit chance is
// Rand.ChanceSeeded by the tick and the plant (SeededRand), not a stream draw.
inline constexpr std::uint16_t kCeProjectile = rng_purpose::kCombat + 17;
// Combat Extended's CompSuppressable: AddSuppression's suppressed taunt chance
// and CompTickInterval's mental break chance with the RandomElement pick of
// the break; entity the suppressed pawn.
inline constexpr std::uint16_t kCeSuppression = rng_purpose::kCombat + 18;
// Combat Extended's CompFragments.FragRoutine, one stream a batch: for each
// fragment its elevation and bearing (RandomInRange), ProjectileCE.Launch's
// RandomInRange of the ballistic coefficient, mass and diameter, and
// castShadow's Rand.Value; entity the thing whose explosion threw them. Each
// fragment's flight draws on its own kCeProjectile stream.
inline constexpr std::uint16_t kCeFragments = rng_purpose::kCombat + 19;
// Combat Extended's black smoke: RimWorld.Gas.SpawnSetup's expiry and
// rotation speed, Smoke.TickInterval's ash chance and
// CalcSpreadToAdjacentCells' InRandomOrder; entity the smoke (the game draws
// the spread on the thread pool, racing on Verse.Rand).
inline constexpr std::uint16_t kCeSmoke = rng_purpose::kCombat + 20;
// Combat Extended's AmmoThing: PreApplyDamage's cook-off count range,
// TickInterval's cook-off chances and TryDetonate's chance with the blast's
// own draws; entity the stack.
inline constexpr std::uint16_t kCeCookOff = rng_purpose::kCombat + 21;

// Building_Battery.Tick: the explosion cell and radius.
inline constexpr std::uint16_t kBatteryExplosion = rng_purpose::kCombat + 22;

// Hediff_DeathRefusal's AI warmup, drawn once per death.
inline constexpr std::uint16_t kDeathRefusal = rng_purpose::kCombat + 23;

// SimpleSidearms.MiscUtils.shouldDrop on a defensive weapon switch.
inline constexpr std::uint16_t kSidearmFumble = rng_purpose::kCombat + 24;

}  // namespace rwsim::combat::rng
