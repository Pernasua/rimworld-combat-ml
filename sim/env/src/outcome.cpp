#include "rwsim/env/outcome.hpp"

#include "rwsim/ai/ai_context.hpp"
#include "rwsim/ai/lord.hpp"
#include "rwsim/combat/pawn_flyer.hpp"
#include "rwsim/combat/resurrection.hpp"
#include "rwsim/data/job_defs.hpp"
#include "rwsim/world/faction.hpp"
#include "rwsim/world/hostility.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim::env {

namespace {

const Lord* any_lord(const AiContext& ctx, LordId id) {
  for (const auto& lord : ctx.lords) {
    if (lord->load_id == id) return lord.get();
  }
  for (const auto& lord : ctx.removed_lords) {
    if (lord->load_id == id) return lord.get();
  }
  return nullptr;
}

bool team_fighting(const World& world, const AiContext& ctx, const Team& team) {
  for (const Participant& participant : team.participants) {
    const Thing* thing = world.find(participant.pawn);
    const Pawn* pawn = thing != nullptr ? as_pawn(*thing) : nullptr;
    if (pawn != nullptr && participant_fighting(world, ctx, *pawn)) return true;
  }
  return false;
}

}  // namespace

std::string_view episode_state_name(EpisodeState state) {
  switch (state) {
    case EpisodeState::Running: return "running";
    case EpisodeState::Terminated: return "terminated";
    case EpisodeState::Truncated: return "truncated";
  }
  return "unknown";
}

std::string_view team_result_name(TeamResult result) {
  switch (result) {
    case TeamResult::Undecided: return "undecided";
    case TeamResult::Win: return "win";
    case TeamResult::Loss: return "loss";
  }
  return "unknown";
}

std::string_view end_reason_name(EndReason reason) {
  switch (reason) {
    case EndReason::None: return "none";
    case EndReason::Elimination: return "elimination";
    case EndReason::ColonyDamage: return "colony_damage";
    case EndReason::Timeout: return "timeout";
    case EndReason::Truncated: return "truncated";
  }
  return "unknown";
}

bool participant_active(const Pawn& pawn) {
  if (pawn.dead()) return false;
  if (pawn.downed()) return pawn.spawned && crawling_attacker(pawn.map->world(), pawn);
  if (pawn.spawned || combat::flyer_of(pawn) != nullptr) return true;
  // A swallowed pawn can still return to combat when the devourer is interrupted.
  const Pawn* holder = pawn.holder != nullptr ? as_pawn(*pawn.holder) : nullptr;
  return holder != nullptr && holder->spawned && !holder->destroyed && holder->combat.digestion &&
         holder->combat.digestion->victim == &pawn;
}

bool leaving_toil(std::string_view toil_class) {
  return toil_class == "LordToil_ExitMap" || toil_class == "LordToil_ExitMapFighting" ||
         toil_class == "LordToil_PanicFlee";
}

bool participant_leaving(const World& world, const AiContext& ctx, const Pawn& pawn) {
  if (const MentalStateDef* state = pawn.mental_state_def(); state != nullptr) {
    if (state->state_class == "MentalState_PanicFlee") return true;
    if (state->state_class == "MentalState_Manhunter") return false;
  }
  if (const Lord* lord = lord_of(ctx, pawn)) {
    const LordToil* toil = lord->cur_lord_toil();
    return toil != nullptr && leaving_toil(toil->class_name());
  }
  const Faction* player = world.player_faction();
  return player == nullptr || pawn.faction != player->id;
}

bool participant_fighting(const World& world, const AiContext& ctx, const Pawn& pawn) {
  // The last cultist can return. A corpse gets no orders while it waits.
  return combat::revival_pending(pawn) || (participant_active(pawn) && !participant_leaving(world, ctx, pawn));
}

Outcome judge_outcome(const World& world, const AiContext& ctx, const EpisodeView& episode,
                      const std::vector<std::vector<LordId>>& team_lords, bool inactive_timeout) {
  Outcome outcome;
  const std::size_t count = episode.teams.size();
  outcome.teams.assign(count, TeamResult::Undecided);
  std::vector<bool> fighting(count, false);
  bool raid = false;
  for (std::size_t t = 0; t < count; ++t) {
    fighting[t] = team_fighting(world, ctx, episode.teams[t]);
    raid = raid || episode.teams[t].role == TeamRole::Defender;
  }
  const bool timeout =
      inactive_timeout || (episode.timeout_ticks > 0 && world.tick() - episode.start_tick >= episode.timeout_ticks);
  const auto finish = [&](EndReason reason, auto result_of) {
    outcome.state = EpisodeState::Terminated;
    outcome.reason = reason;
    outcome.end_tick = world.tick();
    for (std::size_t t = 0; t < count; ++t) outcome.teams[t] = result_of(t);
    return outcome;
  };
  const auto all_lose = [](std::size_t) { return TeamResult::Loss; };

  if (raid) {
    bool defenders_fight = false;
    bool attackers_fight = false;
    bool colony_damage_goal = false;
    for (std::size_t t = 0; t < count; ++t) {
      const Team& team = episode.teams[t];
      if (team.role == TeamRole::Defender) defenders_fight = defenders_fight || fighting[t];
      if (team.role != TeamRole::Attacker) continue;
      attackers_fight = attackers_fight || fighting[t];
      if (t >= team_lords.size()) continue;
      for (const LordId id : team_lords[t]) {
        const Lord* lord = any_lord(ctx, id);
        if (lord != nullptr && lord->last_transition.trigger == "Trigger_FractionColonyDamageTaken" &&
            leaving_toil(lord->last_transition.target_toil)) {
          colony_damage_goal = true;
        }
      }
    }
    // Raiders leaving with the colony damage done are not beaten.
    const bool attackers_win = !defenders_fight || colony_damage_goal;
    const bool defenders_win = !attackers_fight && !colony_damage_goal;
    const EndReason reason =
        colony_damage_goal && defenders_fight ? EndReason::ColonyDamage : EndReason::Elimination;
    if (attackers_win && defenders_win) return finish(reason, all_lose);
    const auto side_wins = [&](TeamRole winner) {
      return [&, winner](std::size_t t) {
        return episode.teams[t].role == winner ? TeamResult::Win : TeamResult::Loss;
      };
    };
    if (attackers_win) return finish(reason, side_wins(TeamRole::Attacker));
    if (defenders_win) return finish(EndReason::Elimination, side_wins(TeamRole::Defender));
    if (timeout) return finish(EndReason::Timeout, side_wins(TeamRole::Defender));
    return outcome;
  }

  std::size_t standing = 0;
  for (std::size_t t = 0; t < count; ++t) standing += fighting[t] ? 1 : 0;
  if (standing == 0) return finish(EndReason::Elimination, all_lose);
  if (standing == 1 && count > 1) {
    return finish(EndReason::Elimination,
                  [&](std::size_t t) { return fighting[t] ? TeamResult::Win : TeamResult::Loss; });
  }
  if (timeout) return finish(EndReason::Timeout, all_lose);
  return outcome;
}

}  // namespace rwsim::env
