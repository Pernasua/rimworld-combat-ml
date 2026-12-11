#pragma once

// Helpers for the tests that build scenarios into a Simulation and run them:
// the library and the map-file raids, a tap that counts the shots, and the
// checks of reach, mirroring and range over a built fight.

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "arena_fixture.hpp"
#include "rwsim/combat/turret.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/game/simulation.hpp"
#include "rwsim/scenario/scenario.hpp"
#include "rwsim/scenario/soak.hpp"
#include "rwsim/sight/gen_sight.hpp"
#include "rwsim/world/edifice_grid.hpp"
#include "rwsim/world/hostility.hpp"
#include "rwsim/world/listener.hpp"
#include "rwsim/world/roof_grid.hpp"
#include "rwsim/world/terrain_grid.hpp"

namespace rwsim::scenario_test {

inline scenario::ScenarioSpec library_spec(std::string_view name) {
  return scenario::load_scenario_file(test::source_path("data/scenarios/" + std::string(name) + ".json"),
                                      *vanilla_pack());
}

inline scenario::ScenarioSpec map_file_raid(std::string_view map_file, int transform) {
  return scenario::map_file_raid(*vanilla_pack(), map_file, transform);
}

inline scenario::BuiltScenario build(const scenario::ScenarioSpec& spec, std::uint64_t seed) {
  return scenario::make_simulation(vanilla_pack(), spec, seed, data_dir());
}

inline Pawn& pawn_of(game::Simulation& sim, ThingId id) { return *as_pawn(*sim.world().find(id)); }

// Shots: projectile launches (pawns and turrets) and pawn verb casts at a
// pawn (ranged or melee), through the Simulation's tap.
struct ShotTap : WorldListener {
  int projectiles = 0;
  int casts_at_pawns = 0;
  int first_shot_tick = -1;

  void thing_spawned(World& world, Thing& thing) override {
    if (thing.kind == ThingKind::Projectile) note(world, projectiles);
  }
  void attacked_target(World& world, Pawn&, const LocalTarget& target) override {
    if (target.thing != nullptr && target.thing->kind == ThingKind::Pawn) note(world, casts_at_pawns);
  }
  int shots() const { return projectiles + casts_at_pawns; }

 private:
  void note(const World& world, int& count) {
    ++count;
    if (first_shot_tick < 0) first_shot_tick = world.tick();
  }
};

inline bool fighting(const Pawn& pawn) { return pawn.spawned && !pawn.dead() && !pawn.downed(); }

// Whether a shooter could fire at a hostile pawn: a standing pawn within its
// primary ranged weapon's range with a line of sight, or adjacent for a
// melee pawn; an active turret within its range with a line of sight. Reads
// only (no verb is made or chosen).
inline bool any_hostile_in_range(game::Simulation& sim, const scenario::ScenarioInstance& instance) {
  World& world = sim.world();
  const Map& map = world.map();
  std::vector<const Pawn*> targets;
  for (const ThingId id : instance.pawns()) {
    const Pawn& pawn = pawn_of(sim, id);
    if (fighting(pawn)) targets.push_back(&pawn);
  }
  const auto in_sight = [&](const Thing& shooter, const Pawn& target, float range) {
    return shooter.position.in_hor_dist_of(target.position, range) &&
           gen_sight::line_of_sight_to_thing(shooter.position, target, map);
  };
  for (const Pawn* shooter : targets) {
    const Thing* weapon = primary(*shooter);
    const bool ranged = weapon != nullptr && weapon->def->is_ranged_weapon();
    const float range = ranged ? weapon->def->verbs.front().range : 1.5f;
    for (const Pawn* target : targets) {
      if (hostile_to(world, *shooter, *target) && in_sight(*shooter, *target, range)) return true;
    }
  }
  for (const auto& thing : world.things()) {
    const Building* turret = thing->spawned ? as_building(*thing) : nullptr;
    if (turret == nullptr || !turret->turret.has_value() || !combat::turret_active(world, *turret)) continue;
    const float range = combat::turret_effective_range(world, *turret);
    for (const Pawn* target : targets) {
      if (hostile_to(world, *turret, *target) && in_sight(*turret, *target, range)) return true;
    }
  }
  return false;
}

// Every hostile pair of the fight reaches each other through doors (bashable
// or open): a PassDoors flood from each pawn covers every hostile pawn's cell.
inline bool hostile_pairs_reach(game::Simulation& sim, const scenario::ScenarioInstance& instance,
                                std::string& failure) {
  World& world = sim.world();
  const Map& map = world.map();
  for (const ThingId a : instance.pawns()) {
    const Pawn& from = pawn_of(sim, a);
    const std::vector<bool> reached = flood(map, {from.position}, TraverseMode::PassDoors);
    for (const ThingId b : instance.pawns()) {
      const Pawn& to = pawn_of(sim, b);
      if (!hostile_to(world, from, to)) continue;
      if (!all_reached(map, reached, {to.position})) {
        failure = "pawn " + std::to_string(a) + " does not reach pawn " + std::to_string(b);
        return false;
      }
    }
  }
  return true;
}

// The edifice (def and stuff), terrain and roof of every cell equal those of
// its reflection across the vertical midline.
inline bool map_mirrored(const Map& map) {
  const IntVec2 size = map.size();
  for (const Cell c : CellRect::whole_map(size).cells()) {
    const Cell m(size.x - 1 - c.x, c.z);
    const Building* a = map.edifice_grid()[c];
    const Building* b = map.edifice_grid()[m];
    if ((a == nullptr) != (b == nullptr)) return false;
    if (a != nullptr && (a->def != b->def || a->stuff != b->stuff)) return false;
    if (map.terrain_grid().terrain_at(c) != map.terrain_grid().terrain_at(m)) return false;
    if (map.roof_grid().roof_at(c) != map.roof_grid().roof_at(m)) return false;
  }
  return true;
}

}  // namespace rwsim::scenario_test
