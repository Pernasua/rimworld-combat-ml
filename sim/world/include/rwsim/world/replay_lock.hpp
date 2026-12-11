#pragma once

// Optional stochastic combat outcome lock installed only by `rw_live_replay --lock-stochastic`.
// Always null during training, evaluation, and normal simulation (zero runtime overhead).

#include <optional>

#include "rwsim/core/types.hpp"
#include "rwsim/world/damage_info.hpp"
#include "rwsim/world/thing.hpp"

namespace rwsim {

class World;
struct Building;
struct Pawn;
struct Projectile;
struct ThingDef;

struct TurretLockOutcome {
  LocalTarget target;
  int warmup_ticks = 0;
};

struct ProjectileLaunchLock {
  int live_projectile_id = -1;
  LocalTarget used_target;
  ProjectileHitFlags hit_flags = ProjectileHitFlags::None;
  std::optional<Vector3> origin;
  std::optional<Vector3> destination;
  std::optional<int> ticks_to_impact;
};

struct ProjectileImpactLock {
  int impact_tick = -1;
  Cell impact_cell = Cell::invalid();
  Thing* hit_thing = nullptr;
  bool blocked_by_shield = false;
};

struct DamageLockResult {
  bool applied = false;
  float total_damage_dealt = 0.0f;
};

struct ReplayLock {
  virtual ~ReplayLock() = default;

  virtual std::optional<TurretLockOutcome> on_turret_lock(int tick, const Building& turret) = 0;

  virtual Thing* on_auto_attack_target(int tick, const Thing& searcher) = 0;

  virtual std::optional<ProjectileLaunchLock> on_projectile_launch(
      int tick, const Thing& caster, const Thing* launcher, const ThingDef& projectile_def,
      const LocalTarget& intended_target, std::optional<float> aim_chance,
      std::optional<float> pass_cover_chance) = 0;

  virtual void bind_projectile_id(const Projectile& projectile, int live_projectile_id) = 0;

  virtual std::optional<ProjectileImpactLock> lookup_projectile_impact(const Projectile& projectile) = 0;

  virtual void on_projectile_impact_consumed(const Projectile& projectile, int tick, Cell actual_cell) = 0;

  virtual std::optional<bool> on_melee_attempt(int tick, const Pawn& caster, const Thing& target) = 0;

  virtual DamageLockResult on_take_damage(World& world, Thing& victim, const DamageInfo& dinfo) = 0;

  virtual std::optional<int> on_natural_heal(int tick, const Pawn& pawn) = 0;
};

}  // namespace rwsim
