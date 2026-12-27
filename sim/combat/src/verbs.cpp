#include "ability_internal.hpp"
#include "internal.hpp"
#include "rwsim/combat/apparel_verbs.hpp"
#include "rwsim/combat/combat.hpp"
#include "rwsim/combat/turret.hpp"

#include <algorithm>
#include <stdexcept>
#include <string>
#include <utility>

#include "rwsim/combat/rng_purposes.hpp"
#include "rwsim/core/ticks.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/hediff_defs.hpp"
#include "rwsim/data/job_defs.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/pawn_kind_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/stats/stat_def_of.hpp"
#include "rwsim/stats/stat_source.hpp"
#include "rwsim/stats/verb_stats.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/thing_class.hpp"

namespace rwsim::combat {
namespace {

using detail::VerbDefinition;

// Pawn_MeleeVerbs.BestMeleeVerbUpdateInterval and TerrainBasedVerbChooseChance.
constexpr int kBestMeleeVerbUpdateInterval = 60;
constexpr float kTerrainBasedVerbChooseChance = 0.04f;

struct MeleeCandidate {
  VerbDefinition definition;
  stats::MeleeVerbEntry stat_entry;
  float initial_weight = 0.0f;
  float selection_weight = 0.0f;
};

const StatSource& require_stats(const World& world) {
  if (world.stats == nullptr) throw std::logic_error("combat verb selection requires World.stats");
  return *world.stats;
}

int tool_index(const std::vector<Tool>& tools, const Tool* tool) {
  if (tool == nullptr) return -1;
  for (std::size_t i = 0; i < tools.size(); ++i) {
    if (&tools[i] == tool) return static_cast<int>(i);
  }
  return -1;
}

void append_def_verbs(const World& world, std::vector<VerbDefinition>& out, ThingId owner, VerbSource source,
                      int hediff_load_id, const std::vector<VerbProperties>& verbs, const std::vector<Tool>& tools,
                      Thing* equipment, std::optional<stats::HediffVerbSource> hediff_source,
                      bool from_pawn_native_verbs) {
  const auto properties = stats::all_verb_properties(world.pack(), verbs, tools);
  for (std::size_t i = 0; i < properties.size(); ++i) {
    const stats::VerbPropertiesWithSource& entry = properties[i];
    out.push_back({VerbRef{owner, source, static_cast<int>(i), hediff_load_id}, entry.verb_props, entry.tool,
                   equipment, hediff_source, from_pawn_native_verbs, tool_index(tools, entry.tool)});
  }
}

std::optional<stats::HediffVerbSource> hediff_source_for(const Pawn& pawn, const HediffRecord& hediff) {
  stats::HediffVerbSource source{&pawn, nullptr};
  if (hediff.part_index >= 0) {
    const BodyDef& body = health::body(pawn);
    if (static_cast<std::size_t>(hediff.part_index) >= body.all_parts.size()) {
      throw std::logic_error("hediff part index is outside the pawn body");
    }
    source.part = body.all_parts[static_cast<std::size_t>(hediff.part_index)];
  }
  return source;
}

bool apparel_gives_verbs(const ThingDef& def) {
  return has_comp_class(def, "CompApparelVerbOwner") || has_comp_class(def, "CompApparelVerbOwner_Charged") ||
         has_comp_class(def, "CompApparelReloadable");
}

std::vector<VerbDefinition> pawn_definitions(const World& world, const Pawn& pawn) {
  if (pawn.def == nullptr) throw std::logic_error(describe(pawn) + " has no ThingDef for combat verbs");

  std::vector<VerbDefinition> result;
  append_def_verbs(world, result, pawn.id, VerbSource::Native, -1, pawn.def->verbs, pawn_tools(pawn), nullptr,
                   std::nullopt, true);

  for (Thing* equipment : pawn.equipment) {
    if (equipment == nullptr) throw std::logic_error(describe(pawn) + " has null equipment");
    if (equipment->def == nullptr) throw std::logic_error(describe(*equipment) + " has no ThingDef for combat verbs");
    append_def_verbs(world, result, equipment->id, VerbSource::Equipment, -1, equipment->def->verbs,
                     equipment->def->tools, equipment, std::nullopt, false);
  }

  for (Thing* apparel : pawn.apparel) {
    if (apparel == nullptr) throw std::logic_error(describe(pawn) + " has null apparel");
    if (apparel->def == nullptr) throw std::logic_error(describe(*apparel) + " has no ThingDef for combat verbs");
    if (!apparel_gives_verbs(*apparel->def)) continue;
    append_def_verbs(world, result, apparel->id, VerbSource::Apparel, -1, apparel->def->verbs, apparel->def->tools,
                     apparel, std::nullopt, false);
  }

  for (const HediffRecord& hediff : pawn.health.hediffs) {
    if (hediff.def == nullptr) throw std::logic_error(describe(pawn) + " has a hediff without a HediffDef");
    for (const Poly<HediffCompProperties>& comp : hediff.def->comps) {
      if (comp == nullptr) continue;
      const HediffCompProperties_VerbGiver* giver = comp->as<HediffCompProperties_VerbGiver>();
      if (giver == nullptr) continue;
      append_def_verbs(world, result, pawn.id, VerbSource::Hediff, hediff.load_id, giver->verbs, giver->tools, nullptr,
                       hediff_source_for(pawn, hediff), false);
    }
  }

  return result;
}

// The verbs of Pawn_MeleeVerbs_TerrainSource. The terrain tools' maneuver
// (KickMaterialInEyes, Verb_MeleeApplyHediff) adds the *InEyes hediffs, whose
// HediffComp_SelfHeal health does not model, so the source is deferred and
// gives no verbs, as on terrain without tools: ChooseMeleeVerb still draws its
// terrain chance and then falls back to the pawn's other verbs.
std::vector<VerbDefinition> terrain_definitions(const World&, const Pawn&) { return {}; }

// VerbDefsHardcodedNative.AllVerbDefs: the BeatFire and Ignite properties
// every Pawn_NativeVerbs shares (NativeVerbPropertiesDatabase). The cast
// sounds are not modelled.
VerbProperties make_native_verb_properties(VerbCategory category) {
  VerbProperties properties;
  properties.category = category;
  properties.range = 1.42f;
  properties.noise_radius = 3.0f;
  properties.target_params.can_target_pawns = false;
  properties.target_params.map_object_targets_must_be_auto_attackable = false;
  if (category == VerbCategory::BeatFire) {
    properties.verb_class = "Verb_BeatFire";
    properties.target_params.can_target_fires = true;
    properties.target_params.can_target_buildings = false;
    properties.warmup_time = 0.0f;
    properties.default_cooldown_time = 1.1f;
  } else {
    properties.verb_class = "Verb_Ignite";
    properties.target_params.only_target_flammables = true;
    properties.target_params.can_target_buildings = true;
    properties.warmup_time = 3.0f;
    properties.default_cooldown_time = 1.3f;
  }
  return properties;
}

const VerbProperties& native_verb_properties(VerbCategory category) {
  static const VerbProperties beat_fire = make_native_verb_properties(VerbCategory::BeatFire);
  static const VerbProperties ignite = make_native_verb_properties(VerbCategory::Ignite);
  return category == VerbCategory::BeatFire ? beat_fire : ignite;
}

// Pawn_NativeVerbs.CheckCreateVerbProperties and its VerbTracker: BeatFire
// for a tool user (or a race given it), then Ignite for a tool user that is no
// mechanoid and whose race does not disable it.
std::vector<VerbDefinition> native_verb_definitions(const Pawn& pawn) {
  const RaceProperties& race = race_props(pawn);
  std::vector<VerbDefinition> result;
  if (!race.tool_user() && !race.give_non_tool_user_beat_fire_verb) return result;
  const auto add = [&](VerbCategory category) {
    VerbDefinition definition;
    definition.ref = VerbRef{pawn.id, VerbSource::NativeVerbs, static_cast<int>(result.size()), -1};
    definition.properties = &native_verb_properties(category);
    result.push_back(definition);
  };
  add(VerbCategory::BeatFire);
  if (!race.is_mechanoid() && !race.disable_ignite_verb && race.tool_user()) add(VerbCategory::Ignite);
  return result;
}

// VerbTracker.GetVerb(category) of the pawn's Pawn_NativeVerbs.
std::optional<VerbRef> native_verb(const Pawn& pawn, VerbCategory category) {
  for (const VerbDefinition& definition : native_verb_definitions(pawn)) {
    if (definition.properties->category == category) return definition.ref;
  }
  return std::nullopt;
}

// The verbs of a turret's gun (CompEquippable.AllVerbs): the gun def's
// VerbProperties, then its tools, with the gun as their EquipmentSource.
std::vector<VerbDefinition> turret_definitions(const World& world, const Building& turret) {
  Thing* gun = turret.turret->gun;
  if (gun == nullptr) throw std::logic_error(describe(turret) + " has no gun");
  std::vector<VerbDefinition> result;
  append_def_verbs(world, result, gun->id, VerbSource::Equipment, -1, gun->def->verbs, gun->def->tools, gun,
                   std::nullopt, false);
  return result;
}

// The turret's verb instances, made once in VerbTracker order with
// Building_TurretGun.UpdateGunVerbs's castCompleteCallback (BurstComplete).
void sync_turret_verb_instances(const World& world, Building& turret) {
  std::vector<VerbInstance>& verbs = turret.turret->verbs;
  if (!verbs.empty()) return;
  for (const VerbDefinition& definition : turret_definitions(world, turret)) {
    VerbInstance instance;
    instance.ref = definition.ref;
    instance.verb_props_index = definition.ref.index;
    instance.tool_index = definition.tool_index;
    instance.is_melee_attack = definition.properties->is_melee_attack();
    instance.cast_complete_callback = true;
    // Verb_LaunchProjectileCE's fields.
    if (definition.properties->is_ce_launch_verb()) instance.ce.emplace();
    verbs.push_back(std::move(instance));
  }
}

// Rebuilds the pawn's instances in the order of the definitions, keeping each
// instance's runtime state. A verb that no longer resolves is kept while it
// bursts or holds the stance; the Pawn_NativeVerbs instances (their own
// VerbTracker) are always kept, after the others.
void sync_verb_instances_impl(Pawn& pawn, const std::vector<VerbDefinition>& definitions) {
  std::vector<VerbInstance> updated;
  updated.reserve(definitions.size() + pawn.combat.verbs.size());
  for (const VerbDefinition& definition : definitions) {
    const auto existing = std::ranges::find_if(pawn.combat.verbs, [&](const VerbInstance& verb) {
      return verb.ref == definition.ref;
    });
    VerbInstance instance;
    if (existing != pawn.combat.verbs.end()) instance = *existing;
    instance.ref = definition.ref;
    instance.verb_props_index = definition.ref.index;
    instance.tool_index = definition.tool_index;
    instance.is_melee_attack = definition.properties->is_melee_attack();
    // Verb_LaunchProjectileCE's fields, made with the verb.
    if (!instance.ce.has_value() && definition.properties->is_ce_launch_verb()) instance.ce.emplace();
    updated.push_back(std::move(instance));
  }

  for (const VerbInstance& old : pawn.combat.verbs) {
    if (old.ref.source == VerbSource::NativeVerbs) continue;
    const bool current_stance_verb = pawn.combat.stance.verb == old.ref && pawn.combat.stance.busy();
    const bool already_kept =
        std::ranges::any_of(updated, [&](const VerbInstance& verb) { return verb.ref == old.ref; });
    const bool mounted = pawn.combat.mounted_turret && old.ref.owner == pawn.combat.mounted_turret->gun->id;
    if (!already_kept && (old.state == VerbState::Bursting || current_stance_verb || mounted)) updated.push_back(old);
  }
  for (const VerbInstance& old : pawn.combat.verbs) {
    if (old.ref.source == VerbSource::NativeVerbs) updated.push_back(old);
  }
  pawn.combat.verbs = std::move(updated);
}

// The pawn's instance of a Pawn_NativeVerbs verb, made on first use as
// VerbTracker.AllVerbs makes it.
void sync_native_verb_instance(Pawn& pawn, const VerbDefinition& definition) {
  if (detail::find_verb_instance(pawn, definition.ref) != nullptr) return;
  VerbInstance instance;
  instance.ref = definition.ref;
  instance.verb_props_index = definition.ref.index;
  pawn.combat.verbs.push_back(std::move(instance));
}

// Pawn_MeleeVerbs.GetUpdatedAvailableVerbsList: the usable melee verbs (the
// terrain's alone when terrain_tools), each with VerbUtility.InitialVerbWeight
// and FinalSelectionWeight against the list's highest initial weight.
std::vector<MeleeCandidate> melee_candidates(const World& world, const Pawn& pawn, bool terrain_tools) {
  const StatSource& source = require_stats(world);
  const stats::StatDefOf& defs = stats::StatDefOf::of(world.pack());
  const stats::VerbStats verb_stats(source, defs);
  const std::vector<VerbDefinition> definitions = detail::definitions_for_pawn(world, pawn, terrain_tools);

  std::vector<MeleeCandidate> result;
  for (const VerbDefinition& definition : definitions) {
    if (!definition.properties->is_melee_attack() || !detail::is_still_usable_by(world, pawn, definition)) continue;
    const float damage = verb_stats.melee_damage_amount(
        *definition.properties, definition.tool, &pawn, definition.equipment,
        definition.hediff_source ? &*definition.hediff_source : nullptr);
    const float armor_penetration = verb_stats.armor_penetration(
        *definition.properties, definition.tool, &pawn, definition.equipment,
        definition.hediff_source ? &*definition.hediff_source : nullptr);
    const float cooldown = verb_stats.cooldown(*definition.properties, definition.tool, &pawn, definition.equipment);
    const float cycle_time = definition.properties->warmup_time + cooldown +
                             static_cast<float>(definition.properties->burst_shot_count - 1) *
                                 ticks::ticks_to_seconds(definition.properties->ticks_between_burst_shots);
    float selection_factor = definition.tool != nullptr ? definition.tool->chance_factor : 1.0f;
    if (definition.properties->melee_damage_def != nullptr) {
      selection_factor += 0.1f * static_cast<float>(definition.properties->melee_damage_def->additional_hediffs.size());
    }
    // VerbUtility.DPS reads the melee verb's accuracyTouch directly.
    const float weight = damage * (1.0f + armor_penetration) * definition.properties->accuracy_touch / cycle_time *
                         selection_factor;

    stats::MeleeVerbEntry stat_entry;
    stat_entry.verb_props = definition.properties;
    stat_entry.tool = definition.tool;
    stat_entry.equipment = definition.equipment;
    stat_entry.hediff_source = definition.hediff_source;
    result.push_back({definition, std::move(stat_entry), weight, 0.0f});
  }

  float highest = 0.0f;
  for (const MeleeCandidate& candidate : result) highest = mathf::max(highest, candidate.initial_weight);
  std::size_t best_count = 0;
  std::size_t mid_count = 0;
  for (const MeleeCandidate& candidate : result) {
    if (candidate.initial_weight >= highest * 0.95f) {
      ++best_count;
    } else if (candidate.initial_weight >= highest * 0.25f) {
      ++mid_count;
    }
  }
  for (MeleeCandidate& candidate : result) {
    if (candidate.initial_weight >= highest * 0.95f) {
      candidate.selection_weight = 0.75f / static_cast<float>(best_count);
    } else if (candidate.initial_weight >= highest * 0.25f) {
      candidate.selection_weight = 0.25f / static_cast<float>(mid_count);
    }
    candidate.stat_entry.selection_weight = candidate.selection_weight;
  }
  return result;
}

void set_cur_melee_verb(const World& world, Pawn& pawn, VerbRef verb, Thing* target) {
  pawn.combat.cur_melee_verb = verb;
  pawn.combat.cur_melee_verb_target = target;
  pawn.combat.cur_melee_verb_update_tick = world.tick();
}

// Pawn_MeleeVerbs.ChooseMeleeVerb.
void choose_melee_verb(World& world, Pawn& pawn, Thing* target) {
  Rand rand = detail::open_stream(world, pawn, rng::kMeleeVerbSelection);
  const bool terrain_tools = rand.chance(kTerrainBasedVerbChooseChance);
  // VerbEntry.GetSelectionWeight.
  auto weight = [target](const MeleeCandidate& candidate) {
    if (!detail::is_usable_on(candidate.definition, target)) return 0.0f;
    float value = candidate.selection_weight;
    if (target != nullptr && target->def != nullptr && target->def->is_edifice()) {
      value *= candidate.definition.properties->commonality_vs_edifice_factor;
    }
    return value;
  };
  std::vector<MeleeCandidate> candidates = melee_candidates(world, pawn, terrain_tools);
  MeleeCandidate* chosen = rand.try_random_element_by_weight(candidates, weight);
  if (chosen == nullptr && terrain_tools) {
    candidates = melee_candidates(world, pawn, false);
    chosen = rand.try_random_element_by_weight(candidates, weight);
  }
  if (chosen != nullptr) {
    set_cur_melee_verb(world, pawn, chosen->definition.ref, target);
    return;
  }
  set_cur_melee_verb(world, pawn, {}, nullptr);
}

// The definition at ref.index among those append_def_verbs gives the owner,
// found without building the caster's whole list.
std::optional<VerbDefinition> def_verb_at(const World& world, VerbRef ref, const std::vector<VerbProperties>& verbs,
                                          const std::vector<Tool>& tools, Thing* equipment,
                                          std::optional<stats::HediffVerbSource> hediff_source,
                                          bool from_pawn_native_verbs) {
  const std::optional<stats::VerbPropertiesWithSource> entry =
      stats::verb_properties_at(world.pack(), verbs, tools, ref.index);
  if (!entry) return std::nullopt;
  return VerbDefinition{ref,           entry->verb_props,      entry->tool, equipment,
                        hediff_source, from_pawn_native_verbs, tool_index(tools, entry->tool)};
}

// The verb of pawn_definitions whose ref is the given one: the source names
// the list to look in and the owner and hediff the entry of it.
std::optional<VerbDefinition> resolve_pawn_verb(const World& world, const Pawn& pawn, VerbRef ref) {
  // terrain_definitions gives none.
  if (ref.source == VerbSource::Terrain) return std::nullopt;
  if (ref.source == VerbSource::NativeVerbs) {
    for (const VerbDefinition& definition : native_verb_definitions(pawn)) {
      if (definition.ref == ref) return definition;
    }
    return std::nullopt;
  }
  if (pawn.def == nullptr) throw std::logic_error(describe(pawn) + " has no ThingDef for combat verbs");
  switch (ref.source) {
    case VerbSource::Native:
      if (ref.owner != pawn.id || ref.hediff_load_id != -1) return std::nullopt;
      return def_verb_at(world, ref, pawn.def->verbs, pawn_tools(pawn), nullptr, std::nullopt, true);
    case VerbSource::Equipment:
      if (ref.hediff_load_id != -1) return std::nullopt;
      for (Thing* equipment : pawn.equipment) {
        if (equipment == nullptr) throw std::logic_error(describe(pawn) + " has null equipment");
        if (equipment->id != ref.owner) continue;
        if (equipment->def == nullptr) throw std::logic_error(describe(*equipment) + " has no ThingDef for combat verbs");
        return def_verb_at(world, ref, equipment->def->verbs, equipment->def->tools, equipment, std::nullopt, false);
      }
      // A weapon the pawn no longer holds keeps its CompEquippable verbs,
      // whose caster Pawn_EquipmentTracker.Notify_EquipmentRemoved leaves the
      // pawn until another pawn equips it (Thing::verb_caster): one put into
      // the inventory (Combat Extended's CompInventory switches) or dropped
      // (MakeRoomFor, a weapon the inventory had no room for). A job's
      // verbToUse or a stance's verb naming one still casts, wherever the
      // weapon lies. The pawn's verb lists leave it out, and
      // Verb.IsStillUsableBy refuses it (CompEquippable.VerbsStillUsableBy is
      // the equipment list).
      if (const Thing* thing = world.find(ref.owner); thing != nullptr && thing->verb_caster == &pawn) {
        Thing* weapon = const_cast<Thing*>(thing);
        return def_verb_at(world, ref, weapon->def->verbs, weapon->def->tools, weapon, std::nullopt, false);
      }
      return std::nullopt;
    case VerbSource::Apparel: {
      if (ref.hediff_load_id != -1) return std::nullopt;
      for (Thing* apparel : pawn.apparel) {
        if (apparel == nullptr) throw std::logic_error(describe(pawn) + " has null apparel");
        if (apparel->id != ref.owner) continue;
        if (apparel->def == nullptr) throw std::logic_error(describe(*apparel) + " has no ThingDef for combat verbs");
        if (!apparel_gives_verbs(*apparel->def)) return std::nullopt;
        return def_verb_at(world, ref, apparel->def->verbs, apparel->def->tools, apparel, std::nullopt, false);
      }
      // Apparel the pawn no longer wears keeps the verbs whose caster
      // Pawn_ApparelTracker.Notify_ApparelAdded made it (Thing::verb_caster):
      // a job's verbToUse naming one, a pack use a wait suspended after the
      // shot that used the pack up, still casts it. The pawn's verb lists
      // leave it out, and Verb.Available asks the apparel's
      // CompApparelVerbOwner.CanBeUsed (apparel_can_be_used).
      Thing* gone = const_cast<Thing*>(world.find(ref.owner));
      if (gone == nullptr || gone->verb_caster != &pawn || gone->def == nullptr || !apparel_gives_verbs(*gone->def)) {
        return std::nullopt;
      }
      return def_verb_at(world, ref, gone->def->verbs, gone->def->tools, gone, std::nullopt, false);
    }
    case VerbSource::Hediff:
      if (ref.owner != pawn.id) return std::nullopt;
      for (const HediffRecord& hediff : pawn.health.hediffs) {
        if (hediff.def == nullptr) throw std::logic_error(describe(pawn) + " has a hediff without a HediffDef");
        if (hediff.load_id != ref.hediff_load_id) continue;
        for (const Poly<HediffCompProperties>& comp : hediff.def->comps) {
          if (comp == nullptr) continue;
          const HediffCompProperties_VerbGiver* giver = comp->as<HediffCompProperties_VerbGiver>();
          if (giver == nullptr) continue;
          if (std::optional<VerbDefinition> definition = def_verb_at(world, ref, giver->verbs, giver->tools, nullptr,
                                                                     hediff_source_for(pawn, hediff), false)) {
            return definition;
          }
        }
      }
      return std::nullopt;
    case VerbSource::Ability: {
      // An Ability's VerbTracker holds its one verb.
      const AbilityState* ability = detail::ability_of_verb(pawn, ref);
      if (ability == nullptr || ref.index != 0) return std::nullopt;
      return detail::ability_verb_definition(pawn, *ability);
    }
    case VerbSource::Terrain:
    case VerbSource::NativeVerbs:
      break;
  }
  return std::nullopt;
}

}  // namespace

namespace detail {

bool any_melee_verb_usable_on(const World& world, const Pawn& pawn, const Thing& target) {
  for (const MeleeCandidate& candidate : melee_candidates(world, pawn, false)) {
    if (!is_usable_on(candidate.definition, &target)) continue;
    float weight = candidate.selection_weight;
    if (target.def != nullptr && target.def->is_edifice()) {
      weight *= candidate.definition.properties->commonality_vs_edifice_factor;
    }
    if (weight > 0.0f) return true;
  }
  return false;
}

std::vector<VerbDefinition> definitions_for_pawn(const World& world, const Pawn& pawn, bool include_terrain) {
  return include_terrain ? terrain_definitions(world, pawn) : pawn_definitions(world, pawn);
}

std::vector<VerbDefinition> definitions_for(const World& world, const Thing& caster) {
  if (const Pawn* pawn = as_pawn(caster)) return pawn_definitions(world, *pawn);
  if (const Building* building = as_building(caster); building != nullptr && building->turret.has_value()) {
    return turret_definitions(world, *building);
  }
  return {};
}



std::optional<VerbDefinition> equipment_primary_verb(const World& world, Thing& equipment) {
  if (equipment.def == nullptr) throw std::logic_error(describe(equipment) + " has no ThingDef for combat verbs");
  const std::vector<VerbProperties>& verbs = equipment.def->verbs;
  const std::vector<Tool>& tools = equipment.def->tools;
  const auto primary = stats::first_primary_verb_properties(world.pack(), verbs, tools);
  if (!primary) return std::nullopt;
  const auto& [index, entry] = *primary;
  return VerbDefinition{VerbRef{equipment.id, VerbSource::Equipment, index, -1},
                        entry.verb_props,
                        entry.tool,
                        &equipment,
                        std::nullopt,
                        false,
                        tool_index(tools, entry.tool)};
}

std::vector<VerbDefinition> equipment_definitions(const World& world, Thing& equipment) {
  if (equipment.def == nullptr) throw std::logic_error(describe(equipment) + " has no ThingDef for combat verbs");
  std::vector<VerbDefinition> result;
  append_def_verbs(world, result, equipment.id, VerbSource::Equipment, -1, equipment.def->verbs, equipment.def->tools,
                   &equipment, std::nullopt, false);
  return result;
}

std::optional<VerbDefinition> resolve_verb(const World& world, const Thing& caster, VerbRef ref) {
  if (const Pawn* pawn = as_pawn(caster)) return resolve_pawn_verb(world, *pawn, ref);
  // definitions_for: a turret's gun verbs (turret_definitions), none for any
  // other thing.
  const Building* building = as_building(caster);
  if (building == nullptr || !building->turret.has_value()) return std::nullopt;
  Thing* gun = building->turret->gun;
  if (gun == nullptr) throw std::logic_error(describe(caster) + " has no gun");
  if (ref.source != VerbSource::Equipment || ref.owner != gun->id || ref.hediff_load_id != -1) return std::nullopt;
  return def_verb_at(world, ref, gun->def->verbs, gun->def->tools, gun, std::nullopt, false);
}

VerbDefinition require_verb(const World& world, const Thing& caster, VerbRef ref) {
  std::optional<VerbDefinition> definition = resolve_verb(world, caster, ref);
  if (!definition) {
    throw std::logic_error(describe(caster) + " has no verb " + std::to_string(ref.index) + " of thing " +
                           std::to_string(ref.owner));
  }
  return *definition;
}

VerbInstance* find_verb_instance(Thing& caster, VerbRef ref) {
  std::vector<VerbInstance>* verbs = nullptr;
  if (Pawn* pawn = as_pawn(caster); pawn != nullptr && ref.source == VerbSource::Ability) {
    AbilityState* ability = ability_of_verb(*pawn, ref);
    return ability != nullptr ? &ability->verb : nullptr;
  }
  if (Pawn* pawn = as_pawn(caster)) {
    verbs = &pawn->combat.verbs;
  } else if (Building* building = as_building(caster); building != nullptr && building->turret.has_value()) {
    verbs = &building->turret->verbs;
  }
  if (verbs == nullptr) return nullptr;
  const auto instance = std::ranges::find_if(*verbs, [&](const VerbInstance& verb) { return verb.ref == ref; });
  return instance == verbs->end() ? nullptr : &*instance;
}

const VerbInstance* find_verb_instance(const Thing& caster, VerbRef ref) {
  const std::vector<VerbInstance>* verbs = nullptr;
  if (const Pawn* pawn = as_pawn(caster); pawn != nullptr && ref.source == VerbSource::Ability) {
    const AbilityState* ability = ability_of_verb(*pawn, ref);
    return ability != nullptr ? &ability->verb : nullptr;
  }
  if (const Pawn* pawn = as_pawn(caster)) {
    verbs = &pawn->combat.verbs;
  } else if (const Building* building = as_building(caster); building != nullptr && building->turret.has_value()) {
    verbs = &building->turret->verbs;
  }
  if (verbs == nullptr) return nullptr;
  const auto instance = std::ranges::find_if(*verbs, [&](const VerbInstance& verb) { return verb.ref == ref; });
  return instance == verbs->end() ? nullptr : &*instance;
}

VerbInstance& verb_instance(const World& world, Thing& caster, VerbRef ref) {
  if (VerbInstance* instance = find_verb_instance(caster, ref)) return *instance;
  if (ref.source == VerbSource::Ability) {
    // An ability's verb exists from the moment the ability does.
  } else if (Pawn* pawn = as_pawn(caster); pawn != nullptr && ref.source == VerbSource::NativeVerbs) {
    for (const VerbDefinition& definition : native_verb_definitions(*pawn)) {
      if (definition.ref == ref) sync_native_verb_instance(*pawn, definition);
    }
  } else if (Pawn* pawn = as_pawn(caster)) {
    std::vector<VerbDefinition> definitions = pawn_definitions(world, *pawn);
    if (ref.source == VerbSource::Terrain) {
      std::vector<VerbDefinition> terrain = terrain_definitions(world, *pawn);
      definitions.insert(definitions.end(), terrain.begin(), terrain.end());
    }
    // The verb of a weapon or apparel the pawn no longer holds, which a job or
    // a stance still casts (resolve_pawn_verb).
    if ((ref.source == VerbSource::Equipment || ref.source == VerbSource::Apparel) &&
        std::ranges::none_of(definitions, [&](const VerbDefinition& definition) { return definition.ref == ref; })) {
      if (std::optional<VerbDefinition> carried = resolve_pawn_verb(world, *pawn, ref)) definitions.push_back(*carried);
    }
    sync_verb_instances_impl(*pawn, definitions);
  } else if (Building* building = as_building(caster); building != nullptr && building->turret.has_value()) {
    sync_turret_verb_instances(world, *building);
  }
  if (VerbInstance* instance = find_verb_instance(caster, ref)) return *instance;
  throw std::logic_error(describe(caster) + " has no verb " + std::to_string(ref.index) + " of thing " +
                         std::to_string(ref.owner));
}

void sync_verb_instances(Pawn& pawn, const std::vector<VerbDefinition>& definitions) {
  sync_verb_instances_impl(pawn, definitions);
}

}  // namespace detail

std::vector<VerbRef> available_verbs(World& world, Pawn& pawn) {
  const std::vector<VerbDefinition> definitions = detail::definitions_for_pawn(world, pawn);
  detail::sync_verb_instances(pawn, definitions);
  std::vector<VerbRef> result;
  result.reserve(definitions.size());
  for (const VerbDefinition& definition : definitions) result.push_back(definition.ref);
  return result;
}

std::optional<VerbRef> try_get_attack_verb(World& world, Pawn& pawn, Thing* target, bool allow_manual_cast_weapons,
                                             bool allow_turrets) {
  if (Thing* weapon = primary(pawn)) {
    const std::optional<VerbDefinition> verb = detail::equipment_primary_verb(world, *weapon);
    if (!verb) throw std::logic_error(describe(*weapon) + " has no primary verb");
    // CurJob.def != JobDefOf.Wait_Combat compares the def, a cleared job's
    // null.
    const Job* job = pawn.ai.cur_job ? &*pawn.ai.cur_job : nullptr;
    const bool manual_cast_allowed = !verb->properties->only_manual_cast ||
                                     (job != nullptr && (job->def == nullptr || job->def->def_name != "Wait_Combat")) ||
                                     allow_manual_cast_weapons;
    if (detail::available_acting(world, pawn, *verb) && manual_cast_allowed) {
      static_cast<void>(detail::verb_instance(world, pawn, verb->ref));
      return verb->ref;
    }
  }
  // Pawn_ApparelTracker.FirstApparelVerb when manual cast weapons are allowed
  // (a non-colonist's attack): a pack's or an armor's verb.
  if (allow_manual_cast_weapons) {
    if (const std::optional<VerbRef> apparel_verb = first_apparel_verb(world, pawn)) {
      if (detail::available(world, pawn, detail::require_verb(world, pawn, *apparel_verb))) {
        static_cast<void>(detail::verb_instance(world, pawn, *apparel_verb));
        return apparel_verb;
      }
    }
  }
  // Pawn.TryGetAttackVerb checks CompTurretGun after equipment and apparel, before melee.
  if (allow_turrets) {
    if (const auto gun = mounted_gun(world, pawn); gun && verb_available(world, pawn, *gun)) return gun;
  }
  if (kind_def_of(pawn).can_melee_attack) return try_get_melee_verb(world, pawn, target);
  return std::nullopt;
}

std::optional<VerbRef> current_effective_verb(World& world, Pawn& pawn) {
  return try_get_attack_verb(world, pawn, nullptr, !is_colonist(world, pawn));
}

std::optional<VerbRef> try_get_melee_verb(World& world, Pawn& pawn, Thing* target) {
  const VerbRef current = pawn.combat.cur_melee_verb;
  bool choose = !current.is_valid() || pawn.combat.cur_melee_verb_target != target ||
                world.tick() >= pawn.combat.cur_melee_verb_update_tick + kBestMeleeVerbUpdateInterval;
  if (!choose) {
    const std::optional<VerbDefinition> definition = detail::resolve_verb(world, pawn, current);
    choose = !definition || !detail::is_still_usable_by(world, pawn, *definition) ||
             !detail::is_usable_on(*definition, target);
  }
  if (choose) choose_melee_verb(world, pawn, target);
  if (!pawn.combat.cur_melee_verb.is_valid()) return std::nullopt;
  static_cast<void>(detail::verb_instance(world, pawn, pawn.combat.cur_melee_verb));
  return pawn.combat.cur_melee_verb;
}

void clear_cur_melee_verb(World& world, Pawn& pawn) { set_cur_melee_verb(world, pawn, {}, nullptr); }

std::optional<VerbRef> beat_fire_verb(const Pawn& pawn) { return native_verb(pawn, VerbCategory::BeatFire); }

std::optional<VerbRef> ignite_verb(const Pawn& pawn) { return native_verb(pawn, VerbCategory::Ignite); }

bool verb_is_melee(const Pawn& pawn, VerbRef ref) {
  const auto instance = std::ranges::find_if(pawn.combat.verbs, [&](const VerbInstance& verb) {
    return verb.ref == ref;
  });
  return instance != pawn.combat.verbs.end() && instance->is_melee_attack;
}

std::vector<stats::MeleeVerbEntry> CombatMeleeVerbSource::available_melee_verbs(const Pawn& pawn) const {
  std::vector<MeleeCandidate> candidates = melee_candidates(world_, pawn, false);
  std::vector<stats::MeleeVerbEntry> result;
  result.reserve(candidates.size());
  for (MeleeCandidate& candidate : candidates) result.push_back(std::move(candidate.stat_entry));
  return result;
}

}  // namespace rwsim::combat
