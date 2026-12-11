#include "rwsim/stats/traits.hpp"

#include <stdexcept>
#include <string>

#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/stat_defs.hpp"
#include "rwsim/world/pawn.hpp"

namespace rwsim::stats {

namespace {

// Trait.CurrentData.
const TraitDegreeData& current_data(const TraitRecord& trait) {
  const TraitDegreeData* data = trait.def->data_at_degree(trait.degree);
  if (data == nullptr) throw std::logic_error("trait " + trait.def->def_name + " has no degree data");
  return *data;
}

}  // namespace

float trait_offset_of_stat(const TraitRecord& trait, const StatDef& stat) {
  if (trait.suppressed) return 0.0f;
  float num = 0.0f;
  for (const StatModifier& modifier : current_data(trait).stat_offsets) {
    if (modifier.stat == &stat) num += modifier.value;
  }
  return num;
}

float trait_multiplier_of_stat(const TraitRecord& trait, const StatDef& stat) {
  if (trait.suppressed) return 1.0f;
  float num = 1.0f;
  for (const StatModifier& modifier : current_data(trait).stat_factors) {
    if (modifier.stat == &stat) num *= modifier.value;
  }
  return num;
}

}  // namespace rwsim::stats
