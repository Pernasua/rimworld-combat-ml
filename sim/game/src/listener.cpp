#include "rwsim/game/listener.hpp"

#include <functional>

#include "rwsim/ai/abilities.hpp"
#include "rwsim/ai/ai.hpp"
#include "rwsim/ai/anomaly.hpp"
#include "rwsim/ai/ce_reload.hpp"
#include "rwsim/ai/ce_tactics.hpp"
#include "rwsim/ai/cell_finders.hpp"
#include "rwsim/ai/clamor.hpp"
#include "rwsim/ai/gear.hpp"
#include "rwsim/ai/job_tracker.hpp"
#include "rwsim/ai/lord.hpp"
#include "rwsim/ai/lord_jobs.hpp"
#include "rwsim/ai/needs.hpp"
#include "rwsim/ai/nest.hpp"
#include "rwsim/ai/orders.hpp"
#include "rwsim/ai/packs.hpp"
#include "rwsim/ai/pawn_util.hpp"
#include "rwsim/ai/suppression.hpp"
#include "rwsim/combat/ability.hpp"
#include "rwsim/combat/apparel_verbs.hpp"
#include "rwsim/combat/ce_ammo.hpp"
#include "rwsim/combat/ce_bipod.hpp"
#include "rwsim/combat/ce_fire.hpp"
#include "rwsim/combat/ce_suppression.hpp"
#include "rwsim/combat/combat.hpp"
#include "rwsim/combat/devourer.hpp"
#include "rwsim/combat/disruptor_flare.hpp"
#include "rwsim/combat/equipment.hpp"
#include "rwsim/combat/explosion.hpp"
#include "rwsim/combat/resurrection.hpp"
#include "rwsim/core/ticks.hpp"
#include "rwsim/data/damage_defs.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/job_defs.hpp"
#include "rwsim/data/pawn_kind_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/world/attack_targets_cache.hpp"
#include "rwsim/world/gen_place.hpp"
#include "rwsim/world/hostility.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/path_follower.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/thing_lifecycle.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim::game {

namespace {

// GenClamor's radii at the call sites: Pawn_PathFollower.TryEnterNextPathCell,
// Pawn_HealthTracker.PreApplyDamage and Projectile.Impact.
constexpr float kMovementClamorRadius = 7.0f;
constexpr float kHarmClamorRadius = 18.0f;
constexpr float kImpactClamorRadius = 12.0f;

// Pawn.DropAndForbidEverything for a pawn on the map, after the carried
// thing's drop (each caller drops it: MakeDowned through the carry tracker,
// Pawn.Kill at the corpse's cell). A kind with destroyGearOnDrop has lost its
// equipment and apparel first (Pawn_EquipmentTracker.DestroyAllEquipment,
// Pawn_ApparelTracker.DestroyAll). The equipment drops, forbidden, from the
// last (DropAllEquipment), then the inventory (DropAllNearPawn, each piece
// forbidden: a sim map has no home area), both near position: no pawn is in
// a bed to keep them (keepInventoryAndEquipmentIfInBed). Returns the primary
// DropAllEquipment dropped. The game's InContainerEnclosed branch, which
// moves the gear into a holder that encloses the pawn, is not reached: a pawn
// in a jump's flyer takes no damage, and a carried pawn is downed already.
Thing* drop_gear(World& world, Pawn& pawn, Cell position, const std::function<bool(Cell)>& near_place_validator) {
  Thing* dropped = combat::drop_all_equipment(world, pawn, position, true, near_place_validator);
  if (!pawn.inventory.empty()) combat::drop_all_near_pawn(world, pawn, position, true, false, near_place_validator);
  return dropped;
}

// DropAndForbidEverything's first step for a kind with destroyGearOnDrop.
void destroy_gear_on_drop(World& world, Pawn& pawn) {
  if (!kind_def_of(pawn).destroy_gear_on_drop) return;
  clear_and_destroy_contents(world, pawn.equipment);
  clear_and_destroy_contents(world, pawn.apparel);
}

}  // namespace

GameListener::GameListener(World& world, AiContext& ai)
    : ai_(ai),
      movement_(world.pack().get<ClamorDef>("Movement")),
      harm_(world.pack().get<ClamorDef>("Harm")),
      impact_(world.pack().get<ClamorDef>("Impact")) {}

// ---- Damage -------------------------------------------------------------------

void GameListener::lord_pawn_damaged(World& world, Pawn& pawn, const DamageInfo& dinfo) {
  // Pawn_MindState.Active = true first: nothing in the sim sets it false
  // (sleeping and dormant pawns are not modelled), so it is already true.
  ai_on_pawn_damaged(world, ai_, pawn, dinfo);
  if (tap_ != nullptr) tap_->lord_pawn_damaged(world, pawn, dinfo);
}

bool GameListener::apparel_pre_absorb_damage(World& world, Pawn& pawn, DamageInfo& dinfo) {
  const bool absorbed = combat::pre_absorb_damage(world, pawn, dinfo);
  if (tap_ != nullptr) tap_->apparel_pre_absorb_damage(world, pawn, dinfo);
  return absorbed;
}

void GameListener::stun_damage_applied(World& world, Pawn& pawn, const DamageInfo& dinfo) {
  // Pawn_StanceTracker.Notify_DamageTaken is empty; StunHandler.Notify_DamageApplied.
  combat::stun_damage_applied(world, pawn, dinfo);
  if (tap_ != nullptr) tap_->stun_damage_applied(world, pawn, dinfo);
}

void GameListener::jobs_damage_taken(World& world, Pawn& pawn, const DamageInfo& dinfo) {
  ai_on_jobs_damage_taken(world, ai_, pawn, dinfo);
  if (tap_ != nullptr) tap_->jobs_damage_taken(world, pawn, dinfo);
}

// No game listener at DamageWatcher.Notify_DamageTaken's site: forward only.
void GameListener::damage_applied(World& world, Thing& victim, const DamageInfo& dinfo, float total_damage_dealt) {
  if (tap_ != nullptr) tap_->damage_applied(world, victim, dinfo, total_damage_dealt);
}

void GameListener::mind_damage_taken(World& world, Pawn& pawn, const DamageInfo& dinfo) {
  ai_on_mind_damage_taken(world, ai_, pawn, dinfo);
  if (tap_ != nullptr) tap_->mind_damage_taken(world, pawn, dinfo);
}

void GameListener::harm_clamor(World& world, Pawn& pawn) {
  do_clamor(world, pawn, kHarmClamorRadius, harm_);
  if (tap_ != nullptr) tap_->harm_clamor(world, pawn);
}

// ---- Health state ---------------------------------------------------------------

void GameListener::pawn_downed(World& world, Pawn& pawn, const DamageInfo* dinfo) {
  if (pawn.combat.digestion) combat::finish_digestion(world, pawn, true);
  // Pawn_HealthTracker.MakeDowned: the mental state recovery and the mind's
  // droppedWeapon and crawl break; then, for a spawned pawn,
  // Pawn.DropAndForbidEverything(keepInventoryAndEquipmentIfInBed: true,
  // rememberPrimary: true) at PositionHeld (the pawn is downed already, so
  // its own cell is Bad for every drop) and the aim's end
  // (CancelBusyStanceSoft); then the rest of the ai steps.
  ai_on_pawn_downed_before_drop(world, ai_, pawn);
  if (pawn.spawned) {
    destroy_gear_on_drop(world, pawn);
    if (pawn.carried != nullptr) try_drop_carried_thing(world, pawn, pawn.position_held());
    remember_dropped_weapon(pawn, drop_gear(world, pawn, pawn.position_held(), {}));
    combat::cancel_busy_stance(world, pawn, combat::BusyCancelMode::Soft);
  }
  ai_on_pawn_downed(world, ai_, pawn, dinfo);
  // Pawn_FlightTracker.ForceLand: flight is not modelled.
  if (tap_ != nullptr) tap_->pawn_downed(world, pawn, dinfo);
}

void GameListener::pawn_undowned(World& world, Pawn& pawn) {
  stop_path(world, pawn);
  ai_on_pawn_undowned(world, ai_, pawn);
  if (tap_ != nullptr) tap_->pawn_undowned(world, pawn);
}

void GameListener::lord_pawn_undowned(World& world, Pawn& pawn) {
  // Pawn_GuestTracker.Notify_PawnUndowned concerns prisoners and guests.
  ai_on_lord_pawn_undowned(world, ai_, pawn);
  if (tap_ != nullptr) tap_->lord_pawn_undowned(world, pawn);
}

void GameListener::crawl_lost(World& world, Pawn& pawn) {
  stop_path(world, pawn);
  stop_all(world, ai_, pawn);
  lord_notify_pawn_downed(world, ai_, pawn);
  if (tap_ != nullptr) tap_->crawl_lost(world, pawn);
}

void GameListener::manipulation_lost(World& world, Pawn& pawn) {
  if (pawn.carried != nullptr && pawn.ai.cur_job.has_value()) {
    end_current_job(world, ai_, pawn, JobCondition::InterruptForced);
  }
  // The primary equipment goes: destroyed for a kind with destroyGearOnDrop
  // (Pawn_EquipmentTracker.DestroyEquipment); dropped forbidden at
  // PositionHeld by a pawn on the map (TryDropEquipment); else destroyed. The
  // InContainerEnclosed and caravan branches are not reached: a pawn held in
  // a jump's flyer takes no damage, and caravans are outside a fight.
  if (Thing* weapon = primary(pawn)) {
    if (kind_def_of(pawn).destroy_gear_on_drop) {
      destroy(world, *weapon);
    } else if (pawn.spawned_or_any_parent_spawned()) {
      combat::try_drop_equipment(world, pawn, *weapon, pawn.position_held());
    } else {
      destroy(world, *weapon);
    }
  }
  if (tap_ != nullptr) tap_->manipulation_lost(world, pawn);
}

void GameListener::crawling_pawn_interval(World& world, Pawn& pawn) {
  // ReservationManager.IsReservedAndRespected: the physical reservations are
  // not modelled (ai, Approximations), so no pawn holds one on a crawler.
  if (tap_ != nullptr) tap_->crawling_pawn_interval(world, pawn);
}

void GameListener::lost_body_part(World& world, Pawn& pawn) {
  // RimWorld.Pawn_ApparelTracker.Notify_LostBodyPart: remove worn apparel
  // whose body part groups are all missing.
  const std::vector<Thing*> worn = pawn.apparel;
  for (Thing* apparel : worn) {
    if (std::ranges::find(pawn.apparel, apparel) == pawn.apparel.end()) continue;
    if (!combat::has_parts_to_wear(pawn, *apparel->def)) {
      combat::remove_apparel(world, pawn, *apparel);
    }
  }
  if (tap_ != nullptr) tap_->lost_body_part(world, pawn);
}

void GameListener::situational_thoughts_dirty(World& world, Pawn& pawn) {
  notify_situational_thoughts_dirty(pawn);
  if (tap_ != nullptr) tap_->situational_thoughts_dirty(world, pawn);
}

void GameListener::vomit(World& world, Pawn& pawn) {
  ai_on_vomit(world, ai_, pawn);
  if (tap_ != nullptr) tap_->vomit(world, pawn);
}

void GameListener::hediff_mental_state(World& world, Pawn& pawn, const MentalStateDef& state) {
  try_start_mental_state(world, ai_, pawn, state);
  if (tap_ != nullptr) tap_->hediff_mental_state(world, pawn, state);
}

void GameListener::hediff_mental_break(World& world, Pawn& pawn, const HediffStage& stage) {
  // Hediff.TryDoRandomMentalBreak picks a MentalBreakDef through the
  // MentalBreaker's workers, which ai defers.
  if (tap_ != nullptr) tap_->hediff_mental_break(world, pawn, stage);
}

// ---- Death ----------------------------------------------------------------------

void GameListener::pawn_killed_pawn(World& world, Pawn& killer, Pawn& victim, const DamageInfo& dinfo) {
  // Pawn.DoKillSideEffects: records, Pawn_EquipmentTracker.Notify_KilledPawn
  // (weapon kill counts and bladelink thoughts) and Need_KillThirst lie
  // outside a fight.
  if (tap_ != nullptr) tap_->pawn_killed_pawn(world, killer, victim, dinfo);
}

void GameListener::dissolve_gear(World& world, Pawn& pawn) {
  clear_and_destroy_contents(world, pawn.equipment);
  clear_and_destroy_contents(world, pawn.apparel);
  if (tap_ != nullptr) tap_->dissolve_gear(world, pawn);
}

void GameListener::prometheum_burn(World& world, Pawn& pawn, float severity) {
  combat::ce::prometheum_burn(world, pawn, severity);
  if (tap_ != nullptr) tap_->prometheum_burn(world, pawn, severity);
}

void GameListener::pawn_pre_death(World& world, Pawn& pawn, const DamageInfo* dinfo) {
  // Pawn_ApparelTracker.Notify_PawnKilled's damage to the worn apparel of a
  // pawn killed by violence is deferred (nothing in a fight reads a dead
  // pawn's apparel); the relations and connections trackers lie outside a
  // fight.
  combat::clear_cur_melee_verb(world, pawn);
  for (Thing* apparel : pawn.apparel) {
    if (apparel->release_gas.has_value()) combat::release_gas_notify_wearer_died(*apparel);
  }
  // Pawn.DropBeforeDying: a pawn in a carrier's hands drops at the carrier's
  // cell, Near (its ThingOwner.TryDrop), and dies on the map; then the death's
  // thoughts (PawnDiedOrDownedThoughtsUtility.TryGiveThoughts; the lost and
  // rescued relatives' thoughts it removes first are relations', out of
  // scope).
  if (Pawn* carrier = pawn.holder != nullptr ? as_pawn(*pawn.holder) : nullptr; carrier != nullptr &&
                                                                                carrier->carried == &pawn) {
    try_drop_carried_thing(world, *carrier, carrier->position);
  }
  try_give_died_thoughts(world, pawn, dinfo);
  if (tap_ != nullptr) tap_->pawn_pre_death(world, pawn, dinfo);
}

void GameListener::pawn_died(World& world, Pawn& pawn, const DamageInfo* dinfo) {
  release_revenant_victims(world, pawn);
  if (pawn.combat.digestion) combat::finish_digestion(world, pawn, true);
  ai_on_pawn_died(world, ai_, pawn, dinfo);
  // Thing.DeSpawnOrDeselect.
  const bool was_spawned = pawn.spawned;
  const Pawn* digesting_holder = pawn.holder != nullptr ? as_pawn(*pawn.holder) : nullptr;
  const bool in_devourer = digesting_holder != nullptr && digesting_holder->combat.digestion.has_value() &&
                           digesting_holder->combat.digestion->victim == &pawn;
  const Cell cell = in_devourer ? digesting_holder->position_held() : pawn.position_held();
  const bool drop_remains = was_spawned || (in_devourer && cell.in_bounds(world.map().size()));
  if (pawn.spawned) despawn(world, pawn, DestroyMode::Vanish);
  // The despawn's StopAll drops a carried thing unless the job kept it
  // (JobDef.carryThingAfterJob: a carried pawn through Goto and the waits).
  // Pawn.MakeCorpse reserves the death cell while gear is dropped. Its
  // placement on the pawn's cell (GenPlace.TryPlaceThing Direct, which always
  // spawns a corpse: its stack limit is 1) acts on the cell's items: an item
  // that fills the cell moves aside (GenSpawn.Spawn), and the corpse, an
  // item, then fills the cell's one item slot. So for a pawn spawned at the
  // kill DropAndForbidEverything drops the carried thing, the equipment and
  // the inventory (all forbidden but the carried thing) near the corpse's
  // cell, an item never on it (a carried pawn may land there).
  // GenLeaving.DoLeavingsFor is world's (Deferred). Then Thing.Kill.
  if (drop_remains) {
    // A race without a corpse (RaceProperties.hasCorpse) leaves the cell as it is.
    const bool corpse = race_props(pawn).has_corpse;
    if (was_spawned && corpse) move_item_aside_for(world, cell, CellRect::single_cell(cell));
    std::function<bool(Cell)> off_corpse;
    if (was_spawned && corpse) off_corpse = [cell](Cell c) { return c != cell; };
    destroy_gear_on_drop(world, pawn);
    if (const Thing* carried = pawn.carried) {
      const bool item = carried->def->category == ThingCategory::Item;
      try_drop_carried_thing(world, pawn, cell, item ? off_corpse : std::function<bool(Cell)>{});
    }
    drop_gear(world, pawn, cell, off_corpse);
  }
  if (!pawn.destroyed) destroy(world, pawn, DestroyMode::KillFinalize);
  if (drop_remains) combat::leave_revivable_corpse(world, pawn, cell, !was_spawned);
  // PawnComponentsUtility.RemoveComponentsOnKilled drops the trackers; the
  // Simulation skips a dead pawn's jobs, stances and mind as their null
  // checks do.
  if (tap_ != nullptr) tap_->pawn_died(world, pawn, dinfo);
}

// ResurrectionUtility.TryResurrect assigns a returning hostile pawn to
// a fresh assault lord if its original lord no longer owns it.
void GameListener::pawn_resurrected(World& world, Pawn& pawn) {
  const auto* side = world.find_faction(pawn.faction);
  const auto* colony = world.player_faction();
  const bool has_hostile_faction =
      side != nullptr && std::ranges::any_of(world.factions(), [&](const Faction& other) {
        return hostile_to(side, &other);
      });
  if (side != nullptr && side != colony && pawn.ai.lord == kNoLord && has_hostile_faction) {
    Pawn* group[] = {&pawn};
    // Death refusal creates an assault lord that uses the avoidance grid
    // and cannot kidnap, flee on timeout or steal.
    auto assault = race_props(pawn).is_mechanoid()
                       ? std::make_unique<LordJob_AssaultColony>(side)
                       : std::make_unique<LordJob_AssaultColony>(side, false, false, false, true, false);
    make_lord(world, ai_, *side, std::move(assault), group);
  }
  if (!race_props(pawn).is_mechanoid()) {
    combat::stun_for(pawn, 5 * ticks::kPerSecond);
    if (side != colony && !pawn.downed()) recover_weapon_after_resurrection(world, ai_, pawn);
  }
  if (tap_ != nullptr) tap_->pawn_resurrected(world, pawn);
}

void GameListener::pawn_post_death(World& world, Pawn& pawn, const DamageInfo* dinfo, bool was_spawned) {
  // HomeFaction.Notify_MemberDied changes goodwill (fixed in a fight).
  // DeathActionWorker_SmallExplosion (Boomrat): explode in flames on death.
  if (was_spawned && pawn.def->race.has_value() && pawn.def->race->death_action != nullptr &&
      pawn.def->race->death_action->worker_class == "DeathActionWorker_SmallExplosion") {
    const Cell cell = pawn.position_held();
    if (cell.in_bounds(world.map().size())) {
      combat::ExplosionParams params;
      params.center = cell;
      params.radius = 1.9f;
      params.dam_type = &world.pack().get<DamageDef>("Flame");
      params.instigator = &pawn;
      combat::do_explosion(world, params);
    }
  }
  if (was_spawned && dinfo != nullptr && pawn.hunter_drone.has_value()) {
    combat::hunter_drone_detonate(world, pawn);
  }
  if (tap_ != nullptr) tap_->pawn_post_death(world, pawn, dinfo, was_spawned);
}

// ---- Spawning and despawning ------------------------------------------------------

void GameListener::thing_spawned(World& world, Thing& thing) {
  // MapEvents.ThingSpawned's one subscriber, PathFinderMapData, is world's.
  if (tap_ != nullptr) tap_->thing_spawned(world, thing);
}

void GameListener::pawn_spawned(World& world, Pawn& pawn) {
  // Pawn.SpawnSetup's PawnRecentMemory.Notify_Spawned: the pawn saw light now.
  recent_memory_notify_spawned(world, pawn);
  // Pawn_EquipmentTracker.Notify_PawnSpawned: a pawn spawned downed with
  // equipment (not in a bed, which the sim has none of, nor on a gravship)
  // drops it at its position, forbidden and not remembered
  // (DropAllEquipment), or loses it for a kind with destroyGearOnDrop. A
  // pawn downed in a fight dropped its gear at the downing, so this reaches
  // only a pawn armed while downed. Pawn_HealthTracker.Notify_Spawned
  // reaches only the shambler hediff and thought setters, outside the sim.
  if (!pawn.equipment.empty() && pawn.downed()) {
    if (kind_def_of(pawn).destroy_gear_on_drop) {
      clear_and_destroy_contents(world, pawn.equipment);
    } else {
      combat::drop_all_equipment(world, pawn, pawn.position);
    }
  }
  if (tap_ != nullptr) tap_->pawn_spawned(world, pawn);
}

void GameListener::pawn_despawning(World& world, Pawn& pawn) {
  ai_on_pawn_despawning(world, ai_, pawn);
  if (tap_ != nullptr) tap_->pawn_despawning(world, pawn);
}

void GameListener::thing_despawned(World& world, Thing& thing) {
  // World has already released the attack target reservations on the thing
  // (Thing.RemoveAllReservationsAndDesignationsOnThis).
  ai_on_thing_despawned(world, ai_, thing);
  if (tap_ != nullptr) tap_->thing_despawned(world, thing);
}

void GameListener::pawn_despawned(World& world, Pawn& pawn) {
  // Pawn_MindState.droppedWeapon = null, the mood's situational thoughts
  // dirty, then Pawn_MeleeVerbs.Notify_PawnDespawned. Pawn.ClearAllReservations
  // is world's: StopDead released the destination and the attack target
  // claims went just before this hook.
  ai_on_pawn_despawned(world, ai_, pawn);
  notify_situational_thoughts_dirty(pawn);
  combat::clear_cur_melee_verb(world, pawn);
  if (!pawn.ai.flight_jobs.has_value() && !combat::is_being_digested(world, pawn)) {
    for (Thing* apparel : pawn.apparel) {
      if (apparel->release_gas.has_value()) combat::release_gas_notify_wearer_died(*apparel);
    }
  }
  if (tap_ != nullptr) tap_->pawn_despawned(world, pawn);
}

void GameListener::thing_comps_post_despawn(World& world, Thing& thing, DestroyMode mode) {
  combat::notify_comps_post_despawn(world, thing, mode);
  if (tap_ != nullptr) tap_->thing_comps_post_despawn(world, thing, mode);
}

void GameListener::thing_comps_post_destroy(World& world, Thing& thing, DestroyMode mode) {
  combat::notify_comps_post_destroy(world, thing, mode);
  if (mode == DestroyMode::KillFinalize && thing.kind == ThingKind::Building) {
    const auto* props = thing.def->comp_properties<CompProperties_SpawnPawnOnDestroyed>();
    if (props && props->comp == ThingCompClass::SpawnLarva) hatch_larva(world, ai_, thing, *props);
  }
  if (tap_ != nullptr) tap_->thing_comps_post_destroy(world, thing, mode);
}

// ---- Movement ---------------------------------------------------------------------

bool GameListener::pawn_can_crawl(const World& world, const Pawn& pawn) const { return health::can_crawl(world, pawn); }

bool GameListener::known_danger_at(const World& world, Cell cell, const Pawn& pawn) const {
  return rwsim::known_danger_at(world, ai_, cell, pawn);
}

void GameListener::pather_blocked_by_hostile_pawn(World& world, Pawn& pawn, Pawn& blocker) {
  ai_on_pather_blocked_by_hostile_pawn(world, ai_, pawn, blocker);
  if (tap_ != nullptr) tap_->pather_blocked_by_hostile_pawn(world, pawn, blocker);
}

void GameListener::pather_blocked_by_building(World& world, Pawn& pawn, Thing& building) {
  ai_on_pather_blocked_by_building(world, ai_, pawn, building);
  if (tap_ != nullptr) tap_->pather_blocked_by_building(world, pawn, building);
}

void GameListener::pawn_made_movement_clamor(World& world, Pawn& pawn) {
  do_clamor(world, pawn, kMovementClamorRadius, movement_);
  if (tap_ != nullptr) tap_->pawn_made_movement_clamor(world, pawn);
}

void GameListener::pather_arrived(World& world, Pawn& pawn) {
  ai_on_pather_arrived(world, ai_, pawn);
  if (tap_ != nullptr) tap_->pather_arrived(world, pawn);
}

void GameListener::pather_failed(World& world, Pawn& pawn) {
  ai_on_pather_failed(world, ai_, pawn);
  if (tap_ != nullptr) tap_->pather_failed(world, pawn);
}

bool GameListener::lord_can_open_any_door(const World& world, const Pawn& pawn) const {
  return ai_lord_can_open_any_door(world, ai_, pawn);
}

bool GameListener::lord_toil_uses_avoid_grid(const World& world, const Pawn& pawn) const {
  return ai_lord_toil_uses_avoid_grid(world, ai_, pawn);
}

bool GameListener::wild_man_ever_reached_outside(const World&, const Pawn&) const {
  // Pawn_MindState.WildManEverReachedOutside: wild men are deferred, so the
  // ai state has no such flag and no pawn has reached outside.
  return false;
}

bool GameListener::cell_is_forbidden(const World& world, Cell cell, const Pawn& pawn) const {
  return rwsim::cell_is_forbidden(world, cell, pawn);
}

// ---- Combat and the mind ------------------------------------------------------------

void GameListener::stance_changed(World& world, Pawn& pawn) {
  ai_on_stance_changed(world, ai_, pawn);
  if (tap_ != nullptr) tap_->stance_changed(world, pawn);
}

void GameListener::clamor_heard(World& world, Pawn& hearer, Thing& source, const ClamorDef& type) {
  ai_on_clamor_heard(world, ai_, hearer, source, type);
  if (tap_ != nullptr) tap_->clamor_heard(world, hearer, source, type);
}

void GameListener::pawn_used_verb(World& world, Pawn& pawn, const VerbRef& verb, const LocalTarget& target) {
  sightstealer_used_verb(world, pawn);
  update_pyro_verb_thought(world, pawn, verb, target);
  if (tap_ != nullptr) tap_->pawn_used_verb(world, pawn, verb, target);
}

void GameListener::engaged_target(World& world, Pawn& pawn) {
  ai_on_engaged_target(world, ai_, pawn);
  if (tap_ != nullptr) tap_->engaged_target(world, pawn);
}

void GameListener::attacked_target(World& world, Pawn& pawn, const LocalTarget& target) {
  ai_on_attacked_target(world, ai_, pawn, target);
  if (tap_ != nullptr) tap_->attacked_target(world, pawn, target);
}

void GameListener::melee_threat(World& world, Pawn& target, Pawn& attacker) {
  ai_on_melee_threat(world, ai_, target, attacker);
  if (tap_ != nullptr) tap_->melee_threat(world, target, attacker);
}

void GameListener::melee_sidearm_drawn(World& world, Pawn& target, Pawn& attacker) {
  ai_on_melee_sidearm_drawn(world, ai_, target, attacker);
  if (tap_ != nullptr) tap_->melee_sidearm_drawn(world, target, attacker);
}

void GameListener::melee_blow(World& world, Pawn& attacker, Thing& target, MeleeBlowResult result) {
  // BattleLogEntry_MeleeCombat goes to the battle log, which is out of scope.
  if (tap_ != nullptr) tap_->melee_blow(world, attacker, target, result);
}

void GameListener::beam_shot(World& world, Thing& caster, const LocalTarget& target, Cell source, Cell hit) {
  // The beam's motes and effecters are drawing.
  if (tap_ != nullptr) tap_->beam_shot(world, caster, target, source, hit);
}

void GameListener::impact_clamor(World& world, Thing& projectile) {
  do_clamor(world, projectile, kImpactClamorRadius, impact_);
  if (tap_ != nullptr) tap_->impact_clamor(world, projectile);
}

void GameListener::lord_building_damaged(World& world, Building& building, const DamageInfo& dinfo) {
  ai_on_lord_building_damaged(world, ai_, building, dinfo);
  if (tap_ != nullptr) tap_->lord_building_damaged(world, building, dinfo);
}

void GameListener::dangerous_exploder_about_to_explode(World& world, Pawn& pawn, Thing& exploder) {
  ai_on_dangerous_exploder_about_to_explode(world, ai_, pawn, exploder);
  if (tap_ != nullptr) tap_->dangerous_exploder_about_to_explode(world, pawn, exploder);
}

void GameListener::explosion_notified(World& world, Pawn& pawn, const Explosion& explosion) {
  // Pawn_MindState.Notify_Explosion makes only a factionless animal flee, and
  // animals are deferred.
  if (tap_ != nullptr) tap_->explosion_notified(world, pawn, explosion);
}

void GameListener::explosion_cell_affected(World& world, Explosion& explosion, Cell cell) {
  // Explosion.AffectCell's own steps are combat's; nothing else reacts.
  if (tap_ != nullptr) tap_->explosion_cell_affected(world, explosion, cell);
}

void GameListener::jobs_stop_all(World& world, Pawn& pawn) {
  ai_on_jobs_stop_all(world, ai_, pawn);
  if (tap_ != nullptr) tap_->jobs_stop_all(world, pawn);
}

void GameListener::equipment_removed(World& world, Pawn& pawn, Thing& equipment, bool by_spawn) {
  combat::notify_equipment_removed(world, pawn, equipment, by_spawn);
  if (tap_ != nullptr) tap_->equipment_removed(world, pawn, equipment, by_spawn);
}

void GameListener::equipment_verb_lost(World& world, Pawn& pawn) {
  ai_on_equipment_verb_lost(world, ai_, pawn);
  if (tap_ != nullptr) tap_->equipment_verb_lost(world, pawn);
}

void GameListener::primary_equipped(World& world, Pawn& pawn) {
  ai_on_primary_equipped(world, ai_, pawn);
  if (tap_ != nullptr) tap_->primary_equipped(world, pawn);
}

void GameListener::pawn_teleported(World& world, Pawn& pawn) {
  ai_on_pawn_teleported(world, ai_, pawn);
  if (tap_ != nullptr) tap_->pawn_teleported(world, pawn);
}

void GameListener::invisibility_changed(World& world, Pawn& pawn) {
  if (pawn.spawned) pawn.map->attack_targets_cache().update_target(pawn);
  if (tap_ != nullptr) tap_->invisibility_changed(world, pawn);
}

void GameListener::disoriented(World& world, Pawn& pawn, float wander_radius, int wander_duration_ticks) {
  ai_on_disoriented(world, ai_, pawn, wander_radius, wander_duration_ticks);
  if (tap_ != nullptr) tap_->disoriented(world, pawn, wander_radius, wander_duration_ticks);
}

void GameListener::gain_ability(World& world, Pawn& pawn, const AbilityDef& def) {
  combat::gain_ability(pawn, def);
  if (tap_ != nullptr) tap_->gain_ability(world, pawn, def);
}

void GameListener::ability_activated(World& world, Pawn& caster, const AbilityDef& def, const LocalTarget& target,
                                     const LocalTarget& destination) {
  if (tap_ != nullptr) tap_->ability_activated(world, caster, def, target, destination);
}

void GameListener::ability_hostile_activated(World& world, Pawn& caster) {
  ai_on_ability_hostile_activated(world, ai_, caster);
  if (tap_ != nullptr) tap_->ability_hostile_activated(world, caster);
}

void GameListener::ability_clamor(World& world, Pawn& caster, Cell cell, float radius, const ClamorDef& type) {
  do_clamor(world, caster, cell, radius, type);
  if (tap_ != nullptr) tap_->ability_clamor(world, caster, cell, radius, type);
}

void GameListener::ability_give_mental_state(World& world, Pawn& target, const MentalStateDef& state,
                                             const AbilityDef& ability, const StatDef* duration_multiplier,
                                             Pawn& caster, bool forced) {
  ai_on_ability_give_mental_state(world, ai_, target, state, ability, duration_multiplier, caster, forced);
  if (tap_ != nullptr) {
    tap_->ability_give_mental_state(world, target, state, ability, duration_multiplier, caster, forced);
  }
}

void GameListener::ability_force_job(World& world, Pawn& target, const JobDef& job, Cell destination,
                                     int expiry_interval) {
  ai_on_ability_force_job(world, ai_, target, job, destination, expiry_interval);
  if (tap_ != nullptr) tap_->ability_force_job(world, target, job, destination, expiry_interval);
}

void GameListener::melee_knockdown(World& world, Pawn& pawn, int expiry_interval) {
  ai_on_melee_knockdown(world, ai_, pawn, expiry_interval);
  if (tap_ != nullptr) tap_->melee_knockdown(world, pawn, expiry_interval);
}

// ---- Combat Extended's suppression --------------------------------------------------

bool GameListener::suppression_reaction(World& world, Pawn& pawn) {
  const bool started = ai_on_suppression_reaction(world, ai_, pawn);
  if (tap_ != nullptr) tap_->suppression_reaction(world, pawn);
  return started;
}

void GameListener::suppression_mental_break(World& world, Pawn& pawn, const MentalStateDef& state) {
  ai_on_suppression_mental_break(world, ai_, pawn, state);
  if (tap_ != nullptr) tap_->suppression_mental_break(world, pawn, state);
}

bool GameListener::can_react_to_suppression(const World& world, const Pawn& pawn) const {
  return combat::ce::can_react_to_suppression(world, pawn);
}

void GameListener::ce_clear_current_job(Pawn& pawn) {
  clear_current_job(pawn);
  if (tap_ != nullptr) tap_->ce_clear_current_job(pawn);
}

// ---- Jumps ------------------------------------------------------------------------

void GameListener::devourer_swallowed(World& world, Pawn& devourer, Pawn& victim) {
  StartJobParams params;
  params.last_job_end_condition = JobCondition::InterruptForced;
  start_job(world, ai_, devourer, make_job(ai_, job_def(world, "DevourerDigest")), params);
  if (tap_ != nullptr) tap_->devourer_swallowed(world, devourer, victim);
}

void GameListener::devourer_dropped(World& world, Pawn& victim, bool was_drafted) {
  ai_on_devourer_dropped(world, ai_, victim, was_drafted);
  if (tap_ != nullptr) tap_->devourer_dropped(world, victim, was_drafted);
}

void GameListener::pawn_flyer_take_off(World& world, Pawn& pawn) {
  ai_on_pawn_flyer_take_off(world, ai_, pawn);
  if (tap_ != nullptr) tap_->pawn_flyer_take_off(world, pawn);
}

void GameListener::pawn_flyer_landed(World& world, Pawn& pawn, bool was_drafted, bool could_fire_at_will) {
  ai_on_pawn_flyer_landed(world, ai_, pawn, was_drafted, could_fire_at_will);
  if (tap_ != nullptr) tap_->pawn_flyer_landed(world, pawn, was_drafted, could_fire_at_will);
}

// ---- Combat Extended's ammunition --------------------------------------------------------

void GameListener::ce_start_reload_job(World& world, Pawn& pawn, Thing& weapon) {
  ai_on_ce_start_reload_job(world, ai_, pawn, weapon);
  if (tap_ != nullptr) tap_->ce_start_reload_job(world, pawn, weapon);
}

void GameListener::ce_start_equip_from_inventory_job(World& world, Pawn& pawn, Thing& weapon) {
  ai_on_ce_start_equip_from_inventory_job(world, ai_, pawn, weapon);
  if (tap_ != nullptr) tap_->ce_start_equip_from_inventory_job(world, pawn, weapon);
}

void GameListener::ce_suspend_current_job(World& world, Pawn& pawn) {
  ai_on_ce_suspend_current_job(world, ai_, pawn);
  if (tap_ != nullptr) tap_->ce_suspend_current_job(world, pawn);
}

void GameListener::ce_pawn_holdings_changed(World& world, Pawn& pawn) {
  // CE_Utility.TryUpdateInventory: CompInventory.UpdateInventory of a pawn
  // with the comp.
  if (combat::ce::has_inventory(pawn)) combat::ce::update_inventory(world, pawn);
  if (tap_ != nullptr) tap_->ce_pawn_holdings_changed(world, pawn);
}

void GameListener::thing_post_spawn_setup(World& world, Thing& thing) {
  // CompDisruptorFlare.PostSpawnSetup: runs in both Vanilla and Combat Extended.
  if (thing.def->comp_properties<CompProperties_DisruptorFlare>() != nullptr) {
    combat::disruptor_flare_post_spawn_setup(world, thing);
  }
  if (tap_ != nullptr) tap_->thing_post_spawn_setup(world, thing);
}

void GameListener::mech_power_cell_kill(World& world, Pawn& pawn) {
  // CompMechPowerCell.KillPowerProcessor: destroy BloodPumpingSource parts,
  // then kill the pawn if still alive.
  const BodyPartTagDef* pumping = world.pack().find<BodyPartTagDef>("BloodPumpingSource");
  const HediffDef& missing = world.pack().get<HediffDef>("MissingBodyPart");
  if (pumping != nullptr) {
    const BodyDef& body_def = health::body(pawn);
    for (const BodyPartRecord* part : body_def.all_parts) {
      if (part != nullptr && std::ranges::find(part->def->tags, pumping) != part->def->tags.end()) {
        static_cast<void>(health::add_hediff(world, pawn, missing, part));
      }
    }
  }
  if (!pawn.dead()) health::kill(world, pawn, nullptr);
  if (tap_ != nullptr) tap_->mech_power_cell_kill(world, pawn);
}

void GameListener::ce_thing_spawn_setup(World& world, Thing& thing) {
  // CompInventory.PostSpawnSetup, then Building_TurretGunCE.SpawnSetup's
  // steps after its base.
  if (Pawn* pawn = as_pawn(thing); pawn != nullptr && combat::ce::has_inventory(*pawn)) {
    combat::ce::update_inventory(world, *pawn);
  }
  if (Building* building = as_building(thing); building != nullptr && combat::ce::is_ce_ammo_turret(*building)) {
    combat::ce::turret_spawn_setup(world, *building);
  }
  // BipodComp.PostSpawnSetup.
  if (thing.bipod.has_value()) combat::ce::bipod_post_spawn_setup(thing);
  if (tap_ != nullptr) tap_->ce_thing_spawn_setup(world, thing);
}

// ---- Combat Extended's tactical AI --------------------------------------------------------

bool GameListener::ce_try_start_cast_checks(World& world, Pawn& pawn, const VerbRef& verb,
                                            const LocalTarget& cast_target, const LocalTarget& destination) {
  const bool passed = ai_on_ce_try_start_cast_checks(world, ai_, pawn, verb, cast_target, destination);
  if (tap_ != nullptr) tap_->ce_try_start_cast_checks(world, pawn, verb, cast_target, destination);
  return passed;
}

void GameListener::ce_bullet_impact_nearby(World& world, Pawn& pawn) {
  ai_on_ce_bullet_impact_nearby(world, ai_, pawn);
  if (tap_ != nullptr) tap_->ce_bullet_impact_nearby(world, pawn);
}

void GameListener::ce_start_set_up_bipod_job(World& world, Pawn& pawn, Thing& weapon) {
  ai_on_ce_start_set_up_bipod_job(world, ai_, pawn, weapon);
  if (tap_ != nullptr) tap_->ce_start_set_up_bipod_job(world, pawn, weapon);
}

void GameListener::ce_start_opportunistic_attack_job(World& world, Pawn& helper, Thing& weapon,
                                                     const LocalTarget& target) {
  ai_on_ce_start_opportunistic_attack_job(world, ai_, helper, weapon, target);
  if (tap_ != nullptr) tap_->ce_start_opportunistic_attack_job(world, helper, weapon, target);
}

bool GameListener::externally_driven(World& world, Pawn& pawn) {
  return ai_.trees != nullptr && ai_.trees->externally_driven(world, ai_, pawn);
}

void GameListener::ce_hold_fire(World& world, Pawn& pawn) {
  ai_on_ce_hold_fire(world, ai_, pawn);
  if (tap_ != nullptr) tap_->ce_hold_fire(world, pawn);
}

void GameListener::ce_notify_should_equip_gas_mask(World& world, Pawn& pawn, bool long_offset) {
  ai_on_ce_notify_should_equip_gas_mask(world, ai_, pawn, long_offset);
  if (tap_ != nullptr) tap_->ce_notify_should_equip_gas_mask(world, pawn, long_offset);
}

void GameListener::ce_pickup_ammo_jobs(World& world, Pawn& holder, Thing* fetch, int count, Thing& weapon) {
  ai_on_ce_pickup_ammo_jobs(world, ai_, holder, fetch, count, weapon);
  if (tap_ != nullptr) tap_->ce_pickup_ammo_jobs(world, holder, fetch, count, weapon);
}

void GameListener::ce_apparel_removed(World& world, Pawn& pawn, Thing& apparel) {
  combat::ce::notify_apparel_removed(world, pawn, apparel);
  if (tap_ != nullptr) tap_->ce_apparel_removed(world, pawn, apparel);
}

}  // namespace rwsim::game
