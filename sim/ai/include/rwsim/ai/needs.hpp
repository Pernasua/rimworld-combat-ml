#pragma once

// A pawn's mood as a fight has it (docs/ARCHITECTURE.md, Ai, "Mood"):
// RimWorld.Pawn_NeedsTracker with the one need the sim models, Need_Mood
// (Need_Seeker, Need), its ThoughtHandler (MemoryThoughtHandler and
// SituationalThoughtHandler), ThoughtUtility, the ThoughtWorkers a fight
// reaches and PawnRecentMemory, and the memories a fight's events give
// (PawnDiedOrDownedThoughtsUtility, Pawn.UpdatePyroVerbThought and the
// traversed terrain's thought of Pawn_MindState.MindStateTickInterval). The
// state is AiState::needs (ai/needs_state.hpp); Combat Extended's suppression
// reads the mood's level. The mental breaks the mood drives (MentalBreaker)
// are out of scope.
//
// No rule here draws a random number: the one hediff that nullifies a
// thought by chance draws from the game's reseeded generator (SeededRand), as
// HediffSet.ThoughtNullifyingHediff does.

#include "rwsim/combat/combat_state.hpp"
#include "rwsim/data/def_fwd.hpp"
#include "rwsim/world/target.hpp"

namespace rwsim {

class World;
struct Pawn;
struct DamageInfo;

// Pawn_NeedsTracker.ShouldHaveNeed: the need's intelligence, developmental
// stage and faction flags, the needs the pawn's hediffs, active genes and
// unsuppressed traits enable or disable, its prisoner, slave and title
// filters, and the food and rest needs' race flags. Ideoligions and mutants
// are out of scope (the pawn has neither); a NeedDef with requiredComps
// throws std::logic_error (no need of the packs has one).
bool should_have_need(const World& world, const Pawn& pawn, const NeedDef& def);
// Pawn_NeedsTracker.AddOrRemoveNeedsAsAppropriate for the needs the sim
// models: the mood need (needClass Need_Mood) is added (Need.SetInitialLevel:
// CurLevelPercentage 0.5) or removed as should_have_need says. The other
// needs are out of scope.
void add_or_remove_needs_as_appropriate(World& world, Pawn& pawn);
// Pawn_NeedsTracker.SetInitialLevels: each need's Need.SetInitialLevel (the
// mood's level 0.5).
void set_initial_need_levels(Pawn& pawn);

// Pawn_NeedsTracker.NeedsTrackerTickInterval (Pawn.TickInterval, unless the
// pawn is dead): every 150 hash ticks each need's NeedInterval. The mood's
// (Need_Mood.NeedInterval): Need_Seeker's seek toward the instant level
// unless the need is frozen (a pawn asleep, or neither spawned nor held by a
// spawned thing), then PawnRecentMemory.RecentMemoryInterval, then
// ThoughtHandler.ThoughtInterval (the situational thoughts recalculated, the
// memories aged and the expired ones removed). PawnObserver.ObserverInterval
// is left out: nothing a fight holds gives an observed thought.
void needs_tracker_tick_interval(World& world, Pawn& pawn, int delta);

// Need_Mood.CurLevel: the mood, 0 to 1; MentalBreaker.CurMood's 0.5 for a
// pawn without a mood need.
float mood_level(const Pawn& pawn);
// Need_Mood.CurInstantLevel: Clamp01 of the mood's base level (a hediff
// stage's overrideMoodBase, else the NeedDef's baseLevel) plus the thoughts'
// TotalMoodOffset, the scenario's outside mood offset and, for a colonist or
// a prisoner of the colony, the difficulty's colonistMoodOffset, over 100.
// It computes once per tick. Throws std::logic_error for a pawn without a
// mood need, and for a colonist without World::difficulty.
float mood_instant_level(World& world, Pawn& pawn);
// ThoughtHandler.TotalMoodOffset: the mood thoughts in distinct groups, each
// group the mean of its thoughts' offsets times the sum of the stacked
// effect multipliers (MoodOffsetOfGroup). Updates a dirty situational cache.
float total_mood_offset(World& world, Pawn& pawn);

// MemoryThoughtHandler.TryGainMemory(ThoughtMaker.MakeThought(def), other):
// nothing when ThoughtUtility.CanGetThought refuses; else a memory that
// TryMergeWithExistingMemory cannot renew joins the list, the group and def
// stack limits drop the oldest, thoughtToMake follows, and replaceThoughts
// leave. Nothing for a pawn without a mood need. A def that is not a
// memory, or whose thought class the sim does not model, throws
// std::logic_error.
void try_gain_memory(World& world, Pawn& pawn, const ThoughtDef& def, const Pawn* other_pawn = nullptr);
// MemoryThoughtHandler.TryGainMemoryFast: the first memory of the def renews,
// else TryGainMemory.
void try_gain_memory_fast(World& world, Pawn& pawn, const ThoughtDef& def);
// SituationalThoughtHandler.Notify_SituationalThoughtsDirty: the cache
// empties and refills at the next read (HediffSet.AddDirect, Hediff.Severity
// on a stage change, Pawn.DeSpawn, MentalStateHandler.TryStartMentalState).
void notify_situational_thoughts_dirty(Pawn& pawn);
// PawnRecentMemory.Notify_Spawned (Pawn.SpawnSetup): the pawn saw light now.
void recent_memory_notify_spawned(World& world, Pawn& pawn);

// PawnDiedOrDownedThoughtsUtility.TryGiveThoughts(victim, dinfo, Died), from
// Pawn.Kill's DropBeforeDying: the killer's KilledHumanlikeBloodlust,
// DefeatedHostileFactionLeader and KilledChild, then for every other living
// pawn of the map with a mood that should think about the victim
// (PawnUtility.ShouldGetThoughtAbout) a witnessed death (ThoughtUtility.Witnessed:
// awake, not blind, both spawned, within 12 cells and in sight) of an ally
// or a non-ally and WitnessedDeathBloodlust, or for a colonist who did not
// see a colonist die KnowColonistDied. The relations' thoughts (family,
// friends, rivals, bonds) are out of scope. A downing gives no thought
// (TryGiveThoughts with Downed).
void try_give_died_thoughts(World& world, Pawn& victim, const DamageInfo* dinfo);
// Pawn.UpdatePyroVerbThought (Pawn.Notify_UsedVerb): a pyromaniac that used
// an incendiary verb gains PyroUsed when its target is a valid pyro target
// (a spawned pawn hostile to the player, neither downed nor invisible), else
// once for each cell within the verb's range of the target's cell that holds
// one.
void update_pyro_verb_thought(World& world, Pawn& pawn, VerbRef verb, const LocalTarget& target);
// Pawn_MindState.MindStateTickInterval's thoughts, every 120 hash ticks for
// a spawned flesh pawn with a mood: the terrain's traversedThought
// (TryGainMemoryFast, unless the pawn swam within 7500 ticks: no fight
// swims). The map's weather has no thought (no weather is in effect) and its
// rot stink no cell (no fight makes it).
void mind_state_thoughts_interval(World& world, Pawn& pawn, int delta);

}  // namespace rwsim
