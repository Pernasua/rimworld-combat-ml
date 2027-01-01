#include <memory>
#include <utility>
#include <vector>

#include "rwsim/ai/ai.hpp"
#include "rwsim/ai/job_driver.hpp"
#include "rwsim/ai/job_tracker.hpp"
#include "rwsim/ai/pawn_util.hpp"
#include "rwsim/combat/combat.hpp"
#include "rwsim/data/job_defs.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/world/gen_grid.hpp"
#include "rwsim/world/gen_radial.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim {

void ai_on_jobs_damage_taken(World& world, AiContext& ctx, Pawn& pawn, const DamageInfo& dinfo) {
  jobs_notify_damage_taken(world, ctx, pawn, dinfo);
}

void ai_on_mind_damage_taken(World& world, AiContext& ctx, Pawn& pawn, const DamageInfo& dinfo) {
  mind_notify_damage_taken(world, ctx, pawn, dinfo);
}

void ai_on_pawn_downed_before_drop(World& world, AiContext& ctx, Pawn& pawn) {
  if (pawn.in_mental_state() && pawn.mental_state_def()->recover_from_downed) {
    recover_from_mental_state(world, ctx, pawn);
  }
  pawn.ai.mind.dropped_weapon = nullptr;
  pawn.ai.mind.next_move_order_is_crawl_break = true;
}

void remember_dropped_weapon(Pawn& pawn, Thing* weapon) { pawn.ai.mind.dropped_weapon = weapon; }

void ai_on_pawn_downed(World& world, AiContext& ctx, Pawn& pawn, const DamageInfo* dinfo) {
  // Pawn_HealthTracker.MakeDowned's ai steps after the drops, in its order.
  // PawnUtility.DutyActiveWhenDown(onlyInBed: true): no pawn is in a bed.
  // LordJob_ShamblerSwarm keeps a crawling attacker in the group.
  if (!can_attack_while_crawling(pawn) || !health::can_crawl(world, pawn)) {
    clear_mind(world, ctx, pawn, true, false);
    lord_notify_pawn_lost(world, ctx, pawn, PawnLostCondition::Incapped, dinfo);
  }
  if (pawn.drafted) set_drafted(world, ctx, pawn, false);
  // Pawn.Notify_Downed reaches only comps.
  lord_notify_pawn_downed(world, ctx, pawn);
}

void ai_on_pawn_despawning(World& world, AiContext& ctx, Pawn& pawn) {
  if (pawn.ai.cur_job.has_value()) stop_all(world, ctx, pawn);
}

void ai_on_pawn_despawned(World&, AiContext&, Pawn& pawn) { pawn.ai.mind.dropped_weapon = nullptr; }

void ai_on_equipment_verb_lost(World& world, AiContext& ctx, Pawn& pawn) {
  if (cur_job_def(pawn) == &job_def(world, "AttackStatic")) end_current_job(world, ctx, pawn, JobCondition::Incompletable);
}

void ai_on_primary_equipped(World&, AiContext&, Pawn& pawn) { pawn.ai.mind.dropped_weapon = nullptr; }

void ai_on_pather_arrived(World&, AiContext&, Pawn& pawn) {
  if (!pawn.ai.cur_job.has_value()) return;
  if (const std::shared_ptr<JobDriver> driver = pawn.ai.cur_driver) driver->notify_pather_arrived();
}

void ai_on_pather_failed(World&, AiContext&, Pawn& pawn) {
  if (!pawn.ai.cur_job.has_value()) return;
  if (const std::shared_ptr<JobDriver> driver = pawn.ai.cur_driver) driver->notify_pather_failed();
}

void ai_on_pather_blocked_by_hostile_pawn(World& world, AiContext& ctx, Pawn& pawn, Pawn& blocker) {
  // Pawn_PathFollower.PatherTick: Pawn.CanAttackWhenPathingBlocked is
  // !IsAwokenCorpse, true in the sim.
  if (combat::try_get_attack_verb(world, pawn, &blocker)) {
    Job job = make_job(ctx, job_def(world, "AttackMelee"), LocalTarget(&blocker));
    job.max_num_melee_attacks = 1;
    job.expiry_interval = 300;
    StartJobParams params;
    params.last_job_end_condition = JobCondition::Incompletable;
    start_job(world, ctx, pawn, std::move(job), params);
  } else {
    end_current_job(world, ctx, pawn, JobCondition::Incompletable);
  }
}

void ai_on_pather_blocked_by_building(World& world, AiContext& ctx, Pawn& pawn, Thing& building) {
  // Pawn_PathFollower.MakeBashBlockerJob.
  Job job = make_job(ctx, job_def(world, "AttackMelee"), LocalTarget(&building));
  job.expiry_interval = 300;
  StartJobParams params;
  params.last_job_end_condition = JobCondition::Incompletable;
  start_job(world, ctx, pawn, std::move(job), params);
}

void ai_on_stance_changed(World&, AiContext&, Pawn& pawn) {
  if (const std::shared_ptr<JobDriver> driver = pawn.ai.cur_driver) driver->notify_stance_changed();
}

void ai_on_clamor_heard(World& world, AiContext& ctx, Pawn& hearer, Thing& source, const ClamorDef& type) {
  // Pawn.HearClamor. Pawn.Deathresting and IsSelfShutdown are outside a
  // fight. Each branch that tells the lord does so last
  // (Pawn.NotifyLordOfClamor).
  if (hearer.dead() || hearer.downed()) return;
  const std::string& name = type.def_name;
  const Faction* player = world.player_faction();
  const bool of_player = player != nullptr && hearer.faction == player->id;
  const bool awake = combat::awake(world, hearer);
  if (name == "Movement" || name == "BabyCry") {
    // Pawn.CheckForDisturbedSleep is a mood thought.
    lord_notify_clamor(world, ctx, hearer, source, type);
    return;
  }
  if (name == "Harm") {
    if (!of_player && !awake && hearer.faction == source.faction && hearer.host_faction == kNoFaction) {
      // Pawn_MindState.canSleepTick is sleep state, outside a fight.
      if (hearer.ai.cur_job.has_value()) end_current_job(world, ctx, hearer, JobCondition::InterruptForced);
      lord_notify_clamor(world, ctx, hearer, source, type);
    }
    return;
  }
  if (name == "Construction") {
    if (!of_player && !awake && hearer.faction != source.faction && hearer.host_faction == kNoFaction) {
      if (hearer.ai.cur_job.has_value()) end_current_job(world, ctx, hearer, JobCondition::InterruptForced);
      lord_notify_clamor(world, ctx, hearer, source, type);
    }
    return;
  }
  if (name == "Ability") {
    if (of_player || hearer.faction == source.faction || hearer.host_faction != kNoFaction) return;
    if (!awake && hearer.ai.cur_job.has_value()) end_current_job(world, ctx, hearer, JobCondition::InterruptForced);
    lord_notify_clamor(world, ctx, hearer, source, type);
    return;
  }
  if (name == "Impact") {
    // The animal panic response to nearby impacts and canSleepTick
    // are separate from waking the hearer and notifying its lord.
    if (hearer.ai.cur_job.has_value() && !awake) end_current_job(world, ctx, hearer, JobCondition::InterruptForced);
    lord_notify_clamor(world, ctx, hearer, source, type);
  }
}

void ai_on_engaged_target(World& world, AiContext&, Pawn& pawn) { mind_notify_engaged_target(world, pawn); }

void ai_on_attacked_target(World& world, AiContext& ctx, Pawn& pawn, const LocalTarget& target) {
  mind_notify_attacked_target(world, pawn, target);
  mental_state_notify_attacked_target(world, ctx, pawn, target);
}

void ai_on_dangerous_exploder_about_to_explode(World& world, AiContext& ctx, Pawn& pawn, Thing& exploder) {
  mind_notify_dangerous_exploder_about_to_explode(world, ctx, pawn, exploder);
}

void ai_on_jobs_stop_all(World& world, AiContext& ctx, Pawn& pawn) { stop_all(world, ctx, pawn); }

void ai_on_pawn_teleported(World& world, AiContext& ctx, Pawn& pawn) {
  if (!pawn.ai.cur_job.has_value()) return;
  end_current_job(world, ctx, pawn, JobCondition::InterruptForced, pawn.ai.cur_job->start_tick != world.tick());
}

void ai_on_vomit(World& world, AiContext& ctx, Pawn& pawn) {
  StartJobParams params;
  params.last_job_end_condition = JobCondition::InterruptForced;
  params.resume_cur_job_afterwards = true;
  start_job(world, ctx, pawn, make_job(ctx, job_def(world, "Vomit")), params);
}

void ai_on_disoriented(World& world, AiContext& ctx, Pawn& pawn, float wander_radius, int wander_duration_ticks) {
  const Map& map = *pawn.map;
  std::vector<Cell> cells;
  const int count = gen_radial::num_cells_in_radius(wander_radius);
  const auto& pattern = gen_radial::radial_pattern();
  for (int i = 1; i < count; ++i) {
    const Cell c = pattern[static_cast<std::size_t>(i)] + pawn.position;
    if (gen_grid::standable(c, map) && pawn_can_reach(pawn, LocalTarget(c), PathEndMode::OnCell, Danger::Unspecified)) {
      cells.push_back(c);
    }
  }
  // GenCollection.RandomElementWithFallback: Invalid when no cell qualifies.
  if (cells.empty()) return;
  const Cell cell = cells[static_cast<std::size_t>(pawn_rand(world, pawn).range(0, static_cast<int>(cells.size())))];
  // The thought bubble mote is drawing.
  Job job = make_job(ctx, job_def(world, "GotoMindControlled"), LocalTarget(cell));
  job.expiry_interval = wander_duration_ticks;
  StartJobParams params;
  params.last_job_end_condition = JobCondition::InterruptForced;
  params.resume_cur_job_afterwards = true;
  start_job(world, ctx, pawn, std::move(job), params);
}

void ai_on_melee_threat(World& world, AiContext&, Pawn& target, Pawn& attacker) {
  target.ai.mind.melee_threat = &attacker;
  target.ai.mind.last_melee_threat_harm_tick = world.tick();
}

void ai_on_melee_sidearm_drawn(World& world, AiContext& ctx, Pawn& target, Pawn& attacker) {
  // SimpleSidearms.WeaponAssingment.doCQC only replaces a still-active
  // fire order against someone else. Removing a gun can already have ended it.
  if (target.ai.mind.enemy_target == &attacker || cur_job_def(target) != &job_def(world, "AttackStatic")) return;
  Job job = make_job(ctx, job_def(world, "AttackMelee"), LocalTarget(&attacker));
  job.max_num_melee_attacks = 1;
  job.expiry_interval = 200;
  try_take_ordered_job(world, ctx, target, std::move(job), JobTag::Misc);
}

}  // namespace rwsim
