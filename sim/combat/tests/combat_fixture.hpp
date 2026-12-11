#pragma once

// Shared setup for the combat tests on the vanilla pack: a world whose stats
// are the real StatWorkerSource (with combat's melee verb source), real
// health, a daylight soil map, the player colony and a hostile pirate
// faction, and a listener that records the combat hooks. Pawns are 30-year-old
// humans of a kind with the given skills; the tests drive the pawn and thing
// ticks in Pawn.Tick's order themselves (game owns the real loop).

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "../../world/tests/world_fixture.hpp"
#include "rwsim/combat/apparel_verbs.hpp"
#include "rwsim/combat/ce_ammo.hpp"
#include "rwsim/combat/combat.hpp"
#include "rwsim/combat/explosion.hpp"
#include "rwsim/combat/explosive.hpp"
#include "rwsim/combat/fire.hpp"
#include "rwsim/combat/projectile.hpp"
#include "rwsim/combat/rng_purposes.hpp"
#include "rwsim/core/gen_hash.hpp"
#include "rwsim/core/ticks.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/stats/stat_source.hpp"
#include "rwsim/world/listener.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/terrain_grid.hpp"
#include "rwsim/world/thing_lifecycle.hpp"

namespace rwsim::combat_test {

// The combat hooks in arrival order, with the hooks game forwards to combat
// (the shield and stun steps of Pawn_HealthTracker.PreApplyDamage and the
// comps' PostDeSpawn and PostDestroy) forwarded as game does.
struct CombatListener : WorldListener {
  std::vector<std::string> events;
  std::vector<ThingId> spawned_projectiles;
  // dangerous_exploder_about_to_explode as (pawn, exploder) and
  // explosion_notified and jobs_stop_all as pawns, in arrival order.
  std::vector<std::pair<ThingId, ThingId>> exploder_warnings;
  std::vector<ThingId> explosion_notified_pawns;
  std::vector<ThingId> jobs_stopped;
  int stance_changes = 0;
  // melee_blow as (attacker, target, result), beam_shot as (caster, source,
  // hit) and explosion_cell_affected as (explosion, cell), in arrival order.
  struct MeleeBlow {
    ThingId attacker = kNoThing;
    ThingId target = kNoThing;
    MeleeBlowResult result = MeleeBlowResult::Hit;
    friend bool operator==(const MeleeBlow&, const MeleeBlow&) = default;
  };
  struct BeamShot {
    ThingId caster = kNoThing;
    Cell source;
    Cell hit;
  };
  std::vector<MeleeBlow> melee_blows;
  std::vector<BeamShot> beam_shots;
  std::vector<std::pair<ThingId, Cell>> explosion_cells;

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
  void dangerous_exploder_about_to_explode(World&, Pawn& pawn, Thing& exploder) override {
    exploder_warnings.emplace_back(pawn.id, exploder.id);
  }
  void explosion_notified(World&, Pawn& pawn, const Explosion&) override {
    explosion_notified_pawns.push_back(pawn.id);
  }
  void jobs_stop_all(World&, Pawn& pawn) override { jobs_stopped.push_back(pawn.id); }

  void stance_changed(World&, Pawn&) override { ++stance_changes; }
  void engaged_target(World&, Pawn& pawn) override { events.push_back("engaged " + std::to_string(pawn.id)); }
  void attacked_target(World&, Pawn& pawn, const LocalTarget&) override {
    events.push_back("attacked " + std::to_string(pawn.id));
  }
  void melee_threat(World&, Pawn& target, Pawn& attacker) override {
    events.push_back("melee_threat " + std::to_string(target.id) + " by " + std::to_string(attacker.id));
  }
  void melee_blow(World&, Pawn& attacker, Thing& target, MeleeBlowResult result) override {
    melee_blows.push_back({attacker.id, target.id, result});
  }
  void beam_shot(World&, Thing& caster, const LocalTarget&, Cell source, Cell hit) override {
    beam_shots.push_back({caster.id, source, hit});
  }
  void explosion_cell_affected(World&, Explosion& explosion, Cell cell) override {
    explosion_cells.emplace_back(explosion.id, cell);
  }
  void impact_clamor(World&, Thing& projectile) override {
    events.push_back("impact_clamor " + std::to_string(projectile.id));
  }
  void thing_spawned(World&, Thing& thing) override {
    if (thing.kind == ThingKind::Projectile) spawned_projectiles.push_back(thing.id);
  }
  void thing_despawned(World&, Thing& thing) override {
    events.push_back("despawned " + std::to_string(thing.id));
  }

  // Combat Extended's ammunition: the inventory and turret steps run as the
  // game's listener runs them, and the jobs the comps start are recorded as
  // their pawns (the scene has no ai to run them).
  std::vector<ThingId> reload_jobs;
  std::vector<ThingId> equip_jobs;
  void ce_start_reload_job(World&, Pawn& pawn, Thing&) override { reload_jobs.push_back(pawn.id); }
  void ce_start_equip_from_inventory_job(World&, Pawn& pawn, Thing&) override { equip_jobs.push_back(pawn.id); }
  void ce_pawn_holdings_changed(World& world, Pawn& pawn) override {
    if (combat::ce::has_inventory(pawn)) combat::ce::update_inventory(world, pawn);
  }
  void ce_apparel_removed(World& world, Pawn& pawn, Thing& apparel) override {
    combat::ce::notify_apparel_removed(world, pawn, apparel);
  }
  void ce_thing_spawn_setup(World& world, Thing& thing) override {
    if (Pawn* pawn = as_pawn(thing); pawn != nullptr && combat::ce::has_inventory(*pawn)) {
      combat::ce::update_inventory(world, *pawn);
    }
    if (Building* building = as_building(thing); building != nullptr && combat::ce::is_ce_ammo_turret(*building)) {
      combat::ce::turret_spawn_setup(world, *building);
    }
  }
};

struct Scene {
  std::shared_ptr<const DataPack> pack = world_test::vanilla_pack();
  World world;
  stats::StatWorkerSource stats{world};
  combat::CombatMeleeVerbSource melee_verbs{world};
  CombatListener listener;
  Faction* colony = nullptr;
  Faction* pirates = nullptr;
  Map* map = nullptr;

  explicit Scene(IntVec2 size = {30, 20}, std::uint64_t seed = 7) : Scene(world_test::vanilla_pack(), size, seed) {}
  // A scene on another pack set (the Combat Extended tests').
  Scene(std::shared_ptr<const DataPack> pack_set, IntVec2 size, std::uint64_t seed)
      : pack(std::move(pack_set)), world(pack, seed) {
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
  Thing& make(std::string_view name, std::string_view stuff = {}) {
    return make_thing(world, &def(name), stuff.empty() ? nullptr : &def(stuff));
  }
  // Sets the terrain of a rectangle of cells (TerrainGrid.SetTerrain).
  void set_terrain(CellRect rect, std::string_view terrain) {
    for (const Cell c : rect) map->terrain_grid().set_terrain(c, &pack->get<TerrainDef>(terrain));
  }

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

  // Pawn_ApparelTracker.Wear without its notifications.
  Thing& wear(Pawn& pawn, std::string_view apparel, std::string_view stuff = {}) {
    Thing& thing = make_thing(world, &def(apparel), stuff.empty() ? nullptr : &def(stuff));
    pawn.apparel.push_back(&thing);
    thing.holder = &pawn;
    combat::notify_apparel_added(pawn, thing);
    return thing;
  }

  Building& spawn_building(std::string_view name, Cell cell, std::string_view stuff = {}) {
    Thing& thing = make_thing(world, &def(name), stuff.empty() ? nullptr : &def(stuff));
    spawn(world, thing, cell);
    return *as_building(thing);
  }

  float stat(const Thing& thing, std::string_view name) const {
    return stats.stat_value(thing, pack->get<StatDef>(name), true);
  }

  // One tick of what the combat tests drive, in TickManager.DoSingleTick's
  // order for the parts combat owns: TicksGame += 1, then each pawn's
  // Pawn.Tick combat portion (pawn_tick, then equipment_tick after the job
  // and health ticks the tests leave out), then each projectile's
  // TickInterval at update rate 1. A projectile spawned during the tick joins
  // the tick list at the next one (TickList.RegisterThing is queued).
  void tick(const std::vector<Pawn*>& pawns) {
    const std::vector<ThingId> projectiles = listener.spawned_projectiles;
    world.set_tick(world.tick() + 1);
    for (Pawn* pawn : pawns) {
      combat::pawn_tick(world, *pawn);
      combat::equipment_tick(world, *pawn);
    }
    for (ThingId id : projectiles) {
      Thing* thing = world.find(id);
      if (thing != nullptr && thing->spawned && !thing->destroyed) combat::tick_thing_interval(world, *thing, 1);
    }
  }

  // One tick of the world's tick lists (TickManager.DoSingleTick: TicksGame
  // += 1, then TickList.Tick), each thing through Thing.DoTick at the update
  // rate a fight in view has: 1, and Fire.UpdateRateTicks (15) for fires,
  // whose TickInterval falls when the delta reaches 15 or on the thing's
  // GenTicks.IsTickInterval(HashOffset, 15) tick. A pawn runs the combat parts
  // of Pawn.Tick (the comps, the stance tracker, the equipment and the shield
  // belt), then its held weapons of tickerType Normal tick.
  void tick_world() {
    world.set_tick(world.tick() + 1);
    world.tick_manager().tick(world.tick(), [&](Thing& thing) { do_tick(thing); });
  }
  void tick_world(int ticks) {
    for (int i = 0; i < ticks; ++i) tick_world();
  }

  void do_tick(Thing& thing) {
    if (Pawn* pawn = as_pawn(thing)) {
      combat::comps_tick(world, *pawn);
      combat::pawn_tick(world, *pawn);
      combat::equipment_tick(world, *pawn);
      combat::gear_tick(world, *pawn);
      const std::vector<Thing*> equipment = pawn->equipment;
      for (auto it = equipment.rbegin(); it != equipment.rend(); ++it) {
        if ((*it)->def->ticker_type == TickerType::Normal) combat::tick_thing(world, **it);
      }
      // The worn apparel of tickerType Normal (the packs' comps); a shield
      // belt's CompShield ticks through gear_tick above.
      const std::vector<Thing*> apparel = pawn->apparel;
      for (auto it = apparel.rbegin(); it != apparel.rend(); ++it) {
        if (!(*it)->destroyed && (*it)->def->ticker_type == TickerType::Normal &&
            (*it)->def->comp_properties<CompProperties_Shield>() == nullptr) {
          combat::tick_thing(world, **it);
        }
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
  }

  // The world's spawned things of a kind, in creation order.
  template <class T>
  std::vector<T*> spawned(ThingKind kind) {
    std::vector<T*> result;
    for (const auto& thing : world.things()) {
      if (thing->kind == kind && thing->spawned) result.push_back(static_cast<T*>(thing.get()));
    }
    return result;
  }
};

}  // namespace rwsim::combat_test
