// SkillRecord.TotallyDisabled through SkillDef.IsDisabled and the disabled
// work types (Pawn.GetDisabledWorkTypes) on the vanilla pack. Pack values used:
//   Skills: Shooting and Melee have disablingWorkTags Violent and
//     neverDisabledBasedOnWorkTypes; the others neither.
//   Work types listing a skill as relevant (workTags; disabledForSlaves):
//     Medicine: Doctor (Caring). Social: Warden (Social; slaves), Childcare
//     (Social, Caring). Intellectual: Research and DarkStudy (Intellectual;
//     slaves). Artistic: Art (Artistic; slaves). Animals: Handling (Animals),
//     Hunting (Violent; slaves), Fishing (Animals).
//   Backstories: EscapedConvict90 disables Caring, Torturer37 Social and
//     Caring, ConventChild16 Intellectual and Violent.
//   Human lifeStageWorkSettings: Doctor 10, Warden 10, Childcare 0, Research
//     13, DarkStudy 13, Mining 7.

#include <cstdint>
#include <string_view>

#include "rwsim/core/ticks.hpp"
#include "rwsim/stats/skills.hpp"
#include "stats_fixture.hpp"

namespace rwsim::stats_test {
namespace {

struct SkillScene : Scene {
  const SkillDef& skill(std::string_view name) const { return pack->get<SkillDef>(name); }
  const WorkTypeDef& work_type(std::string_view name) const { return pack->get<WorkTypeDef>(name); }
  bool disabled(const Pawn& pawn, std::string_view name) const {
    return stats::skill_totally_disabled(*pack, pawn, skill(name));
  }
};

TEST_CASE("A skill the work tags leave enabled is disabled when every work type using it is") {
  SkillScene scene;
  Pawn& convict = scene.colonist();
  convict.adulthood = &scene.pack->get<BackstoryDef>("EscapedConvict90");
  // Caring disables Doctor, the one work type using Medicine, and Childcare,
  // but Warden keeps Social.
  CHECK(stats::work_type_disabled(convict, scene.work_type("Doctor")));
  CHECK(stats::work_type_disabled(convict, scene.work_type("Childcare")));
  CHECK(!stats::work_type_disabled(convict, scene.work_type("Warden")));
  CHECK(scene.disabled(convict, "Medicine"));
  CHECK(!scene.disabled(convict, "Social"));
  scene.set_skill(convict, "Medicine", 12);
  CHECK_EQ(stats::skill_level(*scene.pack, convict, scene.skill("Medicine")), 0);

  Pawn& torturer = scene.colonist();
  torturer.adulthood = &scene.pack->get<BackstoryDef>("Torturer37");
  CHECK(scene.disabled(torturer, "Social"));

  // Violent disables Shooting through its tags and Hunting, but Handling and
  // Fishing keep Animals; Intellectual disables Research and DarkStudy.
  Pawn& convent = scene.colonist();
  convent.childhood = &scene.pack->get<BackstoryDef>("ConventChild16");
  CHECK(scene.disabled(convent, "Shooting"));
  CHECK(stats::work_type_disabled(convent, scene.work_type("Hunting")));
  CHECK(!scene.disabled(convent, "Animals"));
  CHECK(scene.disabled(convent, "Intellectual"));
  CHECK(!scene.disabled(convent, "Construction"));

  // Skills that no source touches stay enabled.
  Pawn& plain = scene.colonist();
  for (const SkillDef& def : scene.pack->defs<SkillDef>()) CHECK(!stats::skill_totally_disabled(*scene.pack, plain, def));
}

TEST_CASE("A slave loses the disabledForSlaves work types but not its backstory's") {
  SkillScene scene;
  Pawn& slave = scene.colonist();
  slave.guest_status = GuestStatus::Slave;
  slave.adulthood = &scene.pack->get<BackstoryDef>("EscapedConvict90");
  // Pawn.GetDisabledWorkTypes reads backstories only for a pawn that is not a
  // slave, so Doctor stays enabled and Medicine with it.
  CHECK(!stats::work_type_disabled(slave, scene.work_type("Doctor")));
  CHECK(!scene.disabled(slave, "Medicine"));
  // GuestUtility.GetDisabledWorkTypes: Research and DarkStudy are both
  // disabled for slaves, so Intellectual is; Art alone uses Artistic. Social
  // keeps Childcare and Animals keeps Handling and Fishing.
  CHECK(scene.disabled(slave, "Intellectual"));
  CHECK(scene.disabled(slave, "Artistic"));
  CHECK(!scene.disabled(slave, "Social"));
  CHECK(!scene.disabled(slave, "Animals"));
  // Slavery is not a permanent disable.
  CHECK(!stats::work_type_disabled(slave, scene.work_type("Research"), true));
}

TEST_CASE("A child cannot do the work types its race reserves for older ages") {
  SkillScene scene;
  Pawn& child = scene.colonist();
  child.age_biological_ticks = static_cast<std::int64_t>(9.0 * ticks::kPerYear);
  // LifeStageWorkSettings.IsDisabled: AgeBiologicalYears 9 is below Doctor's
  // 10 and Research's 13, not below Mining's 7 or Childcare's 0.
  CHECK(stats::work_type_disabled(child, scene.work_type("Doctor")));
  CHECK(!stats::work_type_disabled(child, scene.work_type("Mining")));
  CHECK(!stats::work_type_disabled(child, scene.work_type("Doctor"), true));
  CHECK(scene.disabled(child, "Medicine"));
  CHECK(scene.disabled(child, "Intellectual"));
  CHECK(!scene.disabled(child, "Social"));
  child.age_biological_ticks = static_cast<std::int64_t>(10.0 * ticks::kPerYear);
  CHECK(!scene.disabled(child, "Medicine"));
}

TEST_CASE("PermanentlyDisabled reads only the permanent work type disables") {
  SkillScene scene;
  const auto permanently = [&](const Pawn& pawn, std::string_view name) {
    return stats::skill_permanently_disabled(*scene.pack, pawn, scene.skill(name));
  };
  // Backstory disables are permanent (Pawn.GetDisabledWorkTypes with
  // permanentOnly reads the backstories), and so are work tags.
  Pawn& convict = scene.colonist();
  convict.adulthood = &scene.pack->get<BackstoryDef>("EscapedConvict90");
  CHECK(permanently(convict, "Medicine"));
  Pawn& convent = scene.colonist();
  convent.childhood = &scene.pack->get<BackstoryDef>("ConventChild16");
  CHECK(permanently(convent, "Shooting"));
  CHECK(permanently(convent, "Intellectual"));
  // Slavery and the race's age limits are not: a slave has Intellectual and a
  // nine year old Medicine totally but not permanently disabled.
  Pawn& slave = scene.colonist();
  slave.guest_status = GuestStatus::Slave;
  CHECK(scene.disabled(slave, "Intellectual"));
  CHECK(!permanently(slave, "Intellectual"));
  Pawn& child = scene.colonist();
  child.age_biological_ticks = static_cast<std::int64_t>(9.0 * ticks::kPerYear);
  CHECK(scene.disabled(child, "Medicine"));
  CHECK(!permanently(child, "Medicine"));
}

TEST_CASE("SkillDef.IsDisabled reads the tags it is given") {
  SkillScene scene;
  Pawn& plain = scene.colonist();
  // Shooting's disablingWorkTags is Violent: the tags passed decide, whatever
  // the pawn's own are. Medicine is disabled by no tag of its own but by the
  // Caring work type Doctor, which the tags do not reach.
  CHECK(stats::skill_disabled_by(*scene.pack, scene.skill("Shooting"), WorkTags::Violent, plain, true));
  CHECK(!stats::skill_disabled_by(*scene.pack, scene.skill("Shooting"), WorkTags::None, plain, true));
  CHECK(!stats::skill_disabled_by(*scene.pack, scene.skill("Medicine"), WorkTags::Caring, plain, true));
}

}  // namespace
}  // namespace rwsim::stats_test
