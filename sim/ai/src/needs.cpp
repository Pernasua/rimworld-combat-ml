// The mood need and its thoughts (ai/needs.hpp): Pawn_NeedsTracker,
// Need_Mood with Need_Seeker and Need, ThoughtHandler, MemoryThoughtHandler,
// SituationalThoughtHandler, ThoughtUtility and PawnRecentMemory.

#include "rwsim/ai/needs.hpp"

#include <algorithm>
#include <cstddef>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "needs_internal.hpp"
#include "rwsim/combat/combat.hpp"
#include "rwsim/core/gen_hash.hpp"
#include "rwsim/core/rng.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/hediff_defs.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/need_defs.hpp"
#include "rwsim/data/pawn_kind_defs.hpp"
#include "rwsim/data/royalty_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/world/faction.hpp"
#include "rwsim/world/glow_grid.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/stat_source.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim {

namespace needs {

namespace {

// Thought classes deriving from Thought_Memory and those implementing
// ISocialThought, as the decompile and the packs' ThoughtDefs name them; a
// name in neither is a situational class (or no Thought at all, which
// ThoughtDef.IsMemory and IsSocial answer the same way).
constexpr std::string_view kMemoryClasses[] = {
    "Thought_Memory",
    "Thought_MemorySocial",
    "Thought_MemorySocialCumulative",
    "Thought_MemoryObservation",
    "Thought_MemoryObservationTerror",
    "Thought_MemoryObservation_Chimera",
    "Thought_MemoryRoyalTitle",
    "Thought_AttendedRitual",
    "Thought_Banished",
    "Thought_Counselled",
    "Thought_FoodEaten",
    "Thought_IdeoRoleLost",
    "Thought_KilledInnocentAnimal",
    "Thought_PsychicHarmonizer",
    "Thought_PsychicRitualGuilt",
    "Thought_RelicAtRitual",
    "Thought_TameVeneratedAnimalDied",
    "Thought_WeaponTrait",
    "Thought_WeaponTraitNotEquipped",
    "ThoughtMemory_Inhumanized",
};
constexpr std::string_view kSocialClasses[] = {
    "Thought_SituationalSocial",
    "Thought_Tale",
    "Thought_Incestuous",
    "Thought_ChemicalInterestVsTeetotaler",
    "Thought_TeetotalerVsChemicalInterest",
    "Thought_HardWorkerVsLazy",
    "Thought_MemorySocial",
    "Thought_MemorySocialCumulative",
};

bool listed(std::string_view name, std::span<const std::string_view> names) {
  return std::ranges::find(names, name) != names.end();
}

// The workers the sim evaluates, by class name.
struct PortedWorker {
  std::string_view name;
  WorkerKind kind;
};
constexpr PortedWorker kPortedWorkers[] = {
    {"ThoughtWorker_Hediff", WorkerKind::Hediff},
    {"ThoughtWorker_Pain", WorkerKind::Pain},
    {"ThoughtWorker_AlwaysActive", WorkerKind::AlwaysActive},
    {"ThoughtWorker_Expectations", WorkerKind::Expectations},
    {"ThoughtWorker_Dark", WorkerKind::Dark},
    {"ThoughtWorker_ApparelDamaged", WorkerKind::ApparelDamaged},
    {"ThoughtWorker_WrongApparelGender", WorkerKind::WrongApparelGender},
    {"ThoughtWorker_HumanLeatherApparel", WorkerKind::HumanLeatherApparel},
    {"ThoughtWorker_DreadLeatherApparel", WorkerKind::DreadLeatherApparel},
    {"ThoughtWorker_NudistNude", WorkerKind::NudistNude},
    {"ThoughtWorker_Sick", WorkerKind::Sick},
    {"ThoughtWorker_MissingTongue", WorkerKind::MissingTongue},
    {"ThoughtWorker_HasAddedBodyPart", WorkerKind::HasAddedBodyPart},
    {"ThoughtWorker_IsCarryingRangedWeapon", WorkerKind::IsCarryingRangedWeapon},
    {"ThoughtWorker_IsCarryingIncendiaryWeapon", WorkerKind::IsCarryingIncendiaryWeapon},
    {"ThoughtWorker_PyromaniacNearFlames", WorkerKind::PyromaniacNearFlames},
    {"ThoughtWorker_Pyrophobia", WorkerKind::Pyrophobia},
    {"ThoughtWorker_MasochistWearingCollar", WorkerKind::MasochistWearingCollar},
    {"ThoughtWorker_MasochistWearingBodyStrap", WorkerKind::MasochistWearingBodyStrap},
    {"ThoughtWorker_InSunlight", WorkerKind::InSunlight},
    {"ThoughtWorker_IsIndoorsForUndergrounder", WorkerKind::IsIndoorsForUndergrounder},
    {"ThoughtWorker_IsUndergroundForUndergrounder", WorkerKind::IsUndergroundForUndergrounder},
    {"ThoughtWorker_IsOutdoorsForUndergrounder", WorkerKind::IsOutdoorsForUndergrounder},
    {"ThoughtWorker_RoyalTitleApparelMinQualityNotMet", WorkerKind::RoyalTitleApparelMinQualityNotMet},
    {"ThoughtWorker_Recluse", WorkerKind::Recluse},
    {"ThoughtWorker_ChildlikePositivity", WorkerKind::ChildlikePositivity},
    {"ThoughtWorker_PassionateWork", WorkerKind::PassionateWork},
    // CombatExtended.ThoughtWorker_Suppressed (the pack keeps a type's name
    // without its namespace).
    {"ThoughtWorker_Suppressed", WorkerKind::CeSuppressed},
};

// The workers whose state lies outside a fight: their thoughts are never
// active in the sim (docs/ARCHITECTURE.md, Ai, "Mood", gives the reason of
// each). Every ThoughtWorker_Precept* class is an ideoligion's and joins them.
constexpr std::string_view kInactiveWorkers[] = {
    // Needs out of scope (food, rest, recreation, comfort, beauty, room size,
    // outdoors, indoors, learning, play, the drug desire, kill thirst,
    // deathrest).
    "ThoughtWorker_NeedFood", "ThoughtWorker_NeedRest", "ThoughtWorker_NeedJoy", "ThoughtWorker_NeedComfort",
    "ThoughtWorker_NeedBeauty", "ThoughtWorker_NeedRoomSize", "ThoughtWorker_NeedOutdoors",
    "ThoughtWorker_NeedIndoors", "ThoughtWorker_NeedLearning", "ThoughtWorker_NeedPlay",
    "ThoughtWorker_DrugDesireSatisfied", "ThoughtWorker_DrugDesireUnsatisfied", "ThoughtWorker_KillThirst",
    "ThoughtWorker_DeathrestExhaustion",
    // Rooms, beds, bedrooms and throne rooms (colony life).
    "ThoughtWorker_Greedy", "ThoughtWorker_BedroomJealous", "ThoughtWorker_Ascetic",
    "ThoughtWorker_PrisonCellImpressiveness", "ThoughtWorker_PrisonBarracksImpressiveness",
    "ThoughtWorker_HospitalPatientRoomStats", "ThoughtWorker_CribQuality", "ThoughtWorker_DeathrestChamber",
    "ThoughtWorker_ThroneRoomRequirementsNotMet", "ThoughtWorker_BedroomRequirementsNotMet",
    "ThoughtWorker_NoThroneroom", "ThoughtWorker_NoPersonalBedroom",
    // Relations (colony life).
    "ThoughtWorker_WantToSleepWithSpouseOrLover", "ThoughtWorker_OpinionOfMyLover", "ThoughtWorker_SharedBed",
    "ThoughtWorker_BondedAnimalMaster", "ThoughtWorker_NotBondedAnimalMaster", "ThoughtWorker_MyChildHappy",
    "ThoughtWorker_MyChildrenHappy", "ThoughtWorker_MyChildSad", "ThoughtWorker_MyChildrenSad",
    "ThoughtWorker_MyParentHappy", "ThoughtWorker_MyParentsHappy", "ThoughtWorker_YoungstersHappy",
    "ThoughtWorker_YoungstersSad", "ThoughtWorker_BabySick", "ThoughtWorker_MyChildEnslaved",
    "ThoughtWorker_ChildInGrowthVat", "ThoughtWorker_PsychicBondProximity",
    // Ideoligions and styles (colony life).
    "ThoughtWorker_LookChangeDesired", "ThoughtWorker_WearingColor_Favorite", "ThoughtWorker_WearingColor_Ideo",
    "ThoughtWorker_StyleDominance", "ThoughtWorker_AgeReversalDemanded", "ThoughtWorker_GauranlenConnectionDesired",
    "ThoughtWorker_TreesDesired", "ThoughtWorker_NeedNeuralSupercharge", "ThoughtWorker_VeneratedAnimalOnMapOrCaravan",
    "ThoughtWorker_ExpectationsSlave",
    // The temperature (the sim's pawns stand at a comfortable one).
    "ThoughtWorker_Cold", "ThoughtWorker_Hot",
    // Game conditions (none is in effect) and the buildings and things that
    // cause one or emanate (no fight has them).
    "ThoughtWorker_GameCondition", "ThoughtWorker_Aurora", "ThoughtWorker_PsychicDrone", "ThoughtWorker_ToxicFallout",
    "ThoughtWorker_NoxiousHaze", "ThoughtWorker_UnnaturalDarkness", "ThoughtWorker_HateChantDrone",
    "ThoughtWorker_SwallowedByDarkness", "ThoughtWorker_PsychicEmanatorSoothe",
    "ThoughtWorker_PsychicArchotechEmanator_Major", "ThoughtWorker_PsychicArchotechEmanator_Grand",
    "ThoughtWorker_PsychicArchotechEmanator_Core", "ThoughtWorker_HateAura", "ThoughtWorker_SleepSuppressor",
    "ThoughtWorker_BioferriteGenerator", "ThoughtWorker_BloodTorch", "ThoughtWorker_ListeningToHarp",
    "ThoughtWorker_ListeningToHarpsichord", "ThoughtWorker_ListeningToPiano", "ThoughtWorker_CubeSculptures",
    "ThoughtWorker_VoidFascination", "ThoughtWorker_EntityInRoom", "ThoughtWorker_ImprisonedWithEntity",
    "ThoughtWorker_UnnaturalCorpse", "ThoughtWorker_JoyousPresence",
    // Gases no fight makes (rot stink, deadlife dust).
    "ThoughtWorker_RotStink", "ThoughtWorker_RotStinkLingering", "ThoughtWorker_DeadlifeDust",
    // Jobs no fight gives (reading, work, forming a caravan), quests,
    // corpses, pregnancy and persona weapons.
    "ThoughtWorker_LoveReading", "ThoughtWorker_SkillBookPassion", "ThoughtWorker_ReadingTome",
    "ThoughtWorker_TravelAnticipation", "ThoughtWorker_QuestPart", "ThoughtWorker_ColonistLeftUnburied",
    "ThoughtWorker_HediffThoughtRandom", "ThoughtWorker_PregnancyAttitude", "ThoughtWorker_WeaponTraitBonded",
    "ThoughtWorker_WeaponTraitKillNeed",
    // Apparel a corpse wore (no living pawn of a fight wears it), and
    // nudity, which Ideology replaces with its precepts.
    "ThoughtWorker_DeadMansApparel", "ThoughtWorker_PsychologicallyNude",
    // Deferred (docs/ARCHITECTURE.md, Ai, "Mood"): the time of day and the
    // royal titles' required apparel.
    "ThoughtWorker_IsDayForNightOwl", "ThoughtWorker_IsNightForNightOwl",
    "ThoughtWorker_RoyalTitleApparelRequirementNotMet",
};

WorkerKind worker_kind(const ThoughtDef& def) {
  if (def.worker_class.empty()) return WorkerKind::None;
  for (const PortedWorker& worker : kPortedWorkers) {
    if (worker.name == def.worker_class) return worker.kind;
  }
  if (def.worker_class.starts_with("ThoughtWorker_Precept") || listed(def.worker_class, kInactiveWorkers)) {
    return WorkerKind::Inactive;
  }
  throw std::invalid_argument("ThoughtDef " + def.def_name + ": thought worker " + def.worker_class +
                              " is outside the model (docs/ARCHITECTURE.md, Ai, \"Mood\")");
}

bool names_other_pawn(std::string_view label) {
  return label.find("{0") != std::string_view::npos || label.find("{1") != std::string_view::npos;
}

ThoughtInfo info_of(const ThoughtDef& def) {
  ThoughtInfo info;
  const std::string_view cls = def.thought_class;
  // ThoughtDef.IsMemory: a duration or a Thought_Memory class. ThoughtClass
  // defaults to Thought_Memory for a memory and Thought_Situational else.
  info.is_memory = def.duration_days > 0.0f || listed(cls, kMemoryClasses);
  info.is_social = listed(cls, kSocialClasses);
  info.recluse = cls == "Thought_Situational_Recluse";
  info.plain_memory = info.is_memory && (cls.empty() || cls == "Thought_Memory");
  // A social thought gives an opinion of another pawn, never mood
  // (ThoughtUtility.situationalSocialThoughtDefs); its worker is not asked.
  info.worker = info.is_social && !def.worker_class.empty() ? WorkerKind::Inactive : worker_kind(def);
  if (info.worker != WorkerKind::None && info.worker != WorkerKind::Inactive && !info.is_social) {
    // A ported worker's thought must be one the sim evaluates: Thought_Situational
    // or the recluse's.
    if (!(cls.empty() || cls == "Thought_Situational" || info.recluse)) {
      throw std::invalid_argument("ThoughtDef " + def.def_name + ": thought class " + def.thought_class +
                                  " is outside the model");
    }
  }
  for (const std::optional<ThoughtStage>& stage : def.stages) {
    info.stage_label_names_other.push_back(stage.has_value() && names_other_pawn(stage->label));
  }
  return info;
}

const NeedDef& mood_need_def(const DataPack& pack) { return pack.get<NeedDef>("Mood"); }

}  // namespace

MoodDefs::MoodDefs(const DataPack& pack)
    : mood(mood_need_def(pack)),
      extremely_low(pack.get<ExpectationDef>("ExtremelyLow")),
      killed_humanlike_bloodlust(pack.get<ThoughtDef>("KilledHumanlikeBloodlust")),
      defeated_hostile_faction_leader(pack.get<ThoughtDef>("DefeatedHostileFactionLeader")),
      killed_child(pack.get<ThoughtDef>("KilledChild")),
      witnessed_death_ally(pack.get<ThoughtDef>("WitnessedDeathAlly")),
      witnessed_death_non_ally(pack.get<ThoughtDef>("WitnessedDeathNonAlly")),
      witnessed_death_bloodlust(pack.get<ThoughtDef>("WitnessedDeathBloodlust")),
      know_colonist_died(pack.get<ThoughtDef>("KnowColonistDied")),
      pyro_used(pack.get<ThoughtDef>("PyroUsed")),
      soaking_wet(pack.get<ThoughtDef>("SoakingWet")),
      pyromaniac(pack.get<TraitDef>("Pyromaniac")),
      fire_terror(pack.get<GeneDef>("FireTerror")),
      sight(pack.get<PawnCapacityDef>("Sight")),
      tongue(pack.get<BodyPartTagDef>("Tongue")),
      torso(pack.get<BodyPartGroupDef>("Torso")),
      legs(pack.get<BodyPartGroupDef>("Legs")),
      human(pack.get<ThingDef>("Human")),
      leather_dread(pack.get<ThingDef>("Leather_Dread")),
      apparel_collar(pack.get<ThingDef>("Apparel_Collar")),
      apparel_body_strap(pack.get<ThingDef>("Apparel_BodyStrap")),
      flame(pack.get<DamageDef>("Flame")),
      melee(pack.get<SkillDef>("Melee")),
      shooting(pack.get<SkillDef>("Shooting")),
      medicine(pack.get<SkillDef>("Medicine")) {
  if (mood.need_class != "Need_Mood") throw std::invalid_argument("NeedDef Mood is not of class Need_Mood");
  for (const ThoughtDef& def : pack.defs<ThoughtDef>()) {
    thoughts_.push_back(info_of(def));
    const ThoughtInfo& info = thoughts_.back();
    // ThoughtUtility.Reset: IsSituational (a worker) and not IsSocial.
    if (!def.worker_class.empty() && !info.is_social) situational_non_social.push_back(&def);
  }
}

const MoodDefs& MoodDefs::of(const DataPack& pack) { return pack.derived<MoodDefs>(); }

const ThoughtInfo& MoodDefs::info(const ThoughtDef& def) const { return thoughts_.at(def.index); }

bool biologically_or_artificially_blind(const World& world, const Pawn& pawn) {
  // IsBiologicallyBlind, else IsArtificiallyBlind.
  if (!health::capable_of(world, pawn, MoodDefs::of(world.pack()).sight)) return true;
  for (const Thing* apparel : pawn.apparel) {
    if (apparel->def->apparel.has_value() && apparel->def->apparel->blocks_vision) return true;
  }
  return false;
}

bool has_trait(const Pawn& pawn, const TraitDef& def) {
  return std::ranges::any_of(pawn.traits, [&](const TraitRecord& t) { return t.def == &def && !t.suppressed; });
}

bool has_trait(const Pawn& pawn, const TraitDef& def, int degree) {
  return std::ranges::any_of(pawn.traits,
                             [&](const TraitRecord& t) { return t.def == &def && t.degree == degree && !t.suppressed; });
}

int degree_of_trait(const Pawn& pawn, const TraitDef& def) {
  for (const TraitRecord& trait : pawn.traits) {
    if (trait.def == &def && !trait.suppressed) return trait.degree;
  }
  return 0;
}

namespace {

// TraitSet.GetTrait(def) and GetTrait(def, degree) as TraitRequirement.GetTrait asks.
bool trait_requirement_met(const Pawn& pawn, const TraitRequirement& requirement) {
  if (requirement.def == nullptr) return false;
  return requirement.degree.has_value() ? has_trait(pawn, *requirement.def, *requirement.degree)
                                        : has_trait(pawn, *requirement.def);
}

// Pawn_GeneTracker.GetGene: the first gene of the def, active or not.
const GeneRecord* get_gene(const Pawn& pawn, const GeneDef& def) {
  for (const GeneRecord& gene : pawn.genes) {
    if (gene.def == &def) return &gene;
  }
  return nullptr;
}

// TraitSet.IsThoughtDisallowed.
bool thought_disallowed(const Pawn& pawn, const ThoughtDef& def) {
  for (const TraitRecord& trait : pawn.traits) {
    if (trait.suppressed) continue;
    const TraitDegreeData* data = trait.def->data_at_degree(trait.degree);
    if (data == nullptr) continue;
    if (std::ranges::find(data->disallowed_thoughts, &def) != data->disallowed_thoughts.end()) return true;
  }
  return false;
}

// HediffSet.ThoughtNullifyingHediff: a hediff of the def's nullifyingHediffs,
// else, by chance, the hediff whose stage nullifies the largest share of
// thoughts (conditional ones for a situational thought, all for any), the
// chance drawn from the game's generator reseeded with the pawn's id and the
// def's index. The shares are HediffSet.CacheThoughtsNullified's, which
// every change of a hediff's stage refreshes (HediffSet.DirtyCache).
bool thought_nullifying_hediff(const Pawn& pawn, const ThoughtDef& def, bool is_memory) {
  for (const HediffDef* hediff : def.nullifying_hediffs) {
    if (hediff != nullptr && health::first_hediff_of_def(pawn, *hediff) != nullptr) return true;
  }
  float max_conditional = 0.0f;
  float max_all = 0.0f;
  for (const HediffRecord& hediff : pawn.health.hediffs) {
    const HediffStage* stage = health::hediff_stage(hediff);
    if (stage == nullptr) continue;
    if (stage->pct_conditional_thoughts_nullified > max_conditional) {
      max_conditional = stage->pct_conditional_thoughts_nullified;
    }
    if (stage->pct_all_thought_nullification > max_all) max_all = stage->pct_all_thought_nullification;
  }
  float share = 0.0f;
  if (!is_memory) share = max_conditional;
  if (max_all > share) share = max_all;
  if (share == 0.0f) return false;
  const auto seed = static_cast<std::int32_t>(static_cast<std::uint32_t>(pawn.id) * 31u +
                                              static_cast<std::uint32_t>(def.index) * 139u);
  SeededRand rand(seed);
  return rand.value() < share;
}

}  // namespace

bool can_get_thought(const World& world, const Pawn& pawn, const ThoughtDef& def) {
  const ThoughtInfo& info = MoodDefs::of(world.pack()).info(def);
  if ((def.developmental_stage_filter & developmental_stage(pawn)) == DevelopmentalStage::None) return false;
  if (def.gender != Gender::None && pawn.gender != def.gender && !info.is_social) return false;
  // doNotApplyToQuestLodgers: no pawn of a fight is a quest lodger.
  if (def.min_expectation != nullptr) {
    // ExpectationsUtility.CurrentExpectationFor(map) reads the colony's
    // wealth, which lies outside a fight; no def a fight reaches has one.
    throw std::logic_error("ThoughtDef " + def.def_name + ": minExpectation reads the colony's wealth, out of scope");
  }
  if (!def.valid_while_despawned && !pawn.spawned && !info.is_memory) return false;
  if (thought_disallowed(pawn, def)) return false;
  bool required = false;
  bool met = false;
  if (!def.required_hediffs.empty()) {
    required = true;
    for (const HediffDef* hediff : def.required_hediffs) {
      if (hediff != nullptr && health::has_hediff(pawn, *hediff)) {
        met = true;
        break;
      }
    }
  }
  if (!def.required_traits.empty() && !met) {
    required = true;
    for (const TraitDef* trait : def.required_traits) {
      if (trait != nullptr && has_trait(pawn, *trait) &&
          (!def.requires_specific_traits_degree() || def.required_traits_degree == degree_of_trait(pawn, *trait))) {
        met = true;
        break;
      }
    }
  }
  if (required && !met) return false;
  if (!def.required_genes.empty()) {
    for (const GeneDef* gene_def : def.required_genes) {
      const GeneRecord* gene = gene_def != nullptr ? get_gene(pawn, *gene_def) : nullptr;
      if (gene == nullptr || !gene_active(pawn, *gene)) return false;
    }
  }
  if (def.nullified_if_not_colonist && !is_colonist(world, pawn)) return false;
  return true;
}

bool thought_nullified(const World& world, const Pawn& pawn, const ThoughtDef& def) {
  // NeverNullified.
  for (const TraitDef* trait : def.never_nullify_if_any_trait) {
    if (trait != nullptr && has_trait(pawn, *trait)) return false;
  }
  // NullifyingTrait.
  for (const TraitDef* trait : def.nullifying_traits) {
    if (trait != nullptr && has_trait(pawn, *trait)) return true;
  }
  for (const TraitRequirement& requirement : def.nullifying_trait_degrees) {
    if (trait_requirement_met(pawn, requirement)) return true;
  }
  // NullifyingHediff.
  if (thought_nullifying_hediff(pawn, def, MoodDefs::of(world.pack()).info(def).is_memory)) return true;
  // NullifyingTale: tales lie outside a fight (TaleManager). NullifyingPrecept:
  // the pawn has no ideoligion.
  // NullifyingGene (Biotech): the first gene of each listed def, active or not.
  for (const GeneDef* gene : def.nullifying_genes) {
    if (gene != nullptr && get_gene(pawn, *gene) != nullptr) return true;
  }
  return false;
}

bool state_active_for(int state, const ThoughtDef& def) {
  if (state == kInactive) return false;
  const int index = state_stage_index_for(state, def);
  return index >= 0 && def.stages[static_cast<std::size_t>(index)].has_value();
}

int state_stage_index_for(int state, const ThoughtDef& def) {
  return std::min(state, static_cast<int>(def.stages.size()) - 1);
}

int free_colonists_and_prisoners_spawned_count(const World& world) {
  // FreeColonistsSpawned plus PrisonersOfColonySpawned: the sim takes no
  // prisoners.
  return static_cast<int>(world.map().map_pawns().free_colonists_spawned().size());
}

}  // namespace needs

namespace {

using namespace needs;

// Pawn_NeedsTracker.NeedsTrackerTickInterval's hash interval, and
// Need_Seeker.NeedInterval's share of an hour (150 of 2500 ticks).
constexpr int kNeedInterval = 150;
constexpr float kSeekerHoursPerInterval = 0.06f;
MoodNeed* mood_of(Pawn& pawn) { return pawn.ai.needs.mood ? &*pawn.ai.needs.mood : nullptr; }

// Need.CurLevel's setter: Mathf.Clamp(value, 0, MaxLevel 1).
void set_cur_level(MoodNeed& mood, float value) { mood.cur_level = mathf::clamp(value, 0.0f, 1.0f); }

// HediffSet.DisablesNeed and EnablesNeed (CacheNeeds over the hediffs'
// chemical needs and current stages).
bool hediffs_disable_need(const Pawn& pawn, const NeedDef& def) {
  for (const HediffRecord& hediff : pawn.health.hediffs) {
    const HediffStage* stage = health::hediff_stage(hediff);
    if (stage != nullptr && std::ranges::find(stage->disables_needs, &def) != stage->disables_needs.end()) return true;
  }
  return false;
}

bool hediffs_enable_need(const Pawn& pawn, const NeedDef& def) {
  for (const HediffRecord& hediff : pawn.health.hediffs) {
    if (hediff.def->chemical_need == &def) return true;
    const HediffStage* stage = health::hediff_stage(hediff);
    if (stage != nullptr && std::ranges::find(stage->enables_needs, &def) != stage->enables_needs.end()) return true;
  }
  return false;
}

// Pawn_GeneTracker.DisablesNeed and EnablesNeed (RecacheNeeds over the active genes).
bool genes_disable_need(const Pawn& pawn, const NeedDef& def) {
  for (const GeneRecord& gene : pawn.genes) {
    if (gene_active(pawn, gene) &&
        std::ranges::find(gene.def->disables_needs, &def) != gene.def->disables_needs.end()) {
      return true;
    }
  }
  return false;
}

bool genes_enable_need(const Pawn& pawn, const NeedDef& def) {
  for (const GeneRecord& gene : pawn.genes) {
    if (gene_active(pawn, gene) && std::ranges::find(gene.def->enables_needs, &def) != gene.def->enables_needs.end()) {
      return true;
    }
  }
  return false;
}

// TraitSet.DisablesNeed and EnablesNeed (RecacheTraits over the unsuppressed traits).
bool traits_disable_need(const Pawn& pawn, const NeedDef& def, bool enables) {
  for (const TraitRecord& trait : pawn.traits) {
    if (trait.suppressed) continue;
    const TraitDegreeData* data = trait.def->data_at_degree(trait.degree);
    if (data == nullptr) continue;
    const std::vector<const NeedDef*>& needs = enables ? data->enables_needs : data->disables_needs;
    if (std::ranges::find(needs, &def) != needs.end()) return true;
  }
  return false;
}

bool of_player_faction(const World& world, FactionId faction) {
  const Faction* player = world.player_faction();
  return player != nullptr && faction != kNoFaction && faction == player->id;
}

// Need.IsFrozen: Suspended (never in the sim), asleep for a need that
// freezes while sleeping, in a mental state for one that freezes then, and
// neither spawned nor held by a spawned thing (a pawn that left the map;
// caravans and transport pods are not modelled). CompCanBeDormant's
// dormancy is a mechanoid's.
bool need_frozen(const World& world, const Pawn& pawn, const NeedDef& def) {
  if (def.freeze_while_sleeping && !combat::awake(world, pawn)) return true;
  if (def.freeze_in_mental_state && pawn.in_mental_state()) return true;
  return !pawn.spawned_or_any_parent_spawned();
}

// One mood thought as ThoughtHandler's lists hold it: a memory (a copy, as
// the list keeps the C# objects a later removal leaves alive) or a cached
// situational thought.
struct MoodThought {
  bool memory = false;
  MemoryThought m;
  SituationalThought s;

  const ThoughtDef& def() const { return memory ? *m.def : *s.def; }
  int cur_stage_index() const { return memory ? m.forced_stage : s.cur_stage_index; }
};

// Thought.MoodOffset: 0 without a stage (an error the game logs) or when the
// thought is nullified; else the stage's baseMoodEffect, times the
// effect-multiplying stat (through its curve) and the worker's MoodMultiplier.
float thought_mood_offset_base(World& world, Pawn& pawn, const ThoughtDef& def, int stage_index) {
  if (stage_index < 0 || stage_index >= static_cast<int>(def.stages.size()) ||
      !def.stages[static_cast<std::size_t>(stage_index)].has_value()) {
    return 0.0f;
  }
  if (thought_nullified(world, pawn, def)) return 0.0f;
  float num = def.stages[static_cast<std::size_t>(stage_index)]->base_mood_effect;
  if (def.effect_multiplying_stat != nullptr) {
    if (world.stats == nullptr) throw std::logic_error("a thought's effectMultiplyingStat needs World.stats");
    const float stat = world.stats->stat_value(pawn, *def.effect_multiplying_stat, true);
    num = def.effect_multiplying_stat_curve.empty() ? num * stat : num * def.effect_multiplying_stat_curve.evaluate(stat);
  }
  if (!def.worker_class.empty()) num *= worker_mood_multiplier(world, pawn, def);
  return num;
}

// Thought_Memory.DurationTicks.
int duration_ticks(const MemoryThought& memory) {
  return memory.duration_ticks_override < 0 ? memory.def->duration_ticks() : memory.duration_ticks_override;
}

// Thought_Memory.MoodOffset.
float memory_mood_offset(World& world, Pawn& pawn, const MemoryThought& memory) {
  const ThoughtDef& def = *memory.def;
  if (thought_nullified(world, pawn, def)) return 0.0f;
  float num = thought_mood_offset_base(world, pawn, def, memory.forced_stage);
  num *= memory.mood_power_factor;
  num += static_cast<float>(memory.mood_offset);
  if (def.lerp_mood_to_zero) {
    num *= 1.0f - static_cast<float>(memory.age) / static_cast<float>(duration_ticks(memory));
  }
  return num;
}

float mood_offset(World& world, Pawn& pawn, const MoodThought& thought) {
  if (thought.memory) return memory_mood_offset(world, pawn, thought.m);
  // Thought_Situational_Recluse.MoodOffset replaces Thought.MoodOffset.
  if (MoodDefs::of(world.pack()).info(*thought.s.def).recluse) return recluse_mood_offset(world, pawn);
  return thought_mood_offset_base(world, pawn, *thought.s.def, thought.s.cur_stage_index);
}

// Thought_Memory.LabelCap compared between two memories of the def about
// different pawns: the label differs when it names the other pawn, since
// pawn names are unique.
bool memory_labels_equal(const World& world, const MemoryThought& a, const MemoryThought& b) {
  if (a.other_pawn == b.other_pawn) return true;
  const ThoughtInfo& info = MoodDefs::of(world.pack()).info(*a.def);
  const auto names = [&](int stage) {
    return stage >= 0 && stage < static_cast<int>(info.stage_label_names_other.size()) &&
           info.stage_label_names_other[static_cast<std::size_t>(stage)];
  };
  // Two labels of one stage (GroupsWith compares labels only within a group).
  return !names(a.forced_stage) && !names(b.forced_stage);
}

// Thought.GroupsWith, and Thought_Memory.GroupsWith for a memory.
bool groups_with(const World& world, const MoodThought& self, const MoodThought& other) {
  if (self.memory && !other.memory) return false;
  if (&self.def() != &other.def()) return false;
  if (self.cur_stage_index() != other.cur_stage_index() && !self.def().stages_stack) return false;
  if (!self.memory) return true;
  if (self.m.other_pawn != other.m.other_pawn) return memory_labels_equal(world, self.m, other.m);
  return true;
}

// MemoryThoughtHandler.NumMemoriesInGroup and OldestMemoryInGroup of a group
// memory.
bool memory_groups_with(const World& world, const MemoryThought& memory, const MemoryThought& group) {
  MoodThought a;
  a.memory = true;
  a.m = memory;
  MoodThought b;
  b.memory = true;
  b.m = group;
  return groups_with(world, a, b);
}

int num_memories_in_group(const World& world, const MoodNeed& mood, const MemoryThought& group) {
  int num = 0;
  for (const MemoryThought& memory : mood.memories) {
    if (memory_groups_with(world, memory, group)) ++num;
  }
  return num;
}

MemoryThought* oldest_memory_in_group(const World& world, MoodNeed& mood, const MemoryThought& group) {
  MemoryThought* result = nullptr;
  int age = -9999;
  for (MemoryThought& memory : mood.memories) {
    if (memory_groups_with(world, memory, group) && memory.age > age) {
      result = &memory;
      age = memory.age;
    }
  }
  return result;
}

int num_memories_of_def(const MoodNeed& mood, const ThoughtDef& def) {
  return static_cast<int>(std::ranges::count_if(mood.memories, [&](const MemoryThought& m) { return m.def == &def; }));
}

MemoryThought* oldest_memory_of_def(MoodNeed& mood, const ThoughtDef& def) {
  MemoryThought* result = nullptr;
  int age = -9999;
  for (MemoryThought& memory : mood.memories) {
    if (memory.def == &def && memory.age > age) {
      result = &memory;
      age = memory.age;
    }
  }
  return result;
}

// MemoryThoughtHandler.RemoveMemory: the memory leaves the list (the game
// warns when it is not there).
void remove_memory(MoodNeed& mood, int id) {
  const auto it = std::ranges::find_if(mood.memories, [id](const MemoryThought& m) { return m.id == id; });
  if (it != mood.memories.end()) mood.memories.erase(it);
}

void try_gain_memory_thought(World& world, Pawn& pawn, MemoryThought thought, const Pawn* other_pawn);

// MemoryThoughtHandler.RemoveMemoriesOfDef.
void remove_memories_of_def(MoodNeed& mood, const ThoughtDef& def) {
  std::erase_if(mood.memories, [&](const MemoryThought& m) { return m.def == &def; });
}

// ThoughtMaker.MakeThought(def) of a memory: a Thought_Memory with its
// defaults. Throws for a thought class the sim does not make.
MemoryThought make_memory(World& world, MoodNeed& mood, const ThoughtDef& def) {
  const ThoughtInfo& info = MoodDefs::of(world.pack()).info(def);
  if (!info.is_memory) throw std::logic_error("ThoughtDef " + def.def_name + " is not a memory thought");
  if (!info.plain_memory) {
    throw std::logic_error("ThoughtDef " + def.def_name + ": memory class " + def.thought_class +
                           " is outside the model");
  }
  MemoryThought thought;
  thought.id = mood.next_memory_id++;
  thought.def = &def;
  return thought;
}

// Thought_Situational.Notify_BecameActive and Notify_BecameInactive.
void notify_became_active(World& world, Pawn& pawn, const ThoughtDef& def) {
  if (def.produces_memory_thought == nullptr) return;
  if (MoodNeed* mood = mood_of(pawn)) remove_memories_of_def(*mood, *def.produces_memory_thought);
}

void notify_became_inactive(World& world, Pawn& pawn, const ThoughtDef& def) {
  if (def.produces_memory_thought == nullptr) return;
  try_gain_memory(world, pawn, *def.produces_memory_thought);
}

// Thought_Situational.RecalculateState of the cached thought at the index.
void recalculate_state(World& world, Pawn& pawn, std::size_t index) {
  MoodNeed& mood = *mood_of(pawn);
  const ThoughtDef& def = *mood.situational[index].def;
  const bool active = mood.situational[index].cur_stage_index >= 0;
  const std::size_t cached = mood.situational.size();
  const int state = worker_current_state(world, pawn, def);
  int stage = -1;
  if (state_active_for(state, def)) stage = state_stage_index_for(state, def);
  // C#'s foreach over the cache throws if a worker changed it; none does.
  if (mood_of(pawn)->situational.size() != cached) {
    throw std::logic_error("the thought worker of " + def.def_name + " changed the situational cache");
  }
  mood.situational[index].cur_stage_index = stage;
  const bool active2 = stage >= 0;
  if (active && !active2) notify_became_inactive(world, pawn, def);
  if (!active && active2) notify_became_active(world, pawn, def);
}

// SituationalThoughtHandler.TryCreateThought: the thought when the pawn can
// get it and its worker's state is active, its state recalculated.
void try_create_thought(World& world, Pawn& pawn, const ThoughtDef& def) {
  // A worker whose state lies outside a fight never makes its thought, and
  // CanGetThought, asked first, changes nothing (its colony expectation
  // reads the colony's wealth, which the sim has not).
  if (MoodDefs::of(world.pack()).info(def).worker == WorkerKind::Inactive) return;
  if (!can_get_thought(world, pawn, def)) return;
  if (!state_active_for(worker_current_state(world, pawn, def), def)) return;
  MoodNeed& mood = *mood_of(pawn);
  mood.situational.push_back({&def, -1});
  recalculate_state(world, pawn, mood.situational.size() - 1);
}

// SituationalThoughtHandler.UpdateAllMoodThoughts: every cached thought's
// state, then a thought for each situational def not cached yet. The
// pawn has no ideoligion, so no precept adds one.
void update_all_mood_thoughts(World& world, Pawn& pawn) {
  MoodNeed& mood = *mood_of(pawn);
  mood.situational_dirty = false;
  for (std::size_t i = 0; i < mood_of(pawn)->situational.size(); ++i) recalculate_state(world, pawn, i);
  for (const ThoughtDef* def : MoodDefs::of(world.pack()).situational_non_social) {
    const std::vector<SituationalThought>& cached = mood_of(pawn)->situational;
    const bool found = std::ranges::any_of(cached, [def](const SituationalThought& t) { return t.def == def; });
    if (!found) try_create_thought(world, pawn, *def);
  }
}

// ThoughtHandler.GetAllMoodThoughts: the memories whose MoodOffset is not 0,
// then SituationalThoughtHandler.AppendMoodThoughts (the cache updated when
// dirty, then its active thoughts).
std::vector<MoodThought> all_mood_thoughts(World& world, Pawn& pawn) {
  std::vector<MoodThought> out;
  for (const MemoryThought& memory : mood_of(pawn)->memories) {
    if (memory_mood_offset(world, pawn, memory) != 0.0f) {
      MoodThought thought;
      thought.memory = true;
      thought.m = memory;
      out.push_back(thought);
    }
  }
  if (mood_of(pawn)->situational_dirty) update_all_mood_thoughts(world, pawn);
  for (const SituationalThought& cached : mood_of(pawn)->situational) {
    if (cached.cur_stage_index >= 0) {
      MoodThought thought;
      thought.s = cached;
      out.push_back(thought);
    }
  }
  return out;
}

// ThoughtHandler.MoodOffsetOfGroup.
float mood_offset_of_group(World& world, Pawn& pawn, const MoodThought& group) {
  std::vector<MoodThought> thoughts = all_mood_thoughts(world, pawn);
  for (std::size_t i = thoughts.size(); i-- > 0;) {
    if (!groups_with(world, thoughts[i], group)) thoughts.erase(thoughts.begin() + static_cast<std::ptrdiff_t>(i));
  }
  if (thoughts.empty()) return 0.0f;
  float num = 0.0f;
  float num2 = 1.0f;
  float num3 = 0.0f;
  for (const MoodThought& thought : thoughts) {
    num += mood_offset(world, pawn, thought);
    num3 += num2;
    num2 *= thought.def().stacked_effect_multiplier;
  }
  const float num4 = num / static_cast<float>(thoughts.size());
  return num4 * num3;
}

// MemoryThoughtHandler.MemoryThoughtInterval: every memory ages 150 ticks
// (Thought_Memory.ThoughtInterval), then RemoveExpiredMemories from the
// end, each expired one's nextThought gained.
void memory_thought_interval(World& world, Pawn& pawn) {
  for (MemoryThought& memory : mood_of(pawn)->memories) memory.age += kNeedInterval;
  for (int num = static_cast<int>(mood_of(pawn)->memories.size()) - 1; num >= 0; --num) {
    MoodNeed& mood = *mood_of(pawn);
    if (num >= static_cast<int>(mood.memories.size())) continue;
    const MemoryThought memory = mood.memories[static_cast<std::size_t>(num)];
    // Thought_Memory.ShouldDiscard.
    if (memory.permanent || memory.age <= duration_ticks(memory)) continue;
    remove_memory(mood, memory.id);
    if (memory.def->next_thought != nullptr) try_gain_memory(world, pawn, *memory.def->next_thought);
  }
}

// PawnRecentMemory.RecentMemoryInterval: a spawned pawn not in the dark
// (GlowGrid.PsychGlowAt) saw light now.
void recent_memory_interval(World& world, Pawn& pawn) {
  if (!pawn.spawned) return;
  if (world.map().glow_grid().psych_glow_at(pawn.position) != PsychGlow::Dark) {
    mood_of(pawn)->last_light_tick = world.tick();
  }
}

// Need_Mood.NeedInterval: Need_Seeker.NeedInterval, then
// PawnRecentMemory.RecentMemoryInterval and ThoughtHandler.ThoughtInterval
// (SituationalThoughtHandler.SituationalThoughtInterval, whose expired social
// cache entries are social thoughts', then the memories). PawnObserver's
// interval is left out (needs.hpp).
void mood_need_interval(World& world, Pawn& pawn) {
  {
    MoodNeed& mood = *mood_of(pawn);
    const NeedDef& def = *mood.def;
    if (!need_frozen(world, pawn, def)) {
      const float instant = mood_instant_level(world, pawn);
      MoodNeed& level = *mood_of(pawn);
      if (instant > level.cur_level) {
        set_cur_level(level, level.cur_level + def.seeker_rise_per_hour * kSeekerHoursPerInterval);
        set_cur_level(level, mathf::min(level.cur_level, instant));
      }
      if (instant < level.cur_level) {
        set_cur_level(level, level.cur_level - def.seeker_fall_per_hour * kSeekerHoursPerInterval);
        set_cur_level(level, mathf::max(level.cur_level, instant));
      }
    }
  }
  recent_memory_interval(world, pawn);
  update_all_mood_thoughts(world, pawn);
  memory_thought_interval(world, pawn);
}

// The base of the mood: HediffSet.OverrideMoodBase (the first hediff whose
// stage sets overrideMoodBase), else the NeedDef's baseLevel.
float mood_base(const Pawn& pawn, const NeedDef& def) {
  for (const HediffRecord& hediff : pawn.health.hediffs) {
    const HediffStage* stage = health::hediff_stage(hediff);
    if (stage != nullptr && stage->override_mood_base >= 0.0f) return stage->override_mood_base;
  }
  return def.base_level;
}

// MemoryThoughtHandler.TryGainMemory(Thought_Memory newThought, Pawn otherPawn).
void try_gain_memory_thought(World& world, Pawn& pawn, MemoryThought thought, const Pawn* other_pawn) {
  const ThoughtDef& def = *thought.def;
  if (!can_get_thought(world, pawn, def)) return;
  if (MoodDefs::of(world.pack()).info(def).is_social) {
    throw std::logic_error("ThoughtDef " + def.def_name + ": social memories are outside the model");
  }
  thought.other_pawn = other_pawn;
  // Thought_Memory.TryMergeWithExistingMemory: past the def's stack limit the
  // oldest memory of the group renews instead (the bubble is a mote).
  bool merged = false;
  {
    MoodNeed& mood = *mood_of(pawn);
    if (num_memories_in_group(world, mood, thought) >= def.stack_limit) {
      if (MemoryThought* oldest = oldest_memory_in_group(world, mood, thought)) {
        oldest->age = 0;
        merged = true;
      }
    }
    if (!merged) mood.memories.push_back(thought);
    if (def.stack_limit_for_same_other_pawn >= 0) {
      while (num_memories_in_group(world, mood, thought) > def.stack_limit_for_same_other_pawn) {
        remove_memory(mood, oldest_memory_in_group(world, mood, thought)->id);
      }
    }
    if (def.stack_limit >= 0) {
      while (num_memories_of_def(mood, def) > def.stack_limit) remove_memory(mood, oldest_memory_of_def(mood, def)->id);
    }
  }
  if (def.thought_to_make != nullptr) try_gain_memory(world, pawn, *def.thought_to_make, thought.other_pawn);
  // The group's Notify_NewThoughtInGroupAdded does nothing for Thought_Memory;
  // replaceThoughts leave.
  if (!def.replace_thoughts.empty()) {
    MoodNeed& mood = *mood_of(pawn);
    const std::vector<MemoryThought> copy = mood.memories;
    for (const MemoryThought& memory : copy) {
      if (std::ranges::find(def.replace_thoughts, memory.def) != def.replace_thoughts.end()) {
        remove_memory(mood, memory.id);
      }
    }
  }
}

}  // namespace

bool should_have_need(const World& world, const Pawn& pawn, const NeedDef& def) {
  const RaceProperties& race = race_props(pawn);
  if (race.intelligence < def.min_intelligence) return false;
  if ((def.developmental_stage_filter & developmental_stage(pawn)) == DevelopmentalStage::None) return false;
  const bool player = of_player_faction(world, pawn.faction);
  if (def.colonists_only && !player) return false;
  // playerMechsOnly: no mechanoid of a fight has an overseer.
  if (def.player_mechs_only) return false;
  if (def.colonist_and_prisoners_only && !player && !of_player_faction(world, pawn.host_faction)) return false;
  if (hediffs_disable_need(pawn, def)) return false;
  if (genes_disable_need(pawn, def)) return false;
  if (traits_disable_need(pawn, def, false)) return false;
  // The pawn has no ideoligion (Ideo.DisablesNeed, EnablesNeed and the
  // nullifying precepts below).
  bool caused = false;
  bool enabled = false;
  if (def.only_if_caused_by_hediff) {
    caused = true;
    if (hediffs_enable_need(pawn, def)) enabled = true;
  }
  if (def.only_if_caused_by_gene) {
    caused = true;
    if (genes_enable_need(pawn, def)) enabled = true;
  }
  if (def.only_if_caused_by_ideo) caused = true;
  if (def.only_if_caused_by_trait) {
    caused = true;
    if (traits_disable_need(pawn, def, true)) enabled = true;
  }
  if (caused && !enabled) return false;
  if (def.never_on_prisoner && pawn.is_prisoner()) return false;
  if (def.never_on_slave && pawn.is_slave()) return false;
  if (pawn.mutant != nullptr && pawn.mutant->disable_needs) {
    const auto& allowed = pawn.mutant->need_whitelist;
    if (std::ranges::find(allowed, &def) == allowed.end()) return false;
  }
  if (!def.title_required_any.empty()) {
    // Pawn_RoyaltyTracker.AllTitlesInEffectForReading.
    const bool held = std::ranges::any_of(pawn.royal_titles, [&](const RoyalTitleRecord& title) {
      return std::ranges::find(def.title_required_any, title.def) != def.title_required_any.end();
    });
    if (!held) return false;
  }
  if (!def.hediff_required_any.empty()) {
    const bool has = std::ranges::any_of(def.hediff_required_any, [&](const HediffDef* hediff) {
      return hediff != nullptr && health::has_hediff(pawn, *hediff);
    });
    if (!has) return false;
  }
  // The game names this need.
  if (def.def_name == "Authority") return false;
  if (def.slaves_only && !pawn.is_slave()) return false;
  if (!def.required_comps.empty()) {
    throw std::logic_error("NeedDef " + def.def_name + ": requiredComps is outside the model");
  }
  // NeedDefOf.Food and Rest: RaceProperties.EatsFood and needsRest.
  if (def.def_name == "Food") return race.food_type != FoodTypeFlags::None;
  if (def.def_name == "Rest") return race.needs_rest;
  return true;
}

void add_or_remove_needs_as_appropriate(World& world, Pawn& pawn) {
  const NeedDef& mood_def = MoodDefs::of(world.pack()).mood;
  for (const NeedDef& def : world.pack().defs<NeedDef>()) {
    // Only Need_Mood is modelled; the other needs lie outside a fight.
    if (&def != &mood_def) continue;
    const bool has = pawn.ai.needs.mood.has_value();
    if (should_have_need(world, pawn, def)) {
      if (!has) {
        // AddNeed: the need made (Need's constructor sets its initial
        // level), then SetInitialLevel.
        MoodNeed mood;
        mood.def = &def;
        set_cur_level(mood, 0.5f);
        pawn.ai.needs.mood = std::move(mood);
      }
    } else if (has) {
      // RemoveNeed (Need.OnNeedRemoved does nothing for the mood).
      pawn.ai.needs.mood.reset();
    }
  }
}

void set_initial_need_levels(Pawn& pawn) {
  // Need.SetInitialLevel: CurLevelPercentage 0.5 (MaxLevel 1).
  if (MoodNeed* mood = mood_of(pawn)) set_cur_level(*mood, 0.5f);
}

void needs_tracker_tick_interval(World& world, Pawn& pawn, int delta) {
  if (!gen::is_hash_interval_tick(world.tick(), pawn.id, kNeedInterval, delta)) return;
  if (mood_of(pawn) != nullptr) mood_need_interval(world, pawn);
}

float mood_level(const Pawn& pawn) { return pawn.ai.needs.mood ? pawn.ai.needs.mood->cur_level : 0.5f; }

float mood_instant_level(World& world, Pawn& pawn) {
  MoodNeed* mood = mood_of(pawn);
  if (mood == nullptr) throw std::logic_error(describe(pawn) + " has no mood need");
  if (mood->last_instant_mood_check_tick != world.tick()) {
    float level = total_mood_offset(world, pawn);
    mood = mood_of(pawn);
    // The mood points of life outside the fight stand for colony thoughts.
    level += mood->outside_mood_offset;
    if (is_colonist(world, pawn) || is_prisoner_of_colony(world, pawn)) {
      if (world.difficulty == nullptr) throw std::logic_error("a colonist's mood needs World.difficulty");
      level += world.difficulty->colonist_mood_offset;
    }
    mood->last_instant_mood = mathf::clamp01(mood_base(pawn, *mood->def) + level / 100.0f);
    mood->last_instant_mood_check_tick = world.tick();
  }
  return mood->last_instant_mood;
}

float total_mood_offset(World& world, Pawn& pawn) {
  if (mood_of(pawn) == nullptr) throw std::logic_error(describe(pawn) + " has no mood need");
  // ThoughtHandler.GetDistinctMoodThoughtGroups: each thought that groups
  // with an earlier one leaves.
  std::vector<MoodThought> groups = all_mood_thoughts(world, pawn);
  for (std::size_t num = groups.size(); num-- > 0;) {
    for (std::size_t i = 0; i < num; ++i) {
      if (groups_with(world, groups[i], groups[num])) {
        groups.erase(groups.begin() + static_cast<std::ptrdiff_t>(num));
        break;
      }
    }
  }
  float num = 0.0f;
  for (const MoodThought& group : groups) num += mood_offset_of_group(world, pawn, group);
  return num;
}

void try_gain_memory(World& world, Pawn& pawn, const ThoughtDef& def, const Pawn* other_pawn) {
  MoodNeed* mood = mood_of(pawn);
  if (mood == nullptr) return;
  try_gain_memory_thought(world, pawn, make_memory(world, *mood, def), other_pawn);
}

void try_gain_memory_fast(World& world, Pawn& pawn, const ThoughtDef& def) {
  MoodNeed* mood = mood_of(pawn);
  if (mood == nullptr) return;
  for (MemoryThought& memory : mood->memories) {
    if (memory.def == &def) {
      memory.age = 0;
      return;
    }
  }
  try_gain_memory(world, pawn, def);
}

void notify_situational_thoughts_dirty(Pawn& pawn) {
  MoodNeed* mood = mood_of(pawn);
  if (mood == nullptr) return;
  mood->situational.clear();
  mood->situational_dirty = true;
}

void recent_memory_notify_spawned(World& world, Pawn& pawn) {
  // PawnRecentMemory.Notify_Spawned; its outdoor tick is out of scope.
  if (MoodNeed* mood = mood_of(pawn)) mood->last_light_tick = world.tick();
}

}  // namespace rwsim
