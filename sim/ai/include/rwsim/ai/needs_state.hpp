#pragma once

// A pawn's needs: RimWorld.Pawn_NeedsTracker with the one need the sim
// models, Need_Mood, and its ThoughtHandler (the memories of
// MemoryThoughtHandler and the situational cache of SituationalThoughtHandler)
// and PawnRecentMemory. Plain data inside AiState (ai/ai_state.hpp); the ai
// area owns the rules (ai/needs.hpp), and Combat Extended's suppression reads
// the mood's level (CompSuppressable.CurrentMoodCached). The other needs
// (food, rest, recreation, ...) act outside a fight and are out of scope.

#include <optional>
#include <vector>

#include "rwsim/data/def_fwd.hpp"

namespace rwsim {

struct Pawn;

// RimWorld.Thought_Memory as MemoryThoughtHandler.memories holds it, with the
// C# defaults. A memory of another pawn keeps that pawn (Thought_Memory.otherPawn).
struct MemoryThought {
  // The memory's identity in the list (sim): MemoryThoughtHandler removes and
  // renews memories by reference, which this number stands for.
  int id = -1;
  const ThoughtDef* def = nullptr;
  float mood_power_factor = 1.0f;
  int mood_offset = 0;
  const Pawn* other_pawn = nullptr;
  bool permanent = false;
  int age = 0;
  // Thought_Memory.forcedStage, its CurStageIndex.
  int forced_stage = 0;
  int duration_ticks_override = -1;
};

// RimWorld.Thought_Situational as SituationalThoughtHandler.cachedThoughts
// holds it: active while its stage index is 0 or more.
struct SituationalThought {
  const ThoughtDef* def = nullptr;
  int cur_stage_index = -1;
};

// RimWorld.Need_Mood with its ThoughtHandler and PawnRecentMemory.
struct MoodNeed {
  const NeedDef* def = nullptr;
  // Need.curLevelInt: the mood, 0 to 1 (Need.MaxLevel).
  float cur_level = 0.0f;
  // Need_Mood.lastInstantMoodCheckTick and lastInstantMood: CurInstantLevel
  // computes once per tick.
  int last_instant_mood_check_tick = -9999;
  float last_instant_mood = -1.0f;
  // MemoryThoughtHandler.memories in list order, and the next memory's id.
  std::vector<MemoryThought> memories;
  int next_memory_id = 0;
  // SituationalThoughtHandler.cachedThoughts in list order and thoughtsDirty.
  std::vector<SituationalThought> situational;
  bool situational_dirty = true;
  // PawnRecentMemory.lastLightTick. Its lastOutdoorTick feeds only the
  // outdoors and indoors needs, which are out of scope.
  int last_light_tick = 999999;
  // The mood points of the pawn's life outside the fight (sim): the thoughts
  // of colony life (expectations, rooms, food, rest, relationships,
  // ideoligion) that a fight cannot know, set by the scenario and added to
  // ThoughtHandler.TotalMoodOffset in CurInstantLevel. 0 for a freshly
  // generated pawn.
  float outside_mood_offset = 0.0f;
};

// RimWorld.Pawn_NeedsTracker: the mood when Pawn_NeedsTracker.ShouldHaveNeed
// gives the pawn one.
struct NeedsState {
  std::optional<MoodNeed> mood;
};

}  // namespace rwsim
