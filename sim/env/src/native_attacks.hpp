#pragma once

#include "env_internal.hpp"

namespace rwsim::env::detail {

enum class NativeAttack { None, Shot, Consume, Spray, Teleport, Roar, Pulse };

// These attacks are fired by the pawn's own AI, independently of policy orders.
NativeAttack native_attack(const Pawn& enemy, const AbilityDef& ability);

struct NativeAttacks {
  bool innate_shot = false;
  int innate_cooldown = 0;
  float consume_range = 0.0f;
  int consume_cooldown = 0;
  bool consume_body_eligible = false;
  bool digesting = false;
  bool digesting_ally = false;
  bool shambler = false;
  bool ghoul = false;
  bool can_attack_crawling = false;
  bool crawling = false;
  bool airborne = false;
  bool hypnotizing = false;
  bool hypnotizing_ally = false;
  float spray_range = 0.0f;
  int spray_cooldown = 0;
  float entity_skip_range = 0.0f;
  float roar_range = 0.0f;
  float pulse_range = 0.0f;
};

NativeAttacks native_attacks(World& world, const Pawn& enemy, const Pawn& observer);

}  // namespace rwsim::env::detail
