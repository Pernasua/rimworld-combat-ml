// Combat Extended's fire: CombatExtended.IncendiaryFuel with
// FilthMaker.TryMakeFilth for it, HediffComp_Prometheum's burning, and the
// HarmonyCE.Harmony_Fire_* and Harmony_FireUtility_* patches
// (combat/ce_fire.hpp).

#include "rwsim/combat/ce_fire.hpp"

#include <array>
#include <bit>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "ce_internal.hpp"
#include "internal.hpp"
#include "rwsim/combat/combat.hpp"
#include "rwsim/combat/fire.hpp"
#include "rwsim/combat/rng_purposes.hpp"
#include "rwsim/core/simple_curve.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/damage_defs.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/stat_defs.hpp"
#include "rwsim/data/ce_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/world/ce_weather.hpp"
#include "rwsim/world/door.hpp"
#include "rwsim/world/gen_adj.hpp"
#include "rwsim/world/gen_grid.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/stat_source.hpp"
#include "rwsim/world/thing_class.hpp"
#include "rwsim/world/thing_lifecycle.hpp"

namespace rwsim::combat {

namespace ce {

namespace {

// IncendiaryFuel.maxFireSize.
constexpr float kIncendiaryFireSize = 1.75f;
// Fire.MaxFireSize.
constexpr float kMaxFireSize = 1.75f;
// HediffComp_Prometheum.InternalFireDamage.
constexpr float kInternalFireDamage = 2.0f;
// GenDate.TicksPerDay.
constexpr float kTicksPerDay = 60000.0f;


// FilthMaker.TerrainAcceptsFilth.
bool terrain_accepts_filth(const TerrainDef& terrain, const ThingDef& filth) {
  if (terrain.filth_acceptance_mask == FilthSourceFlags::None) return false;
  const FilthSourceFlags flags = filth.filth->placement_mask;
  return (terrain.filth_acceptance_mask & flags) == flags;
}

// FilthMaker.CanMakeFilth with no additional flags, for a one-cell filth.
// The sim's maps have no Odyssey foundation under a floor.
bool can_make_filth(World& world, Cell c, const ThingDef& filth, Rand& rand) {
  const Map& map = world.map();
  if (!c.in_bounds(map.size())) return false;
  const TerrainDef& terrain = gen_grid::get_terrain(c, map);
  const FilthProperties& props = *filth.filth;
  if (!props.ignore_filth_multiplier_stat && (props.placement_mask & FilthSourceFlags::Natural) == FilthSourceFlags::None &&
      rand.value() > terrain_stat_abstract(terrain, world.pack().get<StatDef>("FilthMultiplier"))) {
    return false;
  }
  const FilthSourceFlags flags = props.placement_mask;
  if (terrain.filth_acceptance_mask != FilthSourceFlags::None &&
      (flags & FilthSourceFlags::Pawn) == FilthSourceFlags::Pawn) {
    // A pawn's filth indoors: roofed, or in a room that neither touches the
    // map edge nor uses the outdoor temperature (Room.UsesOutdoorTemperature
    // is not ported). No IncendiaryFuel def is a pawn's filth.
    throw std::logic_error("FilthMaker.CanMakeFilth of the pawn filth " + filth.def_name + " is not ported");
  }
  return terrain_accepts_filth(terrain, filth);
}

// IncendiaryFuel.SpawnSetup after Filth's: a closed door on the cell puts the
// puddle out; every other thing there that burns already burns at 1.75, and
// any that can catch fire (a pawn) does at 1.75.
void incendiary_fuel_spawn_setup(World& world, Thing& fuel) {
  const std::vector<Thing*> things = gen_grid::get_thing_list(fuel.position, world.map());
  for (Thing* thing : things) {
    const Building* building = as_building(*thing);
    if (building != nullptr && building->door.has_value() && !building->door->open) {
      destroy(world, fuel);
      return;
    }
    if (Fire* fire = attached_fire(*thing)) {
      fire->fire.fire_size = kIncendiaryFireSize;
    } else {
      try_attach_fire(world, *thing, kIncendiaryFireSize, nullptr);
    }
  }
}

// FilthMaker.TryMakeFilth(c, map, def, sources, shouldPropagate) for one
// puddle.
bool try_make_one(World& world, const ThingDef& filth, Cell c, Rand& rand, bool should_propagate = true) {
  const Map& map = world.map();
  if (!c.in_bounds(map.size())) return false;
  Thing* existing = nullptr;
  for (Thing* thing : gen_grid::get_thing_list(c, map)) {
    if (thing->def == &filth) {
      existing = thing;
      break;
    }
  }
  if (gen_grid::get_terrain(c, map).exposes_to_vacuum) return false;
  // Filth.CanBeThickened: thickness below Filth.MaxThickness (5).
  const bool can_thicken = existing == nullptr || existing->filth->thickness < 5;
  if (!gen_grid::walkable_by_any(c, map) || !can_thicken) {
    if (should_propagate) {
      std::array<Cell, 8> offsets = gen_adj::kAdjacentCells;
      for (std::size_t n = offsets.size(); n > 1;) {
        --n;
        const auto pick = static_cast<std::size_t>(rand.range_inclusive(0, static_cast<int>(n)));
        std::swap(offsets[pick], offsets[n]);
      }
      for (const Cell offset : offsets) {
        const Cell next = c + offset;
        if (next.in_bounds(map.size()) && try_make_one(world, filth, next, rand, false)) return true;
      }
    }
    return false;
  }
  if (existing != nullptr) {
    // Filth.ThickenFilth; the sources are labels.
    FilthState& state = *existing->filth;
    state.grow_tick = world.tick();
    if (state.thickness < filth.filth->max_thickness) ++state.thickness;
    return true;
  }
  if (!can_make_filth(world, c, filth, rand)) return false;
  Thing& made = make_thing(world, &filth);
  spawn(world, made, c);
  detail::filth_spawn_setup(world, made, rand);
  // FilthMonitor.Notify_FilthSpawned keeps statistics.
  return true;
}

}  // namespace

bool try_make_filth(World& world, const ThingDef& filth, Cell cell, int count, Rand& rand) {
  if (!filth.filth.has_value()) throw std::logic_error(filth.def_name + " has no FilthProperties");
  bool made = false;
  for (int i = 0; i < count; ++i) made |= try_make_one(world, filth, cell, rand);
  return made;
}

void incendiary_fuel_tick_interval(World& world, Thing& fuel) {
  // Filth_FireFoam is a filth the sim does not make, so only water puts the
  // puddle out.
  if (gen_grid::get_terrain(fuel.position, world.map()).is_water()) {
    if (!fuel.destroyed) destroy(world, fuel);
    return;
  }
  try_start_fire_in(world, fuel.position, kIncendiaryFireSize, &fuel);
}

void prometheum_burn(World& world, Pawn& pawn, float severity) {
  Fire* fire = attached_fire(pawn);
  if (fire == nullptr && pawn.spawned) {
    try_attach_fire(world, pawn, severity * 0.5f, nullptr);
  } else if (fire != nullptr) {
    fire->fire.fire_size = mathf::min(fire->fire.fire_size + severity * 0.5f, kMaxFireSize);
  }
  if (!race_props(pawn).is_mechanoid()) return;
  const std::vector<const BodyPartRecord*> parts =
      health::not_missing_parts(pawn, BodyPartHeight::Undefined, BodyPartDepth::Inside);
  // GenCollection.RandomElement of an empty list warns and gives null.
  if (parts.empty()) return;
  Rand rand = detail::open_stream(world, pawn, rng::kDamageApplication);
  const BodyPartRecord* part = parts[static_cast<std::size_t>(rand.range(0, static_cast<int>(parts.size())))];
  DamageInfo dinfo;
  dinfo.def = &world.pack().get<DamageDef>("Flame_Secondary");
  dinfo.amount = kInternalFireDamage * body_size(pawn) * severity;
  dinfo.armor_penetration = 0.0f;
  // The constructor draws the angle for its -1 argument.
  dinfo.angle = static_cast<float>(rand.range_inclusive(0, 359));
  dinfo.hit_part = part->index;
  static_cast<void>(take_damage(world, pawn, dinfo));
}

namespace {

const StatDef& flammability_stat(const World& world) { return world.pack().get<StatDef>("Flammability"); }

float stat(const World& world, const Thing& thing, const StatDef& def) {
  if (world.stats == nullptr) throw std::logic_error("Combat Extended's fire rules require World.stats");
  return world.stats->stat_value(thing, def, true);
}

// WeatherTracker.GetWindStrengthAt for the fire's cell.
float wind_strength(const World& world, const Fire& fire) { return wind_strength_at(world.map(), fire.position); }

// Harmony_Fire_TrySpread._angleCurveWide and _angleCurveNarrow (built point by
// point with SimpleCurve.Add, which sorts).
const SimpleCurve& angle_curve_wide() {
  static const SimpleCurve curve =
      SimpleCurve::sorted({{0.0f, 360.0f}, {3.0f, 210.0f}, {6.0f, 90.0f}, {9.0f, 30.0f}, {999.0f, 1.0f}});
  return curve;
}
const SimpleCurve& angle_curve_narrow() {
  static const SimpleCurve curve =
      SimpleCurve::sorted({{0.0f, 360.0f}, {3.0f, 120.0f}, {6.0f, 30.0f}, {9.0f, 10.0f}, {999.0f, 1.0f}});
  return curve;
}

// Harmony_Fire_TrySpread.GetRandWindShift.
Cell rand_wind_shift(const World& world, const Fire& fire, bool spread_far, Rand& rand) {
  const FireSpreadExtension& values = fire_spread_values(world);
  const CeWeatherTracker* tracker = world.map().weather_tracker();
  if (tracker == nullptr) throw std::logic_error("Combat Extended's fire spread needs the map's WeatherTracker");
  const float strength = wind_strength(world, fire);
  float angle_delta = spread_far ? angle_curve_narrow().evaluate(strength * values.wind_speed_multiplier)
                                 : angle_curve_wide().evaluate(strength * values.wind_speed_multiplier);
  angle_delta *= 0.5f;
  const float angle = rand.range(-angle_delta, angle_delta);
  Vector3 vec = rotated_by(wind_direction(*tracker), angle);
  if (spread_far) vec = vec * rand.range(1.0f, mathf::max(2.0f, strength * values.wind_speed_multiplier));
  return vec.to_cell();
}

}  // namespace

float spread_interval(const World& world, const Fire& fire) {
  const FireSpreadExtension& values = fire_spread_values(world);
  float result = static_cast<float>(values.base_spread_ticks) - fire.fire.fire_size * values.fire_size_multiplier;
  const float wind_speed = wind_strength_at(world.map(), fire.position_held()) * values.wind_speed_multiplier;
  result /= mathf::max(1.0f, mathf::sqrt(wind_speed));
  if (result < static_cast<float>(values.min_spread_ticks)) result = static_cast<float>(values.min_spread_ticks);
  return result;
}

int fire_damage_amount(const Fire& fire, const Thing& target, Rand& rand) {
  int amount = rand.round_random(mathf::clamp(0.0125f + 0.0036f * fire.fire.fire_size, 0.0125f, 0.05f) * 300.0f);
  if (amount < 1) amount = 1;
  if (const Pawn* pawn = as_pawn(target)) {
    // ApplySizeMult(pawn, ref float) on the int local: its bits as a float.
    const float punned = std::bit_cast<float>(amount) * body_size(*pawn);
    amount = std::bit_cast<int>(punned);
  }
  return amount;
}

void try_spread(World& world, Fire& fire, Rand& rand) {
  const FireSpreadExtension& values = fire_spread_values(world);
  const float wind_mult =
      values.spread_far_base_chance *
      mathf::max(1.0f, mathf::sqrt(wind_strength(world, fire)) * values.wind_speed_multiplier);
  Cell c;
  bool adjacent = false;
  if (rand.chance(1.0f - wind_mult)) {
    c = fire.position + rand_wind_shift(world, fire, false, rand);
    adjacent = true;
  } else {
    c = fire.position + rand_wind_shift(world, fire, true, rand);
  }
  detail::try_spread_to(world, fire, c, adjacent, rand);
}

float growth_per_tick(const World& world, const Fire& fire) {
  const FireSpreadExtension& values = fire_spread_values(world);
  return values.base_growth_per_tick *
         (1.0f + mathf::sqrt(wind_strength(world, fire)) * values.wind_speed_multiplier);
}

void complex_calcs_postfix(World& world, Fire& fire) {
  if (!fire.spawned || fire.fire.parent == nullptr) return;
  Pawn* pawn = as_pawn(*fire.fire.parent);
  if (pawn == nullptr) return;
  FireState& state = fire.fire;
  state.fire_size -= stat(world, *pawn, flammability_stat(world)) * 150.0f * 0.00055f;
  // A pawn has an apparel tracker; Pawn_ApparelTracker.WornApparel is never null.
  float mult = 0.0f;
  float coverage_abs = 0.0f;
  for (const BodyPartRecord* part : health::not_missing_parts(*pawn, BodyPartHeight::Undefined, BodyPartDepth::Outside)) {
    coverage_abs += part->coverage_abs;
    float combustibility = 1.0f;
    for (const Thing* apparel : pawn->apparel) {
      if (covers_body_part(*apparel, *part)) {
        combustibility = (stat(world, *apparel, flammability_stat(world)) - 0.1f) / 0.50f;
        break;
      }
    }
    mult += part->coverage_abs * combustibility;
  }
  mult /= coverage_abs;
  state.fire_size += 0.00055f * mult * 1.5f;
  if (state.fire_size < kMinFireSize) destroy(world, fire);
}

void try_start_fire_in_postfix(World& world, Cell cell, float fire_size, Fire& fire) {
  Pawn* pawn = nullptr;
  for (Thing* thing : gen_grid::get_thing_list(cell, world.map())) {
    pawn = as_pawn(*thing);
    if (pawn != nullptr) break;
  }
  if (pawn == nullptr) return;
  Rand rand = detail::open_stream(world, fire, rng::kFire);
  if (rand.chance(0.5f * stat(world, *pawn, flammability_stat(world)))) try_attach_fire(world, *pawn, fire_size, nullptr);
}

}  // namespace ce

namespace detail {

void try_make_explosion_filth(World& world, const ThingDef& filth, Cell cell, int count, Rand& rand) {
  // Only Combat Extended's IncendiaryFuel is made; the other filth stays
  // deferred (its spawn chance was drawn by the caller).
  if (is_incendiary_fuel(filth)) ce::try_make_filth(world, filth, cell, count, rand);
}

void filth_spawn_setup(World& world, Thing& fuel, Rand& rand) {
  // Filth.SpawnSetup: growTick, and disappearsInDays.RandomInRange in ticks.
  FilthState& state = *fuel.filth;
  state.grow_tick = world.tick();
  state.disappear_after_ticks =
      static_cast<int>(fuel.def->filth->disappears_in_days.random_in_range(rand) * ce::kTicksPerDay);
  ce::incendiary_fuel_spawn_setup(world, fuel);
}

bool is_incendiary_fuel(const ThingDef& def) {
  // The vanilla filth classes (LiquidFuel, the Anomaly smears) are outside
  // the class table, so ask the table first.
  return find_thing_class(def.thing_class) != nullptr && is_a(def.thing_class, "IncendiaryFuel");
}

}  // namespace detail

}  // namespace rwsim::combat
