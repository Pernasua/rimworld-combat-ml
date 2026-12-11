#include "live_replay_internal.hpp"

#include <algorithm>
#include <stdexcept>
#include <string>

#include "rwsim/ai/abilities.hpp"
#include "rwsim/ai/draft.hpp"
#include "rwsim/ai/drugs.hpp"
#include "rwsim/ai/equip.hpp"
#include "rwsim/ai/packs.hpp"
#include "rwsim/ai/job_tracker.hpp"
#include "rwsim/ai/orders.hpp"
#include "rwsim/combat/ce_ammo.hpp"
#include "rwsim/combat/ce_fire_modes.hpp"
#include "rwsim/data/ability_defs.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/job_defs.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/env/context.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/power_trader.hpp"

namespace rwsim::tools::live_replay {
namespace {

std::string class_name(std::string_view full_name) {
  const auto separator = full_name.rfind('.');
  return std::string(full_name.substr(separator == std::string_view::npos ? 0 : separator + 1));
}

std::string job_class(const JobDef& def) {
  return class_name(def.driver_class);
}

}  // namespace

bool ReplayState::unresolved_target(const Json& record, std::string_view prefix) const {
  const Json* id = member(record, std::string(prefix) + "Id");
  return id != nullptr && !target(record, prefix).is_valid();
}

LocalTarget ReplayState::target(const Json& record, std::string_view prefix) const {
  const Json* x = member(record, std::string(prefix) + "X");
  const Json* z = member(record, std::string(prefix) + "Z");
  if (const Json* id = member(record, std::string(prefix) + "Id")) {
    if (Thing* found = find(id->as_int())) return LocalTarget(found);
    if (x != nullptr && z != nullptr) {
      const Cell cell{x->as_int(), z->as_int()};
      if (cell.in_bounds(world.map().size())) {
        Thing* fallback = nullptr;
        for (Thing* t : world.map().thing_grid().things_list_at(cell)) {
          if (live_ids.contains(t->id)) continue;
          if (t->interceptor.has_value()) return LocalTarget(t);
          if (as_building(*t) != nullptr && fallback == nullptr) fallback = t;
        }
        if (fallback != nullptr) return LocalTarget(fallback);
      }
      return LocalTarget(cell);
    }
    return LocalTarget::invalid();
  }
  if (x != nullptr && z != nullptr) return LocalTarget(Cell{x->as_int(), z->as_int()});
  return LocalTarget::invalid();
}

VerbRef ReplayState::verb_ref(Pawn& pawn, const Json& record) {
  const std::string_view ability_name = text(record, "ability", text(record, "jobAbility"));
  if (!ability_name.empty()) {
    for (const AbilityState* ability : combat::all_abilities_for_reading(pawn)) {
      if (ability->def->def_name == ability_name) return combat::ability_verb_ref(pawn, *ability);
    }
    return {};
  }

  const std::string_view verb_class = text(record, "verb");
  if (!verb_class.empty()) {
    auto verbs = combat::available_verbs(world, pawn);
    for (const VerbRef ref : verbs) {
      const auto info = combat::verb_info(world, pawn, ref, LocalTarget::invalid());
      if (info && info->properties != nullptr && class_name(info->properties->verb_class) == verb_class) return ref;
    }
  }
  const std::string_view slot = text(record, "verbSlot");
  if (slot == "primary") {
    if (const auto primary = env::primary_weapon_verb(world, pawn)) return *primary;
  } else if (slot == "melee") {
    if (const auto melee = env::first_melee_verb(world, pawn)) return *melee;
  }
  return {};
}

bool ReplayState::start_job_record(Pawn& pawn, const Json& record, bool initial) {
  const int id = live_ids.at(pawn.id);
  const std::string_view name = text(record, "job");
  const auto reject = [&](std::string_view reason) {
    issue("commands", std::string(reason) + " (" + std::string(name) + ")", id);
    return false;
  };
  if (name.empty()) return reject("missing job def");
  const JobDef* def = world.pack().find<JobDef>(name);
  if (def == nullptr || (!driver_class_registered(def->driver_class) && !driver_class_registered(job_class(*def)))) {
    return reject("unmodeled job");
  }
  const std::string_view a_key = initial ? "jobTarget" : "target";
  const std::string_view b_key = initial ? "jobDestination" : "destination";
  if (unresolved_target(record, a_key) || unresolved_target(record, b_key) ||
      unresolved_target(record, "thirdTarget")) {
    return reject("target thing is unavailable");
  }
  Job job = make_job(sim.ai(), *def, target(record, a_key), target(record, b_key), target(record, "thirdTarget"));
  job.player_forced = flag(record, initial ? "jobPlayerForced" : "playerForced", false);
  job.count = integer(record, "count", job.count);
  job.expiry_interval = integer(record, "expiryInterval", job.expiry_interval);
  job.check_override_on_expire = flag(record, "checkOverrideOnExpire", job.check_override_on_expire);
  job.max_num_melee_attacks = integer(record, "maxNumMeleeAttacks", job.max_num_melee_attacks);
  job.max_num_static_attacks = integer(record, "maxNumStaticAttacks", job.max_num_static_attacks);
  job.can_bash_doors = flag(record, "canBashDoors", job.can_bash_doors);
  job.can_bash_fences = flag(record, "canBashFences", job.can_bash_fences);
  job.kill_incapped_target = flag(record, "killIncappedTarget", job.kill_incapped_target);
  job.collide_with_pawns = flag(record, "collideWithPawns", job.collide_with_pawns);
  job.end_if_cant_shoot_in_melee = flag(record, "endIfCantShootInMelee", job.end_if_cant_shoot_in_melee);
  job.end_if_cant_shoot_target_from_cur_pos =
      flag(record, "endIfCantShootTargetFromCurPos", job.end_if_cant_shoot_target_from_cur_pos);
  job.prevent_friendly_fire = flag(record, "preventFriendlyFire", job.prevent_friendly_fire);
  const std::string_view urgency = text(record, "locomotion");
  if (!urgency.empty() && !parse_enum(urgency, job.locomotion_urgency)) return reject("unknown locomotion urgency");
  job.verb_to_use = verb_ref(pawn, record);
  if (job.verb_to_use.source == VerbSource::Ability) job.ability = job.verb_to_use.ability_id;
  if (!job.verb_to_use.is_valid() && name == "AttackStatic") {
    if (const auto primary = env::primary_weapon_verb(world, pawn)) job.verb_to_use = *primary;
  }
  if (job.ability < 0 && job_class(*def).starts_with("JobDriver_CastAbility")) {
    return reject("ability was unavailable");
  }

  StartJobParams params;
  params.last_job_end_condition = JobCondition::InterruptForced;
  params.cancel_busy_stances = flag(record, "cancelBusyStances", true);
  params.pre_toil_reservations_can_fail = true;
  try {
    start_job(world, sim.ai(), pawn, std::move(job), params);
  } catch (const std::logic_error& error) {
    return reject(error.what());
  }
  if (cur_job_def(pawn) != def) return reject("recorded job declined by the simulator");
  if (initial) pawn.ai.cur_job->start_tick = integer(record, "jobStartTick", world.tick());
  return true;
}

void ReplayState::restore_activity(const Json& record) {
  const int id = record.at("id").as_int();
  Thing* thing = find(id);
  Pawn* pawn = thing == nullptr ? nullptr : as_pawn(*thing);
  if (pawn == nullptr || !pawn->spawned) return;
  if (flag(record, "flying", false)) issue("*", "mid-flight pawn state cannot be restored", id);
  if (!text(record, "mentalState").empty()) issue("*", "initial mental state driver was not restored", id);
  if (!text(record, "job").empty()) start_job_record(*pawn, record, true);
  const std::string_view stance = text(record, "stance");
  if (stance == "Stance_Warmup" || stance == "Stance_Cooldown") {
    const LocalTarget focus = target(record, "stanceTarget");
    const VerbRef verb = verb_ref(*pawn, record);
    if (verb.is_valid() && focus.is_valid()) {
      auto& state = pawn->combat.stance;
      state.kind = stance == "Stance_Warmup" ? StanceKind::Warmup : StanceKind::Cooldown;
      state.verb = verb;
      state.focus = focus;
      state.started_tick = world.tick();
      state.ticks_left = integer(record, "stanceTicks", 0);
    } else {
      issue("commands", "initial busy stance lacks a known verb or target", id);
    }
  } else if (!stance.empty() && stance != "Stance_Mobile") {
    issue("commands", "unavailable initial stance " + std::string(stance), id);
  }
  if (flag(record, "moving", false)) {
    issue("commands", "initial path is in progress and the recorded job was restarted from its current cell", id);
  }
  if (text(record, "verbState") == "Bursting") issue("*", "initial verb burst progress was not restored", id);
}

void ReplayState::apply(const Json& command) {
  const auto kind = text(command, "kind");
  if (kind == "mapConditions") {
    apply_map_conditions(command);
    return;
  }
  if (kind == "buildingPower") {
    const int id = command.at("actorId").as_int();
    Thing* thing = find(id);
    Building* building = thing == nullptr ? nullptr : as_building(*thing);
    if (building == nullptr || !building->power_on.has_value()) {
      issue("buildingPower", "recorded powered building is unavailable: " + std::to_string(id));
    } else {
      set_power_on(*building, command.at("powerOn").as_bool());
    }
    return;
  }
  if (kind == "observation" || kind == "decisionResult" || text(command, "phase") == "decision" ||
      (kind == "job" && text(command, "phase") != "started")) return;
  const int id = command.at("pawnId").as_int();
  if (kind == "join") {
    if (find(id) == nullptr) {
      const Json& record = command.at("pawn");
      restore_pawn(record);
      restore_activity(record);
    }
    return;
  }

  Thing* thing = find(id);
  Pawn* pawn = thing == nullptr ? nullptr : as_pawn(*thing);
  if (kind == "updateRate") {
    if (pawn != nullptr) pawn->recorded_update_rate = command.at("value").as_int();
    else issue("updateRate", "recorded update rate pawn is unavailable", id);
    return;
  }
  if (kind == "skillLevel") {
    if (pawn != nullptr) {
      const std::string_view skill_name = text(command, "skill");
      const int level = integer(command, "level", -1);
      if (level >= 0) {
        for (SkillRecord& skill : pawn->skills) {
          if (skill.def != nullptr && skill.def->def_name == skill_name) {
            skill.level = level;
            break;
          }
        }
      }
    }
    return;
  }
  if (pawn == nullptr || !pawn->spawned || pawn->dead() ||
      (pawn->downed() && kind != "job" && kind != "draft" && kind != "endJob")) {
    issue("commands", "recorded command actor is unavailable", id);
    return;
  }
  if (kind == "job") {
    start_job_record(*pawn, command, false);
  } else if (kind == "draft") {
    const bool drafted = command.at("value").as_bool();
    set_drafted(world, sim.ai(), *pawn, drafted);
    if (!drafted && pawn->spawned) {
      pawn->map->pawn_destination_reservation_manager().release_all(*pawn);
    }
  } else if (kind == "fireAtWill") {
    set_fire_at_will(world, *pawn, command.at("value").as_bool());
  } else if (kind == "endJob") {
    if (pawn->ai.cur_job) end_current_job(world, sim.ai(), *pawn, JobCondition::InterruptForced, false);
  } else if (kind == "switchAmmo") {
    const ThingDef* ammo = world.pack().find<ThingDef>(text(command, "ammo"));
    if (ammo == nullptr || !combat::ce::switch_ammo(world, *pawn, *ammo)) {
      issue("commands", "recorded ammo selection declined by the simulator", id);
    }
  } else if (text(command, "source") != "brain") {
    issue("commands", "unsupported recorded command " + std::string(kind), id);
  }
  // Brain choices are reported alongside their effects. Started jobs carry
  // the actual targets and can appear after an ordered job has queued.
}

void ReplayState::apply_decision(const Json& command, bool starts_job) {
  const auto kind = text(command, "kind");
  const int id = command.at("pawnId").as_int();
  Thing* thing = find(id);
  Pawn* pawn = thing == nullptr ? nullptr : as_pawn(*thing);
  if (pawn == nullptr || !pawn->spawned || pawn->downed() || pawn->dead()) return;

  const LocalTarget first = target(command, "target");
  if (kind == "Idle" || kind == "Move" || kind == "Attack") {
    const auto intent = kind == "Idle" ? IntentKind::Idle : kind == "Move" ? IntentKind::Move : IntentKind::Attack;
    pawn->ai.intent = {intent, first, kind == "Attack" ? verb_ref(*pawn, command) : VerbRef{}};
    if (const int index = episode.team_of(pawn->id); index >= 0) {
      auto& team = episode.teams.at(static_cast<std::size_t>(index));
      auto participant = std::ranges::find(team.participants, pawn->id, &env::Participant::pawn);
      participant->intent_tick = world.tick();
      participant->controller = env::ControllerKind::Policy;
    }
  }
  if (kind == "Attack" && world.ruleset() == Ruleset::CombatExtended) {
    AimMode mode{};
    if (Thing* weapon = primary(*pawn); weapon != nullptr && parse_enum(text(command, "aimMode"), mode)) {
      combat::ce::try_set_aim_mode(*weapon, mode);
    }
  }
  if (starts_job || kind != "UseAbility") return;

  const auto usable = text(command, "usableKind");
  const LocalTarget second = target(command, "destination");
  const ThingDef* item = world.pack().find<ThingDef>(text(command, "item"));
  bool applied = false;
  if (usable == "Ability") {
    const VerbRef verb = verb_ref(*pawn, command);
    const auto* ability = combat::find_ability(*pawn, verb.ability_id);
    if (ability != nullptr && ability_cast_ported(*ability->def)) {
      applied = queue_casting_job(world, sim.ai(), *pawn, verb.ability_id, first, second) == combat::CastRefusal::None;
    }
  } else if (usable == "Pack") {
    const auto verbs = combat::available_verbs(world, *pawn);
    for (const VerbRef& ref : verbs) {
      const Thing* owner = world.find(ref.owner);
      if (ref.source != VerbSource::Apparel || owner == nullptr || item == nullptr || owner->def != item) continue;
      applied = use_pack(world, sim.ai(), *pawn, ref, first) == combat::PackRefusal::None;
      break;
    }
  } else if (usable == "Drug" && item != nullptr) {
    applied = use_drug(world, sim.ai(), *pawn, *item) == DrugRefusal::None;
  } else if (usable == "SwitchAmmo" && item != nullptr) {
    applied = combat::ce::switch_ammo(world, *pawn, *item);
  } else if (usable == "SwitchWeapon" && item != nullptr) {
    const auto carried = std::ranges::find_if(pawn->inventory, [&](const Thing* entry) { return entry->def == item; });
    if (carried != pawn->inventory.end()) {
      applied = order_switch_weapon(world, sim.ai(), *pawn, **carried) == WeaponOrderRefusal::None;
    }
  } else if (usable == "Reload") {
    if (Thing* weapon = primary(*pawn); weapon != nullptr && combat::ce::reload_job_would_start(world, *weapon)) {
      combat::ce::try_start_reload(world, *weapon);
      applied = true;
    }
  }
  if (!applied) issue("commands", "direct brain action unavailable: " + std::string(usable), id);
}

}  // namespace rwsim::tools::live_replay
