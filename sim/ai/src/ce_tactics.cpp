// Combat Extended's tactical AI (ai/ce_tactics.hpp): CombatExtended.CompTacticalManager
// with CombatExtended.AI.CompOpportunisticSwitch, CompTend, CompReload,
// CompGasMask, CompUrgentWeaponPickup and CompFireSelection, AI_Utility's
// FindAttackedClusterCenter and HiddingBehindCover, and the tactical job
// drivers (JobDriver_AttackOpportunistic with Toils_CombatCE).

#include "rwsim/ai/ce_tactics.hpp"

#include <algorithm>
#include <functional>
#include <string_view>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "rwsim/ai/ai_context.hpp"
#include "rwsim/ai/job_drivers.hpp"
#include "rwsim/ai/job_tracker.hpp"
#include "rwsim/ai/pawn_util.hpp"
#include "rwsim/ai/suppression.hpp"
#include "rwsim/ai/think_tree.hpp"
#include "rwsim/ai/toils.hpp"
#include "rwsim/combat/ce_ammo.hpp"
#include "rwsim/combat/ce_bipod.hpp"
#include "rwsim/combat/ce_fire_modes.hpp"
#include "rwsim/combat/ce_suppression.hpp"
#include "rwsim/combat/combat.hpp"
#include "rwsim/combat/equipment.hpp"
#include "rwsim/combat/fire.hpp"
#include "rwsim/core/ticks.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/ce_comp_properties.hpp"
#include "rwsim/data/ce_defs.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/hediff_defs.hpp"
#include "rwsim/data/job_defs.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/stat_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/sight/gen_sight.hpp"
#include "rwsim/stats/ce_stat_def_of.hpp"
#include "rwsim/world/faction.hpp"
#include "rwsim/world/gen_grid.hpp"
#include "rwsim/world/hostility.hpp"
#include "rwsim/world/invisibility.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/reachability.hpp"
#include "rwsim/world/path_follower.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/stat_source.hpp"
#include "rwsim/world/thing_class.hpp"
#include "rwsim/world/thing_lifecycle.hpp"
#include "rwsim/world/things_tracker.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim {

namespace ce = combat::ce;

namespace {

// The defs CE's tactical AI compares against (CE_JobDefOf, CE_StatDefOf,
// PawnCapacityDefOf), resolved once per pack and asked for under the Combat
// Extended ruleset only.
struct CeTacticsDefs {
  explicit CeTacticsDefs(const DataPack& pack)
      : opportunistic_attack(pack.get<JobDef>("OpportunisticAttack")),
        equip_from_inventory(pack.get<JobDef>("EquipFromInventory")),
        reload_weapon(pack.get<JobDef>("ReloadWeapon")),
        tend_self(pack.get<JobDef>("TendSelf")),
        take_inventory(pack.get<JobDef>("TakeInventory")),
        equip(pack.get<JobDef>("Equip")),
        set_up_bipod(pack.get<JobDef>("JobDef_SetUpBipod")),
        night_vision_efficiency(pack.get<StatDef>("NightVisionEfficiency")),
        manipulation(pack.get<PawnCapacityDef>("Manipulation")) {}
  static const CeTacticsDefs& of(const DataPack& pack) { return pack.derived<CeTacticsDefs>(); }

  const JobDef& opportunistic_attack;
  const JobDef& equip_from_inventory;
  const JobDef& reload_weapon;
  const JobDef& tend_self;
  const JobDef& take_inventory;
  const JobDef& equip;
  const JobDef& set_up_bipod;
  const StatDef& night_vision_efficiency;
  const PawnCapacityDef& manipulation;
};

// CompTend's cooldowns (COOLDOWN_TEND_JOB, COOLDOWN_TEND_JOB_CHECK) and its
// bleeding limit (BLEEDRATE_MAX_TICKS), and the radius it looks for
// exposed enemies in.
constexpr int kCooldownTendJob = 600;
constexpr int kCooldownTendJobCheck = 1200;
constexpr int kBleedRateMaxTicks = 40000;
constexpr float kTendEnemyRadius = 35.0f;
// CompUrgentWeaponPickup's cooldowns (BULLETIMPACT_COOLDOWN,
// PRIMARY_OPTIMIZE_COOLDOWN) and its search radius.
constexpr int kBulletImpactCooldown = 800;
constexpr int kPrimaryOptimizeCooldown = 1500;
constexpr float kUrgentPickupRadius = 15.0f;
// CompGasMask: GASMASK_TAG, SMOKE_TICKS_OFFSET and LONG_GAS_TICKS_OFFSET.
constexpr std::string_view kGasMaskTag = "GasMask";
constexpr int kSmokeTicksOffset = 800;
constexpr int kLongGasTicksOffset = 3500;

// CompOpportunisticSwitch's cooldowns: COOLDOWN_OPPORTUNISTIC_TICKS,
// COOLDOWN_TICKS and COOLDOWN_FACTION_TICKS.
constexpr int kCooldownOpportunisticTicks = 1400;
constexpr int kCooldownTicks = 2000;
constexpr int kCooldownFactionTicks = 600;
// GenTicks.TickRareInterval: how long CE's comps keep a NightVisionEfficiency
// read.
constexpr int kTickRareInterval = 250;
// The distance beyond which CompOpportunisticSwitch's targets are worth a
// grenade (TargetingPawns, TargetingTurrets), and the chance it throws one
// at a closer target or a thing.
constexpr float kAoeTargetDistance = 8.0f;
constexpr float kAoeChance = 0.1f;
// TryFlare's FindAttackedClusterCenter radius.
constexpr float kFlareClusterRadius = 8.0f;

CeTacticsState& tactics_of(Pawn& pawn) {
  if (!pawn.ai.ce_tactics.has_value()) throw std::logic_error(describe(pawn) + " has no CompTacticalManager");
  return *pawn.ai.ce_tactics;
}

// The comps CE runs for the game's AI only (CompFireSelection.ShouldRun,
// CompOpportunisticSwitch.ShouldRun, the IsPlayerSafe guards of CompTend,
// CompGasMask and CompUrgentWeaponPickup) leave a pawn a controller drives to
// its controller, as they leave the player's pawns to the player.
bool runs_for_game_ai(World& world, AiContext& ctx, Pawn& pawn) {
  if (of_player(world, pawn)) return false;
  return ctx.trees == nullptr || !ctx.trees->externally_driven(world, ctx, pawn);
}

// NightVisionEfficiency as CompFireSelection and CompOpportunisticSwitch keep
// it: read again when never read or older than TickRareInterval.
float cached_night_vision(World& world, Pawn& pawn, float& value, int& age) {
  if (value == -1.0f || world.tick() - age > kTickRareInterval) {
    value = world.stats->stat_value(pawn, CeTacticsDefs::of(world.pack()).night_vision_efficiency, true);
    age = world.tick();
  }
  return value;
}

Thing* verb_equipment(World& world, Pawn& pawn, VerbRef verb) {
  const std::optional<combat::VerbInfo> info = combat::verb_info(world, pawn, verb, LocalTarget::invalid());
  if (!info) throw std::logic_error(describe(pawn) + "'s tactical checks got a verb that does not resolve");
  return const_cast<Thing*>(info->equipment_source);
}

StartJobParams interrupt_forced() {
  StartJobParams params;
  params.last_job_end_condition = JobCondition::InterruptForced;
  return params;
}

// ---- AI_Utility --------------------------------------------------------------------------

// AI_Utility.FindAttackedClusterCenter: from the target cell, each hostile
// pawn within radius * 1.8 of it (GenClosest.HostilesInRange: the
// ThingsTracker's pawns whose faction is hostile to the attacker's, in its
// order) moves the centre to the midpoint (each coordinate truncated) when
// the midpoint is within the verb's range of the attacker and passes the
// predicate.
Cell find_attacked_cluster_center(World& world, const Pawn& attacker, Cell target_pos, float verb_range, float radius,
                                  const std::function<bool(Cell)>& predicate) {
  const ThingsTracker* tracker = world.map().things_tracker();
  if (tracker == nullptr) throw std::logic_error("Combat Extended's tactical AI needs the map's ThingsTracker");
  const Faction* faction = world.find_faction(attacker.faction);
  Cell center = target_pos;
  for (Thing* thing : tracker->pawns_in_range_of(target_pos, radius * 1.8f)) {
    const Faction* other = world.find_faction(thing->faction);
    if (other == nullptr || !hostile_to(other, faction)) continue;
    const Cell node = thing->position;
    // IntVec3's y is 0 on a map.
    const Cell centroid{static_cast<int>((static_cast<float>(center.x) + static_cast<float>(node.x)) / 2.0f),
                        static_cast<int>((static_cast<float>(center.z) + static_cast<float>(node.z)) / 2.0f)};
    if (verb_range >= centroid.distance_to(attacker.position) && predicate(centroid)) center = centroid;
  }
  return center;
}

// ---- CompOpportunisticSwitch ------------------------------------------------------------

bool flared_recently(const World& world, const CeTacticsState& tactics) {
  return tactics.last_flared != -1 && world.tick() - tactics.last_flared < kCooldownTicks;
}

bool flared_recently_by_faction(const World& world, const AiContext& ctx, const Pawn& pawn) {
  if (pawn.faction == kNoFaction) return false;
  for (const auto& [faction, tick] : ctx.ce_faction_last_flare) {
    if (faction == pawn.faction) return world.tick() - tick < kCooldownFactionTicks;
  }
  return false;
}

bool used_aoe_weapon_recently(const World& world, const CeTacticsState& tactics) {
  return tactics.last_used_aoe_weapon != -1 && world.tick() - tactics.last_used_aoe_weapon < kCooldownTicks;
}

void start_opportunistic_attack(World& world, AiContext& ctx, Pawn& pawn, Thing& weapon, LocalTarget target,
                                bool cancel_busy_stances) {
  Job job = make_job(ctx, CeTacticsDefs::of(world.pack()).opportunistic_attack, LocalTarget(&weapon), target);
  job.max_num_static_attacks = 1;
  StartJobParams params = interrupt_forced();
  params.cancel_busy_stances = cancel_busy_stances;
  start_job(world, ctx, pawn, std::move(job), params);
}

// CompOpportunisticSwitch.TryFlare.
bool try_flare(World& world, AiContext& ctx, Pawn& pawn, Thing* equipment, LocalTarget cast_target) {
  CeTacticsState& tactics = tactics_of(pawn);
  if (!flared_recently(world, tactics) && !flared_recently_by_faction(world, ctx, pawn)) {
    const float night_vision =
        cached_night_vision(world, pawn, tactics.switch_night_vision, tactics.switch_night_vision_age);
    if (!ce::visibility_good_at(world, pawn, cast_target.cell_of(), night_vision)) {
      Thing* flare_gun = nullptr;
      if (!(equipment != nullptr && ce::is_illumination_device(*equipment->def))) {
        flare_gun = ce::try_find_flare(world, pawn, true);
      }
      if (flare_gun != nullptr) {
        float range = -std::numeric_limits<float>::infinity();
        for (const VerbProperties& verb : flare_gun->def->verbs) range = mathf::max(range, verb.range);
        const VerbProperties* next_verb = nullptr;
        for (const VerbProperties& verb : flare_gun->def->verbs) {
          if (!verb.is_melee_attack()) {
            next_verb = &verb;
            break;
          }
        }
        if (next_verb == nullptr) {
          throw std::logic_error(describe(*flare_gun) + " has no ranged verb (Enumerable.First)");
        }
        if (range >= cast_target.cell_of().distance_to(pawn.position)) {
          tactics.last_opportunistic_switch = world.tick();
          const Map& map = world.map();
          const auto open_to_flare = [&](Cell pos) {
            return !next_verb->require_line_of_sight || !gen_grid::roofed(pos, map);
          };
          const Cell target_pos = find_attacked_cluster_center(world, pawn, cast_target.cell_of(), range,
                                                               kFlareClusterRadius, open_to_flare);
          start_opportunistic_attack(world, ctx, pawn, *flare_gun,
                                     LocalTarget(target_pos.is_valid() ? target_pos : cast_target.cell_of()), true);
          return true;
        }
      }
    }
  }
  if (equipment != nullptr && ce::is_illumination_device(*equipment->def) && !ce::on_tactical_job(pawn)) {
    if (Thing* weapon = ce::try_find_viable_weapon(world, pawn, false)) {
      const JobDef& equip = CeTacticsDefs::of(world.pack()).equip_from_inventory;
      start_job(world, ctx, pawn, make_job(ctx, equip, LocalTarget(weapon)), interrupt_forced());
      return true;
    }
  }
  return false;
}

// CompOpportunisticSwitch.TryUseAOE.
bool try_use_aoe(World& world, AiContext& ctx, Pawn& pawn, Thing* equipment, LocalTarget cast_target) {
  CeTacticsState& tactics = tactics_of(pawn);
  if (used_aoe_weapon_recently(world, tactics) || (equipment != nullptr && ce::is_aoe_weapon(*equipment->def))) {
    return false;
  }
  const float distance = cast_target.cell_of().distance_to(pawn.position);
  if (!cast_target.has_thing()) return false;
  Thing& thing = *cast_target.thing;
  // TargetingPawns, then TargetingTurrets, then the chance, which is drawn
  // only when neither holds.
  const bool worth = (as_pawn(thing) != nullptr && distance > kAoeTargetDistance) ||
                     (is_a(thing, "Building_Turret") && distance > kAoeTargetDistance) ||
                     pawn_rand(world, pawn).chance(kAoeChance);
  if (!worth) return false;
  // The weapon must reach three cells past the target with one of its verbs.
  const auto reaches_past = [distance](const Thing& gun) {
    return std::ranges::any_of(gun.def->verbs,
                               [distance](const VerbProperties& verb) { return verb.range >= distance + 3.0f; });
  };
  Thing* weapon = ce::try_find_random_aoe_weapon(world, pawn, pawn_rand(world, pawn), true, reaches_past);
  if (weapon == nullptr) return false;
  tactics.last_opportunistic_switch = world.tick();
  start_opportunistic_attack(world, ctx, pawn, *weapon, LocalTarget(&thing), false);
  return true;
}

// CompOpportunisticSwitch.StartCastChecks.
bool opportunistic_switch_start_cast_checks(World& world, AiContext& ctx, Pawn& pawn, Thing* equipment,
                                            LocalTarget cast_target) {
  if (!runs_for_game_ai(world, ctx, pawn)) return true;
  const CeTacticsState& tactics = tactics_of(pawn);
  if (world.tick() - tactics.last_opportunistic_switch < kCooldownOpportunisticTicks) return true;
  if (try_flare(world, ctx, pawn, equipment, cast_target)) return false;
  if (try_use_aoe(world, ctx, pawn, equipment, cast_target)) return false;
  return true;
}

// CompOpportunisticSwitch.OnStartCastSuccess, which every pawn's comp runs.
void opportunistic_switch_on_start_cast_success(World& world, AiContext& ctx, Pawn& pawn, Thing* equipment) {
  CeTacticsState& tactics = tactics_of(pawn);
  if (equipment == nullptr) return;
  if (ce::is_illumination_device(*equipment->def)) {
    tactics.last_flared = world.tick();
    if (pawn.faction != kNoFaction) {
      auto it = std::ranges::find_if(ctx.ce_faction_last_flare, [&](const std::pair<FactionId, int>& entry) {
        return entry.first == pawn.faction;
      });
      if (it == ctx.ce_faction_last_flare.end()) {
        ctx.ce_faction_last_flare.emplace_back(pawn.faction, tactics.last_flared);
      } else {
        it->second = tactics.last_flared;
      }
    }
  }
  if (ce::is_aoe_weapon(*equipment->def)) tactics.last_used_aoe_weapon = world.tick();
}

// ---- CompReload ----------------------------------------------------------------------------

// CompReload.StartCastChecks: a gun with a magazine and no rounds in it does
// not start the cast: out of rounds altogether, the pawn's current weapon
// gives way to the next viable one (through an EquipFromInventory job, area
// weapons allowed to a pawn that is not the player's) or is put away;
// otherwise CompAmmoUser.TryStartReload starts its reload.
bool reload_start_cast_checks(World& world, Pawn& pawn, Thing* equipment) {
  if (equipment == nullptr || !ce::has_ammo_user(*equipment) || !ce::has_magazine(world, *equipment) ||
      ce::cur_mag_count(*equipment) > 0) {
    return true;
  }
  if (equipment == primary(pawn) && ce::use_ammo(*equipment) && !ce::has_ammo(world, *equipment)) {
    // SelPawn.Faction.IsPlayer: a pawn without a faction reads null.
    const Faction* faction = world.find_faction(pawn.faction);
    if (faction == nullptr) {
      throw std::logic_error("CompReload.StartCastChecks for " + describe(pawn) +
                             ", which has no faction (the game's NullReferenceException)");
    }
    ce::switch_to_next_viable_weapon(world, pawn, true, !is_player(*faction), false);
    return false;
  }
  ce::try_start_reload(world, *equipment);
  return false;
}

// ---- CompFireSelection ----------------------------------------------------------------------

// CompFireSelection.OnStartCastSuccess: for the game's AI, a weapon with
// CompFireModes takes the modes OptimizeModes picks for the targets
// StartCastChecks kept, which are then forgotten.
void fire_selection_on_start_cast_success(World& world, AiContext& ctx, Pawn& pawn, VerbRef verb, Thing* equipment) {
  CeTacticsState& tactics = tactics_of(pawn);
  if (!runs_for_game_ai(world, ctx, pawn)) return;
  if (equipment != nullptr && equipment->fire_modes.has_value() && tactics.cast_targ.has_value() &&
      tactics.dest_targ.has_value()) {
    ce::optimize_modes(world, pawn, verb, *tactics.cast_targ, [&world, &pawn, &tactics] {
      return cached_night_vision(world, pawn, tactics.fire_selection_night_vision,
                                 tactics.fire_selection_night_vision_age);
    });
  }
  tactics.cast_targ.reset();
  tactics.dest_targ.reset();
}

// ---- CompTacticalManager.TryStartCastChecks ---------------------------------------------------

// AllChecksPassed: each comp's StartCastChecks in order; CompTend, CompGasMask
// and CompUrgentWeaponPickup pass.
bool all_checks_passed(World& world, AiContext& ctx, Pawn& pawn, Thing* equipment, LocalTarget cast_target,
                       LocalTarget destination) {
  if (!opportunistic_switch_start_cast_checks(world, ctx, pawn, equipment, cast_target)) return false;
  if (!reload_start_cast_checks(world, pawn, equipment)) return false;
  // CompFireSelection.StartCastChecks keeps the targets.
  CeTacticsState& tactics = tactics_of(pawn);
  tactics.cast_targ = cast_target;
  tactics.dest_targ = destination;
  return true;
}

// ---- CompTend ---------------------------------------------------------------------------

// AI_Utility.HiddingBehindCover: a partial cover (CoverGrid) on the line of
// sight from the pawn to the cell a quarter of the way to the target (each
// coordinate truncated).
bool hiding_behind_cover(const World& world, const Pawn& pawn, LocalTarget target_facing) {
  const Cell start = pawn.position;
  const Cell end = target_facing.cell_of();
  const Cell quarter{static_cast<int>(static_cast<float>(start.x * 3 + end.x) / 4.0f),
                     static_cast<int>(static_cast<float>(start.z * 3 + end.z) / 4.0f)};
  const Map& map = world.map();
  for (const Cell cell : gen_sight::points_on_line_of_sight(start, quarter)) {
    const Thing* cover = gen_grid::get_cover(cell, map);
    if (cover != nullptr && cover->def->fillage() == FillCategory::Partial) return true;
  }
  return false;
}

// CompTend.TryGiveTacticalJob: a bleeding humanlike of the game's AI that
// can tend (Manipulation, Caring) and would die of the bleeding within 40000
// ticks runs for cover while an enemy within 35 cells sees it past its cover
// (GetRunForCoverJob, checked again after 600 ticks), else tends itself
// (TendSelf, endAfterTendedOnce false); tends at most every 600 ticks and
// checks at most every 1200.
std::optional<Job> tend_tactical_job(World& world, AiContext& ctx, Pawn& pawn) {
  if (!runs_for_game_ai(world, ctx, pawn)) return std::nullopt;
  CeTacticsState& tactics = tactics_of(pawn);
  const CeTacticsDefs& defs = CeTacticsDefs::of(world.pack());
  const int now = world.tick();
  if (now - tactics.last_tend_job_at < kCooldownTendJob ||
      now - tactics.last_tend_job_checked_at < kCooldownTendJobCheck || cur_job_def(pawn) == &defs.tend_self) {
    return std::nullopt;
  }
  if (!humanlike(pawn) || !health::has_hediffs_needing_tend(pawn) ||
      !health::capable_of(world, pawn, defs.manipulation) ||
      health::ticks_until_death_due_to_blood_loss(pawn) > kBleedRateMaxTicks ||
      work_tag_is_disabled(pawn, WorkTags::Caring)) {
    tactics.last_tend_job_checked_at = now;
    return std::nullopt;
  }
  const ThingsTracker* tracker = world.map().things_tracker();
  if (tracker == nullptr) throw std::logic_error("Combat Extended's tactical AI needs the map's ThingsTracker");
  for (Thing* thing : tracker->pawns_in_range_of(pawn.position, kTendEnemyRadius)) {
    if (!hostile_to(world, *thing, pawn) || hiding_behind_cover(world, pawn, LocalTarget(thing))) continue;
    tactics.last_tend_job_checked_at = now - kCooldownTendJobCheck / 2;
    return get_run_for_cover_job(world, ctx, pawn);
  }
  tactics.last_tend_job_at = now;
  Job job = make_job(ctx, defs.tend_self, LocalTarget(&pawn));
  job.end_after_tended_once = false;
  return job;
}

// ---- CompGasMask -------------------------------------------------------------------------

bool is_gas_mask(const Thing& thing) {
  return thing.def->apparel.has_value() &&
         std::ranges::find(thing.def->apparel->tags, kGasMaskTag) != thing.def->apparel->tags.end();
}

// CompGasMask.WearMask: the first apparel of the inventory tagged GasMask is
// worn.
void wear_mask(World& world, Pawn& pawn) {
  for (Thing* thing : pawn.inventory) {
    if (!is_gas_mask(*thing)) continue;
    ce::wear_from_inventory(world, pawn, *thing);
    tactics_of(pawn).mask_equiped = true;
    return;
  }
}

// CompGasMask.RemoveMask: the first worn apparel tagged GasMask goes back to
// the inventory.
void remove_mask(World& world, Pawn& pawn) {
  for (Thing* apparel : pawn.apparel) {
    if (!is_gas_mask(*apparel)) continue;
    ce::take_off_to_inventory(world, pawn, *apparel);
    break;
  }
  tactics_of(pawn).mask_equiped = false;
}

// CompGasMask.UpdateGasMask, every other TickRarer: for a spawned pawn of the
// game's AI that is not downed, every fourth call CheckForMask (whether it
// wears a mask), then a mask past its smoke time comes off.
void update_gas_mask(World& world, AiContext& ctx, Pawn& pawn) {
  if (!runs_for_game_ai(world, ctx, pawn) || !pawn.spawned || pawn.downed()) return;
  CeTacticsState& tactics = tactics_of(pawn);
  if (tactics.gas_mask_ticks % 4 == 0) {
    tactics.mask_equiped =
        std::ranges::any_of(pawn.apparel, [](const Thing* apparel) { return is_gas_mask(*apparel); });
  }
  if (tactics.last_smoke_tick < world.tick() && tactics.mask_equiped) remove_mask(world, pawn);
}

// ---- CompUrgentWeaponPickup ----------------------------------------------------------------

// ReachabilityUtility.CanReach(thing, InteractionCell, Danger.Unspecified).
bool can_reach_interaction_cell(World& world, const Pawn& pawn, const Thing& thing) {
  if (!pawn.spawned) return false;
  const TraverseParms parms = TraverseParms::for_pawn(world, pawn, Danger::Unspecified, TraverseMode::ByPawn, false);
  return world.map().reachability().can_reach(pawn.position, LocalTarget(const_cast<Thing*>(&thing)),
                                              PathEndMode::InteractionCell, parms);
}

// CompUrgentWeaponPickup.CheckPrimaryEquipment: a humanlike of the game's AI
// with no primary weapon, not downed, in no mental state and capable of
// violence equips a carried viable weapon (SwitchToNextViableWeapon, area
// weapons allowed, through an EquipFromInventory job), else picks rounds up
// for a carried gun and equips it (TryPickupAmmo), else fetches rounds for the
// nearest reachable gun within 15 cells whose set has rounds within 15 cells
// it can carry (TakeInventory, then Equip first in the queue), else picks up
// a melee weapon within 15 cells (Equip), each weapon one it can equip
// (EquipmentUtility.CanEquip). CanReserve holds (the physical reservations
// are left out).
void check_primary_equipment(World& world, AiContext& ctx, Pawn& pawn) {
  if (!runs_for_game_ai(world, ctx, pawn)) return;
  if (race_props(pawn).is_mechanoid() || !humanlike(pawn)) return;
  if (primary(pawn) != nullptr) return;
  if (pawn.downed() || pawn.in_mental_state()) return;
  if (!ce::has_inventory(pawn) || ce::switch_to_next_viable_weapon(world, pawn, false, true, false)) return;
  if (work_tag_is_disabled(pawn, WorkTags::Violent)) return;
  // Pawn_GuestTracker.Released: no pawn of a fight is a released prisoner.
  CeTacticsState& tactics = tactics_of(pawn);
  const CeTacticsDefs& defs = CeTacticsDefs::of(world.pack());
  for (Thing* gun : ce::ranged_weapon_list(pawn)) {
    if (!ce::has_ammo_user(*gun)) continue;
    if (ce::try_pickup_ammo(world, *gun)) {
      tactics.last_primary_optimization = world.tick();
      ce::equipment_try_add_or_transfer(world, pawn, *gun);
      return;
    }
  }
  const ThingsTracker* tracker = world.map().things_tracker();
  if (tracker == nullptr) throw std::logic_error("Combat Extended's tactical AI needs the map's ThingsTracker");
  // WeaponsInRange ordered by distance (Enumerable.OrderBy, stable).
  std::vector<Thing*> weapons = tracker->weapons_in_range_of(pawn.position, kUrgentPickupRadius);
  std::vector<std::pair<float, Thing*>> by_distance;
  by_distance.reserve(weapons.size());
  for (Thing* weapon : weapons) by_distance.emplace_back(weapon->position.distance_to(pawn.position), weapon);
  std::ranges::stable_sort(by_distance, [](const auto& a, const auto& b) { return a.first < b.first; });
  for (const auto& [distance, weapon] : by_distance) {
    if (!can_reach_interaction_cell(world, pawn, *weapon)) continue;
    if (!combat::can_equip(*weapon, pawn) || !ce::has_ammo_user(*weapon)) continue;
    const AmmoSetDef* set = ce::ammo_user_props(*weapon)->ammo_set;
    if (set == nullptr) continue;
    // AmmoInRange, enumerated again for each weapon (a lazy query).
    for (Thing* ammo : tracker->ammo_in_range_of(pawn.position, kUrgentPickupRadius)) {
      if (!is_a(*ammo, "AmmoThing")) continue;
      if (std::ranges::none_of(set->ammo_types, [ammo](const AmmoLink& link) { return link.ammo == ammo->def; })) {
        continue;
      }
      if (!can_reach_interaction_cell(world, pawn, *ammo)) continue;
      const int count = ce::can_fit_in_inventory(world, pawn, *ammo);
      if (count <= 0) continue;
      tactics.last_primary_optimization = world.tick();
      Job pickup = make_job(ctx, defs.take_inventory, LocalTarget(ammo));
      pickup.count = count;
      start_job(world, ctx, pawn, std::move(pickup), interrupt_forced());
      pawn.ai.job_queue.insert(pawn.ai.job_queue.begin(),
                               QueuedJob{make_job(ctx, defs.equip, LocalTarget(weapon)), {}});
      return;
    }
  }
  for (Thing* weapon : tracker->weapons_in_range_of(pawn.position, kUrgentPickupRadius)) {
    if (!can_reach_interaction_cell(world, pawn, *weapon) || !combat::can_equip(*weapon, pawn)) continue;
    if (!weapon->def->is_ranged_weapon()) {
      tactics.last_primary_optimization = world.tick();
      StartJobParams params = interrupt_forced();
      params.resume_cur_job_afterwards = true;
      start_job(world, ctx, pawn, make_job(ctx, defs.equip, LocalTarget(weapon)), params);
      return;
    }
  }
}

}  // namespace

bool ai_on_ce_try_start_cast_checks(World& world, AiContext& ctx, Pawn& pawn, VerbRef verb, LocalTarget cast_target,
                                    LocalTarget destination) {
  if (!ce::suppressable(pawn) || pawn.in_mental_state() || ce::is_hunkering(world, pawn)) return true;
  // CompReload reads verb.EquipmentSource.
  Thing* equipment = verb_equipment(world, pawn, verb);
  if (ce::on_tactical_job(pawn) || all_checks_passed(world, ctx, pawn, equipment, cast_target, destination)) {
    // Notify_StartCastChecksSuccess in the comps' order; only
    // CompOpportunisticSwitch and CompFireSelection override
    // OnStartCastSuccess.
    opportunistic_switch_on_start_cast_success(world, ctx, pawn, equipment);
    fire_selection_on_start_cast_success(world, ctx, pawn, verb, equipment);
    return true;
  }
  // Notify_StartCastChecksFailed: no comp overrides OnStartCastFailed.
  return false;
}

void ai_on_ce_start_opportunistic_attack_job(World& world, AiContext& ctx, Pawn& helper, Thing& weapon,
                                             LocalTarget target) {
  start_opportunistic_attack(world, ctx, helper, weapon, target, true);
}

void ai_on_ce_bullet_impact_nearby(World& world, AiContext& ctx, Pawn& pawn) {
  // CompTacticalManager.Notify_BulletImpactNearby while active (the pawn is
  // not crawling); only CompUrgentWeaponPickup listens.
  if (health::crawling(world, pawn)) return;
  CeTacticsState& tactics = tactics_of(pawn);
  const int now = world.tick();
  if (now - tactics.last_bullet_impact < kBulletImpactCooldown ||
      now - tactics.last_primary_optimization < kPrimaryOptimizeCooldown) {
    return;
  }
  tactics.last_bullet_impact = now;
  check_primary_equipment(world, ctx, pawn);
}

void ce_tactical_manager_tick_rare(World& world, AiContext& ctx, Pawn& pawn) {
  // Active: not crawling (no mutant turns in the sim).
  if (health::crawling(world, pawn)) return;
  // TryGiveTacticalJobs: CompTend is the only comp that gives one.
  if (ce::suppressable(pawn) && !ce::is_hunkering(world, pawn) && pawn.spawned && !pawn.downed()) {
    if (std::optional<Job> job = tend_tactical_job(world, ctx, pawn)) {
      start_job(world, ctx, pawn, std::move(*job), interrupt_forced());
    }
  }
  CeTacticsState& tactics = tactics_of(pawn);
  if (tactics.counter++ % 2 == 0) {
    // TickRarer: CompGasMask's (the only override) updates every other call.
    if (tactics.gas_mask_ticks % 2 == 0) update_gas_mask(world, ctx, pawn);
    ++tactics.gas_mask_ticks;
  }
}

void ai_on_ce_notify_should_equip_gas_mask(World& world, AiContext& ctx, Pawn& pawn, bool long_offset) {
  if (!pawn.ai.ce_tactics.has_value()) return;
  if (!runs_for_game_ai(world, ctx, pawn) || pawn.downed()) return;
  CeTacticsState& tactics = tactics_of(pawn);
  if (tactics.last_smoke_tick < world.tick() && !tactics.mask_equiped) wear_mask(world, pawn);
  if (tactics.mask_equiped) {
    const int new_tick = world.tick() + (long_offset ? kLongGasTicksOffset : kSmokeTicksOffset);
    if (long_offset || new_tick > tactics.last_smoke_tick) tactics.last_smoke_tick = new_tick;
  } else {
    tactics.last_smoke_tick = -1;
  }
}

void ai_on_ce_pickup_ammo_jobs(World& world, AiContext& ctx, Pawn& holder, Thing* fetch, int count, Thing& weapon) {
  const CeTacticsDefs& defs = CeTacticsDefs::of(world.pack());
  if (fetch != nullptr) {
    Job pickup = make_job(ctx, defs.take_inventory, LocalTarget(fetch));
    pickup.count = count;
    start_job(world, ctx, holder, std::move(pickup), interrupt_forced());
  }
  // CompAmmoUser.TryMakeReloadJob, null for a gun without a magazine (a
  // bow), which EnqueueFirst queues all the same: a queued null job, whose
  // readers raise the game's NullReferenceException (GameNullReference)
  // until StopAll or the draft clears the queue.
  Job reload;
  if (ce::has_magazine(world, weapon)) reload = make_job(ctx, defs.reload_weapon, LocalTarget(&holder), LocalTarget(&weapon));
  holder.ai.job_queue.insert(holder.ai.job_queue.begin(), QueuedJob{std::move(reload), {}});
  if (holder.drafted) end_current_job(world, ctx, holder, JobCondition::InterruptForced);
}

// ---- JobDriver_AttackOpportunistic ------------------------------------------------------------

std::vector<std::unique_ptr<Toil>> JobDriver_AttackOpportunistic::make_new_toils() {
  // The weapon is target A (cached on first read, JobWeapon), the round
  // target C (JobAmmo), the attack's target B.
  job_weapon_ = job().target_a.thing;
  job_ammo_ = job().target_c.thing;
  add_end_condition(fail_on_destroyed_or_null(*this, TargetIndex::A));
  // FailOn(pawn.equipment == null): every pawn the sim makes has its
  // equipment tracker.
  std::vector<std::unique_ptr<Toil>> toils;
  auto equip = toils::do_action([this] {
    // Force the old weapon into the inventory, then equip the job's weapon
    // (one of its stack).
    if (Thing* current = primary(pawn_)) {
      old_weapon_ = current;
      ce::transfer_equipment_to_inventory(world_, pawn_, *current);
    }
    Thing* weapon = job_weapon_;
    if (weapon->stack_count > 1) weapon = &split_off(world_, *weapon, 1);
    ce::equipment_try_add_or_transfer(world_, pawn_, *weapon);
    ready_for_next_toil();
  });
  equip->add_fail_condition([this] { return job_weapon_ == nullptr || job_weapon_->destroyed; });
  toils.push_back(std::move(equip));
  // Reload when needed: a single weapon whose CompAmmoUser uses rounds and
  // has an empty magazine, or a round to load.
  if (job_weapon_ != nullptr && job_weapon_->stack_count == 1 && ce::has_ammo_user(*job_weapon_) &&
      ce::use_ammo(*job_weapon_) && (ce::empty_magazine(world_, *job_weapon_) || job_ammo_ != nullptr)) {
    toils.push_back(reload_equipped_weapon());
  }
  for (std::unique_ptr<Toil>& toil : attack_static()) toils.push_back(std::move(toil));
  // Switch back: the job's weapon (if still equipped) goes to the inventory
  // and the old weapon is equipped again.
  add_finish_action([this](JobCondition) {
    Thing* current = primary(pawn_);
    if (old_weapon_ != nullptr && old_weapon_ != current && !old_weapon_->destroyed) {
      if (current != nullptr) ce::transfer_equipment_to_inventory(world_, pawn_, *current);
      ce::equipment_try_add_or_transfer(world_, pawn_, *old_weapon_);
    }
  });
  return toils;
}

std::unique_ptr<Toil> JobDriver_AttackOpportunistic::reload_equipped_weapon() {
  // Toils_CombatCE.ReloadEquipedWeapon: a Delay toil of 300 ticks whose tick
  // action loads the weapon once its reload time has passed since the toil
  // began (a reload longer than 300 ticks ends with the toil, unloaded).
  auto wait = std::make_unique<Toil>("ReloadEquipedWeapon");
  wait->default_complete_mode = ToilCompleteMode::Delay;
  wait->default_duration = 300;
  wait->pre_init_actions.push_back([this] {
    Thing* weapon = primary(pawn_);
    if (weapon == nullptr) {
      end_job_with(JobCondition::Incompletable);
      return;
    }
    reload_gun_ = ce::has_ammo_user(*weapon) ? weapon : nullptr;
    if (reload_gun_ == nullptr || !ce::has_ammo_or_magazine(world_, *reload_gun_)) {
      end_job_with(JobCondition::Incompletable);
      return;
    }
    reload_start_tick_ = world_.tick();
    const stats::CeStatDefOf& stats = stats::CeStatDefOf::of(world_.pack());
    float reload_time = ce::ammo_user_props(*reload_gun_)->reload_time;
    // CE_Utility.GetPrimaryVerbPropsCE: the gun's primary verb's
    // VerbPropertiesCE.
    for (const VerbProperties& verb : reload_gun_->def->verbs) {
      if (!verb.is_primary) continue;
      if (verb.ce != nullptr && verb.ce->use_equipment_stat_values) {
        reload_time = world_.stats->stat_value(*reload_gun_, stats.reload_time, true);
      }
      break;
    }
    const float factor = world_.stats->stat_value(*reload_gun_, stats.ranged_weapon_reload_factor, true);
    const float speed = world_.stats->stat_value(pawn_, stats.reload_speed, true);
    reloading_ticks_ =
        mathf::ceil_to_int(static_cast<float>(ticks::seconds_to_ticks(reload_time)) * factor / speed);
  });
  wait->tick_action = [this] {
    if (world_.tick() - reload_start_tick_ < reloading_ticks_) return;
    if (reload_gun_ == nullptr) {
      end_job_with(JobCondition::Incompletable);
      return;
    }
    if (job_ammo_ == nullptr && (job_ammo_ = ce::try_find_ammo_in_inventory(world_, *reload_gun_)) == nullptr) {
      end_job_with(JobCondition::Incompletable);
      return;
    }
    if (!ce::empty_magazine(world_, *reload_gun_) && !ce::try_unload(world_, *reload_gun_)) {
      end_job_with(JobCondition::Incompletable);
      return;
    }
    ce::load_ammo(world_, *reload_gun_, job_ammo_);
    ready_for_next_toil();
  };
  return wait;
}

std::vector<std::unique_ptr<Toil>> JobDriver_AttackOpportunistic::attack_static() {
  // Toils_CombatCE.AttackStatic on target B: the attacking mote (drawing,
  // kept so the toil indices match), then a toil that stops the pawn and
  // attacks every tick until its static attacks are made.
  std::vector<std::unique_ptr<Toil>> toils;
  toils.push_back(toils::throw_colonist_attacking_mote());
  auto init = std::make_unique<Toil>("AttackStatic");
  init->init_action = [this] {
    if (Thing* thing = job().target_b.thing) {
      if (const Pawn* target = as_pawn(*thing)) started_incapacitated_ = target->downed();
    }
    stop_path(world_, pawn_);
  };
  init->tick_action = [this] {
    const LocalTarget target = job().target_b;
    if (!target.is_valid()) {
      end_job_with(JobCondition::Succeeded);
      return;
    }
    if (target.has_thing()) {
      const Pawn* target_pawn = as_pawn(*target.thing);
      // Pawn.GetInvisibilityComp's ForcedVisible: a pawn with an
      // invisibility comp that is not forced visible.
      bool hidden = false;
      if (target_pawn != nullptr) {
        for (const HediffRecord& hediff : target_pawn->health.hediffs) {
          if (const HediffCompProperties_Invisibility* props = invisibility_props(hediff)) {
            hidden = !invisibility_forced_visible(world_, *target_pawn, hediff, *props);
            break;
          }
        }
      }
      if (target.thing->destroyed || (target_pawn != nullptr && !started_incapacitated_ && target_pawn->downed()) ||
          hidden) {
        end_job_with(JobCondition::Succeeded);
        return;
      }
    }
    if (num_attacks_made >= job().max_num_static_attacks && !pawn_.combat.full_body_busy()) {
      end_job_with(JobCondition::Succeeded);
    } else if (combat::try_start_attack(world_, pawn_, target)) {
      ++num_attacks_made;
    } else if (current() && !pawn_.combat.full_body_busy()) {
      end_job_with(JobCondition::Incompletable);
    }
  };
  init->default_complete_mode = ToilCompleteMode::Never;
  init->active_skill = [this] { return toils::active_skill_for_toil(*this); };
  toils.push_back(std::move(init));
  return toils;
}

}  // namespace rwsim

namespace rwsim {

namespace {

// Toils_Haul.ErrorCheckForCarry: a stack that is not spawned or has no count
// ends the job Incompletable (the game logs a message).
bool error_check_for_carry(World& world, AiContext& ctx, Pawn& pawn, const Thing& thing) {
  if (!thing.spawned || thing.stack_count == 0) {
    end_current_job(world, ctx, pawn, JobCondition::Incompletable);
    return true;
  }
  return false;
}

}  // namespace

// ---- JobDriver_TakeInventory -------------------------------------------------------------------

std::vector<std::unique_ptr<Toil>> JobDriver_TakeInventory::make_new_toils() {
  add_end_condition(fail_on_destroyed_or_null(*this, TargetIndex::A));
  // checkEncumbrance is false for every job the sim makes.
  std::vector<std::unique_ptr<Toil>> toils;
  // StartPath to touch the stack, failing once it is despawned or forbidden
  // to the pawn (FailOnDespawnedNullOrForbidden).
  auto go = toils::goto_thing(*this, TargetIndex::A, PathEndMode::ClosestTouch);
  go->add_end_condition(fail_on_forbidden(*this, TargetIndex::A));
  toils.push_back(std::move(go));
  // takeInventoryDelay is 0 for every job the sim makes.
  toils.push_back(toils::do_action([this] {
    Thing& thing = *job().target_a.thing;
    if (error_check_for_carry(world_, ctx_, pawn_, thing)) return;
    const int num = mathf::min(job().count, thing.stack_count);
    if (num <= 0) {
      ready_for_next_toil();
      return;
    }
    // The raw food timer and the pickup sound are outside a fight.
    ce::inventory_add(world_, pawn_, split_off(world_, thing, num));
  }));
  return toils;
}

// ---- JobDriver_SetUpBipod ------------------------------------------------------------------------

std::vector<std::unique_ptr<Toil>> JobDriver_SetUpBipod::make_new_toils() {
  Thing* weapon = job().target_a.thing;
  if (weapon == nullptr || !weapon->bipod.has_value()) {
    throw std::logic_error(describe(pawn_) + "'s bipod job needs a gun with a BipodComp in target A");
  }
  std::vector<std::unique_ptr<Toil>> toils;
  toils.push_back(toils::wait(*this, ce::set_up_ticks(world_, pawn_, *weapon)));
  toils.push_back(toils::do_action([weapon] { ce::set_up_end(*weapon); }));
  return toils;
}

void ai_on_ce_start_set_up_bipod_job(World& world, AiContext& ctx, Pawn& pawn, Thing& weapon) {
  stop_all(world, ctx, pawn);
  // new Job { def, targetA }: the parameterless constructor takes no load id
  // (0), unlike JobMaker.MakeJob.
  Job job;
  job.def = &CeTacticsDefs::of(world.pack()).set_up_bipod;
  job.target_a = LocalTarget(&weapon);
  job.load_id = 0;
  start_job(world, ctx, pawn, std::move(job), interrupt_forced());
}

}  // namespace rwsim
