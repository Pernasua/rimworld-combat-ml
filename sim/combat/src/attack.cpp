#include "ability_internal.hpp"
#include "ce_internal.hpp"
#include "internal.hpp"
#include "rwsim/combat/combat.hpp"

#include <algorithm>
#include <stdexcept>
#include <string>

#include "rwsim/combat/ce_ammo.hpp"
#include "rwsim/combat/ce_ammo_thing.hpp"
#include "rwsim/combat/ce_fire.hpp"
#include "rwsim/combat/ce_projectile.hpp"
#include "rwsim/combat/ce_smoke.hpp"
#include "rwsim/combat/ce_suppression.hpp"
#include "rwsim/combat/devourer.hpp"
#include "rwsim/combat/disruptor_flare.hpp"
#include "rwsim/combat/explosion.hpp"
#include "rwsim/combat/fire.hpp"
#include "rwsim/combat/pawn_flyer.hpp"
#include "rwsim/combat/projectile.hpp"
#include "rwsim/combat/projectile_interceptor.hpp"
#include "rwsim/combat/rng_purposes.hpp"
#include "rwsim/combat/sidearms.hpp"
#include "rwsim/combat/turret.hpp"
#include "rwsim/core/gen_hash.hpp"
#include "rwsim/core/ticks.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/ce_comp_properties.hpp"
#include "rwsim/data/ce_defs.hpp"
#include "rwsim/data/damage_defs.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/pawn_kind_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/stats/stat_def_of.hpp"
#include "rwsim/stats/verb_stats.hpp"
#include "rwsim/world/destroy_after_delay.hpp"
#include "rwsim/world/game_null_reference.hpp"
#include "rwsim/world/gen_adj.hpp"
#include "rwsim/world/lifespan.hpp"
#include "rwsim/world/listener.hpp"
#include "rwsim/world/mech_power_cell.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/power_net.hpp"
#include "rwsim/world/refuelable.hpp"
#include "rwsim/world/stat_source.hpp"
#include "rwsim/world/thing_class.hpp"
#include "rwsim/world/thing_lifecycle.hpp"

namespace rwsim::combat {
namespace {

using detail::VerbDefinition;

const StatSource& require_stats(const World& world) {
  if (world.stats == nullptr) throw std::logic_error("combat attacks require World.stats");
  return *world.stats;
}

bool try_cast_shot(World& world, Thing& caster, const VerbDefinition& definition) {
  // Verb_CastAbility.TryCastShot (Verb_CastPsycast inherits it).
  if (definition.ref.source == VerbSource::Ability) {
    return detail::try_cast_shot_ability(world, *as_pawn(caster), definition);
  }
  // Verb_ShootCE.TryCastShot and the CE launch verbs'.
  if (definition.properties->is_ce_launch_verb()) return ce::try_cast_shot(world, caster, definition);
  const std::string& verb_class = definition.properties->verb_class;
  if (const std::optional<bool> cast = detail::try_cast_shot_apparel(world, caster, definition)) return *cast;
  if (verb_class == "Verb_BeatFire" || verb_class == "Verb_Ignite") {
    // Both read CasterPawn; only a Pawn_NativeVerbs owns them.
    Pawn& pawn = *as_pawn(caster);
    return verb_class == "Verb_BeatFire" ? detail::try_cast_shot_beat_fire(world, pawn, definition.ref)
                                         : detail::try_cast_shot_ignite(world, pawn, definition.ref);
  }
  if (verb_class == "Verb_SpewFire") {
    // Verse.Verb_SpewFire.TryCastShot makes one directional Flame explosion
    // per shot of the Scorcher's burst.
    const LocalTarget target = detail::verb_instance(world, caster, definition.ref).current_target;
    if (target.thing != nullptr && target.thing->map != caster.map) return false;
    const Cell offset = target.cell_of() - caster.position;
    const float angle = mathf::atan2(-static_cast<float>(offset.z), static_cast<float>(offset.x)) * 57.29578f;
    ExplosionParams params;
    params.center = caster.position;
    params.radius = detail::effective_range(world, caster, definition);
    params.dam_type = &world.pack().get<DamageDef>("Flame");
    params.instigator = &caster;
    params.affected_angle = FloatRange(angle - 13.0f, angle + 13.0f);
    params.post_explosion_spawn_thing_def = &world.pack().get<ThingDef>("Filth_FlammableBile");
    params.post_explosion_spawn_chance = 1.0f;
    params.chance_to_start_fire = 1.0f;
    params.propagation_speed = 0.6f;
    do_explosion(world, params);
    detail::verb_instance(world, caster, definition.ref).last_shot_tick = world.tick();
    return true;
  }
  if (definition.properties->shoots_beam()) return detail::try_cast_shot_beam(world, caster, definition);
  if (definition.properties->is_melee_attack()) {
    // Verb_MeleeAttack.TryCastShot reads CasterPawn; no turret gun has a melee verb.
    Pawn* pawn = as_pawn(caster);
    if (pawn == nullptr) throw std::logic_error(describe(caster) + " cannot cast a melee verb: it is not a pawn");
    if (verb_class == "Verb_MeleeAttackCE") return ce::try_cast_shot_melee(world, *pawn, definition.ref);
    return detail::try_cast_shot_melee(world, *pawn, definition.ref);
  }
  const bool cast = detail::try_cast_shot_launch_projectile(world, caster, definition.ref);
  if (verb_class != "Verb_ShootOneUse" && verb_class != "Verb_LaunchProjectileStaticOneUse") return cast;
  // Verb_ShootOneUse.TryCastShot and Verb_LaunchProjectileStaticOneUse.TryCastShot
  // (the turret pack): the weapon or pack is used up by the burst's last shot,
  // or by a burst that fails after its first shot (ShotsPerBurst for the
  // first, BurstShotCount for the second; a pack has one shot either way).
  const VerbInstance* verb = detail::find_verb_instance(caster, definition.ref);
  if (verb == nullptr) return cast;
  const int burst = verb_class == "Verb_ShootOneUse" ? detail::shots_per_burst(*definition.properties)
                                                     : definition.properties->burst_shot_count;
  const bool spent = cast ? verb->burst_shots_left <= 1 : verb->burst_shots_left < burst;
  if (spent && definition.equipment && !definition.equipment->destroyed) {
    destroy(world, *definition.equipment);
    if (world.simple_sidearms && verb_class == "Verb_ShootOneUse") {
      if (Pawn* pawn = as_pawn(caster)) replace_spent_sidearm(world, *pawn, *definition.equipment);
    }
  }
  return cast;
}

// caster.TryGetComp<CompRefuelable>()?.ConsumeFuel(amount): a turret's barrel;
// a pawn has no CompRefuelable.
void consume_caster_fuel(World& world, Thing& caster, float amount) {
  Building* building = as_building(caster);
  if (building != nullptr && building->fuel.has_value()) consume_fuel(world, *building, amount);
}

// Verb.NonInterruptingSelfCast.
bool non_interrupting_self_cast(const VerbInstance& verb, const VerbProperties& properties) {
  return properties.non_interrupting_self_cast || verb.non_interrupting_self_cast;
}

// Pawn.Notify_UsedVerb: the attack sound chance (a mutant's own chance needs
// Anomaly mutants), then UpdatePyroVerbThought (the listener's
// pawn_used_verb, ai's mood).
void notify_used_verb(World& world, Pawn& caster, const VerbRef& verb, const LocalTarget& target) {
  const LifeStageDef* life_stage = cur_life_stage(caster);
  if (life_stage == nullptr) throw std::logic_error(describe(caster) + " has no life stage");
  Rand rand = detail::open_stream(world, caster, rng::kVerbUse);
  static_cast<void>(rand.chance(life_stage->sound_attack_chance));
  if (world.listener != nullptr) world.listener->pawn_used_verb(world, caster, verb, target);
}

void verbs_tick_of(World& world, Pawn& pawn, ThingId owner) {
  // Verb.VerbTick does nothing for a verb that is not bursting. Combat
  // Extended's Harmony_VerbTracker_Modify_VerbsTick runs VerbTickCE after the
  // VerbTick of each of its launch verbs, bursting or not.
  for (std::size_t i = 0; i < pawn.combat.verbs.size(); ++i) {
    const VerbInstance& verb = pawn.combat.verbs[i];
    if (verb.ref.owner != owner || verb.ref.source != VerbSource::Equipment) continue;
    const VerbRef ref = verb.ref;
    const bool ce = verb.ce.has_value();
    if (verb.state == VerbState::Bursting) detail::verb_tick(world, pawn, ref);
    if (ce) ce::verb_tick_ce(world, pawn, ref);
  }
}

}  // namespace

namespace detail {

Rand open_stream(World& world, Thing& entity, std::uint16_t purpose) {
  CombatRngCounter& counter = entity.combat_rng;
  if (counter.tick != world.tick()) {
    counter.tick = world.tick();
    counter.sequence = 0;
  }
  return world.rand(purpose, entity.id, counter.sequence++);
}

void require_supported_cast(const VerbDefinition& definition) {
  const VerbProperties& properties = *definition.properties;
  if (properties.is_ce_launch_verb()) {
    ce::require_supported_cast(definition);
    return;
  }
  const std::string& verb_class = properties.verb_class;
  if (definition.ref.source == VerbSource::Ability) {
    if (supported_ability_verb_class(properties)) return;
    throw std::logic_error("casting the ability verb " + verb_class +
                           " is deferred (docs/ARCHITECTURE.md, Deferred (combat))");
  }
  if (verb_class == "Verb_MeleeAttackDamage" || verb_class == "Verb_MeleeAttackCE" || verb_class == "Verb_BeatFire" ||
      verb_class == "Verb_Ignite") {
    // Verb_MeleeAttackCE.Available: a tool that needs an attachment is
    // usable only on a weapon platform that has it; attachments are not
    // modelled yet.
    if (const Tool* tool = definition.tool;
        verb_class == "Verb_MeleeAttackCE" && tool != nullptr && tool->ce != nullptr &&
        tool->ce->required_attachment != nullptr && definition.equipment != nullptr &&
        is_a(*definition.equipment, "WeaponPlatform")) {
      throw std::logic_error("a melee tool that needs a weapon attachment is deferred with attachments");
    }
    return;
  }
  if (verb_class == "Verb_SpewFire") return;
  if (properties.shoots_beam()) {
    // Verb_ShootBeam.ApplyDamage names EquipmentSource's def; every beam verb is a weapon's.
    if (definition.equipment == nullptr) throw std::logic_error(verb_class + " without an EquipmentSource");
    return;
  }
  if (is_apparel_cast_verb(properties)) {
    // The pack verbs read their EquipmentSource, the pack.
    if (definition.equipment == nullptr) throw std::logic_error(verb_class + " without an EquipmentSource");
    return;
  }
  if (verb_class == "Verb_Shoot" || verb_class == "Verb_ShootOneUse" || verb_class == "Verb_LaunchProjectile" ||
      verb_class == "Verb_LaunchProjectileStatic" || verb_class == "Verb_LaunchProjectileStaticOneUse" ||
      verb_class == "Verb_LaunchProjectileStaticPsychic") {
    if (properties.forced_miss_even_dispersal) {
      throw std::logic_error(
          "Verb_LaunchProjectile.GenerateEvenDispersalForcedMissTargets is deferred with the rocketswarm launcher");
    }
    if (const ThingDef* projectile = verb_projectile(definition)) require_supported_projectile(*projectile);
    return;
  }
  throw std::logic_error("casting " + verb_class + " is deferred (docs/ARCHITECTURE.md, Deferred (combat))");
}

void try_cast_next_burst_shot(World& world, Thing& caster, VerbRef ref) {
  const VerbDefinition definition = detail::require_verb(world, caster, ref);
  const VerbProperties& properties = *definition.properties;
  const LocalTarget target = detail::verb_instance(world, caster, ref).current_target;
  const bool cast = detail::available_acting(world, caster, definition) && try_cast_shot(world, caster, definition);
  Pawn* pawn = as_pawn(caster);
  if (cast) {
    // The muzzle flash and the cast sounds are visual. A pawn caster:
    // Pawn.Notify_UsedVerb, then the mind state (every pawn here has a think
    // tree, so Notify_EngagedTarget fires for its enemy target).
    if (pawn != nullptr) {
      notify_used_verb(world, *pawn, ref, target);
      if (world.listener != nullptr) {
        if (detail::same_target(target, LocalTarget(pawn->ai.mind.enemy_target))) {
          world.listener->engaged_target(world, *pawn);
        }
        world.listener->attacked_target(world, *pawn, target);
      }
      if (ref.source == VerbSource::Terrain) pawn->combat.last_terrain_based_verb_use_tick = world.tick();
      // Pawn_HealthTracker.Notify_UsedVerb reaches no hediff comp that reacts,
      // and ThingWithComps.Notify_UsedWeapon no comp (its ideoligion events
      // are out of scope).
      if (!pawn->spawned) {
        if (VerbInstance* active = detail::find_verb_instance(caster, ref)) detail::reset_verb(*active);
        return;
      }
    }
    if (Building* turret = as_building(caster); turret != nullptr && turret->turret && turret->mannable) {
      turret->turret->last_shot_tick = world.tick();
    }
    if (properties.consume_fuel_per_shot > 0.0f) consume_caster_fuel(world, caster, properties.consume_fuel_per_shot);
  }
  VerbInstance* verb = detail::find_verb_instance(caster, ref);
  if (verb == nullptr) return;
  if (cast) {
    --verb->burst_shots_left;
  } else {
    verb->burst_shots_left = 0;
  }
  // Combat Extended's transpiler (Harmony_Verb_TryCastNextBurstShot) sets
  // neither cooldown on a caster that is no longer spawned, which a riposte
  // that killed it leaves after a failed cast.
  const bool cooldown_allowed =
      pawn != nullptr && !non_interrupting_self_cast(*verb, properties) &&
      (world.ruleset() != Ruleset::CombatExtended || pawn->spawned);
  if (verb->burst_shots_left > 0) {
    verb->ticks_to_next_burst_shot = properties.ticks_between_burst_shots;
    if (cooldown_allowed) {
      detail::set_stance(world, *pawn,
                         detail::make_busy_stance(world, StanceKind::Cooldown, properties.ticks_between_burst_shots + 1,
                                                  verb->current_target, ref));
    }
    return;
  }
  verb->state = VerbState::Idle;
  if (cooldown_allowed) {
    const stats::StatDefOf& defs = stats::StatDefOf::of(world.pack());
    const stats::VerbStats verb_stats(require_stats(world), defs);
    const int cooldown = verb_stats.cooldown_ticks(properties, definition.tool, pawn, definition.equipment);
    detail::set_stance(world, *pawn,
                       detail::make_busy_stance(world, StanceKind::Cooldown, cooldown, verb->current_target, ref));
  }
  // castCompleteCallback is a turret gun's BurstComplete.
  if (verb->cast_complete_callback) detail::burst_complete(world, *as_building(caster));
  if (properties.consume_fuel_per_burst > 0.0f) consume_caster_fuel(world, caster, properties.consume_fuel_per_burst);
}

void reset_verb(VerbInstance& verb) {
  verb.state = VerbState::Idle;
  verb.current_target = LocalTarget::invalid();
  verb.current_destination = LocalTarget::invalid();
  verb.burst_shots_left = 0;
  verb.ticks_to_next_burst_shot = 0;
  verb.cast_complete_callback = false;
  verb.surprise_attack = false;
  verb.prevent_friendly_fire = false;
  verb.forced_miss_even_dispersal_cache.clear();
  // Verb_LaunchProjectileCE.Reset after the base: resetRetarget.
  ce::reset(verb);
}

void warmup_complete(World& world, Thing& caster, VerbRef ref) {
  const VerbDefinition definition = require_verb(world, caster, ref);
  if (definition.properties->is_ce_launch_verb()) {
    ce::warmup_complete(world, caster, definition);
    return;
  }
  if (definition.properties->shoots_beam()) {
    beam_warmup_complete(world, caster, definition);
    return;
  }
  VerbInstance& verb = verb_instance(world, caster, ref);
  verb.burst_shots_left = shots_per_burst(*definition.properties);
  verb.state = VerbState::Bursting;
  try_cast_next_burst_shot(world, caster, ref);
}

void verb_tick(World& world, Thing& caster, VerbRef ref) {
  VerbInstance* verb = find_verb_instance(caster, ref);
  if (verb == nullptr || verb->state != VerbState::Bursting) return;
  const Pawn* pawn = as_pawn(caster);
  if (!caster.spawned || (pawn != nullptr && pawn->combat.stunner.stunned())) {
    reset_verb(*verb);
    return;
  }
  --verb->ticks_to_next_burst_shot;
  if (verb->ticks_to_next_burst_shot <= 0) try_cast_next_burst_shot(world, caster, ref);
  // Verb.BurstingTick: Verb_ShootBeam steps its sweep (ticksToNextPathStep);
  // the rest of it is drawing. Only a beam verb has a path.
  verb = find_verb_instance(caster, ref);
  if (verb != nullptr && !verb->beam_path.empty()) --verb->ticks_to_next_path_step;
}

}  // namespace detail

bool start_attack(World& world, Thing& caster, VerbRef ref, LocalTarget target, const CastOptions& options) {
  if (!ref.is_valid()) throw std::invalid_argument("start_attack needs a verb");
  if (!caster.spawned) return false;
  if (target.has_thing() && is_untargetable_power_infrastructure(*target.thing->def)) return false;
  const VerbDefinition definition = detail::require_verb(world, caster, ref);
  detail::require_supported_cast(definition);
  // Verb_ShootBeam.TryStartCastOn: a beam that targets the ground casts at the cell.
  if (definition.properties->shoots_beam() && definition.properties->beam_targets_ground) {
    target = LocalTarget(target.cell_of());
  }
  if (detail::verb_instance(world, caster, ref).state == VerbState::Bursting ||
      !can_hit_target(world, caster, ref, target)) {
    return false;
  }
  // Combat Extended's Harmony_Verb_TryStartCastOn runs before
  // Verb.CausesTimeSlowdown, which asks the camera for normal speed.
  if (definition.properties->is_shoot_ce_verb() &&
      !ce::try_start_cast_reload_check(world, caster, definition, target, options.destination)) {
    return false;
  }
  VerbInstance& verb = detail::verb_instance(world, caster, ref);
  verb.surprise_attack = options.surprise_attack;
  verb.can_hit_non_target_pawns_now = options.can_hit_non_target_pawns;
  verb.prevent_friendly_fire = options.prevent_friendly_fire;
  verb.non_interrupting_self_cast = options.non_interrupting_self_cast;
  verb.current_target = target;
  verb.current_destination = options.destination;

  Pawn* pawn = as_pawn(caster);
  const float warmup = detail::warmup_time(world, definition);
  if (pawn != nullptr && warmup > 0.0f) {
    ShootLine line;
    if (!detail::try_find_shoot_line(world, *pawn, definition, pawn->position, target, line)) return false;
    const stats::StatDefOf& defs = stats::StatDefOf::of(world.pack());
    const float aiming_delay = require_stats(world).stat_value(*pawn, defs.aiming_delay_factor, true);
    const int ticks = ticks::seconds_to_ticks(warmup * aiming_delay);
    // Stance_Warmup's constructor keeps the target's shield bubble showing
    // (CompShield.KeepDisplaying), for an ability only a hostile one.
    if (target.thing != nullptr && detail::warmup_keeps_target_shield_displayed(*pawn, ref)) {
      if (Pawn* target_pawn = as_pawn(*target.thing); target_pawn != nullptr && target_pawn->combat.shield) {
        target_pawn->combat.shield->last_keep_display_tick = world.tick();
      }
    }
    detail::set_stance(world, *pawn, detail::make_busy_stance(world, StanceKind::Warmup, ticks, target, ref));
    if (definition.properties->stun_target_on_cast_start && target.thing != nullptr) {
      if (Pawn* target_pawn = as_pawn(*target.thing)) stun_for(*target_pawn, ticks);
    }
  } else {
    // Verb.TryStartCastOn stamps an ability's lastCastTick before it casts.
    if (pawn != nullptr && ref.source == VerbSource::Ability) {
      detail::ability_cast_starting_without_warmup(world, *pawn, ref);
    }
    detail::warmup_complete(world, caster, ref);
  }
  // Verb_CastAbility.TryStartCastOn after the base: stunTargetWhileCasting.
  if (pawn != nullptr && ref.source == VerbSource::Ability) detail::ability_cast_started(world, *pawn, ref, target);
  // Verb_LaunchProjectileCE.TryStartCastOn after the base.
  if (definition.properties->is_ce_launch_verb()) ce::cast_started(world, caster, definition);
  return true;
}

bool try_start_attack(World& world, Pawn& pawn, LocalTarget target) {
  if (pawn.combat.full_body_busy()) return false;
  if (work_tag_is_disabled(pawn, WorkTags::Violent)) return false;
  const std::optional<VerbRef> verb = try_get_attack_verb(world, pawn, target.thing, !is_colonist(world, pawn));
  if (!verb) return false;
  const VerbDefinition definition = detail::require_verb(world, pawn, *verb);
  const LocalTarget cast_target =
      definition.properties->ai_ranged_always_shoot_ground_below_target ? LocalTarget(target.cell_of()) : target;
  return start_attack(world, pawn, *verb, cast_target);
}

bool try_melee_attack(World& world, Pawn& pawn, Thing& target, VerbRef verb_to_use, bool surprise_attack) {
  if (pawn.combat.full_body_busy()) return false;
  if (!kind_def_of(pawn).can_melee_attack) return false;
  if (verb_to_use.is_valid()) {
    const std::optional<VerbDefinition> definition = detail::resolve_verb(world, pawn, verb_to_use);
    if (!definition || !detail::is_still_usable_by(world, pawn, *definition)) return false;
    // The game logs a warning for a verb that is not a melee attack.
    if (!definition->properties->is_melee_attack()) return false;
  }
  const std::optional<VerbRef> verb =
      verb_to_use.is_valid() ? std::optional<VerbRef>(verb_to_use) : try_get_melee_verb(world, pawn, &target);
  if (!verb) return false;
  CastOptions options;
  options.surprise_attack = surprise_attack;
  static_cast<void>(start_attack(world, pawn, *verb, LocalTarget(&target), options));
  return true;
}

void equipment_tick(World& world, Pawn& pawn) {
  // Pawn_EquipmentTracker.EquipmentTrackerTick walks the live list by index.
  for (std::size_t i = 0; i < pawn.equipment.size(); ++i) {
    const Thing& thing = *pawn.equipment[i];
    if (thing.def->ticker_type != TickerType::Normal) verbs_tick_of(world, pawn, thing.id);
  }
}

void comps_tick(World& world, Thing& thing) {
  for (const Poly<CompProperties>& comp : thing.def->comps) {
    if (comp == nullptr) continue;
    switch (comp->comp) {
      case ThingCompClass::Devourer:
        if (Pawn* pawn = as_pawn(thing)) digestion_tick(world, *pawn);
        break;
      case ThingCompClass::AttachBase:
        // CompAttachBase.CompTick: the attached fires move to the parent's cell.
        if (Pawn* pawn = as_pawn(thing)) {
          for (Thing* attachment : pawn->combat.attachments) set_position(*attachment, pawn->position);
        }
        break;
      case ThingCompClass::Explosive:
      case ThingCompClass::ExplosivePowered:
        detail::explosive_comp_tick(world, thing);
        break;
      case ThingCompClass::ApparelReloadable:
        detail::apparel_reloadable_comp_tick(thing);
        break;
      case ThingCompClass::FirefoamPack:
      case ThingCompClass::ToxPack:
      case ThingCompClass::DisruptorFlarePack: {
        // CompAIUsablePack.CompTick.
        const auto* pack = comp->as<CompProperties_AIUSablePack>();
        if (pack == nullptr) throw std::logic_error(comp->comp_class + " needs CompProperties_AIUSablePack");
        detail::ai_usable_pack_comp_tick(world, thing, *pack);
        break;
      }
      case ThingCompClass::MechCarrier:
        if (Pawn* pawn = as_pawn(thing); pawn && pawn->combat.carrier && pawn->combat.carrier->cooldown > 0) {
          --pawn->combat.carrier->cooldown;
        }
        break;
      case ThingCompClass::MechPowerCell:
        mech_power_cell_comp_tick(world, thing);
        break;
      case ThingCompClass::TurretGun:
        if (Pawn* pawn = as_pawn(thing); pawn != nullptr && pawn->combat.mounted_turret) {
          detail::mounted_turret_tick(world, *pawn);
        }
        break;
      case ThingCompClass::ProjectileInterceptor:
        interceptor_comp_tick(world, thing);
        break;
      case ThingCompClass::DisruptorFlare:
        disruptor_flare_comp_tick(world, thing);
        break;
      case ThingCompClass::HunterDrone:
        detail::hunter_drone_comp_tick(world, thing);
        if (thing.destroyed) return;
        break;
      case ThingCompClass::ReleaseGas:
        detail::release_gas_comp_tick(world, thing);
        break;
      case ThingCompClass::DestroyAfterDelay:
        destroy_after_delay_comp_tick(world, thing);
        break;
      case ThingCompClass::Lifespan:
        lifespan_comp_tick(world, thing);
        break;
      case ThingCompClass::Stunnable:
        // CompStunnable.CompTick: the building's StunHandler.
        if (Building* building = as_building(thing); building != nullptr && building->stunner.has_value()) {
          detail::stun_handler_tick(*building->stunner, thing);
        }
        break;
      case ThingCompClass::Equippable: {
        // CompEquippable.CompTick: a held weapon ticks its verbs.
        if (thing.holder == nullptr) break;
        Pawn* holder = as_pawn(*thing.holder);
        if (holder == nullptr || std::ranges::find(holder->equipment, &thing) == holder->equipment.end()) break;
        verbs_tick_of(world, *holder, thing.id);
        break;
      }
      case ThingCompClass::SpawnLarva:  // PostDestroy only.
      case ThingCompClass::Other:
        break;
    }
  }
}

void tick_thing(World& world, Thing& thing) {
  if (Explosion* explosion = as_explosion(thing)) {
    explosion_tick(world, *explosion);
    return;
  }
  if (thing.incinerator_spray.has_value()) {
    incinerator_spray_tick(world, thing);
    return;
  }
  // Fire.Tick and Projectile.Tick play sounds only; Pawn.Tick is game's.
  // Under Combat Extended, Harmony_Fire_Tick's postfix feeds the black smoke.
  if (Fire* fire = as_fire(thing)) {
    if (world.ruleset() == Ruleset::CombatExtended) ce::fire_tick_postfix(world, *fire);
    return;
  }
  if (thing.kind == ThingKind::Projectile || thing.kind == ThingKind::Pawn) return;
  // ProjectileCE.Tick after ThingWithComps.Tick.
  if (thing.projectile_ce.has_value()) {
    comps_tick(world, thing);
    if (!thing.destroyed) ce::projectile_tick(world, thing);
    return;
  }
  if (Building* building = as_building(thing); building != nullptr && building->turret.has_value()) {
    turret_tick(world, *building);
    return;
  }
  if (is_a(thing, "ThingWithComps")) comps_tick(world, thing);
  // Building_Battery.Tick, after its battery comp has run.
  if (Building* battery = as_building(thing);
      world.simulate_power_nets && battery != nullptr && battery->power && !battery->destroyed &&
      battery->power->battery_wick_ticks > 0 && --battery->power->battery_wick_ticks == 0) {
    Rand rand = detail::open_stream(world, *battery, rng::kBatteryExplosion);
    const CellRect rect = gen_adj::occupied_rect(*battery);
    ExplosionParams explosion;
    explosion.center = {rand.range_inclusive(rect.min_x, rect.max_x), rand.range_inclusive(rect.min_z, rect.max_z)};
    explosion.radius = rand.range(0.5f, 1.0f) * 3.0f;
    explosion.dam_type = &world.pack().get<DamageDef>("Flame");
    do_explosion(world, explosion);
    battery->power->stored_energy = mathf::max(0.0f, battery->power->stored_energy - 400.0f);
  }
}

namespace {

// CombatExtended.CompArmorDurability.CompTickInterval: regenerating natural
// armor regains its RegenValue for each RegenInterval the timer holds.
void armor_durability_tick_interval(Thing& thing, const CompProperties_ArmorDurability& props, int delta) {
  if (!props.regenerates) return;
  ArmorDurabilityState& state = *thing.armor_durability;
  if (state.timer >= props.regen_interval) {
    const int elapsed = state.timer / props.regen_interval;
    if (state.cur_durability < props.durability) {
      state.cur_durability +=
          mathf::min(props.regen_value * static_cast<float>(elapsed), props.durability - state.cur_durability);
    }
    state.timer -= elapsed * props.regen_interval;
  }
  state.timer += delta;
}

// CombatExtended.CompTacticalManager.CompTickInterval: every 120 hash ticks
// while Active (not crawling; mutants are not modelled) it drops its
// targetedBy caches, then for a spawned pawn whose job is not the comp's own
// curJob (never set) and whose def does not always show the weapon tells the
// pawns the job targets (Notify_BeingTargetedBy): lists no rule reads
// (ai/ai_state.hpp CeTacticsState). What a fight meets is the read of the
// def, which for a cleared job (Job.Clear) raises the game's
// NullReferenceException.
void tactical_manager_tick_interval(World& world, const Pawn& pawn, int delta) {
  if (!gen::is_hash_interval_tick(world.tick(), pawn.id, 120, delta) || health::crawling(world, pawn)) return;
  if (pawn.spawned && cur_job_cleared(pawn)) {
    throw GameNullReference("CompTacticalManager.CompTickInterval of the cleared job of " + describe(pawn));
  }
}

}  // namespace

void comps_tick_interval(World& world, Thing& thing, int delta) {
  // The comps whose CompTickInterval the sim models, all Combat Extended's,
  // in the def's comp order: CompTacticalManager, CompArmorDurability and
  // CompSuppressable.
  Pawn* pawn = as_pawn(thing);
  const bool suppressable = pawn != nullptr && pawn->combat.ce.suppressable.has_value();
  const bool tactics = pawn != nullptr && pawn->ai.ce_tactics.has_value();
  const bool hunter_drone = pawn != nullptr && pawn->hunter_drone.has_value();
  if (!thing.armor_durability.has_value() && !suppressable && !tactics && !hunter_drone) return;
  for (const Poly<CompProperties>& comp : thing.def->comps) {
    if (comp == nullptr) continue;
    if (const auto* durability = comp->as<CompProperties_ArmorDurability>()) {
      if (thing.armor_durability.has_value()) armor_durability_tick_interval(thing, *durability, delta);
    } else if (suppressable && comp->as<CompProperties_Suppressable>() != nullptr) {
      ce::suppressable_tick_interval(world, *pawn, delta);
    } else if (tactics && comp->as<CompProperties_TacticalManager>() != nullptr) {
      tactical_manager_tick_interval(world, *pawn, delta);
    } else if (hunter_drone && comp->comp == ThingCompClass::HunterDrone) {
      detail::hunter_drone_comp_tick_interval(world, *pawn, delta);
    }
  }
}

void tick_thing_interval(World& world, Thing& thing, int delta) {
  if (Projectile* projectile = as_projectile(thing)) {
    projectile_tick_interval(world, *projectile, delta);
  } else if (Fire* fire = as_fire(thing)) {
    fire_tick_interval(world, *fire, delta);
  } else if (thing.pawn_flyer.has_value()) {
    pawn_flyer_tick_interval(world, thing, delta);
  } else if (thing.filth.has_value() && is_a(thing, "IncendiaryFuel")) {
    // CombatExtended.IncendiaryFuel.TickInterval.
    ce::incendiary_fuel_tick_interval(world, thing);
  } else if (thing.smoke.has_value()) {
    // CombatExtended.Smoke.TickInterval.
    ce::smoke_tick_interval(world, thing, delta);
  } else if (thing.ammo_thing.has_value()) {
    // CombatExtended.AmmoThing.TickInterval: the cook-off.
    ce::ammo_thing_tick_interval(world, thing, delta);
  } else if (world.ruleset() == Ruleset::CombatExtended && is_a(thing, "Flare")) {
    // CombatExtended.Flare.TickInterval.
    ce::flare_tick_interval(world, thing);
  }
}

void notify_comps_post_despawn(World& world, Thing& thing, DestroyMode) {
  if (thing.explosive.has_value()) detail::explosive_post_despawn(thing);
  // Building_TurretGun.DeSpawn after its base: ResetCurrentTarget. The steps
  // of Building.DeSpawn between the comps and it read no turret state.
  // Building_TurretGunCE.DeSpawn first leaves CE's TurretTracker.
  if (Building* building = as_building(thing); building != nullptr && building->turret.has_value()) {
    if (world.ruleset() == Ruleset::CombatExtended && ce::is_ce_turret(*building)) ce::turret_despawn(world, *building);
    detail::reset_current_target(*building->turret);
  }
}

void notify_comps_post_destroy(World& world, Thing& thing, DestroyMode mode) {
  for (const Poly<CompProperties>& comp : thing.def->comps) {
    if (comp == nullptr) continue;
    if (comp->comp == ThingCompClass::Explosive || comp->comp == ThingCompClass::ExplosivePowered) {
      detail::explosive_post_destroy(world, thing, mode);
    } else if (comp->comp == ThingCompClass::MechCarrier) {
      // CompMechCarrier.PostDestroy kills even the urchins that have moved away.
      if (auto* pawn = as_pawn(thing); pawn && pawn->combat.carrier) {
        for (Pawn* child : pawn->combat.carrier->released) {
          if (!child->dead()) health::kill(world, *child, nullptr);
        }
      }
    } else if (comp->comp == ThingCompClass::AttachBase) {
      // CompAttachBase.PostDestroy: the attached fires go too, last first; each
      // detaches itself as it is destroyed.
      if (Pawn* pawn = as_pawn(thing)) {
        std::vector<Thing*>& attachments = pawn->combat.attachments;
        for (std::size_t i = attachments.size(); i-- > 0;) {
          if (i < attachments.size()) destroy(world, *attachments[i]);
        }
      }
    }
  }
  // AttachableThing.Destroy after its base: CompAttachBase.RemoveAttachment on the parent.
  if (Fire* fire = as_fire(thing); fire != nullptr && fire->fire.parent != nullptr) {
    if (Pawn* parent = as_pawn(*fire->fire.parent)) {
      std::vector<Thing*>& attachments = parent->combat.attachments;
      const auto it = std::ranges::find(attachments, &thing);
      if (it != attachments.end()) attachments.erase(it);
    }
  }
}

}  // namespace rwsim::combat
