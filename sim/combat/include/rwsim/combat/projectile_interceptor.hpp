#pragma once

// RimWorld.CompProjectileInterceptor: a shield bubble around a thing (the
// burnout low-shield BroadshieldProjector, the skipshield BulletShieldPsychic,
// a legionary or centurion mechanoid) that stops projectiles crossing its
// outline. Its state is Thing::interceptor (combat/combat_state.hpp), which
// world's make_thing makes; the map lists the things that carry one
// (ThingRequestGroup.ProjectileInterceptor), and every projectile's flight asks
// each of them before its free intercept checks (Projectile.CheckForFreeInterceptBetween).

#include "rwsim/core/rng.hpp"
#include "rwsim/core/types.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim {
struct CompProperties_ProjectileInterceptor;
struct DamageInfo;
struct Projectile;
struct Thing;
}  // namespace rwsim

namespace rwsim::combat {

// The thing's CompProperties_ProjectileInterceptor; throws std::logic_error for
// a thing without the comp, and for a comp of a subclass the sim does not
// model (Odyssey's CompGravshipShieldGenerator).
const CompProperties_ProjectileInterceptor& interceptor_props(const Thing& thing);

// CompProjectileInterceptor.HitPointsMax: maxHitPointsOverride, else the
// properties' hitPoints (-1 for a shield without hit points).
int interceptor_hit_points_max(const Thing& thing);
// OnCooldown: within cooldownTicks of the last interception.
bool interceptor_on_cooldown(const World& world, const Thing& thing);
// Charging: a charge cycle started before this tick.
bool interceptor_charging(const World& world, const Thing& thing);
// ChargingTicksLeft: until the charge cycle ends, 0 without one.
int interceptor_charging_ticks_left(const World& world, const Thing& thing);
// RemainingTicks: activatedTick + activeDuration - TicksGame.
int interceptor_remaining_ticks(const World& world, const Thing& thing);

// CompProjectileInterceptor.Active: not on cooldown, not charging, not
// disarmed (its StunHandler), not shut down, hit points not at 0 and the
// thing spawned; an activated shield within its active duration; a
// CompCanBeDormant awake. A pawn parent's mech charging and self-shutdown
// need the energy need, which is out of scope, so neither ever holds.
bool interceptor_active(const World& world, const Thing& thing);

// CompProjectileInterceptor.InterceptsProjectile: by the ground and air
// flags and whether the projectile flies overhead.
bool intercepts_projectile(const CompProperties_ProjectileInterceptor& props, const Projectile& projectile);
bool intercepts_projectile(const CompProperties_ProjectileInterceptor& props, const ThingDef& projectile_def);

// CompProjectileInterceptor.CheckIntercept for the flight from last to next
// (exact positions): false when next lies beyond radius +
// SpeedTilesPerTick + 0.1 of the thing's cell centre, the shield is not
// active or does not take the projectile, the projectile has no launcher
// (unless interceptNonHostileProjectiles), the shield has a faction the
// launcher is not hostile to, the projectile was fired from inside the
// radius and the shield lets outgoing projectiles pass, or the segment does
// not cross the outline (GenGeo.IntersectLineCircleOutline). Otherwise the
// interception is recorded (lastInterceptTicks), an EMP projectile (its
// damage def or an extra damage) disarms a shield with
// disarmedByEmpForTicks, a shield with hit points loses the projectile's
// DamageAmount (at 0 it starts charging and BreakShieldHitpoints stuns it by
// the projectile's damage def), and the result is true. The two DamageInfos
// it makes draw their angles from rand, the projectile's impact stream (the
// effecters' fleck draws are left out).
bool check_intercept(World& world, Thing& thing, Projectile& projectile, Vector3 last_exact_pos,
                     Vector3 new_exact_pos, Rand& rand);

// CompProjectileInterceptor.BreakShieldEmp: the comp's StunHandler hears the
// damage at disarmedByEmpForTicks / 30 (the shield break effecter and the EMP
// lines drawn when it was active are visual). BreakShieldHitpoints: the
// StunHandler hears the damage as it is (its effecter is visual).
void break_shield_emp(World& world, Thing& thing, DamageInfo dinfo);
void break_shield_hitpoints(World& world, Thing& thing, const DamageInfo& dinfo);

// CompProjectileInterceptor.CompTick: hit points restored after a charge
// (all at once with hitPointsRestoreInstantlyAfterCharge) and one more every
// rechargeHitPointsIntervalTicks hash ticks while not charging; an
// activated shield starts charging when its active duration ends; a charge
// interval moves on to the next cycle; the StunHandler ticks.
void interceptor_comp_tick(World& world, Thing& thing);

// CompProjectileInterceptor.PostPreApplyDamage: EMP damage disarms a shield
// with disarmedByEmpForTicks (BreakShieldEmp: its StunHandler hears the damage
// with the amount disarmedByEmpForTicks / 30). It absorbs nothing.
void interceptor_post_pre_apply_damage(World& world, Thing& thing, const DamageInfo& dinfo);

// CompProjectileInterceptor.Activate and Deactivate: an activated shield's
// active duration starts now; or it ends now and a charge cycle starts.
void interceptor_activate(World& world, Thing& thing);
void interceptor_deactivate(World& world, Thing& thing);

}  // namespace rwsim::combat
