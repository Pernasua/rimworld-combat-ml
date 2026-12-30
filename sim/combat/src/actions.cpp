#include "rwsim/combat/combat.hpp"
#include "internal.hpp"
#include "ce_internal.hpp"

#include <algorithm>
#include <stdexcept>

#include "rwsim/combat/apparel_verbs.hpp"
#include "rwsim/combat/ce_armor.hpp"
#include "rwsim/combat/pawn_flyer.hpp"
#include "rwsim/combat/projectile.hpp"
#include "rwsim/core/ticks.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/ability_defs.hpp"
#include "rwsim/data/ce_defs.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/damage_defs.hpp"
#include "rwsim/data/stat_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/sight/shoot_line.hpp"
#include "rwsim/stats/stat_def_of.hpp"
#include "rwsim/stats/stat_source.hpp"
#include "rwsim/stats/verb_stats.hpp"
#include "rwsim/world/faction.hpp"
#include "rwsim/world/gen_sight.hpp"
#include "rwsim/world/hostility.hpp"
#include "rwsim/world/invisibility.hpp"
#include "rwsim/world/pawn.hpp"

namespace rwsim::combat {
namespace {

// Verb_MeleeAttackCE and ProjectileCE report mm RHA for a sharp
// damage type and MPa for other hits.
float ce_penetration(const World& world, const ce::Penetration& penetration, const DamageDef* damage) {
  const auto& sharp = stats::StatDefOf::of(world.pack()).armor_rating_sharp;
  return damage && damage->armor_category && damage->armor_category->armor_rating_stat == &sharp
             ? penetration.sharp
             : penetration.blunt;
}

const StatSource& require_stats(const World& world) {
  if (world.stats == nullptr) throw std::logic_error("combat verbs require World.stats");
  return *world.stats;
}

}  // namespace

namespace detail {

bool same_target(LocalTarget a, LocalTarget b) {
  if (a.thing != nullptr || b.thing != nullptr) return a.thing == b.thing;
  if (a.cell.is_valid() || b.cell.is_valid()) return a.cell == b.cell;
  return true;
}

int shots_per_burst(const VerbProperties& properties) {
  if (properties.verb_class == "Verb_Shoot" || properties.verb_class == "Verb_ShootOneUse" ||
      properties.verb_class == "Verb_AbilityShoot" || properties.shoots_beam()) {
    return properties.burst_shot_count;
  }
  return 1;
}

float effective_range(const World& world, const Thing& caster, const VerbDefinition& definition) {
  const VerbProperties& properties = *definition.properties;
  // Verb_Jump.EffectiveRange: its pack's JumpRange stat (cached at first use,
  // a value that does not change), else the base range.
  if (properties.verb_class == "Verb_Jump" && definition.equipment != nullptr) {
    return require_stats(world).stat_value(*definition.equipment, world.pack().get<StatDef>("JumpRange"), true);
  }
  if (properties.is_ce_launch_verb()) return ce::effective_range(world, caster, definition);
  float range = properties.range;
  if (properties.range_stat != nullptr) range = require_stats(world).stat_value(caster, *properties.range_stat, true);
  if (properties.launches_projectile() && definition.equipment != nullptr) {
    const StatDef& range_multiplier = stats::StatDefOf::of(world.pack()).ranged_weapon_range_multiplier;
    range *= require_stats(world).stat_value(*definition.equipment, range_multiplier, true);
  }
  return range;
}

float effective_min_range(const World& world, const Thing& caster, const VerbDefinition& definition,
                          LocalTarget target) {
  const VerbProperties& properties = *definition.properties;
  float min_range = properties.min_range;
  const Pawn* target_pawn = target.thing != nullptr ? as_pawn(*target.thing) : nullptr;
  if (as_pawn(caster) != nullptr && !properties.is_melee_attack() && properties.launches_projectile() &&
      target_pawn != nullptr && !target_pawn->downed() && hostile_to(world, *target_pawn, caster)) {
    min_range = mathf::max(min_range, 1.421f);
  }
  return min_range;
}

float warmup_time(const World& world, const VerbDefinition& definition) {
  if (definition.properties->is_ce_launch_verb()) return ce::warmup_time(world, definition);
  float warmup = definition.properties->warmup_time;
  if (definition.properties->launches_projectile() && definition.equipment != nullptr) {
    const stats::StatDefOf& defs = stats::StatDefOf::of(world.pack());
    warmup *= require_stats(world).stat_value(*definition.equipment, defs.ranged_weapon_warmup_multiplier, true);
  }
  return warmup;
}

bool try_find_shoot_line(const World& world, const Thing& caster, const VerbDefinition& definition, Cell root,
                         LocalTarget target, ShootLine& line) {
  // Harmony_Verb_LaunchProjectileCE reroutes a CE verb's search to
  // TryFindCEShootLineFromTo.
  if (definition.properties->is_ce_launch_verb()) {
    Vector3 target_pos;
    return ce::try_find_shoot_line(world, caster, definition, root, target, line, target_pos);
  }
  const std::optional<ShootLine> found =
      find_shoot_line_from_to(world, caster, root, target, *definition.properties,
                              effective_range(world, caster, definition),
                              effective_min_range(world, caster, definition, target));
  if (found) {
    line = *found;
    return true;
  }
  line = ShootLine{root, target.cell_of()};
  return false;
}

bool apparel_prevents_shooting(const Thing& caster, const VerbProperties& properties) {
  const Pawn* pawn = as_pawn(caster);
  if (pawn != nullptr && pawn->health.ruleset == Ruleset::CombatExtended) {
    return ce::apparel_prevents_shooting(*pawn, properties);
  }
  if (pawn == nullptr || !properties.launches_projectile()) return false;
  for (const Thing* apparel : pawn->apparel) {
    if (apparel == nullptr || apparel->def == nullptr) continue;
    const CompProperties_Shield* shield = apparel->def->comp_properties<CompProperties_Shield>();
    if (shield != nullptr && shield->blocks_ranged_weapons) return true;
  }
  return false;
}

namespace {

// Verb.Available with the overrides' checks before Verb_ShootCE's reload
// check: Verb_LaunchProjectile's and Verb_LaunchProjectileCE's.
bool available_before_reload_check(const World& world, const Thing& caster, const VerbDefinition& definition) {
  const VerbProperties& properties = *definition.properties;
  // Verb.Available: a caster whose CompRefuelable holds less than a shot's
  // fuel (a turret's barrel) refuses; a pawn has no such comp.
  // EquipmentUtility.RolePreventsFromUsing needs ideoligion roles, which are
  // out of scope.
  if (properties.consume_fuel_per_shot > 0.0f) {
    const Building* building = as_building(caster);
    if (building != nullptr && building->fuel.has_value() && *building->fuel < properties.consume_fuel_per_shot) {
      return false;
    }
  }
  // CompApparelVerbOwner.CanBeUsed of an EquipmentSource that is a pack.
  if (definition.ref.source == VerbSource::Apparel && definition.equipment != nullptr &&
      !apparel_can_be_used(*definition.equipment)) {
    return false;
  }
  const bool spews_fire = properties.verb_class == "Verb_SpewFire";
  if (!properties.launches_projectile() && !spews_fire) return true;
  // Verb_SpewFire.Available shares the adjacent melee threat rule with
  // Verb_LaunchProjectile.Available and Verb_LaunchProjectileCE.Available.
  if (const Pawn* pawn = as_pawn(caster)) {
    const Faction* player = world.player_faction();
    if (pawn->faction != (player != nullptr ? player->id : kNoFaction) &&
        (spews_fire || !properties.ai_projectile_launching_ignores_melee_threats) &&
        melee_threat_still_threat(world, *pawn) &&
        pawn->ai.mind.melee_threat->position.adjacent_to_8way_or_inside(pawn->position)) {
      return false;
    }
  }
  if (spews_fire) return true;
  if (properties.is_ce_launch_verb()) return ce::allows_projectile(definition);
  return verb_projectile(definition) != nullptr;
}

}  // namespace

const ThingDef* verb_projectile(const VerbDefinition& definition) {
  if (definition.properties->is_ce_launch_verb()) return ce::verb_projectile(definition);
  if (definition.equipment != nullptr && definition.equipment->verb_caster != nullptr) {
    const Building* turret = as_building(*definition.equipment->verb_caster);
    if (turret != nullptr && turret->turret.has_value() && turret->turret->loaded_shell != nullptr) {
      return turret->turret->loaded_shell->projectile_when_loaded;
    }
  }
  return definition.properties->default_projectile;
}

bool available(const World& world, const Thing& caster, const VerbDefinition& definition) {
  if (!available_before_reload_check(world, caster, definition)) return false;
  return !(definition.properties->is_ce_launch_verb() && ce::needs_reload_to_attack(world, caster, definition));
}

bool available_acting(World& world, Thing& caster, const VerbDefinition& definition) {
  if (!available_before_reload_check(world, caster, definition)) return false;
  // Verb_ShootCE.Available's reload check, last: refusing, it starts the reload.
  if (definition.properties->is_ce_launch_verb() && ce::needs_reload_to_attack(world, caster, definition)) {
    ce::start_attack_reload(world, caster, definition);
    return false;
  }
  return true;
}

bool is_still_usable_by(const World& world, const Pawn& pawn, const VerbDefinition& definition) {
  if (!available(world, pawn, definition)) return false;
  // DirectOwner.VerbsStillUsableBy: CompEquippable's is the equipment list,
  // which a weapon put into the inventory has left though its verbs still
  // resolve; it holds for every other definition the pawn resolves now (its
  // own, present hediffs, the terrain under it after the delay).
  // Pawn.IsSubhuman needs Anomaly mutants.
  if (definition.ref.source == VerbSource::Equipment &&
      std::ranges::find(pawn.equipment, definition.equipment) == pawn.equipment.end()) {
    return false;
  }
  // CompApparelVerbOwner.VerbsStillUsableBy: the apparel's wearer is the pawn.
  if (definition.ref.source == VerbSource::Apparel &&
      std::ranges::find(pawn.apparel, definition.equipment) == pawn.apparel.end()) {
    return false;
  }
  const stats::StatDefOf& defs = stats::StatDefOf::of(world.pack());
  const stats::VerbStats verb_stats(require_stats(world), defs);
  if (verb_stats.damage_factor_for(*definition.properties, definition.tool, &pawn,
                                   definition.hediff_source ? &*definition.hediff_source : nullptr) == 0.0f) {
    return false;
  }
  // Combat Extended's postfix (Harmony_Verb_IsStillUsableBy): a ToolCE
  // restricted to a gender serves only pawns of it.
  const Tool* tool = definition.tool;
  if (world.ruleset() == Ruleset::CombatExtended && tool != nullptr && tool->ce != nullptr) {
    return tool->ce->restricted_gender == Gender::None || tool->ce->restricted_gender == pawn.gender;
  }
  return true;
}

bool is_usable_on(const VerbDefinition& definition, const Thing* target) {
  if (definition.properties->verb_class == "Verb_MeleeApplyHediff") return target != nullptr && as_pawn(*target);
  return true;
}

}  // namespace detail

RangedHit ranged_hit(const World& world, const VerbProperties& verb, const Thing* weapon, const ThingDef* projectile) {
  if (projectile && projectile->projectile) {
    const auto* damage = projectile->projectile->damage_def;
    // Extinguish measures the strength of firefoam. Capsules can have no damage def.
    if (!damage || damage->worker_class == "DamageWorker_Extinguish") return {};
    const float penetration = projectile->projectile->ce
        ? ce_penetration(world, ce::round_penetration(world, *projectile, weapon), damage)
        : projectile_armor_penetration(world, *projectile, weapon);
    return {damage, static_cast<float>(projectile_damage_amount(world, *projectile, weapon)), penetration};
  }

  const DamageDef* damage = nullptr;
  if (verb.shoots_beam()) damage = verb.beam_damage_def;
  if (verb.verb_class == "Verb_SpewFire") damage = &world.pack().get<DamageDef>("Flame");
  if (!damage) return {};
  // Verb_ShootBeam.ApplyDamage divides fixed total damage over the actual
  // beam path. It has no per-cell amount before a target is chosen.
  const int amount = verb.beam_total_damage > 0.0f ? 0 : std::max(0, damage->default_damage);
  return {damage, static_cast<float>(amount), std::max(0.0f, damage->default_armor_penetration)};
}

std::optional<VerbInfo> verb_info(World& world, const Pawn& pawn, VerbRef ref, LocalTarget target) {
  const std::optional<detail::VerbDefinition> definition = detail::resolve_verb(world, pawn, ref);
  if (!definition) return std::nullopt;
  const stats::StatDefOf& defs = stats::StatDefOf::of(world.pack());
  const stats::VerbStats verb_stats(require_stats(world), defs);
  const VerbProperties& properties = *definition->properties;

  const ThingDef* projectile = nullptr;
  const DamageDef* damage = nullptr;
  float damage_amount = 0.0f;
  float armor_penetration = 0.0f;
  if (properties.is_melee_attack()) {
    damage = properties.melee_damage_def;
    const auto* source = definition->hediff_source ? &*definition->hediff_source : nullptr;
    damage_amount = verb_stats.melee_damage_amount(properties, definition->tool, &pawn, definition->equipment, source);
    armor_penetration = properties.verb_class == "Verb_MeleeAttackCE"
                            ? ce_penetration(world, ce::melee_penetration(world, pawn, ref), damage)
                            : verb_stats.armor_penetration(properties, definition->tool, &pawn,
                                                           definition->equipment, source);
  } else if (properties.ranged()) {
    if (properties.launches_projectile()) projectile = detail::verb_projectile(*definition);
    const auto hit = ranged_hit(world, properties, definition->equipment, projectile);
    damage = hit.type;
    damage_amount = hit.damage;
    armor_penetration = hit.armor_penetration;
  }

  const float warmup = detail::warmup_time(world, *definition) * require_stats(world).stat_value(
                                                                     pawn, defs.aiming_delay_factor, true);
  VerbInfo info{ref,
                  ref.source,
                  ref.owner,
                  definition->properties,
                  definition->tool,
                  definition->equipment,
                  projectile,
                  detail::effective_range(world, pawn, *definition),
                  detail::effective_min_range(world, pawn, *definition, target),
                  damage_amount,
                  armor_penetration,
                  ticks::seconds_to_ticks(warmup),
                  verb_stats.cooldown_ticks(properties, definition->tool, &pawn, definition->equipment),
                  properties.ticks_between_burst_shots,
                  properties.burst_shot_count};
  info.damage_def = damage;
  info.verb_props_range = properties.is_ce_launch_verb() ? ce::verb_props_range(*definition) : properties.range;
  return info;
}

bool apparel_prevents_shooting(World& world, const Thing& caster, VerbRef ref) {
  const std::optional<detail::VerbDefinition> definition = detail::resolve_verb(world, caster, ref);
  return definition.has_value() && detail::apparel_prevents_shooting(caster, *definition->properties);
}

bool can_hit_target_from(World& world, const Thing& caster, VerbRef ref, Cell root, LocalTarget target) {
  if (!target.is_valid()) return false;
  const std::optional<detail::VerbDefinition> definition = detail::resolve_verb(world, caster, ref);
  if (!definition) return false;
  const VerbProperties& properties = *definition->properties;
  // Verb_LaunchProjectileCE.CanHitTargetFrom (Verb_ShootCE's first) replaces the base.
  if (properties.is_ce_launch_verb()) return ce::can_hit_target_from(world, caster, *definition, root, target);
  // Verb_Jump.CanHitTargetFrom and Verb_CastAbilityJump.CanHitTargetFrom
  // replace the base: JumpUtility.CanHitTargetFrom.
  if (properties.verb_class == "Verb_Jump" || properties.verb_class == "Verb_CastAbilityJump") {
    const Pawn* pawn = as_pawn(caster);
    if (pawn == nullptr) throw std::logic_error(properties.verb_class + " needs a pawn caster, not " + describe(caster));
    return jump_can_hit_target_from(world, *pawn, root, target, detail::effective_range(world, caster, *definition));
  }
  if (target.thing == &caster) return properties.target_params.can_target_self;
  if (const Pawn* pawn = target.thing != nullptr ? as_pawn(*target.thing) : nullptr;
      pawn != nullptr && is_psychologically_invisible(world, *pawn) && hostile_to(world, caster, *pawn)) {
    return false;
  }
  if (detail::apparel_prevents_shooting(caster, properties)) return false;
  ShootLine line;
  return detail::try_find_shoot_line(world, caster, *definition, root, target, line);
}

bool can_hit_target(World& world, const Thing& caster, VerbRef ref, LocalTarget target) {
  // Verb_CastAbility.CanHitTarget: an ability verb without range hits any
  // target, before Verb.CanHitTarget's checks.
  if (ref.source == VerbSource::Ability) {
    const std::optional<detail::VerbDefinition> definition = detail::resolve_verb(world, caster, ref);
    if (definition && detail::effective_range(world, caster, *definition) <= 0.0f) return true;
  }
  if (!caster.spawned) return false;
  if (target.thing == &caster) return true;
  return can_hit_target_from(world, caster, ref, caster.position, target);
}

bool verb_available(const World& world, const Thing& caster, VerbRef ref) {
  const std::optional<detail::VerbDefinition> definition = detail::resolve_verb(world, caster, ref);
  return definition && detail::available(world, caster, *definition);
}

bool verb_is_still_usable_by(World& world, const Pawn& pawn, VerbRef ref) {
  const std::optional<detail::VerbDefinition> definition = detail::resolve_verb(world, pawn, ref);
  return definition && detail::is_still_usable_by(world, pawn, *definition);
}

namespace {

bool incendiary(const World& world, const detail::VerbDefinition& definition) {
  const VerbProperties& properties = *definition.properties;
  // IsIncendiary_Ranged: VerbUtility.GetProjectile answers only a
  // Verb_LaunchProjectile.
  if (properties.ai_beam_is_incendiary) return true;
  if (properties.launches_projectile() && !properties.is_ce_launch_verb()) {
    const ThingDef* projectile = detail::verb_projectile(definition);
    if (projectile != nullptr && projectile->projectile.has_value() && projectile->projectile->ai_is_incendiary) {
      return true;
    }
  }
  // IsIncendiary_Melee.
  if (definition.tool != nullptr) {
    const DamageDef* flame = &world.pack().get<DamageDef>("Flame");
    for (const ExtraDamage& extra : definition.tool->extra_melee_damages) {
      if (extra.def == flame) return true;
    }
  }
  return false;
}

}  // namespace

bool verb_is_incendiary(const World& world, const Thing& caster, VerbRef ref) {
  const std::optional<detail::VerbDefinition> definition = detail::resolve_verb(world, caster, ref);
  return definition && incendiary(world, *definition);
}

bool equipment_is_incendiary(const World& world, Thing& equipment) {
  for (const detail::VerbDefinition& definition : detail::equipment_definitions(world, equipment)) {
    if (incendiary(world, definition)) return true;
  }
  return equipment.equippable_ability.has_value() && equipment.equippable_ability->def != nullptr &&
         equipment.equippable_ability->def->ai_is_incendiary;
}

bool awake(const World& world, const Pawn& pawn) {
  if (!health::can_be_awake(world, pawn)) return false;
  if (pawn.ai.cur_job) return !pawn.ai.driver.asleep;
  return true;
}

bool melee_threat_still_threat(const World& world, const Pawn& pawn) {
  const Pawn* threat = pawn.ai.mind.melee_threat;
  if (threat == nullptr || !threat->spawned || threat_disabled(world, *threat, &pawn) || !awake(world, *threat) ||
      !pawn.spawned || world.tick() > pawn.ai.mind.last_melee_threat_harm_tick + 400 ||
      (pawn.position - threat->position).length_horizontal_squared() > 9) {
    return false;
  }
  return gen_sight::line_of_sight(pawn.position, threat->position, world.map());
}

}  // namespace rwsim::combat
