#pragma once

// Verse.DamageInfo: what one application of damage carries. Combat builds it,
// health applies it (Thing.TakeDamage and the DamageWorkers). The member
// defaults are the ones DamageInfo's main constructor sets; the creator draws
// the angle where the game would (Rand.RangeInclusive(0, 359) for a negative
// angle argument).

#include <cstdint>

#include "rwsim/core/ranges.hpp"
#include "rwsim/data/body_defs.hpp"
#include "rwsim/data/common_enums.hpp"
#include "rwsim/data/def_fwd.hpp"

namespace rwsim {

struct Thing;
// RimWorld.Tool, defined with ThingDef in the data area.
struct Tool;

// DamageInfo.SourceCategory.
enum class DamageSourceCategory : std::uint8_t { ThingOrUnknown, Collapse };

struct DamageInfo {
  const DamageDef* def = nullptr;
  float amount = 0.0f;
  float armor_penetration = 0.0f;
  float angle = 0.0f;
  Thing* instigator = nullptr;
  DamageSourceCategory category = DamageSourceCategory::ThingOrUnknown;
  Thing* intended_target = nullptr;
  bool ignore_armor = false;
  bool ignore_instant_kill_protection = false;
  // hitPartInt as an index into the victim's BodyDef::all_parts; -1 is null.
  int hit_part = -1;
  BodyPartHeight height = BodyPartHeight::Undefined;
  BodyPartDepth depth = BodyPartDepth::Undefined;
  const ThingDef* weapon = nullptr;
  const BodyPartGroupDef* weapon_body_part_group = nullptr;
  const HediffDef* weapon_hediff = nullptr;
  const Tool* tool = nullptr;
  QualityCategory weapon_quality = QualityCategory::Normal;
  bool instant_permanent_injury = false;
  bool allow_damage_propagation = true;
  bool prevent_cascade = false;
  bool instigator_guilty = true;
  bool spawn_filth = true;
  bool check_for_job_override = true;
  bool apply_all_damage = false;
  IntRange damage_propagation_parts_range{2, 4};
};

}  // namespace rwsim
