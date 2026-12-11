#pragma once

// Shared setup for the Combat Extended combat tests: the vanilla pack with
// the Combat Extended overlay (data/packs/mods/combat_extended.json, built by
// scripts/check.sh), loaded once per test program, and a scene on it like
// combat_fixture.hpp's Scene: the real stats, health and melee verbs, a
// daylight soil map 40 cells wide, the player colony and hostile pirates. A
// World made with the set runs the Combat Extended ruleset.

#include <cstdint>
#include <filesystem>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "combat_fixture.hpp"
#include "rwsim/combat/ability.hpp"
#include "rwsim/combat/ce_ammo.hpp"
#include "rwsim/combat/ce_projectile.hpp"
#include "rwsim/combat/ce_shooting.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/job_defs.hpp"
#include "rwsim/test/test.hpp"

namespace rwsim::combat_test {

inline std::shared_ptr<const DataPack> ce_pack() {
  static const std::shared_ptr<const DataPack> pack = [] {
    const std::string vanilla = test::source_path("data/packs/vanilla.json");
    const std::string overlay = test::source_path("data/packs/mods/combat_extended.json");
    for (const std::string& path : {vanilla, overlay}) {
      if (!std::filesystem::exists(path)) {
        throw std::runtime_error(path + " is missing: run RWSIM_JOBS=2 scripts/check.sh, which builds the packs "
                                        "before the tests");
      }
    }
    const std::vector<std::string> mods{"mods/combat_extended.json"};
    return DataPack::load_set(vanilla, mods);
  }();
  return pack;
}

struct CeScene {
  std::shared_ptr<const DataPack> pack = ce_pack();
  World world;
  stats::StatWorkerSource stats{world};
  combat::CombatMeleeVerbSource melee_verbs{world};
  CombatListener listener;
  Faction* colony = nullptr;
  Faction* pirates = nullptr;
  Map* map = nullptr;

  explicit CeScene(IntVec2 size = {40, 20}, std::uint64_t seed = 7) : world(pack, seed) {
    world.stats = &stats;
    stats.set_melee_verb_source(&melee_verbs);
    world.listener = &listener;
    colony = &world.make_faction(&pack->get<FactionDef>("PlayerColony"), "Colony");
    pirates = &world.make_faction(&pack->get<FactionDef>("Pirate"), "Pirates");
    set_relation(*colony, *pirates, -100, FactionRelationKind::Hostile);
    map = &world.create_map(size);
    map->finalize_init();
    map->map_update();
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

  // The weapon equipped as Pawn_EquipmentTracker.AddEquipment gives it
  // (Notify_EquipmentAdded sets its verbs' caster, CompAmmoUser.Wielder), and
  // a gun with CompAmmoUser loaded as the generator loads one: a full
  // magazine of its selected round (CompAmmoUser.ResetAmmoCount).
  Thing& arm(Pawn& pawn, std::string_view weapon, std::string_view stuff = {}) {
    Thing& thing = equip(pawn, weapon, stuff);
    combat::notify_equipped(pawn, thing);
    if (combat::ce::has_ammo_user(thing)) combat::ce::reset_ammo_count(world, thing);
    return thing;
  }

  Building& spawn_building(std::string_view name, Cell cell, std::string_view stuff = {},
                           const Faction* faction = nullptr) {
    Thing& thing = make_thing(world, &def(name), stuff.empty() ? nullptr : &def(stuff));
    thing.faction = faction != nullptr ? faction->id : kNoFaction;
    spawn(world, thing, cell);
    return *as_building(thing);
  }

  // The pawn's current job of the def, as a job driver holds it (crouching
  // reads the job's JobDefExtensionCE).
  void set_job(Pawn& pawn, std::string_view job_def) {
    pawn.ai.cur_job.emplace();
    pawn.ai.cur_job->def = &pack->get<JobDef>(job_def);
  }

  // The verb of the pawn's primary weapon, synced onto the pawn.
  VerbRef weapon_verb(Pawn& pawn) {
    const std::vector<VerbRef> verbs = combat::available_verbs(world, pawn);
    for (const VerbRef ref : verbs) {
      if (ref.source == VerbSource::Equipment) return ref;
    }
    throw std::logic_error("the pawn has no weapon verb");
  }

  // One tick of the world's tick lists, each thing through the combat parts
  // of its Thing.DoTick as combat_fixture.hpp's Scene drives them; a
  // ProjectileCE ticks its flight (TickerType Normal).
  void tick_world() {
    world.set_tick(world.tick() + 1);
    world.tick_manager().tick(world.tick(), [&](Thing& thing) {
      if (Pawn* pawn = as_pawn(thing)) {
        combat::comps_tick(world, *pawn);
        combat::pawn_tick(world, *pawn);
        combat::equipment_tick(world, *pawn);
        combat::gear_tick(world, *pawn);
        return;
      }
      combat::tick_thing(world, thing);
    });
  }
  void tick_world(int ticks) {
    for (int i = 0; i < ticks; ++i) tick_world();
  }

  // The Combat Extended projectiles the world has made, live or not, in
  // creation order.
  std::vector<Thing*> ce_projectiles() {
    std::vector<Thing*> result;
    for (const auto& thing : world.things()) {
      if (thing->projectile_ce.has_value()) result.push_back(thing.get());
    }
    return result;
  }
};

}  // namespace rwsim::combat_test
