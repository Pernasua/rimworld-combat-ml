#include "rwsim/world/fire_modes.hpp"

#include <stdexcept>

#include "rwsim/data/thing_defs.hpp"

namespace rwsim {

namespace {

const CompProperties_FireModes& fire_modes_props(const ThingDef& def) {
  const auto* props = def.comp_properties<CompProperties_FireModes>();
  if (props == nullptr) throw std::logic_error(def.def_name + " has no CompProperties_FireModes");
  return *props;
}

// CompEquippable.PrimaryVerb's properties: the first primary verb. A weapon
// with fire modes shoots through one of its def's verbs.
const VerbProperties& primary_verb_props(const ThingDef& def) {
  for (const VerbProperties& verb : def.verbs) {
    if (verb.is_primary) return verb;
  }
  throw std::logic_error(def.def_name + " has CompFireModes but no primary verb in its verbs");
}

}  // namespace

std::vector<FireMode> available_fire_modes(const ThingDef& def) {
  const CompProperties_FireModes& props = fire_modes_props(def);
  const int burst_shot_count = primary_verb_props(def).burst_shot_count;
  std::vector<FireMode> modes;
  if (burst_shot_count > 1 || props.no_single_shot) modes.push_back(FireMode::AutoFire);
  if (props.aimed_burst_shot_count > 1 && props.aimed_burst_shot_count < burst_shot_count) {
    modes.push_back(FireMode::BurstFire);
  }
  if (!props.no_single_shot) modes.push_back(FireMode::SingleFire);
  return modes;
}

std::vector<AimMode> available_aim_modes(const ThingDef& def) {
  const CompProperties_FireModes& props = fire_modes_props(def);
  std::vector<AimMode> modes{AimMode::AimedShot};
  if (!props.no_snapshot) {
    modes.push_back(AimMode::Snapshot);
    modes.push_back(AimMode::SuppressFire);
  }
  return modes;
}

FireModesState make_fire_modes_state(const ThingDef& def) {
  FireModesState state;
  const std::vector<FireMode> fire_modes = available_fire_modes(def);
  if (!fire_modes.empty()) state.current_fire_mode = fire_modes.front();
  state.current_aim_mode = fire_modes_props(def).ai_aim_mode;
  return state;
}

}  // namespace rwsim
