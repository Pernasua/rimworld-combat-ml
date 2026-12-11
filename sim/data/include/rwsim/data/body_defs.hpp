#pragma once

// Body definitions: Verse.BodyDef, its BodyPartRecord tree, and the part, group
// and tag defs the records name.

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "rwsim/data/def.hpp"
#include "rwsim/data/enum_util.hpp"

namespace rwsim {

RWSIM_ENUM(BodyPartHeight, Undefined, Bottom, Middle, Top)
RWSIM_ENUM(BodyPartDepth, Undefined, Inside, Outside)

struct BodyPartTagDef : Def {
  static constexpr std::string_view kTypeName = "BodyPartTagDef";

  bool vital = false;

  template <class B>
  void bind(B& b) {
    Def::bind(b);
    b.field("vital", vital);
  }
};

struct BodyPartGroupDef : Def {
  static constexpr std::string_view kTypeName = "BodyPartGroupDef";

  int list_order = 0;

  template <class B>
  void bind(B& b) {
    Def::bind(b);
    b.field("listOrder", list_order);
    b.ignore({"labelShort"});
  }
};

struct BodyPartDef : Def {
  static constexpr std::string_view kTypeName = "BodyPartDef";

  std::vector<const BodyPartTagDef*> tags;
  int hit_points = 10;
  float permanent_injury_chance_factor = 1.0f;
  float bleed_rate = 1.0f;
  float frostbite_vulnerability = 0.0f;
  bool skin_covered = false;
  bool solid = false;
  bool alive = true;
  bool delicate = false;
  bool conceptual = false;
  bool socketed = false;
  const ThingDef* spawn_thing_on_removed = nullptr;
  bool pawn_generator_can_amputate = false;
  // PawnGenerator.ApplyMiscDamage injures only a part that may take a scar.
  bool can_scarify = false;
  // Dictionary<DamageDef, float> in XML order.
  std::vector<std::pair<const DamageDef*, float>> hit_chance_factors;
  bool destroyable_by_damage = true;
  bool can_be_vacuum_burnt = true;
  float execution_part_priority = 0.0f;

  template <class B>
  void bind(B& b) {
    Def::bind(b);
    b.field("tags", tags);
    b.field("hitPoints", hit_points);
    b.field("permanentInjuryChanceFactor", permanent_injury_chance_factor);
    b.field("bleedRate", bleed_rate);
    b.field("frostbiteVulnerability", frostbite_vulnerability);
    b.field("skinCovered", skin_covered);
    b.field("solid", solid);
    b.field("alive", alive);
    b.field("delicate", delicate);
    b.field("conceptual", conceptual);
    b.field("socketed", socketed);
    b.field("spawnThingOnRemoved", spawn_thing_on_removed);
    b.field("pawnGeneratorCanAmputate", pawn_generator_can_amputate);
    b.field("canScarify", can_scarify);
    b.field("hitChanceFactors", hit_chance_factors);
    b.field("destroyableByDamage", destroyable_by_damage);
    b.field("canBeVacuumBurnt", can_be_vacuum_burnt);
    b.field("executionPartPriority", execution_part_priority);
    b.ignore({"labelShort", "beautyRelated", "canSuggestAmputation", "forceAlwaysRemovable",
              "removeRecipeLabelOverride"});
  }
};

// Verse.BodyPartRecord. The loaded fields come from XML; the derived fields are
// filled by BodyDef::resolve_references (BodyDef.CacheDataRecursive).
struct BodyPartRecord {
  const BodyPartDef* def = nullptr;
  std::string custom_label;
  std::vector<BodyPartRecord> parts;
  BodyPartHeight height = BodyPartHeight::Undefined;
  BodyPartDepth depth = BodyPartDepth::Undefined;
  float coverage = 1.0f;
  std::vector<const BodyPartGroupDef*> groups;

  const BodyDef* body = nullptr;
  const BodyPartRecord* parent = nullptr;
  float coverage_abs_with_children = 0.0f;
  float coverage_abs = 0.0f;
  // Position in BodyDef::all_parts (BodyPartRecord.Index).
  int index = -1;

  bool is_core_part() const { return parent == nullptr; }
  bool is_in_group(const BodyPartGroupDef* group) const;

  template <class B>
  void bind(B& b) {
    b.field("def", def);
    b.field("customLabel", custom_label);
    b.field("parts", parts);
    b.field("height", height);
    b.field("depth", depth);
    b.field("coverage", coverage);
    b.field("groups", groups);
    b.ignore({"woundAnchorTag", "flipGraphic", "visibleHediffRots"});
  }
};

struct BodyDef : Def {
  static constexpr std::string_view kTypeName = "BodyDef";

  std::optional<BodyPartRecord> core_part;

  // Every record in depth-first pre-order (BodyDef.AllParts).
  std::vector<const BodyPartRecord*> all_parts;
  std::vector<const BodyPartRecord*> parts_vulnerable_to_frostbite;

  // BodyDef.GetPartsWithTag and GetPartsWithDef, in AllParts order.
  std::vector<const BodyPartRecord*> parts_with_tag(const BodyPartTagDef* tag) const;
  std::vector<const BodyPartRecord*> parts_with_def(const BodyPartDef* part_def) const;
  bool has_part_with_tag(const BodyPartTagDef* tag) const;
  // The records in the group (BodyPartRecord.IsInGroup), in AllParts order,
  // listed once by resolve_references.
  const std::vector<const BodyPartRecord*>& parts_in_group(const BodyPartGroupDef& group) const;

  template <class B>
  void bind(B& b) {
    Def::bind(b);
    b.field("corePart", core_part);
  }

  // BodyDef.ResolveReferences.
  void resolve_references(const DataPack& pack);

 private:
  void cache_data_recursive(BodyPartRecord& node);

  // parts_in_group by BodyPartGroupDef index.
  std::vector<std::vector<const BodyPartRecord*>> parts_by_group_;
};

}  // namespace rwsim
