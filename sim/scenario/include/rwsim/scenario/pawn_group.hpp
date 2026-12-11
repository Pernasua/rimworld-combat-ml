#pragma once

// Pawn groups from a points budget: RimWorld.PawnGroupMakerUtility.GeneratePawns
// with PawnGroupKindWorker_Normal (the worker of the Combat group kind), the
// option choice by points (ChoosePawnGenOptionsByPoints, GetOptions,
// CanUseOption, PawnGenOptionValid, MaxPawnCost) and the raid strategies a
// scenario names, whose workers take part in the choice. Every pawn is made by
// generate_pawn (pawn_generator.hpp) with the request
// PawnGroupKindWorker_Normal builds (group_member_request); build_scenario
// gives listed pawns the same request.

#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

#include "rwsim/data/def_fwd.hpp"
#include "rwsim/scenario/pawn_request.hpp"

namespace rwsim {

class Rand;
class World;
struct Faction;
struct Pawn;
struct PawnGenOption;
struct PawnGroupMaker;

namespace scenario {

// The RaidStrategyDefs a scenario's lords stand for: ImmediateAttack
// (assault_colony) and StageThenAttack (stage_then_attack). The pack does not
// carry RaidStrategyDefs; the fields the group maker reads are the Defs'
// (both keep minPawns 1 and pawnsCanBringFood false), and the worker's
// overrides are below and in lords.hpp.
enum class RaidStrategy : std::uint8_t { ImmediateAttack, StageThenAttack };
// The defName, which PawnGroupMaker.disallowedStrategies lists.
std::string_view raid_strategy_name(RaidStrategy strategy);
// RaidStrategyDef.minPawns and pawnsCanBringFood.
float raid_strategy_min_pawns(RaidStrategy strategy);
bool raid_strategy_pawns_can_bring_food(RaidStrategy strategy);

// RimWorld.PawnGenOptionWithXenotype: an option, the xenotype it is chosen
// with (null outside Biotech's humanlike factions) and its weight.
struct PawnGenOptionWithXenotype {
  const PawnGenOption* option = nullptr;
  const XenotypeDef* xenotype = nullptr;
  float selection_weight = 0.0f;

  // PawnGenOptionWithXenotype.Cost: the kind's combatPower times the
  // xenotype's combatPowerFactor.
  float cost() const;
};

// RaidStrategyWorker.CanUsePawnGenOption and RaidStrategyWorker_StageThenAttack's
// override: a staging raid takes no animals; a humanlike faction's raid takes
// an animal only after a humanlike was chosen.
bool raid_strategy_can_use_pawn_gen_option(RaidStrategy strategy, const PawnGenOption& option,
                                           const std::vector<PawnGenOptionWithXenotype>* chosen,
                                           const Faction* faction);

// RimWorld.PawnGroupMakerParms: the fields a scenario sets (IncidentParmsUtility.
// GetDefaultPawnGroupMakerParms for a raid). The quest and settlement fields
// (seed, inhabitants, ideo, traderKind, generateFightersOnly,
// dontUseSingleUseRocketLaunchers, forceOneDowned, raidAgeRestriction) keep
// their defaults and are not represented.
struct PawnGroupMakerParms {
  const PawnGroupKindDef* group_kind = nullptr;
  float points = 0.0f;
  const Faction* faction = nullptr;
  std::optional<RaidStrategy> raid_strategy;
};

// PawnGroupMakerUtility.PawnGenOptionValid with the parms (or none, for the
// minimum points the game computes without parms) and the options chosen so
// far: the raid strategy's veto, GameComponent_Bossgroup.ReservedByBossgroup
// (a kind with a BossDef whose appearAfterTicks has not passed: the fight
// starts at tick 0 and no boss was killed before it), Anomaly's creepjoiner
// kinds and the kind's maxPerGroup.
bool pawn_gen_option_valid(const World& world, const PawnGenOption& option, const PawnGroupMakerParms* parms,
                           const std::vector<PawnGenOptionWithXenotype>* chosen);

// FactionDef.MinPointsToGeneratePawnGroup without parms: the least
// PawnGroupKindWorker_Normal.MinPointsToGenerateAnything over the faction's
// makers of the kind, 0 without one.
float min_points_to_generate_pawn_group(const World& world, const FactionDef& faction, const PawnGroupKindDef& kind);

// PawnGroupMakerUtility.MaxPawnCost: the faction's
// maxPawnCostPerTotalPointsCurve at the points, at most points / minPawns of
// the strategy, at least 1.2 times the faction's minimum group points; the
// points themselves without a faction. Throws std::invalid_argument for a
// faction without the curve (the game's NullReferenceException).
float max_pawn_cost(const World& world, const Faction* faction, float total_points,
                    std::optional<RaidStrategy> strategy, const PawnGroupKindDef& kind);

// PawnGroupMaker.CanGenerateFrom with PawnGroupKindWorker_Normal: the points
// within maxTotalPoints, the strategy not disallowed, the points at least
// MinPointsToGenerateAnything with the parms, and some usable option.
bool pawn_group_maker_can_generate_from(const World& world, const PawnGroupMaker& maker,
                                        const PawnGroupMakerParms& parms);

// PawnGroupMakerUtility.ChoosePawnGenOptionsByPoints: until nothing fits,
// GetOptions for the points left (each option once per xenotype of
// PawnGenerator.XenotypesAvailableFor for a humanlike faction, weighted by its
// chance), then List.TryRandomElementByWeight with the option's weight times
// PawnWeightFactorByMostExpensivePawnCostFractionCurve of its cost over the
// highest cost seen (0 for an option no longer valid); a faction leader
// closes the leader options.
std::vector<PawnGenOptionWithXenotype> choose_pawn_gen_options_by_points(const World& world, float points_total,
                                                                         std::span<const PawnGenOption> options,
                                                                         const PawnGroupMakerParms& parms, Rand& rand);

// The PawnGenerationRequest PawnGroupKindWorker_Normal.GeneratePawns makes for
// a group member: NonPlayer, mustBeCapableOfViolence, allowDowned for a
// deactivated faction (never in a fight), allowFood unless the raid strategy
// keeps food home from a faction hostile to the player, the xenotype forced,
// and the developmental stages of the kind's pawnGroupDevelopmentStage, Adult
// for a hostile faction when the difficulty allows no child raiders.
PawnGenerationRequest group_member_request(const World& world, const PawnKindDef& kind, const Faction* faction,
                                           std::optional<RaidStrategy> strategy, const XenotypeDef* xenotype);

// PawnGroupMakerUtility.GeneratePawns for a group kind whose worker is
// PawnGroupKindWorker_Normal: TryGetRandomPawnGroupMaker (the faction's makers
// of the kind that CanGenerateFrom, by commonality, an enumerable's
// TryRandomElementByWeight), ChoosePawnGenOptionsByPoints, then one
// generate_pawn per chosen option in order, all from rand
// (rng_purpose::kPawnGroup). The game logs an error and makes no pawn for a
// null kind or faction, a faction without makers or without a usable maker;
// here those throw std::invalid_argument, as does another worker class
// (traders, caravans and the other group kinds are outside a fight).
std::vector<Pawn*> generate_pawn_group(World& world, const PawnGroupMakerParms& parms, Rand& rand);

}  // namespace scenario
}  // namespace rwsim
