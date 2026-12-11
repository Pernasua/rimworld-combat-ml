// Combat Extended's stat workers and parts (CE 1.6.7.4.0,
// Source/CombatExtended/CombatExtended/StatWorkers and StatParts) that its
// armor and melee rules reach, with MassBulkUtility's factors.

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "rwsim/core/simple_curve.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/body_defs.hpp"
#include "rwsim/data/ce_comp_properties.hpp"
#include "rwsim/data/ce_defs.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/stat_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/stats/ce_stat_def_of.hpp"
#include "rwsim/stats/stat_def_of.hpp"
#include "rwsim/stats/stat_source.hpp"
#include "rwsim/world/ce_weather.hpp"
#include "rwsim/world/listener.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/thing_class.hpp"
#include "rwsim/world/world.hpp"
#include "stat_plan.hpp"

namespace rwsim::stats {

namespace {

// StatWorker_WeaponToughness.parryChanceFactor.
constexpr float kParryChanceFactor = 5.0f;
// StatWorker_MoveSpeed.CrouchWalkFactor.
constexpr float kCrouchWalkFactor = 0.67f;

// ApparelProperties.HumanBodyCoverage of every apparel def, by the def's
// index: the coverageAbs of the parts of BodyDefOf.Human the apparel covers
// (CoversBodyPart), summed in AllParts' order, as the def's
// cachedHumanBodyCoverage keeps it.
struct HumanBodyCoverage {
  explicit HumanBodyCoverage(const DataPack& pack);
  std::vector<float> by_index;
};

// MassBulkUtility.MoveSpeedFactor.
float move_speed_factor(float weight, float weight_capacity) {
  float t = weight / weight_capacity;
  if (std::isnan(t)) t = 1.0f;
  if (t <= 0.25f) return 1.0f;
  return mathf::lerp(1.0f, 0.75f, t);
}

// MassBulkUtility.DodgeChanceFactor, HitChanceBulkFactor and DodgeWeightFactor:
// 1 while the load is at most the threshold's share of the capacity, else the
// lerp from 1 toward the floor over the share (at most 1), rounded to the
// hundredth by Math.Round(double, 2).
float load_factor(float load, float capacity, float threshold, float floor) {
  const float share = load / capacity;
  if (share <= threshold) return 1.0f;
  // Math.Min(float, float) returns a NaN share as it is, as std::min does.
  return static_cast<float>(sysmath::round(mathf::lerp(1.0f, floor, std::min(share, 1.0f)), 2));
}

// MassBulkUtility.EncumberPenalty.
float encumber_penalty(float weight, float weight_capacity) {
  if (!(weight > weight_capacity)) return 0.0f;
  const float share = weight / weight_capacity;
  if (share == std::numeric_limits<float>::infinity()) return 1.0f;
  return share - 1.0f;
}

HumanBodyCoverage::HumanBodyCoverage(const DataPack& pack) {
  const BodyDef& human = pack.get<BodyDef>("Human");
  by_index.assign(pack.defs<ThingDef>().size(), 0.0f);
  for (const ThingDef& def : pack.defs<ThingDef>()) {
    if (!def.apparel.has_value()) continue;
    float coverage = 0.0f;
    for (const BodyPartRecord* part : human.all_parts) {
      for (const BodyPartGroupDef* group : def.apparel->body_part_groups) {
        if (part->is_in_group(group)) {
          coverage += part->coverage_abs;
          break;
        }
      }
    }
    by_index[def.index] = coverage;
  }
}

// CompSuppressable.IsCrouchWalking: the comp's isCrouchWalking while the
// pawn can react to suppression, which combat answers through the
// WorldListener (a busy stance's verb is combat's).
bool crouch_walking(const StatWorkerSource& source, const Pawn& pawn) {
  const World& world = source.world();
  return pawn.combat.ce.suppressable.has_value() && pawn.combat.ce.suppressable->is_crouch_walking &&
         world.listener != nullptr && world.listener->can_react_to_suppression(world, pawn);
}

// ThingWithComps.TryGetComp<CompInventory>: the def's CompProperties_Inventory
// makes one, on a pawn (CompInventory.parentPawn).
const Pawn* inventory_pawn(const Thing& thing) {
  if (thing.def->comp_properties<CompProperties_Inventory>() == nullptr) return nullptr;
  const Pawn* pawn = as_pawn(thing);
  if (pawn == nullptr) throw std::logic_error("CompInventory on " + describe(thing) + ", which is not a pawn");
  return pawn;
}

// ApparelProperties.CoversBodyPart.
bool covers_body_part(const Thing& apparel, const BodyPartRecord& part) {
  for (const BodyPartGroupDef* group : apparel.def->apparel.value().body_part_groups) {
    if (part.is_in_group(group)) return true;
  }
  return false;
}

// StatPart_NaturalArmorDurability.TransformValue over a thing's
// CompArmorDurability, which only pawns carry (the C# casts to Pawn).
void natural_armor_durability(const StatWorkerSource& source, const PartPlan& plan, const StatRequest& req,
                              float& val) {
  if (val == 0.0f || !req.has_thing() || !req.thing->armor_durability.has_value()) return;
  if (as_pawn(*req.thing) == nullptr) {
    throw std::logic_error("StatPart_NaturalArmorDurability casts " + describe(*req.thing) + " to a pawn");
  }
  const auto& props = *req.thing->def->comp_properties<CompProperties_ArmorDurability>();
  // getMinArmorExplicit and getMinArmor.
  float explicit_min = -1.0f;
  if (plan.stat == &source.of().armor_rating_sharp) {
    explicit_min = props.min_armor_value_sharp;
  } else if (plan.stat == &source.of().armor_rating_blunt) {
    explicit_min = props.min_armor_value_blunt;
  } else if (plan.stat == &source.of().armor_rating_heat) {
    explicit_min = props.min_armor_value_heat;
  } else if (plan.stat == &CeStatDefOf::of(source.pack()).armor_rating_electric) {
    explicit_min = props.min_armor_value_electric;
  }
  const float min_armor = explicit_min >= 0.0f ? explicit_min : props.min_armor_pct * val;
  // CompArmorDurability.curDurabilityPercent.
  const auto percent =
      static_cast<float>(sysmath::round(req.thing->armor_durability->cur_durability / props.durability, 2));
  val -= (val - min_armor) * (1.0f - percent);
  if (val < min_armor) val = min_armor;
}

// StatPart_NonHumanParry.TransformValue: a non-humanlike pawn carrying no
// inventory parries more for every not missing body part in the groups its
// race's tools are linked to (HeadAttackTool aside).
void non_human_parry(const StatWorkerSource& source, const StatRequest& req, float& val) {
  const Pawn* pawn = req.has_thing() ? as_pawn(*req.thing) : nullptr;
  if (pawn == nullptr || humanlike(*pawn) || !pawn->inventory.empty()) return;
  const std::vector<Tool>& tools = pawn->def->tools;
  if (tools.empty()) return;
  // GetNonHumanParryBonus.
  const BodyPartGroupDef* head_attack_tool = &CeStatDefOf::of(source.pack()).head_attack_tool;
  std::vector<const BodyPartGroupDef*> groups;
  for (const Tool& tool : tools) {
    const BodyPartGroupDef* group = tool.linked_body_parts_group;
    if (group != nullptr && group != head_attack_tool && std::ranges::find(groups, group) == groups.end()) {
      groups.push_back(group);
    }
  }
  int match_count = 0;
  for (const BodyPartRecord* part : health::not_missing_parts(*pawn)) {
    if (std::ranges::any_of(groups, [&](const BodyPartGroupDef* group) { return part->is_in_group(group); })) {
      ++match_count;
    }
  }
  val *= 1.0f + static_cast<float>(match_count);
}

// StatPart_Bulk.TransformValue: the carried bulk's MassBulkUtility.HitChanceBulkFactor,
// which only raises a negative value before post-processing.
void bulk(const StatWorkerSource& source, const StatRequest& req, float& val) {
  if (!req.has_thing()) return;
  const Pawn* pawn = inventory_pawn(*req.thing);
  if (pawn == nullptr) return;
  const float capacity = source.stat_value(*pawn, CeStatDefOf::of(source.pack()).carry_bulk, true);
  const float multiplier = load_factor(pawn->combat.ce.inventory_bulk, capacity, 0.25f, 0.75f);
  val *= val > 0.0f ? multiplier : 1.0f + (1.0f - multiplier);
}

[[noreturn]] void throw_unmodelled(std::string_view part, const StatRequest& req, std::string_view what) {
  const std::string subject = req.has_thing() ? describe(*req.thing) : "def " + req.def->def_name;
  throw std::logic_error(std::string(part) + " of " + subject + " needs " + std::string(what) +
                         ", which the sim does not model (docs/ARCHITECTURE.md, Combat Extended deferrals)");
}

// CombatExtended.StatPart_LoadedAmmo.TransformValue: the rounds a thing's
// CompAmmoUser holds add the round's abstract stat times the magazine count
// (TryGetValue), times the AmmoUser's loadedAmmoBulkFactor for Bulk, and
// nothing when that comes to 0. CurrentAmmo is the loaded round while the
// weapon uses ammo (UseAmmo: an ammo set, with Settings.enableAmmoSystem on).
// A weapon with an under-barrel launcher (CompUnderBarrel) adds its other
// magazine's rounds; nothing the sim runs switches a launcher (the switch is
// the player's gizmo and VerbShootCE_AdvancedUBGL, which is not ported), so
// the launcher's magazine stays empty (UnderBarrelLoadedAmmo null,
// UnderBarrelMagCount 0) and adds nothing.
void loaded_ammo(const StatWorkerSource& source, const PartPlan& plan, const StatRequest& req, float& val) {
  if (!req.has_thing()) return;
  const Thing& thing = *req.thing;
  if (!thing.ammo_user.has_value()) return;
  const auto& props = *thing.def->comp_properties<CompProperties_AmmoUser>();
  const ThingDef* loaded = props.ammo_set != nullptr ? thing.ammo_user->current_ammo : nullptr;
  if (loaded == nullptr) return;
  float num =
      source.stat_value_abstract(*loaded, *plan.stat, nullptr) * static_cast<float>(thing.ammo_user->cur_mag_count);
  if (plan.stat == &CeStatDefOf::of(source.pack()).bulk) num *= props.loaded_ammo_bulk_factor;
  if (num != 0.0f) val += num;
}

// CombatExtended.StatPart_ExtendedMagazine.TransformValue: a unique weapon's
// CustomWeaponTraitDefs scale its magazine and add to it. Weapon traits are
// deferred with CompUniqueWeapon's (docs/ARCHITECTURE.md, Combat), so a thing
// with the comp throws.
void extended_magazine(const PartPlan& plan, const StatRequest& req) {
  if (req.has_thing() && has_comp_class(*req.thing->def, "CompUniqueWeapon")) {
    throw_unmodelled(plan.part->class_name, req, "the unique weapon's traits");
  }
}

// StatWorker_WeaponToughness.GetHolderToughnessFactor: the holder's
// MeleeParryChance with its apparel and equipment taken away for the call (the
// C# nulls Pawn.apparel and Pawn.equipment and restores them afterward), times
// parryChanceFactor.
float holder_toughness_factor(const StatWorkerSource& source, const Pawn& holder) {
  auto& pawn = const_cast<Pawn&>(holder);
  struct Restore {
    Pawn& pawn;
    std::vector<Thing*> apparel;
    std::vector<Thing*> equipment;
    ~Restore() {
      pawn.apparel = std::move(apparel);
      pawn.equipment = std::move(equipment);
    }
  } restore{pawn, std::exchange(pawn.apparel, {}), std::exchange(pawn.equipment, {})};
  return source.stat_value(pawn, CeStatDefOf::of(source.pack()).melee_parry_chance, true) * kParryChanceFactor;
}

}  // namespace

float ce_body_part_armor_unfinalized(const StatRequest& req, bool sharp) {
  // StatWorker_BodyPartDensity.GetValueUnfinalized: the worker's own base
  // value (StatWorker_BodyPartSharpArmor and _BluntArmor.GetBaseValueFor, by
  // whether the race is flesh) times the pawn's health scale, and nothing
  // else of the base worker.
  const Pawn* pawn = req.has_thing() ? as_pawn(*req.thing) : nullptr;
  if (pawn == nullptr) throw std::logic_error("StatWorker_BodyPartDensity casts its request's thing to a pawn");
  const bool flesh = race_props(*pawn).is_flesh();
  const float base = sharp ? 20.0f * (flesh ? 0.011f : 0.2f) : (flesh ? 0.72f : 2.0f);
  return base * health_scale(*pawn);
}

float ce_move_speed_unfinalized(const StatWorkerSource& source, const StatRequest& req, const StatDef& stat) {
  // CombatExtended.StatWorker_MoveSpeed.GetValueUnfinalized over a pawn with
  // CompInventory: MoveSpeed takes GetStatFactor, MeleeDodgeChance the bulk
  // and weight dodge factors and, overloaded, the encumbrance penalty.
  float value = plain_value_unfinalized(source, req, stat);
  if (!req.has_thing()) return value;
  const Pawn* pawn = inventory_pawn(*req.thing);
  if (pawn == nullptr) return value;
  const CeStatDefOf& ce = CeStatDefOf::of(source.pack());
  const float weight = pawn->combat.ce.inventory_weight;
  const float weight_capacity = source.stat_value(*pawn, ce.carry_weight, true);
  if (&stat != &source.of().melee_dodge_chance) {
    // GetStatFactor: the load's factor, then CrouchWalkFactor while the pawn
    // crouch-walks (CompSuppressable.IsCrouchWalking).
    float factor =
        mathf::clamp(move_speed_factor(weight, weight_capacity) - encumber_penalty(weight, weight_capacity), 0.5f, 1.0f);
    if (crouch_walking(source, *pawn)) factor *= kCrouchWalkFactor;
    value *= factor;
    return value;
  }
  const float bulk_capacity = source.stat_value(*pawn, ce.carry_bulk, true);
  value *= load_factor(pawn->combat.ce.inventory_bulk, bulk_capacity, 0.5f, 0.87f);
  value *= load_factor(weight, weight_capacity, 0.25f, 0.87f);
  if (weight > weight_capacity) value -= encumber_penalty(weight, weight_capacity);
  return value;
}

float ce_magazine_unfinalized(const StatRequest& req) {
  // CombatExtended.StatWorker_Magazine.GetValueUnfinalized. A thing's
  // CompAmmoUser.Props are its def's (no CompAmmosetSwitcher swaps them: the
  // pack has none), so the value is the magazineSize of GunDef's
  // CompProperties_AmmoUser: the turret gun's for a turret def
  // (BuildingProperties.IsTurret), else the def's own; 0 without one.
  const ThingDef* gun = req.def;
  if (gun->building.has_value() && gun->building->turret_gun_def != nullptr) gun = gun->building->turret_gun_def;
  const auto* props = gun->comp_properties<CompProperties_AmmoUser>();
  return props != nullptr ? static_cast<float>(props->magazine_size) : 0.0f;
}

float ce_work_speed_global_unfinalized(const StatWorkerSource& source, const StatRequest& req, const StatDef& stat) {
  // CombatExtended.StatWorker_WorkSpeedGlobal.GetValueUnfinalized: times
  // CompInventory.workSpeedFactor, MassBulkUtility.WorkSpeedFactor of the
  // bulk against CarryBulk (1 up to 35% of it, then the lerp toward 0.75 over
  // the share above).
  const float value = plain_value_unfinalized(source, req, stat);
  if (!req.has_thing()) return value;
  const Pawn* pawn = inventory_pawn(*req.thing);
  if (pawn == nullptr) return value;
  const float bulk = pawn->combat.ce.inventory_bulk;
  const float capacity = source.stat_value(*pawn, CeStatDefOf::of(source.pack()).carry_bulk, true);
  if (bulk / capacity <= 0.35f) return value;
  return value * mathf::lerp(1.0f, 0.75f, bulk / capacity - 0.35f);
}

float ce_flammability_unfinalized(const StatWorkerSource& source, const StatRequest& req, const StatDef& stat) {
  // CombatExtended.StatWorker_Flammability.GetValueUnfinalized.
  const float flammability = plain_value_unfinalized(source, req, stat);
  if (!req.has_thing()) return flammability;
  if (req.thing->kind == ThingKind::Plant) {
    // GetPrecipitationFactorFor: the humidity curve (0, flammabilityHumidityMin),
    // (0.5, flammabilityHumidityHalf), (1, flammabilityHumidityMax) of the
    // FireSpread values at the map's WeatherTracker.HumidityPercent.
    const World& world = source.world();
    const FireSpreadExtension& values = fire_spread_values(world);
    const SimpleCurve curve = SimpleCurve::sorted({{0.0f, values.flammability_humidity_min},
                                                   {0.5f, values.flammability_humidity_half},
                                                   {1.0f, values.flammability_humidity_max}});
    // plant.MapHeld: the world's one map.
    const CeWeatherTracker* tracker = world.map().weather_tracker();
    if (tracker == nullptr) throw std::logic_error("StatWorker_Flammability needs the map's CE WeatherTracker");
    return flammability * curve.evaluate(humidity_percent(world, *tracker));
  }
  const Pawn* pawn = as_pawn(*req.thing);
  if (pawn == nullptr || pawn->apparel.empty()) return flammability;
  // GetApparelAdjustFor: over the body's parts, the least flammable apparel
  // covering each (SortBy then First) weighed by the part's coverage.
  float apparel_flammability = 0.0f;
  float apparel_coverage = 0.0f;
  for (const BodyPartRecord* part : health::body(*pawn).all_parts) {
    bool covered = false;
    float least = 0.0f;
    for (const Thing* apparel : pawn->apparel) {
      if (!covers_body_part(*apparel, *part)) continue;
      const float value = source.stat_value(*apparel, stat, true);
      if (!covered || value < least) least = value;
      covered = true;
    }
    if (!covered) continue;
    apparel_flammability += least * part->coverage_abs;
    apparel_coverage += part->coverage_abs;
  }
  apparel_flammability += flammability * (1.0f - apparel_coverage);
  return flammability - (1.0f - apparel_flammability);
}

float ce_armor_coverage_unfinalized(const StatWorkerSource& source, const StatRequest& req) {
  // CombatExtended.StatWorker_ArmorCoverage.GetValueUnfinalized: each worn
  // apparel's ArmorRating_Sharp times its HumanBodyCoverage, summed in worn
  // order; nothing of the base worker. The C# casts the request's thing to
  // a pawn.
  const Pawn* pawn = req.has_thing() ? as_pawn(*req.thing) : nullptr;
  if (pawn == nullptr) throw std::logic_error("StatWorker_ArmorCoverage casts its request's thing to a pawn");
  const HumanBodyCoverage& coverage = source.pack().derived<HumanBodyCoverage>();
  float weighted_armor = 0.0f;
  for (const Thing* apparel : pawn->apparel) {
    weighted_armor += source.stat_value(*apparel, source.of().armor_rating_sharp, true) *
                      coverage.by_index[apparel->def->index];
  }
  return weighted_armor;
}

void ce_weapon_toughness_finalize(const StatWorkerSource& source, const StatRequest& req, const StatPlan& plan,
                                  float& val) {
  // CombatExtended.StatWorker_WeaponToughness.FinalizeValue replaces the base:
  // for a thing only, the parts, the stuff's toughness multiplier and the
  // holder's parry skill; no post-processing, rounding or clamp.
  if (!req.has_thing()) return;
  for (const PartPlan& part : plan.parts) transform_value(source, part, req, val);
  const Thing& thing = *req.thing;
  if (thing.stuff != nullptr) {
    if (const auto* ext = thing.stuff->mod_extension<StuffToughnessMultiplierExtensionCE>()) {
      val *= ext->toughness_multiplier;
    }
  }
  // CompEquippable.Holder, the pawn whose equipment tracker holds the thing,
  // when that pawn's primary is the thing.
  const Pawn* holder = thing.holder != nullptr ? as_pawn(*thing.holder) : nullptr;
  if (holder != nullptr && has_comp_class(*thing.def, "CompEquippable") && primary(*holder) == &thing) {
    val *= holder_toughness_factor(source, *holder);
  }
}

void ce_transform_value(const StatWorkerSource& source, const PartPlan& part, const StatRequest& req, float& val) {
  switch (part.kind) {
    case PartKind::NaturalArmorDurability: natural_armor_durability(source, part, req, val); return;
    case PartKind::NonHumanParry: non_human_parry(source, req, val); return;
    case PartKind::Bulk: bulk(source, req, val); return;
    case PartKind::LoadedAmmo: loaded_ammo(source, part, req, val); return;
    case PartKind::ExtendedMagazine: extended_magazine(part, req); return;
    default: break;
  }
  throw std::logic_error("stat part class " + part.part->class_name + " is not one of Combat Extended's");
}

}  // namespace rwsim::stats
