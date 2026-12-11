#pragma once

// Job and AI definitions: Verse.JobDef, Verse.AI.DutyDef, Verse.ThinkTreeDef
// with the think node trees they carry, Verse.MentalStateDef,
// Verse.ManeuverDef and Verse.ClamorDef.

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "rwsim/core/json.hpp"
#include "rwsim/core/ranges.hpp"
#include "rwsim/core/types.hpp"
#include "rwsim/data/common_enums.hpp"
#include "rwsim/data/def.hpp"
#include "rwsim/data/verb_properties.hpp"

namespace rwsim {

struct ClamorDef : Def {
  static constexpr std::string_view kTypeName = "ClamorDef";

  template <class B>
  void bind(B& b) {
    Def::bind(b);
  }
};

// One node of a Verse.AI.ThinkNode tree. The base class members are bound;
// everything a node subclass adds (tagToGive, treeDef, targetAcquireRadius,
// ...) stays in params for the ai area, which knows each class.
struct ThinkNodeSpec {
  std::string class_name;
  std::vector<ThinkNodeSpec> sub_nodes;
  float priority = -1.0f;
  std::string tag;
  bool leave_joinable_lord_if_issues_job = false;
  Json params;

  template <class B>
  void bind(B& b) {
    b.type_name("@Class", class_name);
    b.field("subNodes", sub_nodes);
    b.field("priority", priority);
    b.field("tag", tag);
    b.field("leaveJoinableLordIfIssuesJob", leave_joinable_lord_if_issues_job);
    b.remaining(params);
  }
};

struct JobDef : Def {
  static constexpr std::string_view kTypeName = "JobDef";

  std::string driver_class;
  std::string report_string = "Doing something.";
  bool player_interruptible = true;
  bool force_complete_before_next_job = false;
  CheckJobOverrideOnDamageMode check_override_on_damage = CheckJobOverrideOnDamageMode::Always;
  bool always_show_weapon = false;
  bool never_show_weapon = false;
  bool suspendable = true;
  bool casual_interruptible = true;
  bool allow_opportunistic_prefix = false;
  bool collide_with_pawns = false;
  bool is_idle = false;
  bool never_flee_from_enemies = false;
  bool sleep_can_interrupt = true;
  bool make_target_prisoner = false;
  int wait_after_arriving = 0;
  bool carry_thing_after_job = false;
  bool drop_thing_before_job = true;
  bool is_crawling_if_downed = true;
  bool always_show_report = false;
  bool ability_casting = false;
  bool try_start_flying = false;
  bool if_flying_keep_flying = false;
  float override_fly_chance = -1.0f;
  bool display_as_area_in_float_menu = true;
  bool ignore_fence_blocked = false;
  int joy_duration = 4000;
  int joy_max_participants = 1;
  float joy_gain_rate = 1.0f;
  const SkillDef* joy_skill = nullptr;
  float joy_xp_per_tick = 0.0f;
  // Rot4.Invalid when absent.
  std::optional<Rot4> face_dir;
  int learning_duration = 20000;
  bool boarding_gravship = false;

  template <class B>
  void bind(B& b) {
    Def::bind(b);
    b.type_name("driverClass", driver_class);
    b.field("reportString", report_string);
    b.field("playerInterruptible", player_interruptible);
    b.field("forceCompleteBeforeNextJob", force_complete_before_next_job);
    b.field("checkOverrideOnDamage", check_override_on_damage);
    b.field("alwaysShowWeapon", always_show_weapon);
    b.field("neverShowWeapon", never_show_weapon);
    b.field("suspendable", suspendable);
    b.field("casualInterruptible", casual_interruptible);
    b.field("allowOpportunisticPrefix", allow_opportunistic_prefix);
    b.field("collideWithPawns", collide_with_pawns);
    b.field("isIdle", is_idle);
    b.field("neverFleeFromEnemies", never_flee_from_enemies);
    b.field("sleepCanInterrupt", sleep_can_interrupt);
    b.field("makeTargetPrisoner", make_target_prisoner);
    b.field("waitAfterArriving", wait_after_arriving);
    b.field("carryThingAfterJob", carry_thing_after_job);
    b.field("dropThingBeforeJob", drop_thing_before_job);
    b.field("isCrawlingIfDowned", is_crawling_if_downed);
    b.field("alwaysShowReport", always_show_report);
    b.field("abilityCasting", ability_casting);
    b.field("tryStartFlying", try_start_flying);
    b.field("ifFlyingKeepFlying", if_flying_keep_flying);
    b.field("overrideFlyChance", override_fly_chance);
    b.field("displayAsAreaInFloatMenu", display_as_area_in_float_menu);
    b.field("ignoreFenceBlocked", ignore_fence_blocked);
    b.field("joyDuration", joy_duration);
    b.field("joyMaxParticipants", joy_max_participants);
    b.field("joyGainRate", joy_gain_rate);
    b.field("joySkill", joy_skill);
    b.field("joyXpPerTick", joy_xp_per_tick);
    b.field("faceDir", face_dir);
    b.field("learningDuration", learning_duration);
    b.field("boardingGravship", boarding_gravship);
    b.ignore({"taleOnCompletion", "joyKind", "containerReservationLayer"});
  }
};

struct DutyDef : Def {
  static constexpr std::string_view kTypeName = "DutyDef";

  std::optional<ThinkNodeSpec> think_node;
  std::optional<ThinkNodeSpec> constant_think_node;
  bool always_show_weapon = false;
  ThinkTreeDutyHook hook = ThinkTreeDutyHook::HighPriority;
  RandomSocialMode social_mode_max = RandomSocialMode::SuperActive;
  bool threat_disabled = false;
  bool ritual_spectate_target = false;
  bool force_face_up_posture = false;
  std::optional<bool> draw_body_override;

  template <class B>
  void bind(B& b) {
    Def::bind(b);
    b.field("thinkNode", think_node);
    b.field("constantThinkNode", constant_think_node);
    b.field("alwaysShowWeapon", always_show_weapon);
    b.field("hook", hook);
    b.field("socialModeMax", social_mode_max);
    b.field("threatDisabled", threat_disabled);
    b.field("ritualSpectateTarget", ritual_spectate_target);
    b.field("forceFaceUpPosture", force_face_up_posture);
    b.field("drawBodyOverride", draw_body_override);
  }
};

struct ThinkTreeDef : Def {
  static constexpr std::string_view kTypeName = "ThinkTreeDef";

  std::optional<ThinkNodeSpec> think_root;
  std::string insert_tag;
  float insert_priority = 0.0f;

  template <class B>
  void bind(B& b) {
    Def::bind(b);
    b.field("thinkRoot", think_root);
    b.field("insertTag", insert_tag);
    b.field("insertPriority", insert_priority);
  }
};

struct MentalStateDef : Def {
  static constexpr std::string_view kTypeName = "MentalStateDef";

  std::string state_class = "MentalState";
  std::string worker_class = "MentalStateWorker";
  MentalStateCategory category = MentalStateCategory::Undefined;
  bool prisoners_can_do = true;
  bool slaves_can_do = true;
  bool in_caravan_can_do = false;
  bool colonists_only = false;
  bool slaves_only = false;
  std::vector<const PawnCapacityDef*> required_capacities;
  bool downed_can_do = false;
  bool unspawned_not_in_caravan_can_do = false;
  bool block_normal_thoughts = false;
  bool stops_jobs = true;
  bool block_random_interaction = false;
  bool allow_beatfire = false;
  DrugCategory drug_category = DrugCategory::Any;
  bool ignore_drug_policy = false;
  IntRange ticks_between_rambling_range = IntRange::zero();
  float recovery_mtb_days = 1.0f;
  int min_ticks_before_recovery = 500;
  int max_ticks_before_recovery = 99999999;
  bool recover_from_sleep = false;
  bool recover_from_downed = true;
  bool recover_from_captured = true;
  bool recover_from_collapsing_exhausted = true;
  bool allow_guilty = true;
  bool escaping_prisoners_ignore = false;
  bool blocks_defend_and_expand_hive = false;

  // MentalStateDef.IsAggro.
  bool is_aggro() const { return category == MentalStateCategory::Aggro; }

  template <class B>
  void bind(B& b) {
    Def::bind(b);
    b.type_name("stateClass", state_class);
    b.type_name("workerClass", worker_class);
    b.field("category", category);
    b.field("prisonersCanDo", prisoners_can_do);
    b.field("slavesCanDo", slaves_can_do);
    b.field("inCaravanCanDo", in_caravan_can_do);
    b.field("colonistsOnly", colonists_only);
    b.field("slavesOnly", slaves_only);
    b.field("requiredCapacities", required_capacities);
    b.field("downedCanDo", downed_can_do);
    b.field("unspawnedNotInCaravanCanDo", unspawned_not_in_caravan_can_do);
    b.field("blockNormalThoughts", block_normal_thoughts);
    b.field("stopsJobs", stops_jobs);
    b.field("blockRandomInteraction", block_random_interaction);
    b.field("allowBeatfire", allow_beatfire);
    b.field("drugCategory", drug_category);
    b.field("ignoreDrugPolicy", ignore_drug_policy);
    b.field("ticksBetweenRamblingRange", ticks_between_rambling_range);
    b.field("recoveryMtbDays", recovery_mtb_days);
    b.field("minTicksBeforeRecovery", min_ticks_before_recovery);
    b.field("maxTicksBeforeRecovery", max_ticks_before_recovery);
    b.field("recoverFromSleep", recover_from_sleep);
    b.field("recoverFromDowned", recover_from_downed);
    b.field("recoverFromCaptured", recover_from_captured);
    b.field("recoverFromCollapsingExhausted", recover_from_collapsing_exhausted);
    b.field("allowGuilty", allow_guilty);
    b.field("escapingPrisonersIgnore", escaping_prisoners_ignore);
    b.field("blocksDefendAndExpandHive", blocks_defend_and_expand_hive);
    b.ignore({"blockInteractionInitiationExcept", "blockInteractionRecipientExcept", "stateEffecter", "tale",
              "moodRecoveryThought", "beginLetter", "beginLetterLabel", "beginLetterDef", "nameColor",
              "recoveryMessage", "baseInspectLine"});
  }
};

// Verse.MentalBreakDef: the break that starts a mental state. The mood-driven
// MentalBreaker that picks one is deferred; the sim reads mentalState
// (MentalStateUtility.IsHavingMentalBreak).
struct MentalBreakDef : Def {
  static constexpr std::string_view kTypeName = "MentalBreakDef";

  std::string worker_class = "MentalBreakWorker";
  const MentalStateDef* mental_state = nullptr;
  float base_commonality = 0.0f;
  MentalBreakIntensity intensity = MentalBreakIntensity::None;
  const TraitDef* required_trait = nullptr;
  const GeneDef* required_gene = nullptr;
  bool anomalous_break = false;
  bool quest_lodgers_can_do = true;

  template <class B>
  void bind(B& b) {
    Def::bind(b);
    b.type_name("workerClass", worker_class);
    b.field("mentalState", mental_state);
    b.field("baseCommonality", base_commonality);
    b.field("intensity", intensity);
    b.field("requiredTrait", required_trait);
    b.field("requiredGene", required_gene);
    b.field("anomalousBreak", anomalous_break);
    b.field("questLodgersCanDo", quest_lodgers_can_do);
    b.ignore({"commonalityFactorPerPopulationCurve", "requiredPrecept", "layerWhitelist"});
  }
};

struct ManeuverDef : Def {
  static constexpr std::string_view kTypeName = "ManeuverDef";

  const ToolCapacityDef* required_capacity = nullptr;
  std::optional<VerbProperties> verb;

  template <class B>
  void bind(B& b) {
    Def::bind(b);
    b.field("requiredCapacity", required_capacity);
    b.field("verb", verb);
    b.ignore({"combatLogRulesHit", "combatLogRulesDeflect", "combatLogRulesMiss", "combatLogRulesDodge",
              "logEntryDef"});
  }
};

}  // namespace rwsim
