// A gun loaded from a save under Combat Extended: BipodComp.PostExposeData at
// PostLoadInit (combat's bipod_post_load_init, which the scenario runs for a
// colony's guns at the start of a fight). The comp finds its CompFireModes:
// a gun saved folded takes SetUpInvert's properties, one saved set up
// SetupFromLoad's, the set-up and the folded changes together.

#include "game_fixture.hpp"
#include "rwsim/combat/ce_bipod.hpp"
#include "rwsim/combat/combat.hpp"
#include "rwsim/data/ce_comp_properties.hpp"
#include "rwsim/test/test.hpp"
#include "rwsim/world/thing_lifecycle.hpp"

using namespace rwsim;
using namespace rwsim::game_test;

TEST_CASE("ce bipod: PostLoadInit finds the fire modes and folds the bipod, or restores one saved set up") {
  Fight fight(ce_pack(), {40, 21}, 5);
  // An LMG made into hands never spawned: its comp has not found its
  // CompFireModes and keeps the def's properties.
  Thing& folded = make_thing(fight.world, &fight.def("Gun_LMG"));
  REQUIRE(folded.bipod.has_value());
  REQUIRE(folded.fire_modes.has_value());
  CHECK(!folded.bipod->has_comp_fire_mode);
  CHECK(!folded.bipod->verb_props_changed);
  const CompProperties_BipodComp& props = *combat::ce::bipod_props(folded);
  // bipodLMG: additionalrange 7, recoilMulton 0.9, recoilMultoff 1.5,
  // warmupMult 0.85 and warmupPenalty 2 (the pack's values); Gun_LMG's
  // VerbPropertiesCE: range 62, recoilAmount 1.38, warmupTime 1.3.
  CHECK_EQ(props.additionalrange, 7);
  CHECK_EQ(props.recoil_multoff, 1.5f);

  // Saved folded: SetUpInvert, the def's properties with the recoil times
  // recoilMultoff and the warmup times warmupPenalty.
  combat::ce::bipod_post_load_init(folded);
  CHECK(folded.bipod->has_comp_fire_mode);
  CHECK(!folded.bipod->is_set_up_rn);
  CHECK(folded.bipod->verb_props_changed);
  CHECK_EQ(folded.bipod->range, 62.0f);
  CHECK_EQ(folded.bipod->recoil_amount, 1.38f * props.recoil_multoff);
  CHECK_EQ(folded.bipod->warmup_time, 1.3f * props.warmup_penalty);

  // Saved set up (IsSetUpRn read back): SetupFromLoad, the def's properties
  // with the range plus additionalrange, the recoil times recoilMulton *
  // recoilMultoff and the warmup times warmupMult * warmupPenalty.
  Thing& set_up = make_thing(fight.world, &fight.def("Gun_LMG"));
  set_up.bipod->is_set_up_rn = true;
  combat::ce::bipod_post_load_init(set_up);
  CHECK(set_up.bipod->has_comp_fire_mode);
  CHECK(set_up.bipod->is_set_up_rn);
  CHECK_EQ(set_up.bipod->range, 62.0f + 7.0f);
  CHECK_EQ(set_up.bipod->recoil_amount, 1.38f * (props.recoil_multon * props.recoil_multoff));
  CHECK_EQ(set_up.bipod->warmup_time, 1.3f * (props.warmup_mult * props.warmup_penalty));
}
