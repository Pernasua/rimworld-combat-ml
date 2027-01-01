#include "rwsim/game/simulation.hpp"

#include <algorithm>
#include <stdexcept>
#include <utility>

#include "rwsim/ai/ai.hpp"
#include "rwsim/ai/anomaly.hpp"
#include "rwsim/ai/carry.hpp"
#include "rwsim/ai/ce_tactics.hpp"
#include "rwsim/ai/needs.hpp"
#include "rwsim/combat/ability.hpp"
#include "rwsim/combat/ce_explosion.hpp"
#include "rwsim/combat/ce_smoke.hpp"
#include "rwsim/combat/fire.hpp"
#include "rwsim/combat/pawn_flyer.hpp"
#include "rwsim/combat/projectile.hpp"
#include "rwsim/combat/resurrection.hpp"
#include "rwsim/core/gen_hash.hpp"
#include "rwsim/core/hashing.hpp"
#include "rwsim/data/ability_defs.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/hediff_defs.hpp"
#include "rwsim/data/job_defs.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/health/hemogen.hpp"
#include "rwsim/health/psychic_entropy.hpp"
#include "rwsim/world/ce_weather.hpp"
#include "rwsim/world/cell_indices.hpp"
#include "rwsim/world/door.hpp"
#include "rwsim/world/faction.hpp"
#include "rwsim/world/game_null_reference.hpp"
#include "rwsim/world/lifespan.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/path_finder.hpp"
#include "rwsim/world/path_follower.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/thing_class.hpp"
#include "rwsim/world/vacuum_grid.hpp"

namespace rwsim::game {

namespace {

// Thing.MaxTickIntervalRate, Thing.MinTickIntervalRate and Building's override.
constexpr int kMaxTickIntervalRate = 15;
constexpr int kMinTickIntervalRate = 1;
constexpr int kBuildingMinTickIntervalRate = 6;
// The camera rate of a thing out of view (GenTicks.GetCameraUpdateRate),
// Pawn.UpdateRateTicks of an animal and Projectile.UpdateRateTicks out of view.
constexpr int kOutOfViewUpdateRate = 15;

// Not Pawn.IsWorldPawn and alive: the pawn is spawned, or held: by a spawned
// PawnFlyer (a jump in flight) or in another pawn's hands (Pawn_CarryTracker,
// a carried downed pawn). Dead pawns and pawns that left the map have no job
// tracker running.
bool jobs_run(const Pawn& pawn) { return pawn.spawned || pawn.holder != nullptr; }

SimulationSettings validated(SimulationSettings settings) {
  if (settings.update_rate_ticks < kMinTickIntervalRate || settings.update_rate_ticks > kMaxTickIntervalRate) {
    throw std::invalid_argument("update_rate_ticks must be 1 to 15, not " + std::to_string(settings.update_rate_ticks));
  }
  return settings;
}

std::shared_ptr<const DataPack> required(std::shared_ptr<const DataPack> pack) {
  if (pack == nullptr) throw std::invalid_argument("a Simulation needs a data pack");
  return pack;
}

const DifficultyDef& difficulty_named(const DataPack& pack, const std::string& name) {
  const DifficultyDef* def = pack.defs<DifficultyDef>().find(name);
  if (def == nullptr) throw std::invalid_argument("no DifficultyDef named " + name);
  return *def;
}

// The pawn wearing the thing when it is a shield belt (CompShield's
// PawnOwner); null otherwise.
Pawn* shield_wearer(Thing& thing) {
  if (thing.holder == nullptr || thing.def->comp_properties<CompProperties_Shield>() == nullptr) return nullptr;
  Pawn* wearer = as_pawn(*thing.holder);
  if (wearer == nullptr || std::ranges::find(wearer->apparel, &thing) == wearer->apparel.end()) return nullptr;
  return wearer;
}

// ---- state_hash ---------------------------------------------------------------

void hash_def(Fnv1a64& h, const Def* def) {
  h.str(def != nullptr ? std::string_view(def->def_name) : std::string_view());
}

void hash_cell(Fnv1a64& h, Cell c) {
  h.i32(c.x);
  h.i32(c.z);
}

void hash_target(Fnv1a64& h, const LocalTarget& target) {
  h.i32(target.thing != nullptr ? target.thing->id : kNoThing);
  hash_cell(h, target.cell);
}

void hash_vector(Fnv1a64& h, Vector3 v) {
  h.f32(v.x);
  h.f32(v.y);
  h.f32(v.z);
}

void hash_verb(Fnv1a64& h, const VerbRef& ref) {
  h.i32(ref.owner);
  h.u8(static_cast<std::uint8_t>(ref.source));
  h.i32(ref.index);
  h.i32(ref.hediff_load_id);
  if (ref.source == VerbSource::Ability) h.i32(ref.ability_id);
}

void hash_verbs(Fnv1a64& h, const std::vector<VerbInstance>& verbs) {
  h.u64(verbs.size());
  for (const VerbInstance& verb : verbs) {
    hash_verb(h, verb.ref);
    h.u8(static_cast<std::uint8_t>(verb.state));
    h.i32(verb.burst_shots_left);
    h.i32(verb.ticks_to_next_burst_shot);
    h.i32(verb.last_shot_tick);
    hash_target(h, verb.current_target);
    // A Combat Extended launch verb's own fields.
    if (verb.ce.has_value()) {
      const CeVerbState& ce = *verb.ce;
      h.i32(ce.num_shots_fired);
      h.f32(ce.estimated_targ_dist);
      h.f32(ce.last_shot_angle);
      h.f32(ce.last_shot_rotation);
      h.f32(ce.last_recoil_deg);
      h.boolean(ce.is_aiming);
      h.boolean(ce.repeating);
    }
  }
}

void hash_pawn(Fnv1a64& h, const Pawn& pawn) {
  if (pawn.recorded_update_rate) h.i32(*pawn.recorded_update_rate);
  const HealthState& health = pawn.health;
  h.u8(static_cast<std::uint8_t>(health.state));
  h.u64(health.hediffs.size());
  for (const HediffRecord& hediff : health.hediffs) {
    h.i32(hediff.load_id);
    hash_def(h, hediff.def);
    h.i32(hediff.part_index);
    h.f32(hediff.severity);
    if (hediff.death_refusal_uses > 0) h.i32(hediff.death_refusal_uses);
    h.i32(hediff.age_ticks);
  }
  h.i32(health.next_hediff_load_id);
  h.i32(health.rng_tick);
  h.u32(health.rng_sequence);

  const CombatState& combat = pawn.combat;
  h.u8(static_cast<std::uint8_t>(combat.stance.kind));
  h.i32(combat.stance.ticks_left);
  hash_verb(h, combat.stance.verb);
  hash_target(h, combat.stance.focus);
  h.i32(combat.stance_serial);
  h.i32(combat.stagger_ticks_left);
  h.i32(combat.stunner.stun_ticks_left);
  if (combat.shield.has_value()) {
    h.f32(combat.shield->energy);
    h.i32(combat.shield->ticks_to_reset);
  }
  if (combat.carrier) {
    h.i32(combat.carrier->stock);
    h.i32(combat.carrier->cooldown);
    for (const Pawn* child : combat.carrier->released) h.i32(child->id);
  }
  if (combat.digestion) {
    h.i32(combat.digestion->victim->id);
    h.i32(combat.digestion->ticks);
    h.i32(combat.digestion->duration);
    h.u8(combat.digestion->was_drafted);
  }
  if (combat.mounted_turret) {
    const MountedTurretState& turret = *combat.mounted_turret;
    h.i32(turret.gun->id);
    hash_target(h, turret.target);
    h.i32(turret.burst_warmup_ticks_left);
    h.i32(turret.burst_cooldown_ticks_left);
  }
  hash_verbs(h, combat.verbs);
  hash_verb(h, combat.cur_melee_verb);
  // Combat Extended's CompSuppressable.
  if (combat.ce.suppressable.has_value()) {
    const CompSuppressableState& suppressable = *combat.ce.suppressable;
    h.f32(suppressable.current_suppression);
    h.boolean(suppressable.is_suppressed);
    h.i32(suppressable.ticks_until_decay);
    h.i32(suppressable.ticks_hunkered);
    h.boolean(suppressable.is_crouch_walking);
    hash_cell(h, suppressable.suppressor_loc);
    h.f32(suppressable.loc_suppression_amount);
    h.i32(suppressable.last_help_request_at);
    // The mood CompSuppressable.CurrentMoodCached reads.
    if (pawn.ai.needs.mood.has_value()) h.f32(pawn.ai.needs.mood->cur_level);
  }
  // The abilities and the psychic entropy tracker of a pawn that has
  // abilities or neural heat; nothing for the others, whose psyfocus no rule
  // reads (go-juice offsets it).
  const PsychicEntropyState& entropy = health.psychic_entropy;
  if (!combat.abilities.abilities.empty() || entropy.current_entropy != 0.0f) {
    for (const AbilityState& ability : combat.abilities.abilities) {
      h.i32(ability.id);
      hash_def(h, ability.def);
      h.boolean(ability.in_cooldown);
      h.i32(ability.cooldown_end_tick);
      h.i32(ability.charges);
      if (ability.resurrection_charges) h.i32(ability.resurrection_charges);
      h.i32(ability.last_cast_tick);
      h.u8(static_cast<std::uint8_t>(ability.verb.state));
      hash_target(h, ability.verb.current_target);
      hash_target(h, ability.verb.current_destination);
    }
    h.f32(entropy.current_entropy);
    h.f32(entropy.current_psyfocus);
  }
  // The hemogen of a pawn with a resource gene.
  for (const GeneRecord& gene : pawn.genes) {
    if (!health::keeps_resource(*gene.def)) continue;
    h.f32(gene.resource_cur);
    h.f32(gene.resource_max);
  }

  if (pawn.flight.airborne() || pawn.flight.cooldown > 0) {
    h.u8(static_cast<std::uint8_t>(pawn.flight.phase));
    h.i32(pawn.flight.ticks);
    h.i32(pawn.flight.cooldown);
  }
  const PathFollowerState& pather = pawn.pather;
  h.boolean(pather.moving);
  hash_cell(h, pather.next_cell);
  h.f32(pather.next_cell_cost_left);
  h.f32(pather.next_cell_cost_total);

  const AiState& ai = pawn.ai;
  h.boolean(ai.cur_job.has_value());
  if (ai.cur_job.has_value()) {
    const Job& job = *ai.cur_job;
    hash_def(h, job.def);
    h.i32(job.load_id);
    hash_target(h, job.target_a);
    hash_target(h, job.target_b);
    h.i32(job.start_tick);
    h.i32(job.expiry_interval);
    h.i32(ai.driver.cur_toil_index);
    if (job.ability >= 0) h.i32(job.ability);
  }
  h.u64(ai.job_queue.size());
  h.u8(static_cast<std::uint8_t>(ai.intent.kind));
  // A controller's carry waiting for its Drop; nothing for a pawn without one.
  if (ai.carry_order.has_value()) {
    h.i32(ai.carry_order->takee);
    h.i32(ai.carry_order->goto_job);
    hash_cell(h, ai.carry_order->destination);
  }
  h.i32(ai.lord);
  h.boolean(pawn.drafted);
  if (combat.drafted_sidearm.weapon) {
    hash_def(h, combat.drafted_sidearm.weapon);
    hash_def(h, combat.drafted_sidearm.stuff);
  }
  h.i32(ai.mind.melee_threat != nullptr ? ai.mind.melee_threat->id : kNoThing);
  h.i32(ai.mind.last_attack_target_tick);
  h.i32(ai.mind.last_harm_tick);
  if (ai.mind.sentry_last_sensed_tick != -99999) h.i32(ai.mind.sentry_last_sensed_tick);
  if (ai.mind.sightstealer_last_detected != -99999) h.i32(ai.mind.sightstealer_last_detected);
  if (ai.mind.hypnotized_by) h.i32(ai.mind.hypnotized_by->id);
  if (combat.stunner.hypnosis_ticks_left > 0) h.i32(combat.stunner.hypnosis_ticks_left);
  if (pawn.def->def_name == "Revenant") {
    h.u8(static_cast<std::uint8_t>(ai.mind.revenant_state));
    h.i32(ai.mind.next_hypnosis);
    h.i32(ai.mind.hide_after_tick);
    h.i32(ai.mind.escape_started);
  }
  // Pawn_MindState.droppedWeapon, only while a downing left one.
  if (ai.mind.dropped_weapon != nullptr) h.i32(ai.mind.dropped_weapon->id);
  // Combat Extended's CompTacticalManager and its comps.
  if (ai.ce_tactics.has_value()) {
    const CeTacticsState& tactics = *ai.ce_tactics;
    h.i32(tactics.counter);
    h.i32(tactics.last_flared);
    h.i32(tactics.last_used_aoe_weapon);
    h.i32(tactics.last_optimized_weapon);
    h.i32(tactics.last_opportunistic_switch);
    h.f32(tactics.switch_night_vision);
    h.i32(tactics.switch_night_vision_age);
    h.i32(tactics.last_tend_job_at);
    h.i32(tactics.last_tend_job_checked_at);
    h.i32(tactics.last_smoke_tick);
    h.boolean(tactics.mask_equiped);
    h.i32(tactics.gas_mask_ticks);
    h.i32(tactics.last_bullet_impact);
    h.i32(tactics.last_primary_optimization);
    h.boolean(tactics.cast_targ.has_value());
    if (tactics.cast_targ.has_value()) hash_target(h, *tactics.cast_targ);
    h.boolean(tactics.dest_targ.has_value());
    if (tactics.dest_targ.has_value()) hash_target(h, *tactics.dest_targ);
    h.f32(tactics.fire_selection_night_vision);
    h.i32(tactics.fire_selection_night_vision_age);
  }
}

void hash_thing(Fnv1a64& h, const Thing& thing) {
  h.i32(thing.id);
  hash_def(h, thing.def);
  hash_def(h, thing.stuff);
  hash_cell(h, thing.position);
  h.u8(thing.rotation.value);
  h.i32(thing.stack_count);
  h.i32(thing.hit_points);
  h.i32(thing.faction);
  h.boolean(thing.spawned);
  h.boolean(thing.destroyed);
  h.i32(thing.tick_delta);
  h.i32(thing.combat_rng.tick);
  h.u32(thing.combat_rng.sequence);
  // CompForbiddable's flag, only once set: a fight that forbids nothing
  // keeps its digest.
  if (thing.forbidden) h.boolean(true);
  // CompBiocodable's coded pawn, only on biocoded gear.
  if (thing.biocoded_for != nullptr) h.i32(thing.biocoded_for->id);
  if (thing.lifespan_age.has_value()) h.i32(*thing.lifespan_age);
  if (thing.explosive.has_value()) {
    h.boolean(thing.explosive->wick_started);
    h.i32(thing.explosive->wick_ticks_left);
  }
  if (thing.interceptor.has_value()) {
    const ProjectileInterceptorState& shield = *thing.interceptor;
    h.i32(shield.last_intercept_ticks);
    h.i32(shield.started_charging_tick);
    h.boolean(shield.shut_down);
    h.i32(shield.stunner.stun_ticks_left);
    h.i32(shield.current_hit_points);
    h.i32(shield.activated_tick);
  }
  if (thing.destroy_after_delay_spawn_tick.has_value()) h.i32(*thing.destroy_after_delay_spawn_tick);
  if (thing.apparel_charges.has_value()) {
    h.i32(thing.apparel_charges->remaining_charges);
    h.i32(thing.apparel_charges->replenish_in_ticks);
  }
  if (thing.mech_power_cell.has_value()) {
    h.i32(thing.mech_power_cell->power_ticks_left);
    h.boolean(thing.mech_power_cell->depleted);
  }
  if (thing.hunter_drone.has_value()) {
    h.boolean(thing.hunter_drone->wick_started);
    h.i32(thing.hunter_drone->wick_ticks);
  }
  if (thing.release_gas.has_value()) {
    h.i32(thing.release_gas->remaining_gas);
    h.boolean(thing.release_gas->started);
  }
  if (thing.equippable_ability.has_value()) {
    const AbilityState& ability = *thing.equippable_ability;
    h.i32(ability.id);
    h.boolean(ability.in_cooldown);
    h.i32(ability.cooldown_end_tick);
    h.i32(ability.charges);
    h.i32(ability.last_cast_tick);
    h.u8(static_cast<std::uint8_t>(ability.verb.state));
    hash_target(h, ability.verb.current_target);
  }
  // Combat Extended: a ProjectileCE's flight, a weapon's CompFireModes and
  // BipodComp.
  if (thing.projectile_ce.has_value()) {
    const ProjectileCeState& projectile = *thing.projectile_ce;
    hash_vector(h, projectile.exact_position);
    h.i32(projectile.ticks_to_impact);
    h.i32(projectile.flight_ticks);
    h.boolean(projectile.landed);
    h.i32(projectile.ticks_to_detonation);
    h.i32(projectile.ticks_to_burst);
  }
  if (thing.filth.has_value()) h.i32(thing.filth->thickness);
  if (thing.smoke.has_value()) {
    h.i32(thing.smoke->destroy_tick);
    h.f32(thing.smoke->density);
  }
  if (thing.ammo_thing.has_value()) h.i32(thing.ammo_thing->num_to_cook_off);
  if (thing.fire_modes.has_value()) {
    h.u8(static_cast<std::uint8_t>(thing.fire_modes->current_fire_mode));
    h.u8(static_cast<std::uint8_t>(thing.fire_modes->current_aim_mode));
  }
  if (thing.bipod.has_value()) {
    const BipodState& bipod = *thing.bipod;
    h.boolean(bipod.should_set_up_int);
    h.boolean(bipod.is_set_up_rn);
    h.i32(bipod.starts);
    h.boolean(bipod.has_comp_fire_mode);
    h.boolean(bipod.verb_props_changed);
    h.f32(bipod.range);
    h.f32(bipod.recoil_amount);
    h.f32(bipod.warmup_time);
  }
  if (thing.pawn_flyer.has_value()) {
    const PawnFlyerState& flyer = *thing.pawn_flyer;
    h.i32(flyer.flying_thing != nullptr ? flyer.flying_thing->id : kNoThing);
    if (flyer.consume_target != nullptr) h.i32(flyer.consume_target->id);
    hash_cell(h, flyer.dest_cell);
    h.i32(flyer.ticks_flight_time);
    h.i32(flyer.ticks_flying);
    // Left only by a pass an exception cut short, for one tick; a fight
    // without one keeps its digest.
    if (flyer.stale_holder_passes != 0) h.i32(flyer.stale_holder_passes);
  }
  if (const Pawn* pawn = as_pawn(thing)) {
    hash_pawn(h, *pawn);
  } else if (thing.kind == ThingKind::Corpse) {
    const auto& corpse = static_cast<const Corpse&>(thing);
    h.i32(corpse.inner_pawn ? corpse.inner_pawn->id : 0);
    h.i32(corpse.refusal_due_tick);
    h.i32(corpse.spent_refusal_id);
  } else if (const Projectile* projectile = as_projectile(thing)) {
    const ProjectileState& state = projectile->projectile;
    hash_vector(h, state.origin);
    hash_vector(h, state.destination);
    h.i32(state.ticks_to_impact);
    h.i32(state.lifetime);
    h.boolean(state.landed);
    h.i32(state.ticks_to_detonation);
  } else if (const Fire* fire = as_fire(thing)) {
    h.f32(fire->fire.fire_size);
    h.i32(fire->fire.ticks_since_spawn);
    h.i32(fire->fire.ticks_since_spread);
    h.i32(fire->fire.parent != nullptr ? fire->fire.parent->id : kNoThing);
  } else if (const Explosion* explosion = as_explosion(thing)) {
    h.u64(explosion->explosion.cells_to_affect.size());
    if (explosion->explosion.ce.has_value()) {
      h.boolean(explosion->explosion.ce->to_be_merged);
      h.i32(explosion->explosion.dam_amount);
      h.f32(explosion->explosion.radius);
    }
  } else if (const Building* building = as_building(thing)) {
    if (building->power) {
      const BuildingPowerState& power = *building->power;
      h.boolean(building->power_on.value_or(false));
      h.i32(power.connection != nullptr ? power.connection->id : kNoThing);
      h.f32(power.stored_energy);
      h.f32(power.wind_watts);
      h.f32(power.wind_cached_watts);
      h.i32(power.wind_ticks);
      h.i32(power.battery_wick_ticks);
      h.boolean(power.switch_on);
      h.boolean(power.broken_down);
    }
    // An outfit stand's contents, only once it holds something: a fight with
    // empty stands keeps its digest.
    if (building->outfit_stand.has_value() && !building->outfit_stand->held.empty()) {
      for (const Thing* held : building->outfit_stand->held) h.i32(held->id);
    }
    if (building->door.has_value()) {
      h.boolean(building->door->open);
      h.i32(building->door->ticks_until_close);
    }
    if (building->turret.has_value()) {
      hash_target(h, building->turret->target);
      h.i32(building->turret->burst_warmup_ticks_left);
      h.i32(building->turret->burst_cooldown_ticks_left);
      hash_verbs(h, building->turret->verbs);
      if (building->turret->loaded_shell != nullptr) hash_def(h, building->turret->loaded_shell);
      if (building->turret->forced_target.is_valid()) hash_target(h, building->turret->forced_target);
      if (building->mannable.has_value() && building->mannable->last_man_pawn != kNoThing) {
        h.i32(building->mannable->last_man_tick);
        h.u64(building->mannable->last_man_pawn);
      }
    }
  }
}

}  // namespace

Simulation::Simulation(std::shared_ptr<const DataPack> pack, std::uint64_t seed, SimulationSettings settings)
    : settings_(validated(std::move(settings))),
      world_(required(std::move(pack)), seed),
      melee_verbs_(world_),
      stats_(world_),
      trees_(build_think_trees(world_.pack(), settings_.think_tree_inserts)),
      listener_(world_, ai_) {
  world_.difficulty = &difficulty_named(world_.pack(), settings_.difficulty);
  stats_.set_melee_verb_source(&melee_verbs_);
  world_.stats = &stats_;
  ai_.trees = &trees_;
  world_.listener = &listener_;
  world_.simulate_power_nets = settings_.simulate_power_nets;
  world_.simple_sidearms = settings_.simple_sidearms;
  world_.run_and_gun = settings_.run_and_gun;
}

void Simulation::spawn(Thing& thing, Cell cell, Rot4 rot) {
  if (thing.kind == ThingKind::Fire || thing.kind == ThingKind::Projectile || thing.kind == ThingKind::Explosion) {
    throw std::invalid_argument(describe(thing) +
                                " spawns through combat (try_start_fire_in, launch or do_explosion), not "
                                "Simulation::spawn");
  }
  rwsim::spawn(world_, thing, cell, rot);
}

void Simulation::despawn(Thing& thing, DestroyMode mode) { rwsim::despawn(world_, thing, mode); }

void Simulation::destroy(Thing& thing, DestroyMode mode) { rwsim::destroy(world_, thing, mode); }

void Simulation::start() {
  if (started_) throw std::logic_error("Simulation::start runs once");
  Map& map = world_.map();
  map.finalize_init();
  map.map_update();
  started_ = true;
}

void Simulation::run(int ticks) {
  if (ticks < 0) throw std::invalid_argument("Simulation::run needs a tick count of 0 or more");
  for (int i = 0; i < ticks; ++i) tick();
}

void Simulation::tick(const TickInputs* inputs) {
  if (!started_) throw std::logic_error("Simulation::tick before start: Map.FinalizeInit has not run");
  Map& map = world_.map();

  // ---- Map.MapPreTick ----
  // itemAvailability, listerHaulables, autoBuildRoofAreaSetter,
  // roofCollapseBufferResolver, windManager, mapTemperature and
  // temporaryThingDrawer act outside a fight; then the path finder.
  path_finder_tick(map);

  // TickManager.ticksGameInt++ (the shader's game seconds are drawing).
  world_.set_tick(world_.tick() + 1);

  // ---- tickListNormal, tickListRare, tickListLong ----
  // TickList.Tick runs each thing's DoTick in a try block and logs what it
  // catches (Log.Error in dev mode, else Log.ErrorOnce). Of the exceptions
  // the game raises there itself, a fight reaches an index outside a map grid
  // (GridIndexOutOfRange: the burner's streams past the map edge) and, under
  // Combat Extended, the NullReferenceExceptions of a help request from a
  // pawn in a jump's flyer, of a projectile without a damage def stopped by a
  // shield with hit points, of an explosion off the map and of the reads of a
  // cleared job (Job.Clear) that no catch inside the thing's tick takes
  // (GameNullReference); each ends
  // what is left of that thing's DoTick for the tick (the rest of its Tick,
  // its TickInterval and its held things), and the next thing ticks.
  world_.tick_manager().tick(world_.tick(), [this, inputs](Thing& thing) {
    try {
      do_tick(thing);
    } catch (const GridIndexOutOfRange&) {
    } catch (const GameNullReference&) {
    }
    if (inputs != nullptr && inputs->after_pawn) {
      if (Pawn* pawn = as_pawn(thing)) inputs->after_pawn(*pawn);
    }
  });

  // DateNotifier.DateNotifierTick and Scenario.TickScenario: not modelled.
  // World.WorldTick: WorldPawns.WorldPawnsTick (off-map pawns), then
  // FactionManager.FactionManagerTick, then the world objects, debug drawer,
  // world path grid, world components and IdeoManager (outside a fight).
  faction_manager_tick(world_);
  // StoryWatcher, GameEnder, Storyteller, TaleManager, QuestManager and
  // World.WorldPostTick's GameConditionManager: not modelled (MapConditions
  // holds the conditions' values, none in effect).

  // ---- Map.MapPostTick ----
  // The power manager ticks after wildAnimalSpawner and wildPlantSpawner.
  map.power_grid().tick();
  // steadyEnvironmentEffects and tempTerrain act outside a fight or
  // are not modelled; then GasGrid.Tick; pollutionGrid and deferredSpawner
  // (not modelled); then LordManager.LordManagerTick, after every thing ticked.
  map.gas_grid().tick();
  lord_tick(world_, ai_);
  if (VacuumGrid* vacuum = map.vacuum()) {
    try {
      vacuum->tick();
    } catch (const GridIndexOutOfRange&) {
    } catch (const GameNullReference&) {
    }
  }
  // The map components that act in a fight: Combat Extended's WeatherTracker,
  // which a map has under that ruleset, and its BlackSmokeTracker.
  if (map.weather_tracker() != nullptr) weather_tracker_tick(world_);
  if (world_.ruleset() == Ruleset::CombatExtended) combat::ce::black_smoke_tracker_tick(world_);
  // passingShipManager, debugDrawer, lordsStarter (voluntarily joinable
  // lords), gameConditionManager, weatherManager, resourceCounter,
  // weatherDecider, fireWatcher (read only by the weather), waterBodyTracker,
  // flecks, effecterMaintainer, the other map components and the tile
  // mutators: not modelled.

  if (inputs != nullptr && inputs->map_components) inputs->map_components();

  // History, the game components, LetterStack, Autosaver, FilthMonitor and
  // TransportShipManager close DoSingleTick outside a fight.

  // The frame the game renders after its ticks: Game.UpdatePlay's
  // Map.MapUpdate (docs/ARCHITECTURE.md, Map update), then the coroutines
  // waiting for the frame's end (WaitForEndOfFrame): Combat Extended's
  // CompFragments.FragRoutine throws its next fragments.
  map.map_update();
  // The player's input in that frame (UIRoot's OnGUI, before the frame's
  // end): a controller's carry presses Drop once its carrier has arrived
  // (ai's carry_orders_tick; nothing waits in a fight without one).
  if (!ai_.carry_orders.empty()) carry_orders_tick(world_, ai_);
  if (world_.ruleset() == Ruleset::CombatExtended) combat::ce::fragment_routines_frame_end(world_);
}

int Simulation::tick_interval_rate(const Thing& thing) const {
  // Thing.UpdateRateTicks: the camera's rate, with Pawn's (an animal always
  // 15), Projectile's (1 in view) and Fire's (always 15) overrides.
  const int camera = settings_.update_rate_ticks;
  int rate = camera;
  if (const Pawn* pawn = as_pawn(thing)) {
    if (pawn->recorded_update_rate) rate = *pawn->recorded_update_rate;
    else if (race_props(*pawn).animal()) rate = kOutOfViewUpdateRate;
  } else if (thing.kind == ThingKind::Projectile) {
    rate = thing.spawned && camera < kOutOfViewUpdateRate ? 1 : kOutOfViewUpdateRate;
  } else if (thing.kind == ThingKind::Fire) {
    rate = combat::kFireUpdateRateTicks;
  } else if (thing.smoke.has_value()) {
    // Combat Extended's Smoke.UpdateRateTicks.
    rate = combat::ce::kSmokeUpdateRateTicks;
  } else if (thing.pawn_flyer.has_value()) {
    // PawnFlyer.UpdateRateTicks: every tick.
    rate = 1;
  }
  const int min_rate = thing.kind == ThingKind::Building ? kBuildingMinTickIntervalRate : kMinTickIntervalRate;
  return std::min(std::max(rate, min_rate), kMaxTickIntervalRate);
}

void Simulation::do_tick(Thing& thing) {
  if (thing.destroyed) return;
  switch (thing.def->ticker_type) {
    case TickerType::Normal: {
      thing_tick(thing);
      if (thing.destroyed) return;
      ++thing.tick_delta;
      const int rate = tick_interval_rate(thing);
      // GenTicks.IsTickInterval(UpdateRateTickOffset, rate), the offset being
      // Thing.HashOffset.
      if (thing.tick_delta >= rate || gen::is_hash_interval_tick(world_.tick(), thing.id, rate)) {
        thing_tick_interval(thing, thing.tick_delta);
        thing.tick_delta = 0;
      }
      break;
    }
    case TickerType::Rare: {
      // Thing.TickRare, for a holder or a held thing only on its 250 hash
      // interval: ThingWithComps' comps run CompTickRare, of which
      // CompLifespan's ages the thing (Wallraise's rocks); rot, plant growth
      // and the dormancy wake checks are not modelled (world defers them).
      const bool held = thing.holder != nullptr && !thing.spawned;
      const bool rare_tick = (!implements(thing, ThingInterface::kThingHolder) && !held) ||
                             gen::is_hash_interval_tick(world_.tick(), thing.id, 250);
      if (rare_tick && thing.kind == ThingKind::Corpse) {
        combat::corpse_tick_rare(world_, static_cast<Corpse&>(thing));
        break;
      }
      if (rare_tick && thing.lifespan_age.has_value()) lifespan_comp_tick_rare(world_, thing);
      if (thing.spawned && thing.map->vacuum() != nullptr) {
        if (const auto* building = as_building(thing)) thing.map->vacuum()->push_oxygen(*building);
      }
      break;
    }
    case TickerType::Long:
      // Thing.TickLong reaches no modelled comp (CompTickLong of rot and
      // plants).
      break;
    case TickerType::Never:
      break;
  }
  if (thing.destroyed) return;
  // The holder's contents: a pawn's held things, and a PawnFlyer's pawn
  // while the flight is not over (IThingHolderTickable.ShouldTickContents).
  if (Pawn* pawn = as_pawn(thing)) {
    tick_held_things(*pawn);
  } else if (thing.pawn_flyer.has_value() && combat::should_tick_contents(thing)) {
    // Thing.tmpHolders gets the flyer and the pawn it holds, whose
    // GetDirectlyHeldThings is null: the flyer's entry ticks the pawn. An
    // exception out of the pawn's tick skips the list's Clear, and the next
    // pass runs over the entries left too, the pawn ticking once more for
    // each pass cut short.
    PawnFlyerState& flyer = *thing.pawn_flyer;
    const int passes = ++flyer.stale_holder_passes;
    for (int i = 0; i < passes && !thing.destroyed; ++i) {
      if (Pawn* flying = combat::flying_pawn(thing)) do_tick(*flying);
    }
    flyer.stale_holder_passes = 0;
  }
}

void Simulation::thing_tick(Thing& thing) {
  if (world_.simulate_power_nets) {
    if (Building* building = as_building(thing); building != nullptr && building->power) {
      tick_power_building(*building);
      if (building->destroyed) return;
    }
  }
  if (Pawn* pawn = as_pawn(thing)) {
    pawn_tick(*pawn);
  } else if (Building* building = as_building(thing); building != nullptr && building->door.has_value()) {
    // Building_Door.Tick: no comp of a vanilla door ticks (base.Tick).
    door_tick(world_, *building);
  } else if (Pawn* wearer = shield_wearer(thing)) {
    // A worn shield belt's ThingWithComps.Tick: CompShield.CompTick.
    combat::gear_tick(world_, *wearer);
  } else {
    // Explosion.Tick, Building_TurretGun.Tick, the comps of another
    // ThingWithComps (a held weapon's verbs, a wick), nothing for a fire's or
    // a projectile's sounds.
    combat::tick_thing(world_, thing);
  }
}

void Simulation::thing_tick_interval(Thing& thing, int delta) {
  if (Pawn* pawn = as_pawn(thing)) {
    pawn_tick_interval(*pawn, delta);
  } else {
    // Projectile.TickInterval and Fire.TickInterval; the CompTickInterval of
    // a building's or an item's comps reaches nothing modelled.
    combat::tick_thing_interval(world_, thing, delta);
  }
}

void Simulation::pawn_tick(Pawn& pawn) {
  // Pawn.Tick. base.Tick: ThingWithComps.Tick, the comps' CompTick
  // (CompAttachBase moves the attached fires, CompExplosive burns a wick).
  combat::comps_tick(world_, pawn);
  if (pawn.destroyed) return;
  if (pawn.def->comp_properties<CompProperties_Shield>() != nullptr) combat::gear_tick(world_, pawn);
  // On IsHashIntervalTick(250), Pawn.TickRare: ThingWithComps.TickRare runs
  // the comps' CompTickRare, of which only Combat Extended's
  // CompTacticalManager is modelled (ai's tactical AI);
  // Pawn_ApparelTracker.ApparelTrackerTickRare (daily wear), the training
  // tracker and GenTemperature.PushHeat lie outside a fight.
  if (pawn.ai.ce_tactics.has_value() && gen::is_hash_interval_tick(world_.tick(), pawn.id, 250)) {
    ce_tactical_manager_tick_rare(world_, ai_, pawn);
  }
  // Pawn.Suspended is false: a pawn on the tick list is spawned or has left
  // the map, and only a container holder suspends its contents.
  if (pawn.spawned) entity_tick(world_, pawn);
  if (pawn.spawned) pather_tick(world_, pawn);
  if (pawn.spawned) pawn.flight.tick(world_, pawn);
  // verbTracker.VerbsTick, Pawn_RopingTracker and Pawn_FlightTracker (not
  // modelled), natives.NativeVerbsTick and stances.StanceTrackerTick, each
  // while spawned.
  combat::pawn_tick(world_, pawn);
  // jobs.JobTrackerTick unless IsWorldPawn: Pawn.Kill nulls the job tracker
  // (PawnComponentsUtility.RemoveComponentsOnKilled) and a pawn that left the
  // map is a world pawn, so it runs while the pawn is spawned or in flight.
  if (jobs_run(pawn)) jobs_tick(world_, ai_, pawn);
  health::health_tick(world_, pawn);
  combat::equipment_tick(world_, pawn);
  combat::abilities_tick(world_, pawn);
  // Pawn_InventoryTracker.InventoryTrackerTick (the unload flag),
  // Pawn_GeneTracker.GeneTrackerTick, Pawn_MutantTracker and
  // BloodRainUtility (Anomaly): not modelled. The sustainers and
  // Pawn_DrawTracker's effecters are sound and drawing.
}

void Simulation::pawn_tick_interval(Pawn& pawn, int delta) {
  // Pawn.TickInterval. base.TickInterval: the comps' CompTickInterval (only
  // Combat Extended's natural armor regrowth is modelled).
  combat::comps_tick_interval(world_, pawn, delta);
  // jobs.JobTrackerTickInterval unless IsWorldPawn, as in Tick.
  if (jobs_run(pawn)) jobs_tick_interval(world_, ai_, pawn, delta);
  health::health_tick_interval(world_, pawn, delta);
  if (!pawn.dead()) {
    mind_state_tick_interval(world_, ai_, pawn, delta);
    // Pawn_CarryTracker.CarryHandsTickInterval (a carried baby's ideoligion),
    // Pawn_InfectionVectorTracker (Anomaly) and the naming prompt: not
    // modelled.
  }
  // PawnUtility.GainComfortFromThingIfPossible (a pawn in a container): out
  // of scope. Pawn_NeedsTracker.NeedsTrackerTickInterval unless dead (the
  // mood need, ai's).
  if (!pawn.dead()) needs_tracker_tick_interval(world_, pawn, delta);
  // Pawn_ApparelTracker.ApparelTrackerTickInterval (a tale, locked apparel),
  // Pawn_InteractionsTracker, Pawn_CallTracker and Pawn_SkillTracker: not
  // modelled.
  // drafter.DraftControllerTickInterval: Pawn.DeSpawn drops the draft
  // controller (PawnComponentsUtility.RemoveComponentsOnDespawned), so it
  // runs while the pawn is spawned.
  if (pawn.spawned) draft_controller_tick_interval(world_, ai_, pawn, delta);
  // Pawn_RelationsTracker (not modelled), then
  // Pawn_PsychicEntropyTracker.PsychicEntropyTrackerTickInterval for a pawn
  // with the tracker (Royalty is active).
  if (health::has_psychic_entropy_tracker(pawn)) health::psychic_entropy_tick_interval(world_, pawn, delta);
  // The guest and ideoligion trackers: out of scope. Then
  // Pawn_GeneTracker.GeneTrackerTickInterval: the hemogen genes drain
  // (health's; the genes' mental breaks are deferred with the MentalBreaker).
  health::gene_tracker_tick_interval(world_, pawn, delta);
  // The royalty, style, style observer, surroundings and learning trackers
  // and the pollution exposure: out of scope or not modelled. Then
  // GasUtility.PawnGasEffectsTickInterval
  // (health's, which throws where the deferred tox and rot stink effects
  // would act).
  health::pawn_gas_effects_tick_interval(world_, pawn, delta);
  // Under Combat Extended its postfix: the black smoke a pawn breathes.
  if (world_.ruleset() == Ruleset::CombatExtended) combat::ce::pawn_smoke_effects_tick_interval(world_, pawn, delta);
  if (pawn.map != nullptr && pawn.map->vacuum() != nullptr) {
    if (auto burn = health::pawn_vacuum_effects_tick_interval(world_, pawn, delta)) {
      combat::take_damage(world_, pawn, *burn);
    }
  }
  // ToxicUtility.PawnToxicTickInterval (toxic fallout and pollution),
  // the mutant and creepjoiner trackers,
  // Pawn_AgeTracker.AgeTickInterval (aging), Pawn_RecordsTracker and
  // Pawn_GuiltTracker: out of scope or not modelled.
}

void Simulation::tick_held_things(Pawn& pawn) {
  // Thing.DoTick's holder pass: the pawn's own ThingOwner (none), then
  // Pawn.GetChildHolders' inventory, carry tracker, equipment and apparel.
  // ThingOwner.DoTick ticks each thing from the last to the first; the pass
  // stops once the pawn is destroyed.
  const auto tick_owner = [this, &pawn](std::vector<Thing*>& things) {
    for (std::size_t i = things.size(); i-- > 0;) {
      if (i < things.size()) do_tick(*things[i]);
    }
    return !pawn.destroyed;
  };
  if (pawn.combat.digestion) do_tick(*pawn.combat.digestion->victim);
  if (pawn.destroyed || !tick_owner(pawn.inventory)) return;
  if (pawn.carried != nullptr) do_tick(*pawn.carried);
  if (pawn.destroyed) return;
  if (!tick_owner(pawn.equipment)) return;
  tick_owner(pawn.apparel);
}

std::uint64_t Simulation::state_hash() const {
  Fnv1a64 h;
  h.i32(world_.tick());
  if (const auto* vacuum = world_.map().vacuum()) {
    vacuum->hash_into(h);
    for (const Pawn* pawn : world_.map().map_pawns().all_pawns_spawned()) h.i32(pawn->health.last_vacuum_burn_tick);
  }
  for (const auto& thing : world_.things()) hash_thing(h, *thing);
  for (const Faction& faction : world_.factions()) h.i32(faction.id);
  for (const auto& lord : ai_.lords) {
    h.i32(lord->load_id);
    h.str(lord->cur_lord_toil() != nullptr ? lord->cur_lord_toil()->class_name() : std::string_view());
    h.i32(lord->ticks_in_toil);
    h.u64(lord->owned_pawns.size());
    h.i32(lord->num_pawns_lost_violently);
  }
  h.i32(ai_.next_job_id);
  h.i32(ai_.next_lord_id);
  h.f32(world_.damage_taken_ever());
  h.i32(world_.fire_count_cache.fire_count);
  h.i32(world_.fire_count_cache.last_update_tick);
  // The gas grid once the fight has had gas; before that its state is the
  // seed's alone, and a fight without gas keeps its digest.
  const GasGrid& gas = world_.map().gas_grid();
  if (gas.gas_added_this_fight()) {
    h.boolean(gas.calculate_gas_effects());
    h.i32(gas.cycle_index_diffusion());
    h.i32(gas.cycle_index_dissipation());
    for (const Cell direction : gas.cardinal_directions()) hash_cell(h, direction);
    const std::vector<std::uint32_t>& densities = gas.packed_densities();
    for (std::size_t i = 0; i < densities.size(); ++i) {
      if (densities[i] == 0u) continue;
      h.u64(i);
      h.u32(densities[i]);
    }
  }
  // Combat Extended: the map's WeatherTracker and the fragment coroutines
  // waiting for a frame's end.
  if (const CeWeatherTracker* weather = world_.map().weather_tracker()) {
    h.f32(weather->humidity);
    h.f32(weather->wind_direction);
    h.f32(weather->wind_direction_target);
  }
  for (const FragmentRoutine& routine : world_.ce_combat.fragment_routines) {
    h.i32(routine.source);
    hash_def(h, routine.fragment);
    h.i32(routine.left);
  }
  return h.value();
}

}  // namespace rwsim::game
