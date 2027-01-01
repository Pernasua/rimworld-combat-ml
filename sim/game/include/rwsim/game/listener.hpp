#pragma once

// GameListener: the WorldListener the Simulation installs. Each hook runs the
// statements of its C# call site that belong to other areas (combat, ai,
// health and world), in the order the hook's comment in world/listener.hpp
// gives, then hands the event to the tap when one is set. A hook whose C#
// effects no area models runs the forward alone, and its comment names the
// unmodelled effect. The seven queries (pawn_can_crawl, known_danger_at,
// lord_can_open_any_door, lord_toil_uses_avoid_grid,
// wild_man_ever_reached_outside, cell_is_forbidden,
// can_react_to_suppression) are answered by the areas and not forwarded:
// they report state, not events.

#include "rwsim/world/listener.hpp"

namespace rwsim {

struct AiContext;
struct ClamorDef;

namespace game {

class GameListener final : public WorldListener {
 public:
  GameListener(World& world, AiContext& ai);

  // The observer that sees every event after the game's own steps (the env's
  // replay and reward taps); null for none.
  void set_tap(WorldListener* tap) { tap_ = tap; }
  WorldListener* tap() const { return tap_; }

  void lord_pawn_damaged(World& world, Pawn& pawn, const DamageInfo& dinfo) override;
  bool apparel_pre_absorb_damage(World& world, Pawn& pawn, DamageInfo& dinfo) override;
  void stun_damage_applied(World& world, Pawn& pawn, const DamageInfo& dinfo) override;
  void jobs_damage_taken(World& world, Pawn& pawn, const DamageInfo& dinfo) override;
  void damage_applied(World& world, Thing& victim, const DamageInfo& dinfo, float total_damage_dealt) override;
  void mind_damage_taken(World& world, Pawn& pawn, const DamageInfo& dinfo) override;
  void pawn_downed(World& world, Pawn& pawn, const DamageInfo* dinfo) override;
  void pawn_undowned(World& world, Pawn& pawn) override;
  void lord_pawn_undowned(World& world, Pawn& pawn) override;
  void harm_clamor(World& world, Pawn& pawn) override;
  void crawl_lost(World& world, Pawn& pawn) override;
  void manipulation_lost(World& world, Pawn& pawn) override;
  void crawling_pawn_interval(World& world, Pawn& pawn) override;
  void lost_body_part(World& world, Pawn& pawn) override;
  void situational_thoughts_dirty(World& world, Pawn& pawn) override;
  void vomit(World& world, Pawn& pawn) override;
  void hediff_mental_state(World& world, Pawn& pawn, const MentalStateDef& state) override;
  void hediff_mental_break(World& world, Pawn& pawn, const HediffStage& stage) override;
  void pawn_killed_pawn(World& world, Pawn& killer, Pawn& victim, const DamageInfo& dinfo) override;
  void dissolve_gear(World& world, Pawn& pawn) override;
  void prometheum_burn(World& world, Pawn& pawn, float severity) override;
  void pawn_pre_death(World& world, Pawn& pawn, const DamageInfo* dinfo) override;
  void pawn_post_death(World& world, Pawn& pawn, const DamageInfo* dinfo, bool was_spawned) override;
  void pawn_died(World& world, Pawn& pawn, const DamageInfo* dinfo) override;
  void pawn_resurrected(World& world, Pawn& pawn) override;
  void thing_despawned(World& world, Thing& thing) override;
  void pawn_teleported(World& world, Pawn& pawn) override;
  void invisibility_changed(World& world, Pawn& pawn) override;
  void disoriented(World& world, Pawn& pawn, float wander_radius, int wander_duration_ticks) override;
  bool pawn_can_crawl(const World& world, const Pawn& pawn) const override;
  bool known_danger_at(const World& world, Cell cell, const Pawn& pawn) const override;
  void pather_blocked_by_hostile_pawn(World& world, Pawn& pawn, Pawn& blocker) override;
  void pather_blocked_by_building(World& world, Pawn& pawn, Thing& building) override;
  void pawn_made_movement_clamor(World& world, Pawn& pawn) override;
  void pather_arrived(World& world, Pawn& pawn) override;
  void pather_failed(World& world, Pawn& pawn) override;
  void stance_changed(World& world, Pawn& pawn) override;
  void clamor_heard(World& world, Pawn& hearer, Thing& source, const ClamorDef& type) override;
  void pawn_spawned(World& world, Pawn& pawn) override;
  void pawn_despawning(World& world, Pawn& pawn) override;
  void pawn_despawned(World& world, Pawn& pawn) override;
  void thing_spawned(World& world, Thing& thing) override;
  bool lord_can_open_any_door(const World& world, const Pawn& pawn) const override;
  bool lord_toil_uses_avoid_grid(const World& world, const Pawn& pawn) const override;
  bool wild_man_ever_reached_outside(const World& world, const Pawn& pawn) const override;
  bool cell_is_forbidden(const World& world, Cell cell, const Pawn& pawn) const override;
  void pawn_used_verb(World& world, Pawn& pawn, const VerbRef& verb, const LocalTarget& target) override;
  void engaged_target(World& world, Pawn& pawn) override;
  void attacked_target(World& world, Pawn& pawn, const LocalTarget& target) override;
  void melee_threat(World& world, Pawn& target, Pawn& attacker) override;
  void melee_sidearm_drawn(World& world, Pawn& target, Pawn& attacker) override;
  void melee_blow(World& world, Pawn& attacker, Thing& target, MeleeBlowResult result) override;
  void beam_shot(World& world, Thing& caster, const LocalTarget& target, Cell source, Cell hit) override;
  void impact_clamor(World& world, Thing& projectile) override;
  void lord_building_damaged(World& world, Building& building, const DamageInfo& dinfo) override;
  void thing_comps_post_despawn(World& world, Thing& thing, DestroyMode mode) override;
  void thing_comps_post_destroy(World& world, Thing& thing, DestroyMode mode) override;
  void dangerous_exploder_about_to_explode(World& world, Pawn& pawn, Thing& exploder) override;
  void explosion_notified(World& world, Pawn& pawn, const Explosion& explosion) override;
  void explosion_cell_affected(World& world, Explosion& explosion, Cell cell) override;
  void jobs_stop_all(World& world, Pawn& pawn) override;
  void equipment_removed(World& world, Pawn& pawn, Thing& equipment, bool by_spawn) override;
  void equipment_verb_lost(World& world, Pawn& pawn) override;
  void primary_equipped(World& world, Pawn& pawn) override;
  void gain_ability(World& world, Pawn& pawn, const AbilityDef& def) override;
  void ability_activated(World& world, Pawn& caster, const AbilityDef& def, const LocalTarget& target,
                         const LocalTarget& destination) override;
  void ability_hostile_activated(World& world, Pawn& caster) override;
  void ability_clamor(World& world, Pawn& caster, Cell cell, float radius, const ClamorDef& type) override;
  void ability_give_mental_state(World& world, Pawn& target, const MentalStateDef& state, const AbilityDef& ability,
                                 const StatDef* duration_multiplier, Pawn& caster, bool forced) override;
  void ability_force_job(World& world, Pawn& target, const JobDef& job, Cell destination, int expiry_interval) override;
  void melee_knockdown(World& world, Pawn& pawn, int expiry_interval) override;
  bool suppression_reaction(World& world, Pawn& pawn) override;
  void suppression_mental_break(World& world, Pawn& pawn, const MentalStateDef& state) override;
  bool can_react_to_suppression(const World& world, const Pawn& pawn) const override;
  void ce_clear_current_job(Pawn& pawn) override;
  void devourer_swallowed(World& world, Pawn& devourer, Pawn& victim) override;
  void devourer_dropped(World& world, Pawn& victim, bool was_drafted) override;
  void pawn_flyer_take_off(World& world, Pawn& pawn) override;
  void pawn_flyer_landed(World& world, Pawn& pawn, bool was_drafted, bool could_fire_at_will) override;
  void ce_start_reload_job(World& world, Pawn& pawn, Thing& weapon) override;
  void ce_start_equip_from_inventory_job(World& world, Pawn& pawn, Thing& weapon) override;
  void ce_suspend_current_job(World& world, Pawn& pawn) override;
  void ce_pawn_holdings_changed(World& world, Pawn& pawn) override;
  void thing_post_spawn_setup(World& world, Thing& thing) override;
  void mech_power_cell_kill(World& world, Pawn& pawn) override;
  void ce_thing_spawn_setup(World& world, Thing& thing) override;
  bool ce_try_start_cast_checks(World& world, Pawn& pawn, const VerbRef& verb, const LocalTarget& cast_target,
                                const LocalTarget& destination) override;
  void ce_bullet_impact_nearby(World& world, Pawn& pawn) override;
  void ce_start_set_up_bipod_job(World& world, Pawn& pawn, Thing& weapon) override;
  void ce_start_opportunistic_attack_job(World& world, Pawn& helper, Thing& weapon,
                                         const LocalTarget& target) override;
  bool externally_driven(World& world, Pawn& pawn) override;
  void ce_pickup_ammo_jobs(World& world, Pawn& holder, Thing* fetch, int count, Thing& weapon) override;
  void ce_apparel_removed(World& world, Pawn& pawn, Thing& apparel) override;
  void ce_notify_should_equip_gas_mask(World& world, Pawn& pawn, bool long_offset) override;
  void ce_hold_fire(World& world, Pawn& pawn) override;

 private:
  AiContext& ai_;
  // ClamorDefOf.Movement, Harm and Impact.
  const ClamorDef& movement_;
  const ClamorDef& harm_;
  const ClamorDef& impact_;
  WorldListener* tap_ = nullptr;
};

}  // namespace game
}  // namespace rwsim
