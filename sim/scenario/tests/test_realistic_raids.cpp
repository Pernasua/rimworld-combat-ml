// The realistic raids of the library (docs/scenario.md "Balance"):
// raid_walls_outlanders, raid_killbox_tribals and raid_bunker_imperials, a
// Combat group of an outlander, a tribal and a hostile Empire faction's
// points against five drafted colonists with mid-game gear. The colonists
// carry medicine as a player's inventory stock gives it (one medicine of the
// Medicine stock group, up to its max); a seed builds the same forces and map
// every time and other seeds other forces; the Empire's raiders hold the
// titles their kinds give, each with its psylink and gear floor.

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/royalty_defs.hpp"
#include "rwsim/health/psychic_entropy.hpp"
#include "rwsim/scenario/pawn_royalty.hpp"
#include "rwsim/world/faction.hpp"
#include "scenario_run_fixture.hpp"

using namespace rwsim;
using namespace rwsim::scenario;
using namespace rwsim::scenario_test;

namespace {

constexpr std::string_view kRaids[] = {"raid_walls_outlanders", "raid_killbox_tribals", "raid_bunker_imperials"};

// Every pawn of the fight: its kind, cell, gear (def, stuff, quality, stack)
// and titles.
std::string forces(game::Simulation& sim, const ScenarioInstance& instance) {
  std::string out;
  for (const ThingId id : instance.pawns()) {
    const Pawn& pawn = pawn_of(sim, id);
    out += pawn.kind_def->def_name + " at " + std::to_string(pawn.position.x) + "," + std::to_string(pawn.position.z);
    for (const std::vector<Thing*>* things : {&pawn.equipment, &pawn.apparel, &pawn.inventory}) {
      for (const Thing* thing : *things) {
        out += " " + thing->def->def_name + "/" + (thing->stuff != nullptr ? thing->stuff->def_name : "-") + "/" +
               (thing->quality.has_value() ? std::to_string(static_cast<int>(*thing->quality)) : "-") + "x" +
               std::to_string(thing->stack_count);
      }
    }
    for (const RoyalTitleRecord& title : pawn.royal_titles) out += " title " + title.def->def_name;
    out += "; ";
  }
  return out;
}

int carried(const Pawn& pawn, const ThingDef& def) {
  int count = 0;
  for (const Thing* thing : pawn.inventory) {
    if (thing->def == &def) count += thing->stack_count;
  }
  return count;
}

}  // namespace

TEST_CASE("realistic raids: the colonists carry medicine as the Medicine inventory stock group gives it") {
  // Pawn_InventoryStockTracker keeps one thing of each InventoryStockGroupDef
  // the player sets, 0 to the group's max: one of MedicineHerbal,
  // MedicineIndustrial and MedicineUltratech, at most 3.
  const DataPack& pack = *vanilla_pack();
  const InventoryStockGroupDef& stock = pack.get<InventoryStockGroupDef>("Medicine");
  for (const std::string_view name : kRaids) {
    const std::string label(name);
    const ScenarioSpec spec = library_spec(name);
    REQUIRE(spec.teams[0].faction == "PlayerColony");
    BuiltScenario built = build(spec, 3);
    const TeamInstance& colony = built.instance.teams[0];
    REQUIRE(colony.squads.size() == spec.teams[0].squads.size());
    int colonists = 0;
    for (std::size_t s = 0; s < colony.squads.size(); ++s) {
      const SquadSpec& squad = spec.teams[0].squads[s];
      CHECK(squad.drafted);
      REQUIRE(colony.squads[s].pawns.size() == squad.pawns.size());
      for (std::size_t p = 0; p < squad.pawns.size(); ++p) {
        const PawnSpec& listed = squad.pawns[p];
        REQUIRE(listed.medicine.has_value());
        REQUIRE(listed.medicine->size() == 1u);
        const ThingDef& medicine = pack.get<ThingDef>(listed.medicine->front().def);
        const int count = listed.medicine->front().count;
        CHECK(std::ranges::find(stock.thing_defs, &medicine) != stock.thing_defs.end());
        CHECK(count >= 1);
        CHECK(count <= stock.max);
        // The built colonist carries that stack and no other medicine.
        const Pawn& pawn = pawn_of(*built.sim, colony.squads[s].pawns[p].pawn);
        for (const ThingDef* def : stock.thing_defs) CHECK_EQ(carried(pawn, *def), def == &medicine ? count : 0);
        if (!pawn.equipment.empty() && pawn.apparel.size() >= 2u) ++colonists;
      }
    }
    // Five colonists, each with a primary and at least a vest and a helmet.
    if (colonists != 5) test::fail(__FILE__, __LINE__, label + ": " + std::to_string(colonists) + " armed colonists");
  }
}

TEST_CASE("realistic raids: a seed builds the same forces and map, other seeds other forces") {
  for (const std::string_view name : kRaids) {
    const std::string label(name);
    const ScenarioSpec spec = library_spec(name);
    std::set<std::string> seen;
    for (std::uint64_t seed = 1; seed <= 4; ++seed) {
      BuiltScenario first = build(spec, seed);
      BuiltScenario again = build(spec, seed);
      CHECK(first.sim->state_hash() == again.sim->state_hash());
      const std::string drawn = forces(*first.sim, first.instance);
      if (drawn != forces(*again.sim, again.instance)) {
        test::fail(__FILE__, __LINE__, label + " seed " + std::to_string(seed) + " builds other forces");
      }
      seen.insert(drawn);
    }
    if (seen.size() != 4u) test::fail(__FILE__, __LINE__, label + ": two seeds build the same forces");
  }
}

TEST_CASE("realistic raids: the Empire's raiders hold their kinds' titles in the Empire with the title's psylink and gear "
          "floor") {
  const ScenarioSpec spec = library_spec("raid_bunker_imperials");
  CHECK(spec.teams[1].faction == "Empire");
  CHECK(spec.teams[1].hostile);
  int titled = 0;
  int psylinked = 0;
  for (std::uint64_t seed = 1; seed <= 8; ++seed) {
    BuiltScenario built = build(spec, seed);
    World& world = built.sim->world();
    const Faction* empire = world.find_faction(built.instance.teams[1].faction);
    const Faction* colony = world.find_faction(built.instance.teams[0].faction);
    CHECK(relation_kind_with(*empire, *colony) == FactionRelationKind::Hostile);
    for (const SquadInstance& squad : built.instance.teams[1].squads) {
      for (const PawnInstance& member : squad.pawns) {
        const Pawn& pawn = pawn_of(*built.sim, member.pawn);
        const RoyalTitleDef* title = current_title(pawn, empire->id);
        const std::vector<const RoyalTitleDef*> holdable = titles_kind_can_hold(*pawn.kind_def);
        if (std::ranges::find(holdable, title) == holdable.end()) {
          test::fail(__FILE__, __LINE__, pawn.kind_def->def_name + " holds a title its kind does not give");
        }
        if (title == nullptr) continue;
        ++titled;
        CHECK_EQ(pawn.royal_titles.size(), 1u);
        CHECK_EQ(health::psylink_level(pawn), title->max_psylink_level);
        if (title->max_psylink_level > 0) ++psylinked;
        for (const std::vector<Thing*>* gear : {&pawn.equipment, &pawn.apparel}) {
          for (const Thing* thing : *gear) {
            if (thing->quality.has_value()) CHECK(*thing->quality >= title->required_minimum_apparel_quality);
          }
        }
      }
    }
  }
  std::printf("realistic raids: the Empire's raiders over seeds 1 to 8: %d titled, %d with a psylink\n", titled,
              psylinked);
  CHECK(titled > 0);
}
