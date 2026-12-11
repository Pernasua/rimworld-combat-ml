#include "rwsim/env/eval_report.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

#include "format_fields.hpp"
#include "rwsim/env/env.hpp"

namespace rwsim::env {

namespace {

using format_fields::Field;

constexpr double kWilsonZ = 1.959963984540054;
constexpr double kTicksPerMinute = 3600.0;

double ratio(double numerator, double denominator) { return denominator > 0.0 ? numerator / denominator : 0.0; }

Json team_stats_json(const TeamStats& s) {
  Json out = Json::object();
  out.set("pawns", s.pawns);
  out.set("shots", s.shots);
  out.set("first_shot_tick", s.first_shot_tick);
  out.set("damage_dealt", s.damage_dealt);
  out.set("damage_taken", s.damage_taken);
  out.set("active_pawn_ticks", s.active_pawn_ticks);
  out.set("decisions", s.decisions);
  out.set("continues", s.continues);
  out.set("intent_changes", s.intent_changes);
  out.set("reactions", s.reactions);
  out.set("reaction_ticks", s.reaction_ticks);
  return out;
}

TeamStats team_stats_from(const Field& f) {
  f.expect_object({"pawns", "shots", "first_shot_tick", "damage_dealt", "damage_taken", "active_pawn_ticks",
                   "decisions", "continues", "intent_changes", "reactions", "reaction_ticks"});
  TeamStats s;
  s.pawns = f.at("pawns").integer();
  s.shots = f.at("shots").integer();
  s.first_shot_tick = f.at("first_shot_tick").integer();
  s.damage_dealt = f.at("damage_dealt").number();
  s.damage_taken = f.at("damage_taken").number();
  s.active_pawn_ticks = f.at("active_pawn_ticks").int64();
  s.decisions = f.at("decisions").integer();
  s.continues = f.at("continues").integer();
  s.intent_changes = f.at("intent_changes").integer();
  s.reactions = f.at("reactions").integer();
  s.reaction_ticks = f.at("reaction_ticks").int64();
  return s;
}

Json win_rate_json(const WinRate& w) {
  Json out = Json::object();
  out.set("episodes", w.episodes);
  out.set("wins", w.wins);
  out.set("win_rate", w.rate);
  out.set("wilson_low", w.low);
  out.set("wilson_high", w.high);
  return out;
}

Json summary_json(const EvalSummary& summary) {
  Json out = Json::object();
  out.set("episodes", summary.episodes);
  out.set("timeout_rate", summary.timeout_rate);
  out.set("mean_length_ticks", summary.mean_length_ticks);
  out.set("mean_ticks_to_first_shot", summary.mean_ticks_to_first_shot);
  Json controllers = Json::array();
  for (const ControllerSummary& c : summary.controllers) {
    Json entry = Json::object();
    entry.set("controller", c.controller);
    entry.set("overall", win_rate_json(c.overall));
    Json by_team = Json::array();
    for (const WinRate& w : c.by_team) by_team.push_back(win_rate_json(w));
    entry.set("by_team", std::move(by_team));
    entry.set("shots_per_pawn_minute", c.shots_per_pawn_minute);
    entry.set("damage_per_pawn_minute", c.damage_per_pawn_minute);
    entry.set("decisions_per_pawn", c.decisions_per_pawn);
    entry.set("continue_rate", c.continue_rate);
    entry.set("intent_changes_per_pawn", c.intent_changes_per_pawn);
    entry.set("mean_reaction_ticks", c.mean_reaction_ticks);
    controllers.push_back(std::move(entry));
  }
  out.set("controllers", std::move(controllers));
  return out;
}

std::uint64_t read_seed(const Field& f) {
  const std::int64_t seed = f.int64();
  if (seed < 0) f.fail("a seed is at least 0");
  return static_cast<std::uint64_t>(seed);
}

}  // namespace

WinRate win_rate(int wins, int episodes) {
  WinRate w;
  w.episodes = episodes;
  w.wins = wins;
  if (episodes <= 0) return w;
  const double n = static_cast<double>(episodes);
  const double p = static_cast<double>(wins) / n;
  const double z2 = kWilsonZ * kWilsonZ;
  const double denominator = 1.0 + z2 / n;
  const double center = (p + z2 / (2.0 * n)) / denominator;
  const double half = kWilsonZ * std::sqrt(p * (1.0 - p) / n + z2 / (4.0 * n * n)) / denominator;
  w.rate = p;
  w.low = std::max(0.0, center - half);
  w.high = std::min(1.0, center + half);
  return w;
}

namespace {

EvalSummary summarize_episodes(const EvalReport& report, bool count_undecided_as_loss) {
  struct Totals {
    std::string controller;
    int episodes = 0;
    int wins = 0;
    std::vector<std::pair<int, int>> by_team;
    double shots = 0.0;
    double damage = 0.0;
    double pawn_ticks = 0.0;
    double pawns = 0.0;
    double decisions = 0.0;
    double continues = 0.0;
    double intent_changes = 0.0;
    double reactions = 0.0;
    double reaction_ticks = 0.0;
  };
  std::vector<Totals> totals;
  EvalSummary summary;
  summary.episodes = static_cast<int>(report.episodes.size());
  int timeouts = 0;
  double length = 0.0;
  int shot_episodes = 0;
  double first_shot = 0.0;
  const std::size_t teams = report.team_roles.size();
  for (const EvalEpisode& episode : report.episodes) {
    timeouts += episode.outcome.reason == EndReason::Timeout ? 1 : 0;
    length += static_cast<double>(episode.outcome.end_tick - episode.start_tick);
    int first = -1;
    for (const TeamStats& s : episode.stats.teams) {
      if (s.first_shot_tick >= 0 && (first < 0 || s.first_shot_tick < first)) first = s.first_shot_tick;
    }
    if (first >= 0) {
      ++shot_episodes;
      first_shot += static_cast<double>(first - episode.start_tick);
    }
    for (std::size_t t = 0; t < episode.controllers.size(); ++t) {
      auto found = std::ranges::find_if(totals, [&](const Totals& x) { return x.controller == episode.controllers[t]; });
      if (found == totals.end()) {
        totals.push_back(Totals{episode.controllers[t], 0, 0, std::vector<std::pair<int, int>>(teams, {0, 0})});
        found = totals.end() - 1;
      }
      if (found->by_team.size() <= t) found->by_team.resize(t + 1, {0, 0});
      const TeamResult result = t < episode.outcome.teams.size() ? episode.outcome.teams[t] : TeamResult::Undecided;
      if (result != TeamResult::Undecided || count_undecided_as_loss) {
        const int win = result == TeamResult::Win ? 1 : 0;
        ++found->episodes;
        found->wins += win;
        ++found->by_team[t].first;
        found->by_team[t].second += win;
      }
      if (t >= episode.stats.teams.size()) continue;
      const TeamStats& s = episode.stats.teams[t];
      found->shots += s.shots;
      found->damage += s.damage_dealt;
      found->pawn_ticks += static_cast<double>(s.active_pawn_ticks);
      found->pawns += s.pawns;
      found->decisions += s.decisions;
      found->continues += s.continues;
      found->intent_changes += s.intent_changes;
      found->reactions += s.reactions;
      found->reaction_ticks += static_cast<double>(s.reaction_ticks);
    }
  }
  summary.timeout_rate = ratio(timeouts, summary.episodes);
  summary.mean_length_ticks = ratio(length, summary.episodes);
  summary.mean_ticks_to_first_shot = ratio(first_shot, shot_episodes);
  for (const Totals& t : totals) {
    ControllerSummary c;
    c.controller = t.controller;
    c.overall = win_rate(t.wins, t.episodes);
    for (const auto& [episodes, wins] : t.by_team) c.by_team.push_back(win_rate(wins, episodes));
    const double pawn_minutes = t.pawn_ticks / kTicksPerMinute;
    c.shots_per_pawn_minute = ratio(t.shots, pawn_minutes);
    c.damage_per_pawn_minute = ratio(t.damage, pawn_minutes);
    c.decisions_per_pawn = ratio(t.decisions, t.pawns);
    c.continue_rate = ratio(t.continues, t.decisions);
    c.intent_changes_per_pawn = ratio(t.intent_changes, t.pawns);
    c.mean_reaction_ticks = ratio(t.reaction_ticks, t.reactions);
    summary.controllers.push_back(std::move(c));
  }
  return summary;
}

}  // namespace

EvalSummary summarize(const EvalReport& report) { return summarize_episodes(report, false); }

Json episode_stats_json(const EpisodeStats& stats) {
  Json out = Json::array();
  for (const TeamStats& s : stats.teams) out.push_back(team_stats_json(s));
  return out;
}

Json eval_report_to_json(const EvalReport& report) {
  Json out = Json::object();
  out.set("format", kEvalReportFormat);
  out.set("scenario", report.scenario);
  Json roles = Json::array();
  for (const std::string& role : report.team_roles) roles.push_back(role);
  out.set("team_roles", std::move(roles));
  out.set("assault_only", report.assault_only);
  Json seeds = Json::array();
  for (const std::uint64_t seed : report.seeds) seeds.push_back(seed);
  out.set("seeds", std::move(seeds));
  Json episodes = Json::array();
  for (const EvalEpisode& episode : report.episodes) {
    Json entry = Json::object();
    entry.set("seed", episode.seed);
    entry.set("mirrored", episode.mirrored);
    Json controllers = Json::array();
    for (const std::string& c : episode.controllers) controllers.push_back(c);
    entry.set("controllers", std::move(controllers));
    entry.set("outcome", format_fields::outcome_to_json(episode.outcome));
    entry.set("start_tick", episode.start_tick);
    entry.set("stats", episode_stats_json(episode.stats));
    episodes.push_back(std::move(entry));
  }
  out.set("episodes", std::move(episodes));
  out.set("summary", summary_json(summarize(report)));
  return out;
}

EvalReport eval_report_from_json(const Json& json) {
  const Field root(kEvalReportFormat, "", json);
  root.expect_object({"format", "scenario", "team_roles", "assault_only", "seeds", "episodes", "summary"});
  if (root.at("format").string() != kEvalReportFormat) root.at("format").fail("expected \"rwsim-eval-1\"");
  EvalReport report;
  if (!root.at("scenario").json().is_object()) root.at("scenario").fail("expected an rwsim-scenario-1 object");
  report.scenario = root.at("scenario").json();
  const Field roles = root.at("team_roles");
  for (std::size_t i = 0; i < roles.size(); ++i) {
    const std::string role = roles[i].string();
    if (role != "attacker" && role != "defender" && role != "skirmisher") {
      roles[i].fail("expected attacker, defender or skirmisher");
    }
    report.team_roles.push_back(role);
  }
  report.assault_only = root.at("assault_only").boolean();
  const Field seeds = root.at("seeds");
  for (std::size_t i = 0; i < seeds.size(); ++i) report.seeds.push_back(read_seed(seeds[i]));
  const Field episodes = root.at("episodes");
  for (std::size_t i = 0; i < episodes.size(); ++i) {
    const Field f = episodes[i];
    f.expect_object({"seed", "mirrored", "controllers", "outcome", "start_tick", "stats"});
    EvalEpisode episode;
    episode.seed = read_seed(f.at("seed"));
    episode.mirrored = f.at("mirrored").boolean();
    const Field controllers = f.at("controllers");
    for (std::size_t c = 0; c < controllers.size(); ++c) episode.controllers.push_back(controllers[c].string());
    episode.outcome = format_fields::outcome_from_json(f.at("outcome"));
    episode.start_tick = f.at("start_tick").integer();
    const Field stats = f.at("stats");
    for (std::size_t t = 0; t < stats.size(); ++t) episode.stats.teams.push_back(team_stats_from(stats[t]));
    const std::size_t teams = report.team_roles.size();
    if (episode.controllers.size() != teams || episode.outcome.teams.size() != teams ||
        episode.stats.teams.size() != teams) {
      f.fail("expected a controller, a result and stats for each of the " + std::to_string(teams) + " teams");
    }
    report.episodes.push_back(std::move(episode));
  }
  // Earlier rwsim-eval-1 reports counted unfinished fights as losses.
  const Json& stored = root.at("summary").json();
  if (stored != summary_json(summarize(report)) && stored != summary_json(summarize_episodes(report, true))) {
    root.at("summary").fail("disagrees with the episodes");
  }
  return report;
}

EvalReport eval_report_for(const Env& env) {
  EvalReport report;
  report.scenario = env.config().scenario.to_json();
  for (const Team& team : env.episode().teams) {
    report.team_roles.emplace_back(team_role_name(team.role));
    report.assault_only = report.assault_only || team.role != TeamRole::Skirmisher;
  }
  return report;
}

EvalEpisode eval_episode(const Env& env, std::uint64_t seed, bool mirrored, std::vector<std::string> controllers) {
  if (controllers.size() != env.episode().teams.size()) {
    throw std::invalid_argument("eval_episode: one controller per team");
  }
  EvalEpisode episode;
  episode.seed = seed;
  episode.mirrored = mirrored;
  episode.controllers = std::move(controllers);
  episode.outcome = env.last().outcome;
  episode.start_tick = env.episode().start_tick;
  episode.stats = env.stats();
  return episode;
}

}  // namespace rwsim::env
