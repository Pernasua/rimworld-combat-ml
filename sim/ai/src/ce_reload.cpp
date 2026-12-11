// Combat Extended's ammunition jobs (ai/ce_reload.hpp, job_drivers.hpp):
// CombatExtended.JobDriver_Reload, JobDriver_EquipFromInventory,
// JobDriver_ReloadTurret, JobGiver_CheckReload, JobGiver_DefenderReloadTurret
// with JobGiverUtils_Reload, the job starts of CompAmmoUser and CompInventory,
// and the Harmony_JobGiver_ConfigurableHostilityResponse postfix.

#include "rwsim/ai/ce_reload.hpp"

#include <algorithm>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "rwsim/ai/ai_context.hpp"
#include "rwsim/ai/job_drivers.hpp"
#include "rwsim/ai/job_tracker.hpp"
#include "rwsim/ai/pawn_util.hpp"
#include "rwsim/ai/toils.hpp"
#include "rwsim/combat/ce_ammo.hpp"
#include "rwsim/combat/ce_ammo_thing.hpp"
#include "rwsim/combat/ce_projectile.hpp"
#include "rwsim/combat/fire.hpp"
#include "rwsim/combat/turret.hpp"
#include "rwsim/core/ticks.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/ce_comp_properties.hpp"
#include "rwsim/data/ce_defs.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/hediff_defs.hpp"
#include "rwsim/data/job_defs.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/stats/ce_stat_def_of.hpp"
#include "rwsim/world/faction.hpp"
#include "rwsim/world/forbiddable.hpp"
#include "rwsim/world/game_null_reference.hpp"
#include "rwsim/world/gen_adj.hpp"
#include "rwsim/world/hostility.hpp"
#include "rwsim/world/invisibility.hpp"
#include "rwsim/world/lister_things.hpp"
#include "rwsim/world/mannable.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/map_pawns.hpp"
#include "rwsim/world/path_finder.hpp"
#include "rwsim/world/path_follower.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/thing_class.hpp"
#include "rwsim/world/reachability.hpp"
#include "rwsim/world/region.hpp"
#include "rwsim/world/region_grid.hpp"
#include "rwsim/world/region_traverser.hpp"
#include "rwsim/world/stat_source.hpp"
#include "rwsim/world/thing_utility.hpp"
#include "rwsim/world/world.hpp"
#include "think_internal.hpp"

namespace rwsim {

namespace ce = combat::ce;

namespace {

// The defs the ammunition jobs compare against (CE_JobDefOf, JobDefOf,
// MentalStateDefOf, HediffDefOf.Scaria, PawnCapacityDefOf.Manipulation),
// resolved once per pack and asked for under the Combat Extended ruleset only.
struct CeReloadDefs {
  explicit CeReloadDefs(const DataPack& pack)
      : reload_weapon(pack.get<JobDef>("ReloadWeapon")),
        reload_turret(pack.get<JobDef>("ReloadTurret")),
        equip_from_inventory(pack.get<JobDef>("EquipFromInventory")),
        attack_static(pack.get<JobDef>("AttackStatic")),
        attack_melee(pack.get<JobDef>("AttackMelee")),
        berserk(pack.get<MentalStateDef>("Berserk")),
        berserk_mechanoid(pack.get<MentalStateDef>("BerserkMechanoid")),
        scaria(pack.get<HediffDef>("Scaria")),
        manipulation(pack.get<PawnCapacityDef>("Manipulation")) {}
  static const CeReloadDefs& of(const DataPack& pack) { return pack.derived<CeReloadDefs>(); }

  const JobDef& reload_weapon;
  const JobDef& reload_turret;
  const JobDef& equip_from_inventory;
  const JobDef& attack_static;
  const JobDef& attack_melee;
  const MentalStateDef& berserk;
  const MentalStateDef& berserk_mechanoid;
  const HediffDef& scaria;
  const PawnCapacityDef& manipulation;
};

// Settings.OpportunisticReloadSafeDistance and SecondsAfterFightToOpportunisticReload
// times GenTicks.TicksPerRealSecond (CompAmmoUser.SafeDistanceToReload and
// MinimalTicksAfterFight), at their defaults.
constexpr float kOpportunisticReloadSafeDistance = 12.9f;
constexpr int kMinimalTicksAfterFight = 5 * 60;
// JobGiver_CheckReload.reloadPriority.
constexpr float kReloadPriority = 9.1f;
// JobGiver_DefenderReloadTurret.AmmoReloadThreshold and its turret search radius.
constexpr float kAmmoReloadThreshold = 0.5f;
constexpr float kTurretSearchRadius = 100.0f;
// JobGiverUtils_Reload.MaxPathCost (two in-game hours of path cost) and
// MaxAmmoSearchRadiusForNonPlayerPawns.
constexpr float kMaxPathCost = 2.0f * 60.0f * 2500.0f;
constexpr float kMaxAmmoSearchRadiusForNonPlayerPawns = 40.0f;

bool contains(const std::vector<Thing*>& list, const Thing* thing) {
  return std::ranges::find(list, thing) != list.end();
}

bool has_weapon_tag(const ThingDef& def, std::string_view tag) {
  return std::ranges::find(def.weapon_tags, tag) != def.weapon_tags.end();
}

bool is_player_faction(const World& world, FactionId faction) {
  const Faction* player = world.player_faction();
  return player != nullptr && faction == player->id;
}

// CE_Utility.GetPrimaryVerbPropsCE: VerbTracker.PrimaryVerb's properties
// when they are VerbPropertiesCE. The gun's own verbs come before its tools'
// (VerbTracker.InitVerbsFromZero), and a tool's verb is never a CE one.
const VerbProperties* primary_verb_props_ce(const ThingDef& def) {
  for (const VerbProperties& verb : def.verbs) {
    if (verb.is_primary) return verb.ce != nullptr ? &verb : nullptr;
  }
  return nullptr;
}

// ToilFailConditions.FailOnMentalState(ind): the target pawn in a mental
// state, unless it has scaria.
std::function<JobCondition()> fail_on_mental_state(const JobDriver& driver, TargetIndex index,
                                                   const HediffDef& scaria) {
  return [&driver, index, &scaria] {
    const Thing* thing = job_target(driver.job(), index).thing;
    const Pawn* pawn = thing != nullptr ? as_pawn(*thing) : nullptr;
    return pawn != nullptr && pawn->in_mental_state() && !health::has_hediff(*pawn, scaria)
               ? JobCondition::Incompletable
               : JobCondition::Ongoing;
  };
}

// DangerUtility.NormalMaxDanger: Deadly on a player-forced job, else Some
// (a player pawn with a temperature injury would get None; the fight has no
// map temperature, so no pawn has one).
Danger normal_max_danger(const Pawn& pawn) {
  if (pawn.ai.cur_job.has_value() && pawn.ai.cur_job->player_forced) return Danger::Deadly;
  return Danger::Some;
}

// ---- JobGiverUtils_Reload -------------------------------------------------------------

// JobGiverUtils_Reload.GetPathCost: PathFinder.FindPathNow from the pawn to
// the thing's cell (Touch, TraverseParms.For(pawn, Deadly, PassDoors)); a path
// that is not found costs PawnPath.NotFound's -1.
float path_cost(World& world, const Pawn& pawn, const Thing& thing) {
  const TraverseParms parms = TraverseParms::for_pawn(world, pawn, Danger::Deadly, TraverseMode::PassDoors);
  const std::optional<PawnPath> path =
      find_path_now(*pawn.map, pawn.position, LocalTarget(thing.position), PathEndMode::Touch, parms);
  return path.has_value() ? path->total_cost : -1.0f;
}

// JobGiverUtils_Reload.FindBestAmmo(pawn, requestedAmmo): the closest
// reachable stack of the round within 40 cells (any distance for a player
// pawn) that is not forbidden to the pawn, not burning and at most
// MaxPathCost away by path. A stack cooking off (AmmoThing.IsCookingOff) is
// passed over; the reservation check is left out.
Thing* find_best_ammo(World& world, Pawn& pawn, const ThingDef& requested) {
  const float max_distance = is_player_faction(world, pawn.faction) ? 9999.0f : kMaxAmmoSearchRadiusForNonPlayerPawns;
  const auto validator = [&world, &pawn](Thing& potential) {
    if (combat::ce::is_cooking_off(potential)) return false;
    if (thing_is_forbidden(world, potential, pawn)) return false;
    if (combat::is_burning(potential)) return false;
    return path_cost(world, pawn, potential) <= kMaxPathCost;
  };
  return closest_thing_reachable(pawn, ThingRequest::for_def(&requested), PathEndMode::ClosestTouch,
                                 TraverseParms::for_pawn(world, pawn), max_distance, validator);
}

// JobGiverUtils_Reload.FindBestAmmo(pawn, turret): the turret's selected
// round, else, for an empty magazine of a turret that is not the player's,
// the first round found of the ammo sets that hold the selected one
// (AmmoDef.AmmoSetDefs), set by set in order.
Thing* find_best_ammo(World& world, Pawn& pawn, const Building& turret) {
  const Thing& gun = *ce::turret_ammo_gun(turret);
  const ThingDef* requested = ce::selected_ammo(gun);
  const bool mortar = combat::is_mortar(*turret.def);
  const bool crewing = turret.mannable.has_value();
  const auto find_round = [&](const ThingDef& def) -> Thing* {
    if (Thing* ground = find_best_ammo(world, pawn, def)) return ground;
    if (!crewing) return nullptr;
    const auto item = std::ranges::find(pawn.inventory, &def, &Thing::def);
    return item == pawn.inventory.end() ? nullptr : *item;
  };
  const auto supported_round = [mortar](const ThingDef* projectile) {
    return !mortar || (projectile != nullptr && ce::projectile_refusal(*projectile).empty());
  };
  Thing* best = supported_round(ce::selected_ammo_projectile(gun)) ? find_round(*requested) : nullptr;
  if (best == nullptr && ce::empty_magazine(world, gun) && !is_player_faction(world, turret.faction)) {
    for (const AmmoSetDef* set : ce::ammo_set_defs(world.pack(), *requested)) {
      for (const AmmoLink& link : set->ammo_types) {
        if (!supported_round(link.projectile)) continue;
        best = find_round(*link.ammo);
        if (best != nullptr) return best;
      }
    }
  }
  return best;
}

// JobGiverUtils_Reload.CanReload(pawn, turret, forced, emergency) for a
// Building_TurretGunCE. The reservation checks are left out (the sim has no
// physical reservations).
bool can_reload(World& world, Pawn& pawn, Building& turret, bool forced, bool emergency) {
  const Thing* gun = ce::turret_ammo_gun(turret);
  if (gun == nullptr) return false;
  if (ce::turret_reloading(turret)) return false;
  if (combat::is_burning(turret) && !emergency) return false;
  if (ce::full_magazine(world, *gun)) return false;
  if (thing_is_forbidden(world, turret, pawn)) return false;
  if (turret.faction != pawn.faction && pawn.faction != kNoFaction) {
    const Faction* turret_faction = world.find_faction(turret.faction);
    const Faction* pawn_faction = world.find_faction(pawn.faction);
    if (turret_faction == nullptr || relation_kind_with(*turret_faction, *pawn_faction) != FactionRelationKind::Ally) {
      return false;
    }
  }
  const CeReloadDefs& defs = CeReloadDefs::of(world.pack());
  if (!health::capable_of(world, pawn, defs.manipulation)) return false;
  // ReservationUtility.CanReserveAndReach: the reach, the reservation being
  // left out.
  const Pawn* manning = turret.mannable.has_value() ? manning_pawn(world, turret) : nullptr;
  if (manning != &pawn &&
      !(pawn.spawned && pawn_can_reach(pawn, LocalTarget(&turret), PathEndMode::ClosestTouch,
                                       forced ? Danger::Deadly : normal_max_danger(pawn)))) {
    return false;
  }
  if (ce::use_ammo(*gun) && find_best_ammo(world, pawn, turret) == nullptr) return false;
  return true;
}

// JobGiverUtils_Reload.MakeReloadJob(pawn, turret): ReloadTurret on the
// turret and the best rounds, job.count the rounds missing from a full
// magazine at most the stack; without ammunition, on the turret alone.
std::optional<Job> make_turret_reload_job(World& world, AiContext& ctx, Pawn& pawn, Building& turret) {
  const CeReloadDefs& defs = CeReloadDefs::of(world.pack());
  const Thing* gun = ce::turret_ammo_gun(turret);
  if (gun == nullptr) throw std::logic_error(describe(pawn) + " made a reload job for " + describe(turret) + ", which is not reloadable");
  if (!ce::use_ammo(*gun)) return make_job(ctx, defs.reload_turret, LocalTarget(&turret));
  Thing* ammo = find_best_ammo(world, pawn, turret);
  if (ammo == nullptr) throw std::logic_error(describe(pawn) + " made a reload job for " + describe(turret) + " without rounds");
  Job job = make_job(ctx, defs.reload_turret, LocalTarget(&turret), LocalTarget(ammo));
  job.count = std::min(ammo->stack_count, ce::missing_to_full_magazine(world, *gun));
  return job;
}

// ---- JobGiver_CheckReload --------------------------------------------------------------

struct ReloadCheck {
  Thing* gun = nullptr;
  const ThingDef* ammo = nullptr;
};

// CompAmmoUser.IsOpportunisticReloadActive: Settings.OpportunisticReloadMode
// is Any (not Off), more than one round, a wielder or a manned turret, and no
// OpportunisticReloadDisabled tag.
bool is_opportunistic_reload_active(const World& world, const Thing& gun) {
  // IsTurretOpportunisticReloadActive: a manned turret's gun (or one an
  // autoloader serves, which cannot exist).
  const Thing* turret = gun.ammo_user->turret;
  const bool turret_active = turret != nullptr && as_building(*turret)->mannable.has_value();
  return ce::mag_size(world, gun) > 1 && (ce::wielder(gun) != nullptr || turret_active) &&
         !has_weapon_tag(*gun.def, "OpportunisticReloadDisabled");
}

// JobGiver_CheckReload.DoReloadCheck: the primary gun and, undrafted, the
// carried ones with a magazine; the first whose magazine holds no more than
// TryReloadOn rounds (Settings.OpportunisticReloadMode is Any, so a gun with
// more waits), is not full, and has rounds of the selected kind for a full
// magazine in the inventory (one round when drafted). A drafted pawn reloads
// only its primary, after MinimalTicksAfterFight since its last attack and
// with no hostile pawn it can perceive within SafeDistanceToReload. Every pawn
// has the default loadout (loadouts are player settings), so the loadout's
// ammunition branch (TrackingSatisfied) never runs.
std::optional<ReloadCheck> do_reload_check(World& world, Pawn& pawn) {
  if (!ce::has_inventory(pawn)) return std::nullopt;
  Thing* primary_gun = primary(pawn);
  Thing* tmp = primary_gun != nullptr && ce::has_ammo_user(*primary_gun) ? primary_gun : nullptr;
  if (pawn.drafted) {
    if (tmp == nullptr || !is_opportunistic_reload_active(world, *tmp)) return std::nullopt;
    if (world.tick() - pawn.ai.mind.last_attack_target_tick < kMinimalTicksAfterFight) return std::nullopt;
    for (const Pawn* other : pawn.map->map_pawns().all_pawns_spawned()) {
      if (other->position.in_hor_dist_of(pawn.position, kOpportunisticReloadSafeDistance) &&
          !is_psychologically_invisible(world, *other) && hostile_to(world, *other, pawn)) {
        return std::nullopt;
      }
    }
  }
  std::vector<Thing*> guns;
  if (tmp != nullptr && ce::has_magazine(world, *tmp)) guns.push_back(tmp);
  if (!pawn.drafted) {
    for (Thing* gun : ce::ranged_weapon_list(pawn)) {
      if (ce::has_ammo_user(*gun) && ce::has_magazine(world, *gun)) guns.push_back(gun);
    }
  }
  for (Thing* gun : guns) {
    const ThingDef* ammo_type = ce::selected_ammo(*gun);
    if (ce::cur_mag_count(*gun) > gun->ammo_user->try_reload_on) continue;
    const int magazine_size = ce::mag_size(world, *gun);
    if (ce::cur_mag_count(*gun) < magazine_size) {
      const int required = pawn.drafted ? 1 : magazine_size - ce::cur_mag_count(*gun);
      if (!ce::use_ammo(*gun) || ce::ammo_count_of_def(pawn, *ammo_type) >= required) return ReloadCheck{gun, ammo_type};
    }
  }
  return std::nullopt;
}

// CombatExtended.JobGiver_CheckReload: priority 9.1 for an undrafted pawn
// with a gun to reload; the job unloads the gun (CompAmmoUser.TryUnload),
// selects the round when it differs, and is the gun's reload job
// (TryMakeReloadJob).
class JobGiver_CheckReload final : public ThinkNode_JobGiver {
 public:
  float get_priority(World& world, AiContext&, Pawn& pawn) const override {
    if (!pawn.drafted && do_reload_check(world, pawn).has_value()) return kReloadPriority;
    return 0.0f;
  }

  std::optional<Job> try_give_job(World& world, AiContext& ctx, Pawn& pawn) const override {
    const std::optional<ReloadCheck> check = do_reload_check(world, pawn);
    if (!check) return std::nullopt;
    Thing& gun = *check->gun;
    if (!ce::try_unload(world, gun)) return std::nullopt;
    if (ce::use_ammo(gun) && ce::current_ammo(gun) != check->ammo) ce::set_selected_ammo(world, gun, check->ammo);
    if (!ce::can_make_reload_job(world, gun)) return std::nullopt;
    return make_job(ctx, CeReloadDefs::of(world.pack()).reload_weapon, LocalTarget(ce::holder(gun)), LocalTarget(&gun));
  }

 protected:
  bool overrides_get_priority() const override { return true; }
};

// CombatExtended.JobGiver_DefenderReloadTurret: the closest
// Building_TurretGunCE of TurretTracker within 100 cells the pawn can reach
// (Touch) whose magazine is at most half full or holds another round than
// the selected one (TurretRegistry.ShouldReload) and that it can reload
// (CanReload, emergency); GenClosest.ClosestThingReachable searches the
// tracker's set globally, in its enumeration order, keeping the first of a
// distance.
class JobGiver_DefenderReloadTurret final : public ThinkNode_JobGiver {
 public:
  std::optional<Job> try_give_job(World& world, AiContext& ctx, Pawn& pawn) const override {
    Building* turret = closest_turret_needing_reload(world, pawn);
    if (turret == nullptr) return std::nullopt;
    return make_turret_reload_job(world, ctx, pawn, *turret);
  }

 private:
  static Building* closest_turret_needing_reload(World& world, Pawn& pawn) {
    const std::vector<Building*> turrets = ce::ce_turrets(world);
    // GenClosest.EarlyOutSearch: an empty search set.
    if (turrets.empty()) return nullptr;
    const Map& map = *pawn.map;
    const TraverseParms parms = TraverseParms::for_pawn(world, pawn);
    const float max_squared = kTurretSearchRadius * kTurretSearchRadius;
    float closest = 2.1474836e9f;
    Building* chosen = nullptr;
    for (Building* turret : turrets) {
      if (!turret->spawned) continue;
      const float squared = static_cast<float>((pawn.position - turret->position_held()).length_horizontal_squared());
      if (squared > max_squared || !(squared < closest)) continue;
      if (!map.reachability().can_reach(pawn.position, LocalTarget(turret), PathEndMode::Touch, parms)) continue;
      if (!ce::turret_should_reload(world, *turret, kAmmoReloadThreshold) ||
          !can_reload(world, pawn, *turret, false, true)) {
        continue;
      }
      chosen = turret;
      closest = squared;
    }
    return chosen;
  }
};

// ThinkNode_JobGiver's own fields are report text.
template <class Node>
std::unique_ptr<ThinkNode> plain(ThinkNodeFields& fields, ThinkTreeBuilder&) {
  static_cast<void>(fields.string("reportStringOverride"));
  static_cast<void>(fields.string("crawlingReportStringOverride"));
  return std::make_unique<Node>();
}

}  // namespace

namespace {

// ReachabilityWithinRegion.ThingFromRegionListerReachable.
bool thing_from_region_lister_reachable(const Thing& thing, const Region& region, PathEndMode mode,
                                        const Pawn* traveler, const Map& map) {
  if (mode == PathEndMode::ClosestTouch) mode = resolve_closest_touch_path_mode(traveler, map, thing.position);
  switch (mode) {
    case PathEndMode::Touch:
      return true;
    case PathEndMode::OnCell:
      for (const Cell c : gen_adj::occupied_rect(thing)) {
        if (region_at(c, map) == &region) return true;
      }
      return false;
    case PathEndMode::InteractionCell:
      return region_at(interaction_cell(thing), map) == &region;
    default:
      return false;
  }
}

}  // namespace

// GenClosest.ClosestThingReachable (no custom set, searchRegionsMin 0, global
// search not forced, passable regions, lookInHaulSources by the caller):
// nothing without a spawned thing the request matches (EarlyOutSearch);
// RegionwiseBFSWorker with RegionProcessorClosestThingReachable over the
// first searchRegionsMax regions, 30 when it is not positive (the things of
// each region's lister by distance, reachable within the region, below the
// distance, passing the validator; the search stops after the first region
// that produced one); then, for searchRegionsMax -1 and unless the regions
// ran out first, ClosestThing_Global over the map's matching things with
// reachability. lookInHaulSources also reads the things the region's
// IHaulSource buildings hold (Building_OutfitStand's innerContainer, matched
// by ThingRequest.Accepts and reached through the stand): a colonist skips a
// stand whose HaulSourceEnabled is off (allowRemovingItems, which a fight
// never turns on), any other pawn searches it.
Thing* closest_thing_reachable(const Pawn& pawn, const ThingRequest& request, PathEndMode mode,
                               const TraverseParms& parms, float max_distance,
                               const std::function<bool(Thing&)>& validator, int search_regions_max,
                               bool look_in_haul_sources) {
  const Map& map = *pawn.map;
  const Cell root = pawn.position;
  const std::vector<Thing*>& all = map.lister_things().things_matching(request);
  if (all.empty()) return nullptr;
  const int max_regions = search_regions_max > 0 ? search_regions_max : 30;
  const float max_squared = max_distance * max_distance;
  Thing* found = nullptr;
  int regions_seen = 0;
  if (Region* region = region_at(root, map)) {
    float closest_squared = 9999999.0f;
    breadth_first_traverse(
        *region,
        [&](const Region&, const Region& to) {
          if (!to.allows(parms, false)) return false;
          return max_distance > 5000.0f || to.extents_close.closest_dist_squared_to(root) < max_squared;
        },
        [&](Region& reg) {
          if (should_count_region(reg)) ++regions_seen;
          if (!reg.is_doorway() && !reg.allows(parms, true)) return false;
          // A copy: the validator's path searches do not change the lister,
          // but the region's list is walked by index in the game.
          const std::vector<Thing*> things = reg.lister_things().things_matching(request);
          // RegionProcessorClosestThingReachable.ProcessThing: reached through
          // SpawnedParentOrMe, measured from PositionHeld.
          const auto process = [&](Thing& thing, const Thing& spawned) {
            if (!thing_from_region_lister_reachable(spawned, reg, mode, &pawn, map)) return;
            const float squared = static_cast<float>((thing.position_held() - root).length_horizontal_squared());
            if (squared < closest_squared && squared < max_squared && validator(thing)) {
              found = &thing;
              closest_squared = squared;
            }
          };
          for (Thing* thing : things) process(*thing, *thing);
          if (look_in_haul_sources && !is_colonist(pawn.map->world(), pawn)) {
            for (Thing* building : reg.lister_things().things_in_group(ThingRequestGroup::BuildingArtificial)) {
              const Building* stand = as_building(*building);
              if (stand == nullptr || !stand->outfit_stand.has_value()) continue;
              const std::vector<Thing*> held = stand->outfit_stand->held;
              for (Thing* thing : held) {
                const bool accepted = request.single_def != nullptr ? thing->def == request.single_def
                                                                    : includes(request.group, *thing->def);
                if (accepted) process(*thing, *building);
              }
            }
          }
          return found != nullptr;
        },
        max_regions);
  }
  if (found != nullptr || search_regions_max >= 0 || regions_seen < max_regions) return found;
  // GenClosest.ClosestThing_Global with the reachability validator.
  float closest = 2.1474836e9f;
  const std::vector<Thing*> things = all;
  for (Thing* thing : things) {
    if (!thing->spawned) continue;
    const float squared = static_cast<float>((root - thing->position_held()).length_horizontal_squared());
    if (squared > max_squared || !(squared < closest)) continue;
    if (!map.reachability().can_reach(root, LocalTarget(thing), mode, parms) || !validator(*thing)) continue;
    found = thing;
    closest = squared;
  }
  return found;
}

// ---- JobDriver_Reload -------------------------------------------------------------------

int ce_reload_wait_ticks(const World& world, const Pawn& pawn, const Thing& gun) {
  const stats::CeStatDefOf& stats = stats::CeStatDefOf::of(world.pack());
  float reload_time = ce::ammo_user_props(gun)->reload_time;
  if (const VerbProperties* verb = primary_verb_props_ce(*gun.def);
      verb != nullptr && verb->ce->use_equipment_stat_values) {
    reload_time = world.stats->stat_value(gun, stats.reload_time, true);
  }
  const float factor = world.stats->stat_value(gun, stats.ranged_weapon_reload_factor, true);
  const float speed = world.stats->stat_value(pawn, stats.reload_speed, true);
  return mathf::ceil_to_int(static_cast<float>(ticks::seconds_to_ticks(reload_time)) * factor / speed);
}

bool JobDriver_Reload::has_no_gun_or_ammo() const {
  // The weapon is target B, read each time.
  const Thing* weapon = job().target_b.thing;
  const Thing* primary_now = primary(pawn_);
  if ((reloading_equipment_ && (primary_now == nullptr || primary_now != weapon)) ||
      (reloading_inventory_ && !contains(pawn_.inventory, weapon)) || init_equipment_ != primary_now) {
    return true;
  }
  return !ce::has_and_uses_ammo_or_magazine(world_, *gun_);
}

void JobDriver_Reload::do_reload() {
  ce::load_ammo(world_, *gun_, init_ammo_, true);
  if (!(ce::ammo_user_props(*gun_)->reload_one_at_a_time || ce::full_magazine(world_, *gun_))) {
    while (!ce::full_magazine(world_, *gun_) &&
           (init_ammo_ = ce::try_find_ammo_in_inventory(world_, *gun_)) != nullptr) {
      ce::load_ammo(world_, *gun_, init_ammo_);
    }
  }
}

std::vector<std::unique_ptr<Toil>> JobDriver_Reload::make_new_toils() {
  const CeReloadDefs& defs = CeReloadDefs::of(world_.pack());
  Thing* holder = job().target_a.thing;
  Thing* weapon = job().target_b.thing;
  // The game logs each of these and yields a null toil, on which
  // JobDriver.SetupToils raises the NullReferenceException its catch takes.
  // A reload queued before the gun left the pawn's hands starts this way
  // (CheckForStateChange drops it when Manipulation is lost).
  const auto null_toil = [this](const std::string& why) {
    return GameNullReference("JobDriver.SetupToils of the reload of " + describe(pawn_) + ", " + why);
  };
  if (holder == nullptr || as_pawn(*holder) == nullptr) throw null_toil("without a pawn in target A");
  if (weapon == nullptr) throw null_toil("without a weapon in target B");
  if (!ce::has_ammo_user(*weapon)) throw null_toil("whose " + describe(*weapon) + " has no CompAmmoUser");
  if (holder != &pawn_) throw null_toil("whose target A is " + describe(*holder));
  gun_ = weapon;
  reloading_inventory_ = contains(pawn_.inventory, weapon);
  reloading_equipment_ = primary(pawn_) == weapon;
  if (!reloading_inventory_ && !reloading_equipment_) throw null_toil("which holds no " + describe(*weapon));
  if (reloading_inventory_ && reloading_equipment_) {
    throw null_toil("whose " + describe(*weapon) + " is both equipped and carried");
  }
  init_equipment_ = primary(pawn_);
  if (ce::use_ammo(*gun_)) {
    // The next round is chosen before the wait so its reload time is known,
    // and the job fails once no round is left.
    init_ammo_ = ce::try_find_ammo_in_inventory(world_, *gun_);
    add_fail_condition([this] {
      init_ammo_ = ce::try_find_ammo_in_inventory(world_, *gun_);
      return init_ammo_ == nullptr;
    });
  }
  add_end_condition(fail_on_despawned_or_null(*this, TargetIndex::A));
  const MentalStateDef* state = pawn_.mental_state_def();
  if (state != &defs.berserk && state != &defs.berserk_mechanoid) {
    add_end_condition(fail_on_mental_state(*this, TargetIndex::A, defs.scaria));
  }
  add_end_condition(fail_on_destroyed_or_null(*this, TargetIndex::B));
  add_fail_condition([this] { return has_no_gun_or_ammo(); });
  // The reloading mote is drawing.

  auto wait = std::make_unique<Toil>("MakeNewToils");
  wait->init_action = [this] { stop_path(world_, pawn_); };
  wait->default_complete_mode = ToilCompleteMode::Delay;
  wait->default_duration = ce_reload_wait_ticks(world_, pawn_, *gun_);
  // The pre-tick action drops casings (GunDrawExtension), drawing.
  const Toil* wait_toil = wait.get();

  auto reload = std::make_unique<Toil>("MakeNewToils");
  reload->add_finish_action([this] { do_reload(); });

  std::vector<std::unique_ptr<Toil>> toils;
  toils.push_back(std::move(wait));
  toils.push_back(std::move(reload));
  // A gun that reloads one round at a time waits again while it has room
  // and a round.
  toils.push_back(toils::jump_if(*this, wait_toil, [this] {
    if (!ce::ammo_user_props(*gun_)->reload_one_at_a_time) return false;
    if (ce::cur_mag_count(*gun_) >= ce::mag_size(world_, *gun_)) return false;
    if (!ce::use_ammo(*gun_)) return true;
    init_ammo_ = ce::try_find_ammo_in_inventory(world_, *gun_);
    return init_ammo_ != nullptr;
  }));
  auto continue_toil = std::make_unique<Toil>("MakeNewToils");
  continue_toil->default_complete_mode = ToilCompleteMode::Instant;
  toils.push_back(std::move(continue_toil));
  return toils;
}

// ---- JobDriver_EquipFromInventory --------------------------------------------------------

std::vector<std::unique_ptr<Toil>> JobDriver_EquipFromInventory::make_new_toils() {
  add_end_condition(fail_on_destroyed_or_null(*this, TargetIndex::A));
  std::vector<std::unique_ptr<Toil>> toils;
  auto wait = toils::wait(*this, 5);
  wait->add_fail_condition([this] { return !contains(pawn_.inventory, job().target_a.thing); });
  toils.push_back(std::move(wait));
  toils.push_back(toils::do_action([this] {
    Thing& weapon = *job().target_a.thing;
    ce::try_switch_to_weapon(world_, pawn_, weapon, false);
    end_job_with(contains(pawn_.equipment, &weapon) ? JobCondition::Succeeded : JobCondition::Incompletable);
  }));
  return toils;
}

// ---- JobDriver_ReloadTurret --------------------------------------------------------------

bool JobDriver_ReloadTurret::try_make_pre_toil_reservations(bool) {
  // pawn.Reserve of the turret and of the rounds (job.count of them): the
  // physical reservations are left out, so both hold.
  const Thing* target = job().target_a.thing;
  const Building* turret = target != nullptr ? as_building(*target) : nullptr;
  const Thing* gun = turret != nullptr ? ce::turret_ammo_gun(*turret) : nullptr;
  if (gun == nullptr) {
    throw std::logic_error(describe(pawn_) + "'s turret reload job targets a thing without CompAmmoUser");
  }
  if (!ce::use_ammo(*gun)) return true;
  // The game logs a message for a job without rounds.
  return job().target_b.thing != nullptr;
}

void JobDriver_ReloadTurret::require_supported() const {
  const Thing* target = job().target_a.thing;
  const Building* turret = target != nullptr ? as_building(*target) : nullptr;
  const Thing* gun = turret != nullptr ? ce::turret_ammo_gun(*turret) : nullptr;
  // JobDriver_ReloadTurret.TryFindAmmo, the jump of a turret gun that loads
  // one round at a time, moves a round from the inventory into the hands;
  // no turret gun of the pack loads one round at a time.
  if (gun != nullptr && ce::ammo_user_props(*gun)->reload_one_at_a_time) {
    throw std::logic_error(describe(*turret) + ": reloading a turret gun one round at a time "
                                               "(JobDriver_ReloadTurret.TryFindAmmo) is not ported");
  }
}

std::vector<std::unique_ptr<Toil>> JobDriver_ReloadTurret::make_new_toils() {
  Thing* target = job().target_a.thing;
  Building* turret = target != nullptr ? as_building(*target) : nullptr;
  // The game logs each of these and yields a null toil. TryMakePreToilReservations
  // refuses each first, so StartJob never reaches them.
  if (turret == nullptr || !turret->turret.has_value()) {
    throw std::logic_error(describe(pawn_) + "'s turret reload job needs a Building_TurretGunCE in target A");
  }
  Thing* gun = ce::turret_ammo_gun(*turret);
  if (gun == nullptr) throw std::logic_error(describe(*turret) + " is missing its CompAmmoUser");
  const bool use_ammo = ce::use_ammo(*gun);
  Thing* ammo = job().target_b.thing;
  if (use_ammo && (ammo == nullptr || ammo->def->ammo == nullptr)) {
    throw std::logic_error(describe(pawn_) + "'s turret reload job needs rounds in target B");
  }

  add_end_condition([this] {
    return pawn_.downed() || pawn_.dead() || pawn_.in_mental_state() || combat::is_burning(pawn_)
               ? JobCondition::Incompletable
               : JobCondition::Ongoing;
  });
  // FailOnIncapable(Manipulation).
  add_end_condition([this] {
    return health::capable_of(world_, pawn_, CeReloadDefs::of(world_.pack()).manipulation) ? JobCondition::Ongoing
                                                                                           : JobCondition::Incompletable;
  });
  // FailOnDestroyedOrNull, and for a player pawn FailOnDestroyedNullOrForbidden
  // (FailOnForbidden does nothing for another).
  add_end_condition(fail_on_destroyed_or_null(*this, TargetIndex::A));
  add_end_condition(fail_on_forbidden(*this, TargetIndex::A));
  // Someone else filled the magazine meanwhile.
  add_fail_condition([this, gun] { return ce::missing_to_full_magazine(world_, *gun) == 0; });

  std::vector<std::unique_ptr<Toil>> toils;
  if (use_ammo && std::ranges::find(pawn_.inventory, ammo) != pawn_.inventory.end()) {
    toils.push_back(toils::take_item_from_inventory_to_carrier(*this, TargetIndex::B));
  } else if (use_ammo) {
    // FailOnBurningImmobile(B) on both toils, then for an AmmoThing its
    // IsCookingOff. A pawn not of the player marks the rounds forbidden;
    // FailOnDestroyedOrNull(B) on both, and for a player pawn FailOnForbidden(B).
    const auto burning_immobile = [this] {
      const Thing* thing = job().target_b.thing;
      return thing != nullptr && combat::is_burning(*thing) ? JobCondition::Incompletable : JobCondition::Ongoing;
    };
    const auto cooking_off = [this] {
      const Thing* thing = job().target_b.thing;
      return thing != nullptr && combat::ce::is_cooking_off(*thing) ? JobCondition::Incompletable
                                                                     : JobCondition::Ongoing;
    };
    if (!is_player_faction(world_, pawn_.faction)) set_forbidden(*ammo, true);
    auto go = toils::goto_cell(*this, ammo->position, PathEndMode::Touch);
    go->add_end_condition(burning_immobile);
    go->add_end_condition(cooking_off);
    go->add_end_condition(fail_on_destroyed_or_null(*this, TargetIndex::B));
    go->add_end_condition(fail_on_forbidden(*this, TargetIndex::B));
    auto carry = toils::start_carry_thing(*this, TargetIndex::B);
    carry->add_end_condition(burning_immobile);
    carry->add_end_condition(cooking_off);
    carry->add_end_condition(fail_on_destroyed_or_null(*this, TargetIndex::B));
    carry->add_end_condition(fail_on_forbidden(*this, TargetIndex::B));
    toils.push_back(std::move(go));
    toils.push_back(std::move(carry));
  }
  // Thing.InteractionCell is a cell, never null, so the pawn walks onto it.
  toils.push_back(toils::goto_cell(*this, interaction_cell(*turret), PathEndMode::OnCell));
  add_finish_action([turret](JobCondition) { ce::set_turret_reloading(*turret, false); });

  auto wait = std::make_unique<Toil>("MakeNewToils");
  wait->init_action = [this, turret, gun] {
    ce::set_turret_reloading(*turret, true);
    stop_path(world_, pawn_);
    // The mote is drawing. Turrets keep the rounds of the same kind
    // (to support very large magazines) and unload other kinds.
    const Thing* carried = job().target_b.thing;
    if (ce::current_ammo(*gun) != (carried != nullptr ? carried->def : nullptr)) ce::try_unload(world_, *gun);
  };
  wait->default_complete_mode = ToilCompleteMode::Delay;
  const float speed =
      world_.stats->stat_value(pawn_, stats::CeStatDefOf::of(world_.pack()).reload_speed, true);
  wait->default_duration =
      mathf::ceil_to_int(static_cast<float>(ticks::seconds_to_ticks(ce::reload_time(*gun))) / speed);
  const Toil* wait_toil = wait.get();
  toils.push_back(std::move(wait));

  auto reload = std::make_unique<Toil>("MakeNewToils");
  reload->default_complete_mode = ToilCompleteMode::Instant;
  reload->init_action = [this, turret, gun] {
    ce::load_ammo(world_, *gun, job().target_b.thing);
    ce::set_turret_reloading(*turret, false);
  };
  toils.push_back(std::move(reload));
  // The jump back for a gun that loads one round at a time; require_supported
  // refuses those, so it never jumps.
  toils.push_back(toils::jump_if(*this, wait_toil, [gun] { return ce::ammo_user_props(*gun)->reload_one_at_a_time; }));
  return toils;
}

bool ce_can_reload_turret(World& world, Pawn& pawn, Building& turret) {
  return can_reload(world, pawn, turret, false, false);
}

// ---- Hooks and the hostility response postfix ------------------------------------------

void ai_on_ce_start_reload_job(World& world, AiContext& ctx, Pawn& pawn, Thing& weapon) {
  if (weapon.ammo_user && weapon.ammo_user->turret != nullptr) {
    Building& turret = *as_building(*weapon.ammo_user->turret);
    if (pawn.ai.cur_job && pawn.ai.cur_job->def->def_name == "ReloadTurret") return;
    if (!ce_can_reload_turret(world, pawn, turret)) return;
    if (auto reload = make_turret_reload_job(world, ctx, pawn, turret)) {
      StartJobParams params;
      params.resume_cur_job_afterwards = true;
      start_job(world, ctx, pawn, std::move(*reload), params);
    }
    return;
  }
  const CeReloadDefs& defs = CeReloadDefs::of(world.pack());
  Job job = make_job(ctx, defs.reload_weapon, LocalTarget(&pawn), LocalTarget(&weapon));
  job.player_forced = true;
  StartJobParams params;
  params.last_job_end_condition = JobCondition::InterruptForced;
  params.resume_cur_job_afterwards = !(pawn.ai.cur_job.has_value() && pawn.ai.cur_job->def == job.def);
  params.cancel_busy_stances = true;
  start_job(world, ctx, pawn, std::move(job), params);
}

void ai_on_ce_start_equip_from_inventory_job(World& world, AiContext& ctx, Pawn& pawn, Thing& weapon) {
  Job job = make_job(ctx, CeReloadDefs::of(world.pack()).equip_from_inventory, LocalTarget(&weapon));
  StartJobParams params;
  params.last_job_end_condition = JobCondition::InterruptForced;
  params.resume_cur_job_afterwards = true;
  start_job(world, ctx, pawn, std::move(job), params);
}

void ai_on_ce_suspend_current_job(World& world, AiContext& ctx, Pawn& pawn) {
  suspend_current_job(world, ctx, pawn, JobCondition::InterruptForced);
}

void ce_attack_nearby_enemy_job_postfix(World& world, AiContext& ctx, Pawn& pawn, std::optional<Job>& job) {
  const CeReloadDefs& defs = CeReloadDefs::of(world.pack());
  if (!job.has_value() || job->def != &defs.attack_static) return;
  Thing* gun = primary(pawn);
  if (gun == nullptr || !ce::has_ammo_user(*gun) || ce::can_be_fired_now(world, *gun)) return;
  const LocalTarget target = job->target_a;
  if (ce::has_ammo(world, *gun) && !ce::on_tactical_job(pawn)) {
    job = make_job(ctx, defs.reload_weapon, LocalTarget(&pawn), LocalTarget(gun));
  } else {
    job = make_job(ctx, defs.attack_melee, target);
  }
}

void add_ce_reload_job_giver_factories(std::map<std::string, ThinkNodeFactory, std::less<>>& table) {
  table["JobGiver_CheckReload"] = &plain<JobGiver_CheckReload>;
  table["JobGiver_DefenderReloadTurret"] = &plain<JobGiver_DefenderReloadTurret>;
}

}  // namespace rwsim
