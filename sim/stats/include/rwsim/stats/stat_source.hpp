#pragma once

// RimWorld.StatWorker and its subclasses as the World's StatSource. Each
// StatDef's worker class and parts are resolved once per pack. A mutable
// stat's value is computed on every query; an immutable one's is kept per
// thing, as StatWorker.immutableStatCache keeps it (docs/ARCHITECTURE.md
// "Stats"). Health reads stats through World::stats, so install the source
// there (world.stats = &source) before evaluating a pawn.

#include <cstddef>
#include <cstdint>
#include <optional>
#include <unordered_map>
#include <vector>

#include "rwsim/data/common_enums.hpp"
#include "rwsim/data/def_fwd.hpp"
#include "rwsim/stats/stat_def_of.hpp"
#include "rwsim/stats/stat_request.hpp"
#include "rwsim/stats/verb_stats.hpp"
#include "rwsim/world/stat_source.hpp"

namespace rwsim {
class DataPack;
class World;
struct StatPart;
struct Thing;
}  // namespace rwsim

namespace rwsim::stats {

struct MeleeVerbSource;
struct StatPlan;

float gear_and_inventory_mass(const StatSource& source, const StatDef& mass, const Pawn& pawn);

class StatWorkerSource final : public StatSource {
 public:
  explicit StatWorkerSource(const World& world);
  ~StatWorkerSource() override;
  StatWorkerSource(const StatWorkerSource&) = delete;
  StatWorkerSource& operator=(const StatWorkerSource&) = delete;

  const World& world() const { return world_; }
  const DataPack& pack() const { return pack_; }
  const StatDefOf& of() const { return defs_; }
  const VerbStats& verbs() const { return verbs_; }

  // StatExtension.GetStatValue through StatWorker.GetValue(Thing, bool, int):
  // a mutable stat ignores apply_post_process there, as the game does; an
  // immutable stat's value is kept per thing and flag (immutableStatCache).
  // An immutable stat reads nothing of the thing but its def, stuff and
  // quality (StatDef.IsImmutable: no worker override, skill, capacity or
  // stat factor, part or post-process factor, and no trait, hediff, gene,
  // life stage or equipment modifier names it), so a kept value is used while
  // those three are the ones it was computed with.
  float stat_value(const Thing& thing, const StatDef& stat, bool apply_post_process) const override;
  // StatExtension.GetStatValueAbstract through StatWorker.GetValueAbstract.
  float stat_value_abstract(const ThingDef& def, const StatDef& stat, const ThingDef* stuff) const override;
  // StatWorker.GetValue(StatRequest.For(abilityDef, forPawn)): the ability's
  // statBases entry (else the stat's default), times the ability's statBases
  // value of each of the stat's statFactors (1 when absent); the pawn's
  // ideoligion precepts add nothing (Pawn.Ideo is null), and a request with
  // no thing takes no pawn, stuff or comp terms. Then FinalizeValue; a stat
  // with parts throws (no Ability_* stat has any).
  float stat_value_ability(const AbilityDef& def, const StatDef& stat, const Pawn* for_pawn) const override;

  // StatWorker.GetValue(StatRequest, bool): GetValueUnfinalized, then
  // FinalizeValue. StatExtension.GetStatValueForPawn(thing, pawn, stat) is
  // value(StatRequest::for_thing(thing), stat, apply_post_process): the
  // request's pawn feeds only ideo precepts, which the sim does not model.
  float value(const StatRequest& req, const StatDef& stat, bool apply_post_process = true) const;
  // The stat worker's GetValueUnfinalized.
  float value_unfinalized(const StatRequest& req, const StatDef& stat, bool apply_post_process = true) const;
  // StatWorker.StatOffsetFromGear: the gear's equippedStatOffsets entry for
  // the stat, passed through the stat's parts for the gear.
  float stat_offset_from_gear(const Thing& gear, const StatDef& stat) const;
  // StatWorker.IsDisabledFor (with the StatWorker_MeleeDPS and
  // StatWorker_MeleeArmorPenetration overrides); a null thing is never disabled.
  bool is_disabled_for(const Thing* thing, const StatDef& stat) const override;
  // StatDef.IsImmutable.
  bool immutable(const StatDef& stat) const;

  // The pawn's melee verbs (Pawn_MeleeVerbs) that StatWorker_MeleeDPS and
  // StatWorker_MeleeArmorPenetration read on a pawn; combat installs it, and
  // those stats throw on a pawn while none is installed.
  void set_melee_verb_source(const MeleeVerbSource* source) { melee_verbs_ = source; }
  const MeleeVerbSource* melee_verb_source() const { return melee_verbs_; }

  // Combat Extended's StatPart_StatSelect.GetEquipmentStat: the part's cache
  // (cachedStats) keyed by the equipment's def and quality
  // (EquipmentStatKey), so the first equipment of a def and quality the part
  // reads answers for every later one.
  float equipment_stat_cached(const StatPart& part, const Thing& equipment, const StatDef& stat) const;

 private:
  [[noreturn]] [[gnu::noinline]] static void throw_unknown_stat(const StatDef& stat);
  const StatPlan& plan(const StatDef& stat) const;
  float value_with_plan(const StatRequest& req, const StatDef& stat, const StatPlan& stat_plan,
                        bool apply_post_process) const;
  float value_unfinalized_with_plan(const StatRequest& req, const StatDef& stat, const StatPlan& stat_plan,
                                    bool apply_post_process) const;

  // A kept immutable value and the inputs it was computed from.
  struct ImmutableValue {
    const ThingDef* def = nullptr;
    const ThingDef* stuff = nullptr;
    std::optional<QualityCategory> quality;
    float value = 0.0f;
  };

  const World& world_;
  const DataPack& pack_;
  const StatDefOf& defs_;
  VerbStats verbs_;
  std::vector<StatPlan> plans_;
  const MeleeVerbSource* melee_verbs_ = nullptr;
  // By thing id, stat index and apply_post_process; only looked up, never
  // iterated.
  mutable std::unordered_map<std::uint64_t, ImmutableValue> immutable_values_;
  // StatPart_StatSelect.cachedStats of each part: by part, equipment def and
  // quality; only looked up, never iterated.
  struct EquipmentStatKey {
    const StatPart* part = nullptr;
    const ThingDef* def = nullptr;
    QualityCategory quality = QualityCategory::Normal;
    friend bool operator==(const EquipmentStatKey&, const EquipmentStatKey&) = default;
  };
  struct EquipmentStatKeyHash {
    std::size_t operator()(const EquipmentStatKey& key) const noexcept;
  };
  mutable std::unordered_map<EquipmentStatKey, float, EquipmentStatKeyHash> equipment_stats_;
};

}  // namespace rwsim::stats
