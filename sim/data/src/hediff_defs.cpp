#include "rwsim/data/hediff_defs.hpp"

#include <string>
#include <string_view>

namespace rwsim {

std::string HediffCompProperties::comp_class_name() const {
  constexpr std::string_view kPropsPrefix = "HediffCompProperties_";
  if (comp_class.empty() && class_name.starts_with(kPropsPrefix)) {
    return "HediffComp_" + class_name.substr(kPropsPrefix.size());
  }
  return comp_class;
}

void HediffCompProperties::post_load() {
  struct Entry {
    std::string_view name;
    HediffCompClass comp;
  };
  static constexpr Entry kClasses[] = {
      {"HediffComp_TendDuration", HediffCompClass::TendDuration},
      {"HediffComp_GetsPermanent", HediffCompClass::GetsPermanent},
      {"HediffComp_Disappears", HediffCompClass::Disappears},
      {"HediffComp_DisappearsDisableable", HediffCompClass::DisappearsDisableable},
      {"HediffComp_DisappearsAndKills", HediffCompClass::DisappearsDisableable},
      {"HediffComp_DisappearsAndKills_Shambler", HediffCompClass::DisappearsDisableable},
      {"HediffComp_SeverityPerSecond", HediffCompClass::SeverityPerSecond},
      {"HediffComp_DisappearsPausable_LethalInjuries", HediffCompClass::DisappearsPausableLethalInjuries},
      {"HediffComp_DisappearsOnDeath", HediffCompClass::DisappearsOnDeath},
      {"HediffComp_SeverityPerDay", HediffCompClass::SeverityPerDay},
      {"HediffComp_ReactOnDamage", HediffCompClass::ReactOnDamage},
      {"HediffComp_DissolveGearOnDeath", HediffCompClass::DissolveGearOnDeath},
      {"HediffComp_HealPermanentWounds", HediffCompClass::HealPermanentWounds},
      {"HediffComp_Immunizable", HediffCompClass::Immunizable},
      {"HediffComp_ImmunizableToxic", HediffCompClass::ImmunizableToxic},
      {"HediffComp_Infecter", HediffCompClass::Infecter},
      {"HediffComp_GrowthMode", HediffCompClass::GrowthMode},
      {"HediffComp_SkillDecay", HediffCompClass::SkillDecay},
      {"HediffComp_VerbGiver", HediffCompClass::VerbGiver},
      {"HediffComp_Discoverable", HediffCompClass::Discoverable},
      {"HediffComp_SurgeryInspectable", HediffCompClass::SurgeryInspectable},
      {"HediffComp_DrugEffectFactor", HediffCompClass::DrugEffectFactor},
      {"HediffComp_Effecter", HediffCompClass::Effecter},
      {"HediffComp_FleshbeastEmerge", HediffCompClass::FleshbeastEmerge},
      {"HediffComp_MessageAfterTicks", HediffCompClass::MessageAfterTicks},
      {"HediffComp_PsychicHarmonizer", HediffCompClass::PsychicHarmonizer},
      {"HediffComp_ThoughtSetter", HediffCompClass::ThoughtSetter},
      {"HediffComp_RecoveryThought", HediffCompClass::RecoveryThought},
      {"HediffComp_LetterOnDeath", HediffCompClass::LetterOnDeath},
      {"HediffComp_MessageAboveSeverity", HediffCompClass::MessageAboveSeverity},
      {"HediffComp_MessageOnRemoval", HediffCompClass::MessageOnRemoval},
      {"HediffComp_MessageStageIncreased", HediffCompClass::MessageStageIncreased},
      {"HediffComp_AttachPoints", HediffCompClass::AttachPoints},
      {"HediffComp_SeverityFromEntropy", HediffCompClass::SeverityFromEntropy},
      {"HediffComp_Invisibility", HediffCompClass::Invisibility},
      {"HediffComp_Disorientation", HediffCompClass::Disorientation},
      {"HediffComp_SeverityFromHemogen", HediffCompClass::SeverityFromHemogen},
      {"HediffComp_VacuumExposure", HediffCompClass::VacuumExposure},
      {"HediffComp_SeverityFromGasDensityDirect", HediffCompClass::SeverityFromGasDensityDirect},
      {"HediffComp_Stabilize", HediffCompClass::Stabilize},
      {"HediffComp_InfecterCE", HediffCompClass::InfecterCE},
      {"HediffComp_Beanbag", HediffCompClass::Beanbag},
      {"HediffComp_Venom", HediffCompClass::Venom},
      {"HediffComp_FleshOnly", HediffCompClass::FleshOnly},
      {"HediffComp_Prometheum", HediffCompClass::Prometheum},
  };
  const std::string name = comp_class_name();
  comp = HediffCompClass::Other;
  for (const Entry& entry : kClasses) {
    if (name == entry.name) {
      comp = entry.comp;
      return;
    }
  }
}

}  // namespace rwsim
