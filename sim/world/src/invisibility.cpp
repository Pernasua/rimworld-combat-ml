#include "rwsim/world/invisibility.hpp"

#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/hediff_defs.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/world/faction.hpp"
#include "rwsim/world/hostility.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim {

namespace {

bool has_hediff_of_def(const Pawn& pawn, const HediffDef& def) {
  for (const HediffRecord& hediff : pawn.health.hediffs) {
    if (hediff.def == &def) return true;
  }
  return false;
}

// Pawn.IsBurning for a pawn: a fire attached through its CompAttachBase.
bool burning(const Pawn& pawn) {
  for (const Thing* attachment : pawn.combat.attachments) {
    if (attachment->kind == ThingKind::Fire) return true;
  }
  return false;
}

}  // namespace

const HediffCompProperties_Invisibility* invisibility_props(const HediffRecord& hediff) {
  // A plain Hediff has no comps (HediffWithComps.TryGetComp).
  if (hediff.hediff_class == HediffClass::Hediff) return nullptr;
  for (const Poly<HediffCompProperties>& props : hediff.def->comps) {
    if (const auto* invisibility = props->as<HediffCompProperties_Invisibility>()) return invisibility;
  }
  return nullptr;
}

bool invisibility_forced_visible(const World& world, const Pawn& pawn, const HediffRecord& hediff,
                                 const HediffCompProperties_Invisibility& props) {
  if (pawn.downed()) return true;
  if (world.tick() < hediff.invisibility_last_disrupted + props.recover_from_disrupted_ticks) return true;
  const Faction* faction = world.find_faction(pawn.faction);
  if ((faction == nullptr || !is_player(*faction)) && pawn.combat.stunner.stunned()) return true;
  if (burning(pawn)) return true;
  if (props.affected_by_disruptor && has_hediff_of_def(pawn, world.pack().get<HediffDef>("DisruptorFlash"))) {
    return true;
  }
  if (has_hediff_of_def(pawn, world.pack().get<HediffDef>("CoveredInFirefoam"))) return true;
  // ParentHolder is Pawn_CarryTracker: held as another pawn's carried thing.
  if (pawn.holder != nullptr) {
    const Pawn* carrier = as_pawn(*pawn.holder);
    if (carrier != nullptr && carrier->carried == &pawn) return true;
  }
  // CompHoldingPlatformTarget is Anomaly's entity platform, which the sim
  // does not make.
  return false;
}

bool invisibility_should_be_visible(const Pawn& pawn) {
  return pawn.health.invisibility.last_became_visible_tick >= pawn.health.invisibility.last_became_invisible_tick;
}

float invisibility_fade_pct(const World& world, const Pawn& pawn, const HediffCompProperties_Invisibility& props) {
  const InvisibilityTicks& ticks = pawn.health.invisibility;
  const auto duration = static_cast<float>(props.fade_duration_ticks);
  if (!invisibility_should_be_visible(pawn)) {
    // FadeOut.
    return 1.0f - mathf::clamp01(static_cast<float>(world.tick() - ticks.last_became_invisible_tick) / duration);
  }
  // FadeIn.
  return mathf::clamp01(static_cast<float>(world.tick() - ticks.last_became_visible_tick) / duration);
}

bool psychologically_visible(const World& world, const Pawn& pawn, const HediffRecord& hediff,
                             const HediffCompProperties_Invisibility& props) {
  if (invisibility_forced_visible(world, pawn, hediff, props)) return true;
  return invisibility_fade_pct(world, pawn, props) > 0.0f;
}

bool is_psychologically_invisible(const World& world, const Pawn& pawn) {
  for (const HediffRecord& hediff : pawn.health.hediffs) {
    const HediffCompProperties_Invisibility* props = invisibility_props(hediff);
    if (props != nullptr && !psychologically_visible(world, pawn, hediff, *props)) return true;
  }
  return false;
}

bool hidden_by_invisibility(const World& world, const Thing& observer, const Pawn& pawn) {
  return is_psychologically_invisible(world, pawn) && hostile_to(world, observer, pawn);
}

bool invisible_untargetable_by(const World& world, const Thing& caster, const Pawn& pawn) {
  return is_psychologically_invisible(world, pawn) && caster.faction != pawn.faction;
}

}  // namespace rwsim
