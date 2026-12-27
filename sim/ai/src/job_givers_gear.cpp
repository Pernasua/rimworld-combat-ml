// The vanilla AI's reactions to weapons on the ground a fight reaches:
// Verse.AI.JobGiver_PickupDroppedWeapon (the Humanlike tree's colonist
// branch, for a pawn whose downing dropped its primary) and
// RimWorld.JobGiver_PickUpOpportunisticWeapon (the constant node of a duty
// with pickupOpportunisticWeapon: LordToil_AssaultColony with
// canPickUpOpportunisticWeapons), with Combat Extended's postfix on
// ShouldEquipWeapon (Harmony_JobGiver_PickUpOpportunisticWeapon) under its
// ruleset.

#include <algorithm>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string_view>

#include "rwsim/ai/ai_context.hpp"
#include "rwsim/ai/gear.hpp"
#include "rwsim/ai/job_tracker.hpp"
#include "rwsim/ai/orders.hpp"
#include "rwsim/ai/pawn_util.hpp"
#include "rwsim/combat/apparel_verbs.hpp"
#include "rwsim/combat/equipment.hpp"
#include "rwsim/combat/fire.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/job_defs.hpp"
#include "rwsim/data/stat_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/data/verb_properties.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/stats/verb_stats.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/region_grid.hpp"
#include "rwsim/world/stat_source.hpp"
#include "rwsim/world/thing_class.hpp"
#include "rwsim/world/thing_request.hpp"
#include "rwsim/world/traverse_parms.hpp"
#include "rwsim/world/world.hpp"
#include "think_internal.hpp"

namespace rwsim {

namespace {

using Table = std::map<std::string, ThinkNodeFactory, std::less<>>;

// JobGiver_PickupDroppedWeapon.PickupWeaponJob: an Equip job on the weapon
// when the pawn can reach it to touch (CanReserveAndReach: the reservation
// is a physical one, left out) and it does not burn.
std::optional<Job> pickup_weapon_job(World& world, AiContext& ctx, const Pawn& pawn, Thing& weapon,
                                     bool ignore_forbidden) {
  if (!pawn_can_reach(pawn, LocalTarget(&weapon), PathEndMode::Touch, Danger::Deadly)) return std::nullopt;
  if (combat::is_burning(weapon)) return std::nullopt;
  Job job = make_job(ctx, job_def(world, "Equip"), LocalTarget(&weapon));
  job.ignore_forbidden = ignore_forbidden;
  return job;
}

// Verse.AI.JobGiver_PickupDroppedWeapon: Pawn_MindState.droppedWeapon when it
// still lies spawned on the pawn's map (the sim has one).
class JobGiver_PickupDroppedWeapon final : public ThinkNode_JobGiver {
 public:
  bool ignore_forbidden = false;

  std::optional<Job> try_give_job(World& world, AiContext& ctx, Pawn& pawn) const override {
    Thing* weapon = pawn.ai.mind.dropped_weapon;
    if (weapon == nullptr || weapon->destroyed || !weapon->spawned) return std::nullopt;
    return pickup_weapon_job(world, ctx, pawn, *weapon, ignore_forbidden);
  }
};

// RimWorld.JobGiver_PickUpOpportunisticWeapon. Its utility item branch
// (pickUpUtilityItems: a Wear job on apparel with ai_pickUpOpportunistically)
// is set only by the prisoner escape duties, outside a fight: it throws
// where it would look for one.
class JobGiver_PickUpOpportunisticWeapon final : public ThinkNode_JobGiver {
 public:
  bool prefer_building_destroyers = false;
  bool pick_up_utility_items = false;

  std::optional<Job> try_give_job(World& world, AiContext& ctx, Pawn& pawn) const override {
    // A pawn with neither an equipment nor an apparel tracker (an animal)
    // gets nothing; every pawn the sim makes has both.
    if (humanlike(pawn) && work_tag_is_disabled(pawn, WorkTags::Violent)) return std::nullopt;
    if (!health::capable_of(world, pawn, world.pack().get<PawnCapacityDef>("Manipulation"))) return std::nullopt;
    if (get_region(pawn) == nullptr) return std::nullopt;
    if (!already_satisfied_with_current_weapon(world, pawn)) {
      const TraverseParms parms = TraverseParms::for_pawn(world, pawn);
      // GenClosest.ClosestThingReachable over ThingRequestGroup.Weapon within 8
      // cells (OnCell), 15 regions, no global search, in haul sources too;
      // CanReserve holds (physical reservations are left out).
      Thing* weapon = closest_thing_reachable(
          pawn, ThingRequest::for_group(ThingRequestGroup::Weapon), PathEndMode::OnCell, parms, 8.0f,
          [&](Thing& thing) { return !combat::is_burning(thing) && should_equip_weapon(world, thing, pawn); }, 15,
          true);
      if (weapon != nullptr) {
        Job job = make_job(ctx, job_def(world, "Equip"), LocalTarget(weapon));
        job.expiry_interval = 60;
        return job;
      }
      if (Thing* held = primary(pawn); held != nullptr && !combat::weapon_usable_in_rebellion(world, held)) {
        return make_job(ctx, job_def(world, "DropEquipment"), LocalTarget(held));
      }
    }
    // A ranged primary and a worn shield belt: the belt comes off.
    if (const Thing* held = primary(pawn); held != nullptr && held->def->is_ranged_weapon()) {
      const ThingDef& shield_belt = world.pack().get<ThingDef>("Apparel_ShieldBelt");
      for (Thing* apparel : pawn.apparel) {
        if (apparel->def != &shield_belt) continue;
        Job job = make_job(ctx, job_def(world, "RemoveApparel"), LocalTarget(apparel));
        job.expiry_interval = 60;
        return job;
      }
    }
    // WouldPickupUtilityItem: no primary and no apparel verb.
    if (pick_up_utility_items && primary(pawn) == nullptr && !combat::first_apparel_verb(world, pawn)) {
      throw std::logic_error("JobGiver_PickUpOpportunisticWeapon's utility item search (pickUpUtilityItems, the "
                             "prisoner escape duties' Wear job) is not ported");
    }
    return std::nullopt;
  }

 private:
  // AlreadySatisfiedWithCurrentWeapon.
  bool already_satisfied_with_current_weapon(const World& world, const Pawn& pawn) const {
    const Thing* held = primary(pawn);
    if (held == nullptr) return false;
    if (prefer_building_destroyers) return primary_verb(world, *held).ai_is_building_destroyer;
    return held->def->is_ranged_weapon() && combat::weapon_usable_in_rebellion(world, held);
  }

  // ShouldEquipWeapon, with Combat Extended's postfix under its ruleset: not
  // the radio binoculars, nor a two-handed weapon (without the
  // CE_OneHandedWeapon tag) for a pawn wearing a shield (Apparel_Shield).
  bool should_equip_weapon(const World& world, const Thing& weapon, const Pawn& pawn) const {
    if (weapon.def->is_ranged_weapon() && work_tag_is_disabled(pawn, WorkTags::Shooting)) return false;
    if (!combat::can_equip(weapon, pawn)) return false;
    if (weapon_score(world, &weapon) <= weapon_score(world, primary(pawn))) return false;
    if (!combat::weapon_usable_in_rebellion(world, &weapon)) return false;
    if (world.ruleset() != Ruleset::CombatExtended) return true;
    if (weapon.def == world.pack().find<ThingDef>("Gun_BinocularsRadio")) return false;
    const bool has_shield =
        std::ranges::any_of(pawn.apparel, [](const Thing* apparel) { return is_a(*apparel, "Apparel_Shield"); });
    const bool two_handed = std::ranges::find(weapon.def->weapon_tags, "CE_OneHandedWeapon") ==
                            weapon.def->weapon_tags.end();
    return !(has_shield && two_handed);
  }

  // GetWeaponScore: 0 for none or a melee weapon below
  // MinMeleeWeaponDPSThreshold (MeleeWeapon_AverageDPS), 3 for a building
  // destroyer when preferred, 2 for a ranged weapon, else 1.
  int weapon_score(const World& world, const Thing* weapon) const {
    if (weapon == nullptr) return 0;
    if (weapon->def->is_melee_weapon() &&
        world.stats->stat_value(*weapon, world.pack().get<StatDef>("MeleeWeapon_AverageDPS"), true) <
            min_melee_weapon_dps_threshold(world)) {
      return 0;
    }
    if (prefer_building_destroyers && primary_verb(world, *weapon).ai_is_building_destroyer) return 3;
    if (weapon->def->is_ranged_weapon()) return 2;
    return 1;
  }

  // MinMeleeWeaponDPSThreshold: the power over the cooldown of the first of
  // Human's tools linked to a hand, plus 2.
  static float min_melee_weapon_dps_threshold(const World& world) {
    const DataPack& pack = world.pack();
    const BodyPartGroupDef* left = &pack.get<BodyPartGroupDef>("LeftHand");
    const BodyPartGroupDef* right = &pack.get<BodyPartGroupDef>("RightHand");
    float dps = 0.0f;
    for (const Tool& tool : pack.get<ThingDef>("Human").tools) {
      if (tool.linked_body_parts_group == left || tool.linked_body_parts_group == right) {
        dps = tool.power / tool.cooldown_time;
        break;
      }
    }
    return dps + 2.0f;
  }

  // CompEquippable.PrimaryVerb's properties.
  static const VerbProperties& primary_verb(const World& world, const Thing& weapon) {
    const auto entry = stats::first_primary_verb_properties(world.pack(), weapon.def->verbs, weapon.def->tools);
    if (!entry) throw std::logic_error(describe(weapon) + " has no primary verb");
    return *entry->second.verb_props;
  }
};

}  // namespace

void recover_weapon_after_resurrection(World& world, AiContext& ctx, Pawn& pawn) {
  Thing* weapon = closest_thing_reachable(pawn, ThingRequest::for_group(ThingRequestGroup::Weapon),
                                          PathEndMode::OnCell, TraverseParms::for_pawn(world, pawn), 5.0f,
                                          [](Thing&) { return true; });
  if (!weapon) return;
  if (auto job = pickup_weapon_job(world, ctx, pawn, *weapon, true)) {
    StartJobParams params;
    params.last_job_end_condition = JobCondition::InterruptForced;
    start_job(world, ctx, pawn, std::move(*job), params);
  }
}

void add_gear_job_giver_factories(Table& table) {
  table["JobGiver_PickupDroppedWeapon"] = [](ThinkNodeFields& f, ThinkTreeBuilder&) -> std::unique_ptr<ThinkNode> {
    static_cast<void>(f.string("reportStringOverride"));
    static_cast<void>(f.string("crawlingReportStringOverride"));
    auto node = std::make_unique<JobGiver_PickupDroppedWeapon>();
    node->ignore_forbidden = f.boolean("ignoreForbidden", false);
    return node;
  };
  table["JobGiver_PickUpOpportunisticWeapon"] = [](ThinkNodeFields& f,
                                                   ThinkTreeBuilder&) -> std::unique_ptr<ThinkNode> {
    static_cast<void>(f.string("reportStringOverride"));
    static_cast<void>(f.string("crawlingReportStringOverride"));
    auto node = std::make_unique<JobGiver_PickUpOpportunisticWeapon>();
    node->prefer_building_destroyers = f.boolean("preferBuildingDestroyers", false);
    node->pick_up_utility_items = f.boolean("pickUpUtilityItems", false);
    return node;
  };
}

}  // namespace rwsim
