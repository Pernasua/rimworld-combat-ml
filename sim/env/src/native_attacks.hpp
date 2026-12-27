#pragma once

#include "env_internal.hpp"

namespace rwsim::env::detail {

enum class NativeAttack { None, Shot, Launch, Consume, Spray, Teleport, Roar, Pulse };

// These attacks are fired by the pawn's own AI, independently of policy orders.
struct NativeAbility {
  NativeAttack kind = NativeAttack::None;
  const ThingDef* projectile = nullptr;
};

NativeAbility native_attack(const Pawn& enemy, const AbilityDef& ability);

struct NativeAttacks {
  bool innate_shot = false;
  int innate_cooldown = 0;
  float innate_range = 0.0f;
  float innate_damage = 0.0f;
  float innate_armor_penetration = 0.0f;
  float innate_radius = 0.0f;
  bool innate_overhead = false;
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
  int carrier_reserve = 0;
  int carrier_ready = 0;
  int resurrect_charges = 0;
  int resurrect_cooldown = 0;
  float resurrect_range = 0.0f;
  float resurrect_radius = 0.0f;
  bool resurrecting = false;
  int death_refusal_uses = 0;
};

NativeAttacks native_attacks(World& world, const Pawn& enemy, const Pawn& observer);

}  // namespace rwsim::env::detail
