#pragma once

// Verse.ShotReport and the hit-accuracy geometry shared by shooting and AI.

#include <vector>

#include "rwsim/core/rng.hpp"
#include "rwsim/sight/cover.hpp"
#include "rwsim/sight/shoot_line.hpp"

namespace rwsim {

class World;
struct Thing;

// VerbProperties.GetHitChanceFactor before ShotReport's clamp.
float weapon_accuracy(const World& world, const VerbProperties& verb, const Thing* equipment, float distance);

struct ShotReport {
  LocalTarget target;
  float distance = 0.0f;
  std::vector<CoverInfo> covers;
  float covers_overall_block_chance = 0.0f;
  float factor_from_shooter_and_distance = 1.0f;
  float factor_from_equipment = 1.0f;
  float factor_from_target_size = 1.0f;
  float factor_from_weather = 1.0f;
  // ShotReport.factorFromCoveringGas: 0.7 with blind smoke on the shot line.
  float factor_from_covering_gas = 1.0f;
  float factor_from_posture = 1.0f;
  float factor_from_execution = 1.0f;
  float forced_miss_radius = 0.0f;
  float aim_on_target_chance_standard = 0.0f;
  float aim_on_target_chance_ignoring_posture = 0.0f;
  float aim_on_target_chance = 0.0f;
  float pass_cover_chance = 1.0f;
  float total_estimated_hit_chance = 0.0f;
  ShootLine shoot_line;

  // ShotReport.GetRandomCoverToMissInto. The ordered cover list preserves the
  // game's weighted element draw order.
  Thing* random_cover_to_miss_into(Rand& rand) const;
};

// ShotReport.HitReportFor. The equipment source is null for native verbs and
// otherwise supplies the item's accuracy stats; the active verb resolves its
// effective range and target-specific minimum range before calling this.
ShotReport hit_report_for(const World& world, const Thing& caster, LocalTarget target,
                          const VerbProperties& verb, const Thing* equipment_source, float effective_range,
                          float effective_min_range);

// ShotReport.HitReportFor with the caster standing at caster_cell and the
// target at target_cell: the caster's and the target's own stats, size and
// posture, the geometry (distance, cover, weather, shot line) of the two
// cells. With the cells the two things stand on it is the report above. The
// env asks it for shots from or at cells a pawn could move to (candidate
// cells).
ShotReport hit_report_for(const World& world, const Thing& caster, Cell caster_cell, LocalTarget target,
                          Cell target_cell, const VerbProperties& verb, const Thing* equipment_source,
                          float effective_range, float effective_min_range);

// VerbProperties.ForcedMissRadius: the classic-mortars difficulty override for
// a mortar verb, else forcedMissRadius.
float forced_miss_radius(const World& world, const VerbProperties& verb);

// ShotReport.HitFactorFromShooter.
float hit_factor_from_shooter(const World& world, const Thing& caster, float distance);

}  // namespace rwsim
