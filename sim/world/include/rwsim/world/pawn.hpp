#pragma once

// Verse.Pawn as one object: identity and gear from the pawn's trackers, plus
// the plain-data state structs owned by higher areas (docs/adr/0003). Each
// member keeps the C# default of its declaring class.

#include <cstdint>
#include <optional>
#include <vector>

#include "rwsim/ai/ai_state.hpp"
#include "rwsim/combat/combat_state.hpp"
#include "rwsim/data/common_enums.hpp"
#include "rwsim/data/def_fwd.hpp"
#include "rwsim/health/health_state.hpp"
#include "rwsim/world/flight.hpp"
#include "rwsim/world/pather_state.hpp"
#include "rwsim/world/thing.hpp"

namespace rwsim {

// RimWorld.SkillRecord.
struct SkillRecord {
  const SkillDef* def = nullptr;
  int level = 0;
  Passion passion = Passion::None;
  float xp_since_last_level = 0.0f;
};

// RimWorld.Trait.
struct TraitRecord {
  const TraitDef* def = nullptr;
  int degree = 0;
  // Trait.Suppressed: suppressedByTrait or suppressedByGene set by
  // TraitSet.RecalculateSuppression when the pawn is generated.
  bool suppressed = false;
};

// Verse.Gene as Pawn_GeneTracker holds it; overridden genes stay listed but
// inactive (Gene.Overridden).
struct GeneRecord {
  const GeneDef* def = nullptr;
  bool xenogene = false;
  bool overridden = false;
  // Gene_Resource.cur, max and targetValue for a gene whose class keeps a
  // resource (Gene_Hemogen); health owns the rules (health/hemogen.hpp) and
  // sets them when the gene is added (Gene_Resource.Reset).
  float resource_cur = 0.0f;
  float resource_max = 0.0f;
  float resource_target_value = 0.5f;
};

// RimWorld.RoyalTitle as Pawn_RoyaltyTracker.titles holds it: the title a
// pawn holds in a faction, and whether it is conceited
// (RoyalTitleUtility.ShouldBecomeConceitedOnNewTitle when the title was
// first given), which makes Pawn.CombinedDisabledWorkTags take its
// disabledWorkTags.
struct RoyalTitleRecord {
  FactionId faction = kNoFaction;
  const RoyalTitleDef* def = nullptr;
  bool conceited = false;
};

// RimWorld.GuestStatus.
enum class GuestStatus : std::uint8_t { Guest, Prisoner, Slave };

struct Pawn : Thing {
  Pawn() { kind = ThingKind::Pawn; }

  const PawnKindDef* kind_def = nullptr;
  const MutantDef* mutant = nullptr;
  PawnFlight flight;
  // The live camera's Pawn.UpdateRateTicks, supplied by a recorded fight.
  std::optional<int> recorded_update_rate;
  Gender gender = Gender::None;
  // Pawn_AgeTracker.ageBiologicalTicksInt and growth (-1 until
  // CalculateInitialGrowth runs; cur_life_stage uses the initial value then).
  std::int64_t age_biological_ticks = -1;
  float growth = -1.0f;
  // Pawn_StoryTracker.childhood and adulthood.
  const BackstoryDef* childhood = nullptr;
  const BackstoryDef* adulthood = nullptr;
  // Pawn_SkillTracker.skills in SkillDef load order.
  std::vector<SkillRecord> skills;
  // TraitSet.allTraits.
  std::vector<TraitRecord> traits;
  // Pawn_GeneTracker.xenotype, then xenogenes followed by endogenes.
  const XenotypeDef* xenotype = nullptr;
  std::vector<GeneRecord> genes;
  // Pawn_RoyaltyTracker.titles, one per faction (Royalty is active).
  std::vector<RoyalTitleRecord> royal_titles;

  // Pawn_GuestTracker.hostFactionInt, guestStatusInt and releasedInt. A pawn
  // without a guest tracker (an animal) keeps the defaults, which read as the
  // game's null tracker.
  FactionId host_faction = kNoFaction;
  GuestStatus guest_status = GuestStatus::Guest;
  bool released = false;
  // Pawn_PlayerSettings.joinTick: the tick the pawn joined the player faction,
  // which orders MapPawns' player pawn lists.
  int join_tick = 0;

  // Pawn_EquipmentTracker.equipment and Pawn_ApparelTracker.wornApparel, in
  // list order; Pawn_CarryTracker.innerContainer; Pawn_InventoryTracker.innerContainer.
  std::vector<Thing*> equipment;
  std::vector<Thing*> apparel;
  Thing* carried = nullptr;
  std::vector<Thing*> inventory;
  // RestraintsUtility.InRestraints. Bed and prisoner restraint components are
  // not modeled; scenarios may set this when the fight starts restrained.
  bool restrained = false;

  // Pawn_DraftController.draftedInt and fireAtWillInt.
  bool drafted = false;
  bool fire_at_will = true;

  PathFollowerState pather;
  HealthState health;
  CombatState combat;
  AiState ai;

  // Pawn.Dead and Pawn.Downed read Pawn_HealthTracker.healthState.
  bool dead() const { return health.state == PawnHealthState::Dead; }
  bool downed() const { return health.state == PawnHealthState::Down; }
  // Pawn.InMentalState and Pawn.MentalStateDef: a dead pawn is in no state.
  bool in_mental_state() const { return !dead() && ai.mind.mental_state.has_value(); }
  const MentalStateDef* mental_state_def() const { return in_mental_state() ? ai.mind.mental_state->def : nullptr; }
  // Pawn.IsPrisoner, Pawn.IsSlave and Pawn.IsFreeman through the guest tracker.
  bool is_prisoner() const { return guest_status == GuestStatus::Prisoner; }
  bool is_slave() const { return guest_status == GuestStatus::Slave; }
  bool is_freeman() const { return host_faction == kNoFaction; }
};

// The thing as a Pawn (C# `thing is Pawn`), null for other kinds.
inline Pawn* as_pawn(Thing& thing) { return thing.kind == ThingKind::Pawn ? static_cast<Pawn*>(&thing) : nullptr; }
inline const Pawn* as_pawn(const Thing& thing) {
  return thing.kind == ThingKind::Pawn ? static_cast<const Pawn*>(&thing) : nullptr;
}

class World;
struct RaceProperties;

// The computed pawn properties that several areas read (sim/world/src/pawn.cpp).

// Pawn.RaceProps and Pawn.kindDef: the game dereferences both without a check,
// so a pawn built without them is a defect and these throw std::logic_error.
const RaceProperties& race_props(const Pawn& pawn);
const PawnKindDef& kind_def_of(const Pawn& pawn);
// RaceProperties.Humanlike of the pawn's race.
bool humanlike(const Pawn& pawn);
// Pawn_AgeTracker.AgeBiologicalYears and AgeBiologicalYearsFloat.
int age_biological_years(const Pawn& pawn);
float age_biological_years_float(const Pawn& pawn);
// Pawn_AgeTracker.CurLifeStage after RecalculateLifeStageIndex.
const LifeStageDef* cur_life_stage(const Pawn& pawn);
// Pawn.DevelopmentalStage: the life stage's, Adult without one.
DevelopmentalStage developmental_stage(const Pawn& pawn);
// Pawn.BodySize and Pawn.HealthScale.
float body_size(const Pawn& pawn);
// Pawn.VerbProperties uses the mutant's tools if they replace the race's.
struct Tool;
const std::vector<Tool>& pawn_tools(const Pawn& pawn);
bool is_shambler(const Pawn& pawn);
bool is_subhuman(const Pawn& pawn);
bool breathes_air(const Pawn& pawn);
bool can_attack_while_crawling(const Pawn& pawn);
float health_scale(const Pawn& pawn);
// Pawn_EquipmentTracker.Primary: the first equipment with equipmentType Primary.
Thing* primary(const Pawn& pawn);
// Pawn.InAggroMentalState: in a mental state whose def is aggro.
bool in_aggro_mental_state(const Pawn& pawn);
// Pawn.IsColonist, IsFreeColonist, IsFreeNonSlaveColonist and
// IsColonistPlayerControlled.
bool is_colonist(const World& world, const Pawn& pawn);
bool is_free_colonist(const World& world, const Pawn& pawn);
bool is_free_non_slave_colonist(const World& world, const Pawn& pawn);
bool is_colonist_player_controlled(const World& world, const Pawn& pawn);
// GameCondition_UnnaturalDarkness.AffectedByDarkness: a spawned humanlike that
// is not downed and is a player-controlled colonist (Anomaly is active).
bool affected_by_darkness(const World& world, const Pawn& pawn);
// Pawn.IsPrisonerOfColony and Pawn.IsSlaveOfColony.
bool is_prisoner_of_colony(const World& world, const Pawn& pawn);
bool is_slave_of_colony(const World& world, const Pawn& pawn);
// Pawn_GuestTracker.SlaveIsSecure.
bool slave_is_secure(const Pawn& pawn);
// Pawn.Roamer, Pawn.FenceBlocked and Pawn.ShouldAvoidFences.
bool roamer(const Pawn& pawn);
bool fence_blocked(const Pawn& pawn);
bool should_avoid_fences(const Pawn& pawn);
// Pawn.CurJobDef: the current job's def, null without a job (and for a
// cleared one).
const JobDef* cur_job_def(const Pawn& pawn);
// Whether Pawn.CurJob is a job Job.Clear emptied in place (Combat Extended's
// CompSuppressable.IsHunkering clears a HunkerDown job; ai's
// clear_current_job): a current job without a def. A read of its def's
// members raises the game's NullReferenceException (GameNullReference) where
// the game's reads it.
bool cur_job_cleared(const Pawn& pawn);
// Job.GetCachedDriver of a job of the pawn: the first call makes the job's
// cached driver, the driver Job.MakeDriver made last from then on; a cleared
// job's null def makes none (GameNullReference). Only Job.Clear, a Combat
// Extended rule, reads what it records, so under the vanilla ruleset it does
// nothing.
void job_get_cached_driver(const World& world, const Job& job, const Pawn& pawn);
// PawnUtility.IsFighting: the current job is one of the attack jobs.
bool is_fighting(const Pawn& pawn);
// WildManUtility.IsWildMan and NonHumanlikeOrWildMan.
bool is_wild_man(const Pawn& pawn);
bool non_humanlike_or_wild_man(const Pawn& pawn);
// WildManUtility.WildManShouldReachOutsideNow: a wild man that has not yet
// reached outside (WorldListener::wild_man_ever_reached_outside), unless it is
// a prisoner that has not been released.
bool wild_man_should_reach_outside_now(const World& world, const Pawn& pawn);
// Pawn.CanOpenDoors and Pawn.CanOpenAnyDoor, which ask the world's listener
// about the pawn's lord and mind state; their mutant terms are deferred.
bool can_open_doors(const Pawn& pawn);
bool can_open_any_door(const World& world, const Pawn& pawn);
// Gene.Active: not overridden and at least GeneDef.minAgeActive years old.
bool gene_active(const Pawn& pawn, const GeneRecord& gene);
bool genes_ignore_darkness(const Pawn& pawn);
// Pawn.CombinedDisabledWorkTags and Pawn.WorkTagIsDisabled.
WorkTags combined_disabled_work_tags(const Pawn& pawn);
bool work_tag_is_disabled(const Pawn& pawn, WorkTags tag);

}  // namespace rwsim
