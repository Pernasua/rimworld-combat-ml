// The player's gear orders: FloatMenuOptionProvider_Wear on apparel lying on
// the map and Building_OutfitStand's Swap outfit, each a legality query and
// its order, and their job drivers (JobDriver_Wear, JobDriver_UseOutfitStand).

#include "rwsim/ai/gear.hpp"

#include <algorithm>
#include <stdexcept>

#include "rwsim/ai/ai_context.hpp"
#include "rwsim/ai/job_tracker.hpp"
#include "rwsim/ai/pawn_util.hpp"
#include "rwsim/ai/toils.hpp"
#include "rwsim/combat/apparel_verbs.hpp"
#include "rwsim/combat/ce_ammo.hpp"
#include "rwsim/combat/equipment.hpp"
#include "rwsim/combat/fire.hpp"
#include "rwsim/data/body_defs.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/job_defs.hpp"
#include "rwsim/data/stat_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/world/apparel_utility.hpp"
#include "rwsim/world/faction.hpp"
#include "rwsim/world/forbiddable.hpp"
#include "rwsim/world/gen_place.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/map_pawns.hpp"
#include "rwsim/world/outfit_stand.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/stat_source.hpp"
#include "rwsim/world/thing_lifecycle.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim {

namespace {

// FloatMenuMakerMap.ShouldGenerateFloatMenuForPawn, the providers'
// MechanoidCanDo (false) and AppliesInt (pawn.apparel: a tool user's).
bool gear_unable(const World& world, const Pawn& pawn) {
  return pawn.dead() || pawn.downed() || !pawn.spawned || deathresting(world, pawn) ||
         race_props(pawn).is_mechanoid() || !race_props(pawn).tool_user();
}

const BodyDef& body_of(const Pawn& pawn) { return *race_props(pawn).body; }

int equip_delay_ticks(const World& world, const Thing& apparel) {
  return static_cast<int>(world.stats->stat_value(apparel, world.pack().get<StatDef>("EquipDelay"), true) * 60.0f);
}

// EquipmentUtility.CanEquip for apparel: not biocoded for another pawn and of
// the pawn's developmental stage (no bladelink bond, no ideoligion role).
bool can_equip_apparel(const Pawn& pawn, const Thing& apparel) {
  if (apparel.biocoded_for != nullptr && apparel.biocoded_for != &pawn) return false;
  return (apparel.def->apparel->developmental_stage_filter & developmental_stage(pawn)) != DevelopmentalStage::None;
}

// ReservationManager.RespectsReservationsOf(newClaimant, oldClaimant).
bool respects_reservations_of(const World& world, const Pawn& claimant, const Pawn& holder) {
  if (&claimant == &holder) return true;
  const Faction* mine = world.find_faction(claimant.faction);
  const Faction* theirs = world.find_faction(holder.faction);
  if (mine == nullptr || theirs == nullptr) return false;
  return mine == theirs || !hostile_to(mine, theirs);
}

// Whether a job of another pawn, whose reservations the pawn respects, holds
// the thing: a Wear job its apparel (or, worn from a stand, the stand), an
// Equip job its weapon (or the stand it takes it from), a UseOutfitStand job
// its stand. Only the current job's reservations are kept, as the game's
// manager keeps them while a job runs.
bool reserved_by_other(const World& world, const Pawn& pawn, const Thing& thing) {
  return std::ranges::any_of(pawn.map->map_pawns().all_pawns_spawned(), [&](const Pawn* other) {
    if (other == &pawn || !other->ai.cur_job || other->ai.cur_job->def == nullptr) return false;
    const Job& job = *other->ai.cur_job;
    const std::string& name = job.def->def_name;
    const bool holds = ((name == "Wear" || name == "Equip") &&
                        (job.target_a.thing == &thing || job.target_b.thing == &thing)) ||
                       (name == "UseOutfitStand" && job.target_a.thing == &thing);
    return holds && respects_reservations_of(world, pawn, *other);
  });
}

// JobDriver_UseOutfitStand.PawnCanWieldWeapon.
bool pawn_can_wield_weapon(const World& world, const Pawn& pawn, const Thing& weapon) {
  if (weapon.def->is_weapon() && work_tag_is_disabled(pawn, WorkTags::Violent)) return false;
  if (weapon.def->is_ranged_weapon() && work_tag_is_disabled(pawn, WorkTags::Shooting)) return false;
  if (!health::capable_of(world, pawn, world.pack().get<PawnCapacityDef>("Manipulation"))) return false;
  // Pawn.IsQuestLodger: no pawn of a fight is a quest lodger.
  return combat::can_equip(weapon, pawn);
}

bool hostile_to_player(const World& world, const Pawn& pawn) {
  const Faction* faction = world.find_faction(pawn.faction);
  return faction != nullptr && hostile_to(faction, world.player_faction());
}

}  // namespace

std::string_view gear_order_refusal_name(GearOrderRefusal refusal) {
  switch (refusal) {
    case GearOrderRefusal::None: return "none";
    case GearOrderRefusal::CasterUnable: return "caster_unable";
    case GearOrderRefusal::MentalState: return "mental_state";
    case GearOrderRefusal::InvalidTarget: return "invalid_target";
    case GearOrderRefusal::NoPath: return "no_path";
    case GearOrderRefusal::Burning: return "burning";
    case GearOrderRefusal::MissingBodyParts: return "missing_body_parts";
    case GearOrderRefusal::CannotEquip: return "cannot_equip";
    case GearOrderRefusal::StandEmpty: return "stand_empty";
    case GearOrderRefusal::Reserved: return "reserved";
  }
  return "unknown";
}

GearOrderRefusal gear_user_refusal(const World& world, const Pawn& pawn) {
  if (gear_unable(world, pawn)) return GearOrderRefusal::CasterUnable;
  if (pawn.in_mental_state()) return GearOrderRefusal::MentalState;
  return GearOrderRefusal::None;
}

std::vector<Thing*> apparel_replaced_by(const World& world, const Pawn& pawn, const ThingDef& apparel) {
  std::vector<Thing*> out;
  for (Thing* worn : pawn.apparel) {
    if (!can_wear_together(world.pack(), apparel, *worn->def, body_of(pawn))) out.push_back(worn);
  }
  return out;
}

int wear_duration_ticks(const World& world, const Pawn& pawn, const Thing& apparel) {
  int duration = equip_delay_ticks(world, apparel);
  for (std::size_t i = pawn.apparel.size(); i-- > 0;) {
    const Thing& worn = *pawn.apparel[i];
    if (!can_wear_together(world.pack(), *apparel.def, *worn.def, body_of(pawn))) {
      duration += equip_delay_ticks(world, worn);
    }
  }
  return duration;
}

GearOrderRefusal wear_refusal(const World& world, const Pawn& pawn, const Thing& apparel) {
  if (const GearOrderRefusal refusal = gear_user_refusal(world, pawn); refusal != GearOrderRefusal::None) {
    return refusal;
  }
  // FloatMenuOptionProvider.TargetThingValid and the Apparel cast.
  if (!apparel.spawned || apparel.destroyed || apparel.map != pawn.map || !apparel.def->is_apparel() ||
      as_pawn(apparel) != nullptr) {
    return GearOrderRefusal::InvalidTarget;
  }
  if (!pawn_can_reach(pawn, LocalTarget(const_cast<Thing*>(&apparel)), PathEndMode::ClosestTouch, Danger::Deadly)) {
    return GearOrderRefusal::NoPath;
  }
  if (combat::is_burning(apparel)) return GearOrderRefusal::Burning;
  if (!combat::has_parts_to_wear(pawn, *apparel.def)) return GearOrderRefusal::MissingBodyParts;
  if (!can_equip_apparel(pawn, apparel)) return GearOrderRefusal::CannotEquip;
  // JobDriver_Wear.TryMakePreToilReservations: the apparel.
  if (reserved_by_other(world, pawn, apparel)) return GearOrderRefusal::Reserved;
  return GearOrderRefusal::None;
}

GearOrderRefusal order_wear(World& world, AiContext& ctx, Pawn& pawn, Thing& apparel) {
  const GearOrderRefusal refusal = wear_refusal(world, pawn, apparel);
  if (refusal != GearOrderRefusal::None) return refusal;
  // The option's action: the apparel unforbidden, then the job. A Biotech
  // mechanitor's bandwidth confirmation is the player's dialog.
  set_forbidden(apparel, false);
  try_take_ordered_job(world, ctx, pawn, make_job(ctx, job_def(world, "Wear"), LocalTarget(&apparel)), JobTag::Misc);
  return GearOrderRefusal::None;
}

OutfitSwapPlan plan_outfit_swap(const World& world, const Pawn& pawn, const Building& stand) {
  OutfitSwapPlan plan;
  const BodyDef& body = body_of(pawn);
  for (Thing* held : stand.outfit_stand->held) {
    if (!held->def->is_apparel() || !combat::pawn_can_wear(pawn, *held->def) ||
        !combat::has_parts_to_wear(pawn, *held->def) ||
        (held->biocoded_for != nullptr && held->biocoded_for != &pawn)) {
      continue;
    }
    // No worn apparel is locked (IsLocked), so each held apparel is taken.
    for (Thing* worn : pawn.apparel) {
      if (can_wear_together(world.pack(), *held->def, *worn->def, body)) continue;
      plan.duration_ticks += equip_delay_ticks(world, *worn);
      if (std::ranges::find(plan.worn_to_stand, worn) == plan.worn_to_stand.end()) plan.worn_to_stand.push_back(worn);
    }
    plan.stand_to_pawn.push_back(held);
    plan.duration_ticks += equip_delay_ticks(world, *held);
  }
  Thing* weapon = stand_held_weapon(stand);
  if (weapon != nullptr && pawn_can_wield_weapon(world, pawn, *weapon)) plan.weapon = weapon;
  return plan;
}

bool can_swap_at_outfit_stand(const World& world, const Pawn& pawn, const Building& stand) {
  // JobDriver_UseOutfitStand.DoTransfer writes pawn.outfits.forcedHandler, which only colonists have,
  // and Building_OutfitStand only offers swaps on the pawn's own or unclaimed stands.
  if (!is_colonist(world, pawn)) return false;
  if (!stand.spawned || stand.destroyed || stand.map != pawn.map || !stand.outfit_stand.has_value()) {
    return false;
  }
  if (stand.outfit_stand->held.empty()) return false;
  if (stand.faction != kNoFaction && stand.faction != pawn.faction) return false;
  return !thing_is_forbidden(world, stand, pawn);
}

GearOrderRefusal use_outfit_stand_refusal(const World& world, const Pawn& pawn, const Building& stand) {
  if (const GearOrderRefusal refusal = gear_user_refusal(world, pawn); refusal != GearOrderRefusal::None) {
    return refusal;
  }
  if (!is_colonist(world, pawn)) return GearOrderRefusal::CasterUnable;
  if (!stand.spawned || stand.destroyed || stand.map != pawn.map || !stand.outfit_stand.has_value()) {
    return GearOrderRefusal::InvalidTarget;
  }
  if (stand.faction != kNoFaction && stand.faction != pawn.faction) {
    return GearOrderRefusal::InvalidTarget;
  }
  if (thing_is_forbidden(world, stand, pawn)) return GearOrderRefusal::InvalidTarget;
  if (!pawn_can_reach(pawn, LocalTarget(const_cast<Building*>(&stand)), PathEndMode::InteractionCell,
                      Danger::Deadly)) {
    return GearOrderRefusal::NoPath;
  }
  if (stand.outfit_stand->held.empty()) return GearOrderRefusal::StandEmpty;
  // JobDriver_UseOutfitStand.TryMakePreToilReservations: the stand.
  if (reserved_by_other(world, pawn, stand)) return GearOrderRefusal::Reserved;
  return GearOrderRefusal::None;
}

GearOrderRefusal order_use_outfit_stand(World& world, AiContext& ctx, Pawn& pawn, Building& stand) {
  const GearOrderRefusal refusal = use_outfit_stand_refusal(world, pawn, stand);
  if (refusal != GearOrderRefusal::None) return refusal;
  // SetAllowHauling(false): HaulSourceEnabled stays off, as a fight keeps it.
  try_take_ordered_job(world, ctx, pawn, make_job(ctx, job_def(world, "UseOutfitStand"), LocalTarget(&stand)),
                       JobTag::Misc);
  return GearOrderRefusal::None;
}

bool on_gear_job(const Pawn& pawn) {
  const JobDef* def = cur_job_def(pawn);
  return def != nullptr && (def->def_name == "Wear" || def->def_name == "UseOutfitStand");
}

int gear_job_ticks_left(const Pawn& pawn) {
  if (!on_gear_job(pawn) || pawn.ai.cur_driver == nullptr) return 0;
  const JobDriver* driver = pawn.ai.cur_driver.get();
  int duration = 0;
  if (const auto* wear = dynamic_cast<const JobDriver_Wear*>(driver)) {
    duration = wear->duration_ticks();
  } else if (const auto* swap = dynamic_cast<const JobDriver_UseOutfitStand*>(driver)) {
    duration = swap->duration_ticks();
  }
  // Both drivers wait in their second toil.
  const JobDriverState& state = pawn.ai.driver;
  if (state.cur_toil_index < 1) return duration;
  return state.cur_toil_index == 1 ? std::max(0, state.ticks_left_this_toil) : 0;
}

// ---- JobDriver_Wear ------------------------------------------------------------

bool JobDriver_Wear::try_make_pre_toil_reservations(bool) {
  const Thing* apparel = job().target_a.thing;
  return apparel != nullptr && !reserved_by_other(world_, pawn_, *apparel);
}

void JobDriver_Wear::require_supported() const {
  const Thing* apparel = job().target_a.thing;
  if (apparel != nullptr && !apparel->spawned && apparel->holder != nullptr && as_pawn(*apparel->holder) == nullptr) {
    throw std::logic_error("JobDriver_Wear from an IApparelSource (" + describe(*apparel->holder) +
                           ") is not ported: a stand's outfit is worn through UseOutfitStand");
  }
}

void JobDriver_Wear::notify_starting() {
  JobDriver::notify_starting();
  duration_ = wear_duration_ticks(world_, pawn_, *job().target_a.thing);
}

void JobDriver_Wear::try_unequip_something() {
  const Thing& apparel = *job().target_a.thing;
  for (std::size_t i = pawn_.apparel.size(); i-- > 0;) {
    Thing& worn = *pawn_.apparel[i];
    if (can_wear_together(world_.pack(), *apparel.def, *worn.def, body_of(pawn_))) continue;
    if (unequip_buffer_ >= equip_delay_ticks(world_, worn) &&
        !combat::try_drop_apparel(world_, pawn_, worn, pawn_.position_held(), hostile_to_player(world_, pawn_))) {
      end_job_with(JobCondition::Errored);
    }
    break;
  }
}

std::vector<std::unique_ptr<Toil>> JobDriver_Wear::make_new_toils() {
  // FailOnBurningImmobile(A).
  add_end_condition([this] {
    const Thing* thing = job().target_a.thing;
    return thing != nullptr && thing->spawned && combat::is_burning(*thing) ? JobCondition::Incompletable
                                                                            : JobCondition::Ongoing;
  });
  std::vector<std::unique_ptr<Toil>> toils;
  auto go = toils::goto_thing(*this, TargetIndex::A, PathEndMode::ClosestTouch);
  go->add_end_condition(fail_on_forbidden(*this, TargetIndex::A));
  toils.push_back(std::move(go));
  auto wear = std::make_unique<Toil>("MakeNewToils");
  wear->tick_interval_action = [this](int delta) {
    unequip_buffer_ += delta;
    try_unequip_something();
  };
  wear->add_end_condition(fail_on_despawned_or_null(*this, TargetIndex::A));
  wear->add_end_condition(fail_on_forbidden(*this, TargetIndex::A));
  wear->default_complete_mode = ToilCompleteMode::Delay;
  wear->default_duration = duration_;
  toils.push_back(std::move(wear));
  toils.push_back(toils::do_action([this] {
    // Pawn_ApparelTracker.Wear; a refusal (the pawn lost every part the
    // apparel covers while it waited) leaves the apparel where it lies, where
    // the game takes it off the map and leaves it held by no one. The forced
    // handler is the colony's outfit policy, outside a fight.
    Thing& apparel = *job().target_a.thing;
    if (combat::can_wear(pawn_, apparel)) combat::wear(world_, pawn_, apparel);
  }));
  return toils;
}

// ---- JobDriver_UseOutfitStand ----------------------------------------------------

bool JobDriver_UseOutfitStand::try_make_pre_toil_reservations(bool) {
  const Thing* stand = job().target_a.thing;
  return stand != nullptr && !reserved_by_other(world_, pawn_, *stand);
}

void JobDriver_UseOutfitStand::notify_starting() {
  JobDriver::notify_starting();
  plan_ = plan_outfit_swap(world_, pawn_, *as_building(*job().target_a.thing));
  // The weapon is read again at the transfer (OutfitStand.HeldWeapon).
  plan_.weapon = nullptr;
}

void JobDriver_UseOutfitStand::do_transfer() {
  Building& stand = *as_building(*job().target_a.thing);
  // Pawn_ApparelTracker.Remove of apparel the pawn no longer wears logs an
  // error and does nothing.
  std::vector<Thing*> removed;
  for (Thing* worn : plan_.worn_to_stand) {
    if (std::ranges::find(pawn_.apparel, worn) == pawn_.apparel.end()) continue;
    combat::remove_apparel(world_, pawn_, *worn);
    removed.push_back(worn);
  }
  for (Thing* held : plan_.stand_to_pawn) {
    // RemoveApparel of apparel the stand no longer holds fails; the sim then
    // leaves it to its holder. A refusal (parts lost while waiting) leaves
    // it on the stand, where the game leaves it held by no one.
    if (held->holder != &stand || !combat::can_wear(pawn_, *held)) continue;
    stand_remove(stand, *held);
    combat::wear(world_, pawn_, *held);
  }
  for (Thing* worn : removed) stand_add(stand, *worn);
  Thing* weapon = stand_held_weapon(stand);
  if (weapon == nullptr || !pawn_can_wield_weapon(world_, pawn_, *weapon)) return;
  stand_remove(stand, *weapon);
  Thing* old = primary(pawn_);
  combat::make_room_for(world_, pawn_, *weapon);
  combat::add_equipment(world_, pawn_, *weapon);
  // The dropped primary (MakeRoomFor's out parameter) is taken off the map
  // and onto the stand.
  if (old != nullptr && old != weapon && old->spawned && old->holder == nullptr) {
    despawn(world_, *old);
    stand_add(stand, *old);
  }
}

std::vector<std::unique_ptr<Toil>> JobDriver_UseOutfitStand::make_new_toils() {
  // FailOnBurningImmobile(A).
  add_end_condition([this] {
    const Thing* thing = job().target_a.thing;
    return thing != nullptr && thing->spawned && combat::is_burning(*thing) ? JobCondition::Incompletable
                                                                            : JobCondition::Ongoing;
  });
  std::vector<std::unique_ptr<Toil>> toils;
  auto go = toils::goto_thing(*this, TargetIndex::A, PathEndMode::InteractionCell);
  go->add_end_condition(fail_on_forbidden(*this, TargetIndex::A));
  toils.push_back(std::move(go));
  auto wait = std::make_unique<Toil>("MakeNewToils");
  wait->default_complete_mode = ToilCompleteMode::Delay;
  wait->default_duration = plan_.duration_ticks;
  toils.push_back(std::move(wait));
  auto transfer = std::make_unique<Toil>("MakeNewToils");
  transfer->add_finish_action([this] { do_transfer(); });
  transfer->default_complete_mode = ToilCompleteMode::Instant;
  toils.push_back(std::move(transfer));
  return toils;
}

}  // namespace rwsim
