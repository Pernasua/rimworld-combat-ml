// Verse.HediffSet queries, the BodyPartDef and BodyPartRecord rules that read
// the pawn's hediffs, SummaryHealthHandler, and the shared internals of the
// health area.

#include <algorithm>
#include <deque>
#include <stdexcept>
#include <string>
#include <utility>

#include "health_internal.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/damage_defs.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/pawn_kind_defs.hpp"
#include "rwsim/data/stat_defs.hpp"
#include "rwsim/world/faction.hpp"
#include "rwsim/world/stat_source.hpp"

namespace rwsim::health {

namespace detail {

Rand open_rand(World& world, Pawn& pawn, std::uint16_t purpose) {
  HealthState& health = pawn.health;
  if (health.rng_tick != world.tick()) {
    health.rng_tick = world.tick();
    health.rng_sequence = 0;
  }
  return world.rand(purpose, pawn.id, health.rng_sequence++);
}

WorldListener& listener(World& world) {
  static WorldListener none;
  return world.listener != nullptr ? *world.listener : none;
}

const RaceProperties& race(const Pawn& pawn) { return *pawn.def->race; }

const HediffDef& hediff_def(const World& world, std::string_view name) { return world.pack().get<HediffDef>(name); }

const PawnCapacityDef& capacity_def(const World& world, std::string_view name) {
  return world.pack().get<PawnCapacityDef>(name);
}

HealthDefOf::HealthDefOf(const DataPack& pack)
    : psychic_amplifier(pack.get<HediffDef>("PsychicAmplifier")),
      psychic_entropy(pack.get<HediffDef>("PsychicEntropy")),
      deathrest(pack.get<HediffDef>("Deathrest")),
      consciousness(pack.get<PawnCapacityDef>("Consciousness")),
      manipulation(pack.get<PawnCapacityDef>("Manipulation")),
      blood_pumping(pack.get<PawnCapacityDef>("BloodPumping")),
      breathing(pack.get<PawnCapacityDef>("Breathing")),
      blood_filtration(pack.get<PawnCapacityDef>("BloodFiltration")),
      medical_tend_quality(pack.get<StatDef>("MedicalTendQuality")),
      medical_potency(pack.get<StatDef>("MedicalPotency")),
      medical_quality_max(pack.get<StatDef>("MedicalQualityMax")),
      tag_consciousness_source(pack.find<BodyPartTagDef>("ConsciousnessSource")),
      tag_moving_limb_core(pack.find<BodyPartTagDef>("MovingLimbCore")),
      tag_moving_limb_segment(pack.find<BodyPartTagDef>("MovingLimbSegment")),
      tag_moving_limb_digit(pack.find<BodyPartTagDef>("MovingLimbDigit")),
      tag_pelvis(pack.find<BodyPartTagDef>("Pelvis")),
      tag_spine(pack.find<BodyPartTagDef>("Spine")),
      tag_manipulation_limb_core(pack.find<BodyPartTagDef>("ManipulationLimbCore")),
      tag_manipulation_limb_segment(pack.find<BodyPartTagDef>("ManipulationLimbSegment")),
      tag_manipulation_limb_digit(pack.find<BodyPartTagDef>("ManipulationLimbDigit")),
      tag_talking_source(pack.find<BodyPartTagDef>("TalkingSource")),
      tag_talking_pathway(pack.find<BodyPartTagDef>("TalkingPathway")),
      tag_tongue(pack.find<BodyPartTagDef>("Tongue")),
      tag_eating_source(pack.find<BodyPartTagDef>("EatingSource")),
      tag_eating_pathway(pack.find<BodyPartTagDef>("EatingPathway")),
      tag_sight_source(pack.find<BodyPartTagDef>("SightSource")),
      tag_hearing_source(pack.find<BodyPartTagDef>("HearingSource")),
      tag_breathing_source(pack.find<BodyPartTagDef>("BreathingSource")),
      tag_breathing_pathway(pack.find<BodyPartTagDef>("BreathingPathway")),
      tag_breathing_source_cage(pack.find<BodyPartTagDef>("BreathingSourceCage")),
      tag_blood_filtration_kidney(pack.find<BodyPartTagDef>("BloodFiltrationKidney")),
      tag_blood_filtration_liver(pack.find<BodyPartTagDef>("BloodFiltrationLiver")),
      tag_blood_filtration_source(pack.find<BodyPartTagDef>("BloodFiltrationSource")),
      tag_blood_pumping_source(pack.find<BodyPartTagDef>("BloodPumpingSource")),
      tag_metabolism_source(pack.find<BodyPartTagDef>("MetabolismSource")),
      tag_count_(pack.defs<BodyPartTagDef>().size()),
      parts_by_body_tag_(pack.defs<BodyDef>().size() * tag_count_) {
  for (const BodyDef& body_def : pack.defs<BodyDef>()) {
    const std::size_t base = body_def.index * tag_count_;
    for (const BodyPartRecord* part : body_def.all_parts) {
      for (const BodyPartTagDef* tag : part->def->tags) {
        if (tag != nullptr && tag->index < tag_count_) {
          parts_by_body_tag_[base + tag->index].push_back(part);
        }
      }
    }
  }
}

const std::vector<const BodyPartRecord*>& HealthDefOf::parts_with_tag(const BodyDef& body,
                                                                      const BodyPartTagDef* tag) const {
  static const std::vector<const BodyPartRecord*> kEmpty;
  if (tag == nullptr || tag->index >= tag_count_) return kEmpty;
  const std::size_t idx = body.index * tag_count_ + tag->index;
  return idx < parts_by_body_tag_.size() ? parts_by_body_tag_[idx] : kEmpty;
}

const HealthDefOf& HealthDefOf::of(const World& world) { return world.pack().derived<HealthDefOf>(); }

float pawn_stat(const World& world, const Pawn& pawn, const StatDef& stat) {
  if (world.stats == nullptr) throw std::logic_error("health reads stat " + stat.def_name + " without world.stats");
  return world.stats->stat_value(pawn, stat, true);
}

float pawn_stat(const World& world, const Pawn& pawn, std::string_view stat_name) {
  return pawn_stat(world, pawn, world.pack().get<StatDef>(stat_name));
}

bool has_tag(const BodyPartRecord& part, std::string_view tag_name) {
  return std::ranges::any_of(part.def->tags, [&](const BodyPartTagDef* tag) { return tag->def_name == tag_name; });
}

const BodyPartRecord& part_at(const Pawn& pawn, int index) {
  return *body(pawn).all_parts[static_cast<std::size_t>(index)];
}

std::optional<std::size_t> index_of(const Pawn& pawn, int load_id) {
  const std::vector<HediffRecord>& hediffs = pawn.health.hediffs;
  for (std::size_t i = 0; i < hediffs.size(); ++i) {
    if (hediffs[i].load_id == load_id) return i;
  }
  return std::nullopt;
}

LoadIds::LoadIds(const Pawn& pawn) : size_(pawn.health.hediffs.size()) {
  if (size_ > kInline) heap_.resize(size_);
  int* ids = size_ <= kInline ? inline_.data() : heap_.data();
  for (std::size_t i = 0; i < size_; ++i) ids[i] = pawn.health.hediffs[i].load_id;
}

HediffRecord* find_hediff_through_set(Pawn& pawn, int load_id, std::size_t& index) {
  const std::optional<std::size_t> found = index_of(pawn, load_id);
  if (!found) return nullptr;
  index = *found;
  return &pawn.health.hediffs[index];
}

bool is_def(const HediffRecord& hediff, std::string_view def_name) { return hediff.def->def_name == def_name; }

// HediffSet.GetFirstHediffMatchingPart<T>.
const HediffRecord* first_on_part(const Pawn& pawn, const BodyPartRecord& part, HediffClass hediff_class) {
  for (const HediffRecord& hediff : pawn.health.hediffs) {
    if (hediff.part_index == part.index && hediff.hediff_class == hediff_class) return &hediff;
  }
  return nullptr;
}

void throw_comp_outside_model(const HediffCompProperties& props) {
  const std::string name = props.comp_class_name();
  throw std::invalid_argument("hediff comp " + (name.empty() ? props.class_name : name) + " is outside the model");
}

bool has_comp(const HediffRecord& hediff, CompKind kind) {
  if (!has_comps(hediff)) return false;
  return std::ranges::any_of(hediff.def->comps,
                             [&](const Poly<HediffCompProperties>& props) { return comp_kind(*props) == kind; });
}

void dirty_cache(const Pawn& pawn) {
  const HealthState& health = pawn.health;
  health.cached_pain = -1.0f;
  health.cached_bleed_rate = -1.0f;
  health.cached_has_head.reset();
  health.cached_any_hediff_prevents_crawling.reset();
  health.cached_has_regeneration.reset();
  health.cached_damage_factors.clear();
  for (CapacityCacheEntry& entry : health.capacity_cache) entry.status = CapacityCacheStatus::Uncached;
  health.summary_health_dirty = true;
}

// MechanitorUtility.IsMechanitor: a player pawn with a mechlink.
bool is_mechanitor(const World& world, const Pawn& pawn) {
  const Faction* player = world.player_faction();
  if (player == nullptr || pawn.faction != player->id) return false;
  return std::ranges::any_of(pawn.health.hediffs,
                             [](const HediffRecord& hediff) { return is_def(hediff, "MechlinkImplant"); });
}

// Pawn_GeneTracker.HasActiveGene(GeneDefOf.Deathless).
bool deathless_active(const Pawn& pawn) {
  return std::ranges::any_of(pawn.genes, [&](const GeneRecord& gene) {
    return gene.def->def_name == "Deathless" && gene_active(pawn, gene);
  });
}

bool has_prevents_death(const Pawn& pawn) {
  return std::ranges::any_of(pawn.health.hediffs, [](const HediffRecord& hediff) { return hediff.def->prevents_death; });
}

bool any_hediff_prevents_crawling(const Pawn& pawn) {
  const HealthState& health = pawn.health;
  if (!health.cached_any_hediff_prevents_crawling) {
    health.cached_any_hediff_prevents_crawling = std::ranges::any_of(
        health.hediffs, [](const HediffRecord& hediff) { return hediff.def->prevents_crawling; });
  }
  return *health.cached_any_hediff_prevents_crawling;
}

bool has_regeneration(const Pawn& pawn) {
  const HealthState& health = pawn.health;
  if (!health.cached_has_regeneration) {
    health.cached_has_regeneration = std::ranges::any_of(health.hediffs, [](const HediffRecord& hediff) {
      const HediffStage* stage = hediff_stage(hediff);
      return stage != nullptr && stage->regeneration > 0.0f;
    });
  }
  return *health.cached_has_regeneration;
}

// RestUtility.InBed: the simulator has no beds.
bool in_bed(const Pawn& pawn) { return false; }

// ThingUtility.SpawnedOrAnyParentSpawned.
bool spawned_or_any_parent_spawned(const Thing& thing) {
  for (const Thing* t = &thing; t != nullptr; t = t->holder) {
    if (t->spawned) return true;
  }
  return false;
}

// "thing is Building_Turret": the game's turret classes all derive from it.
bool is_turret(const Thing& thing) {
  if (thing.def == nullptr) return false;
  const std::string& cls = thing.def->thing_class;
  return cls == "Building_TurretGun" || cls == "Building_TurretRocket" || cls == "Building_TurretFoam";
}

bool missing_part_is_fresh(const HediffRecord& hediff) { return hediff.is_fresh && hediff.age_ticks < 90000; }

bool parent_is_missing(const Pawn& pawn, const HediffRecord& hediff) {
  const BodyPartRecord* parent = part_of(pawn, hediff)->parent;
  return std::ranges::any_of(pawn.health.hediffs, [&](const HediffRecord& other) {
    return is_missing_part(other) && part_of(pawn, other) == parent;
  });
}

bool is_fresh_non_solid_extremity(const Pawn& pawn, const HediffRecord& hediff) {
  const BodyPartRecord& part = *part_of(pawn, hediff);
  if (pawn.health.ruleset == Ruleset::CombatExtended) {
    // Combat Extended's destructive prefix
    // (Harmony_Hediff_MissingPart_IsFresh_Patch): an inside part and a part
    // below an added part count, and a surgical cut never does.
    return missing_part_is_fresh(hediff) && !is_solid(pawn, part) && !parent_is_missing(pawn, hediff) &&
           (hediff.last_injury == nullptr || hediff.last_injury->def_name != "SurgicalCut");
  }
  if (!missing_part_is_fresh(hediff) || part.depth == BodyPartDepth::Inside || is_solid(pawn, part)) return false;
  // C# passes Part.parent, which is null for the core part and makes the
  // ancestor walk throw; the core part never goes missing, so null reads false.
  if (part.parent != nullptr && part_or_any_ancestor_has_directly_added_parts(pawn, *part.parent)) return false;
  return !parent_is_missing(pawn, hediff);
}

bool bleeding_stopped_due_to_age(const HediffRecord& hediff) {
  const float t = mathf::clamp(mathf::inverse_lerp(1.0f, 30.0f, hediff.severity), 0.0f, 1.0f);
  return hediff.age_ticks >= 90000 + mathf::round_to_int(mathf::lerp(0.0f, 90000.0f, t));
}

void inside_unit_circle(Rand& rand) {
  for (;;) {
    const float x = (rand.value() - 0.5f) * 2.0f;
    const float y = (rand.value() - 0.5f) * 2.0f;
    if (x * x + y * y <= 1.0f) return;
  }
}

int sign(Rand& rand) { return rand.boolean() ? 1 : -1; }

}  // namespace detail

using detail::is_def;
using detail::race;

// Body parts -----------------------------------------------------------------

const BodyDef& body(const Pawn& pawn) { return *race(pawn).body; }

const BodyPartRecord* part_of(const Pawn& pawn, const HediffRecord& hediff) {
  return hediff.part_index < 0 ? nullptr : &detail::part_at(pawn, hediff.part_index);
}

// BodyPartDef.GetMaxHealth.
float part_max_health(const Pawn& pawn, const BodyPartRecord& part) {
  return static_cast<float>(mathf::ceil_to_int(static_cast<float>(part.def->hit_points) * health_scale(pawn)));
}

// HediffSet.GetPartHealth.
float get_part_health(const Pawn& pawn, const BodyPartRecord* part) {
  if (part == nullptr) return 0.0f;
  float health = part_max_health(pawn, *part);
  for (const HediffRecord& hediff : pawn.health.hediffs) {
    if (hediff.part_index != part->index) continue;
    if (is_missing_part(hediff)) return 0.0f;
    if (is_injury(hediff)) {
      health = hediff.destroys_body_parts ? health - hediff.severity : mathf::max(health - hediff.severity, 1.0f);
    }
  }
  health = mathf::max(health, 0.0f);
  if (!part->def->destroyable_by_damage) health = mathf::max(health, 1.0f);
  return static_cast<float>(mathf::round_to_int(health));
}

// HediffSet.PartIsMissing.
bool part_is_missing(const Pawn& pawn, const BodyPartRecord& part) {
  return detail::first_on_part(pawn, part, HediffClass::MissingPart) != nullptr;
}

// BodyPartDef.IsSolid: the added part nearest the part, walking up, decides.
bool is_solid(const Pawn& pawn, const BodyPartRecord& part) {
  for (const BodyPartRecord* record = &part; record != nullptr; record = record->parent) {
    if (const HediffRecord* added = detail::first_on_part(pawn, *record, HediffClass::AddedPart)) {
      return added->def->added_part_props->solid && !added->def->organic_added_bodypart;
    }
  }
  return part.def->solid;
}

// BodyPartDef.IsSkinCovered.
bool is_skin_covered(const Pawn& pawn, const BodyPartRecord& part) {
  if (part_or_any_ancestor_has_directly_added_parts(pawn, part)) return false;
  return part.def->skin_covered;
}

// BodyPartDef.GetHitChanceFactorFor.
float hit_chance_factor_for(const BodyPartDef& part, const DamageDef* damage) {
  if (part.conceptual) return 0.0f;
  for (const auto& [def, factor] : part.hit_chance_factors) {
    if (def == damage) return factor;
  }
  return 1.0f;
}

// DamageWorker_AddInjury.ShouldReduceDamageToPreservePart.
bool should_reduce_damage_to_preserve_part(const BodyPartRecord& part) {
  return part.depth == BodyPartDepth::Outside && !part.is_core_part();
}

bool part_in_group(const BodyPartRecord& part, std::string_view group_name) {
  return std::ranges::any_of(part.groups, [&](const BodyPartGroupDef* group) { return group->def_name == group_name; });
}

// HediffSet.GetBrain.
const BodyPartRecord* brain(const Pawn& pawn) {
  for (const BodyPartRecord* part : body(pawn).all_parts) {
    if (!part_is_missing(pawn, *part) && detail::has_tag(*part, "ConsciousnessSource")) return part;
  }
  return nullptr;
}

// HediffSet.HasHead, cached until the next DirtyCache.
bool has_head(const Pawn& pawn) {
  const HealthState& health = pawn.health;
  if (!health.cached_has_head) {
    health.cached_has_head = std::ranges::any_of(body(pawn).all_parts, [&](const BodyPartRecord* part) {
      if (part_is_missing(pawn, *part)) return false;
      if (part->def->def_name == "Head" || part_in_group(*part, "FullHead")) return true;
      return race_props(pawn).humanlike() && detail::has_tag(*part, "ConsciousnessSource");
    });
  }
  return *health.cached_has_head;
}

// HediffSet.GetNotMissingParts, in BodyDef.AllParts order.
std::vector<const BodyPartRecord*> not_missing_parts(const Pawn& pawn, BodyPartHeight height, BodyPartDepth depth,
                                                     const BodyPartTagDef* tag, const BodyPartRecord* part_parent) {
  std::vector<const BodyPartRecord*> parts;
  for (const BodyPartRecord* part : body(pawn).all_parts) {
    if (part_is_missing(pawn, *part)) continue;
    if (height != BodyPartHeight::Undefined && part->height != height) continue;
    if (depth != BodyPartDepth::Undefined && part->depth != depth) continue;
    if (tag != nullptr && std::ranges::find(part->def->tags, tag) == part->def->tags.end()) continue;
    if (part_parent != nullptr && part->parent != part_parent) continue;
    parts.push_back(part);
  }
  return parts;
}

// HediffSet.GetRandomNotMissingPart. The candidates are a lazy enumerable in
// C#, so both weighted picks take the one-pass reservoir path.
const BodyPartRecord* get_random_not_missing_part(World& world, Pawn& pawn, const DamageDef* damage,
                                                  BodyPartHeight height, BodyPartDepth depth,
                                                  const BodyPartRecord* part_parent) {
  const auto any_covered = [](const std::vector<const BodyPartRecord*>& parts) {
    return std::ranges::any_of(parts, [](const BodyPartRecord* part) { return part->coverage_abs > 0.0f; });
  };
  std::vector<const BodyPartRecord*> candidates = not_missing_parts(pawn, height, depth, nullptr, part_parent);
  if (!any_covered(candidates)) {
    candidates = not_missing_parts(pawn, BodyPartHeight::Undefined, depth, nullptr, part_parent);
    if (!any_covered(candidates)) return nullptr;
  }
  Rand rand = detail::open_rand(world, pawn, rng::kRandomPart);
  if (const BodyPartRecord** pick = rand.try_random_element_by_weight_enumerable(
          candidates,
          [&](const BodyPartRecord* part) { return part->coverage_abs * hit_chance_factor_for(*part->def, damage); })) {
    return *pick;
  }
  if (const BodyPartRecord** pick = rand.try_random_element_by_weight_enumerable(
          candidates, [](const BodyPartRecord* part) { return part->coverage_abs; })) {
    return *pick;
  }
  return nullptr;
}

// HediffSet.GetCoverageOfNotMissingNaturalParts. The stack order fixes the
// order of the float sum.
float coverage_of_not_missing_natural_parts(const Pawn& pawn, const BodyPartRecord& part) {
  if (part_is_missing(pawn, part)) return 0.0f;
  if (part_or_any_ancestor_has_directly_added_parts(pawn, part)) return 0.0f;
  std::vector<const BodyPartRecord*> rejected;
  for (const HediffRecord* missing : missing_parts_common_ancestors(pawn)) rejected.push_back(part_of(pawn, *missing));
  for (const HediffRecord& hediff : pawn.health.hediffs) {
    if (is_added_part(hediff)) rejected.push_back(part_of(pawn, hediff));
  }
  float coverage = 0.0f;
  std::vector<const BodyPartRecord*> stack{&part};
  while (!stack.empty()) {
    const BodyPartRecord* record = stack.back();
    stack.pop_back();
    coverage += record->coverage_abs;
    for (const BodyPartRecord& child : record->parts) {
      if (std::ranges::find(rejected, &child) == rejected.end()) stack.push_back(&child);
    }
  }
  return coverage;
}

// HediffSet.CacheMissingPartsCommonAncestors: breadth first from the core part,
// stopping at the first missing part on each branch and skipping added parts.
// C# rebuilds the list in every DirtyCache; it is computed on demand here.
std::vector<const HediffRecord*> missing_parts_common_ancestors(const Pawn& pawn) {
  std::vector<const HediffRecord*> ancestors;
  std::deque<const BodyPartRecord*> queue{&*body(pawn).core_part};
  while (!queue.empty()) {
    const BodyPartRecord* part = queue.front();
    queue.pop_front();
    if (part_or_any_ancestor_has_directly_added_parts(pawn, *part)) continue;
    if (const HediffRecord* missing = detail::first_on_part(pawn, *part, HediffClass::MissingPart)) {
      ancestors.push_back(missing);
      continue;
    }
    for (const BodyPartRecord& child : part->parts) queue.push_back(&child);
  }
  return ancestors;
}

bool has_directly_added_part_for(const Pawn& pawn, const BodyPartRecord& part) {
  return detail::first_on_part(pawn, part, HediffClass::AddedPart) != nullptr;
}

bool part_or_any_ancestor_has_directly_added_parts(const Pawn& pawn, const BodyPartRecord& part) {
  for (const BodyPartRecord* record = &part; record != nullptr; record = record->parent) {
    if (has_directly_added_part_for(pawn, *record)) return true;
  }
  return false;
}

bool ancestor_has_directly_added_parts(const Pawn& pawn, const BodyPartRecord& part) {
  return part.parent != nullptr && part_or_any_ancestor_has_directly_added_parts(pawn, *part.parent);
}

// Hediffs ----------------------------------------------------------------------

HediffRecord* find_hediff(Pawn& pawn, int load_id) {
  const std::optional<std::size_t> index = detail::index_of(pawn, load_id);
  return index ? &pawn.health.hediffs[*index] : nullptr;
}

const HediffRecord* find_hediff(const Pawn& pawn, int load_id) {
  const std::optional<std::size_t> index = detail::index_of(pawn, load_id);
  return index ? &pawn.health.hediffs[*index] : nullptr;
}

bool has_hediff(const Pawn& pawn, const HediffDef& def, bool must_be_visible) {
  return first_hediff_of_def(pawn, def, must_be_visible) != nullptr;
}

bool has_hediff(const Pawn& pawn, const HediffDef& def, const BodyPartRecord* part, bool must_be_visible) {
  const int part_index = detail::part_index(part);
  return std::ranges::any_of(pawn.health.hediffs, [&](const HediffRecord& hediff) {
    return hediff.def == &def && hediff.part_index == part_index && (!must_be_visible || visible(pawn, hediff));
  });
}

const HediffRecord* first_hediff_of_def(const Pawn& pawn, const HediffDef& def, bool must_be_visible) {
  for (const HediffRecord& hediff : pawn.health.hediffs) {
    if (hediff.def == &def && (!must_be_visible || visible(pawn, hediff))) return &hediff;
  }
  return nullptr;
}

HediffRecord* first_hediff_of_def(Pawn& pawn, const HediffDef& def, bool must_be_visible) {
  return const_cast<HediffRecord*>(first_hediff_of_def(std::as_const(pawn), def, must_be_visible));
}

// Hediff.CurStageIndex.
int hediff_stage_index(const HediffRecord& hediff) {
  // Hediff_Addiction.CurStageIndex is 0 without a Need_Chemical. Needs and
  // withdrawal are outside the combat simulation; severity still persists.
  if (hediff.hediff_class == HediffClass::Addiction) return 0;
  return hediff.def->stage_at_severity(hediff.severity);
}

// Hediff.CurStage, with Hediff_DisruptorFlash's stage of its own.
const HediffStage* hediff_stage(const HediffRecord& hediff) {
  if (hediff.computed_stage != nullptr) return hediff.computed_stage.get();
  if (hediff.def->stages.empty()) return nullptr;
  return &hediff.def->stages[static_cast<std::size_t>(hediff_stage_index(hediff))];
}

// Hediff.Visible, with Hediff_Hangover hiding itself under AlcoholHigh. No comp
// overrides HediffComp.CompDisallowVisible.
bool visible(const Pawn& pawn, const HediffRecord& hediff) {
  if (hediff.hediff_class == HediffClass::Hangover &&
      std::ranges::any_of(pawn.health.hediffs, [](const HediffRecord& h) { return is_def(h, "AlcoholHigh"); })) {
    return false;
  }
  const HediffStage* stage = hediff_stage(hediff);
  return hediff.visible || stage == nullptr || stage->become_visible;
}

// HediffUtility.IsTended and IsPermanent. Only the TendDuration and
// GetsPermanent comps write these fields.
bool is_tended(const HediffRecord& hediff) { return hediff.tend_ticks_left > 0; }

bool is_permanent(const HediffRecord& hediff) { return hediff.is_permanent; }

// Hediff.TendableNow and Hediff_MissingPart.TendableNow. Immunity is outside
// the simulator, so HediffUtility.FullyImmune is always false.
bool tendable_now(const Pawn& pawn, const HediffRecord& hediff, bool ignore_timer) {
  if (is_missing_part(hediff)) return detail::is_fresh_non_solid_extremity(pawn, hediff);
  if (!hediff.def->tendable || hediff.severity <= 0.0f || !visible(pawn, hediff) || is_permanent(hediff) ||
      !is_flesh(pawn) || (is_injury(hediff) && !can_bleed(pawn))) {
    return false;
  }
  if (!ignore_timer) {
    if (const auto* props = detail::comp_props<HediffCompProperties_TendDuration>(hediff)) {
      // HediffComp_TendDuration.AllowTend.
      const bool allow = props->tend_is_permanent() ? !is_tended(hediff)
                                                    : props->tend_ticks_overlap() > hediff.tend_ticks_left;
      if (!allow) return false;
    }
  }
  return true;
}

// Hediff.TendPriority; no subclass overrides it. Under the Combat Extended
// ruleset Harmony_HediffTendPriority raises a hediff with HediffComp_Stabilize
// to at least its BleedRate * 1.5 plus 0.3 of the bleeding stabilizing took
// away (StabilizedBleed: severity times the injury's and the part's bleed
// rates, times 1 - BleedModifier).
float tend_priority(const Pawn& pawn, const HediffRecord& hediff) {
  float priority = 0.0f;
  const HediffStage* stage = hediff_stage(hediff);
  if (stage != nullptr && stage->life_threatening) priority = mathf::max(priority, 1.0f);
  priority = mathf::max(priority, bleed_rate(pawn, hediff) * 1.5f);
  const auto* props = detail::comp_props<HediffCompProperties_TendDuration>(hediff);
  if (props != nullptr && props->severity_per_day_tended < 0.0f) priority = mathf::max(priority, 0.025f);
  if (pawn.health.ruleset == Ruleset::CombatExtended && hediff.has_stabilize_comp) {
    // HediffComp_Stabilize.BleedModifier reads the part's depth: a partless
    // hediff with the comp is the game's NullReferenceException.
    const BodyPartRecord* part = part_of(pawn, hediff);
    if (part == nullptr) throw std::logic_error(hediff.def->def_name + " has HediffComp_Stabilize but no part");
    float unstabilized = hediff.severity * hediff.def->injury_props->bleed_rate;
    unstabilized *= part->def->bleed_rate;
    float modifier = hediff.bleed_modifier;
    if (is_missing_part(hediff)) modifier *= 0.5f;
    if (part->depth == BodyPartDepth::Inside) modifier += 0.2f;
    const float stabilized_bleed = unstabilized * (1.0f - mathf::clamp01(modifier));
    priority = mathf::max(priority, bleed_rate(pawn, hediff) * 1.5f + stabilized_bleed * 0.3f);
  }
  return priority;
}

// Pawn_HealthTracker.HasHediffsNeedingTend through HediffSet.HasTendableHediff.
bool has_hediffs_needing_tend(const Pawn& pawn) {
  return std::ranges::any_of(pawn.health.hediffs, [&](const HediffRecord& hediff) { return tendable_now(pawn, hediff); });
}

// Hediff.PainOffset, Hediff_Injury.PainOffset and Hediff_MissingPart.PainOffset.
float pain_offset(const Pawn& pawn, const HediffRecord& hediff) {
  if (is_injury(hediff)) {
    const BodyPartRecord* part = part_of(pawn, hediff);
    if (pawn.dead() || (part != nullptr && part_or_any_ancestor_has_directly_added_parts(pawn, *part)) ||
        hediff.causes_no_pain) {
      return 0.0f;
    }
    const InjuryProps& props = *hediff.def->injury_props;
    // HediffComp_GetsPermanent.PainFactor is the PainCategory value.
    const float pain = is_permanent(hediff) ? hediff.severity * props.average_pain_per_severity_permanent *
                                                  static_cast<float>(static_cast<int>(hediff.pain_category))
                                            : hediff.severity * props.pain_per_severity;
    return pain / health_scale(pawn);
  }
  if (is_missing_part(hediff)) {
    if (pawn.dead() || hediff.causes_no_pain || !detail::is_fresh_non_solid_extremity(pawn, hediff) ||
        detail::parent_is_missing(pawn, hediff)) {
      return 0.0f;
    }
    return part_max_health(pawn, *part_of(pawn, hediff)) * hediff.def->injury_props->pain_per_severity /
           health_scale(pawn);
  }
  const HediffStage* stage = hediff_stage(hediff);
  return stage != nullptr && !hediff.causes_no_pain ? stage->pain_offset : 0.0f;
}

// Hediff.PainFactor.
float pain_factor(const HediffRecord& hediff) {
  const HediffStage* stage = hediff_stage(hediff);
  return stage != nullptr ? stage->pain_factor : 1.0f;
}

namespace {

// Combat Extended's postfix on Hediff_Injury.BleedRate and
// Hediff_MissingPart.BleedRate (Harmony_HediffWithComps_BleedRate_Patch): a
// bleeding wound with HediffComp_Stabilize bleeds at its BleedModifier, the
// stabilizing's bleedModifier halved for a missing part and raised by 0.2 on
// an inside part, clamped to [0, 1].
float stabilize_bleed_rate(const Pawn& pawn, const HediffRecord& hediff, float rate) {
  if (!hediff.has_stabilize_comp || !(rate > 0.0f)) return rate;
  float modifier = hediff.bleed_modifier;
  if (is_missing_part(hediff)) modifier *= 0.5f;
  if (part_of(pawn, hediff)->depth == BodyPartDepth::Inside) modifier += 0.2f;
  return rate * mathf::clamp01(modifier);
}

}  // namespace

// Hediff_Injury.BleedRate and Hediff_MissingPart.BleedRate; other classes do
// not bleed.
float bleed_rate(const Pawn& pawn, const HediffRecord& hediff) {
  const BodyPartRecord* part = part_of(pawn, hediff);
  if (is_injury(hediff)) {
    if (pawn.dead() || detail::bleeding_stopped_due_to_age(hediff) || !can_bleed(pawn)) return 0.0f;
    if ((part != nullptr && is_solid(pawn, *part)) || is_tended(hediff) || is_permanent(hediff)) return 0.0f;
    if (part != nullptr) {
      const HediffRecord* added = detail::first_on_part(pawn, *part, HediffClass::AddedPart);
      if (added != nullptr && !added->def->organic_added_bodypart) return 0.0f;
    }
    float rate = hediff.severity * hediff.def->injury_props->bleed_rate * race(pawn).bleed_rate_factor;
    if (part != nullptr) rate *= part->def->bleed_rate;
    return stabilize_bleed_rate(pawn, hediff, rate);
  }
  if (is_missing_part(hediff)) {
    if (pawn.dead() || !detail::is_fresh_non_solid_extremity(pawn, hediff) || detail::parent_is_missing(pawn, hediff)) {
      return 0.0f;
    }
    if (!can_bleed(pawn)) return 0.0f;
    return stabilize_bleed_rate(pawn, hediff,
                                part_max_health(pawn, *part) * hediff.def->injury_props->bleed_rate *
                                    part->def->bleed_rate * race(pawn).bleed_rate_factor);
  }
  return 0.0f;
}

// Hediff.Bleeding.
bool bleeding(const Pawn& pawn, const HediffRecord& hediff) { return bleed_rate(pawn, hediff) > 1e-05f; }

// Hediff_Injury and Hediff_MissingPart.SummaryHealthPercentImpact; 0 for the
// other classes.
float summary_health_percent_impact(const Pawn& pawn, const HediffRecord& hediff) {
  if (is_injury(hediff)) {
    if (is_permanent(hediff) || !visible(pawn, hediff)) return 0.0f;
    return hediff.severity / (75.0f * health_scale(pawn));
  }
  if (is_missing_part(hediff)) {
    if (!detail::is_fresh_non_solid_extremity(pawn, hediff)) return 0.0f;
    const BodyPartRecord& part = *part_of(pawn, hediff);
    if (part.def->tags.empty() && part.parts.empty() && !bleeding(pawn, hediff)) return 0.0f;
    return static_cast<float>(part.def->hit_points) / (75.0f * health_scale(pawn));
  }
  return 0.0f;
}

// Hediff.IsLethal.
bool is_lethal(const HediffRecord& hediff) {
  return hediff.def->lethal_severity > 0.0f && hediff.can_be_threatening_to_part;
}

// Hediff.CauseDeathNow.
bool cause_death_now(const HediffRecord& hediff) {
  return is_lethal(hediff) && hediff.severity >= hediff.def->lethal_severity;
}

// HediffSet.FactorForDamage, cached per damage def until the next DirtyCache.
float factor_for_damage(const Pawn& pawn, const DamageDef* damage) {
  const HealthState& health = pawn.health;
  if (damage == nullptr || health.hediffs.empty()) return 1.0f;
  for (const auto& [def, factor] : health.cached_damage_factors) {
    if (def == damage) return factor;
  }
  float factor = 1.0f;
  for (const HediffRecord& hediff : health.hediffs) {
    const HediffStage* stage = hediff_stage(hediff);
    if (stage == nullptr) continue;
    for (const DamageFactor& entry : stage->damage_factors) {
      if (entry.damage_def == damage) factor *= entry.factor;
    }
  }
  health.cached_damage_factors.emplace_back(damage, factor);
  return factor;
}

// Totals -------------------------------------------------------------------------

namespace {

// HediffSet.CalculatePain. The gene terms are summed and multiplied in their
// own accumulators first, as Pawn_GeneTracker.PainOffset and PainFactor do.
float calculate_pain(const Pawn& pawn) {
  if (!is_flesh(pawn) || pawn.dead()) return 0.0f;
  float gene_offset = 0.0f;
  float gene_factor = 1.0f;
  for (const GeneRecord& gene : pawn.genes) {
    if (!gene_active(pawn, gene)) continue;
    gene_offset += gene.def->pain_offset;
    gene_factor *= gene.def->pain_factor;
  }
  float pain = 0.0f;
  for (const HediffRecord& hediff : pawn.health.hediffs) pain += pain_offset(pawn, hediff);
  pain += gene_offset;
  // Trait.CurrentData ignores suppression.
  for (const TraitRecord& trait : pawn.traits) pain += trait.def->data_at_degree(trait.degree)->pain_offset;
  for (const HediffRecord& hediff : pawn.health.hediffs) pain *= pain_factor(hediff);
  pain *= gene_factor;
  for (const TraitRecord& trait : pawn.traits) pain *= trait.def->data_at_degree(trait.degree)->pain_factor;
  return mathf::clamp(pain, 0.0f, 1.0f);
}

// HediffSet.CalculateBleedRate. Pawn.Deathresting is always false here.
float calculate_bleed_rate(const Pawn& pawn) {
  if (pawn.dead() || !can_bleed(pawn)) return 0.0f;
  float factor = 1.0f;
  float rate = 0.0f;
  for (const HediffRecord& hediff : pawn.health.hediffs) {
    if (const HediffStage* stage = hediff_stage(hediff)) factor *= stage->total_bleed_factor;
    rate += bleed_rate(pawn, hediff);
  }
  return rate * factor / health_scale(pawn);
}

}  // namespace

// HediffSet.PainTotal, cached until the next DirtyCache.
float pain_total(const Pawn& pawn) {
  if (pawn.health.cached_pain < 0.0f) pawn.health.cached_pain = calculate_pain(pawn);
  return pawn.health.cached_pain;
}

// HediffSet.BleedRateTotal, cached until the next DirtyCache.
float bleed_rate_total(const Pawn& pawn) {
  if (pawn.health.cached_bleed_rate < 0.0f) pawn.health.cached_bleed_rate = calculate_bleed_rate(pawn);
  return pawn.health.cached_bleed_rate;
}

// SummaryHealthHandler.SummaryHealthPercent, cached until the next DirtyCache.
float summary_health_percent(const Pawn& pawn) {
  if (pawn.dead()) return 0.0f;
  const HealthState& health = pawn.health;
  if (health.summary_health_dirty) {
    float percent = 1.0f;
    for (const HediffRecord& hediff : health.hediffs) {
      if (!is_missing_part(hediff)) percent *= 1.0f - mathf::min(summary_health_percent_impact(pawn, hediff), 0.95f);
    }
    for (const HediffRecord* missing : missing_parts_common_ancestors(pawn)) {
      percent *= 1.0f - mathf::min(summary_health_percent_impact(pawn, *missing), 0.95f);
    }
    health.cached_summary_health_percent = mathf::clamp(percent, 0.05f, 1.0f);
    health.summary_health_dirty = false;
  }
  return health.cached_summary_health_percent;
}

// Pawn_HealthTracker.CanBleed.
bool can_bleed(const Pawn& pawn) {
  if (pawn.mutant != nullptr && !pawn.mutant->can_bleed) return false;
  const RaceProperties& props = race(pawn);
  return props.blood_def != nullptr && props.bleed_rate_factor > 0.0f && props.is_flesh();
}

bool is_flesh(const Pawn& pawn) { return race(pawn).is_flesh(); }

}  // namespace rwsim::health
