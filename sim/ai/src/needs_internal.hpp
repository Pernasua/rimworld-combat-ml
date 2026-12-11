#pragma once

// Internal to the ai area's needs (needs.cpp, thought_workers.cpp,
// mood_events.cpp): the derived thought tables, ThoughtUtility and the
// ThoughtWorkers.

#include <cstdint>
#include <vector>

#include "rwsim/ai/needs_state.hpp"
#include "rwsim/data/common_enums.hpp"
#include "rwsim/data/def_fwd.hpp"

namespace rwsim {

class DataPack;
class World;
struct Pawn;

namespace needs {

// The ThoughtWorker classes (ThoughtDef.workerClass) the sim evaluates. A
// worker whose state lies outside a fight (colony life, needs out of scope,
// ideoligions, relations, game conditions, rooms and buildings no fight has,
// the time of day, jobs no fight gives) is Inactive: its thought is never
// active (docs/ARCHITECTURE.md, Ai, "Mood", lists them). A worker class the
// table does not know throws std::invalid_argument when the pack's tables
// are made.
enum class WorkerKind : std::uint8_t {
  None,  // no worker: a memory, or a def that is neither memory nor situational
  Inactive,
  Hediff,
  Pain,
  AlwaysActive,
  Expectations,
  Dark,
  ApparelDamaged,
  WrongApparelGender,
  HumanLeatherApparel,
  DreadLeatherApparel,
  NudistNude,
  Sick,
  MissingTongue,
  HasAddedBodyPart,
  IsCarryingRangedWeapon,
  IsCarryingIncendiaryWeapon,
  PyromaniacNearFlames,
  Pyrophobia,
  MasochistWearingCollar,
  MasochistWearingBodyStrap,
  InSunlight,
  IsIndoorsForUndergrounder,
  IsUndergroundForUndergrounder,
  IsOutdoorsForUndergrounder,
  RoyalTitleApparelMinQualityNotMet,
  Recluse,
  ChildlikePositivity,
  PassionateWork,
  CeSuppressed,
};

// ThoughtState: a stage index, or InactiveIndex.
inline constexpr int kInactive = -99999;

struct ThoughtInfo {
  WorkerKind worker = WorkerKind::None;
  // ThoughtDef.IsMemory and IsSocial (from the def's thought class).
  bool is_memory = false;
  bool is_social = false;
  // The thought class is Thought_Situational_Recluse, whose MoodOffset reads
  // the map's free colonists and prisoners.
  bool recluse = false;
  // The memory classes the sim makes: the def's thought class is
  // Thought_Memory (or none, for a memory).
  bool plain_memory = false;
  // Per stage: whether the label names the other pawn ({0} or {1} in
  // Thought_Memory.LabelCap's Formatted(otherPawn.LabelShort, otherPawn)).
  std::vector<bool> stage_label_names_other;
};

// The derived thought tables and the defs the mood's rules name (their DefOf
// fields), made once per pack.
struct MoodDefs {
  explicit MoodDefs(const DataPack& pack);
  static const MoodDefs& of(const DataPack& pack);

  const ThoughtInfo& info(const ThoughtDef& def) const;

  // NeedDefOf.Mood, the need of class Need_Mood.
  const NeedDef& mood;
  // ExpectationDefOf.ExtremelyLow.
  const ExpectationDef& extremely_low;
  // ThoughtDefOf's memories a fight gives.
  const ThoughtDef& killed_humanlike_bloodlust;
  const ThoughtDef& defeated_hostile_faction_leader;
  const ThoughtDef& killed_child;
  const ThoughtDef& witnessed_death_ally;
  const ThoughtDef& witnessed_death_non_ally;
  const ThoughtDef& witnessed_death_bloodlust;
  const ThoughtDef& know_colonist_died;
  const ThoughtDef& pyro_used;
  const ThoughtDef& soaking_wet;
  // TraitDefOf.Pyromaniac, GeneDefOf.FireTerror, PawnCapacityDefOf.Sight,
  // BodyPartTagDefOf.Tongue, BodyPartGroupDefOf.Torso and Legs,
  // ThingDefOf.Human, Leather_Dread, Apparel_Collar and Apparel_BodyStrap,
  // DamageDefOf.Flame and SkillDefOf.Melee, Shooting and Medicine.
  const TraitDef& pyromaniac;
  const GeneDef& fire_terror;
  const PawnCapacityDef& sight;
  const BodyPartTagDef& tongue;
  const BodyPartGroupDef& torso;
  const BodyPartGroupDef& legs;
  const ThingDef& human;
  const ThingDef& leather_dread;
  const ThingDef& apparel_collar;
  const ThingDef& apparel_body_strap;
  const DamageDef& flame;
  const SkillDef& melee;
  const SkillDef& shooting;
  const SkillDef& medicine;
  // ThoughtUtility.situationalNonSocialThoughtDefs: the situational defs
  // that are not social, in DefDatabase order.
  std::vector<const ThoughtDef*> situational_non_social;

 private:
  std::vector<ThoughtInfo> thoughts_;
};

// PawnUtility.IsBiologicallyOrArtificiallyBlind: no Sight, or worn apparel
// that blocks vision.
bool biologically_or_artificially_blind(const World& world, const Pawn& pawn);
// TraitSet.HasTrait and DegreeOfTrait: unsuppressed traits only.
bool has_trait(const Pawn& pawn, const TraitDef& def);
bool has_trait(const Pawn& pawn, const TraitDef& def, int degree);
int degree_of_trait(const Pawn& pawn, const TraitDef& def);

// ThoughtUtility.CanGetThought (checkIfNullified false) and ThoughtNullified.
bool can_get_thought(const World& world, const Pawn& pawn, const ThoughtDef& def);
bool thought_nullified(const World& world, const Pawn& pawn, const ThoughtDef& def);

// ThoughtWorker.CurrentState: CanGetThought (the FailState), else the
// worker's CurrentStateInternal, then the def's invert. A stage index or
// kInactive.
int worker_current_state(World& world, Pawn& pawn, const ThoughtDef& def);
// ThoughtWorker.MoodMultiplier.
float worker_mood_multiplier(World& world, const Pawn& pawn, const ThoughtDef& def);
// ThoughtState.ActiveFor and StageIndexFor.
bool state_active_for(int state, const ThoughtDef& def);
int state_stage_index_for(int state, const ThoughtDef& def);

// Thought_Situational_Recluse.MoodOffset: the curve over the map's free
// colonists and prisoners.
float recluse_mood_offset(const World& world, const Pawn& pawn);
// MapPawns.FreeColonistsAndPrisonersSpawnedCount.
int free_colonists_and_prisoners_spawned_count(const World& world);

}  // namespace needs
}  // namespace rwsim
