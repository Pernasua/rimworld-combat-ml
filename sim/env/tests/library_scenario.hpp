#pragma once

// A library scenario of data/scenarios built through scenario's
// make_simulation, and the env's view of it, for the env tests that run whole
// fights (the golden digests and the speed prints).

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "../../world/tests/world_fixture.hpp"
#include "rwsim/env/episode.hpp"
#include "rwsim/scenario/scenario.hpp"

namespace rwsim::env_test {

// The scenario of data/scenarios/<name>.json on a fresh Simulation with the
// seed.
inline scenario::BuiltScenario build_library_scenario(std::string_view name, std::uint64_t seed) {
  const std::shared_ptr<const DataPack> pack = world_test::vanilla_pack();
  const scenario::ScenarioSpec spec =
      scenario::load_scenario_file(test::source_path("data/scenarios/" + std::string(name) + ".json"), *pack);
  return scenario::make_simulation(pack, spec, seed, test::source_path("data"));
}

// Every pawn of the scenario, in team, squad and pawn order.
inline std::vector<Pawn*> participants_of(const scenario::BuiltScenario& built) {
  std::vector<Pawn*> participants;
  for (const ThingId id : built.instance.pawns()) participants.push_back(as_pawn(*built.sim->world().find(id)));
  return participants;
}

// The env's view of a built scenario: a team per TeamInstance with the
// instance's role, seat and objectives, each pawn a participant under the
// game's AI with its VIP value.
inline env::EpisodeView episode_of(const scenario::ScenarioInstance& instance) {
  env::EpisodeView episode;
  episode.start_tick = instance.start_tick;
  episode.timeout_ticks = instance.timeout_ticks;
  episode.high_value_things = instance.high_value_things();
  for (const scenario::TeamInstance& team : instance.teams) {
    env::Team& view = episode.teams.emplace_back();
    view.name = team.faction_def;
    switch (team.role) {
      case scenario::TeamRole::Attacker: view.role = env::TeamRole::Attacker; break;
      case scenario::TeamRole::Defender: view.role = env::TeamRole::Defender; break;
      case scenario::TeamRole::Skirmisher: view.role = env::TeamRole::Skirmisher; break;
    }
    switch (team.seat) {
      case scenario::TeamSeat::Raider: view.seat = env::Seat::Raider; break;
      case scenario::TeamSeat::Ally: view.seat = env::Seat::Ally; break;
      case scenario::TeamSeat::Colonist: view.seat = env::Seat::Colonist; break;
    }
    view.objectives = team.objectives;
    for (const scenario::SquadInstance& squad : team.squads) {
      for (const scenario::PawnInstance& pawn : squad.pawns) {
        env::Participant participant;
        participant.pawn = pawn.pawn;
        participant.vip_value = pawn.vip_value;
        view.participants.push_back(participant);
      }
    }
  }
  return episode;
}

}  // namespace rwsim::env_test
