// SimpleSidearms.PawnSidearmsGenerator runs after the pawn's regular gear.
// A scenario's explicit sidearms replace the resulting inventory later.

#include "pawn_gear.hpp"

#include <algorithm>
#include <initializer_list>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "rwsim/ai/equip.hpp"
#include "rwsim/combat/equipment.hpp"
#include "rwsim/combat/sidearms.hpp"
#include "rwsim/core/rng.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/pawn_kind_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/scenario/rng_purposes.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/stat_source.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim::scenario::detail {
namespace {

using Tags = std::vector<std::string_view>;

// SidearmWeaponTagMapDef. Build the pools once. Each higher tier also
// allows the lighter weapons of the tier below it.
using TagMap = std::map<std::string_view, Tags>;

TagMap build_sidearm_pools() {
  const auto extend = [](Tags base, std::initializer_list<std::string_view> extra) {
    base.insert(base.end(), extra);
    return base;
  };
  const Tags basic = {"ImprovisedMelee", "MedievalMeleeBasic"};
  const Tags decent = extend(basic, {"MedievalMeleeDecent"});
  const Tags advanced = extend(decent, {"MedievalMeleeAdvanced"});
  const Tags guns = extend(advanced, {"Revolver", "SimpleGun", "Gun"});
  const Tags industrial = extend(guns, {"IndustrialGunAdvanced"});

  const Tags tribal = {"ImprovisedMelee", "NeolithicMeleeBasic"};
  const Tags tribal_decent = extend(tribal, {"NeolithicMeleeDecent"});
  const Tags tribal_advanced = extend(tribal_decent, {"NeolithicMeleeAdvanced"});
  const Tags chief = extend(tribal_advanced, {"NeolithicRangedBasic", "NeolithicRangedDecent"});

  return {
      {"MedievalMeleeBasic", basic},
      {"MedievalMeleeDecent", decent},
      {"MedievalMeleeAdvanced", advanced},
      {"UltratechMelee", extend(advanced, {"UltratechMelee"})},
      {"Bladelink", {}},
      {"Revolver", extend(basic, {"Revolver"})},
      {"SimpleGun", extend(basic, {"Revolver", "SimpleGun"})},
      {"GunSingleUse", extend(decent, {"Revolver", "SimpleGun", "GunSingleUse"})},
      {"Gun", guns},
      {"SniperRifle", guns},
      {"GrenadeEMP", guns},
      {"GrenadeDestructive", guns},
      {"IndustrialGunAdvanced", industrial},
      {"SpacerGun", extend(industrial, {"SpacerGun"})},
      {"NeolithicMeleeBasic", tribal},
      {"NeolithicMeleeDecent", tribal_decent},
      {"NeolithicMeleeAdvanced", tribal_advanced},
      {"NeolithicRangedBasic", extend(tribal, {"NeolithicRangedBasic"})},
      {"NeolithicRangedDecent", extend(tribal_decent, {"NeolithicRangedBasic", "NeolithicRangedDecent"})},
      {"NeolithicRangedHeavy", chief},
      {"NeolithicRangedChief", chief},
  };
}

Tags sidearm_tags(const PawnKindDef& kind) {
  static const TagMap pools = build_sidearm_pools();
  Tags result;
  bool mapped = false;
  for (const std::string& tag : kind.weapon_tags) {
    const auto found = pools.find(tag);
    if (found == pools.end()) continue;
    mapped = true;
    result.insert(result.end(), found->second.begin(), found->second.end());
  }
  // An explicitly empty pool (Bladelink) also counts as a match.
  if (!mapped) result.assign(kind.weapon_tags.begin(), kind.weapon_tags.end());
  return result;
}

bool has_trait(const Pawn& pawn, std::string_view name) {
  return std::ranges::any_of(pawn.traits, [&](const TraitRecord& trait) {
    return !trait.suppressed && trait.def->def_name == name;
  });
}

const GearPair* choose_sidearm(World& world, const Pawn& pawn, const std::vector<GearPair>& pairs, float budget,
                              Rand& rand) {
  const SidearmCapacity capacity(world, pawn);
  const bool melee_only = has_trait(pawn, "Brawler");
  const bool ranged_only = has_trait(pawn, "Wimp");
  // TryGenerateSidearmFor counts the query, then enumerates it again for
  // the weighted pick. Both passes roll generateAllowChance before price
  // and trait filters. Rejected items never draw a selection weight.
  std::vector<const GearPair*> candidates;
  for (int pass = 0; pass < 2; ++pass) {
    candidates.clear();
    for (const GearPair& pair : pairs) {
      if (capacity.check(*pair.thing, pair.stuff) != WeaponOrderRefusal::None) continue;
      if (!rand.chance(pair.thing->generate_allow_chance)) continue;
      if (melee_only && !pair.thing->is_melee_weapon()) continue;
      if (ranged_only && !pair.thing->is_ranged_weapon()) continue;
      if (pair.price <= budget) candidates.push_back(&pair);
    }
    if (candidates.empty()) return nullptr;
  }
  auto selected = rand.try_random_element_by_weight_enumerable(candidates, [](const GearPair* pair) {
    return pair->commonality() * std::max(1.0f, pair->price);
  });
  return selected ? *selected : nullptr;
}

}  // namespace

void generate_sidearms(World& world, Pawn& pawn, const PawnGenerationRequest& request, Rand& rand) {
  const Thing* held = primary(pawn);
  if (!held || !combat::uses_sidearms(world, pawn) || work_tag_is_disabled(pawn, WorkTags::Violent) ||
      !health::capable_of(world, pawn, world.pack().get<PawnCapacityDef>("Manipulation"))) return;
  const PawnKindDef& kind = *pawn.kind_def;
  // The Basic preset tests one seeded roll twice, first at 50% then at
  // 25%. Its two budget multipliers have the same values.
  const float roll = world.rand(rng_purpose::kPawnSeededChance, pawn.id ^ 28554824).value();
  if (roll >= 0.5f) return;
  const Tags tags = sidearm_tags(kind);
  if (tags.empty()) return;
  auto pairs = sidearm_pairs(world);
  std::erase_if(pairs, [&](const GearPair& pair) {
    if (pair.stuff && (pair.stuff->def_name == "Gold" || pair.stuff->def_name == "Silver")) return true;
    if (pair.commonality() <= 0.0f) return true;
    return std::ranges::none_of(pair.thing->weapon_tags, [&](const std::string& tag) {
      return std::ranges::find(tags, tag) != tags.end();
    });
  });
  const auto& market = world.pack().get<StatDef>("MarketValue");
  const float price = world.stats->stat_value_abstract(*held->def, market, held->stuff);
  for (const float fraction : {0.5f, 0.25f}) {
    if (roll >= fraction) break;
    const float budget = std::min(kind.weapon_money.random_in_range(rand), price) * fraction;
    const GearPair* pair = choose_sidearm(world, pawn, pairs, budget, rand);
    if (!pair) break;
    // CE already generated its own loadout. A Simple Sidearms gun gets
    // neither a free reload nor additional ammunition.
    Thing& item = make_generated_weapon(world, pawn, request, *pair, rand);
    combat::add_to_inventory(world, pawn, item);
  }
}

}  // namespace rwsim::scenario::detail
