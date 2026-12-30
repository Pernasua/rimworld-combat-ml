#include "rwsim/combat/combat.hpp"
#include "internal.hpp"

#include <stdexcept>
#include <vector>

#include "rwsim/combat/rng_purposes.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/damage_defs.hpp"
#include "rwsim/data/hediff_defs.hpp"
#include "rwsim/data/job_defs.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/stats/stat_def_of.hpp"
#include "rwsim/stats/verb_stats.hpp"
#include "rwsim/world/hostility.hpp"
#include "rwsim/world/listener.hpp"
#include "rwsim/world/replay_lock.hpp"
#include "rwsim/world/stat_source.hpp"

namespace rwsim::combat {
namespace {

using detail::VerbDefinition;

// Verb_MeleeAttackDamage.MeleeDamageRandomFactorMin and Max.
constexpr float kMeleeDamageRandomFactorMin = 0.8f;
constexpr float kMeleeDamageRandomFactorMax = 1.2f;
// Pawn_StanceTracker.StaggerMeleeAttackTicks.
constexpr int kStaggerMeleeAttackTicks = 95;

const StatSource& require_stats(const World& world) {
  if (world.stats == nullptr) throw std::logic_error("melee attacks require World.stats");
  return *world.stats;
}

// Verb_MeleeAttack.IsTargetImmobile: anything but a pawn that is up and
// standing.
bool is_target_immobile(const Thing& thing) {
  const Pawn* pawn = as_pawn(thing);
  if (thing.def->category == ThingCategory::Pawn && pawn != nullptr && !pawn->downed()) {
    return health::posture(*pawn) != PawnPosture::Standing;
  }
  return true;
}

// Verb_MeleeAttack.GetNonMissChance. The Ideology darkness offsets
// (DarknessCombatUtility) need rooms and are deferred.
float non_miss_chance(const World& world, const Pawn& caster, const Thing& target, bool surprise_attack) {
  if (surprise_attack || is_target_immobile(target)) return 1.0f;
  const stats::StatDefOf& defs = stats::StatDefOf::of(world.pack());
  return require_stats(world).stat_value(caster, defs.melee_hit_chance, true);
}

// Whether the pawn's stance is busy with a verb that is not a melee attack
// (Stance_Busy { verb: not null } with !verb.verbProps.IsMeleeAttack).
bool busy_with_non_melee_verb(const World& world, Pawn& pawn) {
  const Stance& stance = pawn.combat.stance;
  if (!stance.busy() || !stance.verb.is_valid()) return false;
  if (const VerbInstance* instance = detail::find_verb_instance(pawn, stance.verb)) return !instance->is_melee_attack;
  const std::optional<detail::VerbDefinition> definition = detail::resolve_verb(world, pawn, stance.verb);
  return definition.has_value() && !definition->properties->is_melee_attack();
}

// Verb_MeleeAttack.GetDodgeChance. A pawn busy aiming or cooling down with a
// verb that is not melee cannot dodge. The darkness offsets are deferred.
float dodge_chance(const World& world, Thing& target, bool surprise_attack) {
  if (surprise_attack || is_target_immobile(target)) return 0.0f;
  Pawn* pawn = as_pawn(target);
  if (pawn == nullptr) return 0.0f;
  if (busy_with_non_melee_verb(world, *pawn)) return 0.0f;
  const stats::StatDefOf& defs = stats::StatDefOf::of(world.pack());
  return require_stats(world).stat_value(*pawn, defs.melee_dodge_chance, true);
}

// DamageInfo's constructor with a negative angle draws one, then
// DamageInfo.SetAngle(direction) replaces it with the direction's yaw, or
// draws again for a zero direction.
float melee_damage_angle(Cell direction, Rand& rand) {
  static_cast<void>(rand.range_inclusive(0, 359));
  if (direction.x != 0 || direction.z != 0) {
    float angle = mathf::atan2(static_cast<float>(direction.x), static_cast<float>(direction.z)) * mathf::kRad2Deg;
    if (angle < 0.0f) angle += 360.0f;
    return angle;
  }
  return static_cast<float>(rand.range_inclusive(0, 359));
}

// ExtraDamage.AdjustedDamageAmount(verb, caster) and
// AdjustedArmorPenetration(verb, caster).
float extra_damage_amount(const ExtraDamage& extra, const stats::VerbStats& verb_stats,
                          const VerbDefinition& definition, const Pawn& caster) {
  return extra.amount * verb_stats.damage_factor_for(*definition.properties, definition.tool, &caster,
                                                     definition.hediff_source ? &*definition.hediff_source : nullptr);
}
float extra_armor_penetration(const ExtraDamage& extra, const stats::VerbStats& verb_stats,
                              const VerbDefinition& definition, const Pawn& caster) {
  if (extra.armor_penetration < 0.0f) return extra_damage_amount(extra, verb_stats, definition, caster) * 0.015f;
  return extra.armor_penetration;
}

// Verb_MeleeAttackDamage.ApplyMeleeDamageToTarget over DamageInfosToApply.
// The game enumerates the DamageInfos lazily: each one's draws come before
// the check that the target still stands, and the last result is returned.
health::DamageResult apply_melee_damage(World& world, Pawn& caster, const VerbDefinition& definition, Thing& target,
                                        bool surprise_attack, Rand& rand) {
  const VerbProperties& properties = *definition.properties;
  const stats::StatDefOf& defs = stats::StatDefOf::of(world.pack());
  const stats::VerbStats verb_stats(require_stats(world), defs);
  const stats::HediffVerbSource* hediff_source = definition.hediff_source ? &*definition.hediff_source : nullptr;
  float amount = verb_stats.melee_damage_amount(properties, definition.tool, &caster, definition.equipment,
                                                hediff_source);
  const float armor_penetration =
      verb_stats.armor_penetration(properties, definition.tool, &caster, definition.equipment, hediff_source);
  const DamageDef* damage_def = properties.melee_damage_def;
  const HediffDef* weapon_hediff = nullptr;
  amount = rand.range(amount * kMeleeDamageRandomFactorMin, amount * kMeleeDamageRandomFactorMax);
  // VerbProperties.AdjustedLinkedBodyPartsGroup.
  const BodyPartGroupDef* body_part_group =
      definition.tool != nullptr ? definition.tool->linked_body_parts_group : properties.linked_body_parts_group;
  if (amount >= 1.0f) {
    if (definition.ref.source == VerbSource::Hediff) {
      const HediffRecord* hediff = health::find_hediff(caster, definition.ref.hediff_load_id);
      if (hediff == nullptr) throw std::logic_error(describe(caster) + " lost the hediff of its melee verb");
      weapon_hediff = hediff->def;
    }
  } else {
    amount = 1.0f;
    damage_def = &world.pack().get<DamageDef>("Blunt");
  }
  const ThingDef* source = definition.equipment != nullptr ? definition.equipment->def : caster.def;
  const QualityCategory quality =
      definition.equipment != nullptr ? definition.equipment->quality.value_or(QualityCategory::Normal)
                                      : QualityCategory::Normal;
  const Cell direction = target.position - caster.position;
  const bool instigator_guilty = !caster.drafted;
  const auto base_dinfo = [&](const DamageDef* def, float damage, float penetration) {
    DamageInfo dinfo;
    dinfo.def = def;
    dinfo.amount = damage;
    dinfo.armor_penetration = penetration;
    dinfo.instigator = &caster;
    dinfo.weapon = source;
    dinfo.instigator_guilty = instigator_guilty;
    dinfo.height = BodyPartHeight::Undefined;
    dinfo.depth = BodyPartDepth::Outside;
    dinfo.weapon_body_part_group = body_part_group;
    dinfo.weapon_hediff = weapon_hediff;
    dinfo.angle = melee_damage_angle(direction, rand);
    return dinfo;
  };

  health::DamageResult result;
  DamageInfo first = base_dinfo(damage_def, amount, armor_penetration);
  first.tool = definition.tool;
  first.weapon_quality = quality;
  if (target.destroyed) return result;
  result = take_damage(world, target, first);

  if (definition.tool != nullptr) {
    for (const ExtraDamage& extra : definition.tool->extra_melee_damages) {
      if (!rand.chance(extra.chance)) continue;
      const float extra_amount = rand.range(extra.amount * kMeleeDamageRandomFactorMin,
                                            extra.amount * kMeleeDamageRandomFactorMax);
      // Its own DamageInfo constructor sets neither the instigator's guilt
      // nor the quality.
      DamageInfo dinfo = base_dinfo(extra.def, extra_amount,
                                    extra_armor_penetration(extra, verb_stats, definition, caster));
      dinfo.instigator_guilty = true;
      if (target.destroyed) return result;
      result = take_damage(world, target, dinfo);
    }
  }

  const auto has_extra = [](const std::optional<SurpriseAttackProps>& props) {
    return props.has_value() && !props->extra_melee_damages.empty();
  };
  const bool tool_surprise = definition.tool != nullptr && has_extra(definition.tool->surprise_attack);
  if (!surprise_attack || (!has_extra(properties.surprise_attack) && !tool_surprise)) return result;
  std::vector<const ExtraDamage*> surprise_damages;
  if (properties.surprise_attack.has_value()) {
    for (const ExtraDamage& extra : properties.surprise_attack->extra_melee_damages) surprise_damages.push_back(&extra);
  }
  if (tool_surprise) {
    for (const ExtraDamage& extra : definition.tool->surprise_attack->extra_melee_damages) {
      surprise_damages.push_back(&extra);
    }
  }
  for (const ExtraDamage* extra : surprise_damages) {
    const int extra_amount = rand.round_random(extra_damage_amount(*extra, verb_stats, definition, caster));
    DamageInfo dinfo = base_dinfo(extra->def, static_cast<float>(extra_amount),
                                  extra_armor_penetration(*extra, verb_stats, definition, caster));
    dinfo.instigator_guilty = true;
    if (target.destroyed) return result;
    result = take_damage(world, target, dinfo);
  }
  return result;
}

bool social_fighting(const Pawn& pawn) {
  const MentalStateDef* state = pawn.mental_state_def();
  return state != nullptr && state->def_name == "SocialFighting";
}

}  // namespace

namespace detail {

bool try_cast_shot_melee(World& world, Pawn& caster, VerbRef ref) {
  if (!caster.spawned) return false;
  if (caster.combat.full_body_busy()) return false;
  const VerbDefinition definition = require_verb(world, caster, ref);
  const VerbInstance& verb = verb_instance(world, caster, ref);
  Thing* thing = verb.current_target.thing;
  const bool surprise_attack = verb.surprise_attack;
  if (thing == nullptr) throw std::logic_error(describe(caster) + " cast a melee verb without a target thing");
  // A target out of reach only logs a warning; the attack goes on. Facing,
  // the melee skill experience (SkillRecord.Learn) and the sounds are left out.
  Pawn* target_pawn = as_pawn(*thing);
  if (target_pawn != nullptr && !target_pawn->dead() && !(social_fighting(caster) && social_fighting(*target_pawn)) &&
      !traits_disable_hostility_from(world, caster, *target_pawn) && world.listener != nullptr) {
    world.listener->melee_threat(world, *target_pawn, caster);
  }
  Rand rand = open_stream(world, caster, rng::kMeleeAttack);
  bool result = false;
  const auto blow = [&](MeleeBlowResult outcome) {
    if (world.listener != nullptr) world.listener->melee_blow(world, caster, *thing, outcome);
  };
  if (world.replay_lock != nullptr) {
    if (const auto locked_hit = world.replay_lock->on_melee_attempt(world.tick(), caster, *thing)) {
      if (*locked_hit) {
        result = true;
        blow(MeleeBlowResult::Hit);
        static_cast<void>(apply_melee_damage(world, caster, definition, *thing, surprise_attack, rand));
      } else {
        blow(MeleeBlowResult::Miss);
      }
      if (target_pawn != nullptr && !target_pawn->dead() && target_pawn->spawned) {
        stagger_for(world, *target_pawn, kStaggerMeleeAttackTicks);
      }
      return result;
    }
  }
  if (rand.chance(non_miss_chance(world, caster, *thing, surprise_attack))) {
    if (!rand.chance(dodge_chance(world, *thing, surprise_attack))) {
      result = true;
      blow(MeleeBlowResult::Hit);
      // ApplyMeleeSlaveSuppression and the battle log are out of scope.
      static_cast<void>(apply_melee_damage(world, caster, definition, *thing, surprise_attack, rand));
    } else {
      blow(MeleeBlowResult::Dodge);
    }
  } else {
    blow(MeleeBlowResult::Miss);
  }
  if (target_pawn != nullptr && !target_pawn->dead() && target_pawn->spawned) {
    stagger_for(world, *target_pawn, kStaggerMeleeAttackTicks);
  }
  return result;
}

}  // namespace detail
}  // namespace rwsim::combat
