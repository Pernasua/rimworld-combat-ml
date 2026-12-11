#include "rwsim/combat/combat.hpp"
#include "add_injury.hpp"
#include "ce_internal.hpp"
#include "internal.hpp"

#include <algorithm>
#include <stdexcept>
#include <string>
#include <utility>

#include "rwsim/combat/ce_ammo_thing.hpp"
#include "rwsim/combat/fire.hpp"
#include "rwsim/combat/projectile_interceptor.hpp"
#include "rwsim/combat/rng_purposes.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/body_defs.hpp"
#include "rwsim/data/damage_defs.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/stats/stat_def_of.hpp"
#include "rwsim/stats/stat_source.hpp"
#include "rwsim/world/faction.hpp"
#include "rwsim/world/listener.hpp"
#include "rwsim/world/replay_lock.hpp"
#include "rwsim/world/thing_class.hpp"
#include "rwsim/world/thing_lifecycle.hpp"

namespace rwsim::combat {
namespace {

struct ArmorResult {
  float amount = 0.0f;
  bool deflected_by_metal = false;
  bool diminished_by_metal = false;
};

const StatSource& require_stats(const World& world) {
  if (world.stats == nullptr) throw std::logic_error("damage application requires World.stats");
  return *world.stats;
}

float flammability_of(const World& world, const Thing& thing) {
  return require_stats(world).stat_value(thing, world.pack().get<StatDef>("Flammability"), true);
}

bool apparel_covers(const Thing& apparel, const BodyPartRecord& part) {
  if (apparel.def == nullptr || !apparel.def->apparel) return false;
  for (const BodyPartGroupDef* group : apparel.def->apparel->body_part_groups) {
    if (group != nullptr && health::part_in_group(part, group->def_name)) return true;
  }
  return false;
}

bool metal_stuff(const Thing& thing) {
  if (thing.stuff == nullptr) return false;
  for (const StuffCategoryDef* category : thing.stuff->stuff_categories) {
    if (category != nullptr && category->def_name == "Metal") return true;
  }
  return false;
}

bool metal_armor(const Pawn& pawn, const Thing* apparel) {
  return apparel != nullptr ? metal_stuff(*apparel) : race_props(pawn).is_mechanoid();
}

// DamageWorker.Apply, the base worker's hit point loss of a thing that is not
// a pawn: the amount scaled for buildings (by passability, flammability, a
// shambler instigator and a melee door attack), plants and corpses, rounded at
// random and capped at the remaining hit points; the thing is killed at 0.
void base_apply(World& world, Thing& victim, const DamageInfo& dinfo, health::DamageResult& result, Rand& rand) {
  // ImpactSoundUtility.PlayImpactSound is a sound.
  if (!victim.def->use_hit_points || !dinfo.def->harms_health) return;
  float amount = dinfo.amount;
  if (victim.def->category == ThingCategory::Building) {
    amount *= dinfo.def->building_damage_factor;
    amount *= victim.def->passability != Traversability::Impassable ? dinfo.def->building_damage_factor_passable
                                                                   : dinfo.def->building_damage_factor_impassable;
    if (dinfo.def->scale_damage_to_buildings_based_on_flammability) {
      const stats::StatDefOf& defs = stats::StatDefOf::of(world.pack());
      amount *= mathf::max(0.05f, require_stats(world).stat_value(victim, defs.flammability, true));
    }
    // A shambler instigator (Anomaly mutants) is not modelled.
    if (dinfo.instigator != nullptr &&
        (dinfo.weapon_body_part_group != nullptr || (dinfo.weapon != nullptr && dinfo.weapon->is_melee_weapon())) &&
        victim.def->is_door()) {
      const StatDef& door_factor = world.pack().get<StatDef>("MeleeDoorDamageFactor");
      amount *= require_stats(world).stat_value(*dinfo.instigator, door_factor, true);
    }
  }
  if (victim.def->category == ThingCategory::Plant) {
    amount *= dinfo.def->plant_damage_factor;
  } else if (victim.def->is_corpse()) {
    amount *= dinfo.def->corpse_damage_factor;
  }
  result.total_damage_dealt = static_cast<float>(std::min(victim.hit_points, rand.round_random(amount)));
  victim.hit_points -= mathf::round_to_int(result.total_damage_dealt);
  if (victim.hit_points <= 0) {
    victim.hit_points = 0;
    kill(world, victim);
  }
}

// ArmorUtility.ApplyArmor's damage to the armor piece itself:
// TakeDamage(new DamageInfo(def, RoundRandom(amount * 0.25))), whose
// constructor draws an angle.
void damage_armor_piece(World& world, Thing& apparel, const DamageDef& def, float damage, Rand& rand) {
  DamageInfo apparel_damage;
  apparel_damage.def = &def;
  apparel_damage.amount = static_cast<float>(rand.round_random(damage * 0.25f));
  apparel_damage.angle = static_cast<float>(rand.range_inclusive(0, 359));
  take_damage(world, apparel, apparel_damage);
}

float armor_rating(const World& world, const Thing& armor, const StatDef& rating_stat) {
  return require_stats(world).stat_value(armor, rating_stat, true);
}

void apply_armor(World& world, Pawn& pawn, const BodyPartRecord& part, DamageInfo& dinfo, float& damage,
                 ArmorResult& result, Rand& rand, Thing* apparel) {
  const DamageDef& original_def = *dinfo.def;
  const DamageArmorCategoryDef* armor_category = original_def.armor_category;
  if (armor_category == nullptr) return;
  if (armor_category->armor_rating_stat == nullptr) {
    throw std::logic_error("DamageArmorCategoryDef " + armor_category->def_name + " has no armorRatingStat");
  }

  const bool metal = metal_armor(pawn, apparel);
  if (apparel != nullptr) damage_armor_piece(world, *apparel, original_def, damage, rand);

  const float prior_damage = damage;
  const float effective_armor = mathf::max(armor_rating(world, apparel != nullptr ? *apparel : pawn,
                                                       *armor_category->armor_rating_stat) -
                                               dinfo.armor_penetration,
                                           0.0f);
  const float armor_roll = rand.value();
  if (armor_roll < effective_armor * 0.5f) {
    damage = 0.0f;
  } else if (armor_roll < effective_armor) {
    damage = static_cast<float>(rand.round_random(damage * 0.5f));
    if (original_def.armor_category->def_name == "Sharp") {
      const DamageDef* blunt = world.pack().find<DamageDef>("Blunt");
      if (blunt == nullptr) throw std::logic_error("the pack has no Blunt damage type for sharp armor reduction");
      dinfo.def = blunt;
    }
  }
  if (damage < prior_damage && metal) result.diminished_by_metal = true;
  if (damage <= 0.0f && metal) result.deflected_by_metal = true;
}

ArmorResult post_armor_damage(World& world, Pawn& pawn, const BodyPartRecord& part, DamageInfo& dinfo, Rand& rand) {
  ArmorResult result;
  result.amount = dinfo.amount;
  if (dinfo.def->armor_category == nullptr) return result;

  for (std::size_t i = pawn.apparel.size(); i-- > 0;) {
    Thing* apparel = pawn.apparel[i];
    if (apparel == nullptr || apparel->destroyed || !apparel_covers(*apparel, part)) continue;
    apply_armor(world, pawn, part, dinfo, result.amount, result, rand, apparel);
    if (result.amount < 0.001f) return result;
  }

  const float before_natural_armor = result.amount;
  apply_armor(world, pawn, part, dinfo, result.amount, result, rand, nullptr);
  if (result.amount < before_natural_armor && metal_armor(pawn, nullptr)) result.diminished_by_metal = true;
  return result;
}

// DamageWorker_AddInjury.ReduceDamageToPreserveOutsideParts: a hit that
// reaches the health of an outside part other than the core part destroys it
// only on the chance where its overkill falls in the worker's
// overkillPctToDestroyPart, and otherwise leaves the part 1 health (a part
// below 1 health takes nothing, as the severity setter clamps at 0). Combat
// Extended turns it off (Patch_ShouldReduceDamageToPreservePart).
float reduce_damage_to_preserve_outside_parts(const Pawn& pawn, const DamageDef& worker, float post_armor_damage,
                                               const DamageInfo& dinfo, Rand& rand) {
  const BodyPartRecord& part = *add_injury::hit_part_of(pawn, dinfo);
  if (!health::should_reduce_damage_to_preserve_part(part)) return post_armor_damage;
  const float part_health = health::get_part_health(pawn, &part);
  if (post_armor_damage < part_health) return post_armor_damage;
  const float overkill = (post_armor_damage - part_health) / health::part_max_health(pawn, part);
  if (rand.chance(mathf::inverse_lerp(worker.overkill_pct_to_destroy_part.min, worker.overkill_pct_to_destroy_part.max,
                                      overkill))) {
    return post_armor_damage;
  }
  return part_health - 1.0f;
}

// DamageWorker_AddInjury.ApplySpecialEffectsToPart, which the workers without
// an override run (AddInjury itself, Bite, Flame and Vaporize).
void base_special_effects(World& world, Pawn& pawn, const DamageDef& worker, float total_damage,
                          const DamageInfo& dinfo, health::DamageResult& result, Rand& rand) {
  total_damage = reduce_damage_to_preserve_outside_parts(pawn, worker, total_damage, dinfo, rand);
  add_injury::finalize_and_add_injury(world, pawn, worker, total_damage, dinfo, result);
  add_injury::check_duplicate_damage_to_outer_parts(world, pawn, worker, dinfo, total_damage, result);
}

// DamageWorker_Cut.ApplySpecialEffectsToPart: an inside part shares the cut
// with its chain; an outside one cleaves, and a cut that cleaves nothing is
// reduced to preserve the part.
void cut_special_effects(World& world, Pawn& pawn, const DamageDef& worker, float total_damage,
                         const DamageInfo& dinfo, health::DamageResult& result, Rand& rand) {
  const BodyPartRecord& hit_part = *add_injury::hit_part_of(pawn, dinfo);
  if (hit_part.depth == BodyPartDepth::Inside) {
    add_injury::cut_inside_part(world, pawn, worker, total_damage, dinfo, result);
    return;
  }
  const add_injury::CleaveTargets targets = add_injury::cut_cleave_targets(worker, hit_part, rand);
  float cleave = add_injury::cut_cleave_damage(worker, total_damage, targets.parts.size());
  if (targets.extra == 0) cleave = reduce_damage_to_preserve_outside_parts(pawn, worker, cleave, dinfo, rand);
  for (const BodyPartRecord* part : targets.parts) {
    DamageInfo part_dinfo = dinfo;
    part_dinfo.hit_part = part->index;
    add_injury::finalize_and_add_injury(world, pawn, worker, cleave, part_dinfo, result);
  }
}

// DamageWorker_Stab.ApplySpecialEffectsToPart.
void stab_special_effects(World& world, Pawn& pawn, const DamageDef& worker, float total_damage,
                          const DamageInfo& dinfo, health::DamageResult& result, Rand& rand) {
  total_damage = reduce_damage_to_preserve_outside_parts(pawn, worker, total_damage, dinfo, rand);
  add_injury::stab_injuries(world, pawn, worker, total_damage, dinfo, result);
}

// DamageWorker_Scratch.ApplySpecialEffectsToPart: an inside part shares the
// scratch with its chain; an outside one splits it with a second part, each
// share reduced to preserve its part just before its own injury.
void scratch_special_effects(World& world, Pawn& pawn, const DamageDef& worker, float total_damage,
                             const DamageInfo& dinfo, health::DamageResult& result, Rand& rand) {
  const BodyPartRecord& hit_part = *add_injury::hit_part_of(pawn, dinfo);
  if (hit_part.depth == BodyPartDepth::Inside) {
    add_injury::scratch_inside_part(world, pawn, worker, total_damage, dinfo, result);
    return;
  }
  const BodyPartRecord* second = add_injury::scratch_second_part(pawn, hit_part, rand);
  if (second == nullptr) {
    add_injury::finalize_and_add_injury(
        world, pawn, worker, reduce_damage_to_preserve_outside_parts(pawn, worker, total_damage, dinfo, rand), dinfo,
        result);
    return;
  }
  const float split = total_damage * worker.scratch_split_percentage;
  add_injury::finalize_and_add_injury(world, pawn, worker,
                                      reduce_damage_to_preserve_outside_parts(pawn, worker, split, dinfo, rand), dinfo,
                                      result);
  DamageInfo second_dinfo = dinfo;
  second_dinfo.hit_part = second->index;
  add_injury::finalize_and_add_injury(world, pawn, worker,
                                      reduce_damage_to_preserve_outside_parts(pawn, worker, split, second_dinfo, rand),
                                      second_dinfo, result);
}

// DamageWorker_Blunt.ApplySpecialEffectsToPart: the hit moves on to the
// parent of each part it destroys while more than 1 is left.
void blunt_special_effects(World& world, Pawn& pawn, const DamageDef& worker, float total_damage,
                           const DamageInfo& dinfo, health::DamageResult& result, Rand& rand) {
  const add_injury::BluntInnerHit inner = add_injury::blunt_inner_hit(worker, rand);
  float remaining = total_damage * (1.0f - inner.converted);
  DamageInfo last_info = dinfo;
  for (;;) {
    remaining -= add_injury::finalize_and_add_injury(world, pawn, worker, remaining, last_info, result);
    const BodyPartRecord& part = *add_injury::hit_part_of(pawn, last_info);
    if (!health::part_is_missing(pawn, part) || remaining <= 1.0f || part.parent == nullptr) break;
    last_info.hit_part = part.parent->index;
  }
  add_injury::blunt_inner_bone(world, pawn, worker, total_damage, inner, last_info, result, rand);
  add_injury::blunt_stun(world, pawn, worker, total_damage, dinfo, *add_injury::hit_part_of(pawn, last_info), rand);
}

// DamageWorker_AddInjury.ApplySpecialEffectsToPart with the subclasses'
// overrides; DamageWorker_Frostbite's adds the injury alone and
// DamageWorker_Nerve's stuns after the base effects.
void apply_special_effects(World& world, Pawn& pawn, const DamageDef& worker, float total_damage,
                           const DamageInfo& dinfo, health::DamageResult& result, Rand& rand) {
  const std::string& name = worker.worker_class;
  if (name == "DamageWorker_Cut") return cut_special_effects(world, pawn, worker, total_damage, dinfo, result, rand);
  if (name == "DamageWorker_Stab") return stab_special_effects(world, pawn, worker, total_damage, dinfo, result, rand);
  if (name == "DamageWorker_Scratch") {
    return scratch_special_effects(world, pawn, worker, total_damage, dinfo, result, rand);
  }
  if (name == "DamageWorker_Blunt") {
    return blunt_special_effects(world, pawn, worker, total_damage, dinfo, result, rand);
  }
  if (name == "DamageWorker_Frostbite") {
    add_injury::finalize_and_add_injury(world, pawn, worker, total_damage, dinfo, result);
    return;
  }
  base_special_effects(world, pawn, worker, total_damage, dinfo, result, rand);
  if (name == "DamageWorker_Nerve") add_injury::nerve_stun(world, pawn, dinfo, result);
}

// DamageWorker_AddInjury.ApplyDamageToPart: the part, the armor
// (ArmorUtility.GetPostArmorDamage, which may turn a sharp hit blunt),
// IncomingDamageFactor and a deflection, the headshot, then the injury,
// through ApplySpecialEffectsToPart for a hit that may spread. The amount
// after the armor stands in dinfo, which no worker reads past this point.
void apply_damage_to_part(World& world, Pawn& pawn, const DamageDef& worker, DamageInfo dinfo,
                          health::DamageResult& result, Rand& rand) {
  const BodyPartRecord* part = add_injury::get_exact_part_from_damage_info(world, pawn, worker, dinfo, rand);
  if (part == nullptr) return;
  dinfo.hit_part = part->index;

  if (!dinfo.instant_permanent_injury && !dinfo.ignore_armor) {
    const float original_amount = dinfo.amount;
    const ArmorResult armor = post_armor_damage(world, pawn, *part, dinfo, rand);
    dinfo.amount = armor.amount;
    if (dinfo.amount < original_amount) {
      result.diminished = true;
      result.diminished_by_metal_armor = result.diminished_by_metal_armor || armor.diminished_by_metal;
    }
    if (dinfo.amount < 0.001f) {
      result.add_part(&pawn, part);
      result.deflected = true;
      result.deflected_by_metal_armor = armor.deflected_by_metal;
      return;
    }
  }

  if (health::external_violence_for(*dinfo.def, pawn)) {
    const StatSource& stats_source = require_stats(world);
    const stats::StatDefOf& defs = stats::StatDefOf::of(world.pack());
    dinfo.amount *= stats_source.stat_value(pawn, defs.incoming_damage_factor, true);
  }
  if (dinfo.amount <= 0.0f) {
    result.add_part(&pawn, part);
    result.deflected = true;
    return;
  }

  if (add_injury::is_headshot(world, pawn, dinfo)) result.headshot = true;
  // The instant permanent injuries of HealthUtility.DamageUntilDowned and the
  // pawn generator's old wounds do not pass here in a fight; the game's check
  // on them is left out with them.
  if (!dinfo.allow_damage_propagation) {
    add_injury::finalize_and_add_injury(world, pawn, worker, dinfo.amount, dinfo, result);
  } else {
    apply_special_effects(world, pawn, worker, dinfo.amount, dinfo, result, rand);
  }
}

// ThingWithComps.PreApplyDamage's comp pass: each comp's PostPreApplyDamage,
// in the def's comp order, until one absorbs the damage. CompExplosive,
// CompProjectileInterceptor and Combat Extended's CompArmorDurability (which
// never absorb) are the comps modelled with one on the things combat damages
// (CompShield on a worn belt runs from health's pre-apply step); true when
// absorbed.
bool comps_post_pre_apply_damage(World& world, Thing& thing, const DamageInfo& dinfo) {
  for (const Poly<CompProperties>& comp : thing.def->comps) {
    if (comp == nullptr) continue;
    if (thing.explosive.has_value() && comp->as<CompProperties_Explosive>() != nullptr) {
      if (detail::explosive_post_pre_apply_damage(world, thing, dinfo)) return true;
    } else if (thing.interceptor.has_value() && comp->as<CompProperties_ProjectileInterceptor>() != nullptr) {
      interceptor_post_pre_apply_damage(world, thing, dinfo);
    } else if (thing.armor_durability.has_value() && comp->as<CompProperties_ArmorDurability>() != nullptr) {
      // CombatExtended.CompArmorDurability.PostPreApplyDamage: an external
      // violent hit that harms health wears the natural armor by its amount.
      float& durability = thing.armor_durability->cur_durability;
      if (durability > 0.0f && dinfo.def->harms_health && health::external_violence_for(*dinfo.def, *as_pawn(thing))) {
        durability -= dinfo.amount;
        if (durability < 0.0f) durability = 0.0f;
      }
    }
  }
  return false;
}

// Pawn.PreApplyDamage (the gene and hediff damage factors, the comps, then
// Pawn_HealthTracker.PreApplyDamage), Building.PreApplyDamage (attackable,
// the lords' notification, the comps, then CompStunnable) and
// ThingWithComps.PreApplyDamage for the rest; true when the damage is absorbed.
bool pre_apply_damage_to(World& world, Thing& thing, DamageInfo& dinfo) {
  if (Pawn* pawn = as_pawn(thing)) {
    float factor = 1.0f;
    for (const GeneRecord& gene : pawn->genes) {
      if (!gene_active(*pawn, gene)) continue;
      for (const DamageFactor& damage_factor : gene.def->damage_factors) {
        if (damage_factor.damage_def == dinfo.def) factor *= damage_factor.factor;
      }
    }
    factor *= health::factor_for_damage(*pawn, dinfo.def);
    dinfo.amount *= factor;
    if (comps_post_pre_apply_damage(world, *pawn, dinfo)) return true;
    return health::pre_apply_damage(world, *pawn, dinfo);
  }
  if (Building* building = as_building(thing)) {
    if (thing.def->building.has_value() && !thing.def->building->can_be_damaged_by_attacks) return true;
    const Faction* player = world.player_faction();
    if (thing.faction != kNoFaction && thing.spawned && (player == nullptr || thing.faction != player->id) &&
        world.listener != nullptr) {
      world.listener->lord_building_damaged(world, *building, dinfo);
    }
    if (comps_post_pre_apply_damage(world, thing, dinfo)) return true;
    // Faction.Notify_BuildingTookDamage changes goodwill, which is out of
    // scope; then CompStunnable.ApplyDamage stuns the building
    // (StunHandler.Notify_DamageApplied).
    if (building->stunner.has_value()) detail::stun_notify_damage_applied(world, *building, *building->stunner, dinfo);
    return false;
  }
  const bool absorbed = comps_post_pre_apply_damage(world, thing, dinfo);
  // CombatExtended.AmmoThing.PreApplyDamage after ThingWithComps': the cook-off.
  if (thing.ammo_thing.has_value()) ce::ammo_thing_pre_apply_damage(world, thing, dinfo, absorbed);
  return absorbed;
}

// DamageWorker_Extinguish.Apply: the fire (the victim, else the fire attached
// to it) shrinks by 0.01 per point and goes out below Fire.MinFireSize; a
// pawn gets the damage def's hediff (CoveredInFirefoam) at the amount.
health::DamageResult apply_extinguish(World& world, Thing& victim, const DamageInfo& dinfo, Rand& rand) {
  Fire* fire = as_fire(victim);
  if (fire == nullptr || fire->destroyed) fire = attached_fire(victim);
  if (fire != nullptr && !fire->destroyed) {
    health::DamageResult ignored;
    base_apply(world, victim, dinfo, ignored, rand);
    fire->fire.fire_size -= dinfo.amount * 0.01f;
    if (fire->fire.fire_size < kMinFireSize) destroy(world, *fire);
  }
  if (Pawn* pawn = as_pawn(victim)) {
    if (dinfo.def->hediff == nullptr) throw std::logic_error(dinfo.def->def_name + " has no hediff to add");
    HediffRecord hediff = health::make_hediff(world, *pawn, *dinfo.def->hediff);
    health::hediff_severity_set(world, *pawn, hediff, dinfo.amount);
    health::add_hediff(world, *pawn, std::move(hediff), nullptr, &dinfo);
  }
  return {};
}

// DamageWorker_AddGlobal.Apply: a pawn gets the damage def's hediff on its
// whole body at the amount (Combat Extended's flashbang's Flashbanged);
// anything else takes nothing.
health::DamageResult apply_add_global(World& world, Thing& victim, const DamageInfo& dinfo) {
  if (Pawn* pawn = as_pawn(victim)) {
    if (dinfo.def->hediff == nullptr) throw std::logic_error(dinfo.def->def_name + " has no hediff to add");
    HediffRecord hediff = health::make_hediff(world, *pawn, *dinfo.def->hediff);
    health::hediff_severity_set(world, *pawn, hediff, dinfo.amount);
    health::add_hediff(world, *pawn, std::move(hediff), nullptr, &dinfo);
  }
  return {};
}

// DamageDef.Worker.Apply.
health::DamageResult apply_worker(World& world, Thing& thing, DamageInfo& dinfo, Rand& rand) {
  health::DamageResult result;
  const std::string& worker = dinfo.def->worker_class;
  if (worker == "DamageWorker_Extinguish") return apply_extinguish(world, thing, dinfo, rand);
  if (worker == "DamageWorker_AddGlobal") return apply_add_global(world, thing, dinfo);
  const bool flame = worker == "DamageWorker_Flame";
  const bool add_injury = flame || worker == "DamageWorker_AddInjury" || worker == "DamageWorker_Cut" ||
                          worker == "DamageWorker_Stab" || worker == "DamageWorker_Blunt" ||
                          worker == "DamageWorker_Scratch" || worker == "DamageWorker_Bite" ||
                          worker == "DamageWorker_Frostbite" || worker == "DamageWorker_Nerve" ||
                          worker == "DamageWorker_Vaporize";
  if (!add_injury && worker != "DamageWorker_Stun" && worker != "DamageWorker") {
    throw std::invalid_argument("unsupported damage worker " + worker);
  }
  // DamageWorker_Flame.Apply reads the victim's map before the base worker.
  const bool on_map = thing.spawned;
  Pawn* pawn = as_pawn(thing);
  if (pawn != nullptr && add_injury) {
    if (world.ruleset() == Ruleset::CombatExtended) {
      ce::apply_to_pawn(world, *pawn, dinfo, result, rand);
    } else {
      add_injury::apply_to_pawn(world, *pawn, dinfo, result, rand, &apply_damage_to_part);
    }
  } else {
    // DamageWorker.Apply: nothing on a pawn, which has no hit points.
    base_apply(world, thing, dinfo, result, rand);
  }
  if (worker == "DamageWorker_Stun") result.stunned = true;
  if (flame && on_map) {
    // DamageWorker_Flame: a hit that was not deflected may set the victim
    // alight (only pawns catch fire); the ash left by a burnt thing is filth,
    // which is deferred.
    if (!result.deflected && !dinfo.instant_permanent_injury &&
        rand.chance(chance_to_attach_fire_from_event(world, thing))) {
      try_attach_fire(world, thing, rand.range(0.15f, 0.25f), dinfo.instigator);
    }
  }
  return result;
}

// ThingWithComps.PostApplyDamage's comp pass: CompExplosive.PostPostApplyDamage
// is the only one modelled on the things combat damages.
void comps_post_post_apply_damage(World& world, Thing& thing, const DamageInfo& dinfo) {
  if (thing.explosive.has_value()) detail::explosive_post_post_apply_damage(world, thing, dinfo);
}

// Pawn.PostApplyDamage (the comps, the blood chance, health, the mind state)
// and ThingWithComps.PostApplyDamage (the comps) for the rest; Building's
// repairable lister is out of scope.
void post_apply_damage_to(World& world, Thing& thing, const DamageInfo& dinfo, float total_damage_dealt,
                          Rand& rand) {
  comps_post_post_apply_damage(world, thing, dinfo);
  Pawn* pawn = as_pawn(thing);
  if (pawn == nullptr) return;
  // The blood filth is not made; its chance is drawn.
  if (dinfo.def->makes_blood && health::can_bleed(*pawn) && !dinfo.instant_permanent_injury &&
      total_damage_dealt > 0.0f) {
    static_cast<void>(rand.chance(0.5f));
  }
  health::post_apply_damage(world, *pawn, dinfo, total_damage_dealt);
  if (pawn->dead()) return;
  if (world.listener != nullptr) world.listener->mind_damage_taken(world, *pawn, dinfo);
  // The Anomaly infection pathways are out of scope.
}

}  // namespace

health::DamageResult take_damage(World& world, Thing& thing, DamageInfo dinfo) {
  if (dinfo.def == nullptr) throw std::logic_error("DamageInfo has no DamageDef");
  if (thing.destroyed || dinfo.amount == 0.0f) return {};
  for (const DamageMultiplier& multiplier : thing.def->damage_multipliers) {
    if (multiplier.damage_def == dinfo.def) {
      dinfo.amount = static_cast<float>(mathf::round_to_int(dinfo.amount * multiplier.multiplier));
    }
  }
  if (pre_apply_damage_to(world, thing, dinfo)) return {};
  if (world.replay_lock != nullptr) {
    const DamageLockResult locked = world.replay_lock->on_take_damage(world, thing, dinfo);
    if (locked.applied) {
      health::DamageResult result;
      result.total_damage_dealt = locked.total_damage_dealt;
      result.wounded = locked.total_damage_dealt > 0.0f && dinfo.def->harms_health;
      if (dinfo.def->harms_health && thing.spawned_or_any_parent_spawned()) {
        world.notify_damage_taken(thing, result.total_damage_dealt);
      }
      if (world.listener != nullptr) world.listener->damage_applied(world, thing, dinfo, result.total_damage_dealt);
      if (Pawn* pawn = as_pawn(thing); pawn != nullptr && !pawn->dead()) {
        if (world.listener != nullptr) world.listener->mind_damage_taken(world, *pawn, dinfo);
      }
      return result;
    }
  }
  const bool spawned_or_any_parent_spawned = thing.spawned_or_any_parent_spawned();
  Rand rand = detail::open_stream(world, thing, rng::kDamageApplication);
  health::DamageResult result = apply_worker(world, thing, dinfo, rand);
  if (dinfo.def->harms_health && spawned_or_any_parent_spawned) {
    world.notify_damage_taken(thing, result.total_damage_dealt);
  }
  if (world.listener != nullptr) world.listener->damage_applied(world, thing, dinfo, result.total_damage_dealt);
  // Hediff.Notify_PawnDamagedThing acts only in Hediff_Scaria (a disease, out
  // of scope); the external violence filth, records and quest signals are
  // left out.
  // An incendiary damage type may set a flammable victim alight; the size is
  // drawn even when the victim cannot carry a fire (only pawns do).
  if (!thing.destroyed && !dinfo.def->ignite_chance_by_target_flammability.empty() && flammable_now(world, thing) &&
      rand.chance(dinfo.def->ignite_chance_by_target_flammability.evaluate(flammability_of(world, thing)))) {
    try_attach_fire(world, thing, rand.range(0.55f, 0.85f), dinfo.instigator);
  }
  post_apply_damage_to(world, thing, dinfo, result.total_damage_dealt, rand);
  // Building_Battery.PostApplyDamage: only flame damage can light a charged battery's fuse.
  if (Building* battery = as_building(thing);
      world.simulate_power_nets && battery != nullptr && battery->power && !battery->destroyed &&
      is_a(*battery, "Building_Battery") && battery->power->battery_wick_ticks == 0 &&
      dinfo.def->def_name == "Flame" && rand.value() < 0.05f && battery->power->stored_energy > 500.0f) {
    battery->power->battery_wick_ticks = rand.range(70, 150);
  }
  return result;
}

}  // namespace rwsim::combat
