#include "live_replay_lock.hpp"

#include <cmath>
#include <limits>
#include <string>

#include "rwsim/combat/fire.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/world/listener.hpp"
#include "rwsim/world/thing_lifecycle.hpp"

namespace rwsim::tools::live_replay {

LiveReplayLock::LiveReplayLock(ReplayState& state, const Json& archive) : state_(state) {
  for (const Json& cmd : archive.at("commands").as_array()) {
    const auto kind = text(cmd, "kind");
    const int tick = integer(cmd, "tick", -1);
    if (tick < 0) continue;
    if (kind == "turretLock") {
      turret_locks_by_tick_[tick].push_back({&cmd, false});
    } else if (kind == "verbCast") {
      verb_casts_by_tick_[tick].push_back({&cmd, false});
    } else if (kind == "projectile") {
      projectiles_by_tick_[tick].push_back({&cmd, false});
    } else if (kind == "projectileImpact") {
      const int id = integer(cmd, "id", -1);
      if (id >= 0) impacts_by_live_id_[id] = {&cmd, false};
    } else if (kind == "damage") {
      pawn_damage_by_tick_[tick].push_back({&cmd, false});
    } else if (kind == "buildingDamage") {
      building_damage_by_tick_[tick].push_back({&cmd, false});
    } else if (kind == "heal") {
      heals_by_tick_[tick].push_back({&cmd, false});
    }
  }
}

int LiveReplayLock::live_id_of(const Thing* thing) const {
  if (thing == nullptr) return -1;
  const auto it = state_.live_ids.find(thing->id);
  return it == state_.live_ids.end() ? -1 : it->second;
}

std::optional<TurretLockOutcome> LiveReplayLock::on_turret_lock(int tick, const Building& turret) {
  const auto it = turret_locks_by_tick_.find(tick);
  if (it == turret_locks_by_tick_.end()) return std::nullopt;
  const int turret_live_id = live_id_of(&turret);
  if (turret_live_id < 0) return std::nullopt;
  for (Entry& entry : it->second) {
    if (entry.consumed) continue;
    if (integer(*entry.record, "actorId", -1) != turret_live_id) continue;
    entry.consumed = true;
    TurretLockOutcome out;
    out.target = state_.target(*entry.record, "target");
    out.warmup_ticks = integer(*entry.record, "warmupTicks", 0);
    return out;
  }
  return std::nullopt;
}

Thing* LiveReplayLock::on_auto_attack_target(int tick, const Thing& searcher) {
  const auto it = verb_casts_by_tick_.find(tick);
  if (it == verb_casts_by_tick_.end()) return nullptr;
  const int searcher_live_id = live_id_of(&searcher);
  if (searcher_live_id < 0) return nullptr;
  for (Entry& entry : it->second) {
    if (entry.consumed) continue;
    const Json& rec = *entry.record;
    const int actor_id = integer(rec, "actorId", integer(rec, "pawnId", -1));
    if (actor_id != searcher_live_id) continue;
    const int target_id = integer(rec, "targetId", -1);
    if (target_id < 0) continue;
    Thing* target = state_.find(target_id);
    if (target == nullptr) continue;
    entry.consumed = true;
    return target;
  }
  return nullptr;
}

std::optional<ProjectileLaunchLock> LiveReplayLock::on_projectile_launch(
    int tick, const Thing& caster, const Thing* launcher, const ThingDef& projectile_def,
    const LocalTarget& intended_target, std::optional<float> aim_chance,
    std::optional<float> pass_cover_chance) {
  const auto it = projectiles_by_tick_.find(tick);
  if (it == projectiles_by_tick_.end()) return std::nullopt;
  const int caster_live_id = live_id_of(&caster);
  const int launcher_live_id = live_id_of(launcher);
  for (Entry& entry : it->second) {
    if (entry.consumed) continue;
    const Json& rec = *entry.record;
    const int actor_id = integer(rec, "actorId", integer(rec, "pawnId", -1));
    if (actor_id != caster_live_id && actor_id != launcher_live_id) continue;
    if (text(rec, "def") != projectile_def.def_name) continue;
    if (member(rec, "hitFlags") == nullptr || member(rec, "ticksToImpact") == nullptr) continue;

    entry.consumed = true;

    // Emit ShotReport formula checks for strict verification in compare.py.
    if (aim_chance.has_value() || pass_cover_chance.has_value()) {
      Json check = Json::object();
      check.set("tick", tick);
      check.set("pawnId", actor_id);
      check.set("sequence", rec.at("sequence"));
      if (aim_chance.has_value() && member(rec, "aimChance") != nullptr) {
        check.set("liveAimChance", rec.at("aimChance").as_float());
        check.set("simAimChance", *aim_chance);
      }
      if (pass_cover_chance.has_value() && member(rec, "passCoverChance") != nullptr) {
        check.set("livePassCoverChance", rec.at("passCoverChance").as_float());
        check.set("simPassCoverChance", *pass_cover_chance);
      }
      shot_checks_.push_back(std::move(check));
    }

    ProjectileLaunchLock out;
    out.live_projectile_id = integer(rec, "id", -1);
    out.used_target = state_.target(rec, "usedTarget");
    if (!out.used_target.is_valid()) out.used_target = intended_target;
    out.hit_flags = static_cast<ProjectileHitFlags>(integer(rec, "hitFlags", static_cast<int>(ProjectileHitFlags::All)));
    if (member(rec, "originX") != nullptr && member(rec, "originZ") != nullptr) {
      out.origin = Vector3{rec.at("originX").as_float(), 0.0f, rec.at("originZ").as_float()};
    }
    if (member(rec, "destX") != nullptr && member(rec, "destZ") != nullptr) {
      out.destination = Vector3{rec.at("destX").as_float(), 0.0f, rec.at("destZ").as_float()};
    }
    if (member(rec, "ticksToImpact") != nullptr) {
      out.ticks_to_impact = rec.at("ticksToImpact").as_int();
    }
    return out;
  }
  return std::nullopt;
}

void LiveReplayLock::bind_projectile_id(const Projectile& projectile, int live_projectile_id) {
  sim_to_live_projectile_[projectile.id] = live_projectile_id;
}

std::optional<ProjectileImpactLock> LiveReplayLock::lookup_projectile_impact(const Projectile& projectile) {
  const auto id_it = sim_to_live_projectile_.find(projectile.id);
  if (id_it == sim_to_live_projectile_.end()) return std::nullopt;
  const auto imp_it = impacts_by_live_id_.find(id_it->second);
  if (imp_it == impacts_by_live_id_.end()) {
    // Projectile remained in flight when capture ended: keep flying without unlocked free-intercept.
    ProjectileImpactLock in_flight;
    in_flight.impact_tick = std::numeric_limits<int>::max();
    return in_flight;
  }
  if (imp_it->second.consumed) return std::nullopt;
  const Json& rec = *imp_it->second.record;
  ProjectileImpactLock out;
  out.impact_tick = integer(rec, "tick", -1);
  if (member(rec, "impactX") != nullptr && member(rec, "impactZ") != nullptr) {
    out.impact_cell = Cell{rec.at("impactX").as_int(), rec.at("impactZ").as_int()};
  }
  if (const Json* hit_id = member(rec, "hitThingId")) {
    out.hit_thing = state_.find(hit_id->as_int());
  }
  out.blocked_by_shield = flag(rec, "blockedByShield", false);
  return out;
}

void LiveReplayLock::on_projectile_impact_consumed(const Projectile& projectile, int, Cell) {
  const auto id_it = sim_to_live_projectile_.find(projectile.id);
  if (id_it == sim_to_live_projectile_.end()) return;
  if (auto imp_it = impacts_by_live_id_.find(id_it->second); imp_it != impacts_by_live_id_.end()) {
    imp_it->second.consumed = true;
  }
  sim_to_live_projectile_.erase(id_it);
}

std::optional<bool> LiveReplayLock::on_melee_attempt(int tick, const Pawn& caster, const Thing& target) {
  const int caster_id = live_id_of(&caster);
  const int target_id = live_id_of(&target);
  if (caster_id < 0 || target_id < 0) return std::nullopt;
  if (as_pawn(target) != nullptr) {
    if (const auto it = pawn_damage_by_tick_.find(tick); it != pawn_damage_by_tick_.end()) {
      for (const Entry& e : it->second) {
        if (!e.consumed && integer(*e.record, "pawnId", -1) == target_id &&
            integer(*e.record, "instigatorId", -1) == caster_id) {
          return true;
        }
      }
    }
    return false;
  }
  if (as_building(target) != nullptr) {
    if (const auto it = building_damage_by_tick_.find(tick); it != building_damage_by_tick_.end()) {
      for (const Entry& e : it->second) {
        if (!e.consumed && integer(*e.record, "actorId", -1) == target_id &&
            integer(*e.record, "instigatorId", -1) == caster_id) {
          return true;
        }
      }
    }
    return false;
  }
  return std::nullopt;
}

DamageLockResult LiveReplayLock::on_take_damage(World& world, Thing& victim, const DamageInfo& dinfo) {
  const int tick = world.tick();
  const int victim_live_id = live_id_of(&victim);
  if (victim_live_id < 0) return {};

  if (Pawn* pawn = as_pawn(victim)) {
    const auto it = pawn_damage_by_tick_.find(tick);
    if (it == pawn_damage_by_tick_.end()) return {};
    for (Entry& entry : it->second) {
      if (entry.consumed) continue;
      const Json& rec = *entry.record;
      if (integer(rec, "pawnId", -1) != victim_live_id) continue;
      if (member(rec, "hediffs") == nullptr) continue;
      entry.consumed = true;

      state_.sync_hediffs(*pawn, rec);

      if (const Json* apparel_hp = member(rec, "apparelHp")) {
        for (const Json& row : apparel_hp->as_array()) {
          if (Thing* item = state_.find(integer(row, "id", -1))) {
            item->hit_points = integer(row, "hp", item->hit_points);
          }
        }
      }

      const bool should_burn = flag(rec, "burning", false);
      Fire* existing_fire = combat::attached_fire(*pawn);
      if (should_burn && existing_fire == nullptr) {
        combat::try_attach_fire(world, *pawn, 0.2f, dinfo.instigator);
      } else if (!should_burn && existing_fire != nullptr) {
        destroy(world, *existing_fire);
      }

      const bool should_die = flag(rec, "dead", false);
      const bool should_down = flag(rec, "downed", false);
      if (should_die && !pawn->dead()) {
        pawn->ai.intent = {};
        health::kill(world, *pawn, &dinfo);
      } else if (should_down && !pawn->downed() && !pawn->dead()) {
        pawn->ai.intent = {};
        pawn->health.state = PawnHealthState::Down;
        if (world.listener != nullptr) world.listener->pawn_downed(world, *pawn, &dinfo);
      }
      return {true, number(rec, "damageDealt", 0.0f)};
    }
    return {};
  }

  if (Building* building = as_building(victim)) {
    const auto it = building_damage_by_tick_.find(tick);
    if (it == building_damage_by_tick_.end()) return {};
    for (Entry& entry : it->second) {
      if (entry.consumed) continue;
      const Json& rec = *entry.record;
      if (integer(rec, "actorId", -1) != victim_live_id) continue;
      entry.consumed = true;
      const int hp_after = integer(rec, "hpAfter", building->hit_points);
      const bool destroyed = flag(rec, "destroyed", hp_after <= 0);
      building->hit_points = destroyed ? 0 : hp_after;
      if (destroyed && !building->destroyed) kill(world, *building);
      return {true, number(rec, "damageDealt", 0.0f)};
    }
    return {};
  }

  return {};
}

std::optional<int> LiveReplayLock::on_natural_heal(int tick, const Pawn& pawn) {
  const auto it = heals_by_tick_.find(tick);
  if (it == heals_by_tick_.end()) return std::nullopt;
  const int pawn_live_id = live_id_of(&pawn);
  if (pawn_live_id < 0) return std::nullopt;
  for (Entry& entry : it->second) {
    if (entry.consumed) continue;
    const Json& rec = *entry.record;
    if (integer(rec, "pawnId", -1) != pawn_live_id) continue;
    const std::string_view def = text(rec, "def");
    const int part_idx = integer(rec, "partIndex", -1);
    const int age = integer(rec, "ageTicks", -1);
    int fallback_load_id = -1;
    for (const HediffRecord& h : pawn.health.hediffs) {
      if (h.def == nullptr || h.def->def_name != def || h.part_index != part_idx) continue;
      if (fallback_load_id < 0) fallback_load_id = h.load_id;
      if (age >= 0 && std::abs(h.age_ticks - age) <= 15) {
        entry.consumed = true;
        return h.load_id;
      }
    }
    if (fallback_load_id >= 0) {
      entry.consumed = true;
      return fallback_load_id;
    }
  }
  return std::nullopt;
}

void LiveReplayLock::apply_unconsumed_building_damage(World& world, int tick) {
  const auto it = building_damage_by_tick_.find(tick);
  if (it == building_damage_by_tick_.end()) return;
  for (Entry& entry : it->second) {
    if (entry.consumed) continue;
    const Json& rec = *entry.record;
    Thing* thing = state_.find(integer(rec, "actorId", -1));
    Building* building = thing == nullptr ? nullptr : as_building(*thing);
    entry.consumed = true;
    if (building == nullptr || building->destroyed) continue;
    const int hp_after = integer(rec, "hpAfter", building->hit_points);
    const bool destroyed = flag(rec, "destroyed", hp_after <= 0);
    building->hit_points = destroyed ? 0 : hp_after;
    if (destroyed && !building->destroyed) kill(world, *building);
  }
}

Json LiveReplayLock::take_shot_checks() {
  Json out = std::move(shot_checks_);
  shot_checks_ = Json::array();
  return out;
}

}  // namespace rwsim::tools::live_replay
