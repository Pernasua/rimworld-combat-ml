#pragma once

// Verse.AI.Pawn_MindState: the interval tick, the notifications, Reset and
// Pawn.ClearMind, with the PawnUtility searches the mind state reads.
// MentalBreaker, mental fits, inspirations, mood thoughts, trading,
// autofeeding, rescue joining and the animal and wild man reactions are
// deferred or out of scope (docs/ARCHITECTURE.md, ai).

#include "rwsim/world/damage_info.hpp"
#include "rwsim/world/target.hpp"

namespace rwsim {

class World;
struct AiContext;
struct Pawn;
struct Thing;

// Pawn_MindState.MindStateTickInterval (Pawn.TickInterval).
void mind_state_tick_interval(World& world, AiContext& ctx, Pawn& pawn, int delta);
// Pawn_MindState.Reset(clearInspiration: false, clearMentalState, wasDowned).
void mind_state_reset(World& world, Pawn& pawn, bool clear_mental_state = true);
// Pawn.ClearMind_NewTemp: the path stops, the mind resets, the jobs stop.
void clear_mind(World& world, AiContext& ctx, Pawn& pawn, bool if_laying_keep_laying = false,
                bool clear_mental_state = true);
// Pawn_MindState.Notify_DamageTaken: the mental state handler first, then
// the harm ticks for external violence and the disturbance tick for a pawn
// that is not standing.
void mind_notify_damage_taken(World& world, AiContext& ctx, Pawn& pawn, const DamageInfo& dinfo);
// Pawn_MindState.Notify_EngagedTarget and Notify_AttackedTarget.
void mind_notify_engaged_target(const World& world, Pawn& pawn);
void mind_notify_attacked_target(const World& world, Pawn& pawn, LocalTarget target);
// Pawn_MindState.Notify_DangerousExploderAboutToExplode: a humanlike that is
// not drafted remembers the exploder and checks for a job override.
void mind_notify_dangerous_exploder_about_to_explode(World& world, AiContext& ctx, Pawn& pawn, Thing& exploder);

// Pawn_MindState.IsIdle. CombatantRecently and PawnUtility.IsCombatant are
// combat's (combat/attack_target_finder.hpp), which turrets share.
bool mind_is_idle(const Pawn& pawn);

// PawnUtility.EnemiesAreNearby: hostile attack targets in the regions a
// traversal from the pawn reaches (their region listers), by pawn or
// passing doors; a target listed in several of them counts once for each.
bool enemies_are_nearby(const World& world, const Pawn& pawn, int regions_to_scan = 9, bool pass_doors = false,
                        float max_distance = -1.0f, int max_count = 1);
// SelfDefenseUtility.ShouldStartFleeing.
bool should_start_fleeing(const World& world, const Pawn& pawn);
// FleeUtility.ShouldFleeFrom.
bool should_flee_from(const World& world, const Thing& thing, const Pawn& pawn, bool check_distance, bool check_los);

}  // namespace rwsim
