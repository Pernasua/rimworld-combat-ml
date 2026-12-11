#include "rwsim/ai/ai.hpp"
#include "rwsim/ai/abilities.hpp"
#include "rwsim/ai/drugs.hpp"
#include "rwsim/ai/packs.hpp"
#include "rwsim/ai/pawn_util.hpp"
#include "rwsim/combat/combat.hpp"
#include "rwsim/data/job_defs.hpp"
#include "rwsim/world/game_null_reference.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim {

namespace {

// The wait an Idle intent holds: Wait_Combat for a drafted pawn, as
// JobGiver_Orders gives it, and Wait for any other pawn, since
// JobDriver_Wait ends an eternal Wait_Combat of a pawn that is not drafted.
const JobDef& idle_wait_def(const World& world, const Pawn& pawn) {
  return job_def(world, pawn.drafted ? "Wait_Combat" : "Wait");
}

}  // namespace

bool apply_command(World& world, AiContext& ctx, Pawn& pawn, const Command& command) {
  if (command.kind == CommandKind::Continue) return true;
  // A pawn that cannot act takes no command (the env masks it).
  if (pawn.dead() || pawn.downed() || !pawn.spawned) return false;
  switch (command.kind) {
    case CommandKind::Continue:
      return true;
    case CommandKind::Idle: {
      pawn.ai.intent = PawnIntent{IntentKind::Idle, LocalTarget::invalid(), VerbRef{}};
      // The player order path cancels an aim only when it replaces the job;
      // a drafted pawn already waiting on its cell keeps its job
      // (TryTakeOrderedJob's JobIsSameAs), so Idle ends the aim itself where
      // an order would be allowed to interrupt.
      // Pawn.CurJob?.def.forceCompleteBeforeNextJob: a cleared job's def is
      // null.
      if (cur_job_cleared(pawn)) {
        throw GameNullReference("the Idle order to " + describe(pawn) + ", whose job is cleared");
      }
      const bool force_complete = pawn.ai.cur_job.has_value() && pawn.ai.cur_job->def->force_complete_before_next_job;
      if (is_current_job_player_interruptible(world, pawn) && !force_complete) {
        combat::cancel_busy_stance(world, pawn, combat::BusyCancelMode::Soft);
      }
      Job wait = make_job(ctx, idle_wait_def(world, pawn), LocalTarget(pawn.position));
      return try_take_ordered_job(world, ctx, pawn, std::move(wait), JobTag::Misc);
    }
    case CommandKind::Move: {
      const Cell cell = command.target.cell_of();
      if (!cell.is_valid() || !pawn_can_goto(pawn, cell)) return false;
      pawn.ai.intent = PawnIntent{IntentKind::Move, LocalTarget(cell), VerbRef{}};
      return pawn_goto_action(world, ctx, pawn, cell, best_ordered_goto_dest_near(world, cell, pawn));
    }
    case CommandKind::Attack: {
      if (!command.target.is_valid() || !command.verb.is_valid()) return false;
      std::optional<Job> job = force_target_job(world, ctx, pawn, command.verb, command.target);
      if (!job) return false;
      job->prevent_friendly_fire = command.prevent_friendly_fire;
      pawn.ai.intent = PawnIntent{IntentKind::Attack, command.target, command.verb};
      return try_take_ordered_job(world, ctx, pawn, std::move(*job), JobTag::Misc);
    }
    case CommandKind::UseAbility:
      // A carried combat drug takes the same action: use_drug behind
      // drug_use_refusal (ai/drugs.hpp).
      if (command.drug != nullptr) return use_drug(world, ctx, pawn, *command.drug) == DrugRefusal::None;
      // A worn pack's verb takes the same action: use_pack behind combat's
      // pack_use_refusal (ai/packs.hpp).
      if (command.verb.source == VerbSource::Apparel) {
        return use_pack(world, ctx, pawn, command.verb, command.target) == combat::PackRefusal::None;
      }
      return queue_casting_job(world, ctx, pawn, command.ability, command.target, command.destination) ==
             combat::CastRefusal::None;
  }
  return false;
}

void set_intent(Pawn& pawn, const PawnIntent& intent) { pawn.ai.intent = intent; }

}  // namespace rwsim
