#pragma once

// The melee and cooldown math of Verse.VerbProperties and Verse.Tool that the
// melee stat workers read and combat's verbs reuse. Each function has the
// game's two variants: one for a verb on a real thing (equipment GetStatValue)
// and one for an abstract weapon def and stuff (GetStatValueAbstract).
// AdjustedAccuracy, AdjustedFullCycleTime and GetForceMissFactorFor are not
// here: no stat reads them.

#include <optional>
#include <utility>
#include <vector>

#include "rwsim/data/def_fwd.hpp"

namespace rwsim {
struct BodyPartRecord;
struct Pawn;
struct StatSource;
struct Thing;
struct Tool;
struct VerbProperties;
}  // namespace rwsim

namespace rwsim::stats {

struct StatDefOf;

// Verb.HediffCompSource: the HediffComp_VerbGiver that gives the verb, as the
// pawn with the hediff (HediffComp.Pawn) and the hediff's part (parent.Part,
// null for a whole-body hediff).
struct HediffVerbSource {
  const Pawn* pawn = nullptr;
  const BodyPartRecord* part = nullptr;
};

// VerbUtility.VerbPropertiesWithSource: a verb the def gives, with the tool it
// comes from (null for the def's own VerbProperties).
struct VerbPropertiesWithSource {
  const VerbProperties* verb_props = nullptr;
  const Tool* tool = nullptr;
};

// VerbUtility.GetAllVerbProperties: the def's verbs, then each tool's
// maneuver verbs (Tool.Maneuvers: every ManeuverDef in load order whose
// requiredCapacity the tool has).
std::vector<VerbPropertiesWithSource> all_verb_properties(const DataPack& pack,
                                                          const std::vector<VerbProperties>& verbs,
                                                          const std::vector<Tool>& tools);
// The entry of all_verb_properties at the index, found without building the
// list; nullopt for an index outside it.
std::optional<VerbPropertiesWithSource> verb_properties_at(const DataPack& pack,
                                                           const std::vector<VerbProperties>& verbs,
                                                           const std::vector<Tool>& tools, int index);
// The first entry of all_verb_properties whose properties are isPrimary, with
// its index (VerbTracker.PrimaryVerb), found without building the list.
std::optional<std::pair<int, VerbPropertiesWithSource>> first_primary_verb_properties(
    const DataPack& pack, const std::vector<VerbProperties>& verbs, const std::vector<Tool>& tools);

// The verb math over a stat source (GetStatValue on the equipment and the
// attacker) and the pack's stat defs.
class VerbStats {
 public:
  VerbStats(const StatSource& stats, const StatDefOf& defs) : stats_(stats), defs_(defs) {}

  // Tool.AdjustedBaseMeleeDamageAmount(Thing, DamageDef) and (ThingDef,
  // ThingDef stuff, DamageDef). The abstract variant applies the weapon's
  // multipliers only when the stuff is given, as the game does.
  float tool_base_melee_damage(const Tool& tool, const Thing* equipment, const DamageDef* damage) const;
  float tool_base_melee_damage(const Tool& tool, const ThingDef* equipment, const ThingDef* stuff,
                               const DamageDef* damage) const;
  // Tool.AdjustedCooldown(Thing) and (ThingDef, ThingDef stuff).
  float tool_cooldown(const Tool& tool, const Thing* equipment) const;
  float tool_cooldown(const Tool& tool, const ThingDef* equipment, const ThingDef* stuff) const;

  // VerbProperties.AdjustedMeleeDamageAmount(Tool, Pawn, Thing, HediffComp_VerbGiver)
  // and the abstract (Tool, Pawn, ThingDef, ThingDef, HediffComp_VerbGiver).
  float melee_damage_amount(const VerbProperties& verb, const Tool* tool, const Pawn* attacker, const Thing* equipment,
                            const HediffVerbSource* hediff_source) const;
  float melee_damage_amount(const VerbProperties& verb, const Tool* tool, const Pawn* attacker,
                            const ThingDef* equipment, const ThingDef* stuff,
                            const HediffVerbSource* hediff_source) const;
  // VerbProperties.AdjustedArmorPenetration, both variants.
  float armor_penetration(const VerbProperties& verb, const Tool* tool, const Pawn* attacker, const Thing* equipment,
                          const HediffVerbSource* hediff_source) const;
  float armor_penetration(const VerbProperties& verb, const Tool* tool, const Pawn* attacker,
                          const ThingDef* equipment, const ThingDef* stuff,
                          const HediffVerbSource* hediff_source) const;
  // VerbProperties.AdjustedMeleeSelectionWeight, both variants. The verb is a
  // melee attack whenever the weight is not 0, so the expected damage
  // (AdjustedExpectedDamageForVerbUsableInMelee) is the melee damage amount.
  float melee_selection_weight(const VerbProperties& verb, const Tool* tool, const Pawn* attacker,
                               const Thing* equipment, const HediffVerbSource* hediff_source,
                               bool comes_from_pawn_native_verbs) const;
  float melee_selection_weight(const VerbProperties& verb, const Tool* tool, const Pawn* attacker,
                               const ThingDef* equipment, const ThingDef* stuff,
                               const HediffVerbSource* hediff_source, bool comes_from_pawn_native_verbs) const;
  // VerbProperties.AdjustedCooldown, both variants, and AdjustedCooldownTicks
  // (GenTicks.SecondsToTicks of the thing variant).
  float cooldown(const VerbProperties& verb, const Tool* tool, const Pawn* attacker, const Thing* equipment) const;
  float cooldown(const VerbProperties& verb, const Tool* tool, const Pawn* attacker, const ThingDef* equipment,
                 const ThingDef* stuff) const;
  int cooldown_ticks(const VerbProperties& verb, const Tool* tool, const Pawn* attacker, const Thing* equipment) const;
  // VerbProperties.GetDamageFactorFor(Tool, Pawn, HediffComp_VerbGiver).
  float damage_factor_for(const VerbProperties& verb, const Tool* tool, const Pawn* attacker,
                          const HediffVerbSource* hediff_source) const;

 private:
  // The weight once the verb is a melee attack the attacker is smart enough
  // to use, from the expected damage.
  static float selection_weight_from_damage(const VerbProperties& verb, const Tool* tool, float expected_damage,
                                            bool comes_from_pawn_native_verbs);

  const StatSource& stats_;
  const StatDefOf& defs_;
};

}  // namespace rwsim::stats
