#pragma once

// DamageWorker_AddInjury and its subclasses (Verse.DamageWorker_AddInjury,
// _Bite, _Blunt, _Cut, _Frostbite, _Nerve, _Scratch, _Stab) where both
// rulesets run the game's code: the members Combat Extended leaves alone
// (ApplyToPawn with ApplySmallPawnDamagePropagation, GetExactPartFromDamageInfo
// with ChooseHitPart, FinalizeAndAddInjury, CheckDuplicateDamageToOuterParts,
// IsHeadshot) and the parts of the members it patches that run unchanged
// around its patches. damage.cpp builds the game's ApplyDamageToPart and
// ApplySpecialEffectsToPart from them, ce_damage.cpp Combat Extended's
// (Harmony_DamageWorker_AddInjury.cs). A worker is the def whose
// DamageWorker applies the hit (DamageWorker.def): an armor layer may turn
// the hit's damage type into Blunt, never its worker, which keeps reading
// its own def's fields.

#include <cstddef>
#include <vector>

#include "rwsim/core/rng.hpp"
#include "rwsim/data/def_fwd.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/world/damage_info.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim::combat::add_injury {

// DamageInfo.HitPart; null for none.
const BodyPartRecord* hit_part_of(const Pawn& pawn, const DamageInfo& dinfo);

// DamageWorker_AddInjury.ApplyDamageToPart under a ruleset, for one share of
// the hit (dinfo.amount).
using ApplyDamageToPart = void (*)(World& world, Pawn& pawn, const DamageDef& worker, DamageInfo dinfo,
                                   health::DamageResult& result, Rand& rand);

// DamageWorker_AddInjury.ApplyToPawn: ApplyAllDamage's loop, the shares of a
// spreading hit of minDamageToFragment or more, else the one hit and
// ApplySmallPawnDamagePropagation (a hit of 10 or more on a pawn of health
// scale 0.5 or less hits the last part's parent again), each share through
// the ruleset's ApplyDamageToPart. The wounded sound and effecters, the
// headshot mote and record and the deflection effecter are presentation.
void apply_to_pawn(World& world, Pawn& pawn, const DamageInfo& dinfo, health::DamageResult& result, Rand& rand,
                   ApplyDamageToPart apply_damage_to_part);

// DamageWorker_AddInjury.GetExactPartFromDamageInfo: the hit's own part while
// it is not missing, else none; without one, ChooseHitPart with the
// subclasses' overrides: an outside part for a bite, a blunt hit, a cut and a
// scratch, and a stab's forced inner part (DamageWorker_Stab.ChooseHitPart).
// Health draws the parts on its own stream; the stab's chance is drawn here.
const BodyPartRecord* get_exact_part_from_damage_info(World& world, Pawn& pawn, const DamageDef& worker,
                                                      const DamageInfo& dinfo, Rand& rand);

// DamageWorker_AddInjury.IsHeadshot: a ranged damage type on a part of the
// FullHead group.
bool is_headshot(const World& world, const Pawn& pawn, const DamageInfo& dinfo);

// A detached injury of the hit's damage type on the part, with the sources
// FinalizeAndAddInjury, CheckDuplicateDamageToOuterParts and
// CE_Utility.DamageOutsideSquishy give it (the weapon and its body part group).
HediffRecord make_injury(World& world, Pawn& pawn, const DamageInfo& dinfo, const BodyPartRecord& part);

// DamageWorker_AddInjury.FinalizeAndAddInjury(pawn, injury, dinfo, result):
// HediffComp_GetsPermanent.PreFinalizeInjury, the injury added, the damage
// dealt (the severity up to the part's health before it) and the worker's
// additionalHediffsThisPart while the part stands. Difficulty.allowInstantKillChance
// is 1 on every preset (Difficulty.CopyFrom), so the colonist's instant kill
// protection never runs and draws nothing. Returns the damage dealt.
float finalize_injury(World& world, Pawn& pawn, const DamageDef& worker, HediffRecord injury, const DamageInfo& dinfo,
                      health::DamageResult& result);

// DamageWorker_AddInjury.FinalizeAndAddInjury(pawn, totalDamage, dinfo, result):
// nothing on a missing part, else an injury of the damage on the hit part at
// the total. Returns the damage dealt.
float finalize_and_add_injury(World& world, Pawn& pawn, const DamageDef& worker, float total_damage,
                              const DamageInfo& dinfo, health::DamageResult& result);

// DamageWorker_AddInjury.CheckDuplicateDamageToOuterParts: a spreading hit of
// a type that harms every layer on an inside part wounds each standing parent
// with coverage, up to the first outside one, by the total (at least 1).
void check_duplicate_damage_to_outer_parts(World& world, Pawn& pawn, const DamageDef& worker, const DamageInfo& dinfo,
                                           float total_damage, health::DamageResult& result);

// The hit part and its ancestors up to the first outside one, the chain a
// cut and a scratch on an inside part and every stab wound.
std::vector<const BodyPartRecord*> chain_to_outside(const BodyPartRecord& part);

// DamageWorker_Cut.ApplySpecialEffectsToPart on an inside part: the part
// takes half a share of total / (chain length - 0.5) and each ancestor in the
// chain a whole one.
void cut_inside_part(World& world, Pawn& pawn, const DamageDef& worker, float total_damage, const DamageInfo& dinfo,
                     health::DamageResult& result);

// DamageWorker_Cut.ApplySpecialEffectsToPart's cleave on an outside part:
// extra is RoundRandom(cutExtraTargetsCurve(Rand.Value)), and when it is not
// 0 the cleaved parts are the first extra of the hit part's children, its
// parent and, below a grandparent, the parent's children (missing, inside
// and conceptual parts included, the hit part left out:
// GenCollection.Except), in GenCollection.InRandomOrder (one
// Rand.Range(0, unchosen) per part taken), of which those not conceptual and
// with coverage stay. parts holds them in that order, then the hit part.
struct CleaveTargets {
  int extra = 0;
  std::vector<const BodyPartRecord*> parts;
};
CleaveTargets cut_cleave_targets(const DamageDef& worker, const BodyPartRecord& hit_part, Rand& rand);
// The damage each of the cut's parts takes: total * (1 + cutCleaveBonus) /
// (parts + cutCleaveBonus).
float cut_cleave_damage(const DamageDef& worker, float total_damage, std::size_t parts);

// DamageWorker_Scratch.ApplySpecialEffectsToPart on an inside part: each part
// of the chain takes total / chain length.
void scratch_inside_part(World& world, Pawn& pawn, const DamageDef& worker, float total_damage,
                         const DamageInfo& dinfo, health::DamageResult& result);
// The scratch's second part (GenCollection.RandomElementWithFallback, one
// Rand.Range(0, count) when there is any): one of the hit part's children,
// its parent and, below a grandparent, the parent's other children, that is
// outside, not conceptual and not missing; null when none is.
const BodyPartRecord* scratch_second_part(const Pawn& pawn, const BodyPartRecord& hit_part, Rand& rand);

// DamageWorker_Stab.ApplySpecialEffectsToPart's injuries: the whole total on
// a lone outside part, else 0.75 of it on the outside part of the chain and
// 0.4 on each inside one.
void stab_injuries(World& world, Pawn& pawn, const DamageDef& worker, float total_damage, const DamageInfo& dinfo,
                   health::DamageResult& result);

// DamageWorker_Blunt.ApplySpecialEffectsToPart's inner hit roll:
// Rand.Chance(bluntInnerHitChance), then on a hit the share of the damage it
// takes from the outer part (bluntInnerHitDamageFractionToConvert.RandomInRange).
struct BluntInnerHit {
  bool inner = false;
  float converted = 0.0f;
};
BluntInnerHit blunt_inner_hit(const DamageDef& worker, Rand& rand);
// The inner hit, when rolled, on the last part the blunt hit wounded if that
// is an outside part that is not solid: one of its standing solid inside
// children, picked by TryRandomElementByWeight over coverage on the lazy
// query of HediffSet.GetNotMissingParts (its enumerable path: no draw for one
// bone, a Rand.Range(0, running total + weight) for each later one), takes
// total * converted + total * bluntInnerHitDamageFractionToAdd.RandomInRange.
void blunt_inner_bone(World& world, Pawn& pawn, const DamageDef& worker, float total_damage, BluntInnerHit inner,
                      const DamageInfo& last_info, health::DamageResult& result, Rand& rand);
// The blunt stun after the inner hit, unless the pawn died: a hit whose last
// part is the core part rolls the body curve, one in the branch of a
// consciousness source the head curve, each at total / the core part's max
// health, and a Stun of bluntStunDuration.SecondsToTicks() / 30 follows.
void blunt_stun(World& world, Pawn& pawn, const DamageDef& worker, float total_damage, const DamageInfo& dinfo,
                const BodyPartRecord& last_part, Rand& rand);

// DamageWorker_Nerve's stun after the base effects: a NerveStun of
// NerveStunSecondsFromBodySizeCurve(body size) * 2 times the weapon quality's
// factor on a living pawn that is not a mechanoid and was hurt.
void nerve_stun(World& world, Pawn& pawn, const DamageInfo& dinfo, const health::DamageResult& result);

}  // namespace rwsim::combat::add_injury
