#include "rwsim/scenario/wealth.hpp"

#include <algorithm>
#include <unordered_map>
#include <vector>

#include "rwsim/core/simple_curve.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/hediff_defs.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/pawn_kind_defs.hpp"
#include "rwsim/data/stat_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/stats/stat_def_of.hpp"
#include "rwsim/world/faction.hpp"
#include "rwsim/world/lister_things.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/map_pawns.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/stat_source.hpp"
#include "rwsim/world/terrain_grid.hpp"
#include "rwsim/world/thing.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim::scenario {

namespace {

// RimWorld.StorytellerUtility curves (1.7).
const SimpleCurve& points_per_wealth_curve() {
  static const SimpleCurve curve({
      {0.0f, 0.0f},
      {14000.0f, 0.0f},
      {400000.0f, 2400.0f},
      {700000.0f, 3600.0f},
      {1000000.0f, 4200.0f},
  });
  return curve;
}

const SimpleCurve& points_per_colonist_by_wealth_curve() {
  static const SimpleCurve curve({
      {0.0f, 15.0f},
      {10000.0f, 15.0f},
      {400000.0f, 140.0f},
      {1000000.0f, 200.0f},
  });
  return curve;
}

const SimpleCurve& points_factor_for_pawn_age_years_curve() {
  static const SimpleCurve curve({
      {3.0f, 0.0f},
      {13.0f, 0.5f},
      {18.0f, 1.0f},
  });
  return curve;
}

const SimpleCurve& points_factor_for_colony_mechs_curve() {
  static const SimpleCurve curve({
      {0.0f, 0.2f},
      {10000.0f, 0.2f},
      {400000.0f, 0.3f},
      {1000000.0f, 0.4f},
  });
  return curve;
}

// RimWorld.PriceUtility.AverageSkillCurve.
const SimpleCurve& average_skill_curve() {
  static const SimpleCurve curve({
      {0.0f, 0.2f},
      {5.5f, 1.0f},
      {20.0f, 3.0f},
  });
  return curve;
}

// Apply StatPart_Quality and (optionally) StatPart_Health from the MarketValue
// stat def onto an abstract base value, then roundToFiveOver 200.
float finalize_market_value(const World& world, const Thing& thing, float val, bool ignore_hp) {
  const stats::StatDefOf& of = stats::StatDefOf::of(world.pack());
  const StatDef& stat = ignore_hp ? of.market_value_ignore_hp : of.market_value;
  for (const Poly<StatPart>& part_box : stat.parts) {
    if (const auto* quality = part_box->as<StatPart_Quality>()) {
      if (thing.quality.has_value()) {
        if (!(val <= 0.0f) || quality->apply_to_negative_values) {
          float gain = val * quality->factor(*thing.quality) - val;
          gain = mathf::min(gain, quality->max_gain(*thing.quality));
          val += gain;
        }
      }
    } else if (!ignore_hp) {
      if (const auto* hp = part_box->as<StatPart_Health>()) {
        if (thing.def->use_hit_points) {
          const float max_hp = world.stats->stat_value(thing, of.max_hit_points, true);
          if (max_hp > 0.0f) {
            const float pct = mathf::clamp01(static_cast<float>(thing.hit_points) / max_hp);
            val *= hp->curve.evaluate(pct);
          }
        }
      }
    }
  }
  val = mathf::max(val, stat.min_value);
  if (stat.round_to_five_over > 0.0f && val > stat.round_to_five_over) {
    val = static_cast<float>(mathf::round_to_int(val / 5.0f) * 5);
  }
  return val;
}

// TerrainDef.GetStatValueAbstract(StatDefOf.MarketValue): explicit statBase
// when present, else CalculatedBaseMarketValue over costList and WorkToBuild.
float terrain_market_value(const World& world, const TerrainDef& terrain) {
  const stats::StatDefOf& of = stats::StatDefOf::of(world.pack());
  for (const StatModifier& mod : terrain.stat_bases) {
    if (mod.stat == &of.market_value) return mod.value;
  }
  float num = 0.0f;
  for (const ThingDefCountClass& cost : terrain.cost_list) {
    if (cost.thing_def != nullptr) {
      num += static_cast<float>(cost.count) * world.stats->stat_value_abstract(*cost.thing_def, of.market_value, nullptr);
    }
  }
  float work = 0.0f;
  for (const StatModifier& mod : terrain.stat_bases) {
    if (mod.stat == &of.work_to_build) {
      work = mod.value;
      break;
    }
  }
  if (work > 2.0f) num += work * 0.0036f;
  if (of.market_value.round_to_five_over > 0.0f && num > of.market_value.round_to_five_over) {
    num = static_cast<float>(mathf::round_to_int(num / 5.0f) * 5);
  }
  return mathf::max(num, 0.0f);
}

bool is_artificial_building(const ThingDef& def) {
  if (def.category != ThingCategory::Building) return false;
  if (!def.building.has_value()) return false;
  return !def.building->is_natural_rock && !def.building->is_resource_rock;
}

bool is_haulable_item(const ThingDef& def) {
  return def.category == ThingCategory::Item && def.ever_haulable();
}

FactionId resolve_player_faction(const World& world, FactionId requested) {
  if (requested != kNoFaction) return requested;
  const Faction* player = world.player_faction();
  return player != nullptr ? player->id : kNoFaction;
}

}  // namespace

float thing_market_value(const World& world, const Thing& thing, bool ignore_hp) {
  if (thing.def == nullptr || world.stats == nullptr) return 0.0f;
  const stats::StatDefOf& of = stats::StatDefOf::of(world.pack());
  // Use abstract base value at Normal quality, then apply the thing's own
  // quality and (unless ignore_hp) hit-points curve, avoiding the Vanilla
  // thing-level MarketValue throw while matching RimWorld's StatWorker_MarketValue.
  const float base = world.stats->stat_value_abstract(*thing.def, of.market_value_ignore_hp, thing.stuff);
  return finalize_market_value(world, thing, base, ignore_hp);
}

float pawn_market_value(const World& world, const Pawn& pawn) {
  if (pawn.def == nullptr || world.stats == nullptr) return 0.0f;
  const DataPack& pack = world.pack();
  const stats::StatDefOf& of = stats::StatDefOf::of(pack);
  const float base = world.stats->stat_value_abstract(*pawn.def, of.market_value, nullptr);

  // PriceUtility.PawnQualityPriceFactor.
  float factor = 1.0f;
  factor *= mathf::lerp(0.2f, 1.0f, health::summary_health_percent(pawn));
  for (const PawnCapacityDef& cap : pack.defs<PawnCapacityDef>()) {
    if (!health::capable_of(world, pawn, cap)) {
      factor *= 0.6f;
    } else {
      const float level = health::capacity_level(world, pawn, cap);
      factor *= mathf::lerp(0.5f, 1.0f, level);
    }
  }
  if (!pawn.skills.empty()) {
    float sum = 0.0f;
    for (const SkillRecord& sk : pawn.skills) sum += static_cast<float>(sk.level);
    factor *= average_skill_curve().evaluate(sum / static_cast<float>(pawn.skills.size()));
  }
  if (const LifeStageDef* stage = cur_life_stage(pawn)) {
    factor *= stage->market_value_factor;
  }
  for (const TraitRecord& trait : pawn.traits) {
    if (trait.suppressed || trait.def == nullptr) continue;
    if (const TraitDegreeData* data = trait.def->data_at_degree(trait.degree)) {
      factor += data->market_value_factor_offset;
    }
  }
  if (factor < 0.1f) factor = 0.1f;

  // PriceUtility.PawnQualityPriceOffset (bionics, archotech parts, implants).
  float offset = 0.0f;
  for (const HediffRecord& hediff : pawn.health.hediffs) {
    if (hediff.def == nullptr) continue;
    if (hediff.def->price_impact || hediff.def->price_offset != 0.0f) {
      float delta = hediff.def->price_offset;
      if (delta == 0.0f && hediff.def->spawn_thing_on_removed != nullptr) {
        delta = world.stats->stat_value_abstract(*hediff.def->spawn_thing_on_removed, of.market_value, nullptr);
      }
      if (!(delta < 1.0f) || !(delta > -1.0f)) offset += delta;
    }
  }

  float total = mathf::max(base * factor + offset, 0.0f);
  if (of.market_value.round_to_five_over > 0.0f && total > of.market_value.round_to_five_over) {
    total = static_cast<float>(mathf::round_to_int(total / 5.0f) * 5);
  }
  return total;
}

ColonyWealth calculate_colony_wealth(const World& world, FactionId player_faction) {
  ColonyWealth wealth;
  if (!world.has_map() || world.stats == nullptr) return wealth;
  const Map& map = world.map();
  const FactionId player_id = resolve_player_faction(world, player_faction);

  // 1. Buildings (Faction.OfPlayer artificial buildings, MarketValueIgnoreHp)
  //    plus spawned haulable items and outfit-stand contents.
  for (const Thing* thing : map.lister_things().all_things()) {
    if (thing == nullptr || !thing->spawned || thing->destroyed || thing->def == nullptr) continue;
    if (const Building* building = as_building(*thing)) {
      if (building->faction == player_id && is_artificial_building(*building->def)) {
        wealth.buildings += thing_market_value(world, *building, true);
      }
      if (building->outfit_stand.has_value()) {
        for (const Thing* held : building->outfit_stand->held) {
          if (held != nullptr && !held->destroyed && is_haulable_item(*held->def)) {
            wealth.items += thing_market_value(world, *held, false) * static_cast<float>(held->stack_count);
          }
        }
      }
      continue;
    }
    if (is_haulable_item(*thing->def)) {
      wealth.items += thing_market_value(world, *thing, false) * static_cast<float>(thing->stack_count);
    }
  }

  // 2. Floors (WealthWatcher.CalculateWealthFloors).
  std::unordered_map<const TerrainDef*, float> terrain_values;
  const IntVec2 size = map.size();
  const TerrainGrid& terrain_grid = map.terrain_grid();
  for (int z = 0; z < size.z; ++z) {
    for (int x = 0; x < size.x; ++x) {
      const TerrainDef* terrain = terrain_grid.terrain_at(Cell{x, z});
      if (terrain == nullptr) continue;
      auto [it, inserted] = terrain_values.emplace(terrain, 0.0f);
      if (inserted) it->second = terrain_market_value(world, *terrain);
      wealth.floors += it->second;
    }
  }
  wealth.buildings += wealth.floors;

  // 3. Player pawns (WealthWatcher pawn loop + equipment/apparel/inventory items).
  if (player_id != kNoFaction) {
    for (const Pawn* pawn : map.map_pawns().pawns_in_faction(player_id)) {
      if (pawn == nullptr || !pawn->spawned || pawn->dead()) continue;
      float pv = pawn_market_value(world, *pawn);
      if (pawn->is_slave()) pv *= 0.75f;
      wealth.pawns += pv;

      auto add_items = [&](const std::vector<Thing*>& list) {
        for (const Thing* item : list) {
          if (item != nullptr && !item->destroyed && is_haulable_item(*item->def)) {
            wealth.items += thing_market_value(world, *item, false) * static_cast<float>(item->stack_count);
          }
        }
      };
      add_items(pawn->equipment);
      add_items(pawn->apparel);
      add_items(pawn->inventory);
      if (pawn->carried != nullptr && !pawn->carried->destroyed && is_haulable_item(*pawn->carried->def)) {
        wealth.items += thing_market_value(world, *pawn->carried, false) *
                        static_cast<float>(pawn->carried->stack_count);
      }
    }
  }

  return wealth;
}

ThreatPointsBreakdown default_threat_points_now(const World& world, const ThreatPointsParams& params,
                                                FactionId player_faction) {
  ThreatPointsBreakdown out;
  const FactionId player_id = resolve_player_faction(world, player_faction);
  out.wealth = calculate_colony_wealth(world, player_id);
  const float storyteller_wealth = out.wealth.for_storyteller();
  out.wealth_points = points_per_wealth_curve().evaluate(storyteller_wealth);

  if (world.has_map() && player_id != kNoFaction) {
    const Map& map = world.map();
    for (const Pawn* pawn : map.map_pawns().pawns_in_faction(player_id)) {
      if (pawn == nullptr || !pawn->spawned || pawn->dead()) continue;
      const RaceProperties& race = race_props(*pawn);
      float pts = 0.0f;
      if (is_free_colonist(world, *pawn) || (race.humanlike() && pawn->faction == player_id && !pawn->is_prisoner())) {
        pts = points_per_colonist_by_wealth_curve().evaluate(storyteller_wealth);
      } else if (race.is_mechanoid() && !pawn->downed() && pawn->kind_def != nullptr) {
        pts = pawn->kind_def->combat_power * points_factor_for_colony_mechs_curve().evaluate(storyteller_wealth);
      } else if (race.animal() && !pawn->downed() && pawn->kind_def != nullptr && pawn->kind_def->combat_power > 0.0f) {
        pts = 0.08f * pawn->kind_def->combat_power;
      }
      if (pts > 0.0f) {
        pts = mathf::lerp(pts, pts * health::summary_health_percent(*pawn), 0.65f);
        if (pawn->is_slave()) pts *= 0.75f;
        if (race.humanlike()) {
          pts *= points_factor_for_pawn_age_years_curve().evaluate(age_biological_years_float(*pawn));
        }
        out.pawn_points += pts;
      }
    }
  }

  const float raw = (out.wealth_points + out.pawn_points) * params.random_factor * params.adaptation_factor *
                    params.threat_scale * params.days_factor;
  out.total_points = mathf::clamp(raw, params.min_points, params.max_points);
  return out;
}

}  // namespace rwsim::scenario
