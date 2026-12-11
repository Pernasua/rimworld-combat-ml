#include "live_replay_internal.hpp"

#include "rwsim/ai/job_tracker.hpp"
#include "rwsim/combat/ability.hpp"
#include "rwsim/combat/ce_suppression.hpp"
#include "rwsim/combat/fire.hpp"
#include "rwsim/combat/projectile.hpp"
#include "rwsim/combat/projectile_interceptor.hpp"
#include "rwsim/core/json_fields.hpp"
#include "rwsim/data/ability_defs.hpp"
#include "rwsim/data/damage_defs.hpp"
#include "rwsim/data/hediff_defs.hpp"
#include "rwsim/data/job_defs.hpp"
#include "rwsim/data/pawn_kind_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/world/map.hpp"

namespace rwsim::tools::live_replay {
namespace {

Json def_name(const Def* def) {
  return def == nullptr ? Json(nullptr) : Json(def->def_name);
}

const char* stance_name(StanceKind kind) {
  switch (kind) {
    case StanceKind::Warmup: return "Stance_Warmup";
    case StanceKind::Cooldown: return "Stance_Cooldown";
    case StanceKind::Mobile: return "Stance_Mobile";
  }
  return "Stance_Mobile";
}

// Verse.Pawn_RotationTracker.RotFromAngleBiased.
Rot4 facing_toward(Vector3 direction) {
  float angle = mathf::atan2(direction.x, direction.z) * mathf::kRad2Deg;
  if (angle < 0.0f) angle += 360.0f;
  if (angle < 30.0f || angle >= 330.0f) return Rot4::north();
  if (angle < 150.0f) return Rot4::east();
  if (angle < 210.0f) return Rot4::south();
  return Rot4::west();
}

Json observed_ce(const World& world, const Pawn& pawn) {
  Json ce = Json::object();
  const JobDef* job = cur_job_def(pawn);
  const bool reloading = job != nullptr && job->def_name == "ReloadWeapon";
  ce.set("reloading", reloading);
  if (reloading) ce.set("reloadTicks", pawn.ai.driver.ticks_left_this_toil);
  if (const auto& suppression = pawn.combat.ce.suppressable) {
    ce.set("suppression", suppression->current_suppression);
    ce.set("suppressed", suppression->is_suppressed);
    ce.set("suppressionThreshold", combat::ce::observed_suppression_threshold(world, pawn));
    ce.set("hunkered", combat::ce::observed_hunkering(world, pawn));
  }
  if (const Thing* weapon = primary(pawn)) {
    if (const auto& ammo = weapon->ammo_user) {
      ce.set("ammo", def_name(ammo->current_ammo));
      ce.set("selectedAmmo", def_name(ammo->selected_ammo));
      ce.set("magazine", ammo->cur_mag_count);
      if (const auto* props = weapon->def->comp_properties<CompProperties_AmmoUser>()) {
        ce.set("magazineSize", props->magazine_size);
      }
    }
    if (const auto& fire_modes = weapon->fire_modes) ce.set("aimMode", enum_name(fire_modes->current_aim_mode));
  }
  return ce;
}

}  // namespace

void ReplayState::update_visual_facing() {
  // Verse.Map.MapUpdate runs the visual pass after the recorder's tick sample.
  for (const Pawn* pawn : world.pawns()) {
    if (!pawn->spawned || pawn->destroyed) continue;
    if (pawn->kind_def->use_fixed_rotation) {
      visual_facing_[pawn->id] = pawn->kind_def->fixed_rotation;
      continue;
    }
    const auto& stunner = pawn->combat.stunner;
    if (stunner.stunned() && stunner.disable_rotation) continue;
    const auto& job = pawn->ai.cur_job;
    // A Goto toil with a look-at target handles its own facing.
    if (job && job->def->def_name == "Goto" && job->target_b.is_valid()) continue;

    const auto& stance = pawn->combat.stance;
    if (stance.busy() && stance.focus.is_valid()) {
      const auto direction = stance.focus.has_thing()
                                 ? combat::draw_pos(world, *stance.focus.thing) - combat::draw_pos(world, *pawn)
                                 : (stance.focus.cell - pawn->position).to_vector3();
      if (direction.magnitude_horizontal_squared() > 0.0f) visual_facing_[pawn->id] = facing_toward(direction);
      continue;
    }
    const auto& path = pawn->pather;
    if (!path.moving || !path.cur_path || path.cur_path->nodes_left_count() < 1) continue;
    const Cell step = path.next_cell - pawn->position;
    if (step.x > 0) visual_facing_[pawn->id] = Rot4::east();
    else if (step.x < 0) visual_facing_[pawn->id] = Rot4::west();
    else if (step.z > 0) visual_facing_[pawn->id] = Rot4::north();
    else if (step.z < 0) visual_facing_[pawn->id] = Rot4::south();
  }
}

Json ReplayState::sample(int tick, bool initial) {
  const auto identity = [&](const Thing* actor) -> Json {
    auto id = actor == nullptr ? live_ids.end() : live_ids.find(actor->id);
    return id == live_ids.end() ? Json(nullptr) : Json(id->second);
  };
  const auto add_target = [&](Json& row, std::string_view prefix, LocalTarget target) {
    row.set(std::string(prefix) + "Id", identity(target.thing));
    row.set(std::string(prefix) + "X", target.is_valid() ? Json(target.cell_of().x) : Json(nullptr));
    row.set(std::string(prefix) + "Z", target.is_valid() ? Json(target.cell_of().z) : Json(nullptr));
  };

  Json pawns = Json::array();
  Json projectiles = Json::array();
  Json explosions = Json::array();
  Json fires = Json::array();
  Json shields = Json::array();
  Json smoke = Json::array();
  Json buildings = Json::array();
  World::ObserverReads observer(world);
  for (const auto& entry : world.things()) {
    Thing& thing = *entry;
    const Json id = identity(&thing);
    if (Pawn* pawn = as_pawn(thing); pawn != nullptr && !id.is_null()) {
      const Cell cell = pawn->position_held();
      Json row = json_fields::cell_json(cell);
      row.set("id", id);
      row.set("def", def_name(pawn->def));
      row.set("kind", def_name(pawn->kind_def));
      const auto facing = visual_facing_.find(pawn->id);
      row.set("facing", (facing == visual_facing_.end() ? pawn->rotation : facing->second).as_int());
      row.set("spawned", pawn->spawned);
      row.set("tickDelta", pawn->tick_delta);
      if (pawn->recorded_update_rate) row.set("updateRate", *pawn->recorded_update_rate);
      row.set("hp", health::summary_health_percent(*pawn));
      row.set("pain", health::pain_total(*pawn));
      row.set("downed", pawn->downed());
      row.set("dead", pawn->dead());
      row.set("drafted", !pawn->dead() && pawn->drafted);
      row.set("fireAtWill", pawn->fire_at_will);
      row.set("moving", pawn->pather.moving);
      row.set("burning", combat::attached_fire(*pawn) != nullptr);
      const JobDef* job_def = cur_job_def(*pawn);
      row.set("job", def_name(job_def));
      const auto& job = pawn->ai.cur_job;
      LocalTarget target_a = job ? job->target_a : LocalTarget::invalid();
      LocalTarget target_b = job ? job->target_b : LocalTarget::invalid();
      add_target(row, "jobTarget", target_a);
      add_target(row, "jobDestination", target_b);
      const auto& stance = pawn->combat.stance;
      if (pawn->dead()) {
        // RimWorld's Pawn.Kill clears pawn.stances (RemoveComponentsOnKilled).
        row.set("stance", nullptr);
        row.set("stanceTicks", nullptr);
        add_target(row, "stanceTarget", LocalTarget::invalid());
        row.set("verb", nullptr);
        row.set("verbState", nullptr);
      } else {
        row.set("stance", stance_name(stance.kind));
        row.set("stanceTicks", stance.busy() ? Json(stance.ticks_left) : Json(nullptr));
        add_target(row, "stanceTarget", stance.focus);
        const VerbRef verb = stance.busy() ? stance.verb : job ? job->verb_to_use : VerbRef{};
        if (const auto info = combat::verb_info(world, *pawn, verb, target_a)) {
          if (info->properties != nullptr) {
            const std::string_view full_name = info->properties->verb_class;
            const auto separator = full_name.rfind('.');
            row.set("verb", full_name.substr(separator == std::string_view::npos ? 0 : separator + 1));
          }
          for (const auto& instance : pawn->combat.verbs) {
            if (instance.ref == verb) {
              row.set("verbState", instance.state == VerbState::Bursting ? "Bursting" : "Idle");
              break;
            }
          }
        }
        if (!row.find("verb")) row.set("verb", nullptr);
      }
      Json injuries = Json::array();
      for (const auto& hediff : pawn->health.hediffs) {
        Json record = Json::object();
        record.set("def", def_name(hediff.def));
        record.set("partIndex", hediff.part_index < 0 ? Json(nullptr) : Json(hediff.part_index));
        record.set("severity", hediff.severity);
        record.set("ageTicks", hediff.age_ticks);
        injuries.push_back(std::move(record));
      }
      row.set("hediffs", std::move(injuries));
      if (world.ruleset() == Ruleset::CombatExtended) row.set("ce", observed_ce(world, *pawn));
      pawns.push_back(std::move(row));
    }
    if (const Building* building = as_building(thing); building != nullptr && !id.is_null()) {
      Json row = json_fields::cell_json(thing.position_held());
      row.set("id", id);
      row.set("def", def_name(thing.def));
      row.set("hp", thing.hit_points);
      row.set("spawned", thing.spawned);
      row.set("rotation", thing.rotation.as_int());
      if (building->door) row.set("open", building->door->open);
      if (building->power_on.has_value()) row.set("powerOn", *building->power_on);
      buildings.push_back(std::move(row));
    }
    if (!thing.spawned || thing.destroyed) continue;
    if (const Projectile* projectile = as_projectile(thing)) {
      Json row = Json::object();
      const Vector3 pos = combat::exact_position(*projectile);
      row.set("x", pos.x);
      row.set("z", pos.z);
      row.set("def", def_name(thing.def));
      row.set("launcherId", identity(projectile->projectile.launcher));
      add_target(row, "target", projectile->projectile.intended_target);
      projectiles.push_back(std::move(row));
    } else if (const auto& ce = thing.projectile_ce) {
      Json row = Json::object();
      row.set("x", ce->exact_position.x);
      row.set("z", ce->exact_position.z);
      row.set("def", def_name(thing.def));
      row.set("launcherId", identity(ce->launcher));
      add_target(row, "target", ce->intended_target);
      projectiles.push_back(std::move(row));
    } else if (const Explosion* explosion = as_explosion(thing)) {
      Json row = json_fields::cell_json(thing.position_held());
      row.set("radius", explosion->explosion.radius);
      row.set("damage", def_name(explosion->explosion.dam_type));
      row.set("damAmount", explosion->explosion.dam_amount);
      explosions.push_back(std::move(row));
    } else if (const Fire* fire = as_fire(thing)) {
      Json row = json_fields::cell_json(thing.position_held());
      row.set("size", fire->fire.fire_size);
      fires.push_back(std::move(row));
    }
    if (thing.interceptor) {
      Json row = json_fields::cell_json(thing.position_held());
      if (!id.is_null()) row.set("id", id);
      row.set("def", def_name(thing.def));
      row.set("active", combat::interceptor_active(world, thing));
      shields.push_back(std::move(row));
    }
  }
  const Map& map = world.map();
  if (map.gas_grid().calculate_gas_effects()) {
    for (int i = 0; i < map.cell_indices().num_grid_cells(); ++i) {
      const Cell cell = map.cell_indices().index_to_cell(i);
      const auto density = map.gas_grid().density_at(cell, GasType::BlindSmoke);
      if (density == 0) continue;
      Json row = json_fields::cell_json(cell);
      row.set("density", density);
      smoke.push_back(std::move(row));
    }
  }
  Json row = Json::object();
  row.set("type", "sample");
  if (!initial) row.set("facingProjected", true);
  row.set("tick", tick);
  row.set("pawns", std::move(pawns));
  row.set("buildings", std::move(buildings));
  row.set("projectiles", std::move(projectiles));
  row.set("explosions", std::move(explosions));
  row.set("fires", std::move(fires));
  row.set("smoke", std::move(smoke));
  row.set("shields", std::move(shields));
  return row;
}

}  // namespace rwsim::tools::live_replay
