// Combat Extended's inventory giver in the HumanlikeConstant tree
// (Patches/Core/ThinkTreeDefs/Humanlike.xml inserts it before
// JobGiver_FleePotentialExplosion): CombatExtended.JobGiver_TakeAndEquip. The
// loadout nodes beside it (JobGiver_UpdateLoadout, JobGiver_ModifyCarriedWeapon,
// ThinkNode_ConditionalHasLoadout) stay unmodeled (think_nodes.cpp says why).

#include <algorithm>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "rwsim/ai/ai_context.hpp"
#include "rwsim/ai/job_tracker.hpp"
#include "rwsim/ai/mind_state.hpp"
#include "rwsim/ai/orders.hpp"
#include "rwsim/ai/pawn_util.hpp"
#include "rwsim/combat/ce_ammo.hpp"
#include "rwsim/combat/ce_ammo_thing.hpp"
#include "rwsim/combat/equipment.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/ce_comp_properties.hpp"
#include "rwsim/data/ce_defs.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/job_defs.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/pawn_kind_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/stats/ce_stat_def_of.hpp"
#include "rwsim/stats/skills.hpp"
#include "rwsim/stats/stat_def_of.hpp"
#include "rwsim/world/forbiddable.hpp"
#include "rwsim/world/gen_place.hpp"
#include "rwsim/world/lister_things.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/map_pawns.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/stat_source.hpp"
#include "rwsim/world/thing_class.hpp"
#include "rwsim/world/world.hpp"
#include "think_internal.hpp"

namespace rwsim {

namespace ce = combat::ce;

namespace {

struct TakeAndEquipDefs {
  explicit TakeAndEquipDefs(const DataPack& pack)
      : equip(pack.get<JobDef>("Equip")),
        take_inventory(pack.get<JobDef>("TakeInventory")),
        drop_equipment(pack.get<JobDef>("DropEquipment")),
        steal(pack.get<JobDef>("Steal")),
        shooting(pack.get<SkillDef>("Shooting")),
        melee(pack.get<SkillDef>("Melee")),
        brawler(pack.get<TraitDef>("Brawler")) {}
  static const TakeAndEquipDefs& of(const DataPack& pack) { return pack.derived<TakeAndEquipDefs>(); }

  const JobDef& equip;
  const JobDef& take_inventory;
  const JobDef& drop_equipment;
  const JobDef& steal;
  const SkillDef& shooting;
  const SkillDef& melee;
  const TraitDef& brawler;
};

// JobGiver_TakeAndEquip.WorkPriority.
enum class WorkPriority { None, Unloading, LowAmmo, Weapon, Ammo };

// ammoFractionOfNonAmmoInventory.
constexpr float kAmmoFractionOfNonAmmoInventory = 0.666f;

// The first carried ranged weapon with CompAmmoUser (hasWeaponInInventory,
// weaponInInventory).
Thing* weapon_in_inventory(const Pawn& pawn) {
  for (Thing* gun : ce::ranged_weapon_list(pawn)) {
    if (ce::has_ammo_user(*gun)) return gun;
  }
  return nullptr;
}

const std::vector<AmmoLink>& ammo_types(const Thing& gun) { return ce::ammo_user_props(gun)->ammo_set->ammo_types; }

// The first carried stack of the def (CompInventory.ammoList.Find).
Thing* carried_round(const Pawn& pawn, const ThingDef& def) {
  for (Thing* round : ce::ammo_list(pawn)) {
    if (round->def == &def) return round;
  }
  return nullptr;
}

// TakeAndEquip.Unload: a pawn not of the player, not stealing, with under 3
// of weight or 4 of bulk left.
bool unload(const World& world, const Pawn& pawn) {
  if (!ce::has_inventory(pawn) || of_player(world, pawn)) return false;
  const JobDef* job = cur_job_def(pawn);
  if (job == nullptr || job == &TakeAndEquipDefs::of(world.pack()).steal) return false;
  return ce::capacity_weight(world, pawn) - pawn.combat.ce.inventory_weight < 3.0f ||
         ce::capacity_bulk(world, pawn) - pawn.combat.ce.inventory_bulk < 4.0f;
}

// TakeAndEquip.GetPriorityWork. A colonist with a gun and a loadout of slots
// has no work: every pawn has the default loadout (loadouts are the
// player's), which has none.
WorkPriority priority_work(const World& world, const Pawn& pawn) {
  if (kind_def_of(pawn).trader) return WorkPriority::None;
  Thing* held = primary(pawn);
  const bool has_primary = held != nullptr;
  Thing* gun = has_primary ? (ce::has_ammo_user(*held) ? held : nullptr) : weapon_in_inventory(pawn);
  if (!has_primary) {
    if (unload(world, pawn)) return WorkPriority::Unloading;
    if (weapon_in_inventory(pawn) == nullptr) return WorkPriority::Weapon;
  }
  if (gun == nullptr || !ce::use_ammo(*gun)) return WorkPriority::None;
  // The magazines to carry: one to two, or the kind's LoadoutPropertiesExtension
  // primaryMagazineCount when the gun has one of the kind's weapon tags.
  float magazine_min = 1.0f;
  float magazine_max = 2.0f;
  const PawnKindDef& kind = kind_def_of(pawn);
  const auto* loadout = kind.mod_extension<LoadoutPropertiesExtension>();
  const bool tag_matches = std::ranges::any_of(gun->def->weapon_tags, [&](const std::string& tag) {
    return std::ranges::find(kind.weapon_tags, tag) != kind.weapon_tags.end();
  });
  if (tag_matches && loadout != nullptr &&
      (loadout->primary_magazine_count.min != 0.0f || loadout->primary_magazine_count.max != 0.0f)) {
    magazine_min = loadout->primary_magazine_count.min;
    magazine_max = loadout->primary_magazine_count.max;
  }
  const int mag_size = ce::mag_size(world, *gun);
  magazine_min *= static_cast<float>(mag_size);
  magazine_max *= static_cast<float>(mag_size);
  int viable_ammo_carried = 0;
  float viable_ammo_bulk = 0.0f;
  const StatDef& bulk = stats::CeStatDefOf::of(world.pack()).bulk;
  for (const AmmoLink& link : ammo_types(*gun)) {
    const int count = ce::ammo_count_of_def(pawn, *link.ammo);
    viable_ammo_carried += count;
    viable_ammo_bulk += static_cast<float>(count) * world.stats->stat_value_abstract(*link.ammo, bulk, nullptr);
  }
  // About two thirds of the bulk left besides the rounds could be rounds.
  const float potential_ammo_bulk =
      kAmmoFractionOfNonAmmoInventory *
      (ce::capacity_bulk(world, pawn) - pawn.combat.ce.inventory_bulk + viable_ammo_bulk);
  if (!(viable_ammo_bulk < potential_ammo_bulk)) return WorkPriority::None;
  if ((mag_size == 0 && viable_ammo_carried < ce::mag_size_override(world, *gun)) ||
      static_cast<float>(viable_ammo_carried) < magazine_min) {
    return unload(world, pawn) ? WorkPriority::Unloading : WorkPriority::LowAmmo;
  }
  if (static_cast<float>(viable_ammo_carried) < magazine_max && !enemies_are_nearby(world, pawn, 20, true)) {
    return unload(world, pawn) ? WorkPriority::Unloading : WorkPriority::Ammo;
  }
  return WorkPriority::None;
}

// ListerThings.ThingsInGroup(HaulableAlways): the things of AllThings whose
// def is alwaysHaulable, in the same order (the lister keeps no list for the
// group, thing_request.cpp).
std::vector<Thing*> haulable_always(const Map& map) {
  std::vector<Thing*> things;
  for (Thing* thing : map.lister_things().all_things()) {
    if (thing->def->always_haulable) things.push_back(thing);
  }
  return things;
}

// The validators' reach: CanReach(thing, Touch, Deadly, canBashDoors). Their
// other terms hold in a fight: CanReserve (the physical reservations are left
// out) and the home area term (Area_Home has no cell on a sim map:
// AutoHomeAreaMaker marks cells only in play, around what the player builds,
// and a fight's buildings all come from the scenario).
bool reaches(const Pawn& pawn, Thing& thing) {
  return pawn_can_reach(pawn, LocalTarget(&thing), PathEndMode::Touch, Danger::Deadly, true);
}

// ThingOwner.TryDrop(thing, pawn.Position, Near, thing.stackCount) from the
// inventory: GenDrop places the stack while the inventory still holds it
// (GenSpawn.Spawn and a merge take it out); a stack no cell takes stays
// carried.
bool drop_from_inventory(World& world, Pawn& pawn, Thing& thing) {
  return try_drop_spawn(world, thing, pawn.position, ThingPlaceMode::Near);
}

// The giver's orders after a drop: EndCurrentJob(None) starting the next job,
// then TryTakeOrderedJob of DropEquipment (on the dropped gun, on nothing for
// rounds) expiring after 30 ticks with checkOverrideOnExpire. The dropped gun
// is no equipment, so the job ends Incompletable after its wait, and one
// without a target at once (FailOnDestroyedOrNull).
void order_drop_equipment(World& world, AiContext& ctx, Pawn& pawn, Thing* dropped) {
  end_current_job(world, ctx, pawn, JobCondition::None, true);
  const JobDef& def = TakeAndEquipDefs::of(world.pack()).drop_equipment;
  Job job = dropped != nullptr ? make_job(ctx, def, LocalTarget(dropped), 30, true) : make_job(ctx, def, 30, true);
  static_cast<void>(try_take_ordered_job(world, ctx, pawn, std::move(job)));
}

// CompInventory.TrySwitchToWeapon to the first weapon of the list that passes.
template <class Pred>
void switch_to_first(World& world, Pawn& pawn, const std::vector<Thing*>& weapons, Pred pred) {
  for (Thing* weapon : weapons) {
    if (pred(*weapon)) {
      ce::try_switch_to_weapon(world, pawn, *weapon);
      return;
    }
  }
}

// TakeAndEquip.FindBattleWorthyEnemyPawnsCount: despite its name, the free
// humanlikes of the pawn's own faction spawned on the map, standing, that are
// not the player's.
int battle_worthy_count(const Pawn& pawn) {
  int count = 0;
  for (const Pawn* other : pawn.map->map_pawns().free_humanlikes_spawned_of_faction(pawn.faction)) {
    if (!other->downed()) ++count;
  }
  return count;
}

// The weapon search of a pawn of the game's AI holding none: the weapons
// worth over 500 within 25 cells by market value less twice the squared
// distance, the highest first (Enumerable.OrderByDescending, stable). A gun
// without CompAmmoUser it takes when it fits; a gun with one only when a
// stack of its set's rounds over two magazines lies within 25 cells; else the
// first melee weapon.
std::optional<Job> find_weapon(World& world, AiContext& ctx, Pawn& pawn) {
  const JobDef& equip = TakeAndEquipDefs::of(world.pack()).equip;
  const StatDef& market_value = stats::StatDefOf::of(world.pack()).market_value;
  std::vector<std::pair<float, Thing*>> weapons;
  for (Thing* thing : haulable_always(*pawn.map)) {
    if (!thing->def->is_weapon()) continue;
    const float value = world.stats->stat_value(*thing, market_value, true);
    if (!(value > 500.0f) || !combat::can_equip(*thing, pawn) || !pawn.position.in_hor_dist_of(thing->position, 25.0f) ||
        !reaches(pawn, *thing)) {
      continue;
    }
    weapons.emplace_back(value - static_cast<float>(thing->position.distance_to_squared(pawn.position)) * 2.0f, thing);
  }
  std::ranges::stable_sort(weapons, [](const auto& a, const auto& b) { return a.first > b.first; });
  for (const auto& [score, weapon] : weapons) {
    if (!weapon->def->is_ranged_weapon()) continue;
    if (!ce::has_ammo_user(*weapon)) {
      if (ce::can_fit_in_inventory(world, pawn, *weapon) > 0) return make_job(ctx, equip, LocalTarget(weapon));
      continue;
    }
    const std::vector<AmmoLink>& links = ammo_types(*weapon);
    if (links.empty()) continue;
    const int desired_stack_size = ce::mag_size(world, *weapon) * 2;
    const bool rounds_near = std::ranges::any_of(haulable_always(*pawn.map), [&](Thing* round) {
      return round->def->category == ThingCategory::Item && is_a(*round, "AmmoThing") && !ce::is_cooking_off(*round) &&
             pawn.position.in_hor_dist_of(round->position, 25.0f) && reaches(pawn, *round) &&
             std::ranges::any_of(links, [&](const AmmoLink& link) { return link.ammo == round->def; }) &&
             round->stack_count > desired_stack_size;
    });
    if (rounds_near && ce::can_fit_in_inventory(world, pawn, *weapon) > 0) {
      return make_job(ctx, equip, LocalTarget(weapon));
    }
  }
  for (const auto& [score, weapon] : weapons) {
    if (!weapon->def->is_ranged_weapon() && weapon->def->is_melee_weapon()) {
      return make_job(ctx, equip, LocalTarget(weapon));
    }
  }
  return std::nullopt;
}

// The rounds search of a pawn short of them: the stacks of the gun's set it
// reaches (for the game's AI within 35 cells; for the player's pawns those
// not forbidden to them) and that weigh over 0.5 of bulk, in the lister's
// order. The game's AI takes four fifths of what fits; a player's pawn needs
// a stack of the def it reaches without danger within 70 cells (30 unless
// short of a magazine), not forbidden to it, and takes up to four magazines.
std::optional<Job> find_ammo(World& world, AiContext& ctx, Pawn& pawn, bool player, const Thing& gun,
                             WorkPriority priority) {
  const std::vector<AmmoLink>& links = ammo_types(gun);
  if (links.empty()) return std::nullopt;
  const StatDef& bulk = stats::CeStatDefOf::of(world.pack()).bulk;
  const JobDef& take_inventory = TakeAndEquipDefs::of(world.pack()).take_inventory;
  std::vector<Thing*> candidates;
  for (Thing* round : haulable_always(*pawn.map)) {
    if (!is_a(*round, "AmmoThing") || ce::is_cooking_off(*round) || !reaches(pawn, *round)) continue;
    if (player ? thing_is_forbidden(world, *round, pawn) : !pawn.position.in_hor_dist_of(round->position, 35.0f)) {
      continue;
    }
    candidates.push_back(round);
  }
  for (Thing* round : candidates) {
    for (const AmmoLink& link : links) {
      if (link.ammo != round->def) continue;
      // Defence from low count loot spam.
      if (!(world.stats->stat_value(*round, bulk, true) * static_cast<float>(round->stack_count) > 0.5f)) continue;
      if (player) {
        const float radius = priority == WorkPriority::LowAmmo ? 70.0f : 30.0f;
        const TraverseParms parms = TraverseParms::for_pawn(world, pawn, Danger::None, TraverseMode::ByPawn);
        if (closest_thing_reachable(pawn, ThingRequest::for_def(round->def), PathEndMode::ClosestTouch, parms, radius,
                                    [&](Thing& thing) { return !thing_is_forbidden(world, thing, pawn); }) == nullptr) {
          continue;
        }
        const int fits = ce::can_fit_in_inventory(world, pawn, *round);
        if (fits <= 0) continue;
        Job job = make_job(ctx, take_inventory, LocalTarget(round));
        const int override_size = ce::mag_size_override(world, gun);
        const int max_ammo_to_pickup = override_size > 0 ? override_size * 4 : ce::mag_size(world, gun) * 4;
        job.count = max_ammo_to_pickup > 0 ? mathf::min(fits, max_ammo_to_pickup) : fits;
        return job;
      }
      const int fits = ce::can_fit_in_inventory(world, pawn, *round);
      if (fits <= 0) continue;
      Job job = make_job(ctx, take_inventory, LocalTarget(round));
      job.count = mathf::round_to_int(static_cast<float>(fits) * 0.8f);
      return job;
    }
  }
  return std::nullopt;
}

// CombatExtended.JobGiver_TakeAndEquip, with AutoTakeAmmo and EnableAmmoSystem
// on. Each 30-tick pass of the constant tree, a humanlike capable of violence
// that is not a drafted colonist, at the MTB of 60 * 5 ticks (one draw on its
// ai stream): unless its faction has more than 25 standing humanlikes on the
// map, the game's AI swaps a melee primary for a carried gun with rounds (or
// takes a carried weapon when it holds none), drops a carried gun it has no
// rounds for or rounds its primary cannot fire when its load is near full,
// searches the map for a weapon when it has none, and any pawn short of
// rounds takes some from the floor. GetPriority is the PrioritySorter's; the
// constant tree does not read it. A pawn a controller drives gets no job: its
// controller chooses its weapons (ce_tactics.hpp).
class JobGiver_TakeAndEquip final : public ThinkNode_JobGiver {
 public:
  float get_priority(World& world, AiContext& ctx, Pawn& pawn) const override {
    if (pawn.faction == kNoFaction || driven(world, ctx, pawn)) return 0.0f;
    switch (priority_work(world, pawn)) {
      case WorkPriority::Unloading: return 9.2f;
      case WorkPriority::LowAmmo: return 9.0f;
      case WorkPriority::Weapon: return 8.0f;
      case WorkPriority::Ammo: return 6.0f;
      case WorkPriority::None: return 0.0f;
    }
    return 0.0f;
  }

  std::optional<Job> try_give_job(World& world, AiContext& ctx, Pawn& pawn) const override {
    if (pawn.faction == kNoFaction || driven(world, ctx, pawn)) return std::nullopt;
    if (!humanlike(pawn) || work_tag_is_disabled(pawn, WorkTags::Violent)) return std::nullopt;
    const bool player = of_player(world, pawn);
    if (player && pawn.drafted) return std::nullopt;
    if (!pawn_rand(world, pawn).mtb_event_occurs(60.0f, 5.0f, 30.0f)) return std::nullopt;
    if (!player && battle_worthy_count(pawn) > 25) return std::nullopt;
    // A prisoner held by another faction (the prison's interaction modes and
    // release are not modelled).
    if (pawn.is_prisoner()) {
      const Faction* host = world.find_faction(pawn.host_faction);
      if (host == nullptr || !is_player(*host)) return std::nullopt;
    }
    if (!ce::has_inventory(pawn)) return std::nullopt;
    const TakeAndEquipDefs& defs = TakeAndEquipDefs::of(world.pack());
    // TraitSet.HasTrait: the first unsuppressed trait of the def.
    const bool brawler = std::ranges::any_of(
        pawn.traits, [&](const TraitRecord& trait) { return trait.def == &defs.brawler && !trait.suppressed; });
    const Thing* held = primary(pawn);
    const bool has_primary = held != nullptr;
    const Thing* primary_ammo_user = has_primary && ce::has_ammo_user(*held) ? held : nullptr;
    const Thing* ammo_user_with_inventory = has_primary ? primary_ammo_user : weapon_in_inventory(pawn);
    const int shooting = stats::skill_level(world.pack(), pawn, defs.shooting);
    const bool shooter = shooting >= stats::skill_level(world.pack(), pawn, defs.melee) || shooting >= 6;
    const auto gun_with_rounds = [&world](const Thing& gun) {
      return ce::has_ammo_user(gun) && ce::has_ammo_or_magazine(world, gun);
    };
    if (!player && has_primary && held->def->is_melee_weapon() && !brawler && shooter) {
      switch_to_first(world, pawn, ce::ranged_weapon_list(pawn),
                      [&](const Thing& gun) { return gun_with_rounds(gun) && combat::can_equip(gun, pawn); });
    }
    if (!player && !has_primary) {
      // The gun search of a pawn holding nothing leaves EquipmentUtility.CanEquip
      // out, as the game's does.
      if (shooter && !brawler) {
        switch_to_first(world, pawn, ce::ranged_weapon_list(pawn), gun_with_rounds);
      } else {
        switch_to_first(world, pawn, ce::melee_weapon_list(pawn), [&pawn](const Thing& weapon) {
          return weapon.def->is_melee_weapon() && combat::can_equip(weapon, pawn);
        });
      }
    }
    const WorkPriority priority = priority_work(world, pawn);
    // The primary the drops compare with: a pawn that held one still does
    // (the swaps above only replace it).
    if (!player && primary_ammo_user != nullptr && priority == WorkPriority::Unloading) {
      // A carried gun of another def with CompAmmoUser, empty, for which the
      // pawn lacks a round of its set.
      const ThingDef* current = primary(pawn)->def;
      for (Thing* gun : ce::ranged_weapon_list(pawn)) {
        if (!ce::has_ammo_user(*gun) || gun->def == current) continue;
        const bool lacks_round = !ce::has_ammo_or_magazine(world, *gun) &&
                                 std::ranges::any_of(ammo_types(*gun), [&](const AmmoLink& link) {
                                   return carried_round(pawn, *link.ammo) == nullptr;
                                 });
        if (lacks_round && drop_from_inventory(world, pawn, *gun)) order_drop_equipment(world, ctx, pawn, gun);
        break;
      }
    }
    if (!player && has_primary && ce::ammo_list(pawn).size() > 1 && priority == WorkPriority::Unloading) {
      // A carried stack the primary's set leaves out, any one when the
      // primary held at the start had no CompAmmoUser (GenCollection.RandomElement).
      const std::vector<Thing*> rounds = ce::ammo_list(pawn);
      Thing* wrong = nullptr;
      if (primary_ammo_user != nullptr) {
        const std::vector<AmmoLink>& links = ammo_types(*primary_ammo_user);
        for (Thing* round : rounds) {
          if (std::ranges::none_of(links, [&](const AmmoLink& link) { return link.ammo == round->def; })) {
            wrong = round;
            break;
          }
        }
      } else {
        wrong = rounds[static_cast<std::size_t>(pawn_rand(world, pawn).range(0, static_cast<int>(rounds.size())))];
      }
      if (wrong != nullptr) {
        const ThingDef* current = primary(pawn)->def;
        const std::vector<Thing*> guns = ce::ranged_weapon_list(pawn);
        const auto other_gun = std::ranges::find_if(
            guns, [&](const Thing* gun) { return ce::has_ammo_user(*gun) && gun->def != current; });
        // With another gun carried, the game drops that gun's first round
        // instead (when carried and not the wrong stack itself).
        Thing* drop = wrong;
        if (other_gun != guns.end()) {
          const std::vector<AmmoLink>& links = ammo_types(**other_gun);
          Thing* first = links.empty() ? nullptr : carried_round(pawn, *links.front().ammo);
          drop = first != wrong ? first : nullptr;
        }
        if (drop != nullptr && drop_from_inventory(world, pawn, *drop)) order_drop_equipment(world, ctx, pawn, nullptr);
      }
    }
    // The Weapon priority leaves the pawn without a gun with CompAmmoUser in
    // its inventory, so the game's switch to such a gun before the search
    // never finds one.
    if (priority == WorkPriority::Weapon && !has_primary && !player) return find_weapon(world, ctx, pawn);
    if ((priority == WorkPriority::Ammo || priority == WorkPriority::LowAmmo) && ammo_user_with_inventory != nullptr) {
      return find_ammo(world, ctx, pawn, player, *ammo_user_with_inventory, priority);
    }
    return std::nullopt;
  }

 protected:
  bool overrides_get_priority() const override { return true; }

 private:
  static bool driven(World& world, AiContext& ctx, Pawn& pawn) {
    return ctx.trees != nullptr && ctx.trees->externally_driven(world, ctx, pawn);
  }
};

template <class Node>
std::unique_ptr<ThinkNode> plain(ThinkNodeFields& fields, ThinkTreeBuilder&) {
  static_cast<void>(fields.string("reportStringOverride"));
  static_cast<void>(fields.string("crawlingReportStringOverride"));
  return std::make_unique<Node>();
}

}  // namespace

void add_ce_take_and_equip_factories(std::map<std::string, ThinkNodeFactory, std::less<>>& table) {
  table["JobGiver_TakeAndEquip"] = &plain<JobGiver_TakeAndEquip>;
}

}  // namespace rwsim
