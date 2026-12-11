#pragma once

// Internal to the stats area: how StatWorkerSource evaluates each StatDef,
// resolved from the worker and part class names once per pack, and the entry
// points the worker, part and affecter files share.

#include <cstdint>
#include <string_view>
#include <vector>

#include "rwsim/data/def_fwd.hpp"
#include "rwsim/stats/stat_request.hpp"

namespace rwsim {
struct ConditionalStatAffecter;
struct StatPart;
}  // namespace rwsim

namespace rwsim::stats {

class StatWorkerSource;

// StatDef.workerClass. ShootingAccuracy only overrides the explanation, so it
// evaluates as the plain StatWorker.
enum class WorkerKind : std::uint8_t {
  Plain,
  VacuumResistance,
  MarketValue,
  MeleeDps,
  MeleeArmorPenetration,
  MeleeAverageDps,
  MeleeAverageArmorPenetration,
  MeleeDamageAmountTrap,
  // Combat Extended's (CE 1.6.7.4.0, Source/CombatExtended/CombatExtended/StatWorkers).
  // StatWorker_ArmorPartial overrides only the explanation and the label, so
  // it evaluates as Plain; StatWorker_MeleeStats as Plain but for IsDisabledFor.
  CeMeleeStats,
  CeBodyPartSharpArmor,
  CeBodyPartBluntArmor,
  CeWeaponToughness,
  CeMoveSpeed,
  CeFlammability,
  CeArmorCoverage,
  CeMagazine,
  CeWorkSpeedGlobal,
  Unsupported,
};

// StatPart subclasses. ThingOnly are the MarketValue parts that read state the
// sim does not model (apparel worn by corpses, weapon traits, biocoding,
// reloadables, genepack genes): each is a no-op on an abstract request.
enum class PartKind : std::uint8_t {
  Quality,
  Stuff,
  Age,
  Glow,
  RevenantSpeed,
  TerrainMoveSpeed,
  ShamblerCrawling,
  Deathresting,
  BodySize,
  NaturalNotMissingBodyPartsCoverage,
  IsFlesh,
  PlantGrowthNutritionFactor,
  IsCorpseFresh,
  GearAndInventoryMass,
  UnfinishedThingIngredientsMass,
  AddedBodyPartsMass,
  GearStatOffset,
  GearStatFactor,
  SightPsychicSensitivityOffset,
  BlindPsychicSensitivityOffset,
  Pain,
  Slave,
  OverseerStatOffset,
  ThingOnly,
  // StatPart_Health (a StatPart_Curve), which reads its thing's hit points.
  Health,
  // Combat Extended's.
  QualityConditional,
  NaturalArmorDurability,
  NonHumanParry,
  Bulk,
  Attachments,
  BipodRecoil,
  BipodSway,
  StatMaxima,
  StatMinima,
  LoadedAmmo,
  ExtendedMagazine,
  Unsupported,
};

struct PartPlan {
  PartKind kind = PartKind::Unsupported;
  const StatPart* part = nullptr;
  // StatPart.parentStat.
  const StatDef* stat = nullptr;
};

struct StatPlan {
  const StatDef* def = nullptr;
  WorkerKind worker = WorkerKind::Unsupported;
  std::vector<PartPlan> parts;
  bool immutable = false;
  // An immutable stat whose value StatWorkerSource keeps per thing (the
  // game's StatWorker.immutableStatCache): immutable and named by no hediff
  // stage's statOffsetsBySeverity or statFactorsBySeverity, the one modifier
  // list StatDef.PopulateMutableStats leaves out and the sim reads.
  bool cached = false;
};

// stat_worker.cpp: StatWorker.GetValueUnfinalized, the base the subclass
// workers call.
float plain_value_unfinalized(const StatWorkerSource& source, const StatRequest& req, const StatDef& stat);

// stat_parts.cpp: the part kind of a StatPart class name, StatPart.TransformValue,
// and ConditionalStatAffecter.Applies.
PartKind part_kind(std::string_view class_name);
void transform_value(const StatWorkerSource& source, const PartPlan& part, const StatRequest& req, float& val);
bool affecter_applies(const ConditionalStatAffecter& affecter, const StatRequest& req);

// stat_workers.cpp: the GetValueUnfinalized overrides.
float market_value_unfinalized(const StatWorkerSource& source, const StatRequest& req, const StatDef& stat);
float melee_dps(const StatWorkerSource& source, const StatRequest& req, bool apply_post_process);
float melee_armor_penetration(const StatWorkerSource& source, const StatRequest& req);
float melee_average_dps(const StatWorkerSource& source, const StatRequest& req);
float melee_average_armor_penetration(const StatWorkerSource& source, const StatRequest& req);
float melee_damage_amount_trap(const StatWorkerSource& source, const StatRequest& req, const StatDef& stat);

// ce_stats.cpp: Combat Extended's workers and parts.
float ce_body_part_armor_unfinalized(const StatRequest& req, bool sharp);
float ce_move_speed_unfinalized(const StatWorkerSource& source, const StatRequest& req, const StatDef& stat);
float ce_flammability_unfinalized(const StatWorkerSource& source, const StatRequest& req, const StatDef& stat);
float ce_armor_coverage_unfinalized(const StatWorkerSource& source, const StatRequest& req);
float ce_magazine_unfinalized(const StatRequest& req);
float ce_work_speed_global_unfinalized(const StatWorkerSource& source, const StatRequest& req, const StatDef& stat);
// StatWorker_WeaponToughness.FinalizeValue, which replaces the base's.
void ce_weapon_toughness_finalize(const StatWorkerSource& source, const StatRequest& req, const StatPlan& plan,
                                  float& val);
void ce_transform_value(const StatWorkerSource& source, const PartPlan& part, const StatRequest& req, float& val);

}  // namespace rwsim::stats
