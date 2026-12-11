// A pawn made by the World starts in the state a freshly constructed game pawn
// has before any tracker initializes it: every field at the default of its C#
// declaring class.

#include <climits>

#include "rwsim/core/rng.hpp"
#include "rwsim/test/test.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/world.hpp"

using namespace rwsim;

TEST_CASE("world assigns thing ids in creation order and keeps destroyed things") {
  World world(nullptr, 7);
  Thing& item = world.make<Thing>();
  Pawn& pawn = world.make<Pawn>();
  Building& wall = world.make<Building>();
  CHECK_EQ(item.id, 0);
  CHECK_EQ(pawn.id, 1);
  CHECK_EQ(wall.id, 2);
  CHECK(item.kind == ThingKind::Item);
  CHECK(pawn.kind == ThingKind::Pawn);
  CHECK(wall.kind == ThingKind::Building);
  CHECK(!wall.door.has_value());

  pawn.destroyed = true;
  CHECK_EQ(world.find(1), &pawn);
  CHECK_EQ(world.things().size(), 3u);
  CHECK(world.find(3) == nullptr);
  CHECK(world.find(kNoThing) == nullptr);
}

TEST_CASE("thing fields default as Verse.Thing declares them") {
  World world(nullptr, 1);
  Thing& thing = world.make<Thing>();
  CHECK(!thing.position.is_valid());
  CHECK(thing.rotation == Rot4::north());
  CHECK_EQ(thing.stack_count, 1);
  CHECK_EQ(thing.faction, kNoFaction);
  CHECK_EQ(thing.hit_points, -1);
  CHECK(!thing.spawned);
  CHECK(!thing.destroyed);
  CHECK_EQ(thing.spawned_tick, -1);
  CHECK_EQ(thing.despawned_tick, -1);
  CHECK_EQ(thing.tick_delta, 0);
  CHECK(!thing.quality.has_value());
}

TEST_CASE("a held thing reports its holder's position") {
  World world(nullptr, 1);
  Pawn& pawn = world.make<Pawn>();
  pawn.position = Cell(4, 9);
  Thing& gun = world.make<Thing>();
  gun.holder = &pawn;
  pawn.equipment.push_back(&gun);
  CHECK(gun.position_held() == Cell(4, 9));
  const LocalTarget target(&gun);
  CHECK(target.has_thing());
  CHECK(target.is_valid());
  CHECK(target.cell_of() == Cell(4, 9));
  CHECK(!LocalTarget().is_valid());
  CHECK(LocalTarget(Cell(1, 2)).cell_of() == Cell(1, 2));
}

TEST_CASE("pawn state defaults follow the trackers' field initializers") {
  World world(nullptr, 1);
  Pawn& pawn = world.make<Pawn>();
  CHECK(pawn.gender == Gender::None);
  CHECK_EQ(pawn.age_biological_ticks, -1);
  CHECK(!pawn.drafted);
  CHECK(pawn.fire_at_will);

  // Pawn_PathFollower.
  CHECK(!pawn.pather.moving);
  CHECK_EQ(pawn.pather.next_cell_cost_total, 1.0f);
  CHECK_EQ(pawn.pather.last_entered_cell_tick, -999999);
  CHECK_EQ(pawn.pather.last_moved_tick, -999999);
  CHECK_EQ(pawn.pather.found_path_which_collides_with_pawns, -999999);
  CHECK_EQ(pawn.pather.found_path_with_danger, -999999);
  CHECK_EQ(pawn.pather.failed_to_find_close_unoccupied_cell_ticks, -999999);
  CHECK(!pawn.pather.cur_path.has_value());
  CHECK(!pawn.pather.cur_path_request.has_value());

  // Pawn_HealthTracker, HediffSet, SummaryHealthHandler.
  CHECK(pawn.health.state == PawnHealthState::Mobile);
  CHECK(!pawn.health.force_downed);
  CHECK_EQ(pawn.health.override_death_on_downed_chance, -1.0f);
  CHECK_EQ(pawn.health.cached_pain, -1.0f);
  CHECK_EQ(pawn.health.cached_bleed_rate, -1.0f);
  CHECK(!pawn.health.cached_has_head.has_value());
  CHECK_EQ(pawn.health.cached_summary_health_percent, 1.0f);
  CHECK(pawn.health.summary_health_dirty);
  CHECK(pawn.health.hediffs.empty());

  // Pawn_StanceTracker, StunHandler, Pawn_MeleeVerbs, CompShield.
  CHECK(pawn.combat.stance.kind == StanceKind::Mobile);
  CHECK(!pawn.combat.stance.busy());
  CHECK_EQ(pawn.combat.stance.pie_size_factor, 1.0f);
  CHECK_EQ(pawn.combat.stunner.stun_ticks_left, 0);
  CHECK_EQ(pawn.combat.last_terrain_based_verb_use_tick, -99999);
  CHECK(!pawn.combat.cur_melee_verb.is_valid());
  CHECK(pawn.combat.verbs.empty());
  CHECK(!pawn.combat.shield.has_value());

  // Pawn_MindState, Pawn_JobTracker, JobDriver.
  CHECK(pawn.ai.mind.can_flee_individual);
  CHECK_EQ(pawn.ai.mind.exit_map_after_tick, -99999);
  CHECK_EQ(pawn.ai.mind.last_disturbance_tick, -99999);
  CHECK(!pawn.ai.mind.forced_goto_position.is_valid());
  CHECK_EQ(pawn.ai.mind.last_melee_threat_harm_tick, -99999);
  CHECK_EQ(pawn.ai.mind.last_engage_target_tick, -99999);
  CHECK_EQ(pawn.ai.mind.last_attack_target_tick, -99999);
  CHECK_EQ(pawn.ai.mind.last_harm_tick, -99999);
  CHECK(pawn.ai.mind.active);
  CHECK(!pawn.ai.mind.duty.has_value());
  CHECK(!pawn.ai.mind.mental_state.has_value());
  CHECK(!pawn.ai.cur_job.has_value());
  CHECK_EQ(pawn.ai.driver.cur_toil_index, -1);
  CHECK_EQ(pawn.ai.driver.ticks_left_this_toil, 99999);
  CHECK_EQ(pawn.ai.driver.start_tick, -1);
  CHECK_EQ(pawn.ai.driver.next_toil_index, -1);
  CHECK(pawn.ai.posture == PawnPosture::Standing);
  CHECK_EQ(pawn.ai.last_damage_check_tick, -99999);
  CHECK_EQ(pawn.ai.lord, kNoLord);

  // Verse.AI.Job.
  const Job job;
  CHECK(!job.target_a.is_valid());
  CHECK_EQ(job.count, -1);
  CHECK_EQ(job.start_tick, -1);
  CHECK_EQ(job.expiry_interval, -1);
  CHECK_EQ(job.max_num_melee_attacks, INT_MAX);
  CHECK_EQ(job.max_num_static_attacks, INT_MAX);
  CHECK(job.locomotion_urgency == LocomotionUrgency::Jog);
  CHECK(job.can_use_ranged_weapon);
}

TEST_CASE("factions get ids in creation order with neutral default relations") {
  World world(nullptr, 1);
  Faction& colony = world.make_faction(nullptr, "Colony");
  Faction& raiders = world.make_faction(nullptr, "Raiders");
  CHECK_EQ(colony.id, 0);
  CHECK_EQ(raiders.id, 1);
  CHECK_EQ(world.find_faction(1), &raiders);
  CHECK(world.find_faction(2) == nullptr);
  CHECK(!raiders.defeated);
  CHECK(!raiders.never_flee);
  const FactionRelation relation;
  CHECK_EQ(relation.base_goodwill, 100);
  CHECK(relation.kind == FactionRelationKind::Neutral);
}

TEST_CASE("world rand keys a stream by seed, tick, entity, purpose and sub") {
  World a(nullptr, 42);
  World b(nullptr, 42);
  a.set_tick(100);
  b.set_tick(100);
  Rand ra = a.rand(rng_purpose::kWorld, 5);
  Rand rb = b.rand(RngStreamKey{100, 5, rng_purpose::kWorld, 0});
  CHECK_EQ(ra.next_u32(), rb.next_u32());

  Rand other_sub = a.rand(rng_purpose::kWorld, 5, 1);
  Rand other_entity = a.rand(rng_purpose::kWorld, 6);
  Rand same = a.rand(rng_purpose::kWorld, 5);
  const std::uint32_t first = same.next_u32();
  CHECK(other_sub.next_u32() != first);
  CHECK(other_entity.next_u32() != first);
  b.set_tick(101);
  Rand other_tick = b.rand(rng_purpose::kWorld, 5);
  CHECK(other_tick.next_u32() != first);
}
