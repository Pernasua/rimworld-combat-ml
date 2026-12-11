// DamageWorker_AddInjury.ApplyToPawn and its subclasses' ChooseHitPart and
// ApplySpecialEffectsToPart (Verse.DamageWorker_AddInjury, _Bite, _Blunt,
// _Cut, _Frostbite, _Nerve, _Scratch, _Stab) as Combat Extended runs them
// (CE 1.6.7.4.0, Harmony/Harmony_DamageWorker_AddInjury.cs): the armor step
// is ArmorUtilityCE.GetAfterArmorDamage, a cut's cleaved parts, a scratch's
// second part and a blunt hit's parents each meet the armor too, a squishy
// outside part passes its overkill to its parent, no damage is reduced to
// preserve a part, and a projectile's secondary damage follows its hit. What
// CE leaves as the game has it is add_injury.hpp's, which the game's own
// workers in damage.cpp share.

#include <algorithm>
#include <string>
#include <utility>

#include "add_injury.hpp"
#include "ce_internal.hpp"
#include "rwsim/combat/combat.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/body_defs.hpp"
#include "rwsim/data/ce_defs.hpp"
#include "rwsim/data/damage_defs.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/stats/stat_def_of.hpp"
#include "rwsim/world/stat_source.hpp"

namespace rwsim::combat::ce {
namespace {

using add_injury::finalize_and_add_injury;
using add_injury::hit_part_of;

// SecondaryDamage.SecExplosionPenPerDmg: 2 times
// AmmoUtility.ExplosiveArmorPenetrationMultiplier (0.4).
constexpr float kSecondaryExplosionPenPerDamage = 2.0f * 0.4f;

// CE_Utility.DamageOutsideSquishy: a hit on an outside part tagged
// OutsideSquishy (an eye, a nose, a jaw) whose damage went past the part's
// health before the hit wounds its parent too, by the overkill's share.
void damage_outside_squishy(World& world, Pawn& pawn, const DamageDef& worker, DamageInfo dinfo, float total_damage,
                            health::DamageResult& result) {
  const CeDefOf& defs = CeDefOf::of(world.pack());
  const BodyPartRecord& hit_part = *hit_part_of(pawn, dinfo);
  if (hit_part.depth != BodyPartDepth::Outside || dinfo.def == &defs.surgical_cut || dinfo.def == &defs.execution_cut ||
      std::ranges::find(hit_part.def->tags, &defs.outside_squishy) == hit_part.def->tags.end()) {
    return;
  }
  const BodyPartRecord* parent = hit_part.parent;
  if (parent == nullptr) return;
  const float hit_part_health = world.ce_combat.last_hit_part_health;
  if (hit_part_health > total_damage) return;
  dinfo.hit_part = parent->index;
  if (health::get_part_health(pawn, parent) <= 0.0f || parent->coverage_abs <= 0.0f) return;
  HediffRecord injury = add_injury::make_injury(world, pawn, dinfo, *parent);
  float severity = total_damage - hit_part_health * hit_part_health / total_damage;
  health::hediff_severity_set(world, pawn, injury, severity);
  if (injury.severity <= 0.0f) health::hediff_severity_set(world, pawn, injury, 1.0f);
  add_injury::finalize_injury(world, pawn, worker, std::move(injury), dinfo, result);
}

// DamageWorker_AddInjury.CheckDuplicateDamageToOuterParts, after Combat
// Extended's prefix (DamageOutsideSquishy).
void check_duplicate_damage_to_outer_parts(World& world, Pawn& pawn, const DamageDef& worker, const DamageInfo& dinfo,
                                           float total_damage, health::DamageResult& result) {
  damage_outside_squishy(world, pawn, worker, dinfo, total_damage, result);
  add_injury::check_duplicate_damage_to_outer_parts(world, pawn, worker, dinfo, total_damage, result);
}

// The armor on a part a cut cleaves or a scratch reaches besides the hit
// part, then the injury (Patch_DamageWorker_Cut.ApplyCECleavedDamage and
// Patch_DamageWorker_Scratch.ApplyCEScratchedDamage).
void armored_injury(World& world, Pawn& pawn, const DamageDef& worker, DamageInfo dinfo, float amount,
                    const BodyPartRecord& part, health::DamageResult& result, Rand& rand) {
  dinfo.amount = amount;
  AfterArmor after = get_after_armor_damage(world, dinfo, pawn, part, rand);
  after.dinfo.hit_part = part.index;
  if (after.dinfo.amount > 0.0f) {
    finalize_and_add_injury(world, pawn, worker, after.dinfo.amount, after.dinfo, result);
  }
}

// DamageWorker_Cut.ApplySpecialEffectsToPart after Combat Extended's prefix
// and with its cleave loop replaced. ReduceDamageToPreserveOutsideParts does
// nothing under Combat Extended.
void cut_special_effects(World& world, Pawn& pawn, const DamageDef& worker, float total_damage,
                         const DamageInfo& dinfo, health::DamageResult& result, Rand& rand) {
  damage_outside_squishy(world, pawn, worker, dinfo, total_damage, result);
  const BodyPartRecord& hit_part = *hit_part_of(pawn, dinfo);
  if (hit_part.depth == BodyPartDepth::Inside) {
    add_injury::cut_inside_part(world, pawn, worker, total_damage, dinfo, result);
    return;
  }
  const add_injury::CleaveTargets targets = add_injury::cut_cleave_targets(worker, hit_part, rand);
  const float cleave = add_injury::cut_cleave_damage(worker, total_damage, targets.parts.size());
  for (const BodyPartRecord* part : targets.parts) {
    if (part == &hit_part) {
      finalize_and_add_injury(world, pawn, worker, cleave, dinfo, result);
    } else {
      armored_injury(world, pawn, worker, dinfo, cleave, *part, result, rand);
    }
  }
}

// DamageWorker_Stab.ApplySpecialEffectsToPart after Combat Extended's prefix.
void stab_special_effects(World& world, Pawn& pawn, const DamageDef& worker, float total_damage,
                          const DamageInfo& dinfo, health::DamageResult& result) {
  damage_outside_squishy(world, pawn, worker, dinfo, total_damage, result);
  add_injury::stab_injuries(world, pawn, worker, total_damage, dinfo, result);
}

// DamageWorker_Scratch.ApplySpecialEffectsToPart with the second part's
// injury replaced.
void scratch_special_effects(World& world, Pawn& pawn, const DamageDef& worker, float total_damage,
                             const DamageInfo& dinfo, health::DamageResult& result, Rand& rand) {
  const BodyPartRecord& hit_part = *hit_part_of(pawn, dinfo);
  if (hit_part.depth == BodyPartDepth::Inside) {
    add_injury::scratch_inside_part(world, pawn, worker, total_damage, dinfo, result);
    return;
  }
  const BodyPartRecord* second = add_injury::scratch_second_part(pawn, hit_part, rand);
  if (second == nullptr) {
    finalize_and_add_injury(world, pawn, worker, total_damage, dinfo, result);
    return;
  }
  finalize_and_add_injury(world, pawn, worker, total_damage * worker.scratch_split_percentage, dinfo, result);
  armored_injury(world, pawn, worker, dinfo, total_damage * worker.scratch_split_percentage, *second, result, rand);
}

// DamageWorker_Blunt.ApplySpecialEffectsToPart with the injury of each part
// the hit moves on to replaced (Patch_DamageWorker_Blunt.ApplyCEBluntDamage):
// once the hit part is destroyed, its parent meets the armor with the whole
// hit, takes the injury the armor lets through, and the hit loses at least
// its whole amount.
void blunt_special_effects(World& world, Pawn& pawn, const DamageDef& worker, float total_damage,
                           const DamageInfo& dinfo, health::DamageResult& result, Rand& rand) {
  const add_injury::BluntInnerHit inner = add_injury::blunt_inner_hit(worker, rand);
  float remaining = total_damage * (1.0f - inner.converted);
  DamageInfo last_info = dinfo;
  for (;;) {
    if (last_info.hit_part == dinfo.hit_part) {
      remaining -= finalize_and_add_injury(world, pawn, worker, remaining, last_info, result);
    } else {
      const AfterArmor after = get_after_armor_damage(world, last_info, pawn, *hit_part_of(pawn, last_info), rand);
      const float injury = finalize_and_add_injury(world, pawn, worker, after.dinfo.amount, after.dinfo, result);
      remaining -= mathf::max(injury, last_info.amount);
    }
    const BodyPartRecord& part = *hit_part_of(pawn, last_info);
    if (!health::part_is_missing(pawn, part) || remaining <= 1.0f) break;
    if (part.parent == nullptr) break;
    last_info.hit_part = part.parent->index;
  }
  add_injury::blunt_inner_bone(world, pawn, worker, total_damage, inner, last_info, result, rand);
  add_injury::blunt_stun(world, pawn, worker, total_damage, dinfo, *hit_part_of(pawn, last_info), rand);
}

// DamageWorker_AddInjury.ApplySpecialEffectsToPart, the base the workers
// without an override run: ReduceDamageToPreserveOutsideParts (nothing under
// Combat Extended), the injury and the outer parts.
void base_special_effects(World& world, Pawn& pawn, const DamageDef& worker, float total_damage,
                          const DamageInfo& dinfo, health::DamageResult& result) {
  finalize_and_add_injury(world, pawn, worker, total_damage, dinfo, result);
  check_duplicate_damage_to_outer_parts(world, pawn, worker, dinfo, total_damage, result);
}

void apply_special_effects(World& world, Pawn& pawn, const DamageDef& worker, float total_damage,
                           const DamageInfo& dinfo, health::DamageResult& result, Rand& rand) {
  const std::string& name = worker.worker_class;
  if (name == "DamageWorker_Cut") return cut_special_effects(world, pawn, worker, total_damage, dinfo, result, rand);
  if (name == "DamageWorker_Stab") return stab_special_effects(world, pawn, worker, total_damage, dinfo, result);
  if (name == "DamageWorker_Scratch") {
    return scratch_special_effects(world, pawn, worker, total_damage, dinfo, result, rand);
  }
  if (name == "DamageWorker_Blunt") {
    return blunt_special_effects(world, pawn, worker, total_damage, dinfo, result, rand);
  }
  if (name == "DamageWorker_Frostbite") {
    finalize_and_add_injury(world, pawn, worker, total_damage, dinfo, result);
    return;
  }
  base_special_effects(world, pawn, worker, total_damage, dinfo, result);
  if (name == "DamageWorker_Nerve") add_injury::nerve_stun(world, pawn, dinfo, result);
}

// Harmony_DamageWorker_AddInjury_ApplyDamageToPart.Postfix, which runs
// whichever way ApplyDamageToPart returns: unless a shield took the hit, a
// pawn hit by a CE projectile takes its secondary damages in order, each on
// its chance, until a chance fails or the pawn dies; the secondary hits
// themselves add none.
void apply_secondary_damage(World& world, Pawn& pawn, const DamageInfo& dinfo, Rand& rand) {
  if (world.ce_combat.shield_absorbed) return;
  if (dinfo.weapon == nullptr || !dinfo.weapon->projectile.has_value()) return;
  const ProjectilePropertiesCE* projectile = dinfo.weapon->projectile->ce.get();
  if (projectile == nullptr || projectile->secondary_damage.empty() || world.ce_combat.applying_secondary) return;
  struct Applying {
    bool& flag;
    ~Applying() { flag = false; }
  } applying{world.ce_combat.applying_secondary};
  world.ce_combat.applying_secondary = true;
  for (const SecondaryDamage& secondary : projectile->secondary_damage) {
    if (pawn.dead() || !rand.chance(secondary.chance)) break;
    take_damage(world, pawn, secondary_dinfo(secondary, dinfo));
  }
}

// DamageWorker_AddInjury.ApplyDamageToPart as Combat Extended's transpiler
// and postfix leave it.
void apply_damage_to_part(World& world, Pawn& pawn, const DamageDef& worker, DamageInfo dinfo,
                          health::DamageResult& result, Rand& rand) {
  const BodyPartRecord* part = add_injury::get_exact_part_from_damage_info(world, pawn, worker, dinfo, rand);
  if (part == nullptr) {
    apply_secondary_damage(world, pawn, dinfo, rand);
    return;
  }
  dinfo.hit_part = part->index;
  float num = dinfo.amount;
  bool deflected_by_armor = false;
  if (!dinfo.instant_permanent_injury && !dinfo.ignore_armor) {
    // ArmorReroute: the armor's DamageInfo replaces the hit, its damage type
    // stands, and nothing counts as diminished.
    const AfterArmor after = get_after_armor_damage(world, dinfo, pawn, *part, rand);
    world.ce_combat.shield_absorbed = after.shield_absorbed;
    world.ce_combat.last_hit_part_health = health::get_part_health(pawn, hit_part_of(pawn, after.dinfo));
    deflected_by_armor = after.armor_deflected;
    dinfo = after.dinfo;
    num = dinfo.amount;
  }
  if (health::external_violence_for(*dinfo.def, pawn)) {
    num *= world.stats->stat_value(pawn, stats::StatDefOf::of(world.pack()).incoming_damage_factor, true);
  }
  if (num <= 0.0f) {
    result.add_part(&pawn, hit_part_of(pawn, dinfo));
    result.deflected = true;
    result.deflected_by_metal_armor = deflected_by_armor;
    apply_secondary_damage(world, pawn, dinfo, rand);
    return;
  }
  if (add_injury::is_headshot(world, pawn, dinfo)) result.headshot = true;
  // The instant permanent injuries of HealthUtility.DamageUntilDowned and the
  // pawn generator's old wounds do not pass here in a fight; the game's check
  // on them is left out with them.
  if (!dinfo.allow_damage_propagation) {
    finalize_and_add_injury(world, pawn, worker, num, dinfo, result);
  } else {
    apply_special_effects(world, pawn, worker, num, dinfo, result, rand);
  }
  apply_secondary_damage(world, pawn, dinfo, rand);
}

}  // namespace

DamageInfo secondary_dinfo(const SecondaryDamage& secondary, const DamageInfo& primary) {
  float penetration = 0.0f;
  if (secondary.def->is_explosive) {
    penetration = static_cast<float>(secondary.amount) * kSecondaryExplosionPenPerDamage;
  } else if (secondary.def->armor_category != nullptr && secondary.def->armor_category->def_name == "Sharp") {
    penetration = primary.armor_penetration;
  }
  DamageInfo dinfo;
  dinfo.def = secondary.def;
  dinfo.amount = static_cast<float>(secondary.amount);
  dinfo.armor_penetration = penetration;
  // The primary's angle is never negative: no draw.
  dinfo.angle = primary.angle;
  dinfo.instigator = primary.instigator;
  dinfo.hit_part = primary.hit_part;
  dinfo.weapon = primary.weapon;
  dinfo.instigator_guilty = primary.instigator_guilty;
  dinfo.height = primary.height;
  dinfo.depth = primary.depth;
  return dinfo;
}

void apply_to_pawn(World& world, Pawn& pawn, const DamageInfo& dinfo, health::DamageResult& result, Rand& rand) {
  // The worker is the damage type's at the hit; the armor may change the
  // type but never the worker.
  add_injury::apply_to_pawn(world, pawn, dinfo, result, rand, &apply_damage_to_part);
}

}  // namespace rwsim::combat::ce
