// rwsim-eval-1 (eval_report.hpp): the Wilson interval derived by hand, a
// synthetic paired evaluation summarized by hand, the report written and
// read back equal, a tampered summary refused, and a report of real duels
// through the Env.

#include <stdexcept>

#include "env_run_fixture.hpp"
#include "rwsim/env/eval_report.hpp"

using namespace rwsim;
using namespace rwsim::env;
using namespace rwsim::env_test;

namespace {

TeamStats stats(int pawns, int shots, int first_shot, float dealt, std::int64_t pawn_ticks, int decisions, int continues,
                int changes, int reactions, std::int64_t reaction_ticks) {
  TeamStats s;
  s.pawns = pawns;
  s.shots = shots;
  s.first_shot_tick = first_shot;
  s.damage_dealt = dealt;
  s.damage_taken = 0.0f;
  s.active_pawn_ticks = pawn_ticks;
  s.decisions = decisions;
  s.continues = continues;
  s.intent_changes = changes;
  s.reactions = reactions;
  s.reaction_ticks = reaction_ticks;
  return s;
}

EvalEpisode episode(std::uint64_t seed, bool mirrored, std::string a, std::string b, TeamResult first, TeamResult second,
                    EndReason reason, int end_tick, TeamStats sa, TeamStats sb) {
  EvalEpisode e;
  e.seed = seed;
  e.mirrored = mirrored;
  e.controllers = {std::move(a), std::move(b)};
  e.outcome.state = EpisodeState::Terminated;
  e.outcome.reason = reason;
  e.outcome.end_tick = end_tick;
  e.outcome.teams = {first, second};
  e.start_tick = 0;
  e.stats.teams = {sa, sb};
  return e;
}

// Seed 1 and 2, each played twice with the sides swapped.
EvalReport synthetic() {
  EvalReport report;
  report.scenario = library_spec("duel_pistols").to_json();
  report.team_roles = {"skirmisher", "skirmisher"};
  report.seeds = {1, 2};
  const TeamResult W = TeamResult::Win;
  const TeamResult L = TeamResult::Loss;
  report.episodes = {
      episode(1, false, "bot:rush", "bot:hold", W, L, EndReason::Elimination, 600,
              stats(1, 10, 120, 50.0f, 600, 20, 5, 8, 4, 24), stats(1, 6, 150, 20.0f, 600, 20, 20, 1, 0, 0)),
      episode(1, true, "bot:hold", "bot:rush", L, W, EndReason::Elimination, 1200,
              stats(1, 4, 300, 10.0f, 1200, 40, 40, 1, 2, 12), stats(1, 12, 90, 70.0f, 1200, 40, 10, 15, 6, 36)),
      episode(2, false, "bot:rush", "bot:hold", L, L, EndReason::Timeout, 10800,
              stats(1, 0, -1, 0.0f, 10800, 360, 300, 2, 0, 0), stats(1, 0, -1, 0.0f, 10800, 360, 360, 1, 0, 0)),
      episode(2, true, "bot:hold", "bot:rush", L, W, EndReason::Elimination, 900,
              stats(1, 3, 200, 5.0f, 900, 30, 30, 1, 0, 0), stats(1, 9, 100, 60.0f, 900, 30, 6, 12, 3, 18)),
  };
  return report;
}

}  // namespace

TEST_CASE("eval report: the Wilson score interval at 95 percent matches the hand derivation") {
  // 7 of 10, z = 1.959964, z^2 = 3.841459: denominator 1 + 0.3841459 =
  // 1.3841459; centre (0.7 + 0.1920729) / 1.3841459 = 0.6444934; half
  // 1.959964 * sqrt(0.021 + 0.0096036) / 1.3841459 = 0.2477153.
  const WinRate seven = win_rate(7, 10);
  CHECK_EQ(seven.rate, 0.7);
  CHECK_NEAR(seven.low, 0.3967781, 1e-6);
  CHECK_NEAR(seven.high, 0.8922087, 1e-6);
  // 10 of 10: centre 1.1920729 / 1.3841459 = 0.8612336, half 1.959964 *
  // sqrt(0.0096036) / 1.3841459 = 0.1387664, so the top is 1.
  const WinRate all = win_rate(10, 10);
  CHECK_NEAR(all.low, 0.7224672, 1e-6);
  CHECK_NEAR(all.high, 1.0, 1e-12);
  const WinRate none = win_rate(0, 0);
  CHECK_EQ(none.rate, 0.0);
  CHECK_EQ(none.high, 0.0);
}

TEST_CASE("eval report: a paired evaluation summarizes per controller and side, and round trips") {
  const EvalReport report = synthetic();
  const EvalSummary summary = summarize(report);
  CHECK_EQ(summary.episodes, 4);
  CHECK_EQ(summary.timeout_rate, 0.25);
  // (600 + 1200 + 10800 + 900) / 4.
  CHECK_EQ(summary.mean_length_ticks, 3375.0);
  // The first shots of the episodes with one: 120, 90 and 100.
  CHECK_NEAR(summary.mean_ticks_to_first_shot, 310.0 / 3.0, 1e-12);
  REQUIRE(summary.controllers.size() == 2u);
  const ControllerSummary& rush = summary.controllers[0];
  CHECK_EQ(rush.controller, "bot:rush");
  CHECK_EQ(rush.overall.episodes, 4);
  CHECK_EQ(rush.overall.wins, 3);
  REQUIRE(rush.by_team.size() == 2u);
  CHECK_EQ(rush.by_team[0].episodes, 2);
  CHECK_EQ(rush.by_team[0].wins, 1);
  CHECK_EQ(rush.by_team[1].episodes, 2);
  CHECK_EQ(rush.by_team[1].wins, 2);
  // Rush's teams: 10 + 12 + 0 + 9 = 31 shots and 50 + 70 + 0 + 60 = 180
  // damage over 600 + 1200 + 10800 + 900 = 13500 pawn ticks, 3.75 pawn
  // minutes; 20 + 40 + 360 + 30 = 450 decisions of 4 pawns, 5 + 10 + 300 + 6
  // = 321 continues, 8 + 15 + 2 + 12 = 37 changes, 24 + 36 + 18 = 78
  // reaction ticks over 4 + 6 + 3 = 13 reactions.
  CHECK_NEAR(rush.shots_per_pawn_minute, 31.0 / 3.75, 1e-12);
  CHECK_NEAR(rush.damage_per_pawn_minute, 180.0 / 3.75, 1e-12);
  CHECK_EQ(rush.decisions_per_pawn, 112.5);
  CHECK_NEAR(rush.continue_rate, 321.0 / 450.0, 1e-12);
  CHECK_EQ(rush.intent_changes_per_pawn, 9.25);
  CHECK_EQ(rush.mean_reaction_ticks, 6.0);
  const ControllerSummary& hold = summary.controllers[1];
  CHECK_EQ(hold.overall.wins, 0);
  CHECK_EQ(hold.overall.episodes, 4);

  const Json json = eval_report_to_json(report);
  CHECK_EQ(json.at("format").as_string(), "rwsim-eval-1");
  CHECK_EQ(json.at("summary").at("controllers").at(0).at("overall").at("wins").as_int(), 3);
  CHECK(eval_report_from_json(Json::parse(json.dump())) == report);

  Json tampered = json;
  Json summary_json = json.at("summary");
  summary_json.set("timeout_rate", 0.0);
  tampered.set("summary", summary_json);
  CHECK_THROWS_AS(eval_report_from_json(tampered), std::invalid_argument);
  Json short_episode = json;
  Json episodes = json.at("episodes");
  Json first = episodes.at(0);
  first.set("controllers", Json::parse(R"(["bot:rush"])"));
  episodes.as_array()[0] = first;
  short_episode.set("episodes", episodes);
  CHECK_THROWS_AS(eval_report_from_json(short_episode), std::invalid_argument);
}

TEST_CASE("eval report: a truncated episode contributes play statistics and no win or loss") {
  EvalReport report = synthetic();
  EvalEpisode& cut = report.episodes.front();
  cut.outcome.state = EpisodeState::Truncated;
  cut.outcome.reason = EndReason::Truncated;
  cut.outcome.teams = {TeamResult::Undecided, TeamResult::Undecided};
  const EvalSummary summary = summarize(report);
  CHECK_EQ(summary.episodes, 4);
  CHECK_EQ(summary.controllers[0].overall.episodes, 3);
  CHECK_EQ(summary.controllers[0].overall.wins, 2);
  CHECK_EQ(summary.controllers[0].by_team[0].episodes, 1);
  CHECK_EQ(summary.controllers[1].by_team[1].episodes, 1);
  CHECK_EQ(summary.controllers[0].decisions_per_pawn, 112.5);
  const Json current = eval_report_to_json(report);
  CHECK(eval_report_from_json(current) == report);

  // Older rwsim-eval-1 writers counted each undecided result as a loss.
  EvalReport counted = report;
  counted.episodes.front().outcome.teams = {TeamResult::Loss, TeamResult::Loss};
  Json legacy = current;
  legacy.set("summary", eval_report_to_json(counted).at("summary"));
  CHECK(eval_report_from_json(legacy) == report);
}

TEST_CASE("eval report: duels through the Env, both orderings, labelled and read back") {
  EvalReport report;
  for (const bool mirrored : {false, true}) {
    const std::vector<std::string> controllers =
        mirrored ? std::vector<std::string>{"bot:hold", "bot:rush"} : std::vector<std::string>{"bot:rush", "bot:hold"};
    Env env(world_test::vanilla_pack(), config_for(library_spec("duel_pistols"), controllers));
    for (const std::uint64_t seed : {1u, 2u}) {
      const RunLog log = run_episode(env, seed);
      REQUIRE(log.outcome.state == EpisodeState::Terminated);
      if (report.team_roles.empty()) report = eval_report_for(env);
      report.episodes.push_back(eval_episode(env, seed, mirrored, controllers));
      const TeamStats& rush = env.stats().teams[mirrored ? 1u : 0u];
      CHECK_EQ(rush.pawns, 1);
      CHECK(rush.decisions > 0);
      CHECK(rush.active_pawn_ticks > 0);
    }
  }
  report.seeds = {1, 2};
  CHECK(!report.assault_only);
  CHECK((report.team_roles == std::vector<std::string>{"skirmisher", "skirmisher"}));
  CHECK(eval_report_from_json(Json::parse(eval_report_to_json(report).dump())) == report);
  const EvalSummary summary = summarize(report);
  REQUIRE(summary.controllers.size() == 2u);
  CHECK_EQ(summary.controllers[0].overall.episodes + summary.controllers[1].overall.episodes, 8);

  Env raid(world_test::vanilla_pack(),
           config_for(library_spec("raid_killbox_8v5"), {"bot:killbox_camper", "bot:deathball_focus"}));
  SlotBuffers buffers(raid);
  raid.reset(1, buffers.view());
  const EvalReport raid_report = eval_report_for(raid);
  CHECK(raid_report.assault_only);
  CHECK((raid_report.team_roles == std::vector<std::string>{"defender", "attacker"}));
}
