#include "rwsim/health/hemogen.hpp"

#include <stdexcept>
#include <string_view>

#include "health_internal.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/hediff_defs.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/stat_source.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim::health {
namespace {

constexpr std::string_view kGeneHemogen = "Gene_Hemogen";
constexpr std::string_view kGeneHemogenDrain = "Gene_HemogenDrain";
// Gene_Hemogen.InitialResourceMax.
constexpr float kHemogenInitialResourceMax = 1.0f;

// Pawn.Deathresting: the Deathrest hediff.
bool deathresting(const World& world, const Pawn& pawn) {
  return has_hediff(pawn, detail::HealthDefOf::of(world).deathrest);
}

// IGeneResourceDrain.CanOffset of Gene_Hemogen and Gene_HemogenDrain.
bool can_offset(const World& world, const Pawn& pawn, const GeneRecord& gene) {
  return gene_active(pawn, gene) && !deathresting(world, pawn);
}

// Gene_Resource.Value's setter.
void set_value(GeneRecord& resource, float value) { resource.resource_cur = mathf::clamp(value, 0.0f, resource.resource_max); }

// GeneResourceDrainUtility.OffsetResource with PostResourceOffset for a drain
// gene of the pawn's hemogen: the resource (the first Gene_Hemogen, which is
// what Gene_HemogenDrain.Resource finds) moves, and a resource that falls
// from above 0 to 0 brings HemogenCraving when the pawn has none.
void offset_resource(World& world, Pawn& pawn, float amount) {
  GeneRecord* resource = hemogen_gene(pawn);
  if (resource == nullptr) return;
  const float old_value = resource->resource_cur;
  set_value(*resource, old_value + amount);
  if (old_value > 0.0f && resource->resource_cur <= 0.0f) {
    const HediffDef& craving = world.pack().get<HediffDef>("HemogenCraving");
    if (!has_hediff(pawn, craving)) add_hediff(world, pawn, craving);
  }
}

}  // namespace

bool keeps_resource(const GeneDef& def) { return def.gene_class == kGeneHemogen; }

void gene_post_add(GeneRecord& gene) {
  if (!keeps_resource(*gene.def)) return;
  gene.resource_max = kHemogenInitialResourceMax;
  gene.resource_cur = kHemogenInitialResourceMax;
  gene.resource_target_value = 0.5f;
}

const GeneRecord* hemogen_gene(const Pawn& pawn) {
  for (const GeneRecord& gene : pawn.genes) {
    if (gene.def->gene_class == kGeneHemogen) return &gene;
  }
  return nullptr;
}

GeneRecord* hemogen_gene(Pawn& pawn) {
  return const_cast<GeneRecord*>(hemogen_gene(static_cast<const Pawn&>(pawn)));
}

float hemogen_value(const Pawn& pawn) {
  const GeneRecord* gene = hemogen_gene(pawn);
  return gene != nullptr ? gene->resource_cur : 0.0f;
}

float hemogen_max(const Pawn& pawn) {
  const GeneRecord* gene = hemogen_gene(pawn);
  return gene != nullptr ? gene->resource_max : 0.0f;
}

void offset_hemogen(World& world, Pawn& pawn, float offset, bool apply_stat_factor) {
  if (offset > 0.0f && apply_stat_factor) {
    if (world.stats == nullptr) throw std::logic_error("GeneUtility.OffsetHemogen reads stats through World.stats");
    offset *= world.stats->stat_value(pawn, world.pack().get<StatDef>("HemogenGainFactor"), true);
  }
  for (const GeneRecord& gene : pawn.genes) {
    if (gene.def->gene_class == kGeneHemogenDrain) {
      offset_resource(world, pawn, offset);
      return;
    }
  }
  if (GeneRecord* hemogen = hemogen_gene(pawn)) set_value(*hemogen, hemogen->resource_cur + offset);
}

void gene_tracker_tick_interval(World& world, Pawn& pawn, int delta) {
  // GenesListForReading keeps the xenogenes before the endogenes, and each
  // list ticks from its last gene to its first.
  std::size_t xenogenes = 0;
  while (xenogenes < pawn.genes.size() && pawn.genes[xenogenes].xenogene) ++xenogenes;
  const auto tick_gene = [&](std::size_t index) {
    const GeneRecord& gene = pawn.genes[index];
    const bool drain = gene.def->gene_class == kGeneHemogen || gene.def->gene_class == kGeneHemogenDrain;
    if (!drain || !gene_active(pawn, gene) || !can_offset(world, pawn, gene)) return;
    const float loss_per_day = gene.def->resource_loss_per_day;
    offset_resource(world, pawn, -loss_per_day * static_cast<float>(delta) / 60000.0f);
  };
  for (std::size_t i = xenogenes; i-- > 0;) tick_gene(i);
  for (std::size_t i = pawn.genes.size(); i-- > xenogenes;) tick_gene(i);
}

}  // namespace rwsim::health
