// GasUtility.PawnGasEffectsTickInterval and IsAffectedByExposure.

#include <stdexcept>

#include "rwsim/core/gen_hash.hpp"
#include "rwsim/core/rng.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/stat_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/world/gas_grid.hpp"
#include "rwsim/world/listener.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/stat_source.hpp"

namespace rwsim::health {

namespace {

// GasUtility.GasCheckInterval.
constexpr int kGasCheckInterval = 50;
// ToxicUtility.DoPawnToxicDamage's base severity per check.
constexpr float kToxicDamagePerCheck = 0.023006668f;

float stat_value(const World& world, const Pawn& pawn, std::string_view name) {
  if (world.stats == nullptr) throw std::logic_error("gas exposure requires World.stats");
  return world.stats->stat_value(pawn, world.pack().get<StatDef>(name), true);
}

}  // namespace

bool is_affected_by_gas_exposure(const Pawn& pawn) {
  if (!race_props(pawn).humanlike()) return false;
  for (const Thing* apparel : pawn.apparel) {
    if (apparel->def->apparel.has_value() && apparel->def->apparel->immune_to_tox_gas_exposure) return false;
  }
  for (const GeneRecord& gene : pawn.genes) {
    if (gene.def->immune_to_tox_gas_exposure) return false;
  }
  return true;
}

void pawn_gas_effects_tick_interval(World& world, Pawn& pawn, int delta) {
  if (!pawn.spawned || !gen::is_hash_interval_tick(world.tick(), pawn.id, kGasCheckInterval, delta)) return;
  const GasGrid& gas = pawn.map->gas_grid();
  const RaceProperties& race = race_props(pawn);
  if (gas.density_at(pawn.position, GasType::RotStink) > 0 && (race.animal() || race.humanlike())) {
    throw std::logic_error("rot stink on " + describe(pawn) +
                           " gives LungRotExposure (GasUtility.PawnGasEffectsTickInterval), which is deferred");
  }
  const std::uint8_t toxic = gas.density_at(pawn.position, GasType::ToxGas);
  if (toxic > 0) {
    // Combat Extended's transpiler (Harmony_GasUtility.TryNotify_ShouldEquipGasMask)
    // tells a humanlike's CompGasMask before ShouldGetGasExposureHediff; a mask
    // it puts on counts for the exposure and the damage below.
    if (world.ruleset() == Ruleset::CombatExtended && race.humanlike() && world.listener != nullptr) {
      world.listener->ce_notify_should_equip_gas_mask(world, pawn, false);
    }
    float factor = static_cast<float>(toxic) / 255.0f;
    const HediffDef& toxic_buildup_def = world.pack().get<HediffDef>("ToxicBuildup");
    if (const HediffRecord* existing = first_hediff_of_def(pawn, toxic_buildup_def)) {
      if (!toxic_buildup_def.stages.empty() &&
          hediff_stage_index(*existing) == static_cast<int>(toxic_buildup_def.stages.size()) - 1) {
        factor *= 0.25f;
      }
    }
    if (is_affected_by_gas_exposure(pawn) && !has_hediff(pawn, world.pack().get<HediffDef>("ToxGasExposure"))) {
      static_cast<void>(add_hediff(world, pawn, world.pack().get<HediffDef>("ToxGasExposure")));
    }
    // ToxicUtility.DoPawnToxicDamage acts unless a resistance reaches 1.
    float buildup = kToxicDamagePerCheck * mathf::max(1.0f - stat_value(world, pawn, "ToxicResistance"), 0.0f) *
                    mathf::max(1.0f - stat_value(world, pawn, "ToxicEnvironmentResistance"), 0.0f) * factor;
    if (buildup != 0.0f) {
      const float seed_factor =
          mathf::lerp(0.85f, 1.15f, rand_value_seeded(static_cast<std::int32_t>(pawn.id) ^ 0x46EDC5D));
      buildup *= seed_factor;
      adjust_severity(world, pawn, toxic_buildup_def, buildup);
    }
  }
}

}  // namespace rwsim::health
