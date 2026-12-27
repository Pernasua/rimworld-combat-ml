#pragma once

// Verse.CompProperties, the base of the comp properties family (the vanilla
// subclasses are in data/thing_defs.hpp, Combat Extended's in
// data/ce_comp_properties.hpp, and PolyClasses<CompProperties> in
// thing_defs.hpp lists them all), and Verse.ThingDefCountClass, which both
// comps and defs hold.

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include "rwsim/data/common_enums.hpp"
#include "rwsim/data/def.hpp"

namespace rwsim {

// The ThingComp classes whose CompTick and PostDestroy the combat area runs,
// named by CompProperties.compClass; Other for every other class.
enum class ThingCompClass : std::uint8_t {
  Other,
  AttachBase,
  Explosive,
  ExplosivePowered,
  ApparelReloadable,
  // Verse.CompAIUsablePack's subclasses.
  FirefoamPack,
  ToxPack,
  DisruptorFlarePack,
  // RimWorld.CompDisruptorFlare, the burning disruptor flare.
  DisruptorFlare,
  // RimWorld.CompHunterDrone and RimWorld.CompReleaseGas.
  HunterDrone,
  ReleaseGas,
  MechCarrier,
  SpawnLarva,
  MechPowerCell,
  ProjectileInterceptor,
  DestroyAfterDelay,
  Lifespan,
  Stunnable,
  Equippable,
  TurretGun,
  Devourer,
};

// Verse.CompProperties. The subclasses in PolyClasses<CompProperties> are the
// ones the simulator reads; any other Class attribute binds as the base and is
// counted in BindReport::unknown_classes.
struct CompProperties : PolyBase {
  static constexpr std::string_view kClassName = "CompProperties";
  using PolyRoot = CompProperties;

  std::string comp_class = "ThingComp";
  // comp_class resolved once the properties are bound (post_load), so a tick
  // compares no class names.
  ThingCompClass comp = ThingCompClass::Other;

  // Resolves comp from comp_class; the loader calls it after binding.
  void post_load();

  template <class B>
  void bind(B& b) {
    b.type_name("compClass", comp_class);
  }
};

// Verse.ThingDefCountClass, written <ThingName>count</ThingName>, with child
// elements for stuff and quality when the count is left out.
struct ThingDefCountClass {
  static constexpr KeyedElement kKeyed{"thingDef", "count", true};

  const ThingDef* thing_def = nullptr;
  int count = 1;
  std::optional<float> chance;
  const ThingDef* stuff = nullptr;
  QualityCategory quality = QualityCategory::Normal;

  template <class B>
  void bind(B& b) {
    b.field("thingDef", thing_def);
    b.field("count", count);
    b.field("chance", chance);
    b.field("stuff", stuff);
    b.field("quality", quality);
    b.ignore({"color"});
  }
};

}  // namespace rwsim
