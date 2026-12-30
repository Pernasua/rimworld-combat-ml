#include "native_attacks.hpp"

#include <algorithm>

#include "rwsim/ai/anomaly.hpp"
#include "rwsim/combat/ability.hpp"
#include "rwsim/combat/combat.hpp"
#include "rwsim/combat/mech_support.hpp"
#include "rwsim/combat/projectile.hpp"
#include "rwsim/combat/resurrection.hpp"
#include "rwsim/data/ability_defs.hpp"
#include "rwsim/data/damage_defs.hpp"
#include "rwsim/data/job_defs.hpp"
#include "rwsim/data/pawn_kind_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/env/usable.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/world/faction.hpp"

namespace rwsim::env::detail {

NativeAbility native_attack(const Pawn& enemy, const AbilityDef& ability) {
  // JobGiver_NociosphereFight chooses its own shots, without consulting aiCanUse.
  if (!ability.hostile || !ability.verb_properties || is_shambler(enemy)) return {};
  const auto& verb = ability.verb();
  if (!ability.ai_can_use) {
    const auto* sphere = enemy.def->comp_properties<CompProperties_Nociosphere>();
    if (!sphere || std::ranges::find(sphere->attacks, &ability, &NociosphereAttack::ability) == sphere->attacks.end()) {
      return {};
    }
  }
  if (verb.launches_projectile()) return {NativeAttack::Shot, verb.default_projectile};
  if (verb.verb_class == "Verb_CastAbilityConsumeLeap") return {NativeAttack::Consume};
  if (verb.verb_class == "Verb_EntitySkip") return {NativeAttack::Teleport};
  // Use the first combat effect, in definition order. EggSpew sprays
  // sludge first, then launches a zero-damage egg sac.
  for (const auto& effect : ability.comps) {
    if (effect->comp == AbilityCompClass::LaunchProjectile) {
      const auto* launch = effect->as<CompProperties_AbilityLaunchProjectile>();
      if (launch && launch->projectile_def && launch->projectile_def->projectile) {
        return {NativeAttack::Launch, launch->projectile_def};
      }
    }
    if (effect->comp == AbilityCompClass::SprayLiquid || effect->comp == AbilityCompClass::FireSpew) {
      return {NativeAttack::Spray};
    }
    if (effect->comp == AbilityCompClass::AnimalRoar) return {NativeAttack::Roar};
    if (effect->comp == AbilityCompClass::Explosion) return {NativeAttack::Pulse};
    if (!ability.ai_can_use && effect->as<CompProperties_AbilityGiveHediffPsychic>()) return {NativeAttack::Pulse};
  }
  return {};
}

NativeAttacks native_attacks(World& world, const Pawn& enemy, const Pawn& observer) {
  NativeAttacks row;
  row.shambler = is_shambler(enemy);
  row.ghoul = enemy.mutant != nullptr && enemy.mutant->def_name == "Ghoul";
  row.can_attack_crawling = can_attack_while_crawling(enemy);
  row.crawling = health::crawling(world, enemy);
  row.airborne = enemy.flight.airborne();
  const auto allied = [&](const Pawn& pawn) {
    const auto* side = world.find_faction(observer.faction);
    const auto* other = world.find_faction(pawn.faction);
    return side && other && (side == other || relation_kind_with(*side, *other) == FactionRelationKind::Ally);
  };
  if (enemy.combat.digestion) {
    row.digesting = true;
    row.digesting_ally = allied(*enemy.combat.digestion->victim);
  }
  const auto& job = enemy.ai.cur_job;
  if (job && job->def->def_name == "RevenantAttack" && job->target_a.has_thing()) {
    const auto* victim = as_pawn(*job->target_a.thing);
    row.hypnotizing = victim && victim->combat.stunner.hypnosis_ticks_left > 0;
    row.hypnotizing_ally = row.hypnotizing && allied(*victim);
  }

  row.death_refusal_uses = combat::death_refusal_uses(enemy);
  if (row.shambler) return row;
  row.carrier_reserve = combat::carrier_reserve(enemy);
  row.carrier_ready = combat::ready_reinforcements(world, enemy);
  const ThingDef* shot = nullptr;
  const AbilityState* shot_ability = nullptr;
  for (const AbilityState* ability : combat::all_abilities_for_reading(enemy)) {
    if (ability->def->def_name == "ResurrectionMech") {
      row.resurrect_charges = ability->resurrection_charges;
      row.resurrect_cooldown = combat::cooldown_ticks_remaining(world, *ability);
      row.resurrect_range = combat::effective_range(world, enemy, *ability);
      row.resurrect_radius = ability->def->effect_radius();
      row.resurrecting = combat::casting(enemy, *ability);
      continue;
    }
    const auto [attack, projectile] = native_attack(enemy, *ability->def);
    if (attack == NativeAttack::None) continue;
    const float range = combat::effective_range(world, enemy, *ability);
    const int cooldown = combat::cooldown_ticks_remaining(world, *ability);
    switch (attack) {
      case NativeAttack::Shot:
      case NativeAttack::Launch:
        if (!shot || cooldown < row.innate_cooldown) {
          shot = projectile;
          shot_ability = ability;
          row.innate_range = range;
          row.innate_cooldown = cooldown;
        }
        break;
      case NativeAttack::Consume:
        row.consume_range = range;
        row.consume_cooldown = cooldown;
        for (const auto& effect : ability->def->comps) {
          if (const auto* leap = effect->as<CompProperties_ConsumeLeap>()) {
            row.consume_body_eligible = body_size(observer) <= leap->max_body_size;
          }
        }
        break;
      case NativeAttack::Spray:
        row.spray_range = range;
        row.spray_cooldown = cooldown;
        break;
      case NativeAttack::Teleport:
        row.entity_skip_range = enemy.def->comp_properties<CompProperties_Nociosphere>()
                                   ? std::min(range, kNociosphereSkipRadius) : range;
        break;
      case NativeAttack::Roar: row.roar_range = range; break;
      case NativeAttack::Pulse: row.pulse_range = ability_blast_radius(*ability->def, range); break;
      case NativeAttack::None: break;
    }
  }
  if (shot && shot->projectile && shot_ability != nullptr) {
    const auto& round = *shot->projectile;
    row.innate_shot = true;
    row.innate_radius = round.explosion_radius;
    row.innate_overhead = round.fly_overhead;
    if (round.damage_def && round.damage_def->worker_class != "DamageWorker_Extinguish") {
      const combat::RangedHit hit = combat::ranged_hit(world, shot_ability->def->verb(), nullptr, shot);
      row.innate_damage = hit.damage;
      row.innate_armor_penetration = hit.armor_penetration;
    }
  }
  return row;
}

}  // namespace rwsim::env::detail
