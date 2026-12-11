#include "add_injury.hpp"

#include <stdexcept>
#include <string>
#include <utility>

#include "rwsim/combat/combat.hpp"
#include "rwsim/core/simple_curve.hpp"
#include "rwsim/core/ticks.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/body_defs.hpp"
#include "rwsim/data/damage_defs.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/hediff_defs.hpp"
#include "rwsim/data/thing_defs.hpp"

namespace rwsim::combat::add_injury {
namespace {

// The DefOf members the workers read (DamageDefOf.Stun and NerveStun,
// BodyPartTagDefOf.ConsciousnessSource, BodyPartGroupDefOf.FullHead),
// resolved once per pack.
struct AddInjuryDefOf {
  explicit AddInjuryDefOf(const DataPack& pack)
      : stun(pack.get<DamageDef>("Stun")),
        nerve_stun(pack.get<DamageDef>("NerveStun")),
        consciousness_source(pack.get<BodyPartTagDef>("ConsciousnessSource")),
        full_head(pack.get<BodyPartGroupDef>("FullHead")) {}
  static const AddInjuryDefOf& of(const DataPack& pack) { return pack.derived<AddInjuryDefOf>(); }

  const DamageDef& stun;
  const DamageDef& nerve_stun;
  const BodyPartTagDef& consciousness_source;
  const BodyPartGroupDef& full_head;
};

// The cut's cleave pool and the scratch's candidates before their filters:
// the hit part's children (BodyPartRecord.GetDirectChildParts), then its
// parent and, below a grandparent, the parent's children
// (GenCollection.Concat), the hit part among them.
std::vector<const BodyPartRecord*> neighbour_parts(const BodyPartRecord& part) {
  std::vector<const BodyPartRecord*> parts;
  for (const BodyPartRecord& child : part.parts) parts.push_back(&child);
  if (part.parent != nullptr) {
    parts.push_back(part.parent);
    if (part.parent->parent != nullptr) {
      for (const BodyPartRecord& sibling : part.parent->parts) parts.push_back(&sibling);
    }
  }
  return parts;
}

// DamageWorker_Blunt.InSameBranch: the two parts hang from the same child of
// the core part.
bool in_same_branch(const BodyPartRecord* lhs, const BodyPartRecord* rhs) {
  while (lhs->parent != nullptr && lhs->parent->parent != nullptr) lhs = lhs->parent;
  while (rhs->parent != nullptr && rhs->parent->parent != nullptr) rhs = rhs->parent;
  return lhs == rhs;
}

}  // namespace

const BodyPartRecord* hit_part_of(const Pawn& pawn, const DamageInfo& dinfo) {
  if (dinfo.hit_part < 0) return nullptr;
  return health::body(pawn).all_parts.at(static_cast<std::size_t>(dinfo.hit_part));
}

void apply_to_pawn(World& world, Pawn& pawn, const DamageInfo& dinfo, health::DamageResult& result, Rand& rand,
                   ApplyDamageToPart apply_damage_to_part) {
  // DebugSettings.enablePlayerDamage is on.
  if (dinfo.amount <= 0.0f) return;
  const DamageDef& worker = *dinfo.def;
  if (dinfo.apply_all_damage) {
    float remaining = dinfo.amount;
    int attempts = 25;
    const float per_part = remaining / static_cast<float>(dinfo.damage_propagation_parts_range.random_in_range(rand));
    do {
      DamageInfo part_dinfo = dinfo;
      part_dinfo.amount = mathf::min(remaining, per_part);
      apply_damage_to_part(world, pawn, worker, part_dinfo, result, rand);
      remaining -= result.total_damage_dealt;
    } while (attempts-- > 0 && remaining > 0.0f);
  } else if (dinfo.allow_damage_propagation && dinfo.amount >= static_cast<float>(dinfo.def->min_damage_to_fragment)) {
    const int count = dinfo.damage_propagation_parts_range.random_in_range(rand);
    for (int i = 0; i < count; ++i) {
      DamageInfo part_dinfo = dinfo;
      part_dinfo.amount = dinfo.amount / static_cast<float>(count);
      apply_damage_to_part(world, pawn, worker, part_dinfo, result, rand);
    }
  } else {
    apply_damage_to_part(world, pawn, worker, dinfo, result, rand);
    // ApplySmallPawnDamagePropagation reads the hit's amount, not what it dealt.
    const BodyPartRecord* last = result.last_hit_part();
    if (dinfo.allow_damage_propagation && last != nullptr && dinfo.def->harms_health &&
        (!health::body(pawn).core_part || last != &*health::body(pawn).core_part) && last->parent != nullptr &&
        health::get_part_health(pawn, last->parent) > 0.0f && last->parent->coverage_abs > 0.0f &&
        dinfo.amount >= 10.0f && health_scale(pawn) <= 0.5001f) {
      DamageInfo parent_dinfo = dinfo;
      parent_dinfo.hit_part = last->parent->index;
      apply_damage_to_part(world, pawn, worker, parent_dinfo, result, rand);
    }
  }
}

const BodyPartRecord* get_exact_part_from_damage_info(World& world, Pawn& pawn, const DamageDef& worker,
                                                      const DamageInfo& dinfo, Rand& rand) {
  if (dinfo.hit_part >= 0) {
    const BodyPartRecord* part = hit_part_of(pawn, dinfo);
    return health::part_is_missing(pawn, *part) ? nullptr : part;
  }
  // ChooseHitPart; a null part only logs a warning.
  const std::string& name = worker.worker_class;
  if (name == "DamageWorker_Bite" || name == "DamageWorker_Blunt" || name == "DamageWorker_Cut" ||
      name == "DamageWorker_Scratch") {
    return health::get_random_not_missing_part(world, pawn, dinfo.def, dinfo.height, BodyPartDepth::Outside);
  }
  const BodyPartRecord* part = health::get_random_not_missing_part(world, pawn, dinfo.def, dinfo.height, dinfo.depth);
  if (name == "DamageWorker_Stab") {
    // DamageWorker_Stab.ChooseHitPart reads the part's depth unchecked.
    if (part == nullptr) throw std::logic_error("DamageWorker_Stab.ChooseHitPart found no part");
    if (part->depth != BodyPartDepth::Inside && rand.chance(worker.stab_chance_of_forced_internal)) {
      const BodyPartRecord* inner = health::get_random_not_missing_part(
          world, pawn, dinfo.def, BodyPartHeight::Undefined, BodyPartDepth::Inside, part);
      if (inner != nullptr) return inner;
    }
  }
  return part;
}

bool is_headshot(const World& world, const Pawn& pawn, const DamageInfo& dinfo) {
  if (dinfo.instant_permanent_injury) return false;
  if (hit_part_of(pawn, dinfo)->is_in_group(&AddInjuryDefOf::of(world.pack()).full_head)) return dinfo.def->is_ranged;
  return false;
}

HediffRecord make_injury(World& world, Pawn& pawn, const DamageInfo& dinfo, const BodyPartRecord& part) {
  const HediffDef* def = health::hediff_def_from_damage(pawn, *dinfo.def, &part);
  if (def == nullptr) throw std::logic_error("damage " + dinfo.def->def_name + " gives no hediff");
  HediffRecord injury = health::make_hediff(world, pawn, *def, &part);
  if (injury.hediff_class != HediffClass::Injury) {
    throw std::logic_error("damage " + dinfo.def->def_name + " gives " + def->def_name + ", which is no injury");
  }
  injury.source_def = dinfo.weapon;
  injury.source_body_part_group = dinfo.weapon_body_part_group;
  return injury;
}

float finalize_injury(World& world, Pawn& pawn, const DamageDef& worker, HediffRecord injury, const DamageInfo& dinfo,
                      health::DamageResult& result) {
  health::pre_finalize_injury(world, pawn, injury);
  const BodyPartRecord* part = health::part_of(pawn, injury);
  const float part_health = health::get_part_health(pawn, part);
  // AddHediff leaves the injury's severity as it was (a merge grows the other
  // injury), so it is read before the record moves into the set.
  const float severity = injury.severity;
  const int load_id = injury.load_id;
  health::add_hediff(world, pawn, std::move(injury), part, &dinfo, &result);
  const float dealt = mathf::min(severity, part_health);
  result.total_damage_dealt += dealt;
  result.wounded = true;
  result.add_part(&pawn, part);
  result.add_hediff(load_id);
  if (!worker.additional_hediffs_this_part.empty() && !health::part_is_missing(pawn, *part)) {
    for (const HediffDef* extra_def : worker.additional_hediffs_this_part) {
      HediffRecord extra = health::make_hediff(world, pawn, *extra_def, part);
      const int extra_id = extra.load_id;
      health::add_hediff(world, pawn, std::move(extra), part, &dinfo, &result);
      result.add_hediff(extra_id);
    }
  }
  return dealt;
}

float finalize_and_add_injury(World& world, Pawn& pawn, const DamageDef& worker, float total_damage,
                              const DamageInfo& dinfo, health::DamageResult& result) {
  const BodyPartRecord& part = *hit_part_of(pawn, dinfo);
  if (health::part_is_missing(pawn, part)) return 0.0f;
  HediffRecord injury = make_injury(world, pawn, dinfo, part);
  injury.source_hediff_def = dinfo.weapon_hediff;
  if (dinfo.tool != nullptr) injury.source_tool_label = dinfo.tool->label;
  health::hediff_severity_set(world, pawn, injury, total_damage);
  if (dinfo.instant_permanent_injury) health::set_is_permanent(world, pawn, injury, true);
  return finalize_injury(world, pawn, worker, std::move(injury), dinfo, result);
}

void check_duplicate_damage_to_outer_parts(World& world, Pawn& pawn, const DamageDef& worker, const DamageInfo& dinfo,
                                           float total_damage, health::DamageResult& result) {
  const BodyPartRecord& hit_part = *hit_part_of(pawn, dinfo);
  if (!dinfo.allow_damage_propagation || !dinfo.def->harm_all_layers_until_outside ||
      hit_part.depth != BodyPartDepth::Inside) {
    return;
  }
  const BodyPartRecord* parent = hit_part.parent;
  do {
    if (health::get_part_health(pawn, parent) != 0.0f && parent->coverage_abs > 0.0f) {
      HediffRecord injury = make_injury(world, pawn, dinfo, *parent);
      health::hediff_severity_set(world, pawn, injury, total_damage);
      if (injury.severity <= 0.0f) health::hediff_severity_set(world, pawn, injury, 1.0f);
      finalize_injury(world, pawn, worker, std::move(injury), dinfo, result);
    }
    if (parent->depth == BodyPartDepth::Outside) break;
    parent = parent->parent;
  } while (parent != nullptr);
}

std::vector<const BodyPartRecord*> chain_to_outside(const BodyPartRecord& part) {
  std::vector<const BodyPartRecord*> chain;
  for (const BodyPartRecord* current = &part; current != nullptr; current = current->parent) {
    chain.push_back(current);
    if (current->depth == BodyPartDepth::Outside) break;
  }
  return chain;
}

void cut_inside_part(World& world, Pawn& pawn, const DamageDef& worker, float total_damage, const DamageInfo& dinfo,
                     health::DamageResult& result) {
  const std::vector<const BodyPartRecord*> chain = chain_to_outside(*hit_part_of(pawn, dinfo));
  const float num = static_cast<float>(chain.size() - 1) + 0.5f;
  for (std::size_t i = 0; i < chain.size(); ++i) {
    DamageInfo part_dinfo = dinfo;
    part_dinfo.hit_part = chain[i]->index;
    finalize_and_add_injury(world, pawn, worker, total_damage / num * (i == 0 ? 0.5f : 1.0f), part_dinfo, result);
  }
}

CleaveTargets cut_cleave_targets(const DamageDef& worker, const BodyPartRecord& hit_part, Rand& rand) {
  CleaveTargets targets;
  // A def without cutExtraTargetsCurve (null in C#, empty here) cleaves nothing.
  if (!worker.cut_extra_targets_curve.empty()) {
    targets.extra = rand.round_random(worker.cut_extra_targets_curve.evaluate(rand.value()));
  }
  if (targets.extra != 0) {
    std::vector<const BodyPartRecord*> working;
    for (const BodyPartRecord* part : neighbour_parts(hit_part)) {
      if (part != &hit_part) working.push_back(part);
    }
    // InRandomOrder yields working[Rand.Range(0, unchosen)] and swaps it to the
    // end of the unchosen span; Take stops asking after extra parts, so the
    // draws are min(extra, pool), and the Where after Take can keep fewer.
    std::size_t unchosen = working.size();
    for (int taken = 0; taken < targets.extra && unchosen > 0; ++taken) {
      const auto pick = static_cast<std::size_t>(rand.range(0, static_cast<int>(unchosen)));
      const BodyPartRecord* part = working[pick];
      if (!part->def->conceptual && part->coverage_abs > 0.0f) targets.parts.push_back(part);
      std::swap(working[pick], working[unchosen - 1]);
      --unchosen;
    }
  }
  targets.parts.push_back(&hit_part);
  return targets;
}

float cut_cleave_damage(const DamageDef& worker, float total_damage, std::size_t parts) {
  return total_damage * (1.0f + worker.cut_cleave_bonus) / (static_cast<float>(parts) + worker.cut_cleave_bonus);
}

void scratch_inside_part(World& world, Pawn& pawn, const DamageDef& worker, float total_damage,
                         const DamageInfo& dinfo, health::DamageResult& result) {
  const std::vector<const BodyPartRecord*> chain = chain_to_outside(*hit_part_of(pawn, dinfo));
  const auto num = static_cast<float>(chain.size());
  for (const BodyPartRecord* part : chain) {
    DamageInfo part_dinfo = dinfo;
    part_dinfo.hit_part = part->index;
    finalize_and_add_injury(world, pawn, worker, total_damage / num, part_dinfo, result);
  }
}

const BodyPartRecord* scratch_second_part(const Pawn& pawn, const BodyPartRecord& hit_part, Rand& rand) {
  std::vector<const BodyPartRecord*> candidates;
  for (const BodyPartRecord* part : neighbour_parts(hit_part)) {
    if (part != &hit_part && !part->def->conceptual && part->depth == BodyPartDepth::Outside &&
        !health::part_is_missing(pawn, *part)) {
      candidates.push_back(part);
    }
  }
  if (candidates.empty()) return nullptr;
  return candidates[static_cast<std::size_t>(rand.range(0, static_cast<int>(candidates.size())))];
}

void stab_injuries(World& world, Pawn& pawn, const DamageDef& worker, float total_damage, const DamageInfo& dinfo,
                   health::DamageResult& result) {
  const std::vector<const BodyPartRecord*> chain = chain_to_outside(*hit_part_of(pawn, dinfo));
  for (const BodyPartRecord* part : chain) {
    const float damage = chain.size() == 1                          ? total_damage
                         : part->depth == BodyPartDepth::Outside ? total_damage * 0.75f
                                                                 : total_damage * 0.4f;
    DamageInfo part_dinfo = dinfo;
    part_dinfo.hit_part = part->index;
    finalize_and_add_injury(world, pawn, worker, damage, part_dinfo, result);
  }
}

BluntInnerHit blunt_inner_hit(const DamageDef& worker, Rand& rand) {
  BluntInnerHit hit;
  hit.inner = rand.chance(worker.blunt_inner_hit_chance);
  if (hit.inner) hit.converted = worker.blunt_inner_hit_damage_fraction_to_convert.random_in_range(rand);
  return hit;
}

void blunt_inner_bone(World& world, Pawn& pawn, const DamageDef& worker, float total_damage, BluntInnerHit inner,
                      const DamageInfo& last_info, health::DamageResult& result, Rand& rand) {
  const BodyPartRecord& last_part = *hit_part_of(pawn, last_info);
  if (!inner.inner || health::is_solid(pawn, last_part) || last_part.depth != BodyPartDepth::Outside) return;
  std::vector<const BodyPartRecord*> bones;
  for (const BodyPartRecord* part : health::not_missing_parts(pawn)) {
    if (part->parent == &last_part && health::is_solid(pawn, *part) && part->depth == BodyPartDepth::Inside) {
      bones.push_back(part);
    }
  }
  const BodyPartRecord* const* bone = rand.try_random_element_by_weight_enumerable(
      bones, [](const BodyPartRecord* part) { return part->coverage_abs; });
  if (bone == nullptr) return;
  DamageInfo bone_info = last_info;
  bone_info.hit_part = (*bone)->index;
  const float add = worker.blunt_inner_hit_damage_fraction_to_add.random_in_range(rand);
  const float bone_damage = total_damage * inner.converted + total_damage * add;
  finalize_and_add_injury(world, pawn, worker, bone_damage, bone_info, result);
}

void blunt_stun(World& world, Pawn& pawn, const DamageDef& worker, float total_damage, const DamageInfo& dinfo,
                const BodyPartRecord& last_part, Rand& rand) {
  if (pawn.dead()) return;
  const AddInjuryDefOf& defs = AddInjuryDefOf::of(world.pack());
  const SimpleCurve* curve = nullptr;
  if (last_part.parent == nullptr) {
    curve = &worker.blunt_stun_chance_per_damage_pct_of_core_part_to_body_curve;
  } else {
    for (const BodyPartRecord* part : health::body(pawn).parts_with_tag(&defs.consciousness_source)) {
      if (in_same_branch(part, &last_part)) {
        curve = &worker.blunt_stun_chance_per_damage_pct_of_core_part_to_head_curve;
        break;
      }
    }
  }
  if (curve == nullptr) return;
  const float x = total_damage / health::part_max_health(pawn, *health::body(pawn).core_part);
  if (!rand.chance(curve->evaluate(x))) return;
  DamageInfo stun = dinfo;
  stun.def = &defs.stun;
  stun.amount = static_cast<float>(ticks::seconds_to_ticks(worker.blunt_stun_duration)) / 30.0f;
  take_damage(world, pawn, stun);
}

void nerve_stun(World& world, Pawn& pawn, const DamageInfo& dinfo, const health::DamageResult& result) {
  if (race_props(pawn).is_mechanoid() || pawn.dead() || !(result.total_damage_dealt > 0.0f)) return;
  // DamageWorker_Nerve.NerveStunSecondsFromBodySizeCurve and StunDamageFactorFromQuality.
  static const SimpleCurve kStunSeconds({{0.01f, 3.0f}, {1.0f, 2.0f}, {2.0f, 2.0f}, {4.0f, 1.0f}});
  float quality = 1.0f;
  switch (dinfo.weapon_quality) {
    case QualityCategory::Awful: quality = 0.75f; break;
    case QualityCategory::Masterwork: quality = 1.25f; break;
    case QualityCategory::Legendary: quality = 1.5f; break;
    default: break;
  }
  DamageInfo stun = dinfo;
  stun.def = &AddInjuryDefOf::of(world.pack()).nerve_stun;
  stun.amount = kStunSeconds.evaluate(body_size(pawn)) * 2.0f * quality;
  take_damage(world, pawn, stun);
}

}  // namespace rwsim::combat::add_injury
