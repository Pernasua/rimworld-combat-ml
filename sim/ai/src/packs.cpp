#include "rwsim/ai/packs.hpp"

#include <stdexcept>
#include <utility>

#include "rwsim/ai/ai_context.hpp"
#include "rwsim/ai/draft.hpp"
#include "rwsim/ai/job_tracker.hpp"
#include "rwsim/ai/orders.hpp"
#include "rwsim/ai/pawn_util.hpp"
#include "rwsim/combat/combat.hpp"
#include "rwsim/data/job_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/world/faction.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim {

namespace {

// Pawn.drafter is not null: PawnComponentsUtility.AddAndRemoveDynamicComponents
// gives a spawned humanlike of the player's faction a draft controller
// (colony mechs are deferred with mechanitors).
bool has_draft_controller(const World& world, const Pawn& pawn) {
  const Faction* player = world.player_faction();
  return player != nullptr && pawn.faction == player->id && race_props(pawn).humanlike();
}

}  // namespace

combat::PackRefusal use_pack(World& world, AiContext& ctx, Pawn& pawn, VerbRef verb, LocalTarget target) {
  const combat::PackRefusal refusal = combat::pack_use_refusal(world, pawn, verb, target);
  if (refusal != combat::PackRefusal::None) return refusal;
  const std::optional<combat::VerbInfo> info = combat::verb_info(world, pawn, verb, target);
  if (!info->properties->targetable) {
    // Targeter.BeginTargeting: TryStartCastOn(Caster) with the defaults.
    static_cast<void>(combat::start_attack(world, pawn, verb, LocalTarget(&pawn)));
    return combat::PackRefusal::None;
  }
  // Targeter.OrderVerbForceTarget: Verb.OrderForceTarget (the order's
  // feedback fleck is drawing).
  static_cast<void>(order_force_target(world, ctx, pawn, verb, target));
  return combat::PackRefusal::None;
}

void ai_on_pawn_flyer_take_off(World& world, AiContext& ctx, Pawn& pawn) {
  if (pawn.ai.cur_job.has_value()) {
    if (pawn.ai.cur_job->def == &job_def(world, "CastJump")) {
      end_current_job(world, ctx, pawn, JobCondition::Succeeded);
    } else {
      suspend_current_job(world, ctx, pawn, JobCondition::InterruptForced);
    }
  }
  pawn.ai.flight_jobs = capture_and_clear_job_queue(world, ctx, pawn);
}

void ai_on_pawn_flyer_landed(World& world, AiContext& ctx, Pawn& pawn, bool was_drafted, bool could_fire_at_will) {
  if (has_draft_controller(world, pawn)) {
    set_drafted(world, ctx, pawn, was_drafted);
    set_fire_at_will(world, pawn, could_fire_at_will);
  }
  if (!pawn.ai.flight_jobs.has_value()) throw std::logic_error(describe(pawn) + " landed without taking off");
  std::vector<QueuedJob> captured = std::move(*pawn.ai.flight_jobs);
  pawn.ai.flight_jobs.reset();
  restore_captured_jobs(world, ctx, pawn, std::move(captured));
  check_for_job_override(world, ctx, pawn, 0.0f, false);
}

}  // namespace rwsim
