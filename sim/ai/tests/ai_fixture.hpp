#pragma once

// Shared setup for the ai tests on the vanilla pack: a world with the real
// StatWorkerSource (and combat's melee verb source), real health and combat,
// a daylight soil map, the player colony and a hostile pirate faction, a
// listener that forwards the hooks the game will forward, and a tick that
// runs each pawn's Pawn.Tick and Pawn.TickInterval in the game's order (game
// owns the real loop). Pawns get small think trees built from specs.

#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "../../world/tests/world_fixture.hpp"
#include "rwsim/ai/ai.hpp"
#include "rwsim/ai/needs.hpp"
#include "rwsim/combat/combat.hpp"
#include "rwsim/combat/fire.hpp"
#include "rwsim/combat/turret.hpp"
#include "rwsim/core/gen_hash.hpp"
#include "rwsim/core/ticks.hpp"
#include "rwsim/data/job_defs.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/stats/stat_source.hpp"
#include "rwsim/world/listener.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/path_finder.hpp"
#include "rwsim/world/path_follower.hpp"
#include "rwsim/world/door.hpp"
#include "rwsim/world/thing_lifecycle.hpp"

namespace rwsim::ai_test {

// The game's listener for the hooks the ai, combat and health areas own.
struct AiListener : WorldListener {
  AiContext* ctx = nullptr;
  std::vector<std::string> events;

  bool apparel_pre_absorb_damage(World& world, Pawn& pawn, DamageInfo& dinfo) override {
    return combat::pre_absorb_damage(world, pawn, dinfo);
  }
  void stun_damage_applied(World& world, Pawn& pawn, const DamageInfo& dinfo) override {
    combat::stun_damage_applied(world, pawn, dinfo);
  }
  void jobs_damage_taken(World& world, Pawn& pawn, const DamageInfo& dinfo) override {
    ai_on_jobs_damage_taken(world, *ctx, pawn, dinfo);
  }
  void mind_damage_taken(World& world, Pawn& pawn, const DamageInfo& dinfo) override {
    ai_on_mind_damage_taken(world, *ctx, pawn, dinfo);
  }
  void pawn_downed(World& world, Pawn& pawn, const DamageInfo* dinfo) override {
    // MakeDowned's ai steps around DropAndForbidEverything, which is the game
    // listener's (the tests here check no drop); the aim ends.
    ai_on_pawn_downed_before_drop(world, *ctx, pawn);
    if (pawn.spawned) combat::cancel_busy_stance(world, pawn, combat::BusyCancelMode::Soft);
    ai_on_pawn_downed(world, *ctx, pawn, dinfo);
  }
  void pawn_undowned(World& world, Pawn& pawn) override {
    stop_path(world, pawn);
    ai_on_pawn_undowned(world, *ctx, pawn);
  }
  void pawn_died(World& world, Pawn& pawn, const DamageInfo* dinfo) override {
    ai_on_pawn_died(world, *ctx, pawn, dinfo);
    // DeSpawnOrDeselect and Thing.Kill's Destroy (the corpse is not made).
    destroy(world, pawn, DestroyMode::KillFinalize);
  }
  void pawn_despawning(World& world, Pawn& pawn) override { ai_on_pawn_despawning(world, *ctx, pawn); }
  void pawn_despawned(World& world, Pawn& pawn) override {
    ai_on_pawn_despawned(world, *ctx, pawn);
    combat::clear_cur_melee_verb(world, pawn);
  }
  void thing_despawned(World& world, Thing& thing) override { ai_on_thing_despawned(world, *ctx, thing); }
  bool pawn_can_crawl(const World& world, const Pawn& pawn) const override { return health::can_crawl(world, pawn); }
  void pather_blocked_by_hostile_pawn(World& world, Pawn& pawn, Pawn& blocker) override {
    ai_on_pather_blocked_by_hostile_pawn(world, *ctx, pawn, blocker);
  }
  void pather_blocked_by_building(World& world, Pawn& pawn, Thing& building) override {
    ai_on_pather_blocked_by_building(world, *ctx, pawn, building);
  }
  void pather_arrived(World& world, Pawn& pawn) override {
    events.push_back("arrived " + std::to_string(pawn.id));
    ai_on_pather_arrived(world, *ctx, pawn);
  }
  void pather_failed(World& world, Pawn& pawn) override {
    events.push_back("failed " + std::to_string(pawn.id));
    ai_on_pather_failed(world, *ctx, pawn);
  }
  void stance_changed(World& world, Pawn& pawn) override { ai_on_stance_changed(world, *ctx, pawn); }
  void engaged_target(World& world, Pawn& pawn) override { ai_on_engaged_target(world, *ctx, pawn); }
  void attacked_target(World& world, Pawn& pawn, const LocalTarget& target) override {
    ai_on_attacked_target(world, *ctx, pawn, target);
  }
  void melee_threat(World& world, Pawn& target, Pawn& attacker) override {
    ai_on_melee_threat(world, *ctx, target, attacker);
  }
  void dangerous_exploder_about_to_explode(World& world, Pawn& pawn, Thing& exploder) override {
    ai_on_dangerous_exploder_about_to_explode(world, *ctx, pawn, exploder);
  }
  void jobs_stop_all(World& world, Pawn& pawn) override { ai_on_jobs_stop_all(world, *ctx, pawn); }
  bool lord_can_open_any_door(const World& world, const Pawn& pawn) const override {
    return ai_lord_can_open_any_door(world, *ctx, pawn);
  }
  bool lord_toil_uses_avoid_grid(const World& world, const Pawn& pawn) const override {
    return ai_lord_toil_uses_avoid_grid(world, *ctx, pawn);
  }
  void lord_pawn_damaged(World& world, Pawn& pawn, const DamageInfo& dinfo) override {
    ai_on_pawn_damaged(world, *ctx, pawn, dinfo);
  }
  void lord_pawn_undowned(World& world, Pawn& pawn) override { ai_on_lord_pawn_undowned(world, *ctx, pawn); }
  void lord_building_damaged(World& world, Building& building, const DamageInfo& dinfo) override {
    ai_on_lord_building_damaged(world, *ctx, building, dinfo);
  }
  void thing_comps_post_despawn(World& world, Thing& thing, DestroyMode mode) override {
    combat::notify_comps_post_despawn(world, thing, mode);
  }
  void thing_comps_post_destroy(World& world, Thing& thing, DestroyMode mode) override {
    combat::notify_comps_post_destroy(world, thing, mode);
  }
  // The mood's hooks (ai/needs.hpp).
  void situational_thoughts_dirty(World&, Pawn& pawn) override { notify_situational_thoughts_dirty(pawn); }
  void pawn_pre_death(World& world, Pawn& pawn, const DamageInfo* dinfo) override {
    try_give_died_thoughts(world, pawn, dinfo);
  }
  void pawn_used_verb(World& world, Pawn& pawn, const VerbRef& verb, const LocalTarget& target) override {
    update_pyro_verb_thought(world, pawn, verb, target);
  }
};

// A think tree from its JSON spec, in the pack's ThinkNodeSpec shape.
inline std::shared_ptr<const ThinkNode> node(const DataPack& pack, std::string_view json) {
  return make_think_node(pack, think_node_spec_from_json(json));
}

// The tree a drafted colonist uses before the job giver slice: the queued
// job, then the drafted orders, then an idle wait.
inline constexpr std::string_view kDraftedTree = R"({"@Class": "ThinkNode_Priority", "subNodes": [
  {"@Class": "ThinkNode_QueuedJob"},
  {"@Class": "ThinkNode_ConditionalColonist", "subNodes": [
    {"@Class": "ThinkNode_Tagger", "tagToGive": "DraftedOrder", "subNodes": [
      {"@Class": "JobGiver_MoveToStandable"}, {"@Class": "JobGiver_Orders"}]}]},
  {"@Class": "ThinkNode_Tagger", "tagToGive": "Idle", "subNodes": [{"@Class": "JobGiver_Idle", "ticks": "1000"}]}]})";

struct Scene {
  std::shared_ptr<const DataPack> pack = world_test::vanilla_pack();
  World world;
  stats::StatWorkerSource stats{world};
  combat::CombatMeleeVerbSource melee_verbs{world};
  AiContext ctx;
  ThinkTrees trees;
  AiListener listener;
  Faction* colony = nullptr;
  Faction* pirates = nullptr;
  Map* map = nullptr;
  // Thing.tickDelta of the things the fixture ticks through Thing.DoTick.
  std::map<ThingId, int> tick_deltas;

  explicit Scene(IntVec2 size = {30, 20}, std::uint64_t seed = 7, std::string_view main_tree = kDraftedTree)
      : world(pack, seed) {
    world.stats = &stats;
    world.difficulty = &pack->get<DifficultyDef>("Medium");
    stats.set_melee_verb_source(&melee_verbs);
    listener.ctx = &ctx;
    world.listener = &listener;
    ctx.trees = &trees;
    trees.set_root(pack->get<ThinkTreeDef>("Humanlike"), node(*pack, main_tree));
    trees.set_root(pack->get<ThinkTreeDef>("HumanlikeConstant"), node(*pack, R"({"@Class": "ThinkNode_Priority"})"));
    colony = &world.make_faction(&pack->get<FactionDef>("PlayerColony"), "Colony");
    pirates = &world.make_faction(&pack->get<FactionDef>("Pirate"), "Pirates");
    set_relation(*colony, *pirates, -100, FactionRelationKind::Hostile);
    map = &world.create_map(size);
    map->finalize_init();
    map->map_update();
  }

  void set_main_tree(std::string_view json) { trees.set_root(pack->get<ThinkTreeDef>("Humanlike"), node(*pack, json)); }
  // The vanilla Humanlike and HumanlikeConstant trees with the modelled duties
  // (build_think_trees), as the game builds them.
  void use_vanilla_trees() { trees = build_think_trees(*pack, {}); }
  void set_constant_tree(std::string_view json) {
    trees.set_root(pack->get<ThinkTreeDef>("HumanlikeConstant"), node(*pack, json));
  }

  const ThingDef& def(std::string_view name) const { return pack->get<ThingDef>(name); }
  const JobDef& job(std::string_view name) const { return pack->get<JobDef>(name); }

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

  // Pawn_InventoryTracker.innerContainer.TryAdd.
  Thing& give(Pawn& pawn, std::string_view item, int count = 1) {
    Thing& thing = make_thing(world, &def(item));
    thing.stack_count = count;
    pawn.inventory.push_back(&thing);
    thing.holder = &pawn;
    return thing;
  }

  Building& spawn_building(std::string_view name, Cell cell, std::string_view stuff = {}) {
    Thing& thing = make_thing(world, &def(name), stuff.empty() ? nullptr : &def(stuff));
    spawn(world, thing, cell);
    return *as_building(thing);
  }

  // One tick in TickManager.DoSingleTick's order for what the tests run:
  // PathFinder.PathFinderTick, TicksGame += 1, then each thing spawned before
  // the tick in id order: a pawn's Pawn.Tick (pather, combat, jobs, health,
  // equipment) and Pawn.TickInterval at update rate 1 (jobs, health, mind
  // state, draft controller); a door's Building_Door.Tick; a turret's
  // Building_TurretGun.Tick; any other thing's Thing.Tick and, by
  // Thing.DoTick's rule, its TickInterval (every tick at update rate 1,
  // every 15 for a fire); then Map.MapPostTick's LordManager.LordManagerTick.
  void tick() {
    path_finder_tick(*map);
    std::vector<ThingId> things;
    for (const auto& thing : world.things()) {
      if (thing->spawned && !thing->destroyed) things.push_back(thing->id);
    }
    world.set_tick(world.tick() + 1);
    for (const ThingId id : things) {
      Thing* thing = world.find(id);
      if (thing == nullptr || !thing->spawned || thing->destroyed) continue;
      if (Pawn* pawn = as_pawn(*thing)) {
        if (pawn->dead()) continue;
        pather_tick(world, *pawn);
        combat::pawn_tick(world, *pawn);
        if (!pawn->spawned || pawn->dead()) continue;
        jobs_tick(world, ctx, *pawn);
        health::health_tick(world, *pawn);
        if (!pawn->spawned || pawn->dead()) continue;
        combat::equipment_tick(world, *pawn);
        jobs_tick_interval(world, ctx, *pawn, 1);
        if (!pawn->spawned || pawn->dead()) continue;
        health::health_tick_interval(world, *pawn, 1);
        if (!pawn->spawned || pawn->dead()) continue;
        mind_state_tick_interval(world, ctx, *pawn, 1);
        draft_controller_tick_interval(world, ctx, *pawn, 1);
      } else if (Building* building = as_building(*thing); building != nullptr && building->door.has_value()) {
        door_tick(world, *building);
      } else if (building != nullptr && building->turret.has_value()) {
        combat::turret_tick(world, *building);
      } else {
        combat::tick_thing(world, *thing);
        if (!thing->spawned || thing->destroyed) continue;
        // Thing.DoTick: TickInterval(tickDelta) once tickDelta reaches the
        // rate or on the thing's hash interval.
        const int rate = thing->kind == ThingKind::Fire ? combat::kFireUpdateRateTicks : 1;
        int& delta = tick_deltas[thing->id];
        ++delta;
        if (delta >= rate || gen::is_hash_interval_tick(world.tick(), thing->id, rate)) {
          combat::tick_thing_interval(world, *thing, delta);
          delta = 0;
        }
      }
    }
    lord_tick(world, ctx);
  }
  void tick(int count) {
    for (int i = 0; i < count; ++i) tick();
  }

  // The current job's def name, or "none".
  static std::string job_name(const Pawn& pawn) {
    return pawn.ai.cur_job.has_value() ? pawn.ai.cur_job->def->def_name : std::string("none");
  }
};

}  // namespace rwsim::ai_test
