#include "rwsim/combat/pawn_flyer.hpp"

#include <stdexcept>

#include "internal.hpp"
#include "rwsim/combat/apparel_verbs.hpp"
#include "rwsim/combat/combat.hpp"
#include "rwsim/combat/devourer.hpp"
#include "rwsim/combat/projectile.hpp"
#include "rwsim/combat/rng_purposes.hpp"
#include "rwsim/core/gen_hash.hpp"
#include "rwsim/core/ticks.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/world/gen_grid.hpp"
#include "rwsim/world/gen_place.hpp"
#include "rwsim/world/gen_radial.hpp"
#include "rwsim/world/gen_sight.hpp"
#include "rwsim/world/listener.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/thing_lifecycle.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim::combat {

namespace {

// PawnFlyer.CheckDestinationInterval and the radius CheckDestination searches.
constexpr int kCheckDestinationInterval = 15;
constexpr float kDestinationSearchRadius = 3.9f;
// Altitudes.AltInc, the y of Altitudes.AltIncVect.
constexpr float kAltInc = 0.03658537f;

const PawnFlyerProperties& flyer_props(const ThingDef& def) {
  if (!def.pawn_flyer.has_value()) throw std::logic_error(def.def_name + " has no PawnFlyerProperties");
  // PawnFlyerProperties.Worker: PawnFlyerWorker is the only worker class in the game.
  if (def.pawn_flyer->worker_class != "PawnFlyerWorker") {
    throw std::logic_error(def.def_name + ": the pawn flyer worker " + def.pawn_flyer->worker_class + " is not ported");
  }
  return *def.pawn_flyer;
}

PawnFlyerState& state_of(Thing& flyer) {
  if (!flyer.pawn_flyer.has_value()) throw std::logic_error(describe(flyer) + " is not a PawnFlyer");
  return *flyer.pawn_flyer;
}

// PawnFlyer.CheckDestination.
void check_destination(World& world, Thing& flyer) {
  PawnFlyerState& state = state_of(flyer);
  if (valid_jump_target(world, state.flying_thing, state.dest_cell)) return;
  const int count = gen_radial::num_cells_in_radius(kDestinationSearchRadius);
  for (int i = 0; i < count; ++i) {
    const Cell cell = state.dest_cell + gen_radial::radial_pattern()[static_cast<std::size_t>(i)];
    if (valid_jump_target(world, state.flying_thing, cell)) {
      state.dest_cell = cell;
      return;
    }
  }
}

// PawnFlyer.RespawnPawn. LandingEffects (the landing sound and dust puff) is
// drawing. A pawn that died in flight leaves the flyer empty: the game drops
// its corpse, which the sim does not make.
void respawn_pawn(World& world, Thing& flyer) {
  PawnFlyerState& state = state_of(flyer);
  Pawn* pawn = flying_pawn(flyer);
  if (pawn == nullptr) return;
  // ThingOwner.TryDrop(Direct) through GenDrop.TryDropSpawn:
  // GenPlace.TryPlaceDirect spawns the pawn (no item, so whatever the cell
  // holds) with the def's defaultPlacingRot, taking it out of the flyer.
  try_drop_spawn(world, *pawn, state.dest_cell, ThingPlaceMode::Direct);
  // The game sets the draft before the rotation; the two are independent.
  pawn->rotation = flyer.rotation;
  if (world.listener != nullptr) {
    world.listener->pawn_flyer_landed(world, *pawn, state.pawn_was_drafted, state.pawn_can_fire_at_will);
  }
  const IntRange stun = flyer_props(*flyer.def).stun_duration_ticks_range;
  if (stun.min != 0 || stun.max != 0) {
    Rand rand = detail::open_stream(world, flyer, rng::kPawnFlyer);
    stun_for(*pawn, stun.random_in_range(rand));
  }
  if (flyer.def->def_name == "PawnFlyer_ConsumeLeap") consume_on_landing(world, *pawn, state.consume_target);
}

}  // namespace

bool valid_jump_target(const World& world, const Thing* flying, Cell cell) {
  const Map& map = world.map();
  if (!cell.is_valid() || !cell.in_bounds(map.size())) return false;
  if (gen_grid::impassable(cell, map) || gen_grid::fogged(cell, map)) return false;
  const Pawn* pawn = flying != nullptr ? as_pawn(*flying) : nullptr;
  if (pawn != nullptr) {
    if (!gen_grid::walkable_by(cell, map, pawn)) return false;
  } else if (!gen_grid::walkable_by_any(cell, map)) {
    return false;
  }
  const Building* edifice = gen_grid::get_edifice(cell, map);
  return edifice == nullptr || !edifice->door.has_value() || edifice->door->open;
}

bool jump_can_hit_target_from(const World& world, const Pawn& pawn, Cell root, LocalTarget target, float range) {
  const Cell cell = target.cell_of();
  if (static_cast<float>(pawn.position.distance_to_squared(cell)) <= range * range) {
    return gen_sight::line_of_sight(root, cell, world.map());
  }
  return false;
}

int flight_ticks(const ThingDef& flyer_def, float flight_distance) {
  const PawnFlyerProperties& props = flyer_props(flyer_def);
  float seconds = mathf::max(flight_distance, 1.0f) / props.flight_speed;
  seconds = mathf::max(seconds, props.flight_duration_min);
  return ticks::seconds_to_ticks(seconds);
}

Thing& make_flyer(World& world, const ThingDef& flyer_def, Pawn& pawn, Cell dest_cell) {
  static_cast<void>(flyer_props(flyer_def));
  Thing& flyer = make_thing(world, &flyer_def);
  PawnFlyerState& state = flyer.pawn_flyer.emplace();
  // Thing.TrueCenter of a pawn is its draw position.
  state.start_vec = draw_pos(world, pawn);
  flyer.rotation = pawn.rotation;
  state.flight_distance = pawn.position.distance_to(dest_cell);
  state.dest_cell = dest_cell;
  // Pawn.Drafted and Pawn_DraftController.FireAtWill; a pawn without a draft
  // controller keeps the defaults (false, true), as these fields do.
  state.pawn_was_drafted = pawn.drafted;
  state.pawn_can_fire_at_will = pawn.fire_at_will;
  if (world.listener != nullptr) world.listener->pawn_flyer_take_off(world, pawn);
  if (pawn.spawned) despawn(world, pawn, DestroyMode::WillReplace);
  state.flying_thing = &pawn;
  pawn.holder = &flyer;
  return flyer;
}

bool do_jump(World& world, Pawn& pawn, LocalTarget target, Thing* reloadable, const ThingDef* flyer_def) {
  if (reloadable != nullptr && !apparel_can_be_used(*reloadable)) return false;
  if (reloadable != nullptr) apparel_used_once(world, *reloadable);
  const Cell cell = target.cell_of();
  const ThingDef& def = flyer_def != nullptr ? *flyer_def : world.pack().get<ThingDef>("PawnFlyer");
  Thing& flyer = make_flyer(world, def, pawn, cell);
  spawn(world, flyer, cell);
  // PawnFlyer.SpawnSetup after its base.
  PawnFlyerState& state = state_of(flyer);
  if (def.def_name == "PawnFlyer_ConsumeLeap" && target.has_thing()) state.consume_target = as_pawn(*target.thing);
  state.ticks_flight_time = flight_ticks(def, state.flight_distance);
  state.ticks_flying = 0;
  return true;
}

Pawn* flying_pawn(const Thing& flyer) {
  if (!flyer.pawn_flyer.has_value() || flyer.pawn_flyer->flying_thing == nullptr) return nullptr;
  return as_pawn(*flyer.pawn_flyer->flying_thing);
}

Thing* flyer_of(const Pawn& pawn) {
  return pawn.holder != nullptr && pawn.holder->pawn_flyer.has_value() ? pawn.holder : nullptr;
}

bool should_tick_contents(const Thing& flyer) {
  return flyer.pawn_flyer.has_value() && flyer.pawn_flyer->ticks_flying < flyer.pawn_flyer->ticks_flight_time;
}

void pawn_flyer_tick_interval(World& world, Thing& flyer, int delta) {
  PawnFlyerState& state = state_of(flyer);
  if (state.ticks_flying >= state.ticks_flight_time) {
    respawn_pawn(world, flyer);
    destroy(world, flyer);
  } else if (gen::is_hash_interval_tick(world.tick(), flyer.id, kCheckDestinationInterval, delta)) {
    check_destination(world, flyer);
  }
  // The game adds the delta after the landing too.
  state.ticks_flying += delta;
}

PawnFlyerPose pawn_flyer_pose(const World&, const Thing& flyer) {
  const PawnFlyerState& state = *flyer.pawn_flyer;
  const PawnFlyerProperties& props = flyer_props(*flyer.def);
  PawnFlyerPose pose;
  pose.fraction = static_cast<float>(state.ticks_flying) / static_cast<float>(state.ticks_flight_time);
  // PawnFlyerWorker.AdjustedProgress evaluates SimpleCurve.ToAnimationCurve,
  // Unity's smoothed curve through the points; the pose takes the points'
  // straight segments (docs/ARCHITECTURE.md, Approximations (combat)).
  pose.progress = props.progress_curve.empty() ? pose.fraction : props.progress_curve.evaluate(pose.fraction);
  // PawnFlyerWorker.GetHeight: GenMath.InverseParabola.
  const float x = mathf::clamp01(pose.progress);
  pose.height = -4.0f * x * (x - 1.0f);
  // PawnFlyer.DestinationPos: the landing cell's centre at the flying thing's altitude.
  const Thing* flying = state.flying_thing;
  const Vector3 destination =
      flying != nullptr ? true_center(state.dest_cell, flying->rotation, flying->def->size, flying->def->altitude())
                        : true_center(state.dest_cell, flyer.rotation, IntVec2{1, 1}, flyer.def->altitude());
  const float t = mathf::clamp01(pose.progress);
  pose.ground = {state.start_vec.x + (destination.x - state.start_vec.x) * t,
                 state.start_vec.y + (destination.y - state.start_vec.y) * t,
                 state.start_vec.z + (destination.z - state.start_vec.z) * t};
  pose.drawn = pose.ground + Vector3{0.0f, kAltInc * pose.height, 0.0f} +
               Vector3{0.0f, 0.0f, props.height_factor * pose.height};
  return pose;
}

}  // namespace rwsim::combat
