#pragma once

// RimWorld.TraitSet and RimWorld.Pawn_GeneTracker as PawnGenerator drives them
// while it builds a humanlike. Genes that conflict override one another, a
// gene's forced traits remember the gene, and traits are suppressed by the
// forced traits that conflict with them and by genes. The pawn keeps only the
// outcome (Pawn::traits, Pawn::genes, Pawn::xenotype), which is written after
// every change so the stats and work-tag readers see the state the game's
// would. Gene.PostAdd, the gene and trait abilities, and the cosmetic choices
// of Pawn_GeneTracker.Notify_GenesChanged are deferred (docs/ARCHITECTURE.md
// "Scenario").

#include <cstddef>
#include <deque>
#include <optional>
#include <vector>

#include "rwsim/data/common_enums.hpp"
#include "rwsim/data/def_fwd.hpp"

namespace rwsim {

class DataPack;
struct Pawn;

namespace scenario {

// GeneUtility.GenesInOrder: every GeneDef but the melanin genes, in database
// order sorted by List.Sort (unstable) on the display category's priority
// (highest first), the category label and the order within the category.
class GenesInOrder {
 public:
  explicit GenesInOrder(const DataPack& pack);

  // List.IndexOf: -1 for a gene the list leaves out.
  int index_of(const GeneDef& gene) const;

 private:
  std::vector<int> index_by_def_;
};

// GeneDef.ConflictsWith: the same gene, or a shared exclusion tag.
bool genes_conflict(const GeneDef& a, const GeneDef& b);

// GeneUtility.Overrides: a gene never overrides or is overridden when either
// is chosen at random or they do not conflict; a xenogene overrides an
// endogene, and between two of the same kind the one earlier in GenesInOrder
// (or the same position) wins.
bool gene_overrides(const GenesInOrder& order, const GeneDef& gene, const GeneDef& other, bool is_xenogene,
                    bool other_is_xenogene);

// TraitDef.ConflictsWith: either lists the other, or they share an exclusion tag.
bool traits_conflict(const TraitDef& a, const TraitDef& b);

class TraitsAndGenes {
 public:
  // Verse.Gene. Genes stay allocated after removal, since a removed trait's
  // source or a trait's suppressor can still name them.
  struct Gene {
    const GeneDef* def = nullptr;
    const Gene* overridden_by = nullptr;     // Gene.overriddenByGene
    std::optional<Passion> passion_pre_add;  // Gene.passionPreAdd

    bool overridden() const { return overridden_by != nullptr; }
  };

  // RimWorld.Trait.
  struct Trait {
    const TraitDef* def = nullptr;
    int degree = 0;
    const Gene* source_gene = nullptr;
    bool suppressed_by_trait = false;
    const Gene* suppressed_by_gene = nullptr;

    // Trait.Suppressed.
    bool suppressed() const;
  };

  // Starts with no traits and no genes, and so clears the pawn's records.
  TraitsAndGenes(const GenesInOrder& order, Pawn& pawn);
  TraitsAndGenes(const TraitsAndGenes&) = delete;
  TraitsAndGenes& operator=(const TraitsAndGenes&) = delete;

  // The pawn whose Pawn::traits and Pawn::genes this state writes. The
  // generator's other steps (hediffs, skills) change the rest of it through
  // the mutable overload; its traits and genes are this state's alone.
  const Pawn& pawn() const { return pawn_; }
  Pawn& pawn() { return pawn_; }

  // TraitSet.allTraits, in the order the traits were gained.
  const std::vector<Trait>& traits() const { return traits_; }

  // TraitSet.HasTrait(TraitDef): some unsuppressed trait of the def.
  bool has_trait(const TraitDef& def) const;

  // TraitSet.GainTrait(new Trait(def, degree)): nothing happens when the pawn
  // already has the trait unsuppressed.
  void gain_trait(const TraitDef& def, int degree);
  // TraitSet.GainTrait's last step: the degree's abilities (Pawn_AbilityTracker.GainAbility).
  void gain_trait_abilities(const TraitDef& def, int degree);

  // Pawn_GeneTracker.SetXenotype: the xenogenes are replaced by the
  // xenotype's genes, which are endogenes when the xenotype is inheritable.
  void set_xenotype(const XenotypeDef& xenotype);

  // Pawn_GeneTracker.AddGene(GeneDef, bool). An endogene the pawn already
  // carries is not added again.
  void add_gene(const GeneDef& def, bool xenogene);

 private:
  bool active(const Gene& gene) const;
  bool is_xenogene(const Gene* gene) const;
  bool has_non_suppressed_trait(const Trait& trait) const;
  void gain_gene_trait(Trait trait);
  void remove_trait(std::size_t index);
  void remove_gene(const Gene* gene);
  void notify_gene_removed(const Gene* gene);
  void recalculate_suppression();
  void check_for_overrides();
  std::vector<Gene*> genes_list() const;
  void write_back() const;

  const GenesInOrder& order_;
  Pawn& pawn_;
  std::deque<Gene> gene_storage_;
  std::vector<Gene*> xenogenes_;
  std::vector<Gene*> endogenes_;
  std::vector<Trait> traits_;
};

}  // namespace scenario
}  // namespace rwsim
