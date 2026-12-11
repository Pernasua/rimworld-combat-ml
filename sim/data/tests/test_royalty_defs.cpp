// Royalty's titles and the inventory stock groups in the vanilla pack, with
// the numbers of RoyalTitles_Empire.xml, PawnKinds_Empire.xml,
// Faction_Empire.xml and InventoryStockGroups.xml: each title's seniority,
// favor cost, psylink, gear floor, work tags and abilities; the Empire's
// awardable titles in seniority order (FactionDef.RoyalTitlesAwardableInSeniorityOrderForReading);
// the title fields of its kinds; the Medicine stock group.

#include <filesystem>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

#include "rwsim/data/ability_defs.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/faction_defs.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/pawn_kind_defs.hpp"
#include "rwsim/data/royalty_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/test/test.hpp"

using namespace rwsim;

namespace {

const DataPack& vanilla() {
  static const std::shared_ptr<const DataPack> pack = [] {
    const std::string path = test::source_path("data/packs/vanilla.json");
    if (!std::filesystem::exists(path)) throw std::runtime_error(path + " is missing: run scripts/check.sh");
    return DataPack::load_file(path);
  }();
  return *pack;
}

std::vector<std::string> names(const std::vector<const RoyalTitleDef*>& titles) {
  std::vector<std::string> out;
  for (const RoyalTitleDef* title : titles) out.push_back(title->def_name);
  return out;
}

}  // namespace

TEST_CASE("royalty defs: the Empire's titles bind their seniority, favor, psylink, gear floor, work tags and abilities") {
  const DataPack& pack = vanilla();
  CHECK_EQ(pack.defs<RoyalTitleDef>().size(), 11u);
  const RoyalTitleDef& freeholder = pack.get<RoyalTitleDef>("Freeholder");
  CHECK_EQ(freeholder.seniority, 0);
  CHECK_EQ(freeholder.favor_cost, 1);
  CHECK(freeholder.awardable());
  CHECK_EQ(freeholder.commonality, 1.0f);
  CHECK_EQ(freeholder.max_psylink_level, 0);
  CHECK((freeholder.tags == std::vector<std::string>{"EmpireTitle"}));
  CHECK(freeholder.required_minimum_apparel_quality == QualityCategory::Awful);
  const RoyalTitleDef& novice = pack.get<RoyalTitleDef>("Yeoman");
  CHECK_EQ(novice.seniority, 100);
  CHECK_EQ(novice.favor_cost, 6);
  CHECK_EQ(novice.max_psylink_level, 1);
  CHECK(novice.disabled_work_tags == WorkTags::None);
  // An acolyte does no cleaning.
  CHECK((pack.get<RoyalTitleDef>("Acolyte").disabled_work_tags & WorkTags::Cleaning) != WorkTags::None);
  // From praetor up: gear of at least Normal quality and the Speech ability.
  const RoyalTitleDef& praetor = pack.get<RoyalTitleDef>("Praetor");
  CHECK_EQ(praetor.max_psylink_level, 4);
  CHECK(praetor.required_minimum_apparel_quality == QualityCategory::Normal);
  REQUIRE(praetor.granted_abilities.size() == 1u);
  CHECK_EQ(praetor.granted_abilities.front()->def_name, "Speech");
  // The NPC titles (BaseEmpireTitleNPC) give level 6 and cost no favor.
  const RoyalTitleDef& duke = pack.get<RoyalTitleDef>("Duke");
  CHECK_EQ(duke.seniority, 700);
  CHECK_EQ(duke.max_psylink_level, 6);
  CHECK(!duke.awardable());
  CHECK_EQ(pack.get<RoyalTitleDef>("Stellarch").commonality, 0.1f);

  const FactionDef& empire = pack.get<FactionDef>("Empire");
  CHECK((empire.royal_title_tags == std::vector<std::string>{"EmpireTitle"}));
  CHECK((names(empire.royal_titles_awardable_in_seniority_order) ==
         std::vector<std::string>{"Freeholder", "Yeoman", "Acolyte", "Knight", "Praetor", "Baron", "Count"}));
  CHECK(empire.has_royal_titles());
  CHECK(!pack.get<FactionDef>("OutlanderRough").has_royal_titles());
}

TEST_CASE("royalty defs: the Empire's kinds name their titles") {
  const DataPack& pack = vanilla();
  const PawnKindDef& cataphract = pack.get<PawnKindDef>("Empire_Fighter_Cataphract");
  CHECK_EQ(cataphract.royal_title_chance, 0.1f);
  CHECK((names(cataphract.title_select_one) == std::vector<std::string>{"Freeholder", "Yeoman"}));
  REQUIRE(cataphract.min_title_required != nullptr);
  CHECK_EQ(cataphract.min_title_required->def_name, "Freeholder");
  CHECK(cataphract.title_required == nullptr);
  const PawnKindDef& trooper = pack.get<PawnKindDef>("Empire_Fighter_Trooper");
  CHECK(trooper.title_select_one.empty());
  CHECK_EQ(trooper.min_title_required->def_name, "Freeholder");
  CHECK_EQ(pack.get<PawnKindDef>("Empire_Fighter_StellicGuardRanged").royal_title_chance, 1.0f);
  REQUIRE(pack.get<PawnKindDef>("Empire_Royal_Knight").title_required != nullptr);
  CHECK_EQ(pack.get<PawnKindDef>("Empire_Royal_Knight").title_required->def_name, "Knight");
  const PawnKindDef& pirate = pack.get<PawnKindDef>("Pirate");
  CHECK(pirate.title_required == nullptr);
  CHECK(pirate.min_title_required == nullptr);
  CHECK(pirate.title_select_one.empty());
  CHECK_EQ(pirate.royal_title_chance, 0.0f);
}

TEST_CASE("royalty defs: the Medicine inventory stock group holds the three medicines, up to three") {
  const DataPack& pack = vanilla();
  REQUIRE(pack.defs<InventoryStockGroupDef>().size() == 1u);
  const InventoryStockGroupDef& medicine = pack.get<InventoryStockGroupDef>("Medicine");
  std::vector<std::string> things;
  for (const ThingDef* thing : medicine.thing_defs) things.push_back(thing->def_name);
  CHECK((things == std::vector<std::string>{"MedicineHerbal", "MedicineIndustrial", "MedicineUltratech"}));
  CHECK_EQ(medicine.min, 0);
  CHECK_EQ(medicine.max, 3);
  REQUIRE(medicine.default_thing_def != nullptr);
  CHECK_EQ(medicine.default_thing_def->def_name, "MedicineIndustrial");
}
