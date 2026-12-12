#pragma once

// Raw reward events (DESIGN.md "Reward"; SIM-BUILD-PLAYBOOK Override 4;
// ML-ALGORITHM-SPEC section 5): tick-stamped records the trainer weights,
// blends (team spirit), caps (the attackers' spite) and discounts by game
// time. C++ holds no reward weight: every value below is a count, a fraction
// or a tag the trainer reads.
//
// Components, each with its value and who receives it:
//   Outcome                    +1 win, -1 loss, at the end tick, to every
//                              participant of the team, standing, downed,
//                              dead or gone. A truncated rollout has none.
//   TeammateDowned, -Died      1, to every participant of the fallen pawn's
//                              team (the pawn included), when a pawn whose
//                              VIP value is 0 goes down or dies.
//   VipDowned, VipDied         the pawn's VIP value, instead of the two
//                              above, when a VIP goes down or dies.
//   DamageDealt                the damage's share of the victim's health
//                              scale, to the instigator when the victim is
//                              a hostile participant;
//   DamageTaken                the same share, to the victim. The share is
//                              DamageResult.totalDamageDealt over 75 *
//                              HealthScale, the scale
//                              Hediff_Injury.SummaryHealthPercentImpact
//                              measures a pawn's health on. Damage to a pawn
//                              already downed when it was hit
//                              (PreApplyDamage) counts for neither.
//   EnemyDowned, EnemyKilled   1, to the instigator of the damage that
//                              downed or killed a hostile participant (the
//                              last hostile participant that damaged it when
//                              no damage did), tagged with the victim's
//                              combat value (PawnKindDef.combatPower), its
//                              permanent harm (the body coverage it has lost:
//                              coverageAbsWithChildren of its missing parts'
//                              common ancestors) and its bleed rate
//                              (HediffSet.BleedRateTotal per day).
//   ColonyStructureDamaged     the damage's share of the building's
//                              MaxHitPoints, to the instigator, when an
//                              attacking participant damages a building of
//                              a defending team's faction;
//   ColonyStructureDestroyed   1, when that damage destroys it. Both carry
//                              the structure tags and its market value
//                              (MarketValueIgnoreHp of its def and stuff).
//   FireIgnitedOnColony        1, to the instigator of a fire (an attacking
//                              participant: an incendiary shot, a molotov or
//                              a fire spreading from one) the first time a
//                              fire stands on a cell of a colony building,
//                              tagged as the building.
//   CommitmentSwitch           1, to a pawn whose intent changed within the
//                              episode's commitment_ticks of its last change.
// Only the fight produces events, apart from CommitmentSwitch, so an extra
// decision point adds no reward.

#include <cstdint>
#include <string_view>
#include <vector>

#include "rwsim/env/episode.hpp"
#include "rwsim/env/outcome.hpp"
#include "rwsim/world/ids.hpp"

namespace rwsim {
class World;
struct Thing;
struct Pawn;
struct Fire;
struct DamageInfo;
}  // namespace rwsim

namespace rwsim::env {

enum class RewardComponent : std::uint8_t {
  Outcome,
  TeammateDowned,
  TeammateDied,
  VipDowned,
  VipDied,
  DamageDealt,
  DamageTaken,
  EnemyDowned,
  EnemyKilled,
  ColonyStructureDamaged,
  ColonyStructureDestroyed,
  FireIgnitedOnColony,
  CommitmentSwitch,
};
inline constexpr int kRewardComponents = 13;
std::string_view reward_component_name(RewardComponent component);

// The tags of a reward event's subject.
namespace reward_tag {
inline constexpr std::uint32_t kVip = 1u << 0;
inline constexpr std::uint32_t kTurret = 1u << 1;
inline constexpr std::uint32_t kDoor = 1u << 2;
// An impassable edifice that is not a turret.
inline constexpr std::uint32_t kWall = 1u << 3;
// A passable building that is not a door, with fillPercent of at least
// kCoverFillPercent.
inline constexpr std::uint32_t kCover = 1u << 4;
// CompPowerTrader or CompPowerBattery.
inline constexpr std::uint32_t kPower = 1u << 5;
// CompExplosive.
inline constexpr std::uint32_t kExplosive = 1u << 6;
// Thing.FlammableNow when the event happened.
inline constexpr std::uint32_t kFlammable = 1u << 7;
// The map tagged it high_value.
inline constexpr std::uint32_t kHighValue = 1u << 8;
// A powered air barrier or an oxygen pump on an orbital map.
inline constexpr std::uint32_t kLifeSupport = 1u << 9;
}  // namespace reward_tag

struct RewardEvent {
  int tick = 0;
  ThingId pawn = kNoThing;
  RewardComponent component = RewardComponent::Outcome;
  float value = 0.0f;
  // What the event is about: the fallen, damaged or downed pawn, the damaged,
  // destroyed or burning structure; kNoThing for Outcome and
  // CommitmentSwitch.
  ThingId subject = kNoThing;
  std::uint32_t tags = 0;
  // A pawn subject's PawnKindDef.combatPower; a structure's market value.
  float subject_value = 0.0f;
  // A pawn subject's lost body coverage and bleed rate at the event.
  float permanent_harm = 0.0f;
  float bleed_rate = 0.0f;
  friend bool operator==(const RewardEvent&, const RewardEvent&) = default;
};

// Builds the events from the game's tap and the env's own steps; it only
// appends to events().
class RewardTracker {
 public:
  // Binds the tracker to the episode: its participants and teams, each
  // team's faction (in team order) and the defending teams' factions, whose
  // buildings are the colony.
  void reset(const World& world, const EpisodeView& episode, const std::vector<FactionId>& team_factions,
             int commitment_ticks);

  // Pawn_HealthTracker.PreApplyDamage (the tap's lord_pawn_damaged):
  // Capture hostility and downed state before a lethal hit removes the victim.
  void pre_damage(const World& world, const Pawn& victim, const DamageInfo& dinfo);
  // Thing.TakeDamage after the worker (the tap's damage_applied).
  void damage_applied(World& world, const Thing& victim, const DamageInfo& dinfo, float total_damage_dealt);
  void pawn_downed(World& world, const Pawn& pawn, const DamageInfo* dinfo);
  void pawn_died(World& world, const Pawn& pawn, const DamageInfo* dinfo);
  // A fire spawned (the tap's thing_spawned).
  void fire_spawned(World& world, const Fire& fire);
  // An intent change at the tick, after the last at last_change_tick (-1
  // for none).
  void intent_changed(int tick, ThingId pawn, int last_change_tick);
  // The outcome at its end tick.
  void outcome(const Outcome& outcome);

  std::vector<RewardEvent>& events() { return events_; }
  const std::vector<RewardEvent>& events() const { return events_; }

 private:
  struct Member {
    int team = -1;
    float vip_value = 0.0f;
    bool pre_damage_downed = false;
    ThingId hit_attacker = kNoThing;
    ThingId last_hostile_attacker = kNoThing;
  };
  Member* member(ThingId id);
  bool colony_faction(FactionId faction) const;
  bool attacker_team(int team) const;
  void emit(int tick, ThingId pawn, RewardComponent component, float value, ThingId subject = kNoThing,
            std::uint32_t tags = 0, float subject_value = 0.0f, float permanent_harm = 0.0f, float bleed_rate = 0.0f);
  void team_loss(int tick, const Pawn& pawn, bool died);
  ThingId credited_attacker(const World& world, const Pawn& victim, const DamageInfo* dinfo);
  std::uint32_t structure_tags(const World& world, const Thing& thing) const;
  float structure_value(const World& world, const Thing& thing) const;

  const EpisodeView* episode_ = nullptr;
  std::vector<int> index_;
  std::vector<Member> members_;
  std::vector<ThingId> member_ids_;
  std::vector<FactionId> colony_factions_;
  std::vector<TeamRole> roles_;
  std::vector<ThingId> ignited_;
  int commitment_ticks_ = 0;
  std::vector<RewardEvent> events_;
};

}  // namespace rwsim::env
