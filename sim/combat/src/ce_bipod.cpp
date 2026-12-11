// Combat Extended's bipods: CombatExtended.BipodComp and the verb properties
// it assigns (combat/ce_bipod.hpp).

#include "rwsim/combat/ce_bipod.hpp"

#include <stdexcept>
#include <string>

#include "ce_internal.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/ce_comp_properties.hpp"
#include "rwsim/data/ce_defs.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/job_defs.hpp"
#include "rwsim/data/stat_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/data/verb_properties.hpp"
#include "rwsim/stats/stat_def_of.hpp"
#include "rwsim/world/listener.hpp"
#include "rwsim/world/stat_source.hpp"

namespace rwsim::combat::ce {

namespace {

BipodState& bipod_state_of(Thing& weapon) {
  if (!weapon.bipod.has_value()) throw std::logic_error(describe(weapon) + " has no BipodComp");
  return *weapon.bipod;
}

const CompProperties_BipodComp& props_of(const Thing& weapon) {
  const CompProperties_BipodComp* props = bipod_props(weapon);
  if (props == nullptr) throw std::logic_error(describe(weapon) + " has no BipodComp");
  return *props;
}

// CompEquippable.PrimaryVerb's properties in the def: the first verb with
// isPrimary (a gun's own verbs come before its tools').
const VerbProperties& primary_verb_props(const Thing& weapon) {
  for (const VerbProperties& verb : weapon.def->verbs) {
    if (verb.is_primary) return verb;
  }
  throw std::logic_error(describe(weapon) + " has a BipodComp but no primary verb");
}

// BipodComp.ResetVerbProps: a clone of the def's VerbPropertiesCE.
void reset_verb_props(Thing& weapon) { bipod_state_of(weapon).verb_props_changed = false; }

// BipodComp.CopyVerbPropsFromThing: the primary verb's current properties.
void current_props(const Thing& weapon, float& range, float& recoil_amount, float& warmup_time) {
  const BipodState& state = *weapon.bipod;
  if (state.verb_props_changed) {
    range = state.range;
    recoil_amount = state.recoil_amount;
    warmup_time = state.warmup_time;
    return;
  }
  const VerbProperties& props = primary_verb_props(weapon);
  if (props.ce == nullptr) throw std::logic_error(describe(weapon) + "'s primary verb has no VerbPropertiesCE");
  range = props.range;
  recoil_amount = props.ce->recoil_amount;
  warmup_time = props.warmup_time;
}

void assign(Thing& weapon, float range, float recoil_amount, float warmup_time) {
  BipodState& state = bipod_state_of(weapon);
  state.verb_props_changed = true;
  state.range = range;
  state.recoil_amount = recoil_amount;
  state.warmup_time = warmup_time;
}

}  // namespace

const CompProperties_BipodComp* bipod_props(const Thing& weapon) {
  return weapon.bipod.has_value() ? weapon.def->comp_properties<CompProperties_BipodComp>() : nullptr;
}

bool should_set_up(const Thing& weapon, const Pawn& holder) {
  const BipodState& state = *weapon.bipod;
  // Settings.AutoSetUp is on by default.
  if (state.has_comp_fire_mode) {
    const CompProperties_BipodComp& props = props_of(weapon);
    if (props.cat_def == nullptr) throw std::logic_error(describe(weapon) + "'s BipodComp has no catDef");
    const AimMode aim = weapon.fire_modes->current_aim_mode;
    const bool mode =
        aim == props.cat_def->autoset_mode || (!props.cat_def->use_auto_set_mode && aim != AimMode::Snapshot);
    // PawnUtility.IsCarryingPawn.
    const bool carrying_pawn = holder.carried != nullptr && holder.carried->kind == ThingKind::Pawn;
    return mode && !state.is_set_up_rn && !carrying_pawn;
  }
  return state.should_set_up_int && !state.is_set_up_rn;
}

void set_up_start(World& world, Thing& weapon, Pawn* caster) {
  if (caster == nullptr || !caster->drafted) return;
  BipodState& state = bipod_state_of(weapon);
  --state.starts;
  if (state.starts != 0) return;
  const JobDef* job = cur_job_def(*caster);
  const bool moving_now = caster->pather.moving && !caster->pather.cached_will_collide_next_cell;
  if (job != nullptr && job->mod_extension<JobDefBipodCancelExtension>() != nullptr && !moving_now &&
      should_set_up(weapon, *caster)) {
    if (world.listener != nullptr) world.listener->ce_start_set_up_bipod_job(world, *caster, weapon);
  }
  // The job just started may have moved the pawn's pather.
  if (caster->pather.moving && !caster->pather.cached_will_collide_next_cell) set_up_invert(weapon);
  state.starts = 5;
}

void set_up_end(Thing& weapon) {
  const CompProperties_BipodComp& props = props_of(weapon);
  float range = 0.0f;
  float recoil_amount = 0.0f;
  float warmup_time = 0.0f;
  current_props(weapon, range, recoil_amount, warmup_time);
  range += static_cast<float>(props.additionalrange);
  recoil_amount *= props.recoil_multon;
  warmup_time *= props.warmup_mult;
  bipod_state_of(weapon).is_set_up_rn = true;
  assign(weapon, range, recoil_amount, warmup_time);
}

void set_up_invert(Thing& weapon) {
  const CompProperties_BipodComp& props = props_of(weapon);
  reset_verb_props(weapon);
  bipod_state_of(weapon).is_set_up_rn = false;
  float range = 0.0f;
  float recoil_amount = 0.0f;
  float warmup_time = 0.0f;
  current_props(weapon, range, recoil_amount, warmup_time);
  recoil_amount *= props.recoil_multoff;
  warmup_time *= props.warmup_penalty;
  assign(weapon, range, recoil_amount, warmup_time);
}

void bipod_post_spawn_setup(Thing& weapon) {
  // compFireMode = parent.TryGetComp<CompFireModes>().
  bipod_state_of(weapon).has_comp_fire_mode = weapon.fire_modes.has_value();
  set_up_invert(weapon);
}

void bipod_post_load_init(Thing& weapon) {
  BipodState& state = bipod_state_of(weapon);
  state.has_comp_fire_mode = weapon.fire_modes.has_value();
  // Settings.bipodMechanics is on; without its CompFireModes the comp keeps
  // its properties.
  if (!state.has_comp_fire_mode) return;
  if (!state.is_set_up_rn) {
    set_up_invert(weapon);
    return;
  }
  // BipodComp.SetupFromLoad: the current properties with the set up's and
  // the folded changes together.
  const CompProperties_BipodComp& props = props_of(weapon);
  float range = 0.0f;
  float recoil_amount = 0.0f;
  float warmup_time = 0.0f;
  current_props(weapon, range, recoil_amount, warmup_time);
  range += static_cast<float>(props.additionalrange);
  recoil_amount *= props.recoil_multon * props.recoil_multoff;
  warmup_time *= props.warmup_mult * props.warmup_penalty;
  assign(weapon, range, recoil_amount, warmup_time);
}

void bipod_notify_unequipped(Thing& weapon) {
  bipod_state_of(weapon).is_set_up_rn = false;
  reset_verb_props(weapon);
}

int set_up_ticks(const World& world, const Pawn& pawn, const Thing& weapon) {
  const CompProperties_BipodComp& props = props_of(weapon);
  float pawn_skill =
      world.stats->stat_value(pawn, stats::StatDefOf::of(world.pack()).shooting_accuracy_pawn, true) * 0.5f;
  if (pawn_skill == 0.0f) pawn_skill = 0.25f;
  return mathf::clamp(static_cast<int>(static_cast<float>(props.ticks_to_set_up) / pawn_skill), 1,
                      props.ticks_to_set_up * 3);
}

void deploy_bipod(Thing& weapon) { bipod_state_of(weapon).should_set_up_int = true; }

void close_bipod(Thing& weapon) {
  BipodState& state = bipod_state_of(weapon);
  state.should_set_up_int = false;
  state.is_set_up_rn = false;
  set_up_invert(weapon);
}

// ---- The verb properties BipodComp assigns (ce_internal.hpp) ---------------------------------

namespace {

// The bipod of the verb's gun when the verb is the gun's primary one, whose
// properties BipodComp.AssignVerbProps replaces.
const BipodState* assigned_bipod(const detail::VerbDefinition& definition) {
  const Thing* equipment = definition.equipment;
  if (equipment == nullptr || !equipment->bipod.has_value() || !equipment->bipod->verb_props_changed) return nullptr;
  if (&primary_verb_props(*equipment) != definition.properties) return nullptr;
  return &*equipment->bipod;
}

}  // namespace

float verb_props_range(const detail::VerbDefinition& definition) {
  const BipodState* bipod = assigned_bipod(definition);
  return bipod != nullptr ? bipod->range : definition.properties->range;
}

float verb_props_warmup_time(const detail::VerbDefinition& definition) {
  const BipodState* bipod = assigned_bipod(definition);
  return bipod != nullptr ? bipod->warmup_time : definition.properties->warmup_time;
}

float verb_props_recoil_amount(const detail::VerbDefinition& definition) {
  const BipodState* bipod = assigned_bipod(definition);
  if (bipod != nullptr) return bipod->recoil_amount;
  if (definition.properties->ce == nullptr) {
    throw std::logic_error(definition.properties->verb_class + " has no VerbPropertiesCE");
  }
  return definition.properties->ce->recoil_amount;
}

}  // namespace rwsim::combat::ce
