#include "rwsim/health/health.hpp"

#include <algorithm>

#include "health_internal.hpp"
#include "rwsim/core/gen_hash.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/damage_defs.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/stat_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/vacuum_grid.hpp"

namespace rwsim::health {
namespace {

bool vacuum_protected(const Pawn& pawn, const BodyPartRecord& part, const StatDef& resistance) {
  for (const Thing* apparel : pawn.apparel) {
    if (!apparel->def->apparel) continue;
    const auto& offsets = apparel->def->equipped_stat_offsets;
    const auto offset = std::ranges::find_if(offsets, [&](const StatModifier& mod) { return mod.stat == &resistance; });
    if (offset == offsets.end() || offset->value < 0.1f) continue;
    const auto& covered = apparel->def->apparel->body_part_groups;
    for (const BodyPartRecord* current = &part; current != nullptr; current = current->parent) {
      if (std::ranges::any_of(current->groups, [&](const BodyPartGroupDef* group) {
            return std::ranges::find(covered, group) != covered.end();
          })) return true;
    }
  }
  return false;
}

std::optional<DamageInfo> vacuum_burn(World& world, Pawn& pawn, float vacuum) {
  // HediffGiver_VacuumBurn checks every second, with 20 seconds at the
  // exposure threshold and 5 seconds in full vacuum.
  const int interval = mathf::round_to_int(mathf::lerp(1200.0f, 300.0f, (vacuum - 0.5f) * 2.0f));
  if (world.tick() - pawn.health.last_vacuum_burn_tick < interval) return std::nullopt;
  pawn.health.last_vacuum_burn_tick = world.tick();
  if (!race_props(pawn).can_be_vacuum_burnt ||
      std::ranges::any_of(pawn.health.hediffs, [](const HediffRecord& hediff) {
        const HediffStage* stage = hediff_stage(hediff);
        return stage != nullptr && stage->prevent_vacuum_burns;
      }) ||
      std::ranges::any_of(pawn.genes, [&](const GeneRecord& gene) {
        return gene.def->immune_to_vacuum_burns && gene_active(pawn, gene);
      })) return std::nullopt;
  const auto& resistance = world.pack().get<StatDef>("VacuumResistance");
  std::vector<const BodyPartRecord*> candidates;
  for (const BodyPartRecord* part : not_missing_parts(pawn)) {
    if (part->depth == BodyPartDepth::Outside && part->def->can_be_vacuum_burnt &&
        is_skin_covered(pawn, *part) && !vacuum_protected(pawn, *part, resistance)) candidates.push_back(part);
  }
  Rand rand = detail::open_rand(world, pawn, rng::kAddHediff);
  const auto* part = rand.random_element_by_weight(candidates, [](const BodyPartRecord* p) { return p->coverage; });
  if (part == nullptr) return std::nullopt;
  DamageInfo damage;
  damage.def = &world.pack().get<DamageDef>("VacuumBurn");
  damage.hit_part = (*part)->index;
  damage.armor_penetration = 999.0f;
  damage.amount = static_cast<float>(rand.range_inclusive(1, 2));
  damage.angle = static_cast<float>(rand.range_inclusive(0, 359));
  return damage;
}

}  // namespace

std::optional<DamageInfo> pawn_vacuum_effects_tick_interval(World& world, Pawn& pawn, int delta) {
  if (!pawn.spawned || pawn.dead() || !gen::is_hash_interval_tick(world.tick(), pawn.id, 60, delta)) return std::nullopt;
  const float vacuum = vacuum_at(*pawn.map, pawn.position);
  if (vacuum < kVacuumExposureThreshold) return std::nullopt;
  const float resistance = vacuum_resistance(pawn);
  if (resistance >= 1.0f) return std::nullopt;
  adjust_severity(world, pawn, world.pack().get<HediffDef>("VacuumExposure"), 0.02f * vacuum * (1.0f - resistance));
  return pawn.dead() ? std::nullopt : vacuum_burn(world, pawn, vacuum);
}

}  // namespace rwsim::health
