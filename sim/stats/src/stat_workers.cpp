// The StatWorker subclasses that override GetValueUnfinalized:
// StatWorker_MarketValue, StatWorker_MeleeDPS,
// StatWorker_MeleeArmorPenetration, StatWorker_MeleeAverageDPS,
// StatWorker_MeleeAverageArmorPenetration and
// StatWorker_MeleeDamageAmountTrap.

#include <algorithm>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/damage_defs.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/hediff_defs.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/recipe_defs.hpp"
#include "rwsim/data/stat_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/stats/melee_verb_source.hpp"
#include "rwsim/stats/stat_source.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/thing_class.hpp"
#include "rwsim/world/world.hpp"
#include "stat_plan.hpp"

namespace rwsim::stats {

namespace {

// CostListForDifficulty.Applies: false without a storyteller, which the sim
// has when World::difficulty is null.
bool cost_list_for_difficulty_applies(const World& world, const CostListForDifficulty& cost) {
  if (world.difficulty == nullptr || cost.difficulty_var.empty()) return false;
  // RecacheApplies reads the Difficulty field the def names by reflection;
  // the pack's cost lists name only classicMortars.
  if (cost.difficulty_var != "classicMortars") {
    throw std::logic_error("costListForDifficulty names Difficulty." + cost.difficulty_var +
                           ", which the sim does not read");
  }
  return cost.invert ? !world.difficulty->classic_mortars : world.difficulty->classic_mortars;
}

// StatWorker_MarketValue.CalculableRecipe: for a def with no cost list and no
// stuff count, the first recipe in database order whose only product is the
// def, when all its ingredients are fixed; a first match with an open
// ingredient ends the search with none.
const RecipeDef* calculable_recipe(const DataPack& pack, const ThingDef& def,
                                   const std::vector<ThingDefCountClass>& costs, int cost_stuff_count) {
  if (!costs.empty() || cost_stuff_count > 0) return nullptr;
  for (const RecipeDef& recipe : pack.defs<RecipeDef>()) {
    if (recipe.products.size() != 1 || recipe.products[0].thing_def != &def) continue;
    const bool all_fixed = std::ranges::all_of(
        recipe.ingredients, [](const IngredientCount& ingredient) { return ingredient.is_fixed_ingredient(); });
    return all_fixed ? &recipe : nullptr;
  }
  return nullptr;
}

// RecipeDef.IngredientValueGetter.ValuePerUnitOf.
float ingredient_value_per_unit(const RecipeDef& recipe, const ThingDef& ingredient) {
  // IngredientValueGetter_Volume.
  if (recipe.ingredient_value_getter_class == "IngredientValueGetter_Volume") {
    return ingredient.is_stuff() ? ingredient.volume_per_unit() : 1.0f;
  }
  throw std::logic_error("market value of a recipe product needs " + recipe.ingredient_value_getter_class + " (" +
                         recipe.def_name + "), which the sim does not model");
}

// StatWorker_MarketValue.CalculatedBaseMarketValue.
float calculated_base_market_value(const StatWorkerSource& source, const ThingDef& def, const ThingDef* stuff) {
  const StatDefOf& of = source.of();
  // BuildableDef.CostList and CostStuffCount.
  const bool difficulty_costs = def.cost_list_for_difficulty.has_value() &&
                                cost_list_for_difficulty_applies(source.world(), *def.cost_list_for_difficulty);
  const std::vector<ThingDefCountClass>& costs =
      difficulty_costs ? def.cost_list_for_difficulty->cost_list : def.cost_list;
  const int cost_stuff_count = difficulty_costs ? def.cost_list_for_difficulty->cost_stuff_count : def.cost_stuff_count;
  float num = 0.0f;
  float work = 0.0f;
  int product_count = 1;
  if (const RecipeDef* recipe = calculable_recipe(source.pack(), def, costs, cost_stuff_count)) {
    work = recipe->work_amount;
    product_count = recipe->products[0].count;
    for (const IngredientCount& ingredient : recipe->ingredients) {
      // IngredientCount.CountRequiredOfFor without a bill, then the
      // ingredient's ThingDef.BaseMarketValue.
      const ThingDef& fixed = *ingredient.fixed_ingredient();
      const int count = mathf::ceil_to_int(ingredient.count / ingredient_value_per_unit(*recipe, fixed));
      num += static_cast<float>(count) * source.stat_value_abstract(fixed, of.market_value, nullptr);
    }
  } else {
    work = mathf::max(source.stat_value_abstract(def, of.work_to_make, stuff),
                      source.stat_value_abstract(def, of.work_to_build, stuff));
    for (const ThingDefCountClass& cost : costs) {
      // ThingDef.BaseMarketValue.
      num += static_cast<float>(cost.count) * source.stat_value_abstract(*cost.thing_def, of.market_value, nullptr);
    }
    if (cost_stuff_count > 0) {
      num = stuff == nullptr ? num + static_cast<float>(cost_stuff_count) * 2.0f
                             : num + static_cast<float>(cost_stuff_count) / stuff->volume_per_unit() *
                                         source.stat_value_abstract(*stuff, of.market_value, nullptr);
    }
  }
  if (work > 2.0f) num += work * 0.0036f;
  return num / static_cast<float>(product_count);
}

// Pawn_MeleeVerbs.GetUpdatedAvailableVerbsList(terrainTools: false) through
// the source combat installs.
std::vector<MeleeVerbEntry> available_melee_verbs(const StatWorkerSource& source, const Pawn& pawn,
                                                  std::string_view stat) {
  const MeleeVerbSource* verbs = source.melee_verb_source();
  if (verbs == nullptr) {
    throw std::logic_error(std::string(stat) + " of " + describe(pawn) +
                           " needs the pawn's melee verbs; install a MeleeVerbSource on the StatWorkerSource");
  }
  return verbs->available_melee_verbs(pawn);
}

const HediffVerbSource* hediff_source_of(const MeleeVerbEntry& entry) {
  return entry.hediff_source.has_value() ? &*entry.hediff_source : nullptr;
}

// The selection-weighted mean of a value over the melee attacks among the
// verbs, as StatWorker_MeleeDPS and StatWorker_MeleeArmorPenetration form it;
// none when no verb is available or the weights sum to 0.
template <class Value>
std::optional<float> weighted_over_melee_verbs(const std::vector<MeleeVerbEntry>& verbs, Value value) {
  if (verbs.empty()) return std::nullopt;
  float total = 0.0f;
  for (const MeleeVerbEntry& entry : verbs) {
    if (entry.verb_props->is_melee_attack()) total += entry.selection_weight;
  }
  if (total == 0.0f) return std::nullopt;
  float num = 0.0f;
  for (const MeleeVerbEntry& entry : verbs) {
    if (entry.verb_props->is_melee_attack()) num += entry.selection_weight / total * value(entry);
  }
  return num;
}

// StatWorker_MeleeAverageDPS.GetCurrentWeaponUser: the pawn whose equipment
// or apparel holds the thing.
const Pawn* current_weapon_user(const Thing& weapon) {
  const Pawn* pawn = weapon.holder != nullptr ? as_pawn(*weapon.holder) : nullptr;
  if (pawn == nullptr) return nullptr;
  const auto holds = [&](const std::vector<Thing*>& things) {
    return std::find(things.begin(), things.end(), &weapon) != things.end();
  };
  return holds(pawn->equipment) || holds(pawn->apparel) ? pawn : nullptr;
}

// VerbUtility.GetAllVerbProperties(verbs, tools) where the verb is a melee
// attack.
std::vector<VerbPropertiesWithSource> melee_verb_properties(const StatWorkerSource& source,
                                                            const std::vector<VerbProperties>& verbs,
                                                            const std::vector<Tool>& tools) {
  std::vector<VerbPropertiesWithSource> result = all_verb_properties(source.pack(), verbs, tools);
  std::erase_if(result, [](const VerbPropertiesWithSource& verb) { return !verb.verb_props->is_melee_attack(); });
  return result;
}

// GenCollection.AverageWeighted: 0/0 is NaN when no weight is positive.
template <class Weight, class Value>
float average_weighted(const std::vector<VerbPropertiesWithSource>& verbs, Weight weight, Value value) {
  float total = 0.0f;
  float num = 0.0f;
  for (const VerbPropertiesWithSource& verb : verbs) {
    const float w = weight(verb);
    total += w;
    num += value(verb) * w;
  }
  return num / total;
}

}  // namespace

float market_value_unfinalized(const StatWorkerSource& source, const StatRequest& req, const StatDef& stat) {
  // A thing's price has one reader, Combat Extended's JobGiver_TakeAndEquip,
  // so the thing branch runs under that ruleset only; a pawn's price
  // (PriceUtility's quality factor and offset) has none.
  if (req.has_thing() && (source.world().ruleset() != Ruleset::CombatExtended || as_pawn(*req.thing) != nullptr)) {
    throw std::logic_error(stat.def_name + " of " + describe(*req.thing) + " is not modelled; only def requests are" +
                           (as_pawn(*req.thing) != nullptr ? " (PriceUtility.PawnQualityPriceFactor)" : ""));
  }
  const StatDef& market_value = source.of().market_value;
  const bool listed = std::any_of(req.def->stat_bases.begin(), req.def->stat_bases.end(),
                                  [&](const StatModifier& modifier) { return modifier.stat == &market_value; });
  float value = 0.0f;
  if (!listed) {
    // No thing class implements IFixedBaseMarketValue, and a relic's steel
    // price needs Ideology's precepts (Thing.StyleSourcePrecept), so the
    // price is the def's with the thing's stuff.
    value = calculated_base_market_value(source, *req.def, req.stuff);
  } else {
    if (&stat != &market_value) return source.value_unfinalized(req, market_value);
    value = plain_value_unfinalized(source, req, stat);
  }
  // ThingComp.GetStatOffset and GetStatFactor: of the comps a fight's things
  // have, only CompUniqueWeapon's traits would add to the price.
  if (req.has_thing() && has_comp_class(*req.thing->def, "CompUniqueWeapon")) {
    throw std::logic_error(stat.def_name + " of " + describe(*req.thing) +
                           " reads CompUniqueWeapon's traits, which are not modelled");
  }
  return value;
}

float melee_dps(const StatWorkerSource& source, const StatRequest& req, bool apply_post_process) {
  const StatDefOf& of = source.of();
  const Pawn* pawn = req.has_thing() ? as_pawn(*req.thing) : nullptr;
  std::vector<MeleeVerbEntry> verbs;
  if (pawn != nullptr) verbs = available_melee_verbs(source, *pawn, of.melee_dps.def_name);
  // StatWorker_MeleeDPS.GetMeleeDamage.
  float damage = 0.0f;
  if (pawn != nullptr) {
    damage = weighted_over_melee_verbs(verbs, [&](const MeleeVerbEntry& e) {
               return source.verbs().melee_damage_amount(*e.verb_props, e.tool, pawn, e.equipment, hediff_source_of(e));
             }).value_or(0.0f);
  }
  // StatWorker_MeleeDPS.GetMeleeHitChance.
  const float hit_chance = req.has_thing()
                               ? source.stat_value(*req.thing, of.melee_hit_chance, apply_post_process)
                               : source.stat_value_abstract(*req.def, of.melee_hit_chance, nullptr);
  // StatWorker_MeleeDPS.GetMeleeCooldown: the weighted cooldown ticks in
  // seconds, or 1 without a usable verb.
  float cooldown = 1.0f;
  if (pawn != nullptr) {
    const std::optional<float> ticks = weighted_over_melee_verbs(verbs, [&](const MeleeVerbEntry& e) {
      return static_cast<float>(source.verbs().cooldown_ticks(*e.verb_props, e.tool, pawn, e.equipment));
    });
    if (ticks.has_value()) cooldown = *ticks / 60.0f;
  }
  return damage * hit_chance / cooldown;
}

float melee_armor_penetration(const StatWorkerSource& source, const StatRequest& req) {
  const Pawn* pawn = req.has_thing() ? as_pawn(*req.thing) : nullptr;
  if (pawn == nullptr) return 0.0f;
  const std::vector<MeleeVerbEntry> verbs =
      available_melee_verbs(source, *pawn, source.of().melee_armor_penetration.def_name);
  return weighted_over_melee_verbs(verbs, [&](const MeleeVerbEntry& e) {
           return source.verbs().armor_penetration(*e.verb_props, e.tool, pawn, e.equipment, hediff_source_of(e));
         })
      .value_or(0.0f);
}

// StatWorker_MeleeAverageDPS.FindTechHediffHediff: the hediff of the first
// recipe in database order that adds one and takes the item as an ingredient.
const HediffDef* find_tech_hediff_hediff(const DataPack& pack, const ThingDef& tech_hediff) {
  for (const RecipeDef& recipe : pack.defs<RecipeDef>()) {
    if (recipe.adds_hediff != nullptr && recipe.is_ingredient(tech_hediff)) return recipe.adds_hediff;
  }
  return nullptr;
}

float melee_average_dps(const StatWorkerSource& source, const StatRequest& req) {
  const ThingDef& def = *req.def;
  // StatWorker_MeleeAverageDPS.GetVerbsAndTools: a tech hediff item attacks
  // with the verbs and tools of the hediff its install recipe adds, when that
  // hediff gives any.
  const std::vector<VerbProperties>* def_verbs = &def.verbs;
  const std::vector<Tool>* def_tools = &def.tools;
  if (def.is_tech_hediff) {
    const HediffDef* hediff = find_tech_hediff_hediff(source.pack(), def);
    if (const auto* giver = hediff != nullptr ? hediff->comp_props<HediffCompProperties_VerbGiver>() : nullptr) {
      def_verbs = &giver->verbs;
      def_tools = &giver->tools;
    }
  }
  const std::vector<VerbPropertiesWithSource> verbs = melee_verb_properties(source, *def_verbs, *def_tools);
  const VerbStats& math = source.verbs();
  float damage = 0.0f;
  float cooldown = 0.0f;
  if (req.has_thing()) {
    const Thing& thing = *req.thing;
    const Pawn* attacker = current_weapon_user(thing);
    const auto weight = [&](const VerbPropertiesWithSource& v) {
      return math.melee_selection_weight(*v.verb_props, v.tool, attacker, &thing, nullptr, false);
    };
    damage = average_weighted(verbs, weight, [&](const VerbPropertiesWithSource& v) {
      return math.melee_damage_amount(*v.verb_props, v.tool, attacker, &thing, nullptr);
    });
    cooldown = average_weighted(verbs, weight, [&](const VerbPropertiesWithSource& v) {
      return math.cooldown(*v.verb_props, v.tool, attacker, &thing);
    });
  } else {
    const auto weight = [&](const VerbPropertiesWithSource& v) {
      return math.melee_selection_weight(*v.verb_props, v.tool, nullptr, &def, req.stuff, nullptr, false);
    };
    damage = average_weighted(verbs, weight, [&](const VerbPropertiesWithSource& v) {
      return math.melee_damage_amount(*v.verb_props, v.tool, nullptr, &def, req.stuff, nullptr);
    });
    cooldown = average_weighted(verbs, weight, [&](const VerbPropertiesWithSource& v) {
      return math.cooldown(*v.verb_props, v.tool, nullptr, &def, req.stuff);
    });
  }
  if (cooldown == 0.0f) return 0.0f;
  return damage / cooldown;
}

float melee_average_armor_penetration(const StatWorkerSource& source, const StatRequest& req) {
  const ThingDef& def = *req.def;
  const std::vector<VerbPropertiesWithSource> verbs = melee_verb_properties(source, def.verbs, def.tools);
  const VerbStats& math = source.verbs();
  if (req.has_thing()) {
    const Thing& thing = *req.thing;
    const Pawn* attacker = current_weapon_user(thing);
    return average_weighted(
        verbs,
        [&](const VerbPropertiesWithSource& v) {
          return math.melee_selection_weight(*v.verb_props, v.tool, attacker, &thing, nullptr, false);
        },
        [&](const VerbPropertiesWithSource& v) {
          return math.armor_penetration(*v.verb_props, v.tool, attacker, &thing, nullptr);
        });
  }
  return average_weighted(
      verbs,
      [&](const VerbPropertiesWithSource& v) {
        return math.melee_selection_weight(*v.verb_props, v.tool, nullptr, &def, req.stuff, nullptr, false);
      },
      [&](const VerbPropertiesWithSource& v) {
        return math.armor_penetration(*v.verb_props, v.tool, nullptr, &def, req.stuff, nullptr);
      });
}

float melee_damage_amount_trap(const StatWorkerSource& source, const StatRequest& req, const StatDef& stat) {
  // StatWorker_MeleeDamageAmount.GetValueUnfinalized: the stuff's multiplier
  // for the trap's damage armor category.
  float num = plain_value_unfinalized(source, req, stat);
  if (req.stuff != nullptr) {
    const DamageArmorCategoryDef* category = req.def->building.value().trap_damage_category;
    if (category != nullptr && category->mult_stat != nullptr) {
      num *= source.stat_value_abstract(*req.stuff, *category->mult_stat, nullptr);
    }
  }
  return num / 5.0f;
}

}  // namespace rwsim::stats
