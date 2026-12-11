#pragma once

// Shared setup for the env tests on the vanilla pack: a world with the real
// StatWorkerSource (and combat's melee verb source), real health and combat,
// the player colony and a hostile pirate faction, and a listener that
// forwards the combat hooks as the game does. The map is an empty soil map of
// a size, or an arena plan materialized through scenario. Tests build an
// EpisodeView from the pawns they spawn and read features by family, row and
// field name through the schema.

#include <cmath>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "../../world/tests/world_fixture.hpp"
#include "rwsim/combat/combat.hpp"
#include "rwsim/combat/fire.hpp"
#include "rwsim/core/gen_hash.hpp"
#include "rwsim/core/ticks.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/env/observation.hpp"
#include "rwsim/scenario/arena.hpp"
#include "rwsim/scenario/rng_purposes.hpp"
#include "rwsim/stats/stat_source.hpp"
#include "rwsim/world/listener.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/thing_lifecycle.hpp"

namespace rwsim::env_test {

struct EnvListener : WorldListener {
  bool apparel_pre_absorb_damage(World& world, Pawn& pawn, DamageInfo& dinfo) override {
    return combat::pre_absorb_damage(world, pawn, dinfo);
  }
  void stun_damage_applied(World& world, Pawn& pawn, const DamageInfo& dinfo) override {
    combat::stun_damage_applied(world, pawn, dinfo);
  }
  void thing_comps_post_despawn(World& world, Thing& thing, DestroyMode mode) override {
    combat::notify_comps_post_despawn(world, thing, mode);
  }
  void thing_comps_post_destroy(World& world, Thing& thing, DestroyMode mode) override {
    combat::notify_comps_post_destroy(world, thing, mode);
  }
};

// Buffers of the schema's sizes.
struct Buffers {
  std::vector<float> features;
  std::vector<std::uint8_t> token_mask;
  std::vector<std::uint8_t> action_mask;

  explicit Buffers(const env::ObservationSchema& schema)
      : features(static_cast<std::size_t>(schema.feature_size), -7.0f),
        token_mask(static_cast<std::size_t>(schema.token_mask_size), 9),
        action_mask(static_cast<std::size_t>(schema.action_mask_size), 9) {}
  env::ObservationBuffers view() { return {features, token_mask, action_mask}; }
};

struct Scene {
  std::shared_ptr<const DataPack> pack = world_test::vanilla_pack();
  World world;
  stats::StatWorkerSource stats{world};
  combat::CombatMeleeVerbSource melee_verbs{world};
  EnvListener listener;
  Faction* colony = nullptr;
  Faction* pirates = nullptr;
  Map* map = nullptr;
  scenario::ArenaLayout layout;
  env::ObservationBuilder builder;
  Buffers buffers{env::ObservationSchema::v2()};

  // An empty soil map of the size, finalized.
  explicit Scene(IntVec2 size = {30, 20}, std::uint64_t seed = 7,
                 std::shared_ptr<const DataPack> data = world_test::vanilla_pack())
      : pack(std::move(data)), world(pack, seed) {
    init();
    map = &world.create_map(size);
    map->finalize_init();
    map->map_update();
  }
  // The plan's map with the colony defending and the pirates attacking;
  // finish() finalizes it once the pawns are spawned.
  Scene(const scenario::MapPlan& plan, std::uint64_t seed) : world(pack, seed) {
    init();
    layout = scenario::materialize_map(world, plan, {colony->id, pirates->id});
    map = &world.map();
  }
  void finish() {
    map->finalize_init();
    map->map_update();
  }

  void init() {
    world.stats = &stats;
    stats.set_melee_verb_source(&melee_verbs);
    world.listener = &listener;
    world.difficulty = &pack->get<DifficultyDef>("Medium");
    colony = &world.make_faction(&pack->get<FactionDef>("PlayerColony"), "Colony");
    pirates = &world.make_faction(&pack->get<FactionDef>("Pirate"), "Pirates");
    set_relation(*colony, *pirates, -100, FactionRelationKind::Hostile);
  }

  const ThingDef& def(std::string_view name) const { return pack->get<ThingDef>(name); }

  // A spawned 30-year-old human with Shooting and Melee at the given levels
  // and no traits, backstories, gear or genes.
  Pawn& spawn_human(const Faction* faction, Cell cell, int shooting = 8, int melee = 8) {
    const PawnKindDef& kind = pack->get<PawnKindDef>(faction == colony ? "Colonist" : "Pirate");
    Pawn& pawn = *as_pawn(make_thing(world, kind.race));
    pawn.kind_def = &kind;
    pawn.faction = faction != nullptr ? faction->id : kNoFaction;
    pawn.age_biological_ticks = static_cast<std::int64_t>(30.0 * ticks::kPerYear);
    pawn.skills.push_back(SkillRecord{&pack->get<SkillDef>("Shooting"), shooting});
    pawn.skills.push_back(SkillRecord{&pack->get<SkillDef>("Melee"), melee});
    spawn(world, pawn, cell);
    return pawn;
  }

  // Pawn_EquipmentTracker.AddEquipment without its side effects.
  Thing& equip(Pawn& pawn, std::string_view weapon, std::string_view stuff = {}) {
    Thing& thing = make_thing(world, &def(weapon), stuff.empty() ? nullptr : &def(stuff));
    pawn.equipment.push_back(&thing);
    thing.holder = &pawn;
    return thing;
  }

  Building& spawn_building(std::string_view name, Cell cell, std::string_view stuff = {}) {
    Thing& thing = make_thing(world, &def(name), stuff.empty() ? nullptr : &def(stuff));
    spawn(world, thing, cell);
    return *as_building(thing);
  }

  // One tick of the combat parts of Pawn.Tick for the pawns (stance tracker,
  // verbs, equipment), as the combat tests drive it.
  void tick(const std::vector<Pawn*>& pawns) {
    world.set_tick(world.tick() + 1);
    for (Pawn* pawn : pawns) {
      combat::pawn_tick(world, *pawn);
      combat::equipment_tick(world, *pawn);
    }
  }

  // One tick of the world's tick lists at update rate 1 (fires at
  // Fire.UpdateRateTicks), each pawn running the combat parts of Pawn.Tick
  // and its held weapons, as combat's tests drive the world.
  void tick_world() {
    world.set_tick(world.tick() + 1);
    world.tick_manager().tick(world.tick(), [&](Thing& thing) {
      if (Pawn* pawn = as_pawn(thing)) {
        combat::comps_tick(world, *pawn);
        combat::pawn_tick(world, *pawn);
        combat::equipment_tick(world, *pawn);
        combat::gear_tick(world, *pawn);
        const std::vector<Thing*> equipment = pawn->equipment;
        for (auto it = equipment.rbegin(); it != equipment.rend(); ++it) {
          if ((*it)->def->ticker_type == TickerType::Normal) combat::tick_thing(world, **it);
        }
        return;
      }
      combat::tick_thing(world, thing);
      if (thing.destroyed) return;
      ++thing.tick_delta;
      const int rate = thing.kind == ThingKind::Fire ? combat::kFireUpdateRateTicks : 1;
      if (thing.tick_delta >= rate || (world.tick() + gen::hash_offset(static_cast<int>(thing.id))) % rate == 0) {
        combat::tick_thing_interval(world, thing, thing.tick_delta);
        thing.tick_delta = 0;
      }
    });
  }

  // Builds the pawn's observation into the scene's buffers.
  void observe(const env::EpisodeView& episode, Pawn& pawn) { builder.build(world, episode, pawn, buffers.view()); }

  // A column of a row of a family, by field name.
  float feature(std::string_view family, int row, std::string_view field, int column = 0) const {
    const env::TokenFamily& f = env::ObservationSchema::v2().family(family);
    const env::FeatureField& x = f.field(field);
    return buffers.features[static_cast<std::size_t>(f.feature_offset + row * f.width + x.offset + column)];
  }
  bool row_valid(std::string_view family, int row) const {
    const env::TokenFamily& f = env::ObservationSchema::v2().family(family);
    return buffers.token_mask[static_cast<std::size_t>(f.mask_offset + row)] != 0;
  }
  int valid_rows(std::string_view family) const {
    const env::TokenFamily& f = env::ObservationSchema::v2().family(family);
    int count = 0;
    for (int row = 0; row < f.max_rows; ++row) count += row_valid(family, row) ? 1 : 0;
    return count;
  }
};

// The plan of a procedural arena of the generator and size, drawn as
// build_scenario draws it (the kArena stream at tick 0).
inline scenario::MapPlan arena_plan(scenario::ArenaGenerator generator, int size, std::uint64_t seed) {
  scenario::MapSpec spec;
  spec.generator = generator;
  spec.size = size;
  Rand rand(seed, {0, 0, rng_purpose::kArena, 0});
  return scenario::generate_arena_plan(*world_test::vanilla_pack(), spec, rand);
}

// A team of the pawns with the role and seat, every pawn under the policy.
inline env::Team team_of(std::string name, env::TeamRole role, env::Seat seat, const std::vector<Pawn*>& pawns) {
  env::Team team;
  team.name = std::move(name);
  team.role = role;
  team.seat = seat;
  for (const Pawn* pawn : pawns) {
    env::Participant participant;
    participant.pawn = pawn->id;
    participant.controller = env::ControllerKind::Policy;
    team.participants.push_back(participant);
  }
  return team;
}

// A skirmish of two policy teams.
inline env::EpisodeView skirmish(const std::vector<Pawn*>& west, const std::vector<Pawn*>& east) {
  env::EpisodeView episode;
  episode.teams.push_back(team_of("west", env::TeamRole::Skirmisher, env::Seat::Colonist, west));
  episode.teams.push_back(team_of("east", env::TeamRole::Skirmisher, env::Seat::Raider, east));
  return episode;
}

// The row of a thing in the builder's enemy list, -1 when absent.
inline int enemy_row(const env::ObservationBuilder& builder, const Thing& thing) {
  const auto& enemies = builder.context().enemies;
  for (std::size_t i = 0; i < enemies.size(); ++i) {
    if (enemies[i] == &thing) return static_cast<int>(i);
  }
  return -1;
}

// The structure row of a thing, -1 when absent.
inline int structure_row(const env::ObservationBuilder& builder, const Thing& thing) {
  const auto& structures = builder.targets().structures;
  for (int i = 0; i < builder.targets().structure_rows(); ++i) {
    if (structures[static_cast<std::size_t>(i)].thing == &thing) return i;
  }
  return -1;
}

inline bool all_finite(const std::vector<float>& values) {
  for (const float v : values) {
    if (!std::isfinite(v)) return false;
  }
  return true;
}

}  // namespace rwsim::env_test
