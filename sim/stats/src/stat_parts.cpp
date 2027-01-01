// The StatPart subclasses the pack's stats use (StatPart.TransformValue) and
// the ConditionalStatAffecter subclasses of the pack's genes.

#include <algorithm>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>

#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/body_defs.hpp"
#include "rwsim/data/ce_comp_properties.hpp"
#include "rwsim/data/ce_defs.hpp"
#include "rwsim/data/damage_defs.hpp"
#include "rwsim/data/hediff_defs.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/stat_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/stats/stat_source.hpp"
#include "rwsim/world/invisibility.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/thing_class.hpp"
#include "stat_plan.hpp"

namespace rwsim::stats {

// MassUtility.GearAndInventoryMass.
float gear_and_inventory_mass(const StatSource& source, const StatDef& mass, const Pawn& pawn) {
  float gear = 0.0f;
  for (const Thing* apparel : pawn.apparel) gear += source.stat_value(*apparel, mass, true);
  for (const Thing* equipment : pawn.equipment) gear += source.stat_value(*equipment, mass, true);
  float inventory = 0.0f;
  for (const Thing* thing : pawn.inventory) {
    inventory += static_cast<float>(thing->stack_count) * source.stat_value(*thing, mass, true);
  }
  return gear + inventory;
}

namespace {

// PawnCapacityWorker_Sight.PartEfficiencySpecialWeight.
constexpr float kSightPartEfficiencySpecialWeight = 0.75f;
// StatPart_AddedBodyPartsMass.AddedBodyPartMassFactor.
constexpr float kAddedBodyPartMassFactor = 0.9f;

[[noreturn]] void throw_unmodelled(std::string_view part, const StatRequest& req, std::string_view what) {
  const std::string subject = req.has_thing() ? describe(*req.thing) : "def " + req.def->def_name;
  throw std::logic_error(std::string(part) + " of " + subject + " needs " + std::string(what) +
                         ", which the sim does not model");
}

// PawnOrCorpseStatUtility.TryGetPawnOrCorpseStat. Corpse.InnerPawn and
// IngestibleProperties.sourceDef are not in the sim, so a corpse request
// throws.
template <class PawnGetter, class DefGetter>
std::optional<float> pawn_or_corpse_stat(std::string_view part, const StatRequest& req, PawnGetter pawn_getter,
                                         DefGetter def_getter) {
  if (req.has_thing()) {
    if (const Pawn* pawn = as_pawn(*req.thing)) return pawn_getter(*pawn);
    if (req.thing->kind == ThingKind::Corpse) throw_unmodelled(part, req, "the corpse's inner pawn");
    return std::nullopt;
  }
  if (req.def->category == ThingCategory::Pawn) return def_getter(*req.def);
  if (req.def->is_corpse()) throw_unmodelled(part, req, "ingestible.sourceDef");
  return std::nullopt;
}

// Pawn.IsShambler includes a turned pawn and a corpse marked for raising.
bool is_shambler(const StatWorkerSource& source, const Pawn& pawn) {
  return rwsim::is_shambler(pawn) || health::has_hediff(pawn, source.of().shambler_corpse);
}

// PawnUtility.IsBiologicallyOrArtificiallyBlind.
bool biologically_or_artificially_blind(const StatWorkerSource& source, const Pawn& pawn) {
  if (!health::capable_of(source.world(), pawn, source.of().sight)) return true;
  for (const Thing* apparel : pawn.apparel) {
    if (apparel->def->apparel.value().blocks_vision) return true;
  }
  return false;
}

// StatPart_Glow.ActiveFor. Pawn.Ideo is null in the sim, so only genes can
// make a pawn ignore darkness.
bool glow_active_for(const StatWorkerSource& source, const StatPart_Glow& part, const Thing& thing) {
  if (const Pawn* pawn = as_pawn(thing)) {
    if (part.humanlike_only && !humanlike(*pawn)) return false;
    if (is_shambler(source, *pawn)) return false;
    if (part.ignore_if_incapable_of_sight && biologically_or_artificially_blind(source, *pawn)) return false;
    if (part.ignore_if_prefers_darkness && genes_ignore_darkness(*pawn)) return false;
  } else if (part.pawn_only) {
    return false;
  }
  return thing.spawned;
}

// StatPart_AddedBodyPartsMass.GetAddedBodyPartsMass.
float added_body_parts_mass(const StatWorkerSource& source, const Pawn& pawn) {
  float num = 0.0f;
  for (const HediffRecord& hediff : pawn.health.hediffs) {
    if (health::is_added_part(hediff) && hediff.def->spawn_thing_on_removed != nullptr) {
      num += source.stat_value_abstract(*hediff.def->spawn_thing_on_removed, source.of().mass, nullptr) *
             kAddedBodyPartMassFactor;
    }
  }
  return num;
}

// The gear's apparelStat value and its StatWorker.StatOffsetFromGear, as
// StatPart_GearStatOffset adds them.
float gear_stat_offset(const StatWorkerSource& source, const Thing& gear, const StatDef& stat) {
  return source.stat_value(gear, stat, true) + source.stat_offset_from_gear(gear, stat);
}

}  // namespace

PartKind part_kind(std::string_view class_name) {
  if (class_name == "StatPart_Quality") return PartKind::Quality;
  if (class_name == "StatPart_Stuff") return PartKind::Stuff;
  if (class_name == "StatPart_Age") return PartKind::Age;
  if (class_name == "StatPart_Glow") return PartKind::Glow;
  if (class_name == "StatPart_RevenantSpeed") return PartKind::RevenantSpeed;
  if (class_name == "StatPart_TerrainMoveSpeed") return PartKind::TerrainMoveSpeed;
  if (class_name == "StatPart_ShamblerCrawling") return PartKind::ShamblerCrawling;
  if (class_name == "StatPart_Deathresting") return PartKind::Deathresting;
  if (class_name == "StatPart_Slave") return PartKind::Slave;
  if (class_name == "StatPart_OverseerStatOffset") return PartKind::OverseerStatOffset;
  // Combat Extended's CarryBulk and CarryWeight name StatPart_Bodysize, which
  // the game's case-insensitive type lookup (GenTypes) resolves to
  // StatPart_BodySize; it binds as the base StatPart, and the class has no
  // fields of its own.
  if (class_name == "StatPart_BodySize" || class_name == "StatPart_Bodysize") return PartKind::BodySize;
  if (class_name == "StatPart_NaturalNotMissingBodyPartsCoverage") return PartKind::NaturalNotMissingBodyPartsCoverage;
  if (class_name == "StatPart_IsFlesh") return PartKind::IsFlesh;
  if (class_name == "StatPart_PlantGrowthNutritionFactor") return PartKind::PlantGrowthNutritionFactor;
  if (class_name == "StatPart_IsCorpseFresh") return PartKind::IsCorpseFresh;
  if (class_name == "StatPart_GearAndInventoryMass") return PartKind::GearAndInventoryMass;
  if (class_name == "StatPart_UnfinishedThingIngredientsMass") return PartKind::UnfinishedThingIngredientsMass;
  if (class_name == "StatPart_AddedBodyPartsMass") return PartKind::AddedBodyPartsMass;
  if (class_name == "StatPart_GearStatOffset") return PartKind::GearStatOffset;
  if (class_name == "StatPart_GearStatFactor") return PartKind::GearStatFactor;
  if (class_name == "StatPart_SightPsychicSensitivityOffset") return PartKind::SightPsychicSensitivityOffset;
  if (class_name == "StatPart_BlindPsychicSensitivityOffset") return PartKind::BlindPsychicSensitivityOffset;
  if (class_name == "StatPart_Pain") return PartKind::Pain;
  if (class_name == "StatPart_Health") return PartKind::Health;
  if (class_name == "StatPart_QualityConditional") return PartKind::QualityConditional;
  if (class_name == "StatPart_NaturalArmorDurability") return PartKind::NaturalArmorDurability;
  if (class_name == "StatPart_NonHumanParry") return PartKind::NonHumanParry;
  if (class_name == "StatPart_Bulk") return PartKind::Bulk;
  if (class_name == "StatPart_Attachments") return PartKind::Attachments;
  if (class_name == "Bipod_Recoil_StatPart") return PartKind::BipodRecoil;
  if (class_name == "Bipod_Sway_StatPart") return PartKind::BipodSway;
  if (class_name == "StatPart_StatMaxima") return PartKind::StatMaxima;
  if (class_name == "StatPart_StatMinima") return PartKind::StatMinima;
  if (class_name == "StatPart_LoadedAmmo") return PartKind::LoadedAmmo;
  if (class_name == "StatPart_ExtendedMagazine") return PartKind::ExtendedMagazine;
  if (class_name == "StatPart_WornByCorpse" || class_name == "StatPart_WeaponTraitsMarketValueOffset" ||
      class_name == "StatPart_Biocoded" || class_name == "StatPart_ReloadMarketValue" ||
      class_name == "StatPart_Genes") {
    return PartKind::ThingOnly;
  }
  return PartKind::Unsupported;
}

void transform_value(const StatWorkerSource& source, const PartPlan& plan, const StatRequest& req, float& val) {
  const World& world = source.world();
  const Pawn* pawn = req.has_thing() ? as_pawn(*req.thing) : nullptr;
  switch (plan.kind) {
    case PartKind::Quality: {
      const auto& part = static_cast<const StatPart_Quality&>(*plan.part);
      if (!(val <= 0.0f) || part.apply_to_negative_values) {
        float gain = val * part.factor(req.quality) - val;
        gain = mathf::min(gain, part.max_gain(req.quality));
        val += gain;
      }
      return;
    }
    case PartKind::Stuff: {
      const auto& part = static_cast<const StatPart_Stuff&>(*plan.part);
      const float power =
          req.stuff != nullptr ? source.stat_value_abstract(*req.stuff, *part.stuff_power_stat, nullptr) : 0.0f;
      // StatPart_Stuff.GetMultiplier: the thing's value, else the def's
      // value without stuff.
      const float multiplier = req.has_thing() ? source.stat_value(*req.thing, *part.multiplier_stat, true)
                                               : source.stat_value_abstract(*req.def, *part.multiplier_stat, nullptr);
      val += multiplier * power;
      return;
    }
    case PartKind::Age: {
      const auto& part = static_cast<const StatPart_Age&>(*plan.part);
      if (pawn == nullptr || (part.humanlike_only && !humanlike(*pawn))) return;
      // StatPart_Age.AgeMultiplier reads the whole biological years either way.
      const auto years = static_cast<float>(age_biological_years(*pawn));
      val *= part.curve.evaluate(part.use_biological_years ? years : years / race_props(*pawn).life_expectancy);
      return;
    }
    case PartKind::Glow: {
      const auto& part = static_cast<const StatPart_Glow&>(*plan.part);
      if (req.has_thing() && glow_active_for(source, part, *req.thing)) {
        val *= part.factor_from_glow_curve.evaluate(req.thing->map->glow_grid().ground_glow_at(req.thing->position));
      }
      return;
    }
    case PartKind::RevenantSpeed: {
      // StatPart_RevenantSpeed.GetFactor increases speed for 30 seconds after the reveal.
      if (!pawn || pawn->kind_def != &source.of().revenant || is_psychologically_invisible(world, *pawn)) return;
      const auto& times = pawn->health.invisibility;
      const int since = std::max(times.last_became_visible_tick, times.last_forced_visible_tick);
      if (since > 0) val *= mathf::lerp(1.0f, 2.8f, static_cast<float>(world.tick() - since) / 1800.0f);
      return;
    }
    case PartKind::Pain:
      // StatPart_Pain.TransformValue with PainFactor.
      if (pawn != nullptr) {
        val *= 1.0f + health::pain_total(*pawn) * static_cast<const StatPart_Pain&>(*plan.part).factor;
      }
      return;
    case PartKind::TerrainMoveSpeed:
      // StatPart_TerrainMoveSpeed.TransformValue is empty; the factor applies
      // in the path cost instead.
      return;
    case PartKind::ShamblerCrawling: {
      const auto& part = static_cast<const StatPart_ShamblerCrawling&>(*plan.part);
      if (pawn != nullptr && pawn->spawned && is_shambler(source, *pawn) && health::crawling(world, *pawn)) {
        val *= part.factor;
      }
      return;
    }
    case PartKind::Deathresting: {
      const auto& part = static_cast<const StatPart_Deathresting&>(*plan.part);
      // Pawn.Deathresting.
      if (pawn != nullptr && health::has_hediff(*pawn, source.of().deathrest)) val *= part.factor;
      return;
    }
    case PartKind::Slave:
      // StatPart_Slave.ActiveFor: Pawn.IsSlave.
      if (pawn != nullptr && pawn->is_slave()) val *= static_cast<const StatPart_Slave&>(*plan.part).factor;
      return;
    case PartKind::OverseerStatOffset:
      // StatPart_OverseerStatOffset.TryGetOffset adds the overseer's stat
      // (MechanitorUtility.GetOverseer), which only a colony mech has; colony
      // mechs and their mechanitors are not modelled, so no pawn has one.
      return;
    case PartKind::BodySize:
      if (const std::optional<float> size = pawn_or_corpse_stat(
              "StatPart_BodySize", req, [](const Pawn& p) { return body_size(p); },
              [](const ThingDef& def) { return def.race.value().base_body_size; })) {
        val *= *size;
      }
      return;
    case PartKind::NaturalNotMissingBodyPartsCoverage:
      if (const std::optional<float> coverage = pawn_or_corpse_stat(
              "StatPart_NaturalNotMissingBodyPartsCoverage", req,
              [](const Pawn& p) {
                return health::coverage_of_not_missing_natural_parts(p, health::body(p).core_part.value());
              },
              [](const ThingDef&) { return 1.0f; })) {
        val *= *coverage;
      }
      return;
    case PartKind::IsFlesh:
      if (const std::optional<float> is_flesh = pawn_or_corpse_stat(
              "StatPart_IsFlesh", req,
              [](const Pawn& p) { return race_props(p).is_flesh() ? 1.0f : 0.0f; },
              [](const ThingDef& def) { return def.race->is_flesh() ? 1.0f : 0.0f; })) {
        val *= *is_flesh;
      }
      return;
    case PartKind::PlantGrowthNutritionFactor:
      // StatPart_PlantGrowthNutritionFactor only changes Plant things; meals
      // and other food items take its native no-op branch. Plant growth state
      // is outside combat setup.
      if (req.has_thing() && req.thing->kind == ThingKind::Plant) {
        throw_unmodelled("StatPart_PlantGrowthNutritionFactor", req, "plant growth");
      }
      return;
    case PartKind::IsCorpseFresh:
      // Nutrition's StatPart_IsCorpseFresh is a no-op on meals and every
      // other non-corpse item. Corpse freshness state is outside combat.
      if (req.has_thing() && req.thing->kind == ThingKind::Corpse) {
        throw_unmodelled("StatPart_IsCorpseFresh", req, "corpse freshness");
      }
      return;
    case PartKind::GearAndInventoryMass:
      if (const std::optional<float> mass = pawn_or_corpse_stat(
              "StatPart_GearAndInventoryMass", req,
              [&](const Pawn& p) { return gear_and_inventory_mass(source, source.of().mass, p); },
              [](const ThingDef&) { return 0.0f; })) {
        val += *mass;
      }
      return;
    case PartKind::AddedBodyPartsMass:
      if (const std::optional<float> mass = pawn_or_corpse_stat(
              "StatPart_AddedBodyPartsMass", req, [&](const Pawn& p) { return added_body_parts_mass(source, p); },
              [](const ThingDef&) { return 0.0f; })) {
        val += *mass;
      }
      return;
    case PartKind::UnfinishedThingIngredientsMass:
      // UnfinishedThing.ingredients are not in the sim.
      if (req.has_thing() && is_a(*req.thing, "UnfinishedThing")) {
        throw_unmodelled("StatPart_UnfinishedThingIngredientsMass", req, "the unfinished thing's ingredients");
      }
      return;
    case PartKind::GearStatOffset: {
      const auto& part = static_cast<const StatPart_GearStatOffset&>(*plan.part);
      if (pawn == nullptr) return;
      const auto apply = [&](const Thing& gear) {
        const float value = gear_stat_offset(source, gear, *part.apparel_stat);
        val += part.subtract ? -value : value;
      };
      for (const Thing* apparel : pawn->apparel) apply(*apparel);
      if (const Thing* weapon = primary(*pawn); part.include_weapon && weapon != nullptr) apply(*weapon);
      return;
    }
    case PartKind::GearStatFactor: {
      const auto& part = static_cast<const StatPart_GearStatFactor&>(*plan.part);
      if (pawn == nullptr) return;
      for (const Thing* apparel : pawn->apparel) val *= source.stat_value(*apparel, *part.apparel_stat, true);
      if (const Thing* weapon = primary(*pawn); part.include_weapon && weapon != nullptr) {
        val *= source.stat_value(*weapon, *part.apparel_stat, true);
      }
      return;
    }
    case PartKind::SightPsychicSensitivityOffset: {
      const auto& part = static_cast<const StatPart_SightPsychicSensitivityOffset&>(*plan.part);
      if (pawn == nullptr) return;
      // PawnCapacityUtility.CalculateTagEfficiency with no maximum and no
      // lerp range, weighting the best sight source as the Sight worker does.
      const float sight = health::tag_efficiency(*pawn, "SightSource", std::numeric_limits<float>::max(), nullptr,
                                                 kSightPartEfficiencySpecialWeight);
      if (sight <= part.starts_at) {
        const float offset =
            genmath::lerp_double_clamped(part.starts_at, part.ends_at, part.min_bonus, part.max_bonus, sight);
        if (offset >= 0.01f) val += offset;
      }
      return;
    }
    case PartKind::BlindPsychicSensitivityOffset:
      // StatPart_BlindPsychicSensitivityOffset sums the precepts of the
      // pawn's ideoligion; Pawn.Ideo is null in the sim.
      return;
    case PartKind::Attachments:
      // CombatExtended.StatPart_Attachments: only a WeaponPlatformDef's thing
      // has attachment links; the Combat Extended pack names none.
      if (req.has_thing() && req.thing->def->class_name == "WeaponPlatformDef") {
        throw_unmodelled(plan.part->class_name, req, "weapon platform attachments");
      }
      return;
    case PartKind::BipodRecoil:
    case PartKind::BipodSway: {
      // CombatExtended.Bipod_Recoil_StatPart and Bipod_Sway_StatPart, with
      // Settings.bipodMechanics on: a weapon with a BipodComp (a thing
      // request) takes recoilMulton or swayMult while its bipod is set up
      // (IsSetUpRn), recoilMultoff or swayPenalty otherwise; a def with
      // CompProperties_BipodComp (a def request) takes recoilMulton or
      // swayMult. Any other weapon takes no factor.
      const bool recoil = plan.kind == PartKind::BipodRecoil;
      if (req.has_thing()) {
        if (!req.thing->bipod.has_value()) return;
        const auto* props = req.thing->def->comp_properties<CompProperties_BipodComp>();
        if (req.thing->bipod->is_set_up_rn) {
          val *= recoil ? props->recoil_multon : props->sway_mult;
        } else {
          val *= recoil ? props->recoil_multoff : props->sway_penalty;
        }
      } else if (const auto* props = req.def->comp_properties<CompProperties_BipodComp>()) {
        val *= recoil ? props->recoil_multon : props->sway_mult;
      }
      return;
    }
    case PartKind::StatMaxima:
    case PartKind::StatMinima: {
      // CombatExtended.StatPart_StatSelect.TransformValue: a pawn's value
      // against its worn apparel's stat (summed or each), its primary
      // weapon's, and the stat of the things its added parts leave when
      // removed (summed or each), keeping the higher (Maxima) or the lower
      // (Minima).
      if (pawn == nullptr) return;
      const auto& part = static_cast<const StatPart_StatSelect&>(*plan.part);
      const bool maxima = plan.kind == PartKind::StatMaxima;
      const auto select = [maxima](float first, float second) {
        return maxima ? mathf::max(first, second) : mathf::min(first, second);
      };
      if (part.apparel_stat != nullptr) {
        if (part.sum_apparels_stat) {
          float value = 0.0f;
          for (const Thing* apparel : pawn->apparel) {
            value += source.equipment_stat_cached(*plan.part, *apparel, *part.apparel_stat);
          }
          val = select(value, val);
        } else {
          for (const Thing* apparel : pawn->apparel) {
            val = select(val, source.equipment_stat_cached(*plan.part, *apparel, *part.apparel_stat));
          }
        }
      }
      if (const Thing* weapon = primary(*pawn); part.weapon_stat != nullptr && weapon != nullptr) {
        val = select(val, source.equipment_stat_cached(*plan.part, *weapon, *part.weapon_stat));
      }
      if (part.implant_stat != nullptr) {
        // StatPart_StatSelect.GetAddedPartStat: the abstract stat of the
        // added part's spawnThingOnRemoved.
        const auto added_part_stat = [&](const HediffRecord& hediff) -> std::optional<float> {
          if (!health::is_added_part(hediff) || hediff.def->spawn_thing_on_removed == nullptr) return std::nullopt;
          return source.stat_value_abstract(*hediff.def->spawn_thing_on_removed, *part.implant_stat, nullptr);
        };
        if (part.sum_implants_stat) {
          float value = 0.0f;
          for (const HediffRecord& hediff : pawn->health.hediffs) {
            if (const std::optional<float> stat = added_part_stat(hediff)) value += *stat;
          }
          val = select(value, val);
        } else {
          for (const HediffRecord& hediff : pawn->health.hediffs) {
            if (const std::optional<float> stat = added_part_stat(hediff)) val = select(val, *stat);
          }
        }
      }
      return;
    }
    case PartKind::QualityConditional: {
      // CombatExtended.StatPart_QualityConditional.TransformValue: StatPart_Quality's
      // rule unless the def's QualityConditionalModExt turns it off (no def of
      // the CE pack carries one).
      const auto& part = static_cast<const StatPart_QualityConditional&>(*plan.part);
      const auto* ext = req.def->mod_extension<QualityConditionalModExt>();
      if (ext != nullptr && !ext->use_quality_mult) return;
      if (!(val <= 0.0f) || part.apply_to_negative_values) {
        float gain = val * part.factor(req.quality) - val;
        gain = mathf::min(gain, part.max_gain(req.quality));
        val += gain;
      }
      return;
    }
    case PartKind::Health: {
      // StatPart_Curve.TransformValue with StatPart_Health.AppliesTo (a thing
      // that uses hit points and whose health affects its price) and
      // CurveXGetter, the hit points over Thing.MaxHitPoints.
      const auto& part = static_cast<const StatPart_Health&>(*plan.part);
      if (req.has_thing() && req.thing->def->use_hit_points && req.thing->def->health_affects_price) {
        const int max_hit_points = mathf::round_to_int(source.stat_value(*req.thing, source.of().max_hit_points, true));
        val *= part.curve.evaluate(static_cast<float>(req.thing->hit_points) / static_cast<float>(max_hit_points));
      }
      return;
    }
    case PartKind::NaturalArmorDurability:
    case PartKind::NonHumanParry:
    case PartKind::Bulk:
    case PartKind::LoadedAmmo:
    case PartKind::ExtendedMagazine:
      ce_transform_value(source, plan, req, val);
      return;
    case PartKind::ThingOnly: {
      // Each of these parts reads state of its request's thing and does
      // nothing without one or on a thing without that state:
      // StatPart_WornByCorpse an apparel's WornByCorpse,
      // StatPart_WeaponTraitsMarketValueOffset a CompBladelinkWeapon's traits,
      // StatPart_ReloadMarketValue a reloadable comp's charges and
      // StatPart_Genes a genepack's genes, none of which the sim keeps: such a
      // thing throws. StatPart_Biocoded zeroes the value of a biocoded thing
      // (CompBiocodable.IsBiocoded: Thing::biocoded_for).
      if (!req.has_thing()) return;
      const Thing& thing = *req.thing;
      const std::string& name = plan.part->class_name;
      if (name == "StatPart_Biocoded") {
        if (thing.biocoded_for != nullptr) val *= 0.0f;
        return;
      }
      const auto has_props = [&](std::string_view class_name) {
        return std::ranges::any_of(thing.def->comps, [&](const Poly<CompProperties>& comp) {
          return comp != nullptr && comp->class_name == class_name;
        });
      };
      bool reads = false;
      if (name == "StatPart_WornByCorpse") reads = thing.def->is_apparel();
      if (name == "StatPart_WeaponTraitsMarketValueOffset") {
        reads = has_comp_class(*thing.def, "CompBladelinkWeapon");
      }
      if (name == "StatPart_ReloadMarketValue") {
        reads = has_props("CompProperties_ApparelReloadable") ||
                has_props("CompProperties_EquippableAbilityReloadable");
      }
      if (name == "StatPart_Genes") reads = is_a(thing, "Genepack");
      if (reads) throw_unmodelled(name, req, "its thing's state");
      return;
    }
    case PartKind::Unsupported:
      break;
  }
  throw std::logic_error("stat part class " + plan.part->class_name + " is not modelled");
}

bool affecter_applies(const ConditionalStatAffecter& affecter, const StatRequest& req) {
  const Pawn* pawn = req.has_thing() ? as_pawn(*req.thing) : nullptr;
  const auto clothed = [&] {
    for (const Thing* apparel : pawn->apparel) {
      if (apparel->def->apparel.value().counts_as_clothing_for_nudity) return true;
    }
    return false;
  };
  const std::string& name = affecter.class_name;
  if (name == "ConditionalStatAffecter_Clothed") return pawn != nullptr && clothed();
  if (name == "ConditionalStatAffecter_Unclothed") return pawn == nullptr || !clothed();
  if (name == "ConditionalStatAffecter_InSunlight") {
    // SanguophageUtility.InSunlight.
    if (!req.has_thing() || !req.thing->spawned) return false;
    const Map& map = *req.thing->map;
    const Cell cell = req.thing->position;
    return cell.in_bounds(map.size()) && !map.roof_grid().roofed(cell) && map.conditions.sky_glow > 0.1f;
  }
  if (name == "ConditionalStatAffecter_InSpace" || name == "ConditionalStatAffecter_NotInSpace") {
    // The simulator's orbital map flag is its static space layer.
    const bool in_space = pawn != nullptr && pawn->map != nullptr && pawn->map->vacuum() != nullptr;
    return name == "ConditionalStatAffecter_InSpace" ? in_space : !in_space;
  }
  throw std::logic_error("conditional stat affecter class " + name + " is not modelled");
}

}  // namespace rwsim::stats
