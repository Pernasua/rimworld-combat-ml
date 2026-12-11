#pragma once

// The xenotype and gene steps of the pawn generator, with Biotech active:
// PawnGenerator.GetXenotypeForGeneratedPawn, AdjustXenotypeForFactionlessPawn,
// XenotypesAvailableFor and GenerateGenes. The genes themselves (overrides,
// forced traits, passions) are TraitsAndGenes; their stat effects are the
// stats area's.

#include <vector>

#include "rwsim/data/def_fwd.hpp"
#include "rwsim/data/pawn_kind_defs.hpp"

namespace rwsim {
class DataPack;
class Rand;
class World;
struct Faction;
}  // namespace rwsim

namespace rwsim::scenario {

class TraitsAndGenes;
struct PawnGenerationRequest;

// PawnGenerator.XenotypesAvailableFor: the faction's xenotypeSet when the kind
// uses faction xenotypes, then the kind's own, merged in first-seen order
// (AddOrAdjust adds a repeated xenotype's chance to its entry and skips
// Baseliner), then Baseliner with what the others leave of 1 when that is
// positive. faction wins over faction_def, as faction?.def ?? factionDef does.
// Factions carry no ideoligion in the sim, so the primary ideo's meme
// xenotype sets add nothing (no vanilla MemeDef has one).
std::vector<XenotypeChance> xenotypes_available_for(const DataPack& pack, const PawnKindDef& kind,
                                                    const FactionDef* faction_def, const Faction* faction);

// PawnGenerator.GetXenotypeForGeneratedPawn.
const XenotypeDef& get_xenotype_for_generated_pawn(Rand& rand, const DataPack& pack,
                                                   const PawnGenerationRequest& request);

// PawnGenerator.AdjustXenotypeForFactionlessPawn, which TryGenerateNewPawnInternal
// calls for a factionless request that drew Baseliner without a forced
// xenotype. The game's custom xenotype database (the player's saved custom
// xenotypes) is empty in the sim: its Range draw is kept, its branch never
// taken.
const XenotypeDef& adjust_xenotype_for_factionless_pawn(Rand& rand, const DataPack& pack,
                                                        const XenotypeDef& xenotype);

// PawnGenerator.GenerateGenes: a second xenotype by doubleXenotypeChances,
// then the xenotype, the XenogermReplicating hediff by its chance, the forced
// custom xenotype's genes, then the request's forced xenogenes and endogenes.
// The melanin and hair colour genes it adds when the pawn has none are
// cosmetic and skipped.
void generate_genes(Rand& rand, World& world, TraitsAndGenes& story, const XenotypeDef& xenotype,
                    const PawnGenerationRequest& request);

}  // namespace rwsim::scenario
