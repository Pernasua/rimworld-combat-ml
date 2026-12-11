#include "rwsim/scenario/pawn_group.hpp"

#include <algorithm>
#include <limits>
#include <stdexcept>
#include <string>

#include "rwsim/core/rng.hpp"
#include "rwsim/core/simple_curve.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/faction_defs.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/pawn_kind_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/scenario/pawn_generator.hpp"
#include "rwsim/scenario/pawn_genes.hpp"
#include "rwsim/world/faction.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim::scenario {

namespace {

using Chosen = std::vector<PawnGenOptionWithXenotype>;

constexpr float kFloatMax = std::numeric_limits<float>::max();

const RaceProperties& race_of(const PawnKindDef& kind) {
  const RaceProperties* race = kind.race_props();
  if (race == nullptr) throw std::logic_error("pawn kind " + kind.def_name + " has no race");
  return *race;
}

// Difficulty.ChildRaidersAllowed: ChildrenAllowed (Biotech is active, so
// !noBabiesOrChildren) and childRaidersAllowed, both copied from the
// storyteller's DifficultyDef.
bool child_raiders_allowed(const World& world) {
  if (world.difficulty == nullptr) throw std::logic_error("the world has no difficulty");
  return !world.difficulty->no_babies_or_children && world.difficulty->child_raiders_allowed;
}

// GameComponent_Bossgroup.ReservedByBossgroup: the first BossDef of the kind
// (DefDatabase order) reserves it unless its appearAfterTicks is below
// TicksGame or the boss was killed (none is before the fight).
bool reserved_by_bossgroup(const World& world, const PawnKindDef& kind) {
  for (const BossDef& boss : world.pack().defs<BossDef>()) {
    if (boss.kind_def == &kind) return !(boss.appear_after_ticks < world.tick());
  }
  return false;
}

// PawnGroupMakerUtility.CanUseOption.
bool can_use_option(const World& world, const PawnGenOption& option, const XenotypeDef* xenotype,
                    const PawnGroupMakerParms* parms, const Chosen* chosen, float points_left, float max_option_cost,
                    bool leader_chosen) {
  float cost = option.cost();
  if (xenotype != nullptr) cost *= xenotype->combat_power_factor;
  if (cost > points_left) return false;
  if (cost > max_option_cost) return false;
  if (leader_chosen && option.kind->faction_leader) return false;
  if (!pawn_gen_option_valid(world, option, parms, chosen)) return false;
  if (!child_raiders_allowed(world) && option.kind->pawn_group_development_stage.has_value() &&
      *option.kind->pawn_group_development_stage != DevelopmentalStage::Adult) {
    return false;
  }
  return true;
}

// Whether GetOptions and AnyOptions pair each option with xenotypes:
// ModsConfig.BiotechActive (always) and faction?.humanlikeFaction ?? true.
bool by_xenotype(const FactionDef* faction) { return faction == nullptr || faction->humanlike_faction; }

// PawnGroupMakerUtility.GetOptions. max_cost absent stands for the null
// maxCost, which falls back on MaxPawnCost.
Chosen get_options(const World& world, const PawnGroupMakerParms* parms, const FactionDef* faction,
                   std::span<const PawnGenOption> options, float points_total, float points_left,
                   std::optional<float> max_cost, const Chosen* chosen, bool leader_chosen) {
  Chosen out;
  // The game calls MaxPawnCost only with parms (ChoosePawnGenOptionsByPoints).
  const float limit = max_cost.has_value() ? *max_cost
                                           : max_pawn_cost(world, parms->faction, points_total, parms->raid_strategy,
                                                           *parms->group_kind);
  for (const PawnGenOption& option : options) {
    if (by_xenotype(faction)) {
      for (const XenotypeChance& entry : xenotypes_available_for(world.pack(), *option.kind, faction,
                                                                 parms != nullptr ? parms->faction : nullptr)) {
        if (can_use_option(world, option, entry.xenotype, parms, chosen, points_left,
                           limit * entry.xenotype->combat_power_factor, leader_chosen)) {
          out.push_back({&option, entry.xenotype, option.selection_weight * entry.chance});
        }
      }
    } else if (can_use_option(world, option, nullptr, parms, chosen, points_left, limit, leader_chosen)) {
      out.push_back({&option, nullptr, option.selection_weight});
    }
  }
  return out;
}

// PawnGroupMakerUtility.AnyOptions.
bool any_options(const World& world, const PawnGroupMakerParms& parms, const FactionDef* faction,
                 std::span<const PawnGenOption> options, float points) {
  for (const PawnGenOption& option : options) {
    if (by_xenotype(faction)) {
      for (const XenotypeChance& entry : xenotypes_available_for(world.pack(), *option.kind, faction, parms.faction)) {
        if (can_use_option(world, option, entry.xenotype, &parms, nullptr, points, points, false)) return true;
      }
    } else if (can_use_option(world, option, nullptr, &parms, nullptr, points, points, false)) {
      return true;
    }
  }
  return false;
}

// PawnGroupKindWorker_Normal.MinPointsToGenerateAnything: the cheapest valid
// fighter option, else the cheapest valid option, float.MaxValue without one.
float min_points_to_generate_anything(const World& world, const PawnGroupMaker& maker, const FactionDef& faction,
                                      const PawnGroupMakerParms* parms) {
  const float points = parms != nullptr && parms->points > 0.0f ? parms->points : 100000.0f;
  float least = kFloatMax;
  const Chosen options = get_options(world, parms, &faction, maker.options, points, points, kFloatMax, nullptr, false);
  for (const PawnGenOptionWithXenotype& item : options) {
    if (item.option->kind->is_fighter && item.cost() < least &&
        pawn_gen_option_valid(world, *item.option, parms, nullptr)) {
      least = item.cost();
    }
  }
  if (least == kFloatMax) {
    for (const PawnGenOptionWithXenotype& item : options) {
      if (item.cost() < least && pawn_gen_option_valid(world, *item.option, parms, nullptr)) least = item.cost();
    }
  }
  return least;
}

bool is_normal_worker(const PawnGroupKindDef& kind) { return kind.worker_class == "PawnGroupKindWorker_Normal"; }

}  // namespace

std::string_view raid_strategy_name(RaidStrategy strategy) {
  return strategy == RaidStrategy::ImmediateAttack ? "ImmediateAttack" : "StageThenAttack";
}

float raid_strategy_min_pawns(RaidStrategy) { return 1.0f; }

bool raid_strategy_pawns_can_bring_food(RaidStrategy) { return false; }

float PawnGenOptionWithXenotype::cost() const {
  return xenotype == nullptr ? option->cost() : option->cost() * xenotype->combat_power_factor;
}

bool raid_strategy_can_use_pawn_gen_option(RaidStrategy strategy, const PawnGenOption& option, const Chosen* chosen,
                                           const Faction* faction) {
  const RaceProperties& race = race_of(*option.kind);
  if (strategy == RaidStrategy::StageThenAttack && race.animal()) return false;
  if (faction != nullptr && faction->def->humanlike_faction && race.animal() && chosen != nullptr &&
      std::ranges::none_of(*chosen, [](const PawnGenOptionWithXenotype& item) {
        return race_of(*item.option->kind).humanlike();
      })) {
    return false;
  }
  return true;
}

bool pawn_gen_option_valid(const World& world, const PawnGenOption& option, const PawnGroupMakerParms* parms,
                           const Chosen* chosen) {
  if (parms != nullptr && parms->raid_strategy.has_value() &&
      !raid_strategy_can_use_pawn_gen_option(*parms->raid_strategy, option, chosen, parms->faction)) {
    return false;
  }
  if (reserved_by_bossgroup(world, *option.kind)) return false;
  if (option.kind->class_name == "CreepJoinerFormKindDef") return false;
  if (option.kind->max_per_group < std::numeric_limits<int>::max() && chosen != nullptr) {
    const auto count = std::ranges::count_if(
        *chosen, [&](const PawnGenOptionWithXenotype& item) { return item.option->kind == option.kind; });
    if (count >= option.kind->max_per_group) return false;
  }
  return true;
}

float min_points_to_generate_pawn_group(const World& world, const FactionDef& faction, const PawnGroupKindDef& kind) {
  bool any = false;
  float least = 0.0f;
  for (const PawnGroupMaker& maker : faction.pawn_group_makers) {
    if (maker.kind_def != &kind) continue;
    const float points = min_points_to_generate_anything(world, maker, faction, nullptr);
    least = any ? std::min(least, points) : points;
    any = true;
  }
  return least;
}

float max_pawn_cost(const World& world, const Faction* faction, float total_points,
                    std::optional<RaidStrategy> strategy, const PawnGroupKindDef& kind) {
  if (faction == nullptr) return total_points;
  const FactionDef& def = *faction->def;
  if (def.max_pawn_cost_per_total_points_curve.empty()) {
    throw std::invalid_argument("faction " + def.def_name + " has no maxPawnCostPerTotalPointsCurve");
  }
  float cost = def.max_pawn_cost_per_total_points_curve.evaluate(total_points);
  if (strategy.has_value()) cost = mathf::min(cost, total_points / raid_strategy_min_pawns(*strategy));
  cost = mathf::max(cost, min_points_to_generate_pawn_group(world, def, kind) * 1.2f);
  // RaidStrategyWorker.MinMaxAllowedPawnGenOptionCost is 0 for both strategies.
  if (strategy.has_value()) cost = mathf::max(cost, 0.0f * 1.2f);
  return cost;
}

bool pawn_group_maker_can_generate_from(const World& world, const PawnGroupMaker& maker,
                                        const PawnGroupMakerParms& parms) {
  if (parms.points > maker.max_total_points) return false;
  if (parms.raid_strategy.has_value() &&
      std::ranges::find(maker.disallowed_strategies, raid_strategy_name(*parms.raid_strategy)) !=
          maker.disallowed_strategies.end()) {
    return false;
  }
  if (parms.points < min_points_to_generate_anything(world, maker, *parms.faction->def, &parms)) return false;
  // RaidStrategyWorker_WithRequiredPawnKinds belongs to strategies a scenario
  // does not name. PawnGroupKindWorker_Normal.CanGenerateFrom:
  return any_options(world, parms, parms.faction->def, maker.options, parms.points);
}

std::vector<PawnGenOptionWithXenotype> choose_pawn_gen_options_by_points(const World& world, float points_total,
                                                                         std::span<const PawnGenOption> options,
                                                                         const PawnGroupMakerParms& parms, Rand& rand) {
  // PawnGroupMakerUtility.PawnWeightFactorByMostExpensivePawnCostFractionCurve.
  const SimpleCurve weight_factor({{0.2f, 0.01f}, {0.3f, 0.3f}, {0.5f, 1.0f}});
  Chosen chosen;
  Chosen list;
  float points_left = points_total;
  bool leader_chosen = false;
  float highest_cost = -1.0f;
  while (true) {
    list.clear();
    for (const PawnGenOptionWithXenotype& option : get_options(world, &parms, parms.faction->def, options,
                                                               points_total, points_left, std::nullopt, &chosen,
                                                               leader_chosen)) {
      if (option.cost() > points_left) continue;
      if (option.cost() > highest_cost) highest_cost = option.cost();
      list.push_back(option);
    }
    const PawnGenOptionWithXenotype* result =
        rand.try_random_element_by_weight(list, [&](const PawnGenOptionWithXenotype& item) {
          if (!pawn_gen_option_valid(world, *item.option, &parms, &chosen)) return 0.0f;
          return item.selection_weight * weight_factor.evaluate(item.cost() / highest_cost);
        });
    if (result == nullptr) break;
    chosen.push_back(*result);
    points_left -= result->cost();
    if (result->option->kind->faction_leader) leader_chosen = true;
  }
  // The game warns when one pawn used under half the points; nothing changes.
  return chosen;
}

PawnGenerationRequest group_member_request(const World& world, const PawnKindDef& kind, const Faction* faction,
                                           std::optional<RaidStrategy> strategy, const XenotypeDef* xenotype) {
  const bool hostile = hostile_to(faction, world.player_faction());
  PawnGenerationRequest request;
  request.kind = &kind;
  request.faction = faction;
  request.context = PawnGenerationContext::NonPlayer;
  request.allow_dead = false;
  // Faction.deactivated belongs to the Anomaly endgame, never in a fight.
  request.allow_downed = false;
  request.must_be_capable_of_violence = true;
  request.allow_food = !strategy.has_value() || raid_strategy_pawns_can_bring_food(*strategy) || !hostile;
  request.allow_addictions = true;
  request.forced_xenotype = xenotype;
  if (kind.pawn_group_development_stage.has_value()) {
    request.allowed_developmental_stages = *kind.pawn_group_development_stage;
  }
  if (!child_raiders_allowed(world) && hostile) request.allowed_developmental_stages = DevelopmentalStage::Adult;
  return request;
}

std::vector<Pawn*> generate_pawn_group(World& world, const PawnGroupMakerParms& parms, Rand& rand) {
  if (parms.group_kind == nullptr) throw std::invalid_argument("a pawn group needs a group kind");
  if (parms.faction == nullptr) throw std::invalid_argument("a pawn group needs a faction");
  const FactionDef& faction = *parms.faction->def;
  if (faction.pawn_group_makers.empty()) {
    throw std::invalid_argument("faction " + faction.def_name + " has no PawnGroupMakers");
  }
  if (!is_normal_worker(*parms.group_kind)) {
    throw std::invalid_argument("pawn group kind " + parms.group_kind->def_name + " has worker " +
                                parms.group_kind->worker_class + ", which the sim does not model");
  }
  // TryGetRandomPawnGroupMaker: a Where over the makers, so the enumerable's
  // TryRandomElementByWeight.
  std::vector<const PawnGroupMaker*> usable;
  for (const PawnGroupMaker& maker : faction.pawn_group_makers) {
    if (maker.kind_def == parms.group_kind && pawn_group_maker_can_generate_from(world, maker, parms)) {
      usable.push_back(&maker);
    }
  }
  const PawnGroupMaker* const* picked =
      rand.try_random_element_by_weight_enumerable(usable, [](const PawnGroupMaker* maker) { return maker->commonality; });
  if (picked == nullptr) {
    throw std::invalid_argument("faction " + faction.def_name + " has no usable " + parms.group_kind->def_name +
                                " PawnGroupMaker for " + std::to_string(parms.points) + " points");
  }
  const PawnGroupMaker& maker = **picked;
  std::vector<Pawn*> pawns;
  // PawnGroupKindWorker_Normal.GeneratePawns: CanGenerateFrom holds for the
  // picked maker; RaidStrategyWorker.CanUsePawn, the post-gear validator,
  // accepts every pawn for both strategies.
  for (const PawnGenOptionWithXenotype& item :
       choose_pawn_gen_options_by_points(world, parms.points, maker.options, parms, rand)) {
    const PawnGenerationRequest request =
        group_member_request(world, *item.option->kind, parms.faction, parms.raid_strategy, item.xenotype);
    pawns.push_back(&generate_pawn(world, request, rand));
  }
  return pawns;
}

}  // namespace rwsim::scenario
