#pragma once

// Scripted controllers (DESIGN.md "Opponents"; SIM-BUILD-PLAYBOOK Override
// 5): bots that drive their pawns through the same action law as the policy,
// decide at the same decision points, and act only through legal actions
// (BotSenses checks each: an Attack the mask's attack_legal allows, on an
// enemy row or a structure row, or under Combat Extended its ce_attack_legal
// in one of schema v3_ce's verb slots, which also sets the slot's aim mode;
// a Move to a standable, unoccupied, reservable, reachable cell inside the
// allowed area; a Use ability its usable's own query allows). They read the
// same structures the observation is built from (context, targets, candidate
// cells) or the live state beneath them, under full map awareness; the cheap
// ones skip the travel flood and the candidates. The vanilla anchor is a team
// with no controller.
//
// Every bot keeps a warmup it is in on an enemy it may still attack (a new
// intent ends the job, and Pawn_StanceTracker.CancelBusyStanceSoft throws the
// warmup away), walks its path toward an enemy rather than a straight line,
// and breaches when no path reaches the enemy: it attacks the structure row
// PawnPathUtility.FirstBlockingBuilding names (shot from where it stands,
// else struck in melee), else walks beside it. A Move goes to a cell no
// friendly pawn reserved (Pawn_PathFollower.StartPath fails one that is, and
// the job tracker waits 250 ticks).
//
//   rush             Attack the nearest standing enemy when a verb can hit it
//                    (a melee pawn strikes at once), else advance on it.
//   hold             Attack the nearest enemy it can hit from where it stands
//                    (a melee pawn: one next to it), else Move back to its
//                    post (its start cell, then the cell it last attacked
//                    from), where the held Wait_Combat fires at targets of
//                    opportunity; with nothing to attack for 1,200 ticks it
//                    advances on the nearest enemy until it can.
//   range            Keep the nearest enemy near 0.8 of the primary verb's
//                    range: retreat to 0.8 when an enemy that can hit it
//                    stands within 0.6 of the range (to a cell that still has
//                    the shot), Attack when it can hit, else advance to 0.8
//                    of the range.
//   focus            The team's target is the standing enemy with the lowest
//                    summary health (ties by id); a pawn attacks the weakest
//                    enemy it can hit, else advances on the target.
//   killbox_camper   Defending, holds the base: ranged pawns take the firing
//                    line cells (or, without one, their start cells) and shoot
//                    what they can hit from inside the defender cells, melee
//                    pawns block the chokes and strike only adjacent enemies,
//                    and no pawn orders a move outside its posts. Away from
//                    its base (a raid, a skirmish) it besieges: a ranged pawn
//                    holds a cell from which it hits an enemy, else takes the
//                    best covered candidate cell that does, else advances; a
//                    melee pawn guards the nearest ranged teammate.
//   door_peeker      When an enemy aims at it, fires first when its own
//                    warmup ends before the enemy's, else steps back to a
//                    0-LoS peek cell (queued behind its own cooldown); when
//                    free, fires at what it can hit, else steps to the best
//                    firing cell while no enemy aims at it, else advances.
//   deathball_focus  The team fires at one enemy: the one with the highest
//                    damage per second (a quarter when it reaches no teammate)
//                    times the team's expected damage per second on it over
//                    its effective health (summary health times one plus its
//                    sharp armor), held until another scores 1.5 times more.
//                    Every pawn that can hit it attacks it (from a covered
//                    candidate cell first when it stands in the open beyond
//                    15 cells), the others the next best they can hit; in
//                    contact, a pawn that hits nothing takes a candidate cell
//                    that sees the target; out of contact, the ball advances
//                    with a pawn more than 6 cells ahead of the team's median
//                    waiting.
//   stagger_kiter    Fires at the nearest enemy from near maximum range and
//                    steps back in the windows the enemy cannot punish: a
//                    dodge when it aims at the kiter near the edge of its
//                    reach and a cell beyond lies a shorter walk away than its
//                    warmup has left (Stance_Warmup.StanceTick drops a warmup
//                    whose target the verb can no longer hit); and, when the
//                    kiter outranges it, back toward a kept distance (2 cells
//                    beyond its reach, at least half the kiter's range) while
//                    it stands within its reach, aims at the kiter, cools
//                    down after its burst or blow, or is staggered. A step
//                    decided while the kiter reloads runs once its cooldown
//                    ends.
//
// Combat Extended's anchors (ce_bot_names; SIM-COMBAT-EXTENDED-PLAYBOOK
// Milestone C item 4) also pick an Attack's aim mode (AimedShot, Snapshot,
// SuppressFire) and use Reload, SwitchAmmo, packs and abilities. They read CE's
// state as the observation does: suppression and hunkering, crouch,
// magazine and reload, the cover a crouch on a cell rises behind (an
// embrasure beside it, else the highest partial cover around it) and CE's
// danger marks. A pawn holding a cell waits there in Wait_Combat, whose
// auto-attack fires at targets of opportunity as a drafted pawn's does.
//
//   ce_embrasure_defender
//                    Defending a base, each ranged pawn takes the free post
//                    nearest its start cell, the base's cells beside an
//                    embrasure first, then those beside sandbags or other
//                    partial cover, and fires from it: an aimed shot (a
//                    snapshot within 10 cells) at the nearest enemy that can
//                    hit back, else the nearest it can hit; a grenadier throws
//                    at the cell row with the most enemies and no ally. Away
//                    from a base it fires from where a crouch is covered,
//                    else takes the covered candidate cell within 150 ticks
//                    that hits a threat (best by the hit chances both ways);
//                    with no shot it holds its cover for 900 ticks, then
//                    advances. Below a
//                    third of its magazine it reloads where it crouches
//                    behind cover or no enemy sees it, else dips to the
//                    nearest such cell within 120 ticks, hidden ones first.
//   ce_suppress_flanker
//                    Roles, once: a gun whose suppressive burst fires at
//                    least 8 rounds suppresses (else the team's widest
//                    burst), a smoke grenade's thrower smokes, the rest
//                    flank. Every 30 ticks the team weighs each standing
//                    enemy: its danger (its damage per second times its best
//                    burst at a teammate, CE's estimate) and the team's
//                    bursts at it, each over the hits that down it (the env's
//                    down model). Its focus has the most of both, kept until
//                    another scores half again more; its menace is the most
//                    dangerous. Suppressors lay SuppressFire on the most
//                    dangerous enemy they hit, the menace and the
//                    unsuppressed first; with no line while the team is in
//                    contact they hold their cover. Smokers lob smoke on the
//                    most dangerous enemy within their throw that no smoke
//                    covers; in contact they bound toward the menace until
//                    they can throw, out of it they keep beside a suppressor.
//                    Flankers fire at the enemy their bursts down soonest,
//                    weighed up for the focus and for one aiming at them or
//                    able to hit them, aimed beyond 10 cells and snapped
//                    within, and switch to the round that penetrates its
//                    armor best while no enemy can hit them; with no shot
//                    they take the candidate cell at the widest crossfire
//                    angle on the focus once it is suppressed, hunkers or
//                    stands in smoke, else a covered firing cell. A thrower
//                    throws at the cell row with the most enemies. A pawn
//                    that shoots stays where it stands; one with nothing to
//                    do closes in with the team, waiting when 6 cells ahead
//                    of it, and in contact bounds from cover to cover. Every
//                    pawn uses its abilities and packs by what they do: one
//                    that stuns, turns berserk, weakens or harms on the
//                    menace, else the focus (a spray only where no teammate
//                    stands near), and a shield bubble, invisibility or a
//                    smoke pop on itself while an enemy aims at it or can hit
//                    it well. It reloads an empty magazine at once and tops
//                    one under 40% up while no enemy can hit it and no
//                    teammate reloads, and uses nothing while its duty's drug
//                    Ingest holds the dose in its hands. Defending a base,
//                    the team keeps inside it: its cover cells are the
//                    base's, it never flanks, and a pawn with nothing to do
//                    holds there.

#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

#include "rwsim/ai/ai_state.hpp"
#include "rwsim/env/candidates.hpp"
#include "rwsim/env/context.hpp"
#include "rwsim/env/control_table.hpp"
#include "rwsim/env/targets.hpp"
#include "rwsim/env/usable.hpp"

namespace rwsim::scenario {
struct ScenarioInstance;
}

namespace rwsim::env {

// A use a bot orders through Use ability: the usable (usable.hpp) at its
// target and, for a dual-target usable, its destination.
struct BotUse {
  Usable usable;
  LocalTarget target;
  LocalTarget destination = LocalTarget::invalid();
};

// A bot's decision, one action of the env's law as a policy's is: an intent
// (Idle, Move or Attack), with the aim mode a Combat Extended ranged Attack's
// verb slot sets on the gun (the Env sets it as it does a policy's,
// AI_Utility.TrySetAimMode); a Use ability; or neither, Continue, which keeps
// the current intent.
struct BotChoice {
  std::optional<PawnIntent> intent;
  std::optional<AimMode> aim_mode;
  std::optional<BotUse> use;

  BotChoice() = default;
  // Continue.
  BotChoice(std::nullopt_t) {}
  // The intent, or Continue for none.
  BotChoice(std::optional<PawnIntent> chosen) : intent(std::move(chosen)) {}
};

// What a bot reads for one decision, with the legality checks of its
// actions. The context is built without the travel flood; candidates()
// rebuilds it with the flood, collects the targets and generates the
// candidate cells on first use; targets() collects the targets alone.
class BotSenses {
 public:
  // The cache, when given, shares the context's, the targets' and the
  // candidates' work with the other builds of the same world state.
  BotSenses(World& world, const EpisodeView& episode, const scenario::ScenarioInstance& instance,
            const ControlEntry& entry, Pawn& pawn, ObservationCache* cache = nullptr);

  World& world() { return world_; }
  const EpisodeView& episode() const { return episode_; }
  const scenario::ScenarioInstance& instance() const { return instance_; }
  const ControlEntry& entry() const { return entry_; }
  Pawn& pawn() { return pawn_; }
  const DecisionContext& context() const { return ctx_; }
  // The candidate cells, with the travel flood and the targets they read.
  const std::vector<Candidate>& candidates();
  // The attack targets (the structure rows and their path blockers).
  const Targets& targets();

  // The nearest standing enemy (the context's first row), null for none.
  Pawn* nearest_enemy() const;
  // The primary ranged verb slot when present, else the melee slot; -1 for none.
  int main_verb_slot() const;
  float main_range() const;

  // The intents, each only when legal; nullopt otherwise.
  std::optional<PawnIntent> attack(Thing& target, int verb_slot);
  std::optional<PawnIntent> move(Cell cell);
  // Under Combat Extended (the context's combat_extended): an Attack in one
  // of schema v3_ce's verb slots (kCeVerbSlotAimedShot to kCeVerbSlotMelee)
  // on an enemy, a structure or one of the targets' cell rows, legal by the
  // mask's ce_attack_legal, with the aim mode a ranged slot sets; nullopt
  // otherwise.
  std::optional<BotChoice> ce_attack(LocalTarget target, int ce_verb_slot);
  // The pawn's usables (usable_things, in its order) and a use of one at a
  // target (the pawn itself for a Reload, a SwitchAmmo, a self pop or a
  // drug), legal by the usable's own query; nullopt otherwise.
  const std::vector<Usable>& usables();
  std::optional<BotChoice> use(const Usable& usable, LocalTarget target);
  // A move toward the goal: the first legal cell of the radial pattern
  // around the goal (within radius), nearest the goal first.
  std::optional<PawnIntent> move_near(Cell goal, float radius = 4.0f);
  // A Move to the cell at the distance from the threat along the line from
  // the threat through the pawn (or the nearest legal cell around it).
  std::optional<PawnIntent> keep_distance(const Pawn& threat, float distance);

  // The pawn warms up an attack (its Attack intent's, or the one a held
  // Wait_Combat started) on a target it may still attack with the stance's
  // verb: a new intent would end the job, and
  // Pawn_StanceTracker.CancelBusyStanceSoft would throw the warmup away.
  bool keeps_aiming();
  // A path the pawn's Goto takes (TraverseMode.ByPawn) reaches the thing to
  // touch.
  bool reachable(const Thing& target) const;
  // Toward the target along the pawn's path: a Move to the first path cell
  // within `within` cells of the target from which the main verb hits it,
  // else to the cell `cells` steps along; a Move it holds that still lies
  // ahead on the path is kept. When no path reaches the target, breach().
  std::optional<PawnIntent> advance(Thing& target, float within, int cells = kAdvanceCells);
  // Through the structure that blocks the way to the team's objective (the
  // first hostile path blocker of the structure rows): attack it with the
  // primary verb from here, else in melee, else Move beside it.
  std::optional<PawnIntent> breach();

  // The steps one advance takes: about two decision floors of walking.
  static constexpr int kAdvanceCells = 10;

 private:
  World& world_;
  const EpisodeView& episode_;
  const scenario::ScenarioInstance& instance_;
  const ControlEntry& entry_;
  Pawn& pawn_;
  ObservationCache* cache_ = nullptr;
  DecisionContext ctx_;
  bool full_ = false;
  bool targets_ready_ = false;
  Targets targets_;
  CandidateScratch scratch_;
  std::vector<Candidate> candidates_;
  bool usables_ready_ = false;
  std::vector<Usable> usables_;
};

// Whether a Move to the cell is legal for the pawn of the context: in the
// map, standable, no other standing pawn on it, inside the allowed area, and
// reachable (Reachability with the pawn's Goto traverse parameters).
bool move_target_legal(const DecisionContext& ctx, Cell cell);

class Bot {
 public:
  virtual ~Bot() = default;
  virtual std::string_view name() const = 0;
  // The pawn's action now; Continue keeps its current intent.
  virtual BotChoice decide(BotSenses& senses) = 0;
};

// The bots by name: those of bot_names(), which play under either ruleset,
// and Combat Extended's anchors of ce_bot_names(), whose ideas are its aim
// modes, magazines and suppression and which the Env runs only on a pack set
// of the Combat Extended ruleset. One instance serves one team (a bot may
// keep team state: posts, the focus target). Throws std::invalid_argument for
// an unknown name.
std::unique_ptr<Bot> make_bot(std::string_view name);
std::span<const std::string_view> bot_names();
std::span<const std::string_view> ce_bot_names();
// Whether the bot of that name is one of ce_bot_names().
bool bot_needs_combat_extended(std::string_view name);

}  // namespace rwsim::env
