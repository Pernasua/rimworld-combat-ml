#pragma once

// JSON pieces the env's formats share (replay, observation log, evaluation
// report): enum names read back strictly, reward events and outcomes.

#include <string>
#include <string_view>

#include "rwsim/core/json.hpp"
#include "rwsim/core/json_fields.hpp"
#include "rwsim/env/outcome.hpp"
#include "rwsim/env/reward.hpp"

namespace rwsim::env::format_fields {

using json_fields::Field;

// The enum value of the field's name among the first count values of E.
template <class E>
E named(const Field& field, int count, std::string_view (*name)(E), std::string_view what) {
  const std::string text = field.string();
  std::string expected;
  for (int i = 0; i < count; ++i) {
    const std::string_view candidate = name(static_cast<E>(i));
    if (candidate == text) return static_cast<E>(i);
    expected += (expected.empty() ? "" : ", ") + std::string(candidate);
  }
  field.fail("unknown " + std::string(what) + " \"" + text + "\"; expected one of " + expected);
}

inline constexpr int kEpisodeStates = 3;
inline constexpr int kTeamResults = 3;
inline constexpr int kEndReasons = 5;

inline Json reward_event_to_json(const RewardEvent& e) {
  Json out = Json::object();
  out.set("tick", e.tick);
  out.set("pawn", e.pawn);
  out.set("component", reward_component_name(e.component));
  out.set("value", e.value);
  out.set("subject", e.subject);
  out.set("tags", e.tags);
  out.set("subject_value", e.subject_value);
  out.set("permanent_harm", e.permanent_harm);
  out.set("bleed_rate", e.bleed_rate);
  return out;
}

inline RewardEvent reward_event_from_json(const Field& field) {
  field.expect_object(
      {"tick", "pawn", "component", "value", "subject", "tags", "subject_value", "permanent_harm", "bleed_rate"});
  RewardEvent e;
  e.tick = field.at("tick").integer();
  e.pawn = field.at("pawn").integer();
  e.component = named(field.at("component"), kRewardComponents, &reward_component_name, "reward component");
  e.value = field.at("value").number();
  e.subject = field.at("subject").integer();
  const std::int64_t tags = field.at("tags").int64();
  if (tags < 0 || tags > 0xffffffffll) field.at("tags").fail("expected a 32 bit mask");
  e.tags = static_cast<std::uint32_t>(tags);
  e.subject_value = field.at("subject_value").number();
  e.permanent_harm = field.at("permanent_harm").number();
  e.bleed_rate = field.at("bleed_rate").number();
  return e;
}

inline Json outcome_to_json(const Outcome& outcome) {
  Json out = Json::object();
  out.set("state", episode_state_name(outcome.state));
  out.set("reason", end_reason_name(outcome.reason));
  out.set("end_tick", outcome.end_tick);
  Json teams = Json::array();
  for (const TeamResult result : outcome.teams) teams.push_back(team_result_name(result));
  out.set("teams", std::move(teams));
  return out;
}

inline Outcome outcome_from_json(const Field& field) {
  field.expect_object({"state", "reason", "end_tick", "teams"});
  Outcome outcome;
  outcome.state = named(field.at("state"), kEpisodeStates, &episode_state_name, "episode state");
  outcome.reason = named(field.at("reason"), kEndReasons, &end_reason_name, "end reason");
  outcome.end_tick = field.at("end_tick").integer();
  const Field teams = field.at("teams");
  for (std::size_t i = 0; i < teams.size(); ++i) {
    outcome.teams.push_back(named(teams[i], kTeamResults, &team_result_name, "team result"));
  }
  return outcome;
}

}  // namespace rwsim::env::format_fields
