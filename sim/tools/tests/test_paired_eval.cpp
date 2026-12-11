// Paired evaluation (paired_eval.hpp): each seed played from both seats in a
// fixed order, the summary's per side counts tallied by hand from the
// episodes, the raid's sides scored separately, and the refusals.

#include <stdexcept>

#include "rwsim/core/json.hpp"
#include "rwsim/env/eval_report.hpp"
#include "rwsim/tools/fight_runner.hpp"
#include "rwsim/tools/paired_eval.hpp"
#include "tools_fixture.hpp"

using namespace rwsim;
using namespace rwsim::tools;
using namespace rwsim::tools_test;

namespace {

PairedEval duels(std::vector<std::uint64_t> seeds) {
  PairedEval eval;
  eval.config = library_config("duel_pistols", {});
  eval.a = "bot:rush";
  eval.b = "bot:hold";
  eval.seeds = std::move(seeds);
  return eval;
}

const env::ControllerSummary& summary_of(const env::EvalSummary& summary, std::string_view controller) {
  for (const env::ControllerSummary& c : summary.controllers) {
    if (c.controller == controller) return c;
  }
  throw std::logic_error("no summary for " + std::string(controller));
}

}  // namespace

TEST_CASE("paired eval: three seeds give six episodes, each seed played from both seats") {
  const env::EvalReport report = paired_eval(pack(), duels({1, 2, 3}));
  REQUIRE(report.episodes.size() == 6u);
  CHECK(report.seeds == std::vector<std::uint64_t>({1, 2, 3}));
  const std::vector<std::string> ab = {"bot:rush", "bot:hold"};
  const std::vector<std::string> ba = {"bot:hold", "bot:rush"};
  for (std::size_t i = 0; i < report.episodes.size(); ++i) {
    const env::EvalEpisode& e = report.episodes[i];
    // Seed by seed, the unmirrored ordering first.
    CHECK_EQ(e.seed, i / 2 + 1);
    CHECK_EQ(e.mirrored, i % 2 == 1);
    CHECK(e.controllers == (e.mirrored ? ba : ab));
    CHECK(e.outcome.state == env::EpisodeState::Terminated);
  }
  // The two orderings of a seed are different fights: the bots trade seats.
  CHECK(report.episodes[0].stats != report.episodes[1].stats);
  CHECK(env::eval_report_from_json(Json::parse(env::eval_report_to_json(report).dump())) == report);
}

TEST_CASE("paired eval: the summary counts each controller's wins per side as tallied from the episodes") {
  const env::EvalReport report = paired_eval(pack(), duels({1, 2}));
  // By hand: A (bot:rush) plays team 0 in the unmirrored episodes and team 1
  // in the mirrored ones; B the reverse.
  int a_wins[2] = {0, 0};
  int b_wins[2] = {0, 0};
  int timeouts = 0;
  for (const env::EvalEpisode& e : report.episodes) {
    const int a_team = e.mirrored ? 1 : 0;
    const int b_team = 1 - a_team;
    a_wins[a_team] += e.outcome.teams[static_cast<std::size_t>(a_team)] == env::TeamResult::Win ? 1 : 0;
    b_wins[b_team] += e.outcome.teams[static_cast<std::size_t>(b_team)] == env::TeamResult::Win ? 1 : 0;
    timeouts += e.outcome.reason == env::EndReason::Timeout ? 1 : 0;
  }
  const env::EvalSummary summary = env::summarize(report);
  CHECK_EQ(summary.episodes, 4);
  CHECK_EQ(summary.timeout_rate, timeouts / 4.0);
  const env::ControllerSummary& a = summary_of(summary, "bot:rush");
  const env::ControllerSummary& b = summary_of(summary, "bot:hold");
  REQUIRE(a.by_team.size() == 2u);
  REQUIRE(b.by_team.size() == 2u);
  for (std::size_t t = 0; t < 2; ++t) {
    CHECK_EQ(a.by_team[t].episodes, 2);
    CHECK_EQ(b.by_team[t].episodes, 2);
    CHECK_EQ(a.by_team[t].wins, a_wins[t]);
    CHECK_EQ(b.by_team[t].wins, b_wins[t]);
    const env::WinRate expected = env::win_rate(a_wins[t], 2);
    CHECK_EQ(a.by_team[t].low, expected.low);
    CHECK_EQ(a.by_team[t].high, expected.high);
  }
  CHECK_EQ(a.overall.episodes, 4);
  CHECK_EQ(a.overall.wins, a_wins[0] + a_wins[1]);
  CHECK_EQ(b.overall.wins, b_wins[0] + b_wins[1]);
  // A skirmish has no draw: every episode is a win for one side or a timeout
  // lost by both.
  CHECK_EQ(a.overall.wins + b.overall.wins + timeouts, 4);
}

TEST_CASE("paired eval: a raid scores the controllers as the defence and as the attack") {
  PairedEval eval;
  eval.config = library_config("raid_6_vs_4_colonists", {});
  eval.a = "vanilla";
  eval.b = "bot:killbox_camper";
  eval.seeds = {1};
  const env::EvalReport report = paired_eval(pack(), eval);
  CHECK(report.assault_only);
  CHECK(report.team_roles == std::vector<std::string>({"defender", "attacker"}));
  REQUIRE(report.episodes.size() == 2u);
  CHECK(report.episodes[0].controllers == std::vector<std::string>({"vanilla", "bot:killbox_camper"}));
  CHECK(report.episodes[1].controllers == std::vector<std::string>({"bot:killbox_camper", "vanilla"}));
  const env::EvalSummary summary = env::summarize(report);
  // Each controller defended once and attacked once.
  for (const env::ControllerSummary& c : summary.controllers) {
    REQUIRE(c.by_team.size() == 2u);
    CHECK_EQ(c.by_team[0].episodes, 1);
    CHECK_EQ(c.by_team[1].episodes, 1);
  }
}

TEST_CASE("paired eval: replays of both orderings are written") {
  const TempDir dir("paired_replays");
  PairedEval eval = duels({4});
  eval.replay_dir = dir.path();
  static_cast<void>(paired_eval(pack(), eval));
  CHECK(std::filesystem::is_regular_file(dir.path() / "duel_pistols-s4.replay.json"));
  CHECK(std::filesystem::is_regular_file(dir.path() / "duel_pistols-s4-mirrored.replay.json"));
}

TEST_CASE("paired eval: refuses no seeds, the policy, and a scenario without two teams") {
  CHECK_THROWS_AS(paired_eval(pack(), duels({})), std::invalid_argument);
  PairedEval policy = duels({1});
  policy.b = "policy";
  CHECK_THROWS_AS(paired_eval(pack(), policy), std::invalid_argument);
  PairedEval three = duels({1});
  three.config.scenario.teams.push_back(three.config.scenario.teams[0]);
  CHECK_THROWS_AS(paired_eval(pack(), three), std::invalid_argument);
}
