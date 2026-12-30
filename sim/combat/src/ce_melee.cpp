// Combat Extended's melee (CE 1.6.7.4.0, Verbs/Verb_MeleeAttackCE.cs,
// ParryTracker.cs, Comps/CompMeleeTargettingGizmo.cs and ToolCE.cs): a blow
// that connects can be parried (onto the defender's shield, weapon or body,
// with a riposte on a second critical roll) or land as a critical hit, its
// damage varies with the attacker's skill, its sharp and blunt penetration
// come from the tool, and a skilled attacker aims at a height and a part.

#include <algorithm>
#include <cmath>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include "ce_internal.hpp"
#include "internal.hpp"
#include "rwsim/combat/combat.hpp"
#include "rwsim/combat/rng_purposes.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/body_defs.hpp"
#include "rwsim/data/ce_defs.hpp"
#include "rwsim/data/damage_defs.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/hediff_defs.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/stat_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/stats/ce_stat_def_of.hpp"
#include "rwsim/stats/skills.hpp"
#include "rwsim/stats/stat_def_of.hpp"
#include "rwsim/stats/verb_stats.hpp"
#include "rwsim/world/game_null_reference.hpp"
#include "rwsim/world/listener.hpp"
#include "rwsim/world/stat_source.hpp"
#include "rwsim/world/thing_class.hpp"

namespace rwsim::combat::ce {
namespace {

using detail::VerbDefinition;

// Verb_MeleeAttackCE's constants.
constexpr float kShieldBlockChance = 0.75f;
constexpr int kKnockdownDuration = 120;
constexpr float kKnockdownMassRequirement = 5.0f;
constexpr float kBaseCritChance = 0.1f;
constexpr float kBaseParryChance = 0.2f;
// Pawn_StanceTracker.StaggerMeleeAttackTicks.
constexpr int kStaggerMeleeAttackTicks = 95;
// StatWorker_MeleeArmorPenetration.skillFactorPerLevel and powerForOtherFactors.
constexpr float kSkillFactorPerLevel = 25.0f / 19.0f / 100.0f;
constexpr float kPowerForOtherFactors = 0.75f;
// StatWorker_MeleeDamageBase's damage variation.
constexpr float kDamageVariationMin = 0.5f;
constexpr float kDamageVariationMax = 1.5f;
constexpr float kDamageVariationPerSkillLevel = 0.025f;
// ParryTracker.SkillPerParry.
constexpr int kSkillPerParry = 4;

const StatSource& require_stats(const World& world) {
  if (world.stats == nullptr) throw std::logic_error("Combat Extended's melee requires World.stats");
  return *world.stats;
}

float stat(const World& world, const Thing& thing, const StatDef& def) {
  return require_stats(world).stat_value(thing, def, true);
}

const Tool* tool_of(const VerbDefinition& definition) { return definition.tool; }

const ToolCE* tool_ce(const VerbDefinition& definition) {
  return definition.tool != nullptr ? definition.tool->ce.get() : nullptr;
}

const SkillDef& melee_skill(const World& world) { return world.pack().get<SkillDef>("Melee"); }

// pawn.skills.GetSkill(SkillDefOf.Melee).Level, for a pawn with skills.
int melee_level(const World& world, const Pawn& pawn) {
  return stats::skill_level(world.pack(), pawn, melee_skill(world));
}

// StatWorker_MeleeDamageBase.GetDamageVariationMin and Max: a skilled pawn's
// range narrows toward the top with its melee skill; a pawn without skills
// does no variation.
float damage_variation_min(const World& world, const Pawn& pawn) {
  if (!stats::has_skills(pawn)) return 1.0f;
  return kDamageVariationMin + kDamageVariationPerSkillLevel * static_cast<float>(melee_level(world, pawn));
}
float damage_variation_max(const World& world, const Pawn& pawn) {
  if (!stats::has_skills(pawn)) return 1.0f;
  return kDamageVariationMax - kDamageVariationPerSkillLevel * static_cast<float>(20 - melee_level(world, pawn));
}

// Verb_MeleeAttack.IsTargetImmobile.
bool is_target_immobile(const Thing& thing) {
  const Pawn* pawn = as_pawn(thing);
  if (thing.def->category != ThingCategory::Pawn || pawn == nullptr || pawn->downed()) return true;
  return health::posture(*pawn) != PawnPosture::Standing;
}

// The DamageInfo constructor's angle draw for a negative angle, then
// DamageInfo.SetAngle(direction), which draws again only for a zero vector;
// the draws are separate because other draws fall between them.
float set_angle(Cell direction, Rand& rand) {
  if (direction.x != 0 || direction.z != 0) {
    float angle = mathf::atan2(static_cast<float>(direction.x), static_cast<float>(direction.z)) * mathf::kRad2Deg;
    if (angle < 0.0f) angle += 360.0f;
    return angle;
  }
  return static_cast<float>(rand.range_inclusive(0, 359));
}

// Verb_MeleeAttackCE.GetComparativeChanceAgainst: the base chance plus the
// first pawn's stat minus the second's (scaled), clamped; a pawn the stat is
// disabled for counts 0.
float comparative_chance(const World& world, const Pawn* attacker, const Pawn* defender, const StatDef& def,
                         float base_chance, float defender_skill_mult = 1.0f) {
  if (attacker == nullptr || defender == nullptr) return 0.0f;
  const StatSource& stats = require_stats(world);
  const float off_skill = stats.is_disabled_for(attacker, def) ? 0.0f : stats.stat_value(*attacker, def, true);
  const float def_skill =
      stats.is_disabled_for(defender, def) ? 0.0f : stats.stat_value(*defender, def, true) * defender_skill_mult;
  return mathf::clamp01(base_chance + off_skill - def_skill);
}

// ApparelProperties.CoversBodyPart.
bool covers_body_part(const Thing& apparel, const BodyPartRecord& part) {
  for (const BodyPartGroupDef* group : apparel.def->apparel.value().body_part_groups) {
    if (part.is_in_group(group)) return true;
  }
  return false;
}

// The first worn CE shield (Apparel_Shield).
Thing* worn_shield(const Pawn& pawn) {
  for (Thing* apparel : pawn.apparel) {
    if (is_a(*apparel, "Apparel_Shield")) return apparel;
  }
  return nullptr;
}

// ThingWithComps.TryGetComp<CompMeleeTargettingGizmo>, which CE's
// MeleeTargettingAdd gives every humanlike race at startup
// (tools/defs/ce_startup.py); Verb_MeleeAttackCE leaves it out in a social
// fight, which a fight never has.
bool has_melee_targetting(const Pawn& pawn) { return has_comp_class(*pawn.def, "CompMeleeTargettingGizmo"); }

// CompMeleeTargettingGizmo.finalHeight: the height a humanlike attacker aims
// at, by its melee skill and its best sharp penetration against the target's
// armor; a master also picks the head part it aims at (targetBodyPart).
BodyPartHeight final_height(World& world, Pawn& attacker, const Pawn& target) {
  CePawnState& comp = attacker.combat.ce;
  const Faction* player = world.player_faction();
  if (player != nullptr && attacker.faction == player->id && comp.melee_height != BodyPartHeight::Undefined) {
    return comp.melee_height;
  }
  const stats::CeStatDefOf& ce_stats = stats::CeStatDefOf::of(world.pack());
  float max_weapon_pen = 0.0f;
  if (const Thing* weapon = primary(attacker); weapon != nullptr && !weapon->def->tools.empty()) {
    float max_pen = 0.0f;
    for (const Tool& tool : weapon->def->tools) {
      if (tool.ce != nullptr && tool.ce->armor_penetration_sharp > max_pen) max_pen = tool.ce->armor_penetration_sharp;
    }
    max_weapon_pen = max_pen * stat(world, *weapon, ce_stats.melee_penetration_factor);
  }
  for (const Tool& tool : attacker.def->tools) {
    if (tool.ce != nullptr && tool.ce->armor_penetration_sharp > max_weapon_pen) {
      max_weapon_pen = tool.ce->armor_penetration_sharp;
    }
  }
  const int skill = melee_level(world, attacker);
  const CeDefOf& defs = CeDefOf::of(world.pack());
  const StatDef& sharp = stats::StatDefOf::of(world.pack()).armor_rating_sharp;
  if (skill < 16 && skill > 7) {
    const BodyPartRecord* torso = nullptr;
    for (const BodyPartRecord* part : health::not_missing_parts(target)) {
      if (part->def == &defs.torso) {
        torso = part;
        break;
      }
    }
    if (torso != nullptr) {
      float overall_rha = stat(world, target, sharp);
      for (const Thing* apparel : target.apparel) {
        if (covers_body_part(*apparel, *torso)) overall_rha += stat(world, *apparel, sharp);
      }
      if (max_weapon_pen < overall_rha) return BodyPartHeight::Top;
    }
    return BodyPartHeight::Middle;
  }
  if (skill >= 16) {
    for (const BodyPartDef* part_def : {&defs.neck, &defs.eye, &defs.head}) {
      comp.melee_target_body_part = part_def;
      const BodyPartRecord* part = nullptr;
      for (const BodyPartRecord* candidate : health::not_missing_parts(target, BodyPartHeight::Top)) {
        if (candidate->def == part_def) {
          part = candidate;
          break;
        }
      }
      if (part == nullptr) continue;
      const Thing* covering = nullptr;
      for (const Thing* apparel : target.apparel) {
        if (covers_body_part(*apparel, *part)) {
          covering = apparel;
          break;
        }
      }
      if (covering != nullptr && max_weapon_pen < stat(world, *covering, sharp)) {
        comp.melee_target_body_part = nullptr;
        return BodyPartHeight::Bottom;
      }
      comp.melee_target_body_part = part->def;
    }
    return BodyPartHeight::Top;
  }
  return BodyPartHeight::Undefined;
}

// Verb_MeleeAttackCE.GetAttackedPartHeightCE.
BodyPartHeight attacked_part_height(World& world, Pawn& attacker, const Thing* target) {
  const Pawn* pawn = target != nullptr ? as_pawn(*target) : nullptr;
  if (!has_melee_targetting(attacker) || pawn == nullptr) return BodyPartHeight::Undefined;
  return final_height(world, attacker, *pawn);
}

// CompMeleeTargettingGizmo.targetBodyPart, which starts at BodyPartDefOf.Torso.
const BodyPartDef* target_body_part(World& world, const Pawn& attacker) {
  return attacker.combat.ce.melee_target_body_part.value_or(&CeDefOf::of(world.pack()).torso);
}

// Verb_MeleeAttackCE.GetHitChance.
float hit_chance(World& world, Pawn& caster, const Thing& target, bool surprise_attack) {
  if (surprise_attack || is_target_immobile(target)) return 1.0f;
  float chance = stat(world, caster, stats::StatDefOf::of(world.pack()).melee_hit_chance);
  if (stats::has_skills(caster)) {
    // The Ideology darkness offsets need rooms (deferred, as for vanilla).
    switch (attacked_part_height(world, caster, &target)) {
      case BodyPartHeight::Bottom: chance *= 0.8f; break;
      case BodyPartHeight::Top: chance *= 0.7f; break;
      default: break;
    }
  }
  return chance;
}

// Verb_MeleeAttackCE.GetDodgeChance: none while stunned. The darkness offsets
// are deferred.
float dodge_chance(const World& world, const Pawn& defender) {
  if (defender.combat.stunner.stunned()) return 0.0f;
  return stat(world, defender, stats::StatDefOf::of(world.pack()).melee_dodge_chance);
}

// ParryTracker.CheckCanParry. RegisterParryFor increments a copy of its
// counter struct, so the tracker never counts a parry: a pawn may parry
// whenever its skill (or its race's maxParry) allows one.
bool check_can_parry(const World& world, const Pawn& pawn) {
  int parry_skill = 1;
  if (stats::has_skills(pawn)) {
    parry_skill = melee_level(world, pawn) / kSkillPerParry;
  } else if (const auto* ext = pawn.def->mod_extension<RacePropertiesExtensionCE>()) {
    parry_skill = ext->max_parry;
  }
  return parry_skill > 0;
}

// Verb_MeleeAttackCE.CanDoParry.
bool can_do_parry(const World& world, const Pawn* pawn) {
  if (pawn == nullptr || pawn->dead() || work_tag_is_disabled(*pawn, WorkTags::Violent)) return false;
  if (!humanlike(*pawn)) {
    const auto* ext = pawn->def->mod_extension<RacePropertiesExtensionCE>();
    if (ext == nullptr || !ext->can_parry) return false;
  }
  if (!health::capable_of(world, *pawn, world.pack().get<PawnCapacityDef>("Manipulation"))) return false;
  if (is_target_immobile(*pawn) || pawn->combat.stunner.stunned()) return false;
  return check_can_parry(world, *pawn);
}

// The blow's context: the verb (its definition and the target its instance
// last cast at, Verb.CurrentTarget), the caster and whether it is a critical.
struct MeleeVerb {
  Pawn* caster = nullptr;
  VerbDefinition definition;
  Thing* current_target = nullptr;
  bool is_crit = false;
};

// Verb_MeleeAttackCE.DamageInfosToApply, enumerated lazily by the caller:
// emit is called with each DamageInfo right after its draws, and returns false
// to stop the enumeration.
template <class Emit>
void damage_infos_to_apply(World& world, MeleeVerb& verb, Thing& target, bool is_crit, Rand& rand, Emit&& emit) {
  Pawn& caster = *verb.caster;
  const VerbDefinition& definition = verb.definition;
  const VerbProperties& properties = *definition.properties;
  const stats::StatDefOf& defs = stats::StatDefOf::of(world.pack());
  const stats::CeStatDefOf& ce_stats = stats::CeStatDefOf::of(world.pack());
  const CeDefOf& ce_defs = CeDefOf::of(world.pack());
  const stats::VerbStats verb_stats(require_stats(world), defs);
  const stats::HediffVerbSource* hediff_source = definition.hediff_source ? &*definition.hediff_source : nullptr;

  float dam_amount =
      verb_stats.melee_damage_amount(properties, tool_of(definition), &caster, definition.equipment, hediff_source);
  const DamageDef* dam_def = properties.melee_damage_def;
  // CompUniqueWeapon's melee damage override: unique weapons are not
  // modelled (Deferred (combat)).
  const bool sharp_def = dam_def->armor_category == &ce_defs.sharp;
  const float crit_modifier = is_crit && sharp_def && !race_props(caster).animal() ? 2.0f : 1.0f;
  const float armor_penetration =
      melee_armor_penetration(world, caster, definition, sharp_def) * crit_modifier;
  const BodyPartGroupDef* body_part_group = nullptr;
  const HediffDef* hediff_def = nullptr;
  Thing* equipment = definition.equipment;
  if (equipment != nullptr && equipment != &caster) {
    // A critical forces the top of the damage variation.
    if (is_crit) {
      dam_amount *= damage_variation_max(world, caster);
    } else {
      dam_amount *= rand.range(damage_variation_min(world, caster), damage_variation_max(world, caster));
    }
  } else if (!require_stats(world).is_disabled_for(&caster, ce_stats.unarmed_damage)) {
    dam_amount += stat(world, caster, ce_stats.unarmed_damage);
  }
  // CasterIsPawn: always for a melee verb.
  body_part_group = definition.tool != nullptr ? definition.tool->linked_body_parts_group : properties.linked_body_parts_group;
  if (dam_amount >= 1.0f) {
    if (definition.ref.source == VerbSource::Hediff) {
      const HediffRecord* hediff = health::find_hediff(caster, definition.ref.hediff_load_id);
      if (hediff == nullptr) throw std::logic_error(describe(caster) + " lost the hediff of its melee verb");
      hediff_def = hediff->def;
    }
  } else {
    dam_amount = 1.0f;
    dam_def = &ce_defs.blunt;
  }
  const ThingDef* source = equipment != nullptr ? equipment->def : caster.def;
  const Cell direction = target.position - caster.position;
  BodyPartHeight body_region = attacked_part_height(world, caster, verb.current_target);
  const bool instigator_guilty = !caster.drafted;

  DamageInfo dinfo;
  dinfo.def = dam_def;
  dinfo.amount = dam_amount;
  dinfo.armor_penetration = armor_penetration;
  // The constructor's angle (-1) draws; SetAngle below replaces it.
  static_cast<void>(rand.range_inclusive(0, 359));
  dinfo.instigator = &caster;
  dinfo.weapon = source;
  dinfo.instigator_guilty = instigator_guilty;

  if (Pawn* pawn = as_pawn(target)) {
    // A predator bites an immobile target's neck, else its head.
    if (race_props(caster).predator && is_target_immobile(target)) {
      const std::vector<const BodyPartRecord*> top = health::not_missing_parts(*pawn, BodyPartHeight::Top,
                                                                               BodyPartDepth::Outside);
      const BodyPartRecord* part = nullptr;
      for (const BodyPartRecord* candidate : top) {
        if (candidate->def == &ce_defs.neck) {
          part = candidate;
          break;
        }
      }
      if (part == nullptr) {
        for (const BodyPartRecord* candidate : top) {
          if (candidate->def == &ce_defs.head) {
            part = candidate;
            break;
          }
        }
      }
      dinfo.hit_part = part != nullptr ? part->index : -1;
    }
    if (health::not_missing_parts(*pawn, body_region).size() <= 3) body_region = BodyPartHeight::Middle;
    // A master aims at the part its gizmo picked.
    if (has_melee_targetting(caster) && melee_level(world, caster) > 15 &&
        target_body_part(world, caster) != nullptr) {
      float skill_decrease =
          stats::has_skills(*pawn) ? static_cast<float>(melee_level(world, *pawn)) / 50.0f : 0.0f;
      const float moving = health::capacity_level(world, *pawn, world.pack().get<PawnCapacityDef>("Moving"));
      if (moving > 0.0f) {
        skill_decrease *= moving;
      } else {
        skill_decrease = 0.0f;
      }
      const BodyPartRecord* part_to_hit = nullptr;
      for (const BodyPartRecord* part : health::not_missing_parts(*pawn)) {
        if (part->def == target_body_part(world, caster)) {
          part_to_hit = part;
          break;
        }
      }
      // CompMeleeTargettingGizmo.SkillBodyPartAttackChance.
      float attack_chance = 0.0f;
      if (part_to_hit != nullptr) {
        const float manipulation =
            health::capacity_level(world, caster, world.pack().get<PawnCapacityDef>("Manipulation"));
        attack_chance = part_to_hit->coverage * ((static_cast<float>(melee_level(world, caster)) - 15.0f) * manipulation);
      }
      if (rand.chance(attack_chance - skill_decrease)) dinfo.hit_part = part_to_hit->index;
    }
  }

  // A sharp tool that can reach inside may go in past the target's own sharp
  // armor, into a child of the part it hit.
  BodyPartDepth final_depth = BodyPartDepth::Outside;
  if (Pawn* pawn = as_pawn(target)) {
    if (dinfo.def->armor_category == &ce_defs.sharp) {
      const ToolCE* ce_tool = tool_ce(definition);
      if (ce_tool == nullptr) throw std::logic_error("Verb_MeleeAttackCE reads its tool as a ToolCE");
      const bool can_hit_internal = std::ranges::any_of(definition.tool->capacities, [](const ToolCapacityDef* cap) {
        const auto* ext = cap->mod_extension<ModExtensionMeleeToolPenetration>();
        return ext != nullptr && ext->can_hit_internal;
      });
      if (can_hit_internal && rand.chance(dinfo.def->stab_chance_of_forced_internal) &&
          ce_tool->armor_penetration_sharp > stat(world, *pawn, defs.armor_rating_sharp)) {
        final_depth = BodyPartDepth::Inside;
        if (dinfo.hit_part >= 0) {
          const BodyPartRecord& hit = *health::body(*pawn).all_parts.at(static_cast<std::size_t>(dinfo.hit_part));
          if (!hit.parts.empty()) {
            std::vector<const BodyPartRecord*> children;
            for (const BodyPartRecord& child : hit.parts) children.push_back(&child);
            const BodyPartRecord* const* child =
                rand.random_element_by_weight(children, [](const BodyPartRecord* part) { return part->coverage; });
            dinfo.hit_part = child != nullptr ? (*child)->index : -1;
          }
        }
      }
    }
  }
  dinfo.height = body_region;
  dinfo.depth = final_depth;
  dinfo.weapon_body_part_group = body_part_group;
  dinfo.weapon_hediff = hediff_def;
  dinfo.angle = set_angle(direction, rand);
  dinfo.tool = definition.tool;
  if (!emit(dinfo)) return;

  if (definition.tool != nullptr) {
    for (const ExtraDamage& extra : definition.tool->extra_melee_damages) {
      if (!rand.chance(extra.chance)) continue;
      const float extra_amount = rand.range(extra.amount * 0.8f, extra.amount * 1.2f);
      // ExtraDamage.AdjustedArmorPenetration(verb, caster).
      float extra_penetration = extra.armor_penetration;
      if (extra_penetration < 0.0f) {
        extra_penetration = extra.amount *
                            verb_stats.damage_factor_for(properties, definition.tool, &caster, hediff_source) * 0.015f;
      }
      DamageInfo extra_dinfo;
      extra_dinfo.def = extra.def;
      extra_dinfo.amount = extra_amount;
      extra_dinfo.armor_penetration = extra_penetration;
      static_cast<void>(rand.range_inclusive(0, 359));
      extra_dinfo.instigator = &caster;
      extra_dinfo.weapon = source;
      extra_dinfo.instigator_guilty = instigator_guilty;
      extra_dinfo.height = BodyPartHeight::Undefined;
      extra_dinfo.depth = BodyPartDepth::Outside;
      extra_dinfo.weapon_body_part_group = body_part_group;
      extra_dinfo.weapon_hediff = hediff_def;
      extra_dinfo.angle = set_angle(direction, rand);
      if (dinfo.hit_part >= 0) extra_dinfo.hit_part = dinfo.hit_part;
      if (!emit(extra_dinfo)) return;
    }
  }

  // A critical non-sharp blow by a humanlike stuns flesh by a quarter of the
  // damage.
  if (is_crit && !race_props(caster).animal() && properties.melee_damage_def->armor_category != &ce_defs.sharp) {
    if (!target.def->race.has_value()) {
      throw std::logic_error("Verb_MeleeAttackCE reads the race of " + describe(target) + ", which has none");
    }
    if (target.def->race->is_flesh()) {
      const int crit_amount = rand.round_random(dinfo.amount * 0.25f);
      DamageInfo crit;
      crit.def = &ce_defs.stun;
      crit.amount = static_cast<float>(crit_amount);
      crit.armor_penetration = armor_penetration;
      static_cast<void>(rand.range_inclusive(0, 359));
      crit.instigator = &caster;
      crit.weapon = source;
      crit.instigator_guilty = instigator_guilty;
      crit.height = body_region;
      crit.depth = BodyPartDepth::Outside;
      crit.weapon_body_part_group = body_part_group;
      crit.weapon_hediff = hediff_def;
      crit.angle = set_angle(direction, rand);
      emit(crit);
    }
  }
}

// Verb_MeleeAttackCE.ApplyMeleeDamageToTarget: each DamageInfo in turn with
// LastAttackVerb set around its TakeDamage, until the target is destroyed;
// an animal's critical may knock its target down.
struct ScopedLastAttackVerb {
  World& world;
  ScopedLastAttackVerb(World& w, Pawn* caster, VerbRef verb) : world(w) {
    world.ce_combat.last_attack_verb_caster = caster;
    world.ce_combat.last_attack_verb = verb;
  }
  ~ScopedLastAttackVerb() {
    world.ce_combat.last_attack_verb_caster = nullptr;
    world.ce_combat.last_attack_verb = VerbRef{};
  }
};

health::DamageResult apply_melee_damage_to_target(World& world, MeleeVerb& verb, Thing& target, Rand& rand) {
  health::DamageResult result;
  bool head_hit = false;
  float total = 0.0f;
  damage_infos_to_apply(world, verb, target, verb.is_crit, rand, [&](const DamageInfo& dinfo) {
    if (target.destroyed) return false;
    if (dinfo.height == BodyPartHeight::Top) head_hit = true;
    const ScopedLastAttackVerb last_verb(world, verb.caster, verb.definition.ref);
    result = take_damage(world, target, dinfo);
    total += result.total_damage_dealt;
    return true;
  });
  Pawn& caster = *verb.caster;
  if (verb.is_crit && race_props(caster).animal()) {
    Pawn* pawn = as_pawn(target);
    if (pawn == nullptr) throw std::logic_error("an animal's critical knockdown reads its target's mass");
    const StatDef& mass = stats::StatDefOf::of(world.pack()).mass;
    float equivalent_weight = stat(world, *pawn, mass);
    if (const auto* shape = pawn->def->mod_extension<RacePropertiesExtensionCE>(); shape != nullptr &&
                                                                                    shape->body_shape != nullptr) {
      equivalent_weight *= shape->body_shape->width / shape->body_shape->height;
    }
    if (head_hit) equivalent_weight *= 0.5f;
    if (!pawn->dead() &&
        rand.chance(stat(world, caster, mass) / equivalent_weight - 1.0f / (kKnockdownMassRequirement - 1.0f))) {
      // Knocked down: a cooldown stance and CE's WaitKnockdown job, laid on
      // the ground.
      detail::set_stance(world, *pawn,
                         detail::make_busy_stance(world, StanceKind::Cooldown, kKnockdownDuration, LocalTarget(pawn),
                                                  VerbRef{}));
      if (world.listener != nullptr) world.listener->melee_knockdown(world, *pawn, kKnockdownDuration);
    }
  }
  verb.is_crit = false;
  result.total_damage_dealt = total;
  return result;
}

// Verb_MeleeAttackCE.DoParry: the blow lands on the parrying thing unless the
// parry deflected it, and a riposte answers with a shield bash or the
// defender's melee verb. ParryTracker.RegisterParryFor counts nothing.
void do_parry(World& world, MeleeVerb& verb, Pawn& defender, Thing& parry_thing, bool riposte, bool deflected,
              Rand& rand) {
  damage_infos_to_apply(world, verb, defender, false, rand, [&](const DamageInfo& dinfo) {
    if (!deflected) {
      const ScopedLastAttackVerb last_verb(world, verb.caster, verb.definition.ref);
      apply_parry_damage(world, dinfo, parry_thing, defender, rand);
    }
    return true;
  });
  if (!riposte) return;
  Pawn& caster = *verb.caster;
  if (is_a(parry_thing, "Apparel_Shield")) {
    // A shield bash: 6 Blunt at the shield's melee penetration factor.
    DamageInfo bash;
    bash.def = &CeDefOf::of(world.pack()).blunt;
    bash.amount = 6.0f;
    bash.armor_penetration = stat(world, parry_thing, stats::CeStatDefOf::of(world.pack()).melee_penetration_factor);
    static_cast<void>(rand.range_inclusive(0, 359));
    bash.instigator = &defender;
    bash.weapon = parry_thing.def;
    bash.instigator_guilty = !defender.drafted;
    bash.height = BodyPartHeight::Undefined;
    bash.depth = BodyPartDepth::Outside;
    bash.angle = set_angle(caster.position - defender.position, rand);
    take_damage(world, caster, bash);
    return;
  }
  const std::optional<VerbRef> riposte_ref = try_get_melee_verb(world, defender, &caster);
  if (!riposte_ref) return;  // The C# logs an error.
  MeleeVerb riposte_verb;
  riposte_verb.caster = &defender;
  riposte_verb.definition = detail::require_verb(world, defender, *riposte_ref);
  if (riposte_verb.definition.properties->verb_class != "Verb_MeleeAttackCE") {
    throw std::logic_error("a riposte with " + riposte_verb.definition.properties->verb_class +
                           " (Verb_MeleeApplyHediff) is deferred with its verb");
  }
  riposte_verb.current_target = detail::verb_instance(world, defender, *riposte_ref).current_target.thing;
  apply_melee_damage_to_target(world, riposte_verb, caster, rand);
}

}  // namespace

float melee_armor_penetration(const World& world, const Pawn& caster, const VerbDefinition& definition, bool sharp) {
  // Verb_MeleeAttackCE.ArmorPenetrationSharp and ArmorPenetrationBlunt: the
  // tool's penetration times the other multipliers (GetDamageFactorFor to the
  // 0.75), the skill (1 + level * skillFactorPerLevel: the C#'s `?? 1 - 1`
  // reads as `?? 0`) and the weapon's MeleePenetrationFactor.
  const ToolCE* ce_tool = tool_ce(definition);
  if (ce_tool == nullptr) return 0.0f;
  const stats::StatDefOf& defs = stats::StatDefOf::of(world.pack());
  const stats::VerbStats verb_stats(require_stats(world), defs);
  const stats::HediffVerbSource* hediff_source = definition.hediff_source ? &*definition.hediff_source : nullptr;
  const float other = mathf::pow(
      verb_stats.damage_factor_for(*definition.properties, definition.tool, &caster, hediff_source), kPowerForOtherFactors);
  const float level = stats::has_skills(caster) ? static_cast<float>(melee_level(world, caster)) : 0.0f;
  const float skill = 1.0f + level * kSkillFactorPerLevel;
  const float factor = definition.equipment != nullptr
                           ? stat(world, *definition.equipment,
                                  stats::CeStatDefOf::of(world.pack()).melee_penetration_factor)
                           : 1.0f;
  const float tool_pen = sharp ? ce_tool->armor_penetration_sharp : ce_tool->armor_penetration_blunt;
  return tool_pen * other * skill * factor;
}

bool try_cast_shot_melee(World& world, Pawn& caster, VerbRef ref) {
  // Verb_MeleeAttackCE.TryCastShot. Unlike the base it does not check that the
  // caster is spawned.
  if (caster.combat.full_body_busy()) return false;
  MeleeVerb verb;
  verb.caster = &caster;
  verb.definition = detail::require_verb(world, caster, ref);
  const VerbInstance& instance = detail::verb_instance(world, caster, ref);
  Thing* target = instance.current_target.thing;
  const bool surprise_attack = instance.surprise_attack;
  // A cast at a cell: Toils_CombatCE.AttackStatic's TryStartAttack at
  // JobDriver_AttackOpportunistic's target B (SuppressionUtility.
  // TryRequestHelp's cell) takes the melee verb Pawn.TryGetAttackVerb gives
  // once the job's weapon cannot fire, and the melee shoot line to a touched
  // cell holds. CanHitTarget(null) only warns, then facing the target reads
  // targetThing.DrawPos: the game's NullReferenceException, which
  // TickList.Tick catches.
  if (target == nullptr) {
    throw GameNullReference("Verb_MeleeAttackCE.TryCastShot of " + describe(caster) + " at a cell");
  }
  verb.current_target = target;
  // A target out of reach only logs a warning. Facing, the skill experience,
  // the motes, the jitters and the sounds are left out; the dodge jitter's
  // Rand.Range is the last draw of the blow, so it goes with them.
  const bool target_immobile = is_target_immobile(*target);
  Pawn* defender = as_pawn(*target);
  Rand rand = detail::open_stream(world, caster, rng::kMeleeAttack);
  const auto blow = [&](MeleeBlowResult outcome) {
    if (world.listener != nullptr) world.listener->melee_blow(world, caster, *target, outcome);
  };
  bool result = false;
  const stats::CeStatDefOf& ce_stats = stats::CeStatDefOf::of(world.pack());
  if (rand.chance(hit_chance(world, caster, *target, surprise_attack))) {
    if (!target_immobile && !surprise_attack && rand.chance(dodge_chance(world, *defender))) {
      blow(MeleeBlowResult::Dodge);
    } else {
      const float counter_parry_bonus =
          1.0f + (verb.definition.equipment != nullptr
                      ? stat(world, *verb.definition.equipment, ce_stats.melee_counter_parry_bonus)
                      : 0.0f);
      const float parry_chance =
          comparative_chance(world, defender, &caster, ce_stats.melee_parry_chance, kBaseParryChance,
                             counter_parry_bonus);
      if (!surprise_attack && defender != nullptr && can_do_parry(world, defender) && rand.chance(parry_chance)) {
        const float deflect_chance =
            comparative_chance(world, defender, &caster, ce_stats.melee_crit_chance, kBaseCritChance);
        Thing* shield = worn_shield(*defender);
        const bool shield_block = shield != nullptr && rand.chance(kShieldBlockChance);
        Thing* parry_thing = shield_block ? shield : primary(*defender) != nullptr ? primary(*defender) : defender;
        const bool deflected = rand.chance(deflect_chance);
        const bool riposte = rand.chance(deflect_chance);
        do_parry(world, verb, *defender, *parry_thing, riposte, deflected, rand);
        // The battle log, after the parry, takes a parry's miss rule and a
        // riposte's deflect rule.
        blow(MeleeBlowResult::Miss);
      } else {
        blow(MeleeBlowResult::Hit);
        if (surprise_attack ||
            rand.chance(comparative_chance(world, &caster, defender, ce_stats.melee_crit_chance, kBaseCritChance))) {
          verb.is_crit = true;
        }
        // ApplyMeleeSlaveSuppression and the battle log are out of scope.
        static_cast<void>(apply_melee_damage_to_target(world, verb, *target, rand));
        result = true;
      }
    }
  } else {
    blow(MeleeBlowResult::Miss);
  }
  if (defender != nullptr && !defender->dead() && defender->spawned) {
    stagger_for(world, *defender, kStaggerMeleeAttackTicks);
    // Social fights are not modelled, so the defender always takes the
    // caster as its melee threat.
    if (world.listener != nullptr) world.listener->melee_threat(world, *defender, caster);
  }
  return result;
}

}  // namespace rwsim::combat::ce
