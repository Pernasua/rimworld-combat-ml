// Combat Extended's armor (CE 1.6.7.4.0, ArmorUtilityCE.cs) and the def
// handles its combat rules compare against. Under Ruleset::CombatExtended an
// attack's sharp penetration is in mm RHA and its blunt penetration in MPa,
// and each armor layer it meets takes a share of both.

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>
#include <vector>

#include "ce_internal.hpp"
#include "rwsim/combat/ce_armor.hpp"
#include "rwsim/combat/combat.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/body_defs.hpp"
#include "rwsim/data/ce_defs.hpp"
#include "rwsim/data/damage_defs.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/job_defs.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/stat_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/stats/ce_stat_def_of.hpp"
#include "rwsim/stats/stat_def_of.hpp"
#include "rwsim/world/game_null_reference.hpp"
#include "rwsim/world/stat_source.hpp"
#include "rwsim/world/thing_class.hpp"

namespace rwsim::combat::ce {

CeDefOf::CeDefOf(const DataPack& pack)
    : sharp(pack.get<DamageArmorCategoryDef>("Sharp")),
      heat(pack.get<DamageArmorCategoryDef>("Heat")),
      blunt(pack.get<DamageDef>("Blunt")),
      stun(pack.get<DamageDef>("Stun")),
      emp(pack.get<DamageDef>("EMP")),
      surgical_cut(pack.get<DamageDef>("SurgicalCut")),
      execution_cut(pack.get<DamageDef>("ExecutionCut")),
      electrical(pack.get<DamageDef>("Electrical")),
      covered_by_natural_armor(pack.get<BodyPartGroupDef>("CoveredByNaturalArmor")),
      left_arm(pack.get<BodyPartGroupDef>("LeftArm")),
      right_arm(pack.get<BodyPartGroupDef>("RightArm")),
      left_shoulder(pack.get<BodyPartGroupDef>("LeftShoulder")),
      full_head(pack.get<BodyPartGroupDef>("FullHead")),
      manipulation_limb_core(pack.get<BodyPartTagDef>("ManipulationLimbCore")),
      manipulation_limb_segment(pack.get<BodyPartTagDef>("ManipulationLimbSegment")),
      consciousness_source(pack.get<BodyPartTagDef>("ConsciousnessSource")),
      outside_squishy(pack.get<BodyPartTagDef>("OutsideSquishy")),
      fabric(pack.get<StuffCategoryDef>("Fabric")),
      leathery(pack.get<StuffCategoryDef>("Leathery")),
      head(pack.get<BodyPartDef>("Head")),
      torso(pack.get<BodyPartDef>("Torso")),
      eye(pack.get<BodyPartDef>("Eye")),
      neck(pack.get<BodyPartDef>("Neck")) {}

const CeDefOf& CeDefOf::of(const DataPack& pack) { return pack.derived<CeDefOf>(); }

namespace {

// ArmorUtilityCE's constants.
constexpr float kSoftArmorMinDamageFactor = 0.2f;
constexpr float kHardArmorDamageFactor = 0.5f;
constexpr float kSpikeTrapApModifierBlunt = 0.65f;
constexpr float kBulletImpactForceMultiplier = 0.2f;

const StatSource& require_stats(const World& world) {
  if (world.stats == nullptr) throw std::logic_error("Combat Extended's armor requires World.stats");
  return *world.stats;
}

float stat(const World& world, const Thing& thing, const StatDef& def) {
  return require_stats(world).stat_value(thing, def, true);
}

const StatDef& armor_rating_stat(const DamageDef& def) {
  const StatDef* rating = def.armor_category != nullptr ? def.armor_category->armor_rating_stat : nullptr;
  if (rating == nullptr) throw std::logic_error("damage " + def.def_name + " has no armor rating stat");
  return *rating;
}

// def.GetModExtension<DamageDefExtensionCE>() ?? new DamageDefExtensionCE().
const DamageDefExtensionCE& damage_extension(const DamageDef& def) {
  static const DamageDefExtensionCE kDefaults;
  const DamageDefExtensionCE* ext = def.mod_extension<DamageDefExtensionCE>();
  return ext != nullptr ? *ext : kDefaults;
}

const BodyPartRecord* hit_part_of(const Pawn& pawn, const DamageInfo& dinfo) {
  if (dinfo.hit_part < 0) return nullptr;
  return health::body(pawn).all_parts.at(static_cast<std::size_t>(dinfo.hit_part));
}

int part_index(const BodyPartRecord* part) { return part != nullptr ? part->index : -1; }

// The projectile properties of dinfo.Weapon when they are CE's
// (`dinfo.Weapon?.projectile is ProjectilePropertiesCE`).
const ProjectilePropertiesCE* ce_projectile(const DamageInfo& dinfo) {
  if (dinfo.weapon == nullptr || !dinfo.weapon->projectile.has_value()) return nullptr;
  return dinfo.weapon->projectile->ce.get();
}


// ShieldDefExtension.PartIsCoveredByShield.
bool part_is_covered_by_shield(const ShieldDefExtension& shield, const BodyPartRecord& part, bool crouching) {
  for (const BodyPartGroupDef* group : shield.shield_coverage) {
    if (part.is_in_group(group)) return true;
  }
  if (crouching) {
    for (const BodyPartGroupDef* group : shield.crouch_coverage) {
      if (part.is_in_group(group)) return true;
    }
  }
  return false;
}

// The partial stats of a PartialArmorExt that hold on the outermost part of
// the hit part, applied in order (ArmorUtilityCE.PartialStat's loop).
float apply_partial_stats(const Def& def, const StatDef& rating, const BodyPartRecord& part, float result) {
  const PartialArmorExt* ext = def.mod_extension<PartialArmorExt>();
  if (ext == nullptr) return result;
  const BodyPartDef* outer = first_outer_part(&part)->def;
  for (const ApparelPartialStat& partial : ext->stats) {
    if (partial.stat != &rating || std::ranges::find(partial.parts, outer) == partial.parts.end()) continue;
    // ApparelPartialStat.GetStatValue.
    result = partial.is_stat_value_static ? partial.stat_value : partial.stat_value * result;
  }
  return result;
}

// ArmorUtilityCE.PartialStat(Apparel, StatDef, BodyPartRecord). The settings'
// PartialStat is on by default.
float apparel_partial_stat(const World& world, const Thing& apparel, const StatDef& rating,
                           const BodyPartRecord& part) {
  const float result = stat(world, apparel, rating);
  if (!covers_body_part(apparel, part)) {
    const ShieldDefExtension* shield = apparel.def->mod_extension<ShieldDefExtension>();
    if (shield == nullptr || !part_is_covered_by_shield(*shield, part, true)) return 0.0f;
  }
  return apply_partial_stats(*apparel.def, rating, part, result);
}

// ArmorUtilityCE.PartialStat(Pawn, StatDef, BodyPartRecord).
float pawn_partial_stat(const World& world, const Pawn& pawn, const StatDef& rating, const BodyPartRecord& part) {
  const float result = stat(world, pawn, rating);
  if (!part.is_in_group(&CeDefOf::of(world.pack()).covered_by_natural_armor)) return 0.0f;
  return apply_partial_stats(*pawn.def, rating, part, result);
}

// ArmorUtilityCE.TryDamageArmor: a fractional damage rounds up on a draw
// against its fraction, then down; a whole amount hits the armor through
// Thing.TakeDamage with a new DamageInfo (whose constructor draws an angle).
void try_damage_armor(World& world, const DamageDef& def, float armor_damage, Thing& armor, Rand& rand) {
  if (armor_damage == 0.0f) return;
  if (rand.value() < armor_damage - mathf::floor(armor_damage)) armor_damage = mathf::ceil(armor_damage);
  armor_damage = mathf::floor(armor_damage);
  if (armor_damage == 0.0f) return;
  DamageInfo dinfo;
  dinfo.def = &def;
  dinfo.amount = armor_damage;
  dinfo.angle = static_cast<float>(rand.range_inclusive(0, 359));
  take_damage(world, armor, dinfo);
}

// ArmorUtilityCE.TryPenetrateArmor: whether the attack gets through the
// layer, reducing its penetration and damage and wearing the armor thing.
bool try_penetrate_armor(World& world, const DamageDef& def, float armor_amount, float& pen_amount,
                         float& dmg_amount, Thing* armor, float part_density, Rand& rand) {
  const CeDefOf& defs = CeDefOf::of(world.pack());
  const bool is_sharp = def.armor_category == &defs.sharp;
  const bool is_fire = def.armor_category == &defs.heat;
  bool deflected = is_sharp && armor_amount > pen_amount;
  const bool no_damage = deflected && damage_extension(def).no_damage_on_deflect;
  float new_pen = pen_amount - armor_amount;
  const float dmg_mult = no_damage ? 0.0f : pen_amount == 0.0f ? 1.0f : mathf::clamp01(new_pen / pen_amount);
  deflected = deflected || dmg_mult == 0.0f;
  const float new_dmg = dmg_amount * dmg_mult;
  new_pen -= part_density;

  if (armor != nullptr) {
    bool soft = false;
    if (armor->stuff != nullptr && armor->stuff->stuff_props.has_value()) {
      for (const StuffCategoryDef* category : armor->stuff->stuff_props->categories) {
        if (category == &defs.fabric || category == &defs.leathery) soft = true;
      }
    }
    if (const ApparelDefExtension* ext = armor->def->mod_extension<ApparelDefExtension>()) {
      soft = soft || ext->is_soft_armor;
    }
    const StatDef& flammability = stats::StatDefOf::of(world.pack()).flammability;
    float armor_damage = 0.0f;
    if (soft) {
      // Soft armor takes the absorbed share of a sharp hit and nothing of a
      // blunt one; the heat damage the C# computes for it goes nowhere.
      if (is_fire) armor_damage = stat(world, *armor, flammability) * dmg_amount;
      if (is_sharp) {
        armor_damage = mathf::max(dmg_amount * kSoftArmorMinDamageFactor, dmg_amount - new_dmg);
        try_damage_armor(world, def, armor_damage, *armor, rand);
      }
    } else {
      // Hard armor wears most when the penetration matches the rating, and
      // not at all under a blunt hit below half the rating.
      if (!is_sharp && pen_amount / armor_amount < 0.5f) {
        armor_damage = 0.0f;
      } else {
        if (is_fire) {
          armor_damage = stat(world, *armor, flammability) * dmg_amount;
        } else if (pen_amount != 0.0f && armor_amount != 0.0f) {
          // With either at 0 the C# only logs.
          armor_damage = (dmg_amount - new_dmg) * mathf::min(1.0f, pen_amount * pen_amount / (armor_amount * armor_amount)) +
                         new_dmg * mathf::clamp01(armor_amount / pen_amount);
        }
        armor_damage *= kHardArmorDamageFactor;
      }
      try_damage_armor(world, def, armor_damage, *armor, rand);
    }
  }

  if (!deflected || !is_sharp) {
    dmg_amount = mathf::max(0.0f, new_dmg);
    pen_amount = mathf::max(0.0f, new_pen);
  }
  return !deflected;
}

// The pawn's Comp_BurnDamageCalc (its state on CePawnState), which CE's
// BurnCompAdder gives every race; null for a race without it.
CePawnState* burn_damage_calc(Pawn& pawn) {
  return has_comp_class(*pawn.def, "Comp_BurnDamageCalc") ? &pawn.combat.ce : nullptr;
}

// ArmorUtilityCE.GetAmbientPostArmorDamage: heat and electric damage lose the
// sum of the natural and worn ratings covering the part as a share, halved
// for heat after a deflected sharp hit (Comp_BurnDamageCalc).
float ambient_post_armor_damage(World& world, float dmg_amount, float pen_amount, const StatDef& rating, Pawn& pawn,
                                const BodyPartRecord& part) {
  if (pen_amount < 0.0f) pen_amount = 0.0f;
  float dmg_mult = 1.0f + pen_amount;
  if (part.is_in_group(&CeDefOf::of(world.pack()).covered_by_natural_armor)) dmg_mult -= stat(world, pawn, rating);
  if (dmg_mult <= 0.0f) return 0.0f;
  for (std::size_t i = 0; i < pawn.apparel.size(); ++i) {
    const Thing& apparel = *pawn.apparel[i];
    if (covers_body_part(apparel, part)) dmg_mult -= stat(world, apparel, rating);
    if (dmg_mult <= 0.0f) {
      dmg_mult = 0.0f;
      break;
    }
  }
  if (dmg_mult > 1.0f) dmg_mult = 1.0f;
  if (CePawnState* burn = burn_damage_calc(pawn)) {
    if (&rating == &stats::StatDefOf::of(world.pack()).armor_rating_heat && burn->deflected_sharp) dmg_mult /= 2.0f;
    burn->deflected_sharp = false;
  }
  return static_cast<float>(std::floor(static_cast<double>(dmg_amount * dmg_mult)));
}

// ArmorUtilityCE.GetDeflectDamageInfo: a deflected sharp hit (or, with
// partial_pen, the stopped share of a penetrating one) becomes a blunt hit on
// the outermost part, its penetration the attack's blunt one scaled by what
// the armor stopped and its damage the cube root of that penetration.
DamageInfo deflect_damage_info(World& world, DamageInfo dinfo, const BodyPartRecord* hit_part, float& dmg_amount,
                               float& pen_amount, bool partial_pen) {
  const CeDefOf& defs = CeDefOf::of(world.pack());
  if (dinfo.def->armor_category != &defs.sharp) {
    if (!partial_pen) {
      dmg_amount = 0.0f;
      pen_amount = 0.0f;
    }
    dinfo.amount = 0.0f;
    return dinfo;
  }
  float local_dmg = dmg_amount;
  float local_pen = pen_amount;
  const float pen_multi =
      (partial_pen ? (dinfo.armor_penetration - local_pen) * (dinfo.amount - local_dmg) / dinfo.amount : local_pen) /
      dinfo.armor_penetration;
  const ProjectilePropertiesCE* projectile = ce_projectile(dinfo);
  if (projectile != nullptr) {
    local_pen = projectile->armor_penetration_blunt * pen_multi;
  } else if (dinfo.instigator != nullptr && dinfo.instigator->def->thing_class == "Building_TrapDamager") {
    // Spike traps: a blunt penetration from the trap's melee damage.
    const float trap_ap =
        stat(world, *dinfo.instigator, world.pack().get<StatDef>("TrapMeleeDamage")) * kSpikeTrapApModifierBlunt;
    local_pen = trap_ap * pen_multi;
  } else if (world.ce_combat.last_attack_verb_caster != nullptr) {
    const Pawn& caster = *as_pawn(*world.ce_combat.last_attack_verb_caster);
    local_pen = melee_armor_penetration(
        world, caster, detail::require_verb(world, caster, world.ce_combat.last_attack_verb), false);
  } else if (dinfo.def->default_armor_penetration > 0.0f) {
    local_pen = dinfo.def->default_armor_penetration;
  } else {
    // The C# warns and takes 50.
    local_pen = 50.0f;
  }
  local_dmg = mathf::pow(local_pen * 10000.0f, 1.0f / 3.0f) / 10.0f;
  // A fragment split into several hits keeps its blunt penetration and
  // scales its damage like the sharp hit's.
  if (projectile != nullptr) {
    local_dmg *= dinfo.amount / static_cast<float>(dinfo.weapon->projectile->damage_amount_base);
  }

  DamageInfo blunt;
  blunt.def = &defs.blunt;
  blunt.amount = local_dmg;
  blunt.armor_penetration = local_pen;
  // The angle is never negative, so the constructor draws none.
  blunt.angle = dinfo.angle;
  blunt.instigator = dinfo.instigator;
  blunt.hit_part = part_index(first_outer_part(hit_part));
  // A partial penetration drops the weapon, so the secondary damage is not
  // applied twice.
  blunt.weapon = partial_pen ? nullptr : dinfo.weapon;
  blunt.instigator_guilty = dinfo.instigator_guilty;
  blunt.height = dinfo.height;
  blunt.depth = dinfo.depth;
  blunt.weapon_body_part_group = dinfo.weapon_body_part_group;
  blunt.weapon_hediff = dinfo.weapon_hediff;
  blunt.instant_permanent_injury = dinfo.instant_permanent_injury;
  blunt.allow_damage_propagation = dinfo.allow_damage_propagation;
  if (!partial_pen) {
    dmg_amount = local_dmg;
    pen_amount = local_pen;
  }
  return blunt;
}

// The worn shield's TryPenetrateArmor of each of the projectile's secondary
// damages on its chance, until the shield is destroyed
// (ArmorUtilityCE.GetAfterArmorDamage's "Apply secondary damage to shield").
void secondary_damage_to_shield(World& world, const DamageInfo& dinfo, Thing& shield, Rand& rand) {
  const ProjectilePropertiesCE* projectile = ce_projectile(dinfo);
  if (projectile == nullptr) return;
  for (const SecondaryDamage& secondary : projectile->secondary_damage) {
    if (shield.destroyed) break;
    if (!rand.chance(secondary.chance)) continue;
    // SecondaryDamage.GetDinfo(): new DamageInfo(def, amount), whose
    // constructor draws an angle and has no penetration.
    static_cast<void>(rand.range_inclusive(0, 359));
    float pen = 0.0f;
    auto dmg = static_cast<float>(secondary.amount);
    const StatDef& rating = armor_rating_stat(*secondary.def);
    try_penetrate_armor(world, *secondary.def, stat(world, shield, rating), pen, dmg, &shield, 0.0f, rand);
  }
}

}  // namespace

const BodyPartRecord* first_outer_part(const BodyPartRecord* part) {
  const BodyPartRecord* cur = part;
  if (cur != nullptr) {
    while (cur->parent != nullptr && cur->depth != BodyPartDepth::Outside) cur = cur->parent;
  }
  return cur;
}

bool is_crouching(const World& world, const Pawn& pawn) {
  if (!humanlike(pawn) || pawn.downed() || !pawn.ai.cur_job) return false;
  // pawn.CurJob?.def.GetModExtension: a cleared job's def is null, which an
  // observer reads as no crouch.
  if (cur_job_cleared(pawn)) {
    if (world.observer_reads()) return false;
    throw GameNullReference("CE_Utility.IsCrouching of the cleared job of " + describe(pawn));
  }
  const JobDefExtensionCE* ext = pawn.ai.cur_job->def->mod_extension<JobDefExtensionCE>();
  return ext != nullptr && ext->is_crouch_job;
}

bool observed_crouching(const Pawn& pawn) {
  if (!humanlike(pawn) || pawn.downed() || !pawn.ai.cur_job || cur_job_cleared(pawn)) return false;
  const JobDefExtensionCE* ext = pawn.ai.cur_job->def->mod_extension<JobDefExtensionCE>();
  return ext != nullptr && ext->is_crouch_job;
}

AfterArmor get_after_armor_damage(World& world, const DamageInfo& original, Pawn& pawn, const BodyPartRecord& hit_part,
                                  Rand& rand) {
  AfterArmor out;
  out.dinfo = original;
  const DamageDef& original_def = *original.def;
  if (original_def.armor_category == nullptr ||
      (ce_projectile(original) == nullptr && world.ce_combat.last_attack_verb_caster == nullptr &&
       original.weapon == nullptr && original.instigator == nullptr)) {
    return out;
  }
  const CeDefOf& defs = CeDefOf::of(world.pack());
  const stats::StatDefOf& stat_defs = stats::StatDefOf::of(world.pack());
  DamageInfo& dinfo = out.dinfo;
  float dmg_amount = dinfo.amount;
  float pen_amount = dinfo.armor_penetration;
  const bool involve_armor = original_def.harm_all_layers_until_outside || hit_part.depth == BodyPartDepth::Outside;
  CePawnState* burn = burn_damage_calc(pawn);

  // Heat and electric damage meet the armor as a share (GetAmbientPostArmorDamage),
  // at the damage type's default penetration.
  if (damage_extension(original_def).is_ambient_damage) {
    pen_amount = original_def.default_armor_penetration;
    dinfo.amount = static_cast<float>(mathf::ceil_to_int(ambient_post_armor_damage(
        world, dmg_amount, pen_amount, armor_rating_stat(original_def), pawn, hit_part)));
    out.armor_deflected = dinfo.amount <= 0.0f;
    return out;
  }
  if (burn != nullptr) burn->deflected_sharp = false;

  // Worn armor, the shield first.
  if (involve_armor && !pawn.apparel.empty()) {
    Thing* shield = nullptr;
    for (Thing* apparel : pawn.apparel) {
      if (is_a(*apparel, "Apparel_Shield")) {
        shield = apparel;
        break;
      }
    }
    if (shield != nullptr) {
      bool blocked_by_shield = false;
      const bool melee_or_null = dinfo.tool != nullptr || dinfo.weapon == nullptr || dinfo.weapon->is_melee_weapon();
      if (!melee_or_null) {
        // A shield without the extension only logs an error.
        if (const ShieldDefExtension* coverage = shield->def->mod_extension<ShieldDefExtension>()) {
          if (part_is_covered_by_shield(*coverage, hit_part, is_crouching(world, pawn))) {
            // The right arm is open while the pawn aims, fires or cools down.
            const bool busy_with_verb = pawn.combat.stance.busy() && pawn.combat.stance.verb.is_valid();
            blocked_by_shield = !(busy_with_verb && hit_part.is_in_group(&defs.right_arm));
          }
        }
      }
      if (blocked_by_shield &&
          !try_penetrate_armor(world, *dinfo.def, stat(world, *shield, armor_rating_stat(*dinfo.def)), pen_amount,
                               dmg_amount, shield, 0.0f, rand)) {
        if (dinfo.def->armor_category->armor_rating_stat == &stat_defs.armor_rating_sharp && burn != nullptr) {
          burn->deflected_sharp = true;
        }
        dinfo = deflect_damage_info(world, dinfo, &hit_part, dmg_amount, pen_amount, false);
        // A bullet has less mass, and so less impulse, than a melee blow.
        pen_amount *= dinfo.weapon != nullptr && dinfo.weapon->is_melee_weapon() ? 1.0f : kBulletImpactForceMultiplier;
        if (!try_penetrate_armor(world, *dinfo.def, stat(world, *shield, armor_rating_stat(*dinfo.def)), pen_amount,
                                 dmg_amount, nullptr, 0.0f, rand)) {
          out.shield_absorbed = true;
          out.armor_deflected = true;
          dinfo.amount = 0.0f;
          secondary_damage_to_shield(world, dinfo, *shield, rand);
          return out;
        }
        // The blunt hit went through the shield onto the arm holding it: the
        // left or right arm, else the left shoulder.
        out.shield_absorbed = true;
        const BodyPartRecord* part_to_hit = nullptr;
        for (const BodyPartRecord* part : health::not_missing_parts(pawn, BodyPartHeight::Undefined,
                                                                     BodyPartDepth::Outside, &defs.manipulation_limb_core)) {
          if (part->is_in_group(&defs.left_arm) || part->is_in_group(&defs.right_arm)) {
            part_to_hit = part;
            break;
          }
        }
        if (part_to_hit == nullptr) {
          for (const BodyPartRecord* part : health::not_missing_parts(
                   pawn, BodyPartHeight::Undefined, BodyPartDepth::Outside, &defs.manipulation_limb_segment)) {
            if (part->is_in_group(&defs.left_shoulder)) {
              part_to_hit = part;
              break;
            }
          }
          // Enumerable.First throws when nothing matches.
          if (part_to_hit == nullptr) {
            throw GameNullReference(describe(pawn) + " holds a shield with no left shoulder");
          }
        }
        dinfo.hit_part = part_to_hit->index;
        dinfo.amount = dmg_amount;
        secondary_damage_to_shield(world, dinfo, *shield, rand);
        return out;
      }
    }

    // Apparel from the outermost layer (WornApparel is in draw order) in.
    for (int i = static_cast<int>(pawn.apparel.size()) - 1; i >= 0; --i) {
      Thing* app = pawn.apparel[static_cast<std::size_t>(i)];
      if (app != shield && covers_body_part(*app, hit_part) &&
          !try_penetrate_armor(world, *dinfo.def,
                               apparel_partial_stat(world, *app, armor_rating_stat(*dinfo.def), hit_part), pen_amount,
                               dmg_amount, app, 0.0f, rand)) {
        if (dinfo.def->armor_category->armor_rating_stat == &stat_defs.armor_rating_sharp && burn != nullptr) {
          burn->deflected_sharp = true;
        }
        dinfo = deflect_damage_info(world, dinfo, &hit_part, dmg_amount, pen_amount, false);
        // The deflected hit meets the same piece again as blunt damage, unless
        // the piece left the worn list.
        if (static_cast<std::size_t>(i) < pawn.apparel.size() && pawn.apparel[static_cast<std::size_t>(i)] == app) ++i;
      }
      if (dmg_amount <= 0.0f) {
        dinfo.amount = 0.0f;
        out.armor_deflected = true;
        return out;
      }
    }
  }

  // Natural armor, from the outermost of the hit part's layers.
  std::vector<const BodyPartRecord*> parts_to_hit{&hit_part};
  if (dinfo.def->harm_all_layers_until_outside) {
    const BodyPartRecord* cur = &hit_part;
    while (cur->parent != nullptr && cur->depth == BodyPartDepth::Inside) {
      cur = cur->parent;
      parts_to_hit.push_back(cur);
    }
  }
  const bool is_sharp = dinfo.def->armor_category->armor_rating_stat == &stat_defs.armor_rating_sharp;
  const stats::CeStatDefOf& ce_stats = stats::CeStatDefOf::of(world.pack());
  const float part_density = stat(world, pawn, is_sharp ? ce_stats.body_part_sharp_armor : ce_stats.body_part_blunt_armor);
  for (int i = static_cast<int>(parts_to_hit.size()) - 1; i >= 0; --i) {
    const BodyPartRecord& cur = *parts_to_hit[static_cast<std::size_t>(i)];
    const bool covered = cur.is_in_group(&defs.covered_by_natural_armor);
    const float armor_amount = covered ? pawn_partial_stat(world, pawn, armor_rating_stat(*dinfo.def), cur) : 0.0f;
    if (!try_penetrate_armor(world, *dinfo.def, armor_amount, pen_amount, dmg_amount, nullptr, part_density, rand)) {
      dinfo.hit_part = cur.index;
      if (is_sharp && covered) {
        // The comp also keeps the weapon, which nothing reads.
        if (burn != nullptr) burn->deflected_sharp = true;
        // A mechanoid's or an animal's armor deflects like apparel, and the
        // blunt remainder meets the pawn's own blunt rating.
        dinfo = deflect_damage_info(world, dinfo, &cur, dmg_amount, pen_amount, false);
        try_penetrate_armor(world, *dinfo.def, stat(world, pawn, armor_rating_stat(*dinfo.def)), pen_amount, dmg_amount,
                            nullptr, part_density, rand);
      }
      break;
    }
    if (dmg_amount <= 0.0f) {
      dinfo.amount = 0.0f;
      out.armor_deflected = true;
      return out;
    }
  }

  // What the armor stopped of a penetrating sharp hit becomes a blunt hit.
  if (is_sharp && dinfo.amount > dmg_amount) {
    const DamageInfo blunt = deflect_damage_info(world, dinfo, &hit_part, dmg_amount, pen_amount, true);
    take_damage(world, pawn, blunt);
  }
  dinfo.amount = dmg_amount;
  return out;
}

void apply_parry_damage(World& world, DamageInfo dinfo, Thing& parry_thing, const Pawn& defender, Rand& rand) {
  const stats::CeStatDefOf& ce_stats = stats::CeStatDefOf::of(world.pack());
  if (Pawn* pawn = as_pawn(parry_thing)) {
    // A pawn parrying with its body takes a share by its parry skill and
    // runs its own armor.
    const float parry = stat(world, *pawn, ce_stats.melee_parry_chance);
    dinfo.amount = dinfo.amount * mathf::clamp01(rand.range(0.5f - parry, 1.0f - parry * 1.25f));
    take_damage(world, *pawn, dinfo);
    return;
  }
  if (damage_extension(*dinfo.def).is_ambient_damage) {
    const float rating = stat(world, parry_thing, armor_rating_stat(*dinfo.def));
    dinfo.amount = static_cast<float>(mathf::ceil_to_int(dinfo.amount * mathf::clamp01(rating)));
    take_damage(world, parry_thing, dinfo);
    return;
  }
  float dmg_amount = dinfo.amount * 0.5f;
  float parry_thing_armor = 0.0f;
  if (parry_thing.def->is_apparel()) {
    parry_thing_armor = stat(world, parry_thing, armor_rating_stat(*dinfo.def));
  } else {
    // A weapon parries with its toughness, 1.5 times against a blunt blow.
    parry_thing_armor = stat(world, parry_thing, ce_stats.toughness_rating);
    if (dinfo.def->armor_category != &CeDefOf::of(world.pack()).sharp) parry_thing_armor *= 1.5f;
  }
  float pen_amount = dinfo.armor_penetration;
  const bool partial_pen =
      try_penetrate_armor(world, *dinfo.def, parry_thing_armor, pen_amount, dmg_amount, &parry_thing, 0.0f, rand);
  if (dinfo.def->armor_category == &CeDefOf::of(world.pack()).sharp && dmg_amount > 0.0f) {
    // The stopped share of a sharp blow (all of it when deflected) comes back
    // as a blunt blow on the parrying thing.
    const DamageInfo blunt =
        deflect_damage_info(world, dinfo, hit_part_of(defender, dinfo), dmg_amount, pen_amount, partial_pen);
    if (dmg_amount > 0.0f) apply_parry_damage(world, blunt, parry_thing, defender, rand);
  }
}

bool covers_body_part(const Thing& apparel, const BodyPartRecord& part) {
  for (const BodyPartGroupDef* group : apparel.def->apparel.value().body_part_groups) {
    if (part.is_in_group(group)) return true;
  }
  return false;
}

namespace {

// BodyPartTagDefOf.BreathingPathway and SightSource, the tags that put a
// small outside part in ITab_Inventory's armor cache.
struct ArmorCacheTags {
  explicit ArmorCacheTags(const DataPack& pack)
      : breathing_pathway(pack.get<BodyPartTagDef>("BreathingPathway")),
        sight_source(pack.get<BodyPartTagDef>("SightSource")) {}
  const BodyPartTagDef& breathing_pathway;
  const BodyPartTagDef& sight_source;
};

bool has_tag(const BodyPartRecord& part, const BodyPartTagDef& tag) {
  return std::ranges::find(part.def->tags, &tag) != part.def->tags.end();
}

}  // namespace

void part_armor(const World& world, const Pawn& pawn, const StatDef& rating, std::vector<PartArmor>& out) {
  part_armor(world, pawn, pawn.apparel, rating, out);
}

void part_armor(const World& world, const Pawn& pawn, std::span<Thing* const> worn, const StatDef& rating,
                std::vector<PartArmor>& out) {
  out.clear();
  const ArmorCacheTags& tags = world.pack().derived<ArmorCacheTags>();
  // The first Apparel_Shield of the worn list stands apart from the layers.
  const Thing* shield = nullptr;
  for (const Thing* apparel : worn) {
    if (is_a(*apparel, "Apparel_Shield")) {
      shield = apparel;
      break;
    }
  }
  const ShieldDefExtension* shield_extension =
      shield != nullptr ? shield->def->mod_extension<ShieldDefExtension>() : nullptr;
  for (const BodyPartRecord* part : health::body(pawn).all_parts) {
    if (part->depth != BodyPartDepth::Outside) continue;
    if (!(part->coverage >= 0.1f || has_tag(*part, tags.breathing_pathway) || has_tag(*part, tags.sight_source))) {
      continue;
    }
    float armor = pawn_partial_stat(world, pawn, rating, *part);
    for (const Thing* apparel : worn) {
      if (apparel != shield) armor += apparel_partial_stat(world, *apparel, rating, *part);
    }
    if (shield != nullptr && !covers_body_part(*shield, *part) && shield_extension != nullptr &&
        part_is_covered_by_shield(*shield_extension, *part, is_crouching(world, pawn))) {
      armor += stat(world, *shield, rating);
    }
    out.push_back(PartArmor{part, armor});
  }
}

float overall_armor(const std::vector<PartArmor>& parts) {
  float average = 0.0f;
  float coverage = 0.0f;
  for (const PartArmor& part : parts) {
    average += part.rating * part.part->coverage;
    coverage += part.part->coverage;
  }
  return coverage > 0.0f ? average / coverage : 0.0f;
}

Penetration round_penetration(const World& world, const ThingDef& projectile, const Thing* weapon) {
  if (!projectile.projectile || projectile.projectile->ce == nullptr) return {};
  const ProjectilePropertiesCE& ce = *projectile.projectile->ce;
  const float multiplier =
      weapon != nullptr
          ? stat(world, *weapon, stats::StatDefOf::of(world.pack()).ranged_weapon_armor_penetration_multiplier)
          : 1.0f;
  return {multiplier * ce.armor_penetration_sharp, multiplier * ce.armor_penetration_blunt};
}

Penetration melee_penetration(World& world, const Pawn& pawn, VerbRef verb) {
  const detail::VerbDefinition definition = detail::require_verb(world, pawn, verb);
  return {melee_armor_penetration(world, pawn, definition, true),
          melee_armor_penetration(world, pawn, definition, false)};
}

}  // namespace rwsim::combat::ce
