#pragma once

// Forward declarations of the def types the pack loader registers.
//
// RWSIM_PACK_DEF_TYPES(X) expands X(Type) once per registered def type, in the
// order the loader creates, binds and resolves them. The pack's "defs" object is
// keyed by these names; a def type missing from the list is skipped and named in
// the load report. Adding a def type: declare it here, define it in its header
// and include that header from data_pack.cpp.

#define RWSIM_PACK_DEF_TYPES(X) \
  X(ClamorDef)                  \
  X(StatCategoryDef)            \
  X(StatDef)                    \
  X(PawnCapacityDef)            \
  X(BodyPartTagDef)             \
  X(BodyPartGroupDef)           \
  X(BodyPartDef)                \
  X(BodyDef)                    \
  X(DamageArmorCategoryDef)     \
  X(DamageDef)                  \
  X(AbilityCategoryDef)         \
  X(AbilityGroupDef)            \
  X(AbilityDef)                 \
  X(HediffDef)                  \
  X(HediffGiverSetDef)          \
  X(ChemicalDef)                \
  X(ApparelLayerDef)            \
  X(StuffCategoryDef)           \
  X(ToolCapacityDef)            \
  X(ManeuverDef)                \
  X(SkillDef)                   \
  X(WorkTypeDef)                \
  X(LifeStageDef)               \
  X(TraitDef)                   \
  X(BackstoryDef)               \
  X(GeneCategoryDef)            \
  X(GeneDef)                    \
  X(XenotypeDef)                \
  X(FleshTypeDef)               \
  X(ThingCategoryDef)           \
  X(RecipeDef)                  \
  X(ThingDef)                   \
  X(TerrainDef)                 \
  X(RoofDef)                    \
  X(WeatherDef)                 \
  X(MutantDef)                  \
  X(PawnKindDef)                \
  X(PawnGroupKindDef)           \
  X(BossDef)                    \
  X(FactionDef)                 \
  X(JobDef)                     \
  X(DutyDef)                    \
  X(ThinkTreeDef)               \
  X(MentalStateDef)             \
  X(MentalBreakDef)             \
  X(NeedDef)                    \
  X(ExpectationDef)             \
  X(ThoughtDef)                 \
  X(DifficultyDef)              \
  X(PathGridDef)                \
  X(InventoryStockGroupDef)     \
  X(RoyalTitleDef)

namespace rwsim {

struct Def;
#define RWSIM_DECLARE_DEF(T) struct T;
RWSIM_PACK_DEF_TYPES(RWSIM_DECLARE_DEF)
#undef RWSIM_DECLARE_DEF

class DataPack;

}  // namespace rwsim
