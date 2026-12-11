#pragma once

#include <map>
#include <optional>
#include <vector>

#include "live_replay_internal.hpp"
#include "rwsim/core/json.hpp"
#include "rwsim/world/replay_lock.hpp"

namespace rwsim::tools::live_replay {

// Verifies deterministic combat formulas (ShotReport aim & cover chances) and
// locks recorded stochastic combat outcomes (turret locks, projectile launches
// and impacts, melee hits/misses, and post-armor pawn/building damage) so
// `rw_live_replay --lock-stochastic` stays synchronized from tick 0 to end.
class LiveReplayLock final : public ReplayLock {
 public:
  LiveReplayLock(ReplayState& state, const Json& archive);

  std::optional<TurretLockOutcome> on_turret_lock(int tick, const Building& turret) override;

  Thing* on_auto_attack_target(int tick, const Thing& searcher) override;

  std::optional<ProjectileLaunchLock> on_projectile_launch(
      int tick, const Thing& caster, const Thing* launcher, const ThingDef& projectile_def,
      const LocalTarget& intended_target, std::optional<float> aim_chance,
      std::optional<float> pass_cover_chance) override;

  void bind_projectile_id(const Projectile& projectile, int live_projectile_id) override;

  std::optional<ProjectileImpactLock> lookup_projectile_impact(const Projectile& projectile) override;

  void on_projectile_impact_consumed(const Projectile& projectile, int tick, Cell actual_cell) override;

  std::optional<bool> on_melee_attempt(int tick, const Pawn& caster, const Thing& target) override;

  DamageLockResult on_take_damage(World& world, Thing& victim, const DamageInfo& dinfo) override;

  std::optional<int> on_natural_heal(int tick, const Pawn& pawn) override;

  void apply_unconsumed_building_damage(World& world, int tick);

  Json take_shot_checks();

 private:
  struct Entry {
    const Json* record = nullptr;
    bool consumed = false;
  };

  int live_id_of(const Thing* thing) const;

  ReplayState& state_;
  std::map<int, std::vector<Entry>> turret_locks_by_tick_;
  std::map<int, std::vector<Entry>> verb_casts_by_tick_;
  std::map<int, std::vector<Entry>> projectiles_by_tick_;
  std::map<int, Entry> impacts_by_live_id_;
  std::map<int, std::vector<Entry>> pawn_damage_by_tick_;
  std::map<int, std::vector<Entry>> building_damage_by_tick_;
  std::map<int, std::vector<Entry>> heals_by_tick_;
  std::map<ThingId, int> sim_to_live_projectile_;
  Json shot_checks_ = Json::array();
};

}  // namespace rwsim::tools::live_replay
