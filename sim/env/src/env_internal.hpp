#pragma once

// Reads of pawn state that several env builders share: the health summary,
// the overall armor, the primary weapon's stat row, shields, carried drugs,
// the down model, the psychic state, drug highs, shield bubbles and
// invisibility. Each reads live state and writes nothing.

#include <span>
#include <string_view>
#include <vector>

#include "rwsim/combat/ce_armor.hpp"
#include "rwsim/env/context.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim::env::detail {

float stat_value(const World& world, const Thing& thing, const StatDef& stat);
float stat_value(const World& world, const Thing& thing, std::string_view stat);

struct HealthSummary {
  float summary_health = 1.0f;
  float pain = 0.0f;
  float consciousness = 1.0f;
  float moving = 1.0f;
  float manipulation = 1.0f;
  float sight = 1.0f;
  float bleed_rate = 0.0f;
  // HediffSet.TicksUntilDeathDueToBloodLoss; -1 when not bleeding to death.
  int ticks_to_death_by_blood_loss = -1;
};
HealthSummary health_summary(const World& world, const Pawn& pawn);

// The overall armor of RimWorld.ITab_Pawn_Gear.TryDrawOverallArmor for an
// armor stat (ArmorRating_Sharp, _Blunt, _Heat): over every body part, the
// chance a layer (the pawn's own rating, then each apparel covering the part)
// stops a hit, each rating halved and clamped to [0, 1], weighted by the
// part's absolute coverage, doubled and clamped to [0, 2]. Under Combat
// Extended the gear tab is CombatExtended.ITab_Inventory, whose overall armor
// armor_of reads instead (combat::ce::overall_armor).
float overall_armor(const World& world, const Pawn& pawn, std::string_view stat);
// overall_armor as if the pawn wore the apparel listed instead.
float overall_armor(const World& world, const Pawn& pawn, std::span<Thing* const> apparel, std::string_view stat);

// The expected share of a hit's damage that passes one layer of the armor
// rating with the penetration (ArmorUtility.ApplyArmor: deflected below half
// the effective rating, halved below the full rating, else whole).
float armor_damage_factor(float armor_rating, float armor_penetration);

// The stat row of a pawn's main attack: the primary weapon's primary verb
// when it shoots, else its melee attack.
struct WeaponSummary {
  bool ranged = false;
  float range = 0.0f;
  float min_range = 0.0f;
  int warmup_ticks = 0;
  int cooldown_ticks = 0;
  int burst_shots = 0;
  int burst_interval_ticks = 0;
  float damage = 0.0f;
  float armor_penetration = 0.0f;
  float stopping_power = 0.0f;
  // damage * burst over one warmup, burst and cooldown cycle, per second.
  float ranged_dps = 0.0f;
  // StatDefOf.MeleeDPS and MeleeArmorPenetration of the pawn.
  float melee_dps = 0.0f;
  float melee_armor_penetration = 0.0f;
  float explosion_radius = 0.0f;
  bool can_target_locations = false;
  float accuracy_touch = 0.0f;
  float accuracy_short = 0.0f;
  float accuracy_medium = 0.0f;
  float accuracy_long = 0.0f;
  // The damage def's armor category (DamageDef.armorCategory) as the armor
  // stat it reads; empty for none.
  std::string_view armor_stat;
  // One hit of the main attack: the ranged verb's projectile (damage,
  // armor penetration, damage def), else the melee verb standing for the
  // melee attack (the first, as the Attack's melee slot takes it); no damage
  // without either. Under Combat Extended also both of its penetrations
  // (combat::ce::round_penetration of the loaded round, melee_penetration).
  float hit_damage = 0.0f;
  float hit_armor_penetration = 0.0f;
  const DamageDef* hit_damage_def = nullptr;
  combat::ce::Penetration hit_penetration;
};
// Under Combat Extended the rules CE replaces read CE's: burst_shots is
// Verb_ShootCE.ShotsPerBurst of the gun's fire mode (ranged_dps with it),
// armor_penetration the round's CE penetration of its damage's category
// (combat's verb_info), and melee_armor_penetration that of the melee slot's
// verb (CE's MeleeArmorPenetration stat only displays its tools').
WeaponSummary weapon_summary(World& world, const Pawn& pawn);
WeaponSummary ranged_weapon(World& world, const Pawn& pawn, VerbRef ref, WeaponSummary row = {});
// An independently fired gun or an innate projectile is a threat, never an ordered weapon slot.
std::optional<VerbRef> observed_weapon_verb(const World& world, const Pawn& pawn);

// A pawn's overall armor (overall_armor) for the three armor stats. Under
// Combat Extended the overall armor is ITab_Inventory's average of the parts
// (in mm RHA, MPa and the heat share), which it keeps for the penetration
// model (ce_damage_share).
struct Armor {
  float sharp = 0.0f;
  float blunt = 0.0f;
  float heat = 0.0f;
  std::vector<combat::ce::PartArmor> ce_sharp;
  std::vector<combat::ce::PartArmor> ce_blunt;
  std::vector<combat::ce::PartArmor> ce_heat;

  // The rating of an armor stat by name; 0 for another name.
  float of(std::string_view stat) const;
  // Under Combat Extended, the parts of an armor stat by name; null for
  // another name.
  const std::vector<combat::ce::PartArmor>* ce_parts(std::string_view stat) const;
};
Armor armor_of(const World& world, const Pawn& pawn);
// armor_of as if the pawn wore the apparel listed instead (schema v12's gear
// deltas).
Armor armor_of(const World& world, const Pawn& pawn, std::span<Thing* const> apparel);

// The env's model of the share of a hit's damage Combat Extended's armor
// lets through (schema v3_ce's penetration fields, and under CE the DPS after
// armor and the down model): over the parts, weighted by their coverage, a
// sharp or blunt hit keeps ArmorUtilityCE.TryPenetrateArmor's damage
// multiplier against the part's summed rating (none of a sharp hit the
// rating exceeds: it is deflected), an ambient hit (heat, electric:
// DamageDefExtensionCE.isAmbientDamage) GetAmbientPostArmorDamage's 1 plus
// the penetration less the rating, clamped to [0, 1]. 1 without a part.
float ce_damage_share(const std::vector<combat::ce::PartArmor>& parts, float penetration, bool sharp, bool ambient);
// The share for a hit of the damage def with the penetration against the
// victim's armor: armor_damage_factor against the overall rating of the
// def's armor category, under Combat Extended ce_damage_share of its parts.
float hit_damage_share(const World& world, const DamageDef* damage, float penetration, const Armor& victim);

// The pawn's flight: MentalState_PanicFlee, or a Flee or FleeAndCower job.
bool fleeing(const Pawn& pawn);
// Live CompShield state backed by the pawn's own def or currently worn apparel.
const ShieldState* live_shield(const Pawn& pawn);
// CompShield energy over its maximum (EnergyMax), 0 without a shield belt.
float shield_fraction(const World& world, const Pawn& pawn);
// Carried things whose CompProperties_Drug marks a combat enhancing drug.
int carried_combat_drugs(const Pawn& pawn);
// Medicine in the pawn's inventory (ThingDef.IsMedicine), the stacks'
// counts summed: what HealthAIUtility.FindBestMedicine searches for a field
// tend; and the highest MedicalPotency among it, 0 without.
int carried_medicine(const Pawn& pawn);
float best_carried_medicine_potency(const World& world, const Pawn& pawn);
// The stance's remaining ticks by kind: warmup and cooldown.
int warmup_ticks_left(const Pawn& pawn);
int cooldown_ticks_left(const Pawn& pawn);
// The burst shots left of the verb the pawn is casting (its stance's verb).
int burst_shots_left(const Pawn& pawn);
// The thing the pawn's stance or current job aims at, null for none.
const Thing* aim_target(const Pawn& pawn);
bool intent_visible(const DecisionContext& ctx, const Participant* mate);
// A visible aim takes priority over a shared attack order.
const Thing* teammate_target(const DecisionContext& ctx, const Pawn& mate);

// Whether a turret shoots now: Building_TurretGun.Tick's gates (Active, manned
// when it has a CompMannable, not stunned, spawned) and ammunition availability.
bool turret_can_fire(const World& world, const Building& turret);

// The ground cell of a target, invalid for an invalid one.
Cell target_cell(const LocalTarget& target);

// The env's down model, schema v2's shots_to_down: the hits of the
// attacker's main attack that bring the victim to pain shock
// (Pawn_HealthTracker.InPainShock: PainTotal at least PainShockThreshold).
// One hit's damage after the victim's overall armor of its category
// (armor_damage_factor, as the DPS after armor) adds, as an injury of the
// damage def's hediff, its InjuryProps.painPerSeverity over the victim's
// HealthScale times the product of the pain factors HediffSet.CalculatePain
// applies (the hediffs', the active genes', the traits'). A shield belt that
// absorbs the hit's damage (ranged or explosive damage, the belt not
// resetting) takes whole hits first: as many as its energy pays for at the
// damage times energyLossPerDamage, and the hit that breaks it. 0 for a
// victim already in pain shock (or downed), kMaxShotsToDown for an attack
// that cannot bring it there (no damage, a damage def without pain, a victim
// that ignores pain shock or feels no pain).
inline constexpr int kMaxShotsToDown = 100;
int shots_to_down(const World& world, const WeaponSummary& attacker, const Pawn& victim, const Armor& victim_armor);

// The longest time left of the pawn's timed conditions (hediffs with a
// HediffComp_Disappears: the psycasts' Painblock, Focus, Invisibility,
// Burden, blinding and vertigo), split by whether the game marks the hediff
// bad (HediffDef.isBad): ticksToDisappear; 0 without one.
struct EffectTicks {
  int buff = 0;
  int debuff = 0;
};
EffectTicks effect_ticks_left(const Pawn& pawn);
// The pawn's usable things whose user-side checks pass now (usable.hpp's
// usable_ready), schema v2's ready_abilities_count.
int ready_usables(World& world, Pawn& pawn);

// In a berserk mental state: MentalState_Berserk or a subclass (the
// Berserk and BerserkPulse psycasts', a mood break's, the warcall's).
bool berserk(const Pawn& pawn);

// A pawn's psychic state as schema v2 shows it: the psylink level
// (PawnUtility.GetPsylinkLevel), with a psylink the psyfocus
// (CurrentPsyfocus) and PsychicEntropyMax, the neural heat relative to it
// (EntropyRelativeValue, above 1 over the limit), and the PsychicSensitivity
// stat of a pawn with a psychic entropy tracker (a flesh pawn); 0 where the
// pawn has none of these.
struct Psychic {
  int psylink_level = 0;
  float psyfocus = 0.0f;
  float entropy_fraction = 0.0f;
  float max_entropy = 0.0f;
  float sensitivity = 0.0f;
};
Psychic psychic(const World& world, const Pawn& pawn);


// The projectile interceptors (CompProjectileInterceptor) that stop ground
// shots and are active, whose radius holds the pawn's cell centre (the
// test CheckIntercept makes for a shot fired from inside):
//   any: one covers the pawn;
//   friendly: one stops the shots the pawn's enemies fire into it from
//     outside (a factionless bubble, as the deployed low-shield and
//     skipshield are, or one of a faction the pawn is not hostile to);
//   hostile: one stops the pawn's own shots leaving it
//     (interceptOutgoingProjectiles, as the skipshield's, from a factionless
//     bubble or one of a faction the pawn is hostile to).
struct ShieldCover {
  bool any = false;
  bool friendly = false;
  bool hostile = false;
};
ShieldCover shield_cover(const World& world, const Pawn& pawn);

}  // namespace rwsim::env::detail
