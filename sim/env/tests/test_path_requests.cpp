// Pawn_PathFollower's path requests in whole fights under the vanilla AI: a
// pawn makes a new request on at most two ticks in a row. Its path's last
// step ends with TryEnterNextPathCell's TrySetNewPathRequest, which keeps a
// pending request; a request needs two path finder ticks to become ready, so
// a pawn whose request was replaced on every tick never moved again. Two
// ticks in a row happen when a path starts on one tick (StartPath) and the
// pawn's 30-tick hash interval falls on the next, where NeedNewPath finds no
// path yet and asks again.

#include <cstdint>
#include <string>

#include "ce_env_fixture.hpp"
#include "env_run_fixture.hpp"
#include "rwsim/test/test.hpp"

using namespace rwsim;
using namespace rwsim::env;
using namespace rwsim::env_test;

namespace {

void check_no_frozen_pawn(Env& env, std::uint64_t seed, const std::string& label) {
  const RequestRun run = longest_request_run(env, seed, 6000);
  CHECK(run.fight_ticks >= 1000);
  if (run.ticks > 2) {
    CHECK_EQ(label + ": pawn " + std::to_string(run.pawn) + " re-made its request on " + std::to_string(run.ticks) +
                 " ticks to tick " + std::to_string(run.last_tick),
             "");
  }
}

}  // namespace

TEST_CASE("path requests: no pawn of a library fight waits on a request made again every tick") {
  // The fights where a pawn stood longest on its replaced request when the
  // last node replaced it: the Combat Extended fireteams' seed 5 (808 ticks
  // from tick 1843) and the full-suite squads' seed 11 (4,792 ticks from
  // tick 572).
  {
    Env env(ce_pack(), ce_config_for(ce_library_spec("ce_squad_4v4_fireteam"), {"vanilla", "vanilla"}));
    check_no_frozen_pawn(env, 5, "ce_squad_4v4_fireteam seed 5");
  }
  {
    Env env(world_test::vanilla_pack(), config_for(library_spec("squad_4v4_full_suite"), {"vanilla", "vanilla"}));
    check_no_frozen_pawn(env, 11, "squad_4v4_full_suite seed 11");
  }
}
