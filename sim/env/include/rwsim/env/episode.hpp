#pragma once

// The fight an observation is built for, as plain data: the teams, who takes
// part and who controls each participant, the values the episode gives them,
// the objectives and each team's tier. The env fills it from the scenario
// (scenario's ScenarioInstance) and its config at reset and keeps the per
// decision fields (intent ticks, raid progress) current; the observation,
// candidate, target and mask builders only read it.

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "rwsim/core/types.hpp"
#include "rwsim/env/tier.hpp"
#include "rwsim/world/ids.hpp"

namespace rwsim::env {

// Who chooses a participant's actions: the game's own AI (no intent the brain
// can read), the policy, or a scripted bot (bots.hpp).
enum class ControllerKind : std::uint8_t { Vanilla, Policy, Bot };

// The team's part in the fight, which decides who owns the clock: attackers
// lose at a raid's timeout, defenders win it, skirmishers both lose it.
enum class TeamRole : std::uint8_t { Attacker, Defender, Skirmisher };

// The seat's rules: raiders and allies are not the player's pawns (the
// adjacent melee threat locks their guns, Verb_LaunchProjectile.Available);
// colonists are drafted player pawns under the player's leash and orders.
enum class Seat : std::uint8_t { Raider, Ally, Colonist };

// Where the control table lets a pawn go (the defend radius of its duty, the
// escort radius, a drafted colonist's leash): cells within radius of centre.
struct AllowedArea {
  Cell center = Cell::invalid();
  float radius = 0.0f;

  bool contains(Cell c) const { return c.in_hor_dist_of(center, radius); }
  friend bool operator==(const AllowedArea&, const AllowedArea&) = default;
};

struct Participant {
  ThingId pawn = kNoThing;
  ControllerKind controller = ControllerKind::Vanilla;
  // The bot's name when the controller is a bot.
  std::string bot;
  // The value of the pawn's life to its team (0 for an ordinary pawn).
  float vip_value = 0.0f;
  // Carries the episode's objective (a kidnapped colonist, stolen goods);
  // false in assault-only scenarios.
  bool is_carrying_objective = false;
  std::optional<AllowedArea> allowed_area;
  // The tick the pawn's current intent was set; -1 while it has none.
  int intent_tick = -1;
  // The last shot a hostile launcher fired at the pawn (its projectile's
  // intended target, Projectile.Launch): the tick and the launch origin's
  // cell; -1 and invalid before one.
  int incoming_fire_tick = -1;
  Cell incoming_fire_from = Cell::invalid();
  std::optional<TierSettings> tactical_tier;
};

struct Team {
  std::string name;
  TeamRole role = TeamRole::Skirmisher;
  Seat seat = Seat::Raider;
  // In spawn order.
  std::vector<Participant> participants;
  // The cells the team fights toward or for: a raid's target (the colony
  // centre), the defend points; empty when the nearest enemy is the
  // objective (a skirmish).
  std::vector<Cell> objectives;
  // The episode's reward dials, shown to the brain so the same weights play
  // every seat (ML-ALGORITHM-SPEC "Attacking vs. Defending").
  float value_of_lives = 0.0f;
  float base_protection_weight = 0.0f;
  float spite_weight = 0.0f;
  TierSettings tier;
  // A raid's progress from its lords, each in [0, 1]: elapsed ticks over the
  // give-up time, and colony damage over the damage that makes the raid
  // leave; zero for a team without such a lord.
  float give_up_progress = 0.0f;
  float colony_damage_progress = 0.0f;
};

// attacker, defender, skirmisher; raider, ally, colonist.
std::string_view team_role_name(TeamRole role);
std::string_view seat_name(Seat seat);
// "vanilla", "policy" or "bot:<name>", as a squad's control names it.
std::string controller_name(const Participant& participant);

struct EpisodeView {
  std::vector<Team> teams;
  int start_tick = 0;
  // The fight's timeout in ticks after start_tick; 0 for none.
  int timeout_ticks = 0;
  // The buildings the map tagged high_value (scenario's ArenaLayout
  // tagged_things): generators, batteries and other colony valuables.
  std::vector<ThingId> high_value_things;

  // The team index of a participant, -1 for a pawn that takes no part.
  int team_of(ThingId pawn) const;
  const Participant* participant(ThingId pawn) const;
};

}  // namespace rwsim::env
