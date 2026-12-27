#include "rwsim/data/thing_defs.hpp"

#include <string_view>

namespace rwsim {

void CompProperties::post_load() {
  struct Entry {
    std::string_view name;
    ThingCompClass comp;
  };
  static constexpr Entry kClasses[] = {
      {"CompAttachBase", ThingCompClass::AttachBase},
      {"CompExplosive", ThingCompClass::Explosive},
      {"CompExplosivePowered", ThingCompClass::ExplosivePowered},
      {"CompApparelReloadable", ThingCompClass::ApparelReloadable},
      {"CompFirefoamPack", ThingCompClass::FirefoamPack},
      {"CompToxPack", ThingCompClass::ToxPack},
      {"CompDisruptorFlarePack", ThingCompClass::DisruptorFlarePack},
      {"CompDisruptorFlare", ThingCompClass::DisruptorFlare},
      {"CompHunterDrone", ThingCompClass::HunterDrone},
      {"CompReleaseGas", ThingCompClass::ReleaseGas},
      {"CompMechCarrier", ThingCompClass::MechCarrier},
      {"CompSpawnLarva", ThingCompClass::SpawnLarva},
      {"CompMechPowerCell", ThingCompClass::MechPowerCell},
      {"CompProjectileInterceptor", ThingCompClass::ProjectileInterceptor},
      {"CompDestroyAfterDelay", ThingCompClass::DestroyAfterDelay},
      {"CompLifespan", ThingCompClass::Lifespan},
      {"CompStunnable", ThingCompClass::Stunnable},
      {"CompTurretGun", ThingCompClass::TurretGun},
      {"CompDevourer", ThingCompClass::Devourer},
      {"CompEquippable", ThingCompClass::Equippable},
  };
  comp = ThingCompClass::Other;
  for (const Entry& entry : kClasses) {
    if (comp_class == entry.name) {
      comp = entry.comp;
      return;
    }
  }
}

}  // namespace rwsim
