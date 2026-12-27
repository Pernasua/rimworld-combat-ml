#include "rwsim/world/hostility.hpp"

#include <optional>
#include <stdexcept>
#include <string>

#include "rwsim/data/faction_defs.hpp"
#include "rwsim/data/job_defs.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/pawn_kind_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/world/attack_targets_cache.hpp"
#include "rwsim/world/faction.hpp"
#include "rwsim/world/invisibility.hpp"
#include "rwsim/world/listener.hpp"
#include "rwsim/world/mannable.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/mech_power_cell.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/thing_class.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim {

namespace {

const Faction* faction_of(const World& world, FactionId id) { return world.find_faction(id); }

const FactionDef& def_of(const Faction& faction) {
  if (faction.def == nullptr) throw std::logic_error("faction " + faction.name + " has no def");
  return *faction.def;
}

// `thing is Building_Turret` and `thing is Hive`: both derive from Building.
bool is_turret(const Thing& thing) { return as_building(thing) != nullptr && is_a(thing, "Building_Turret"); }

bool is_hive(const Thing& thing) { return as_building(thing) != nullptr && is_a(thing, "Hive"); }

const std::string& mental_state_class(const Pawn& pawn) { return pawn.mental_state_def()->state_class; }

// The first rules of GenHostility.HostileTo(Thing, Thing), which answer the
// same for either order: a destroyed or identical pair, a hostileToAll pawn
// kind on either side, and a trait of either pawn that disables hostility from
// the other. Empty when none of them decides.
std::optional<bool> symmetric_hostility(const World& world, const Thing& a, const Thing& b) {
  if (a.destroyed || b.destroyed || &a == &b) return false;
  const Pawn* pawn_a = as_pawn(a);
  const Pawn* pawn_b = as_pawn(b);
  if ((pawn_a != nullptr && kind_def_of(*pawn_a).hostile_to_all) ||
      (pawn_b != nullptr && kind_def_of(*pawn_b).hostile_to_all)) {
    return true;
  }
  if (pawn_a != nullptr && pawn_b != nullptr &&
      (traits_disable_hostility_from(world, *pawn_a, *pawn_b) ||
       traits_disable_hostility_from(world, *pawn_b, *pawn_a))) {
    return false;
  }
  return std::nullopt;
}

bool in_sourceless_warcall(const World& world, const Pawn& pawn) {
  return pawn.in_mental_state() && mental_state_class(pawn) == "MentalState_BerserkWarcall" &&
         faction_of(world, pawn.ai.mind.mental_state->source_faction) == nullptr;
}

// GenHostility.GetPreyOfMyFaction: the live pawn of the faction that the
// predator's unfinished PredatorHunt job targets.
const Pawn* prey_of_faction(const Pawn& predator, FactionId faction) {
  const JobDef* job = cur_job_def(predator);
  if (job == nullptr || job->def_name != "PredatorHunt" || predator.ai.driver.ended) return nullptr;
  const Thing* target = predator.ai.cur_job->target_a.thing;
  const Pawn* prey = target != nullptr ? as_pawn(*target) : nullptr;
  if (prey == nullptr || prey->dead() || prey->faction != faction) return nullptr;
  return prey;
}

// GenHostility.IsPredatorHostileTo(Pawn, Pawn): the pawn's faction remembers
// the predator, or the predator hunts a member of it within 12 cells.
bool predator_hostile_to(const World& world, const Pawn& predator, const Pawn& to_pawn) {
  const Faction* faction = faction_of(world, to_pawn.faction);
  if (faction == nullptr) return false;
  if (has_predator_recently_attacked_anyone(*faction, predator)) return true;
  const Pawn* prey = prey_of_faction(predator, faction->id);
  return prey != nullptr && predator.position.in_hor_dist_of(prey->position, 12.0f);
}

// GenHostility.IsPredatorHostileTo(Pawn, Faction): as for a pawn, at any distance.
bool predator_hostile_to(const Pawn& predator, const Faction& faction) {
  return has_predator_recently_attacked_anyone(faction, predator) || prey_of_faction(predator, faction.id) != nullptr;
}

}  // namespace

// The disableHostilityFromAnimalType half is under "Deferred (world)".
bool traits_disable_hostility_from(const World& world, const Pawn& pawn, const Pawn& other) {
  if (pawn.traits.empty()) return false;
  const Faction* other_faction = faction_of(world, other.faction);
  if (other_faction == nullptr) return false;
  for (const TraitRecord& trait : pawn.traits) {
    if (!trait.suppressed && trait.def->disable_hostility_from_faction == other_faction->def) return true;
  }
  return false;
}

bool force_hostile_to(const World& world, const Pawn& pawn, const Faction& faction) {
  if (!pawn.in_mental_state()) return false;
  const std::string& state = mental_state_class(pawn);
  if (state == "MentalState_Berserk" || state == "MentalState_CocoonDisturbed") return true;
  if (state == "MentalState_BerserkWarcall") {
    return hostile_to(&faction, faction_of(world, pawn.ai.mind.mental_state->source_faction));
  }
  if (state == "MentalState_Manhunter") {
    // Faction.OfEntities (Anomaly is active) and Faction.OfMechanoids are the
    // factions whose defs are Entities and Mechanoid.
    const FactionDef& def = def_of(faction);
    if (def.def_name == "Entities") return true;
    if (!def.humanlike_faction) return def.def_name == "Mechanoid";
    return true;
  }
  return false;
}

bool force_hostile_to(const World& world, const Pawn& pawn, const Thing& other) {
  if (!pawn.in_mental_state()) return false;
  const std::string& state = mental_state_class(pawn);
  if (state == "MentalState_Berserk") return true;
  if (state == "MentalState_CocoonDisturbed") {
    if (const Pawn* other_pawn = as_pawn(other)) {
      const RaceProperties& race = race_props(*other_pawn);
      if (race.insect()) return false;
      if (race.animal() && (roamer(*other_pawn) || other_pawn->faction == kNoFaction)) return false;
    }
    return true;
  }
  if (state == "MentalState_BerserkWarcall") {
    const Faction* source = faction_of(world, pawn.ai.mind.mental_state->source_faction);
    if (source != nullptr) return hostile_to(world, other, source);
    // MentalState_BerserkWarcall.ForceHostileTo(Thing) without a source asks
    // GenHostility.HostileTo(other, pawn). Its order-free first rules can
    // decide, and then the other pawn's own mental state; past those it asks
    // this rule again and recurses without end in the game (also when the
    // other pawn is in a warcall without a source), which the sim reports.
    if (const std::optional<bool> decided = symmetric_hostility(world, other, pawn)) return *decided;
    const Pawn* other_pawn = as_pawn(other);
    if (other_pawn != nullptr && !in_sourceless_warcall(world, *other_pawn) &&
        force_hostile_to(world, *other_pawn, pawn)) {
      return true;
    }
    throw std::logic_error("pawn " + std::to_string(pawn.id) + " is in a berserk warcall without a source faction");
  }
  if (state == "MentalState_Manhunter") {
    const Pawn* other_pawn = as_pawn(other);
    if (other_pawn != nullptr && roamer(*other_pawn)) return false;
    const Faction* other_faction = faction_of(world, other.faction);
    if (other_faction == nullptr) return other_pawn != nullptr && humanlike(*other_pawn);
    return force_hostile_to(world, pawn, *other_faction);
  }
  return false;
}

bool hostile_to(const World& world, const Thing& a, const Thing& b) {
  // GenHostility.HostileTo(Thing, Thing). The rules that need state the sim
  // does not model are under "Deferred (world)" in docs/ARCHITECTURE.md.
  if (const std::optional<bool> decided = symmetric_hostility(world, a, b)) return *decided;
  const Pawn* pawn_a = as_pawn(a);
  const Pawn* pawn_b = as_pawn(b);
  const Faction* faction_a = faction_of(world, a.faction);
  const Faction* faction_b = faction_of(world, b.faction);
  if ((pawn_a != nullptr && force_hostile_to(world, *pawn_a, b)) ||
      (pawn_b != nullptr && force_hostile_to(world, *pawn_b, a))) {
    return true;
  }
  if (pawn_a != nullptr && pawn_b != nullptr &&
      (predator_hostile_to(world, *pawn_a, *pawn_b) || predator_hostile_to(world, *pawn_b, *pawn_a))) {
    return true;
  }
  if ((faction_a != nullptr && pawn_b != nullptr && pawn_b->host_faction == a.faction) ||
      (faction_b != nullptr && pawn_a != nullptr && pawn_a->host_faction == b.faction)) {
    return false;
  }
  if (pawn_a != nullptr && pawn_b != nullptr) {
    if (pawn_a->is_prisoner() && pawn_b->is_prisoner()) return false;
    if (pawn_a->is_slave() && pawn_b->is_slave()) return false;
    if ((pawn_a->is_prisoner() && pawn_a->host_faction == pawn_b->host_faction) ||
        (pawn_b->is_prisoner() && pawn_b->host_faction == pawn_a->host_faction)) {
      return false;
    }
    const Faction* host_a = faction_of(world, pawn_a->host_faction);
    const Faction* host_b = faction_of(world, pawn_b->host_faction);
    if ((host_a != nullptr && faction_b != nullptr && !hostile_to(host_a, faction_b)) ||
        (host_b != nullptr && faction_a != nullptr && !hostile_to(host_b, faction_a))) {
      return false;
    }
    if (threat_disabled_because_non_aggressive_roamer(world, *pawn_a, pawn_b) ||
        threat_disabled_because_non_aggressive_roamer(world, *pawn_b, pawn_a)) {
      return false;
    }
  }
  if ((pawn_a != nullptr && faction_a == nullptr && humanlike(*pawn_a) && faction_b != nullptr &&
       def_of(*faction_b).hostile_to_factionless_humanlikes) ||
      (pawn_b != nullptr && faction_b == nullptr && humanlike(*pawn_b) && faction_a != nullptr &&
       def_of(*faction_a).hostile_to_factionless_humanlikes)) {
    return true;
  }
  // A turret and a psychologically invisible pawn are not hostile to each
  // other, so no turret targets the pawn.
  if ((pawn_a != nullptr && is_turret(b) && is_psychologically_invisible(world, *pawn_a)) ||
      (pawn_b != nullptr && is_turret(a) && is_psychologically_invisible(world, *pawn_b))) {
    return false;
  }
  if (faction_a == nullptr || faction_b == nullptr) return false;
  return hostile_to(faction_a, faction_b);
}

bool hostile_to(const World& world, const Thing& thing, const Faction* faction) {
  // GenHostility.HostileTo(Thing, Faction); its rules that need state the sim
  // does not model are listed with the thing pair's.
  if (thing.destroyed || faction == nullptr) return false;
  const Faction* own = faction_of(world, thing.faction);
  if (const Pawn* pawn = as_pawn(thing)) {
    if (force_hostile_to(world, *pawn, *faction)) return true;
    if (predator_hostile_to(*pawn, *faction)) return true;
    if (pawn->host_faction == faction->id) return false;
    const Faction* host = faction_of(world, pawn->host_faction);
    if (host != nullptr && !hostile_to(host, faction)) return false;
    if (kind_def_of(*pawn).hostile_to_all) return true;
    if (def_of(*faction).hostile_to_factionless_humanlikes && own == nullptr && humanlike(*pawn)) return true;
  }
  if (own == nullptr) return false;
  return hostile_to(own, faction);
}

bool machines_like(const World& world, const Faction* machine_faction, const Pawn& pawn) {
  const Faction* own = faction_of(world, pawn.faction);
  const FactionId machine_id = machine_faction != nullptr ? machine_faction->id : kNoFaction;
  if (own == nullptr && non_humanlike_or_wild_man(pawn) && (pawn.host_faction != machine_id || pawn.is_prisoner())) {
    return false;
  }
  if (pawn.is_prisoner() && pawn.host_faction == machine_id) return false;
  // Faction.HostileTo(null) is false.
  if (own != nullptr && hostile_to(own, machine_faction)) return false;
  return true;
}

// IAttackTarget: Pawn and the Building classes that declare it (Building_Turret, Hive).
bool is_attack_target(const Thing& thing) {
  if (as_pawn(thing) != nullptr) return true;
  return as_building(thing) != nullptr && implements(thing, ThingInterface::kAttackTarget);
}

// IAttackTargetSearcher: Pawn and Building_Turret.
bool is_attack_target_searcher(const Thing& thing) { return as_pawn(thing) != nullptr || is_turret(thing); }

bool threat_disabled_because_non_aggressive_roamer(const World& world, const Pawn& pawn, const Pawn* other) {
  // Pawn.ThreatDisabledBecauseNonAggressiveRoamer; the other pawn's lord toil
  // rule (LordToil.AllowAggressiveTargetingOfRoamers) is under "Deferred (world)".
  const Faction* own = faction_of(world, pawn.faction);
  if (!roamer(pawn) || own == nullptr || !is_player(*own)) return false;
  if (in_aggro_mental_state(pawn) || is_fighting(pawn) || world.tick() < pawn.ai.mind.last_engage_target_tick + 360) {
    return false;
  }
  return true;
}

bool crawling_attacker(const World& world, const Pawn& pawn) {
  return pawn.downed() && can_attack_while_crawling(pawn) && pawn.ai.cur_job &&
         pawn.ai.cur_job->def->is_crawling_if_downed && world.listener != nullptr &&
         world.listener->pawn_can_crawl(world, pawn);
}

bool attack_target_available(const World& world, const Thing& target) {
  if (target.destroyed || !target.spawned) return false;
  const Pawn* pawn = as_pawn(target);
  return !pawn || (!pawn->dead() && (!pawn->downed() || !threat_disabled(world, *pawn, nullptr)));
}

bool threat_disabled(const World& world, const Thing& target, const Pawn* disabled_for) {
  if (const Pawn* pawn = as_pawn(target)) {
    // Pawn.ThreatDisabled; the rules it needs state for that the sim does not
    // model are under "Deferred (world)" in docs/ARCHITECTURE.md.
    if (!pawn->spawned) return true;
    if (pawn->ai.mind.duty.has_value() && pawn->ai.mind.duty->def->threat_disabled) return true;
    if (!pawn->ai.mind.active) return true;
    if (pawn->downed() && !crawling_attacker(world, *pawn)) return true;
    if (is_psychologically_invisible(world, *pawn)) return true;
    if (threat_disabled_because_non_aggressive_roamer(world, *pawn, disabled_for)) return true;
    if (disabled_for != nullptr && threat_disabled_because_non_aggressive_roamer(world, *disabled_for, pawn)) {
      return true;
    }
    return false;
  }
  if (is_turret(target)) {
    // Building_Turret.ThreatDisabled; only Building_TurretFoam.IsEverThreat is
    // false. Its dormancy, initiation and hacking rules are under "Deferred
    // (world)" in docs/ARCHITECTURE.md.
    const Building& turret = *as_building(target);
    if (is_a(turret, "Building_TurretFoam")) return true;
    if (turret.power_on.has_value() && !*turret.power_on) return true;
    if (turret.mannable.has_value() && !manned_now(world, turret)) return true;
    if (mech_power_cell_depleted(turret)) return true;
    return false;
  }
  if (is_hive(target)) {
    // Hive.ThreatDisabled; its CompCanBeDormant rule is under "Deferred (world)".
    return !target.spawned;
  }
  throw std::logic_error("thing " + std::to_string(target.id) + " is not an attack target");
}

bool is_potential_threat(const World& world, const Thing& target) {
  // GenHostility.IsPotentialThreat; the rules it leaves out are under
  // "Deferred (world)" in docs/ARCHITECTURE.md.
  if (!is_attack_target_searcher(target)) return false;
  if (threat_disabled(world, target, nullptr)) return false;
  if (const Pawn* pawn = as_pawn(target)) {
    const MentalStateDef* state = pawn->mental_state_def();
    if ((state != nullptr && state->def_name == "PanicFlee") || pawn->is_prisoner()) return false;
  }
  return true;
}

bool is_active_threat_to(const World& world, const Thing& target, const Faction& faction) {
  // GenHostility.IsActiveThreatTo with ignoreHives; fog and the
  // LordJob_DefendAndExpandHive exclusion are under "Deferred (world)".
  if (!hostile_to(world, target, &faction)) return false;
  return is_potential_threat(world, target);
}

bool is_active_threat_to_player(const World& world, const Thing& target) {
  const Faction* player = world.player_faction();
  if (player == nullptr) throw std::logic_error("IsActiveThreatToPlayer needs a player faction");
  return is_active_threat_to(world, target, *player);
}

bool any_hostile_active_threat_to(const Map& map, const Faction& faction, Thing*& threat) {
  const World& world = map.world();
  for (Thing* target : map.attack_targets_cache().targets_hostile_to_faction(faction.id)) {
    if (is_active_threat_to(world, *target, faction)) {
      threat = target;
      return true;
    }
  }
  threat = nullptr;
  return false;
}

bool any_hostile_active_threat_to(const Map& map, const Faction& faction) {
  Thing* threat = nullptr;
  return any_hostile_active_threat_to(map, faction, threat);
}

bool any_hostile_active_threat_to_player(const Map& map) {
  const Faction* player = map.world().player_faction();
  if (player == nullptr) throw std::logic_error("AnyHostileActiveThreatToPlayer needs a player faction");
  return any_hostile_active_threat_to(map, *player);
}

}  // namespace rwsim
