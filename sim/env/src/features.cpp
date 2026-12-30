#include <algorithm>
#include <array>
#include <limits>
#include <stdexcept>
#include <string>

#include "ce_features.hpp"
#include "env_internal.hpp"
#include "native_attacks.hpp"
#include "rwsim/combat/ability.hpp"
#include "rwsim/combat/ce_ammo.hpp"
#include "rwsim/combat/ce_shooting.hpp"
#include "rwsim/combat/combat.hpp"
#include "rwsim/combat/mech_support.hpp"
#include "rwsim/combat/projectile_interceptor.hpp"
#include "rwsim/combat/turret.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/ability_defs.hpp"
#include "rwsim/data/body_defs.hpp"
#include "rwsim/data/ce_defs.hpp"
#include "rwsim/data/damage_defs.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/hediff_defs.hpp"
#include "rwsim/data/job_defs.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/pawn_kind_defs.hpp"
#include "rwsim/data/stat_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/env/usable.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/health/psychic_entropy.hpp"
#include "rwsim/stats/stat_def_of.hpp"
#include "rwsim/world/faction.hpp"
#include "rwsim/world/hostility.hpp"
#include "rwsim/world/mannable.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/stat_source.hpp"

namespace rwsim::env::detail {

float stat_value(const World& world, const Thing& thing, const StatDef& stat) {
  if (world.stats == nullptr) throw std::logic_error("env observations require World.stats");
  return world.stats->stat_value(thing, stat, true);
}

float stat_value(const World& world, const Thing& thing, std::string_view stat) {
  return stat_value(world, thing, world.pack().get<StatDef>(stat));
}

HealthSummary health_summary(const World& world, const Pawn& pawn) {
  struct CapacityDefs {
    const PawnCapacityDef& consciousness;
    const PawnCapacityDef& moving;
    const PawnCapacityDef& manipulation;
    const PawnCapacityDef& sight;
    explicit CapacityDefs(const DataPack& pack)
        : consciousness(pack.get<PawnCapacityDef>("Consciousness")),
          moving(pack.get<PawnCapacityDef>("Moving")),
          manipulation(pack.get<PawnCapacityDef>("Manipulation")),
          sight(pack.get<PawnCapacityDef>("Sight")) {}
  };
  const CapacityDefs& caps = world.pack().derived<CapacityDefs>();
  HealthSummary summary;
  summary.summary_health = health::summary_health_percent(pawn);
  summary.pain = health::pain_total(pawn);
  summary.consciousness = health::capacity_level(world, pawn, caps.consciousness);
  summary.moving = health::capacity_level(world, pawn, caps.moving);
  summary.manipulation = health::capacity_level(world, pawn, caps.manipulation);
  summary.sight = health::capacity_level(world, pawn, caps.sight);
  summary.bleed_rate = health::bleed_rate_total(pawn);
  const int ticks = health::ticks_until_death_due_to_blood_loss(pawn);
  summary.ticks_to_death_by_blood_loss = ticks == std::numeric_limits<int>::max() ? -1 : ticks;
  return summary;
}

namespace {

// ApparelProperties.CoversBodyPart: one of the apparel's body part groups is a
// group of the part.
bool apparel_covers(const Thing& apparel, const BodyPartRecord& part) {
  if (apparel.def == nullptr || !apparel.def->apparel) return false;
  for (const BodyPartGroupDef* group : apparel.def->apparel->body_part_groups) {
    if (group != nullptr && std::ranges::find(part.groups, group) != part.groups.end()) return true;
  }
  return false;
}

float overall_armor_def(const World& world, const Pawn& pawn, std::span<Thing* const> worn, const StatDef& stat) {
  const float natural = mathf::clamp01(stat_value(world, pawn, stat) / 2.0f);
  std::array<float, 32> stack_ratings{};
  std::vector<float> heap_ratings;
  float* apparel_ratings = stack_ratings.data();
  if (worn.size() > stack_ratings.size()) {
    heap_ratings.resize(worn.size());
    apparel_ratings = heap_ratings.data();
  }
  for (std::size_t i = 0; i < worn.size(); ++i) {
    apparel_ratings[i] = mathf::clamp01(stat_value(world, *worn[i], stat) / 2.0f);
  }
  float total = 0.0f;
  for (const BodyPartRecord* part : health::body(pawn).all_parts) {
    float unblocked = 1.0f - natural;
    for (std::size_t i = 0; i < worn.size(); ++i) {
      if (apparel_covers(*worn[i], *part)) unblocked *= 1.0f - apparel_ratings[i];
    }
    total += part->coverage_abs * (1.0f - unblocked);
  }
  return mathf::clamp(total * 2.0f, 0.0f, 2.0f);
}

}  // namespace

float overall_armor(const World& world, const Pawn& pawn, std::string_view stat) {
  return overall_armor(world, pawn, pawn.apparel, stat);
}

float overall_armor(const World& world, const Pawn& pawn, std::span<Thing* const> worn, std::string_view stat) {
  return overall_armor_def(world, pawn, worn, world.pack().get<StatDef>(stat));
}

float Armor::of(std::string_view stat) const {
  if (stat == "ArmorRating_Sharp") return sharp;
  if (stat == "ArmorRating_Blunt") return blunt;
  return stat == "ArmorRating_Heat" ? heat : 0.0f;
}

const std::vector<combat::ce::PartArmor>* Armor::ce_parts(std::string_view stat) const {
  if (stat == "ArmorRating_Sharp") return &ce_sharp;
  if (stat == "ArmorRating_Blunt") return &ce_blunt;
  return stat == "ArmorRating_Heat" ? &ce_heat : nullptr;
}

Armor armor_of(const World& world, const Pawn& pawn) { return armor_of(world, pawn, pawn.apparel); }

Armor armor_of(const World& world, const Pawn& pawn, std::span<Thing* const> worn) {
  const stats::StatDefOf& defs = stats::StatDefOf::of(world.pack());
  if (world.ruleset() != Ruleset::CombatExtended) {
    return {overall_armor_def(world, pawn, worn, defs.armor_rating_sharp),
            overall_armor_def(world, pawn, worn, defs.armor_rating_blunt),
            overall_armor_def(world, pawn, worn, defs.armor_rating_heat), {}, {}, {}};
  }
  Armor armor;
  combat::ce::part_armor(world, pawn, worn, defs.armor_rating_sharp, armor.ce_sharp);
  combat::ce::part_armor(world, pawn, worn, defs.armor_rating_blunt, armor.ce_blunt);
  combat::ce::part_armor(world, pawn, worn, defs.armor_rating_heat, armor.ce_heat);
  armor.sharp = combat::ce::overall_armor(armor.ce_sharp);
  armor.blunt = combat::ce::overall_armor(armor.ce_blunt);
  armor.heat = combat::ce::overall_armor(armor.ce_heat);
  return armor;
}

float ce_damage_share(const std::vector<combat::ce::PartArmor>& parts, float penetration, bool sharp, bool ambient) {
  float share = 0.0f;
  float coverage = 0.0f;
  for (const combat::ce::PartArmor& part : parts) {
    float kept = 1.0f;
    if (ambient) {
      kept = mathf::clamp01(1.0f + mathf::max(penetration, 0.0f) - part.rating);
    } else if (sharp && part.rating > penetration) {
      kept = 0.0f;
    } else if (penetration != 0.0f) {
      kept = mathf::clamp01((penetration - part.rating) / penetration);
    }
    share += kept * part.part->coverage;
    coverage += part.part->coverage;
  }
  return coverage > 0.0f ? share / coverage : 1.0f;
}

float armor_damage_factor(float armor_rating, float armor_penetration) {
  // A value below half the effective rating deflects, below the rating halves.
  const float effective = mathf::max(armor_rating - armor_penetration, 0.0f);
  const float deflect = mathf::min(effective * 0.5f, 1.0f);
  const float halve = mathf::min(effective, 1.0f) - deflect;
  return (1.0f - deflect - halve) + 0.5f * halve;
}

namespace {

// The armor stat a damage def's armor category reads, empty for none.
std::string_view armor_stat_of(const DamageDef* damage) {
  if (damage == nullptr || damage->armor_category == nullptr) return {};
  const std::string& category = damage->armor_category->def_name;
  return category == "Sharp" ? "ArmorRating_Sharp" : category == "Blunt" ? "ArmorRating_Blunt" : "ArmorRating_Heat";
}

}  // namespace

float hit_damage_share(const World& world, const DamageDef* damage, float penetration, const Armor& victim) {
  const std::string_view stat = armor_stat_of(damage);
  if (world.ruleset() != Ruleset::CombatExtended) return armor_damage_factor(victim.of(stat), penetration);
  const std::vector<combat::ce::PartArmor>* parts = victim.ce_parts(stat);
  if (parts == nullptr) return 1.0f;
  const DamageDefExtensionCE* extension = damage->mod_extension<DamageDefExtensionCE>();
  return ce_damage_share(*parts, penetration, stat == "ArmorRating_Sharp",
                         extension != nullptr && extension->is_ambient_damage);
}

namespace {

// The melee verb the Attack's melee slot takes and its data.
std::optional<combat::VerbInfo> melee_slot_verb(World& world, const Pawn& pawn) {
  if (!kind_def_of(pawn).can_melee_attack) return std::nullopt;
  const std::optional<VerbRef> ref = first_melee_verb(world, pawn);
  if (!ref) return std::nullopt;
  return combat::verb_info(world, pawn, *ref, LocalTarget::invalid());
}

// The melee hit of a pawn without a ranged main attack: the melee verb the
// Attack's melee slot takes.
void melee_hit(World& world, const Pawn& pawn, const std::optional<combat::VerbInfo>& info, WeaponSummary& row) {
  if (!info) return;
  row.hit_damage = info->damage_amount;
  row.hit_armor_penetration = info->armor_penetration;
  row.hit_damage_def = info->damage_def;
  if (world.ruleset() == Ruleset::CombatExtended) {
    row.hit_penetration = combat::ce::melee_penetration(world, pawn, info->ref);
  }
}

}  // namespace

std::optional<VerbRef> observed_weapon_verb(const World& world, const Pawn& pawn) {
  if (primary(pawn) != nullptr && primary(pawn)->def->is_ranged_weapon()) return primary_weapon_verb(world, pawn);
  if (primary(pawn) == nullptr && pawn.def->verbs.size() == 1 && pawn.def->verbs.front().ranged()) {
    return VerbRef{pawn.id, VerbSource::Native, 0, -1};
  }
  if (const auto gun = combat::mounted_gun(world, pawn)) return gun;
  if (is_shambler(pawn)) return std::nullopt;
  for (const AbilityState* ability : combat::all_abilities_for_reading(pawn)) {
    const AbilityDef& def = *ability->def;
    if (native_attack(pawn, def).kind == NativeAttack::Shot) {
      return combat::ability_verb_ref(pawn, *ability);
    }
  }
  return std::nullopt;
}

WeaponSummary weapon_summary(World& world, const Pawn& pawn) {
  const bool combat_extended = world.ruleset() == Ruleset::CombatExtended;
  const stats::StatDefOf& defs = stats::StatDefOf::of(world.pack());
  WeaponSummary row;
  row.melee_dps = stat_value(world, pawn, defs.melee_dps);
  const std::optional<combat::VerbInfo> melee = combat_extended ? melee_slot_verb(world, pawn) : std::nullopt;
  row.melee_armor_penetration = !combat_extended ? stat_value(world, pawn, defs.melee_armor_penetration)
                                : melee           ? melee->armor_penetration
                                                  : 0.0f;
  if (const auto ref = observed_weapon_verb(world, pawn)) {
    row = ranged_weapon(world, pawn, *ref, row);
    if (row.ranged) return row;
  }
  melee_hit(world, pawn, combat_extended ? melee : melee_slot_verb(world, pawn), row);
  return row;
}

WeaponSummary ranged_weapon(World& world, const Pawn& pawn, VerbRef ref, WeaponSummary row) {
  const bool combat_extended = world.ruleset() == Ruleset::CombatExtended;
  auto info = combat::verb_info(world, pawn, ref, LocalTarget::invalid());
  if (!info || !info->properties->ranged()) return row;
  const VerbProperties& verb = *info->properties;
  row.ranged = true;
  row.range = info->effective_range;
  row.min_range = info->effective_min_range;
  row.warmup_ticks = info->warmup_ticks;
  if (ref.source == VerbSource::Ability) {
    // The ability also limits repeated shots in CE's sustained damage calculation.
    const IntRange cooldown = combat::find_ability(pawn, ref.ability_id)->def->cooldown_ticks_range;
    info->cooldown_ticks = std::max(info->cooldown_ticks, (cooldown.min + cooldown.max) / 2);
  }
  row.cooldown_ticks = info->cooldown_ticks;
  row.burst_shots = combat_extended && verb.is_ce_launch_verb() ? combat::ce::shots_per_burst(world, pawn, ref)
                                                                : info->burst_shot_count;
  row.burst_interval_ticks = info->ticks_between_burst_shots;
  row.damage = info->damage_amount;
  row.armor_penetration = info->armor_penetration;
  const ThingDef* projectile = info->projectile;
  if (combat_extended && projectile != nullptr) {
    row.hit_penetration = combat::ce::round_penetration(world, *projectile, info->equipment_source);
  }
  if (projectile != nullptr && projectile->projectile) {
    row.stopping_power = projectile->projectile->stopping_power;
    row.explosion_radius = projectile->projectile->explosion_radius;
  }
  row.hit_damage_def = info->damage_def;
  if (info->damage_def && info->damage_def->armor_category) {
    const auto* stat = info->damage_def->armor_category->armor_rating_stat;
    if (stat) row.armor_stat = stat->def_name;
  }
  row.hit_damage = row.damage;
  row.hit_armor_penetration = row.armor_penetration;
  row.can_target_locations = verb.target_params.can_target_locations;
  const int cycle = row.warmup_ticks + row.cooldown_ticks + (row.burst_shots - 1) * row.burst_interval_ticks;
  row.ranged_dps = cycle > 0 ? row.damage * static_cast<float>(row.burst_shots) * 60.0f / static_cast<float>(cycle) : 0.0f;
  const Thing* equipment = info->equipment_source;
  const auto accuracy = [&](std::string_view stat, float base) {
    return equipment != nullptr ? stat_value(world, *equipment, stat) : base;
  };
  row.accuracy_touch = accuracy("AccuracyTouch", verb.accuracy_touch);
  row.accuracy_short = accuracy("AccuracyShort", verb.accuracy_short);
  row.accuracy_medium = accuracy("AccuracyMedium", verb.accuracy_medium);
  row.accuracy_long = accuracy("AccuracyLong", verb.accuracy_long);
  if (combat_extended && verb.is_ce_launch_verb()) {
    // The gun in the aim mode it holds: CE's warmup with the aim, its
    // sustained damage and its accuracy (CE's guns have no accuracy stats).
    const CeModeNumbers numbers =
        ce_mode_numbers(world, pawn, *info, current_aim_mode(world, ref), row.burst_shots, row.damage);
    row.warmup_ticks = numbers.warmup_ticks;
    row.ranged_dps = numbers.dps;
    row.accuracy_touch = numbers.accuracy[0];
    row.accuracy_short = numbers.accuracy[1];
    row.accuracy_medium = numbers.accuracy[2];
    row.accuracy_long = numbers.accuracy[3];
  }
  return row;
}

bool fleeing(const Pawn& pawn) {
  if (pawn.in_mental_state() && pawn.mental_state_def()->state_class == "MentalState_PanicFlee") return true;
  const JobDef* job = cur_job_def(pawn);
  return job != nullptr && (job->def_name == "Flee" || job->def_name == "FleeAndCower");
}

const ShieldState* live_shield(const Pawn& pawn) {
  if (!pawn.combat.shield.has_value()) return nullptr;
  const ThingId source = pawn.combat.shield->apparel;
  if (source == pawn.id && pawn.def->comp_properties<CompProperties_Shield>() != nullptr) {
    return &*pawn.combat.shield;
  }
  for (const Thing* apparel : pawn.apparel) {
    if (apparel != nullptr && !apparel->destroyed && apparel->id == source &&
        apparel->def->comp_properties<CompProperties_Shield>() != nullptr) {
      return &*pawn.combat.shield;
    }
  }
  return nullptr;
}

float shield_fraction(const World& world, const Pawn& pawn) {
  const ShieldState* shield = live_shield(pawn);
  if (shield == nullptr) return 0.0f;
  const Thing* apparel = world.find(shield->apparel);
  if (apparel == nullptr) return 0.0f;
  const float max_energy = stat_value(world, *apparel, "EnergyShieldEnergyMax");
  return max_energy > 0.0f ? mathf::clamp01(shield->energy / max_energy) : 0.0f;
}

int carried_combat_drugs(const Pawn& pawn) {
  int count = 0;
  for (const Thing* item : pawn.inventory) {
    const CompProperties_Drug* drug = item->def->comp_properties<CompProperties_Drug>();
    if (drug != nullptr && drug->is_combat_enhancing_drug) count += item->stack_count;
  }
  return count;
}

int carried_medicine(const Pawn& pawn) {
  int count = 0;
  for (const Thing* item : pawn.inventory) count += item->def->is_medicine() ? item->stack_count : 0;
  return count;
}

float best_carried_medicine_potency(const World& world, const Pawn& pawn) {
  float best = 0.0f;
  for (const Thing* item : pawn.inventory) {
    if (item->def->is_medicine()) best = mathf::max(best, stat_value(world, *item, "MedicalPotency"));
  }
  return best;
}

int warmup_ticks_left(const Pawn& pawn) {
  return pawn.combat.stance.kind == StanceKind::Warmup ? pawn.combat.stance.ticks_left : 0;
}

int cooldown_ticks_left(const Pawn& pawn) {
  return pawn.combat.stance.kind == StanceKind::Cooldown ? pawn.combat.stance.ticks_left : 0;
}

int burst_shots_left(const Pawn& pawn) {
  const VerbRef verb = pawn.combat.stance.verb;
  if (!verb.is_valid()) return 0;
  for (const VerbInstance& instance : pawn.combat.verbs) {
    if (instance.ref == verb) return instance.state == VerbState::Bursting ? instance.burst_shots_left : 0;
  }
  return 0;
}

const Thing* aim_target(const Pawn& pawn) {
  if (pawn.combat.stance.busy() && pawn.combat.stance.focus.thing != nullptr) return pawn.combat.stance.focus.thing;
  if (pawn.ai.cur_job && pawn.ai.cur_job->target_a.thing != nullptr && !cur_job_cleared(pawn)) {
    const std::string& job = pawn.ai.cur_job->def->def_name;
    if (job == "AttackStatic" || job == "AttackMelee" || job == "UseVerbOnThing") return pawn.ai.cur_job->target_a.thing;
  }
  return nullptr;
}

bool intent_visible(const DecisionContext& ctx, const Participant* mate) {
  return ctx.tier().see_intents && mate != nullptr && mate->controller != ControllerKind::Vanilla;
}

const Thing* teammate_target(const DecisionContext& ctx, const Pawn& mate) {
  if (mate.downed()) return nullptr;
  if (const Thing* aim = aim_target(mate)) return aim;
  if (mate.ai.intent.kind != IntentKind::Attack) return nullptr;
  return intent_visible(ctx, ctx.episode->participant(mate.id)) ? mate.ai.intent.target.thing : nullptr;
}

bool turret_can_fire(const World& world, const Building& turret) {
  if (!turret.spawned || !combat::turret_active(world, turret) || combat::turret_stunned(turret) ||
      (turret.mannable && !manned_now(world, turret))) {
    return false;
  }
  if (world.ruleset() == Ruleset::CombatExtended) {
    // Building_TurretGunCE.TryStartShootSomething checks the reload and
    // CompAmmoUser.CanBeFiredNow; turrets without CompAmmoUser fall through to
    // verb availability. Observation must not initiate a reload.
    if (combat::ce::turret_reloading(turret)) return false;
    const Thing* gun = turret.turret->gun;
    if (gun == nullptr) return false;
    if (combat::ce::has_ammo_user(*gun)) return combat::ce::can_be_fired_now(world, *gun);
  }
  return combat::verb_available(world, turret, combat::turret_attack_verb(world, turret));
}

Cell target_cell(const LocalTarget& target) { return target.is_valid() ? target.cell_of() : Cell::invalid(); }

namespace {

// The product of the pain factors HediffSet.CalculatePain applies after the
// offsets: each hediff's, the active genes', each trait's.
float pain_factor_product(const Pawn& pawn) {
  float factor = 1.0f;
  for (const HediffRecord& hediff : pawn.health.hediffs) factor *= health::pain_factor(hediff);
  float gene_factor = 1.0f;
  for (const GeneRecord& gene : pawn.genes) {
    if (gene_active(pawn, gene)) gene_factor *= gene.def->pain_factor;
  }
  factor *= gene_factor;
  for (const TraitRecord& trait : pawn.traits) factor *= trait.def->data_at_degree(trait.degree)->pain_factor;
  return factor;
}

// Hits a shield belt absorbs before one reaches the body: CompShield's
// pre-absorb takes ranged and explosive damage while the belt is not
// resetting, the breaking hit included.
int shield_hits(const World& world, const Pawn& victim, float damage, const DamageDef& def) {
  const ShieldState* shield = live_shield(victim);
  if (shield == nullptr || shield->ticks_to_reset > 0 || def.ignore_shields ||
      (!def.is_ranged && !def.is_explosive)) {
    return 0;
  }
  const Thing* apparel = world.find(shield->apparel);
  const CompProperties_Shield* props =
      apparel != nullptr ? apparel->def->comp_properties<CompProperties_Shield>() : nullptr;
  if (props == nullptr) return 0;
  const float per_hit = damage * props->energy_loss_per_damage;
  if (!(per_hit > 0.0f)) return kMaxShotsToDown;
  return mathf::floor_to_int(shield->energy / per_hit) + 1;
}

}  // namespace

int shots_to_down(const World& world, const WeaponSummary& attacker, const Pawn& victim, const Armor& victim_armor) {
  if (victim.downed() || victim.dead()) return 0;
  const DamageDef* def = attacker.hit_damage_def;
  if (def == nullptr || !(attacker.hit_damage > 0.0f) || def->hediff == nullptr || !def->hediff->injury_props) {
    return kMaxShotsToDown;
  }
  if (kind_def_of(victim).ignores_pain_shock || !victim.def->race->is_flesh()) return kMaxShotsToDown;
  const float pain_per_damage =
      def->hediff->injury_props->pain_per_severity / health_scale(victim) * pain_factor_product(victim);
  if (!(pain_per_damage > 0.0f)) return kMaxShotsToDown;
  const float margin = stat_value(world, victim, "PainShockThreshold") - health::pain_total(victim);
  if (margin <= 0.0f) return 0;
  const float hit = attacker.hit_damage * hit_damage_share(world, def, attacker.hit_armor_penetration, victim_armor);
  if (!(hit > 0.0f)) return kMaxShotsToDown;
  const int body = mathf::ceil_to_int(margin / pain_per_damage / hit);
  return mathf::min(body + shield_hits(world, victim, attacker.hit_damage, *def), kMaxShotsToDown);
}

EffectTicks effect_ticks_left(const Pawn& pawn) {
  EffectTicks out;
  for (const HediffRecord& hediff : pawn.health.hediffs) {
    if (!health::has_disappears_comp(hediff)) continue;
    int& longest = hediff.def->is_bad ? out.debuff : out.buff;
    longest = mathf::max(longest, hediff.ticks_to_disappear);
  }
  return out;
}

int ready_usables(World& world, Pawn& pawn) {
  if (is_shambler(pawn)) return 0;
  std::vector<Usable> usables;
  usable_things(world, pawn, usables);
  int ready = combat::ready_reinforcements(world, pawn) > 0 ? 1 : 0;
  for (const Usable& usable : usables) ready += usable_ready(world, pawn, usable) ? 1 : 0;
  for (const AbilityState* ability : combat::all_abilities_for_reading(pawn)) {
    const AbilityDef& def = *ability->def;
    const bool native = def.def_name == "ResurrectionMech" || native_attack(pawn, def).kind != NativeAttack::None;
    if (native && !ability_covered(def) &&
        combat::can_cast(world, pawn, *ability) && !combat::casting(pawn, *ability)) {
      ++ready;
    }
  }
  return ready;
}

bool berserk(const Pawn& pawn) {
  const MentalStateDef* state = pawn.mental_state_def();
  return state != nullptr && state->state_class.starts_with("MentalState_Berserk");
}

Psychic psychic(const World& world, const Pawn& pawn) {
  Psychic out;
  if (!health::has_psychic_entropy_tracker(pawn)) return out;
  out.sensitivity = stat_value(world, pawn, "PsychicSensitivity");
  out.entropy_fraction = health::entropy_relative_value(world, pawn);
  out.psylink_level = health::psylink_level(pawn);
  if (out.psylink_level > 0) {
    out.psyfocus = mathf::clamp01(health::current_psyfocus(pawn));
    out.max_entropy = health::max_entropy(world, pawn);
  }
  return out;
}

ShieldCover shield_cover(const World& world, const Pawn& pawn) {
  ShieldCover out;
  if (!pawn.spawned) return out;
  const Vector3 at = pawn.position.to_vector3_shifted();
  for (const Thing* thing : world.map().lister_things().things_in_group(ThingRequestGroup::ProjectileInterceptor)) {
    if (!thing->spawned || !combat::interceptor_active(world, *thing)) continue;
    const CompProperties_ProjectileInterceptor& props = combat::interceptor_props(*thing);
    if (!props.intercept_ground_projectiles) continue;
    const Vector3 center = thing->position.to_vector3_shifted();
    const float dx = at.x - center.x;
    const float dz = at.z - center.z;
    if (dx * dx + dz * dz > props.radius * props.radius) continue;
    out.any = true;
    const Faction* faction = thing->faction != kNoFaction ? world.find_faction(thing->faction) : nullptr;
    const bool hostile_bubble = faction != nullptr && hostile_to(world, pawn, faction);
    if (!hostile_bubble) out.friendly = true;
    if (props.intercept_outgoing_projectiles && (faction == nullptr || hostile_bubble)) out.hostile = true;
  }
  return out;
}

}  // namespace rwsim::env::detail
