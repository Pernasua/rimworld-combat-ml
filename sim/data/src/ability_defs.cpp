#include "rwsim/data/ability_defs.hpp"

#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>

namespace rwsim {

void AbilityCompProperties::post_load() {
  struct Entry {
    std::string_view name;
    AbilityCompClass comp;
  };
  static constexpr Entry kClasses[] = {
      {"CompAbilityEffect_Stun", AbilityCompClass::Stun},
      {"CompAbilityEffect_GiveHediff", AbilityCompClass::GiveHediff},
      {"CompAbilityEffect_GiveHediffPsychic", AbilityCompClass::GiveHediff},
      {"CompAbilityEffect_GiveMentalState", AbilityCompClass::GiveMentalState},
      {"CompAbilityEffect_Teleport", AbilityCompClass::Teleport},
      {"CompAbilityEffect_ForceJob", AbilityCompClass::ForceJob},
      {"CompAbilityEffect_Wallraise", AbilityCompClass::Wallraise},
      {"CompAbilityEffect_Smokepop", AbilityCompClass::Smokepop},
      {"CompAbilityEffect_Spawn", AbilityCompClass::Spawn},
      {"CompAbilityEffect_Flashstorm", AbilityCompClass::Flashstorm},
      {"CompAbilityEffect_FleckOnTarget", AbilityCompClass::FleckOnTarget},
      {"CompAbilityEffect_EffecterOnTarget", AbilityCompClass::EffecterOnTarget},
      {"CompAbilityEffect_LaunchProjectile", AbilityCompClass::LaunchProjectile},
      {"CompAbilityEffect_SprayLiquid", AbilityCompClass::SprayLiquid},
      {"CompAbilityEffect_FireSpew", AbilityCompClass::FireSpew},
      {"CompAbilityEffect_FireBurst", AbilityCompClass::FireBurst},
      {"CompAbilityEffect_ConsumeLeap", AbilityCompClass::ConsumeLeap},
      {"CompAbilityEffect_AnimalRoar", AbilityCompClass::AnimalRoar},
      {"CompAbilityEffect_RequiresTrainable", AbilityCompClass::RequiresTrainable},
      {"CompAbilityEffect_OnlyTargetHostiles", AbilityCompClass::OnlyTargetHostiles},
      {"CompAbilityEffect_EffecterOnCaster", AbilityCompClass::EffecterOnCaster},
      {"CompAbilityEffect_Explosion", AbilityCompClass::Explosion},
      {"CompAbilityEffect_ExplosionCE", AbilityCompClass::Explosion},
      {"CompAbilityEffect_ResurrectMech", AbilityCompClass::ResurrectMech},
      {"CompAbilityEffect_HemogenCost", AbilityCompClass::HemogenCost},
      {"CompAbilityEffect_Burner", AbilityCompClass::Burner},
      {"CompAbilityEffect_Coagulate", AbilityCompClass::Coagulate},
      {"CompAbility_RequiresCapacity", AbilityCompClass::RequiresCapacity},
  };
  comp = AbilityCompClass::Other;
  for (const Entry& entry : kClasses) {
    if (comp_class == entry.name) {
      comp = entry.comp;
      return;
    }
  }
}

float AbilityDef::stat_base(std::string_view stat_def_name, float default_value) const {
  // StatUtility.GetStatValueFromList: the first entry for the stat.
  for (const StatModifier& modifier : stat_bases) {
    if (modifier.stat != nullptr && modifier.stat->def_name == stat_def_name) return modifier.value;
  }
  return default_value;
}

bool AbilityDef::has_area_of_effect() const { return effect_radius() > std::numeric_limits<float>::denorm_min(); }

bool AbilityDef::any_comp_overrides_psyfocus_cost() const {
  for (const Poly<AbilityCompProperties>& comp : comps) {
    if (comp != nullptr && comp->overrides_psyfocus_cost()) return true;
  }
  return false;
}

const VerbProperties& AbilityDef::verb() const {
  if (!verb_properties.has_value()) throw std::logic_error("AbilityDef " + def_name + " has no verbProperties");
  return *verb_properties;
}

}  // namespace rwsim
