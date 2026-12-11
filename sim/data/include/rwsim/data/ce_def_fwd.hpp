#pragma once

// The def types the Combat Extended overlay pack registers after the vanilla ones.
//
// RWSIM_CE_PACK_DEF_TYPES(X) expands X(Type) once per Combat Extended def type
// the simulator binds, in the order the loader creates, binds and resolves them
// after RWSIM_PACK_DEF_TYPES (data/def_fwd.hpp). tools/defs/ce_pack.py reads
// this list: the overlay's "defs" carries these types after the vanilla ones,
// and the defs of Combat Extended's other def types are counted in its
// "skipped_def_types" (docs/data-pack.md). Combat Extended's ThingDef subclasses
// (AmmoDef, the laser beams) live in the ThingDef list. The structs are in
// data/ce_defs.hpp.

#include "rwsim/data/def_fwd.hpp"

#define RWSIM_CE_PACK_DEF_TYPES(X) \
  X(AmmoCategoryDef)               \
  X(AmmoSetDef)                    \
  X(BipodCategoryDef)              \
  X(BodyShapeDef)                  \
  X(GameSetupStepDef)

// Every def type the loader registers: the vanilla ones, then Combat Extended's.
// A vanilla pack leaves Combat Extended's registries empty.
#define RWSIM_REGISTERED_DEF_TYPES(X) \
  RWSIM_PACK_DEF_TYPES(X)             \
  RWSIM_CE_PACK_DEF_TYPES(X)

namespace rwsim {

#define RWSIM_DECLARE_CE_DEF(T) struct T;
RWSIM_CE_PACK_DEF_TYPES(RWSIM_DECLARE_CE_DEF)
#undef RWSIM_DECLARE_CE_DEF

// The own fields of Combat Extended's subclasses of classes the simulator binds
// by value, which those classes hold when the XML's Class names the subclass
// (FieldBinder::subclass): ThingDef's AmmoDef, VerbProperties' VerbPropertiesCE,
// Tool's ToolCE, ProjectileProperties' ProjectilePropertiesCE and
// GasProperties' GasPropertiesCE.
struct AmmoDef;
struct VerbPropertiesCE;
struct ToolCE;
struct ProjectilePropertiesCE;
struct GasPropertiesCE;

}  // namespace rwsim
