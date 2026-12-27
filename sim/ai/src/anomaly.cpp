#include "rwsim/ai/anomaly.hpp"

#include "rwsim/combat/combat.hpp"
#include "rwsim/core/gen_hash.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/body_defs.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/faction_defs.hpp"
#include "rwsim/data/hediff_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/sight/gen_sight.hpp"
#include "rwsim/world/faction.hpp"
#include "rwsim/world/glow_grid.hpp"
#include "rwsim/world/invisibility.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/map_pawns.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim {
namespace {

// HediffComp_Invisibility uses separate timestamps to start the fade in each direction.
void reveal(World& world, Pawn& pawn) {
  if (!invisibility_should_be_visible(pawn)) pawn.health.invisibility.last_became_visible_tick = world.tick();
}

void hide(World& world, Pawn& pawn) {
  if (invisibility_should_be_visible(pawn)) pawn.health.invisibility.last_became_invisible_tick = world.tick();
}

bool can_detect(World& world, const Pawn& observer, const Pawn& target, float radius) {
  if (!observer.position.in_hor_dist_of(target.position, radius)) return false;
  return gen_sight::line_of_sight_to_thing(observer.position, target, world.map());
}

// CompSightstealer.CheckDetected and GetPawnSightRadius.
void check_sightstealer(World& world, Pawn& pawn) {
  int& detected = pawn.ai.mind.sightstealer_last_detected;
  if (world.tick() <= detected + 1200 || !gen::is_hash_interval_tick(world.tick(), pawn.id, 7)) return;
  const auto& sight = world.pack().get<PawnCapacityDef>("Sight");
  for (const Pawn* other : world.map().map_pawns().all_pawns_spawned()) {
    if (other == &pawn || other->downed() || race_props(*other).animal() || !combat::awake(world, *other)) continue;
    const Faction* faction = world.find_faction(other->faction);
    if (faction && faction->def->def_name == "Entities") continue;
    float radius = 14.0f * health::capacity_level(world, *other, sight);
    if (!genes_ignore_darkness(*other)) {
      radius *= mathf::lerp(0.33f, 1.0f, world.map().glow_grid().ground_glow_at(pawn.position));
    }
    if (!can_detect(world, *other, pawn, radius)) continue;
    reveal(world, pawn);
    detected = world.tick();
    return;
  }
  hide(world, pawn);
}

// CompRevenant.CheckIfSeen. The attack driver reveals the revenant farther away.
void check_revenant(World& world, Pawn& pawn) {
  auto& mind = pawn.ai.mind;
  if (mind.hide_after_tick >= 0 && world.tick() > mind.hide_after_tick) {
    hide(world, pawn);
    mind.hide_after_tick = -1;
  }
  if (mind.revenant_state == MindState::RevenantState::Attack ||
      !gen::is_hash_interval_tick(world.tick(), pawn.id, 90)) return;
  const auto& sight = world.pack().get<PawnCapacityDef>("Sight");
  for (const auto* colonist : world.map().map_pawns().free_colonists_spawned()) {
    if (health::capable_of(world, *colonist, sight) && can_detect(world, *colonist, pawn, 8.9f)) {
      reveal(world, pawn);
      mind.hide_after_tick = world.tick() + 140;
      return;
    }
  }
}

}  // namespace

void entity_tick(World& world, Pawn& pawn) {
  if (pawn.def->def_name == "Sightstealer" && !is_shambler(pawn)) check_sightstealer(world, pawn);
  if (pawn.def->def_name == "Revenant") check_revenant(world, pawn);
}

void sightstealer_used_verb(World& world, Pawn& pawn) {
  if (pawn.def->def_name != "Sightstealer" || is_shambler(pawn)) return;
  reveal(world, pawn);
  pawn.ai.mind.sightstealer_last_detected = world.tick();
}

// CompRevenant.ClearVictims. Killing one revenant must not cure another's victims.
void release_revenant_victims(World& world, Pawn& pawn) {
  if (pawn.def->def_name != "Revenant") return;
  for (Pawn* victim : world.pawns()) {
    if (victim->ai.mind.hypnotized_by != &pawn) continue;
    victim->ai.mind.hypnotized_by = nullptr;
    const auto& hypnosis = world.pack().get<HediffDef>("RevenantHypnosis");
    if (const auto* hediff = health::first_hediff_of_def(*victim, hypnosis)) {
      health::remove_hediff(world, *victim, hediff->load_id);
    }
  }
}

}  // namespace rwsim
