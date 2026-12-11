// The C# default values of bare job, duty, think tree, mental state and
// maneuver structs, as the game's field initializers leave them before XML is
// applied (tools/reference/cs_fields).

#include "rwsim/data/job_defs.hpp"
#include "rwsim/test/test.hpp"

using namespace rwsim;

TEST_CASE("JobDef defaults match the C# field initializers") {
  JobDef def;
  CHECK_EQ(def.def_name, "UnnamedDef");
  CHECK_EQ(def.driver_class, "");
  CHECK_EQ(def.report_string, "Doing something.");
  CHECK(def.player_interruptible);
  CHECK(!def.force_complete_before_next_job);
  CHECK(def.check_override_on_damage == CheckJobOverrideOnDamageMode::Always);
  CHECK(!def.always_show_weapon);
  CHECK(!def.never_show_weapon);
  CHECK(def.suspendable);
  CHECK(def.casual_interruptible);
  CHECK(!def.allow_opportunistic_prefix);
  CHECK(!def.collide_with_pawns);
  CHECK(!def.is_idle);
  CHECK(!def.never_flee_from_enemies);
  CHECK(def.sleep_can_interrupt);
  CHECK(!def.make_target_prisoner);
  CHECK_EQ(def.wait_after_arriving, 0);
  CHECK(!def.carry_thing_after_job);
  CHECK(def.drop_thing_before_job);
  CHECK(def.is_crawling_if_downed);
  CHECK(!def.always_show_report);
  CHECK(!def.ability_casting);
  CHECK(!def.try_start_flying);
  CHECK(!def.if_flying_keep_flying);
  CHECK_EQ(def.override_fly_chance, -1.0f);
  CHECK(def.display_as_area_in_float_menu);
  CHECK(!def.ignore_fence_blocked);
  CHECK_EQ(def.joy_duration, 4000);
  CHECK_EQ(def.joy_max_participants, 1);
  CHECK_EQ(def.joy_gain_rate, 1.0f);
  CHECK(def.joy_skill == nullptr);
  CHECK_EQ(def.joy_xp_per_tick, 0.0f);
  CHECK(!def.face_dir.has_value());
  CHECK_EQ(def.learning_duration, 20000);
  CHECK(!def.boarding_gravship);
}

TEST_CASE("DutyDef, ThinkTreeDef and ThinkNodeSpec defaults") {
  DutyDef duty;
  CHECK(!duty.think_node.has_value());
  CHECK(!duty.constant_think_node.has_value());
  CHECK(!duty.always_show_weapon);
  CHECK(duty.hook == ThinkTreeDutyHook::HighPriority);
  CHECK(duty.social_mode_max == RandomSocialMode::SuperActive);
  CHECK(!duty.threat_disabled);
  CHECK(!duty.ritual_spectate_target);
  CHECK(!duty.force_face_up_posture);
  CHECK(!duty.draw_body_override.has_value());

  ThinkTreeDef tree;
  CHECK(!tree.think_root.has_value());
  CHECK_EQ(tree.insert_tag, "");
  CHECK_EQ(tree.insert_priority, 0.0f);

  ThinkNodeSpec node;
  CHECK_EQ(node.class_name, "");
  CHECK(node.sub_nodes.empty());
  CHECK_EQ(node.priority, -1.0f);
  CHECK_EQ(node.tag, "");
  CHECK(!node.leave_joinable_lord_if_issues_job);
  CHECK(node.params.is_null());

  ClamorDef clamor;
  CHECK_EQ(clamor.def_name, "UnnamedDef");
}

TEST_CASE("MentalStateDef defaults match the C# field initializers") {
  MentalStateDef def;
  CHECK_EQ(def.state_class, "MentalState");
  CHECK_EQ(def.worker_class, "MentalStateWorker");
  CHECK(def.category == MentalStateCategory::Undefined);
  CHECK(def.prisoners_can_do);
  CHECK(def.slaves_can_do);
  CHECK(!def.in_caravan_can_do);
  CHECK(!def.colonists_only);
  CHECK(!def.slaves_only);
  CHECK(def.required_capacities.empty());
  CHECK(!def.downed_can_do);
  CHECK(!def.unspawned_not_in_caravan_can_do);
  CHECK(!def.block_normal_thoughts);
  CHECK(def.stops_jobs);
  CHECK(!def.block_random_interaction);
  CHECK(!def.allow_beatfire);
  CHECK(def.drug_category == DrugCategory::Any);
  CHECK(!def.ignore_drug_policy);
  CHECK_EQ(def.ticks_between_rambling_range.min, 0);
  CHECK_EQ(def.ticks_between_rambling_range.max, 0);
  CHECK_EQ(def.recovery_mtb_days, 1.0f);
  CHECK_EQ(def.min_ticks_before_recovery, 500);
  CHECK_EQ(def.max_ticks_before_recovery, 99999999);
  CHECK(!def.recover_from_sleep);
  CHECK(def.recover_from_downed);
  CHECK(def.recover_from_captured);
  CHECK(def.recover_from_collapsing_exhausted);
  CHECK(def.allow_guilty);
  CHECK(!def.escaping_prisoners_ignore);
  CHECK(!def.blocks_defend_and_expand_hive);

  CHECK(!def.is_aggro());
  def.category = MentalStateCategory::Aggro;
  CHECK(def.is_aggro());
}

TEST_CASE("ManeuverDef defaults match the C# field initializers") {
  ManeuverDef def;
  CHECK(def.required_capacity == nullptr);
  CHECK(!def.verb.has_value());
}
