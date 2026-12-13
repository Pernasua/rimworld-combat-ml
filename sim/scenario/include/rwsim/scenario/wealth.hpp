#pragma once

// RimWorld 1.7 colony wealth and raid threat points:
//   - RimWorld.WealthWatcher (items, artificial buildings, floors, pawns)
//   - Verse.Map.PlayerWealthForStoryteller (items + buildings * 0.5 + pawns)
//   - RimWorld.PriceUtility (PawnQualityPriceFactor, PawnQualityPriceOffset)
//   - RimWorld.StorytellerUtility.DefaultThreatPointsNow (wealth curve,
//     colonist/mech/animal points, health lerp, age curve, clamp [35, 10000])

#include "rwsim/world/ids.hpp"

namespace rwsim {
class World;
struct Pawn;
struct Thing;
}  // namespace rwsim

namespace rwsim::scenario {

// RimWorld.WealthWatcher totals for a player colony on the current map.
struct ColonyWealth {
  // Spawned haulable items on the map (including outfit-stand stock) plus
  // player pawns' equipment, apparel, carried item and inventory.
  float items = 0.0f;
  // Player-owned artificial buildings (MarketValueIgnoreHp) plus floors.
  float buildings = 0.0f;
  // Terrain market value across all map cells (included in buildings).
  float floors = 0.0f;
  // Player-faction pawns on the map (PriceUtility quality factor and offset).
  float pawns = 0.0f;

  // WealthWatcher.WealthTotal.
  float total() const { return items + buildings + pawns; }
  // Map.PlayerWealthForStoryteller (home map, non-fixed-wealth mode).
  float for_storyteller() const { return items + buildings * 0.5f + pawns; }
};

// StorytellerUtility.DefaultThreatPointsNow parameters that live outside the
// combat map (difficulty threat scale, adaptation factor, days passed).
struct ThreatPointsParams {
  float threat_scale = 1.0f;
  float adaptation_factor = 1.0f;
  float days_factor = 1.0f;
  float random_factor = 1.0f;
  float min_points = 35.0f;
  float max_points = 10000.0f;
};

struct ThreatPointsBreakdown {
  ColonyWealth wealth;
  float wealth_points = 0.0f;
  float pawn_points = 0.0f;
  float total_points = 0.0f;
};

// Market value of a single non-pawn Thing (building or item), applying quality
// and (when ignore_hp is false) the StatPart_Health curve.
float thing_market_value(const World& world, const Thing& thing, bool ignore_hp = false);

// Market value of a single Pawn (BaseMarketValue * PawnQualityPriceFactor +
// PawnQualityPriceOffset, including bionics and implants).
float pawn_market_value(const World& world, const Pawn& pawn);

// Computes WealthWatcher totals for the player faction on world.map(). When
// player_faction is kNoFaction, uses world.player_faction().
ColonyWealth calculate_colony_wealth(const World& world, FactionId player_faction = kNoFaction);

// Computes StorytellerUtility.DefaultThreatPointsNow for the player colony on
// world.map().
ThreatPointsBreakdown default_threat_points_now(const World& world, const ThreatPointsParams& params = {},
                                                FactionId player_faction = kNoFaction);

}  // namespace rwsim::scenario
