#include "rwsim/sight/shot_report.hpp"

#include <optional>
#include <stdexcept>

#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/stat_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/world/gen_grid.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/run_and_gun.hpp"
#include "rwsim/world/stat_source.hpp"
#include "rwsim/world/thing.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim {

namespace {

// GasUtility.BlindingGasAccuracyPenalty.
constexpr float kBlindingGasAccuracyPenalty = 0.7f;

const StatDef& stat(const World& world, std::string_view name) { return world.pack().get<StatDef>(name); }

float stat_value(const World& world, const Thing& thing, std::string_view name) {
  if (world.stats == nullptr) throw std::logic_error("ShotReport requires an installed StatSource");
  return world.stats->stat_value(thing, stat(world, name), true);
}

}  // namespace

float weapon_accuracy(const World& world, const VerbProperties& verb, const Thing* equipment, float distance) {
  // RunAndGun.VerbProperties_AdjustedAccuracy affects just the held weapon.
  const Pawn* owner = world.run_and_gun && equipment && equipment->holder ? as_pawn(*equipment->holder) : nullptr;
  const bool moving = owner && primary(*owner) == equipment && shooting_on_the_move(world, *owner);
  const auto accuracy_at = [&](std::string_view stat_name, float base) {
    if (equipment == nullptr) return base;
    const float accuracy = stat_value(world, *equipment, stat_name);
    return moving ? accuracy * 0.9f : accuracy;
  };
  const float touch = accuracy_at("AccuracyTouch", verb.accuracy_touch);
  if (distance <= 3.0f) return touch;
  const float short_range = accuracy_at("AccuracyShort", verb.accuracy_short);
  if (distance <= 12.0f) return mathf::lerp(touch, short_range, (distance - 3.0f) / 9.0f);
  const float medium = accuracy_at("AccuracyMedium", verb.accuracy_medium);
  if (distance <= 25.0f) return mathf::lerp(short_range, medium, (distance - 12.0f) / 13.0f);
  const float long_range = accuracy_at("AccuracyLong", verb.accuracy_long);
  if (distance <= 40.0f) return mathf::lerp(medium, long_range, (distance - 25.0f) / 15.0f);
  return long_range;
}

float forced_miss_radius(const World& world, const VerbProperties& verb) {
  if (verb.is_mortar && verb.forced_miss_radius_classic_mortars >= 0.0f && world.difficulty != nullptr &&
      world.difficulty->classic_mortars) {
    return verb.forced_miss_radius_classic_mortars;
  }
  return verb.forced_miss_radius;
}

float hit_factor_from_shooter(const World& world, const Thing& caster, float distance) {
  const bool is_pawn = as_pawn(caster) != nullptr;
  const float accuracy = stat_value(world, caster, is_pawn ? "ShootingAccuracyPawn" : "ShootingAccuracyTurret");
  float factor = mathf::pow(accuracy, distance);
  if (is_pawn) {
    const float touch = stat_value(world, caster, "ShootingAccuracyFactor_Touch");
    if (distance <= 3.0f) {
      factor *= touch;
    } else {
      const float short_range = stat_value(world, caster, "ShootingAccuracyFactor_Short");
      if (distance <= 12.0f) {
        factor *= mathf::lerp(touch, short_range, (distance - 3.0f) / 9.0f);
      } else {
        const float medium = stat_value(world, caster, "ShootingAccuracyFactor_Medium");
        if (distance <= 25.0f) {
          factor *= mathf::lerp(short_range, medium, (distance - 12.0f) / 13.0f);
        } else {
          const float long_range = stat_value(world, caster, "ShootingAccuracyFactor_Long");
          factor *= distance <= 40.0f ? mathf::lerp(medium, long_range, (distance - 25.0f) / 15.0f) : long_range;
        }
      }
    }
  }
  return mathf::max(factor, 0.0201f);
}

Thing* ShotReport::random_cover_to_miss_into(Rand& rand) const {
  const CoverInfo* cover = rand.try_random_element_by_weight(covers, [](const CoverInfo& info) { return info.block_chance; });
  return cover != nullptr ? cover->thing : nullptr;
}

ShotReport hit_report_for(const World& world, const Thing& caster, LocalTarget target, const VerbProperties& verb,
                          const Thing* equipment_source, float effective_range, float effective_min_range) {
  if (!target.is_valid()) throw std::invalid_argument("ShotReport target is invalid");
  return hit_report_for(world, caster, caster.position, target, target.cell_of(), verb, equipment_source,
                        effective_range, effective_min_range);
}

ShotReport hit_report_for(const World& world, const Thing& caster, Cell caster_cell, LocalTarget target,
                          Cell target_cell, const VerbProperties& verb, const Thing* equipment_source,
                          float effective_range, float effective_min_range) {
  if (!target.is_valid() || !target_cell.is_valid()) throw std::invalid_argument("ShotReport target is invalid");
  const Map& map = world.map();
  // The geometry: the target itself where it stands, else its cell.
  const LocalTarget placed = target_cell == target.cell_of() ? target : LocalTarget(target_cell);
  ShotReport report;
  report.target = target;
  report.distance = caster_cell.distance_to(target_cell);
  report.factor_from_shooter_and_distance = verb.can_go_wild ? hit_factor_from_shooter(world, caster, report.distance) : 1.0f;
  report.factor_from_equipment = mathf::clamp(weapon_accuracy(world, verb, equipment_source, report.distance), 0.01f, 1.0f);
  report.covers = calculate_cover_giver_set(placed, caster_cell, map);
  report.covers_overall_block_chance = calculate_overall_block_chance(placed, caster_cell, map);
  report.factor_from_weather = (!gen_grid::roofed(caster_cell, map) || !gen_grid::roofed(target_cell, map))
                                   ? map.conditions.weather_accuracy_multiplier
                                   : 1.0f;
  report.factor_from_target_size = 1.0f;
  float offset_from_darkness = 0.0f;
  if (target.has_thing()) {
    if (const Pawn* pawn = as_pawn(*target.thing)) {
      report.factor_from_target_size = body_size(*pawn);
      if (report.distance >= 4.5f && health::posture(*pawn) != PawnPosture::Standing) report.factor_from_posture = 0.5f;
      if (report.distance <= 3.9f && health::posture(*pawn) != PawnPosture::Standing) report.factor_from_execution = 7.5f;
    } else {
      report.factor_from_target_size = target.thing->def->fill_percent * static_cast<float>(target.thing->def->size.x) *
                                       static_cast<float>(target.thing->def->size.z) * 2.5f;
    }
    report.factor_from_target_size = mathf::clamp(report.factor_from_target_size, 0.5f, 2.0f);
  }
  report.forced_miss_radius = forced_miss_radius(world, verb);
  const std::optional<ShootLine> line =
      find_shoot_line_from_to(world, caster, caster_cell, placed, verb, effective_range, effective_min_range);
  report.shoot_line = line.value_or(ShootLine{});
  // GasUtility.BlindingGasAccuracyPenalty for blind smoke on any point of the
  // shot line, both ends included. A CompUniqueWeapon trait that ignores
  // accuracy maluses would waive it and the weather; the sim models no weapon
  // traits (docs/ARCHITECTURE.md, Deferred (sight)).
  if (line.has_value()) {
    const GasGrid& gas = map.gas_grid();
    for (const Cell c : line->points()) {
      if (gas.any_gas(c, GasType::BlindSmoke)) {
        report.factor_from_covering_gas = kBlindingGasAccuracyPenalty;
        break;
      }
    }
  }

  float standard = report.factor_from_shooter_and_distance * report.factor_from_equipment * report.factor_from_weather *
                   report.factor_from_covering_gas * report.factor_from_execution;
  standard += offset_from_darkness;
  report.aim_on_target_chance_standard = mathf::max(standard, 0.0201f);
  report.aim_on_target_chance_ignoring_posture = report.aim_on_target_chance_standard * report.factor_from_target_size;
  report.aim_on_target_chance = report.aim_on_target_chance_ignoring_posture * report.factor_from_posture;
  report.pass_cover_chance = 1.0f - report.covers_overall_block_chance;
  report.total_estimated_hit_chance = mathf::clamp01(report.aim_on_target_chance * report.pass_cover_chance);
  return report;
}

}  // namespace rwsim
