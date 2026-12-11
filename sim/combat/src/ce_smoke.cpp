// Combat Extended's black smoke: CombatExtended.Smoke with RimWorld.Gas,
// BlackSmokeTracker, Harmony_Fire_Tick and Harmony_GasUtility's
// PawnGasEffectsTickInterval postfix (combat/ce_smoke.hpp).

#include "rwsim/combat/ce_smoke.hpp"

#include <array>
#include <stdexcept>
#include <utility>
#include <vector>

#include "internal.hpp"
#include "rwsim/combat/ce_suppression.hpp"
#include "rwsim/combat/combat.hpp"
#include "rwsim/combat/rng_purposes.hpp"
#include "rwsim/core/gen_hash.hpp"
#include "rwsim/core/ticks.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/hediff_defs.hpp"
#include "rwsim/data/stat_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/world/dormancy.hpp"
#include "rwsim/world/gen_grid.hpp"
#include "rwsim/world/lister_things.hpp"
#include "rwsim/world/listener.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/roof_grid.hpp"
#include "rwsim/world/stat_source.hpp"
#include "rwsim/world/thing_class.hpp"
#include "rwsim/world/thing_lifecycle.hpp"

namespace rwsim::combat::ce {

namespace {

// Smoke.InhalationPerSec (0.045 * UpdateIntervalTicks / TicksPerRealSecond),
// DensityDissipationThreshold, MinSpreadDensity, BugConfusePercent and
// LethalAirPPM.
constexpr float kInhalationPerSec = 0.045f * static_cast<float>(kSmokeUpdateIntervalTicks) / 60.0f;
constexpr float kDensityDissipationThreshold = 30.0f;
constexpr float kMinSpreadDensity = 10.0f;
constexpr float kBugConfusePercent = 0.15f;
constexpr float kLethalAirPpm = 10000.0f;
// Smoke.TickInterval's ash threshold and DangerTracker interval.
constexpr float kAshMinDensity = 300.0f;
constexpr int kNotifySmokeInterval = 120;
// Smoke.ParallelTick's loss under the open sky.
constexpr float kOpenSkyLoss = 60.0f;
// Harmony_Fire_Tick.SmokeDensityPerInterval.
constexpr float kSmokeDensityPerInterval = 1800.0f;
// GasUtility.GasCheckInterval.
constexpr int kGasCheckInterval = 60;

// The defs the smoke rules name: CE_ThingDefOf.Gas_BlackSmoke,
// CE_HediffDefOf.SmokeInhalation, CE_StatDefOf.SmokeSensitivity,
// PawnCapacityDefOf.Breathing and FleshTypeDefOf.Insectoid. Resolved once per
// pack; only the Combat Extended pack set has them.
struct SmokeDefs {
  explicit SmokeDefs(const DataPack& pack)
      : black_smoke(pack.get<ThingDef>("Gas_BlackSmoke")),
        smoke_inhalation(pack.get<HediffDef>("SmokeInhalation")),
        smoke_sensitivity(pack.get<StatDef>("SmokeSensitivity")),
        breathing(pack.get<PawnCapacityDef>("Breathing")),
        insectoid(pack.get<FleshTypeDef>("Insectoid")) {}

  const ThingDef& black_smoke;
  const HediffDef& smoke_inhalation;
  const StatDef& smoke_sensitivity;
  const PawnCapacityDef& breathing;
  const FleshTypeDef& insectoid;
};

const SmokeDefs& defs_of(const World& world) { return world.pack().derived<SmokeDefs>(); }

// Gas_BlackSmoke for the tracker, null for a pack set that declares the
// ruleset without CE's defs (a test overlay), which makes no smoke.
struct BlackSmokeDef {
  explicit BlackSmokeDef(const DataPack& pack) : def(pack.find<ThingDef>("Gas_BlackSmoke")) {}
  const ThingDef* def;
};

bool is_smoke(const Thing* thing) { return thing != nullptr && thing->smoke.has_value(); }

// Smoke.CanMoveTo: a cell on the map whose edifice is not of full fillage, or
// an open door, or a vent that wants to be on (FlickUtility.WantsToBeOn: its
// CompFlickable stays on in a fight, and a vent has no CompSchedule).
bool can_move_to(const World& world, Cell pos) {
  const Map& map = world.map();
  if (!pos.in_bounds(map.size())) return false;
  const Building* edifice = gen_grid::get_edifice(pos, map);
  if (edifice == nullptr || edifice->def->fillage() != FillCategory::Full) return true;
  if (edifice->door.has_value()) return edifice->door->open;
  return is_a(*edifice, "Building_Vent");
}

// Smoke.CalcSpreadToAdjacentCells: from MinSpreadDensity on, the cardinal
// neighbours in GenAdj.CardinalDirections.InRandomOrder (Rand.Range(0,
// count) a pick, the pick swapped with the last unchosen), each open one
// planned half the difference to its smoke or half the running density, which
// each transfer lowers.
void calc_spread_to_adjacent_cells(World& world, Thing& smoke) {
  SmokeState& state = smoke_state(smoke);
  if (state.density < kMinSpreadDensity) return;
  float cur_density = state.density;
  Rand rand = detail::open_stream(world, smoke, rng::kCeSmoke);
  std::array<Cell, 4> directions{Cell(0, 1), Cell(1, 0), Cell(0, -1), Cell(-1, 0)};
  for (int count = static_cast<int>(directions.size()); count > 0; --count) {
    const int index = rand.range(0, count);
    const Cell cardinal = directions[static_cast<std::size_t>(index)];
    std::swap(directions[static_cast<std::size_t>(index)], directions[static_cast<std::size_t>(count - 1)]);
    const Cell free_cell = smoke.position + cardinal;
    if (!can_move_to(world, free_cell)) continue;
    float transferred = 0.0f;
    if (Thing* existing = smoke_at(world, free_cell); is_smoke(existing)) {
      transferred = (cur_density - smoke_state(*existing).density) / 2.0f;
      state.transfers.push_back(SmokeTransfer{existing, Cell(), transferred});
    } else {
      transferred = cur_density / 2.0f;
      state.transfers.push_back(SmokeTransfer{nullptr, free_cell, transferred});
    }
    cur_density -= transferred;
  }
}

// Smoke.ParallelTick, on its 60 hash ticks.
void parallel_tick(World& world, Thing& smoke) {
  if (!gen::is_hash_interval_tick(world.tick(), smoke.id, kSmokeUpdateIntervalTicks)) return;
  // A smoke left in a cell it cannot be in (a door closed on it) expires.
  if (!can_move_to(world, smoke.position)) smoke_state(smoke).destroy_tick = 0;
  if (!world.map().roof_grid().roofed(smoke.position)) update_density_by(smoke, -kOpenSkyLoss);
  calc_spread_to_adjacent_cells(world, smoke);
}

// Smoke.DoSpreadToAdjacentCells, on its 60 hash ticks: each planned transfer
// (TransferDensityTo), an empty cell's smoke spawned first.
void do_spread_to_adjacent_cells(World& world, Thing& smoke) {
  if (!gen::is_hash_interval_tick(world.tick(), smoke.id, kSmokeUpdateIntervalTicks)) return;
  SmokeState& state = smoke_state(smoke);
  for (const SmokeTransfer& transfer : state.transfers) {
    Thing& target = transfer.target != nullptr ? *transfer.target : spawn_smoke(world, transfer.position);
    update_density_by(smoke, -transfer.amount);
    update_density_by(target, transfer.amount);
  }
  state.transfers.clear();
}

// RestUtility.WakeUp: a laying pawn that is not downed ends its job, and
// CompCanBeDormant wakes (mindState.hibernationEndedTick has no reader in a
// fight). No job of the sim's sleeps, so a pawn that is not awake is
// unconscious, hence downed.
void wake_up(World& world, Pawn& pawn) {
  if (!pawn.downed()) {
    throw std::logic_error(describe(pawn) + ": RestUtility.WakeUp of a sleeping pawn in black smoke is not ported");
  }
  if (pawn.def->comp_properties<CompProperties_CanBeDormant>() != nullptr) wake_up_dormant_thing(world, pawn);
}

// Smoke.ApplyHediffs.
void apply_hediffs(World& world, const Thing& smoke, Pawn& pawn) {
  const SmokeDefs& defs = defs_of(world);
  const float density = smoke_state(smoke).density;
  const float base_target_severity = mathf::pow(density / kLethalAirPpm, 1.25f);
  const float base_severity_rate = kInhalationPerSec * density / kSmokeMaxDensity;
  if (race_props(pawn).flesh_type == &defs.insectoid) {
    if (density > kSmokeMaxDensity * kBugConfusePercent) {
      throw std::logic_error(describe(pawn) + ": an insectoid's WanderConfused in black smoke (Smoke.ApplyHediffs) "
                                              "is not ported");
    }
    return;
  }
  if (humanlike(pawn) && world.listener != nullptr) world.listener->ce_notify_should_equip_gas_mask(world, pawn, false);
  const float sensitivity = world.stats->stat_value(pawn, defs.smoke_sensitivity, true);
  float breathing = health::capacity_level(world, pawn, defs.breathing);
  const HediffRecord* inhalation = health::first_hediff_of_def(pawn, defs.smoke_inhalation);
  const float cur_severity = inhalation != nullptr ? inhalation->severity : 0.0f;
  if (breathing < 0.01f) breathing = 0.01f;
  float target_severity = sensitivity / breathing * base_target_severity;
  if (target_severity > 1.5f) target_severity = 1.5f;
  const float severity_delta = target_severity - cur_severity;
  const bool downed = pawn.downed();
  const bool is_awake = awake(world, pawn);
  // Mathf.Pow of a negative delta is NaN, which no comparison below passes.
  float severity_rate = base_severity_rate * sensitivity / breathing * mathf::pow(severity_delta, 1.5f);
  if (downed) severity_rate /= 100.0f;
  if (!is_awake) {
    severity_rate /= 2.0f;
    // C# compares the float with the double 0.1.
    if (static_cast<double>(cur_severity) > 0.1) wake_up(world, pawn);
  }
  if (severity_rate > 0.0f && severity_delta > 0.0f) {
    health::adjust_severity(world, pawn, defs.smoke_inhalation, severity_rate);
  }
}

}  // namespace

SmokeState& smoke_state(Thing& smoke) {
  if (!smoke.smoke.has_value()) throw std::logic_error(describe(smoke) + " is not Combat Extended's Smoke");
  return *smoke.smoke;
}

const SmokeState& smoke_state(const Thing& smoke) {
  if (!smoke.smoke.has_value()) throw std::logic_error(describe(smoke) + " is not Combat Extended's Smoke");
  return *smoke.smoke;
}

Thing* smoke_at(const World& world, Cell cell) {
  for (Thing* thing : gen_grid::get_thing_list(cell, world.map())) {
    if (thing->def->category == ThingCategory::Gas) return thing;
  }
  return nullptr;
}

Thing& spawn_smoke(World& world, Cell cell) {
  const ThingDef& def = defs_of(world).black_smoke;
  Thing& smoke = make_thing(world, &def);
  // RimWorld.Gas.SpawnSetup, before Thing.SpawnSetup: the cell's gas goes.
  while (Thing* gas = smoke_at(world, cell)) destroy(world, *gas);
  spawn(world, smoke, cell);
  Rand rand = detail::open_stream(world, smoke, rng::kCeSmoke);
  const GasProperties& gas = def.gas.value();
  smoke_state(smoke).destroy_tick =
      world.tick() + ticks::seconds_to_ticks(rand.range(gas.expire_seconds.min, gas.expire_seconds.max));
  // graphicRotationSpeed is drawing; it is drawn.
  static_cast<void>(rand.range(-gas.rotation_speed, gas.rotation_speed));
  return smoke;
}

void update_density_by(Thing& smoke, float diff) {
  SmokeState& state = smoke_state(smoke);
  state.density = mathf::clamp(state.density + diff, 0.0f, kSmokeMaxDensity);
}

void fire_tick_postfix(World& world, Fire& fire) {
  if (!fire.spawned || !gen::is_hash_interval_tick(world.tick(), fire.id, kSmokeUpdateIntervalTicks) ||
      !world.map().roof_grid().roofed(fire.position)) {
    return;
  }
  if (Thing* existing = smoke_at(world, fire.position); is_smoke(existing)) {
    update_density_by(*existing, kSmokeDensityPerInterval);
  } else {
    update_density_by(spawn_smoke(world, fire.position), kSmokeDensityPerInterval);
  }
}

void smoke_tick_interval(World& world, Thing& smoke, int delta) {
  SmokeState& state = smoke_state(smoke);
  if (state.density > kDensityDissipationThreshold) {
    state.destroy_tick += delta;
    const float dissipation = mathf::max(0.001f, state.density * 0.00001f) * static_cast<float>(delta);
    if (state.density > kAshMinDensity) {
      // Rand.Range(0, (int)MaxDensity) < dissipation makes Filth_Ash
      // (FilthMaker.TryMakeFilth, FilthSourceFlags.None), which the sim does
      // not make (docs/ARCHITECTURE.md, Deferred (combat)); the chance is drawn.
      Rand rand = detail::open_stream(world, smoke, rng::kCeSmoke);
      static_cast<void>(static_cast<float>(rand.range(0, static_cast<int>(kSmokeMaxDensity))) < dissipation);
    }
    state.density -= dissipation;
  }
  if (gen::is_hash_interval_tick(world.tick(), smoke.id, kNotifySmokeInterval, delta)) {
    notify_smoke_at(world, smoke.position, state.density / kSmokeMaxDensity);
  }
  // RimWorld.Gas.TickInterval; graphicRotation is drawing.
  if (state.destroy_tick <= world.tick()) destroy(world, smoke);
}

void black_smoke_tracker_tick(World& world) {
  const ThingDef* def = world.pack().derived<BlackSmokeDef>().def;
  if (def == nullptr) return;
  // The tracker's list is the map lister's list of the def: Register in
  // Smoke.SpawnSetup and Unregister in DeSpawn keep the lister's order.
  // Indexing the live list follows the game's for loop when a spread spawns
  // a smoke (appended) or wipes one (removed).
  const std::vector<Thing*>& smokes = world.map().lister_things().things_of_def(def);
  // Parallel.ForEach runs ParallelTick on the thread pool, its
  // InRandomOrder draws racing on Verse.Rand: here in the tracker's order,
  // each smoke on its own stream (docs/ARCHITECTURE.md, Combat Extended
  // explosives, Approximations).
  for (std::size_t i = 0; i < smokes.size(); ++i) parallel_tick(world, *smokes[i]);
  for (std::size_t i = 0; i < smokes.size(); ++i) do_spread_to_adjacent_cells(world, *smokes[i]);
}

void pawn_smoke_effects_tick_interval(World& world, Pawn& pawn, int delta) {
  if (!pawn.spawned || !gen::is_hash_interval_tick(world.tick(), pawn.id, kGasCheckInterval, delta)) return;
  if (Thing* gas = smoke_at(world, pawn.position); is_smoke(gas)) apply_hediffs(world, *gas, pawn);
}

}  // namespace rwsim::combat::ce
