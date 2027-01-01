#include "rwsim/combat/combat.hpp"
#include "internal.hpp"

#include "rwsim/combat/sidearms.hpp"
#include "rwsim/world/listener.hpp"

namespace rwsim::combat {
namespace {

// Stance_Busy.Expire, with Stance_Warmup.Expire's WarmupComplete first: the
// stance becomes Mobile only while it is still the current one, since the
// warmup's cast normally sets a cooldown.
void expire(World& world, Pawn& pawn) {
  Stance& stance = pawn.combat.stance;
  const int serial = pawn.combat.stance_serial;
  if (stance.kind == StanceKind::Warmup && stance.verb.is_valid()) {
    detail::warmup_complete(world, pawn, stance.verb);
  }
  if (pawn.combat.stance_serial == serial) detail::set_stance(world, pawn, Stance{});
}

// Stance_Busy.StanceTick: the countdown pauses while the pawn is stunned.
void busy_stance_tick(World& world, Pawn& pawn) {
  if (pawn.combat.stunner.stunned()) return;
  --pawn.combat.stance.ticks_left;
  if (pawn.combat.stance.ticks_left <= 0) expire(world, pawn);
}

// Stance_Warmup.StanceTick: unless stunned, the aim ends when a target that
// was standing at the start goes down, or when the target thing is gone or
// the verb can no longer hit it from the pawn's cell; aiming at the pawn's
// enemy target counts as engaging it.
void warmup_stance_tick(World& world, Pawn& pawn) {
  const Stance stance = pawn.combat.stance;
  if (!pawn.combat.stunner.stunned()) {
    const Pawn* target_pawn = stance.focus.thing != nullptr ? as_pawn(*stance.focus.thing) : nullptr;
    if (!stance.target_started_downed && target_pawn != nullptr && target_pawn->downed()) {
      detail::set_stance(world, pawn, Stance{});
      return;
    }
    if (stance.focus.has_thing() &&
        (!stance.focus.thing->spawned || !stance.verb.is_valid() ||
         !can_hit_target_from(world, pawn, stance.verb, pawn.position, stance.focus))) {
      detail::set_stance(world, pawn, Stance{});
      return;
    }
    if (detail::same_target(stance.focus, LocalTarget(pawn.ai.mind.enemy_target)) && world.listener != nullptr) {
      world.listener->engaged_target(world, pawn);
    }
  }
  busy_stance_tick(world, pawn);
  if (world.simple_sidearms && pawn.combat.stance.kind == StanceKind::Warmup) {
    check_ranged_sidearms(world, pawn);
  }
}

}  // namespace

namespace detail {

void set_stance(World& world, Pawn& pawn, Stance stance) {
  pawn.combat.stance = stance;
  ++pawn.combat.stance_serial;
  if (world.listener != nullptr) world.listener->stance_changed(world, pawn);
}

Stance make_busy_stance(const World& world, StanceKind kind, int ticks, LocalTarget focus, VerbRef verb) {
  Stance stance;
  stance.kind = kind;
  stance.ticks_left = ticks;
  stance.started_tick = world.tick();
  stance.focus = focus;
  stance.verb = verb;
  if (kind == StanceKind::Warmup && focus.thing != nullptr) {
    if (const Pawn* target = as_pawn(*focus.thing)) stance.target_started_downed = target->downed();
  }
  return stance;
}

}  // namespace detail

void cancel_busy_stance(World& world, Pawn& pawn, BusyCancelMode mode) {
  if (mode == BusyCancelMode::Soft && pawn.combat.stance.kind != StanceKind::Warmup) return;
  detail::set_stance(world, pawn, Stance{});
}

void pawn_tick(World& world, Pawn& pawn) {
  if (!pawn.spawned) return;
  // VerbTracker.VerbsTick of the pawn's own tracker, then
  // Pawn_NativeVerbs.NativeVerbsTick (its instances come last). Hediff and
  // terrain verbs tick with other trackers in the game
  // (HediffComp_VerbGiver.CompPostTick, never for the terrain); they are
  // single-shot melee verbs, which are never still bursting at a tick, so the
  // order makes no difference.
  // Verb.VerbTick does nothing for a verb that is not bursting.
  for (std::size_t i = 0; i < pawn.combat.verbs.size(); ++i) {
    const VerbInstance& verb = pawn.combat.verbs[i];
    if (verb.state != VerbState::Bursting) continue;
    if (verb.ref.source == VerbSource::Equipment || verb.ref.source == VerbSource::Apparel) continue;
    detail::verb_tick(world, pawn, verb.ref);
  }
  if (!pawn.spawned) return;
  // Pawn_StanceTracker.StanceTrackerTick.
  detail::stun_handler_tick(pawn.combat.stunner, pawn);
  detail::stagger_handler_tick(pawn);
  switch (pawn.combat.stance.kind) {
    case StanceKind::Mobile:
      break;
    case StanceKind::Warmup:
      warmup_stance_tick(world, pawn);
      break;
    case StanceKind::Cooldown:
      busy_stance_tick(world, pawn);
      break;
  }
  if (pawn.combat.full_body_busy()) pawn.combat.last_tick_full_body_busy = world.tick();
}

}  // namespace rwsim::combat
