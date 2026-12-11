#pragma once

// RimWorld.SkillRecord reads for the skill-dependent stats and pawn
// generation: the level with aptitudes, the TotallyDisabled check and the
// disabled work types it reads.
//
// The game gives every humanlike pawn a SkillRecord of every SkillDef
// (Pawn_SkillTracker's constructor), so a pawn the sim built without a record
// of some skill reads that skill as a fresh record would: level 0, with the
// pawn's aptitudes and disabled work tags.

#include "rwsim/data/common_enums.hpp"
#include "rwsim/data/def_fwd.hpp"

namespace rwsim {
class DataPack;
struct Pawn;
}

namespace rwsim::stats {

// Pawn.skills != null: PawnComponentsUtility.CreateInitialComponents gives
// the skill tracker to humanlike races only.
bool has_skills(const Pawn& pawn);

// SkillRecord.Aptitude: the active genes' aptitudes for the skill (Biotech),
// plus those of the unsuppressed traits at their degree and of every hediff
// (Anomaly). The game caches the sum and dirties it whenever genes, traits or
// hediffs change, so recomputing it on each read gives the same value.
int aptitude(const Pawn& pawn, const SkillDef& skill);

// Pawn.WorkTypeIsDisabled, and with permanent_only the membership test of
// Pawn.GetDisabledWorkTypes(permanentOnly: true): the backstories (not for a
// slave) and the unsuppressed traits, then unless permanent_only the hediff
// stages, the active genes, slavery (WorkTypeDef.disabledForSlaves) and the
// race's lifeStageWorkSettings. Mutants, colony mechanoids, royal titles,
// ideoligion roles and quest parts are deferred (docs/ARCHITECTURE.md
// "Stats").
bool work_type_disabled(const Pawn& pawn, const WorkTypeDef& work_type, bool permanent_only = false);

// SkillDef.IsDisabled: disabled when the tags include one of the skill's
// disablingWorkTags; otherwise, unless neverDisabledBasedOnWorkTypes, when
// some WorkTypeDef lists the skill as relevant and the pawn has every such
// work type disabled (Pawn.GetDisabledWorkTypes(permanentOnly)). The game
// passes the tags explicitly: PawnGenerator.GenerateTraitsFor uses
// Pawn_StoryTracker.DisabledWorkTagsBackstoryTraitsAndGenes.
bool skill_disabled_by(const DataPack& pack, const SkillDef& skill, WorkTags disabled_tags, const Pawn& pawn,
                       bool permanent_only);

// SkillRecord.TotallyDisabled: SkillDef.IsDisabled over the pawn's
// CombinedDisabledWorkTags and disabled work types. Once the tags leave the
// skill enabled, a skill that the work types may disable is disabled when
// some WorkTypeDef lists it as relevant and every such work type is disabled.
// PermanentlyDisabled tests a subset of the same work types, so it never adds
// to this. The game caches both and clears them whenever the disabled work
// types change (Pawn.Notify_DisabledWorkTypesChanged), so recomputing them on
// each read gives the same value.
bool skill_totally_disabled(const DataPack& pack, const Pawn& pawn, const SkillDef& skill);

// SkillRecord.PermanentlyDisabled: SkillDef.IsDisabled over the
// CombinedDisabledWorkTags and the permanently disabled work types.
bool skill_permanently_disabled(const DataPack& pack, const Pawn& pawn, const SkillDef& skill);

// SkillRecord.GetLevel(includeAptitudes): 0 for a totally disabled skill,
// otherwise the level plus the aptitude, clamped to 0..20.
int skill_level(const DataPack& pack, const Pawn& pawn, const SkillDef& skill, bool include_aptitudes = true);

}  // namespace rwsim::stats
