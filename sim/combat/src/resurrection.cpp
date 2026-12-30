#include "rwsim/combat/resurrection.hpp"

#include "internal.hpp"
#include "rwsim/combat/combat.hpp"
#include "rwsim/combat/mech_support.hpp"
#include "rwsim/combat/rng_purposes.hpp"
#include "rwsim/core/ticks.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/hediff_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/world/gen_grid.hpp"
#include "rwsim/world/gen_place.hpp"
#include "rwsim/world/listener.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/thing_lifecycle.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim::combat {
namespace {

const HediffRecord* death_refusal(const Pawn& pawn) {
  for (const auto& condition : pawn.health.hediffs) {
    if (condition.death_refusal_uses > 0) return &condition;
  }
  return nullptr;
}

}  // namespace

int death_refusal_uses(const Pawn& pawn) {
  const auto* condition = death_refusal(pawn);
  return condition ? condition->death_refusal_uses : 0;
}

bool revival_pending(const Pawn& pawn) {
  if (!pawn.dead() || !pawn.holder || pawn.holder->kind != ThingKind::Corpse) return false;
  const auto& corpse = static_cast<const Corpse&>(*pawn.holder);
  return corpse.spawned && corpse.refusal_due_tick >= 0;
}

void leave_revivable_corpse(World& world, Pawn& pawn, Cell cell, bool near) {
  if (!race_props(pawn).has_corpse) return;
  // Colonists use the player's gizmo. Only the AI starts the warmup on its own.
  const bool manual = is_colonist(world, pawn) && (pawn.host_faction == kNoFaction || pawn.is_slave());
  const bool automatic = !manual && death_refusal(pawn);
  if (!automatic && !can_be_raised_by_mech(world, pawn)) return;

  auto& corpse = static_cast<Corpse&>(make_thing(world, &world.corpse_def(*pawn.def)));
  corpse.inner_pawn = &pawn;
  pawn.holder = &corpse;
  if (automatic) {
    Rand rand = detail::open_stream(world, pawn, rng::kDeathRefusal);
    corpse.refusal_due_tick = world.tick() + ticks::seconds_to_ticks(rand.range(1.0f, 2.0f));
  }
  if (!near) {
    spawn(world, corpse, cell);
    return;
  }
  if (try_place_thing(world, corpse, cell, ThingPlaceMode::Near)) return;
  if (cell.in_bounds(world.map().size()) && !gen_grid::impassable(cell, world.map())) {
    spawn(world, corpse, cell);
    return;
  }
  corpse.inner_pawn = nullptr;
  pawn.holder = nullptr;
  destroy(world, corpse);
}

// ResurrectionUtility.TryResurrect preserves the original pawn and its ID.
void resurrect(World& world, Corpse& corpse) {
  Pawn& pawn = *corpse.inner_pawn;
  const Cell position = corpse.position;
  corpse.inner_pawn = nullptr;
  pawn.holder = nullptr;
  destroy(world, corpse);
  pawn.destroyed = false;
  health::resurrect(world, pawn);
  spawn(world, pawn, position);
  world.listener->pawn_resurrected(world, pawn);
}

// Hediff_DeathRefusal.TickRare checks both timers on the corpse's 250-tick
// cadence. The second timer starts when the first one is actually observed.
void corpse_tick_rare(World& world, Corpse& corpse) {
  if (corpse.refusal_due_tick < 0 || world.tick() < corpse.refusal_due_tick) return;
  Pawn& pawn = *corpse.inner_pawn;
  if (corpse.spent_refusal_id < 0) {
    for (auto& condition : pawn.health.hediffs) {
      if (condition.death_refusal_uses == 0) continue;
      --condition.death_refusal_uses;
      corpse.spent_refusal_id = condition.load_id;
      break;
    }
    if (corpse.spent_refusal_id < 0) {
      corpse.refusal_due_tick = -1;
      return;
    }
    corpse.refusal_due_tick = world.tick() + 3 * ticks::kPerSecond;
    return;
  }

  const int spent = corpse.spent_refusal_id;
  resurrect(world, corpse);
  auto* condition = health::find_hediff(pawn, spent);
  if (condition && condition->death_refusal_uses == 0) {
    health::hediff_severity_set(world, pawn, *condition, 0.0f);
  }
  health::add_hediff(world, pawn, world.pack().get<HediffDef>("DeathRefusalSickness"));
}

}  // namespace rwsim::combat
