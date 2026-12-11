#include "rwsim/scenario/pawn_traits_and_genes.hpp"

#include <algorithm>
#include <cstddef>
#include <stdexcept>
#include <string>
#include <vector>

#include "rwsim/combat/ability.hpp"
#include "rwsim/core/dotnet_sort.hpp"
#include "rwsim/data/ability_defs.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/pawn_kind_defs.hpp"
#include "rwsim/health/hemogen.hpp"
#include "rwsim/world/pawn.hpp"

namespace rwsim::scenario {

namespace {

bool share_tag(const std::vector<std::string>& a, const std::vector<std::string>& b) {
  for (const std::string& tag : a) {
    if (std::ranges::find(b, tag) != b.end()) return true;
  }
  return false;
}

// float.CompareTo for the non-NaN values a def holds.
int compare_floats(float a, float b) { return a < b ? -1 : (a > b ? 1 : 0); }

// TraitDef.CanSuppress(Trait): a conflicting trait, or another of the same def.
bool can_suppress(const TraitDef& def, const TraitDef& other) { return traits_conflict(def, other) || &other == &def; }

// PassionMod.NewPassionFor.
Passion new_passion_for(const PassionMod& mod, Passion current) {
  switch (mod.mod_type) {
    case PassionModType::AddOneLevel:
      if (current == Passion::None) return Passion::Minor;
      if (current == Passion::Minor) return Passion::Major;
      return current;
    case PassionModType::DropAll:
      return Passion::None;
    case PassionModType::None:
      return current;
  }
  return current;
}

// Gene.NewPassionForOnRemoval.
Passion new_passion_for_on_removal(const TraitsAndGenes::Gene& gene, Passion current) {
  switch (gene.def->passion_mod->mod_type) {
    case PassionModType::AddOneLevel:
      if (current == Passion::Major) return Passion::Minor;
      if (current == Passion::Minor) return Passion::None;
      return current;
    case PassionModType::DropAll:
      return gene.passion_pre_add.value_or(current);
    case PassionModType::None:
      return current;
  }
  return current;
}

TraitsAndGenes::Trait new_trait(const TraitDef& def, int degree, const TraitsAndGenes::Gene* source_gene) {
  TraitsAndGenes::Trait trait;
  trait.def = &def;
  trait.degree = degree;
  trait.source_gene = source_gene;
  return trait;
}

// Pawn_SkillTracker.GetSkill; the generator gives every pawn a record per SkillDef.
SkillRecord& skill_record(Pawn& pawn, const SkillDef& skill) {
  for (SkillRecord& record : pawn.skills) {
    if (record.def == &skill) return record;
  }
  throw std::logic_error("generated pawn has no skill record for " + skill.def_name);
}

}  // namespace

GenesInOrder::GenesInOrder(const DataPack& pack) {
  const Registry<GeneDef>& genes = pack.defs<GeneDef>();
  std::vector<const GeneDef*> order;
  for (const GeneDef& gene : genes) {
    if (gene.endogene_category != EndogeneCategory::Melanin) order.push_back(&gene);
  }
  // GenCollection.SortBy with three keys: a key decides when the two values
  // differ. Category labels are compared ordinally where the game compares
  // them by culture; they decide only between categories of equal priority,
  // and every vanilla category has its own.
  dotnet::sort(order, [](const GeneDef* a, const GeneDef* b) {
    const float priority_a = 0.0f - a->display_category->display_priority_in_xenotype;
    const float priority_b = 0.0f - b->display_category->display_priority_in_xenotype;
    if (priority_a != priority_b) return compare_floats(priority_a, priority_b);
    const std::string& label_a = a->display_category->label;
    const std::string& label_b = b->display_category->label;
    if (label_a != label_b) return label_a.compare(label_b) < 0 ? -1 : 1;
    return compare_floats(a->display_order_in_category, b->display_order_in_category);
  });
  index_by_def_.assign(genes.size(), -1);
  for (std::size_t i = 0; i < order.size(); ++i) index_by_def_[order[i]->index] = static_cast<int>(i);
}

int GenesInOrder::index_of(const GeneDef& gene) const { return index_by_def_.at(gene.index); }

bool genes_conflict(const GeneDef& a, const GeneDef& b) {
  return &a == &b || share_tag(a.exclusion_tags, b.exclusion_tags);
}

bool gene_overrides(const GenesInOrder& order, const GeneDef& gene, const GeneDef& other, bool is_xenogene,
                    bool other_is_xenogene) {
  if (gene.is_random_chosen() || other.is_random_chosen() || !genes_conflict(gene, other)) return false;
  if (is_xenogene == other_is_xenogene) return order.index_of(gene) <= order.index_of(other);
  return is_xenogene && !other_is_xenogene;
}

bool traits_conflict(const TraitDef& a, const TraitDef& b) {
  if (std::ranges::find(b.conflicting_traits, &a) != b.conflicting_traits.end()) return true;
  if (std::ranges::find(a.conflicting_traits, &b) != a.conflicting_traits.end()) return true;
  return share_tag(a.exclusion_tags, b.exclusion_tags);
}

bool TraitsAndGenes::Trait::suppressed() const {
  if (suppressed_by_trait || suppressed_by_gene != nullptr) return true;
  return source_gene != nullptr && source_gene->overridden() && source_gene->overridden_by->def != source_gene->def;
}

TraitsAndGenes::TraitsAndGenes(const GenesInOrder& order, Pawn& pawn) : order_(order), pawn_(pawn) { write_back(); }

bool TraitsAndGenes::has_trait(const TraitDef& def) const {
  return std::ranges::any_of(traits_, [&](const Trait& trait) { return trait.def == &def && !trait.suppressed(); });
}

void TraitsAndGenes::gain_trait(const TraitDef& def, int degree) {
  // TraitSet.GainTrait without suppressConflicts: an unsuppressed trait of the
  // def turns the gain away, and with none, HasNonSuppressedTrait cannot hold
  // for a trait without a source gene.
  if (has_trait(def)) return;
  traits_.push_back(new_trait(def, degree, nullptr));
  gain_trait_abilities(def, degree);
  write_back();
}

void TraitsAndGenes::gain_trait_abilities(const TraitDef& def, int degree) {
  // TraitSet.GainTrait, after the trait is in: the degree's abilities.
  if (const TraitDegreeData* data = def.data_at_degree(degree)) {
    for (const AbilityDef* ability : data->abilities) combat::gain_ability(pawn_, *ability);
  }
}

void TraitsAndGenes::set_xenotype(const XenotypeDef& xenotype) {
  pawn_.xenotype = &xenotype;
  // Pawn_GeneTracker.ClearXenogenes, last first.
  while (!xenogenes_.empty()) remove_gene(xenogenes_.back());
  for (const GeneDef* gene : xenotype.genes) add_gene(*gene, !xenotype.inheritable);
  write_back();
}

void TraitsAndGenes::add_gene(const GeneDef& def, bool xenogene) {
  if (!xenogene) {
    for (const Gene* gene : endogenes_) {
      if (gene->def == &def) return;
    }
  }
  Gene& gene = gene_storage_.emplace_back();
  gene.def = &def;
  (xenogene ? xenogenes_ : endogenes_).push_back(&gene);
  check_for_overrides();
  // Pawn_GeneTracker.AddGene: the gene's abilities, overridden or not.
  for (const AbilityDef* ability : def.abilities) combat::gain_ability(pawn_, *ability);
  for (const GeneticTraitData& forced : def.forced_traits) gain_gene_trait(new_trait(*forced.def, forced.degree, &gene));
  if (def.passion_mod.has_value()) {
    SkillRecord& skill = skill_record(pawn_, *def.passion_mod->skill);
    gene.passion_pre_add = skill.passion;
    skill.passion = new_passion_for(*def.passion_mod, skill.passion);
  }
  recalculate_suppression();
  // Dropping the primary of a gene that disables violence needs no step: genes
  // are generated before the gear.
  write_back();
}

bool TraitsAndGenes::active(const Gene& gene) const {
  return !gene.overridden() && static_cast<float>(age_biological_years(pawn_)) >= gene.def->min_age_active;
}

bool TraitsAndGenes::is_xenogene(const Gene* gene) const { return std::ranges::find(xenogenes_, gene) != xenogenes_.end(); }

bool TraitsAndGenes::has_non_suppressed_trait(const Trait& trait) const {
  for (const Trait& held : traits_) {
    if (trait.source_gene != nullptr && held.source_gene != nullptr &&
        gene_overrides(order_, *trait.source_gene->def, *held.source_gene->def, is_xenogene(trait.source_gene),
                       is_xenogene(held.source_gene))) {
      continue;
    }
    if (held.def == trait.def && held.degree == trait.degree && !held.suppressed()) return true;
  }
  return false;
}

void TraitsAndGenes::gain_gene_trait(Trait trait) {
  // TraitSet.GainTrait with suppressConflicts.
  if (has_non_suppressed_trait(trait)) return;
  traits_.push_back(trait);
  const std::size_t gained_index = traits_.size() - 1;
  Trait& gained = traits_.back();
  const bool blocked = std::ranges::any_of(traits_, [&](const Trait& other) {
    return &other != &gained && can_suppress(*gained.def, *other.def) && !other.def->can_be_suppressed;
  });
  if (blocked) {
    gained.suppressed_by_trait = true;
  } else {
    for (Trait& other : traits_) {
      if (&other != &gained && can_suppress(*gained.def, *other.def)) other.suppressed_by_trait = true;
    }
  }
  recalculate_suppression();
  gain_trait_abilities(*traits_[gained_index].def, traits_[gained_index].degree);
}

void TraitsAndGenes::remove_trait(std::size_t index) {
  // TraitSet.RemoveTrait(trait, unsuppressConflicts: true). The check is on
  // the def, so a trait that is itself suppressed, with no unsuppressed trait
  // of its def beside it, stays.
  const Trait removed = traits_[index];
  if (!has_trait(*removed.def)) return;
  if (const TraitDegreeData* data = removed.def->data_at_degree(removed.degree)) {
    for (const AbilityDef* ability : data->abilities) combat::remove_ability(pawn_, *ability);
  }
  traits_.erase(traits_.begin() + static_cast<std::ptrdiff_t>(index));
  if (removed.source_gene != nullptr) remove_gene(removed.source_gene);
  for (Trait& held : traits_) {
    if (!held.suppressed()) continue;
    const bool still_suppressed = std::ranges::any_of(traits_, [&](const Trait& other) {
      return &other != &held && (other.source_gene == nullptr || !other.source_gene->overridden()) &&
             can_suppress(*held.def, *other.def);
    });
    if (!still_suppressed) held.suppressed_by_trait = false;
  }
}

void TraitsAndGenes::remove_gene(const Gene* gene) {
  auto xeno = std::ranges::find(xenogenes_, gene);
  if (xeno != xenogenes_.end()) {
    xenogenes_.erase(xeno);
  } else {
    auto endo = std::ranges::find(endogenes_, gene);
    if (endo == endogenes_.end()) return;
    endogenes_.erase(endo);
  }
  check_for_overrides();
  for (const AbilityDef* ability : gene->def->abilities) combat::remove_ability(pawn_, *ability);
  if (!gene->def->forced_traits.empty() || !gene->def->suppressed_traits.empty()) notify_gene_removed(gene);
  if (gene->def->passion_mod.has_value()) {
    SkillRecord& skill = skill_record(pawn_, *gene->def->passion_mod->skill);
    skill.passion = new_passion_for_on_removal(*gene, skill.passion);
  }
}

void TraitsAndGenes::notify_gene_removed(const Gene* gene) {
  // TraitSet.Notify_GeneRemoved: last first, since removing shifts the rest.
  for (std::size_t i = traits_.size(); i-- > 0;) {
    if (i < traits_.size() && traits_[i].source_gene == gene) remove_trait(i);
  }
  recalculate_suppression();
}

void TraitsAndGenes::recalculate_suppression() {
  const std::vector<Gene*> genes = genes_list();
  for (Trait& trait : traits_) {
    if (trait.source_gene != nullptr && trait.source_gene->overridden()) {
      trait.suppressed_by_gene = trait.source_gene->overridden_by;
      continue;
    }
    trait.suppressed_by_gene = nullptr;
    for (const Gene* gene : genes) {
      if (!active(*gene)) continue;
      const bool suppresses = std::ranges::any_of(gene->def->suppressed_traits, [&](const GeneticTraitData& data) {
        return data.def == trait.def && data.degree == trait.degree;
      });
      if (suppresses) {
        trait.suppressed_by_gene = gene;
        break;
      }
    }
  }
}

void TraitsAndGenes::check_for_overrides() {
  const std::vector<Gene*> genes = genes_list();
  for (Gene* gene : genes) {
    if (!gene->def->is_random_chosen()) gene->overridden_by = nullptr;
  }
  for (std::size_t i = 0; i < genes.size(); ++i) {
    if (genes[i]->def->is_random_chosen()) continue;
    for (std::size_t j = i + 1; j < genes.size(); ++j) {
      if (genes[j]->def->is_random_chosen() || !genes_conflict(*genes[i]->def, *genes[j]->def)) continue;
      if (gene_overrides(order_, *genes[i]->def, *genes[j]->def, is_xenogene(genes[i]), is_xenogene(genes[j]))) {
        genes[j]->overridden_by = genes[i];
      } else {
        genes[i]->overridden_by = genes[j];
      }
    }
  }
}

std::vector<TraitsAndGenes::Gene*> TraitsAndGenes::genes_list() const {
  // Pawn_GeneTracker.GenesListForReading: the xenogenes, then the endogenes.
  std::vector<Gene*> genes = xenogenes_;
  genes.insert(genes.end(), endogenes_.begin(), endogenes_.end());
  return genes;
}

void TraitsAndGenes::write_back() const {
  pawn_.traits.clear();
  for (const Trait& trait : traits_) pawn_.traits.push_back(TraitRecord{trait.def, trait.degree, trait.suppressed()});
  pawn_.genes.clear();
  for (const Gene* gene : xenogenes_) pawn_.genes.push_back(GeneRecord{gene->def, true, gene->overridden()});
  for (const Gene* gene : endogenes_) pawn_.genes.push_back(GeneRecord{gene->def, false, gene->overridden()});
  // Gene_Resource.PostAdd: a resource gene (hemogen) starts full; nothing
  // spends it during generation.
  for (GeneRecord& gene : pawn_.genes) health::gene_post_add(gene);
}

}  // namespace rwsim::scenario
