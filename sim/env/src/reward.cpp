#include "rwsim/env/reward.hpp"

#include <algorithm>

#include "rwsim/combat/fire.hpp"
#include "rwsim/data/body_defs.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/pawn_kind_defs.hpp"
#include "rwsim/data/stat_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/env/targets.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/world/damage_info.hpp"
#include "rwsim/world/faction.hpp"
#include "rwsim/world/gen_grid.hpp"
#include "rwsim/world/hostility.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/power_net.hpp"
#include "rwsim/world/power_trader.hpp"
#include "rwsim/world/stat_source.hpp"
#include "rwsim/world/thing_class.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim::env {

namespace {

// The body coverage a pawn has lost: coverageAbsWithChildren of the parts its
// missing part hediffs' common ancestors stand for.
float lost_coverage(const Pawn& pawn) {
  float lost = 0.0f;
  for (const HediffRecord* missing : health::missing_parts_common_ancestors(pawn)) {
    if (const BodyPartRecord* part = health::part_of(pawn, *missing)) lost += part->coverage_abs_with_children;
  }
  return mathf::min(lost, 1.0f);
}

}  // namespace

std::string_view reward_component_name(RewardComponent component) {
  switch (component) {
    case RewardComponent::Outcome: return "outcome";
    case RewardComponent::TeammateDowned: return "teammate_downed";
    case RewardComponent::TeammateDied: return "teammate_died";
    case RewardComponent::VipDowned: return "vip_downed";
    case RewardComponent::VipDied: return "vip_died";
    case RewardComponent::DamageDealt: return "damage_dealt";
    case RewardComponent::DamageTaken: return "damage_taken";
    case RewardComponent::EnemyDowned: return "enemy_downed";
    case RewardComponent::EnemyKilled: return "enemy_killed";
    case RewardComponent::ColonyStructureDamaged: return "colony_structure_damaged";
    case RewardComponent::ColonyStructureDestroyed: return "colony_structure_destroyed";
    case RewardComponent::FireIgnitedOnColony: return "fire_ignited_on_colony";
    case RewardComponent::CommitmentSwitch: return "commitment_switch";
  }
  return "unknown";
}

void RewardTracker::reset(const World& world, const EpisodeView& episode, const std::vector<FactionId>& team_factions,
                          int commitment_ticks) {
  episode_ = &episode;
  index_.clear();
  members_.clear();
  member_ids_.clear();
  colony_factions_.clear();
  roles_.clear();
  ignited_.clear();
  events_.clear();
  commitment_ticks_ = commitment_ticks;
  for (std::size_t t = 0; t < episode.teams.size(); ++t) {
    const Team& team = episode.teams[t];
    roles_.push_back(team.role);
    if (team.role == TeamRole::Defender && t < team_factions.size()) colony_factions_.push_back(team_factions[t]);
    for (const Participant& participant : team.participants) {
      const std::size_t id = static_cast<std::size_t>(participant.pawn);
      if (id >= index_.size()) index_.resize(id + 1, -1);
      index_[id] = static_cast<int>(members_.size());
      Member member;
      member.team = static_cast<int>(t);
      member.vip_value = participant.vip_value;
      members_.push_back(member);
      member_ids_.push_back(participant.pawn);
    }
  }
  static_cast<void>(world);
}

RewardTracker::Member* RewardTracker::member(ThingId id) {
  if (id < 0 || static_cast<std::size_t>(id) >= index_.size() || index_[static_cast<std::size_t>(id)] < 0) return nullptr;
  return &members_[static_cast<std::size_t>(index_[static_cast<std::size_t>(id)])];
}

bool RewardTracker::colony_faction(FactionId faction) const {
  return faction != kNoFaction && std::ranges::find(colony_factions_, faction) != colony_factions_.end();
}

bool RewardTracker::attacker_team(int team) const {
  return team >= 0 && static_cast<std::size_t>(team) < roles_.size() &&
         roles_[static_cast<std::size_t>(team)] == TeamRole::Attacker;
}

void RewardTracker::emit(int tick, ThingId pawn, RewardComponent component, float value, ThingId subject,
                         std::uint32_t tags, float subject_value, float permanent_harm, float bleed_rate) {
  events_.push_back(RewardEvent{tick, pawn, component, value, subject, tags, subject_value, permanent_harm, bleed_rate});
}

void RewardTracker::pre_damage(const World& world, const Pawn& victim, const DamageInfo& dinfo) {
  Member* target = member(victim.id);
  if (target == nullptr) return;
  target->pre_damage_downed = victim.downed();
  target->hit_attacker = kNoThing;
  const Thing* source = dinfo.instigator;
  if (source == nullptr || member(source->id) == nullptr) return;
  // Like Env::count_damage, count a delayed hit from a fallen enemy.
  const bool hostile = source->destroyed
                           ? hostile_to(world.find_faction(source->faction), world.find_faction(victim.faction))
                           : hostile_to(world, *source, victim);
  if (hostile) target->hit_attacker = source->id;
}

void RewardTracker::damage_applied(World& world, const Thing& victim, const DamageInfo& dinfo, float total_damage_dealt) {
  if (total_damage_dealt <= 0.0f) return;
  const Pawn* instigator = dinfo.instigator != nullptr ? as_pawn(*dinfo.instigator) : nullptr;
  Member* attacker = instigator != nullptr ? member(instigator->id) : nullptr;
  const int tick = world.tick();
  if (const Pawn* pawn = as_pawn(victim)) {
    Member* target = member(pawn->id);
    if (target == nullptr || target->pre_damage_downed) return;
    const float share = total_damage_dealt / (75.0f * health_scale(*pawn));
    emit(tick, pawn->id, RewardComponent::DamageTaken, share);
    if (attacker != nullptr && credited_attacker(world, *pawn, &dinfo) == instigator->id) {
      emit(tick, instigator->id, RewardComponent::DamageDealt, share, pawn->id,
           target->vip_value > 0.0f ? reward_tag::kVip : 0u);
      target->last_hostile_attacker = instigator->id;
    }
    return;
  }
  if (victim.kind != ThingKind::Building || attacker == nullptr || !attacker_team(attacker->team) ||
      !colony_faction(victim.faction) || is_untargetable_power_infrastructure(*victim.def)) {
    return;
  }
  const std::uint32_t tags = structure_tags(world, victim);
  const float value = structure_value(world, victim);
  // MaxHitPoints of a destroyed thing is its def's and stuff's, read the
  // same way.
  const float max_hit_points =
      world.stats != nullptr ? world.stats->stat_value(victim, *world.defs().max_hit_points, true) : 0.0f;
  const float share = max_hit_points > 0.0f ? total_damage_dealt / max_hit_points : 0.0f;
  emit(tick, instigator->id, RewardComponent::ColonyStructureDamaged, share, victim.id, tags, value);
  if (victim.destroyed) emit(tick, instigator->id, RewardComponent::ColonyStructureDestroyed, 1.0f, victim.id, tags, value);
}

ThingId RewardTracker::credited_attacker(const World& world, const Pawn& victim, const DamageInfo* dinfo) {
  const Member* target = member(victim.id);
  if (target == nullptr) return kNoThing;
  if (dinfo == nullptr || dinfo->instigator == nullptr) return target->last_hostile_attacker;
  const Thing& source = *dinfo->instigator;
  if (source.id == target->hit_attacker) return source.id;
  // A carried pawn can take damage without the spawned pawn's pre-damage notification.
  if (member(source.id) != nullptr && hostile_to(world, source, victim)) return source.id;
  return kNoThing;
}

void RewardTracker::team_loss(int tick, const Pawn& pawn, bool died) {
  const Member* fallen = member(pawn.id);
  const bool vip = fallen->vip_value > 0.0f;
  const RewardComponent component = vip ? (died ? RewardComponent::VipDied : RewardComponent::VipDowned)
                                        : (died ? RewardComponent::TeammateDied : RewardComponent::TeammateDowned);
  const float value = vip ? fallen->vip_value : 1.0f;
  for (const Participant& participant : episode_->teams[static_cast<std::size_t>(fallen->team)].participants) {
    emit(tick, participant.pawn, component, value, pawn.id, vip ? reward_tag::kVip : 0u);
  }
}

void RewardTracker::pawn_downed(World& world, const Pawn& pawn, const DamageInfo* dinfo) {
  const Member* fallen = member(pawn.id);
  if (fallen == nullptr) return;
  const int tick = world.tick();
  const ThingId attacker = credited_attacker(world, pawn, dinfo);
  if (attacker != kNoThing) {
    emit(tick, attacker, RewardComponent::EnemyDowned, 1.0f, pawn.id, fallen->vip_value > 0.0f ? reward_tag::kVip : 0u,
         pawn.kind_def != nullptr ? pawn.kind_def->combat_power : 0.0f, lost_coverage(pawn),
         health::bleed_rate_total(pawn));
  }
  team_loss(tick, pawn, false);
}

void RewardTracker::pawn_died(World& world, const Pawn& pawn, const DamageInfo* dinfo) {
  const Member* fallen = member(pawn.id);
  if (fallen == nullptr) return;
  const int tick = world.tick();
  const ThingId attacker = credited_attacker(world, pawn, dinfo);
  if (attacker != kNoThing) {
    emit(tick, attacker, RewardComponent::EnemyKilled, 1.0f, pawn.id, fallen->vip_value > 0.0f ? reward_tag::kVip : 0u,
         pawn.kind_def != nullptr ? pawn.kind_def->combat_power : 0.0f, lost_coverage(pawn),
         health::bleed_rate_total(pawn));
  }
  team_loss(tick, pawn, true);
}

void RewardTracker::fire_spawned(World& world, const Fire& fire) {
  const Thing* source = fire.fire.instigator;
  const Pawn* instigator = source != nullptr ? as_pawn(*source) : nullptr;
  const Member* attacker = instigator != nullptr ? member(instigator->id) : nullptr;
  if (attacker == nullptr || !attacker_team(attacker->team) || fire.fire.parent != nullptr || !fire.spawned) return;
  for (const Thing* thing : gen_grid::get_thing_list(fire.position, world.map())) {
    if (thing->kind != ThingKind::Building || !colony_faction(thing->faction)) continue;
    if (is_untargetable_power_infrastructure(*thing->def)) continue;
    if (std::ranges::find(ignited_, thing->id) != ignited_.end()) continue;
    ignited_.push_back(thing->id);
    emit(world.tick(), instigator->id, RewardComponent::FireIgnitedOnColony, 1.0f, thing->id,
         structure_tags(world, *thing), structure_value(world, *thing));
  }
}

void RewardTracker::intent_changed(int tick, ThingId pawn, int last_change_tick) {
  if (last_change_tick >= 0 && tick - last_change_tick < commitment_ticks_) {
    emit(tick, pawn, RewardComponent::CommitmentSwitch, 1.0f);
  }
}

void RewardTracker::outcome(const Outcome& outcome) {
  for (std::size_t t = 0; t < outcome.teams.size(); ++t) {
    const TeamResult result = outcome.teams[t];
    if (result == TeamResult::Undecided) continue;
    const float value = result == TeamResult::Win ? 1.0f : -1.0f;
    for (const Participant& participant : episode_->teams[t].participants) {
      emit(outcome.end_tick, participant.pawn, RewardComponent::Outcome, value);
    }
  }
}

std::uint32_t RewardTracker::structure_tags(const World& world, const Thing& thing) const {
  const ThingDef& def = *thing.def;
  const Building* building = as_building(thing);
  std::uint32_t tags = 0;
  const bool turret = def.building.has_value() && def.building->is_turret();
  if (turret) tags |= reward_tag::kTurret;
  if (building != nullptr && building->door.has_value()) tags |= reward_tag::kDoor;
  if (def.passability == Traversability::Impassable && def.is_edifice() && !turret) tags |= reward_tag::kWall;
  const bool door = building != nullptr && building->door.has_value();
  if (!door && def.passability != Traversability::Impassable && def.fill_percent >= kCoverFillPercent) {
    tags |= reward_tag::kCover;
  }
  if (has_power_trader(def) || has_comp_class(def, "CompPowerBattery") || is_exposed_power_target(def)) {
    tags |= reward_tag::kPower;
  }
  if (world.map().vacuum() != nullptr &&
      (def.thing_class == "Building_VacBarrier" || def.comp_properties<CompProperties_OxygenPusher>() != nullptr)) {
    tags |= reward_tag::kLifeSupport;
  }
  if (thing.explosive.has_value()) tags |= reward_tag::kExplosive;
  if (!thing.destroyed && combat::flammable_now(world, thing)) tags |= reward_tag::kFlammable;
  if (std::ranges::find(episode_->high_value_things, thing.id) != episode_->high_value_things.end()) {
    tags |= reward_tag::kHighValue;
  }
  return tags;
}

float RewardTracker::structure_value(const World& world, const Thing& thing) const {
  if (world.stats == nullptr) return 0.0f;
  return world.stats->stat_value_abstract(*thing.def, world.pack().get<StatDef>("MarketValueIgnoreHp"), thing.stuff);
}

}  // namespace rwsim::env
