// RimWorld.JobGiver_NociosphereFight and JobGiver_NociosphereSkip.
// Active onslaught bypasses the usual Ability.AICanTargetNow check.
#include <cmath>
#include <map>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include "rwsim/ai/abilities.hpp"
#include "rwsim/ai/anomaly.hpp"
#include "rwsim/ai/cell_finders.hpp"
#include "rwsim/ai/pawn_util.hpp"
#include "rwsim/combat/ability.hpp"
#include "rwsim/combat/combat.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/ability_defs.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/sight/gen_sight.hpp"
#include "rwsim/world/gen_grid.hpp"
#include "rwsim/world/hostility.hpp"
#include "rwsim/world/lister_things.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/map_pawns.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/world.hpp"
#include "think_internal.hpp"

namespace rwsim {
namespace {

// NociosphereUtility.FindTarget checks every standing pawn, including allies.
// Only when none are visible does it scan artificial buildings for turrets.
Thing* onslaught_target(World& world, Pawn& sphere) {
  Map& map = world.map();
  std::vector<Thing*> choices;
  for (auto group : {ThingRequestGroup::Pawn, ThingRequestGroup::BuildingArtificial}) {
    for (Thing* thing : map.lister_things().things_in_group(group)) {
      if (sphere.position.distance_to_squared(thing->position) > 620) continue;
      if (const auto* pawn = as_pawn(*thing)) {
        if (pawn->downed() || pawn->kind_def == sphere.kind_def) continue;
      } else if (!thing->def->building || !thing->def->building->is_turret()) {
        continue;
      }
      if (gen_sight::line_of_sight_to_thing(sphere.position, *thing, map, true)) choices.push_back(thing);
    }
    if (!choices.empty()) {
      const int index = pawn_rand(world, sphere).range(0, static_cast<int>(choices.size()));
      return choices[static_cast<std::size_t>(index)];
    }
  }
  return nullptr;
}

const AbilityState& sphere_ability(const Pawn& pawn, const AbilityDef& def) {
  const auto* ability = combat::get_ability(pawn, def);
  if (!ability) throw std::logic_error(pawn.def->def_name + " requires ability " + def.def_name);
  return *ability;
}

class JobGiver_NociosphereFight final : public ThinkNode_JobGiver {
 public:
  std::optional<Job> try_give_job(World& world, AiContext& ctx, Pawn& pawn) const override {
    const auto& attacks = pawn.def->comp_properties<CompProperties_Nociosphere>()->attacks;
    for (const auto& attack : attacks) {
      const auto& ability = sphere_ability(pawn, *attack.ability);
      if (!combat::can_cast(world, pawn, ability) &&
          static_cast<float>(combat::cooldown_ticks_remaining(world, ability)) <= attack.max_cooldown_ticks) {
        return std::nullopt;
      }
    }
    Thing* target = onslaught_target(world, pawn);
    if (!target) return std::nullopt;
    const bool artificial = as_pawn(*target) == nullptr;
    bool weighted = false;
    std::vector<const NociosphereAttack*> choices;
    for (const auto& attack : attacks) {
      const auto& ability = sphere_ability(pawn, *attack.ability);
      // The game's requiresPawn expression is inclusive when the flag is true.
      if (artificial && !attack.requires_pawn) continue;
      if (!combat::can_cast(world, pawn, ability)) continue;
      if (!combat::can_hit_target(world, pawn, combat::ability_verb_ref(pawn, ability), LocalTarget(target))) continue;
      choices.push_back(&attack);
      weighted |= attack.ai_prefer_artificial;
    }
    if (choices.empty()) return std::nullopt;
    Rand& rand = pawn_rand(world, pawn);
    const NociosphereAttack* selected;
    if (weighted) {
      selected = *rand.random_element_by_weight(choices, [artificial](const NociosphereAttack* attack) {
        return attack->ai_prefer_artificial == artificial ? 2.0f : 1.0f;
      });
    } else {
      selected = choices[static_cast<std::size_t>(rand.range(0, static_cast<int>(choices.size())))];
    }
    const auto& ability = sphere_ability(pawn, *selected->ability);
    return ability_job(world, ctx, pawn, ability, LocalTarget(target), {});
  }
};

const Pawn* nearest_skip_target(World& world, const Pawn& pawn) {
  const Pawn* nearest = nullptr;
  for (const Pawn* other : world.map().map_pawns().all_pawns_spawned()) {
    if (other->downed() || other->dead() || !hostile_to(world, pawn, *other)) continue;
    if (other->faction == kNoFaction && !race_props(*other).tool_user()) continue;
    const int distance = other->position.distance_to_squared(pawn.position);
    if (distance > 36 && (!nearest || distance < nearest->position.distance_to_squared(pawn.position))) nearest = other;
  }
  return nearest;
}

class JobGiver_NociosphereSkip final : public ThinkNode_JobGiver {
 public:
  std::optional<Job> try_give_job(World& world, AiContext& ctx, Pawn& pawn) const override {
    const auto& ability = sphere_ability(pawn, world.pack().get<AbilityDef>("EntitySkip"));
    if (pawn.ai.cur_job && pawn.ai.cur_job->ability == ability.id) return pawn.ai.cur_job;
    if (!combat::can_cast(world, pawn, ability)) return std::nullopt;
    const Map& map = world.map();
    const auto clear = [&](Cell cell) {
      if (cell.x < 2 || cell.z < 2 || cell.x >= map.size().x - 2 || cell.z >= map.size().z - 2) return false;
      if (!pawn.position.in_hor_dist_of(cell, kNociosphereSkipRadius) || !gen_grid::walkable(cell, map)) return false;
      for (const Pawn* other : map.map_pawns().all_pawns_spawned()) {
        if (cell.in_hor_dist_of(other->position, 3.0f)) return false;
      }
      return true;
    };
    Rand& rand = pawn_rand(world, pawn);
    Cell dest;
    const Pawn* target = nearest_skip_target(world, pawn);
    bool found = false;
    if (target) {
      Cell delta = target->position - pawn.position;
      const float distance = delta.length_horizontal();
      if (distance <= kNociosphereSkipRadius) {
        found = try_find_random_cell_near(map, target->position, 20, [&](Cell c) {
          return clear(c) && gen_sight::line_of_sight_to_thing(c, *target, map);
        }, rand, dest);
      } else {
        delta = Cell(mathf::round_to_int(static_cast<float>(delta.x) / distance * kNociosphereSkipRadius),
                     mathf::round_to_int(static_cast<float>(delta.z) / distance * kNociosphereSkipRadius));
      }
      if (!found) {
        const int radius = mathf::round_to_int(delta.length_horizontal() * std::tan(15.0f * mathf::kDeg2Rad));
        found = try_find_random_cell_near(map, pawn.position + delta, radius, clear, rand, dest);
      }
    }
    if (!found && !try_find_random_cell_near(map, pawn.position, 14, clear, rand, dest)) return std::nullopt;
    return ability_job(world, ctx, pawn, ability, LocalTarget(&pawn), LocalTarget(dest));
  }
};

}  // namespace

void add_entity_job_giver_factories(std::map<std::string, ThinkNodeFactory, std::less<>>& table) {
  table["JobGiver_NociosphereFight"] = [](ThinkNodeFields&, ThinkTreeBuilder&) -> std::unique_ptr<ThinkNode> {
    return std::make_unique<JobGiver_NociosphereFight>();
  };
  table["JobGiver_NociosphereSkip"] = [](ThinkNodeFields&, ThinkTreeBuilder&) -> std::unique_ptr<ThinkNode> {
    return std::make_unique<JobGiver_NociosphereSkip>();
  };
}

}  // namespace rwsim
