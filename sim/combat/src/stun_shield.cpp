#include "rwsim/combat/combat.hpp"
#include "internal.hpp"

#include <algorithm>
#include <ranges>
#include <stdexcept>

#include "ce_internal.hpp"
#include "rwsim/combat/rng_purposes.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/ce_defs.hpp"
#include "rwsim/data/damage_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/stats/stat_def_of.hpp"
#include "rwsim/world/dormancy.hpp"
#include "rwsim/world/stat_source.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/thing_class.hpp"

namespace rwsim::combat {
namespace {

Thing* shield_parent(Pawn& pawn) {
  if (pawn.def->comp_properties<CompProperties_Shield>() != nullptr) return &pawn;
  for (Thing* apparel : pawn.apparel) {
    if (apparel == nullptr || apparel->destroyed || apparel->def == nullptr) continue;
    if (apparel->def->comp_properties<CompProperties_Shield>() != nullptr) return apparel;
  }
  return nullptr;
}

ShieldState* current_shield(Pawn& pawn, bool create) {
  Thing* parent = shield_parent(pawn);
  if (parent == nullptr) {
    pawn.combat.shield.reset();
    return nullptr;
  }
  if (!pawn.combat.shield || pawn.combat.shield->apparel != parent->id) {
    if (!create) return nullptr;
    pawn.combat.shield = ShieldState{parent->id, 0.0f, -1, -9999, -9999};
  }
  return &*pawn.combat.shield;
}

Thing& shield_thing(World& world, const ShieldState& state) {
  Thing* parent = world.find(state.apparel);
  if (parent == nullptr || parent->destroyed || parent->def == nullptr ||
      parent->def->comp_properties<CompProperties_Shield>() == nullptr) {
    throw std::logic_error("shield state refers to a missing CompShield parent");
  }
  return *parent;
}

const CompProperties_Shield& shield_properties(World& world, const ShieldState& state) {
  const CompProperties_Shield* props = shield_thing(world, state).def->comp_properties<CompProperties_Shield>();
  if (props == nullptr) throw std::logic_error("shield parent lost its CompShield properties");
  return *props;
}

bool contains(const std::vector<const DamageDef*>& defs, const DamageDef* def) {
  return std::ranges::find(defs, def) != defs.end();
}

// StunHandler.CanBeStunnedByDamage. A CompStunnable limits the parent to its
// affected damage types; a pawn takes Stun, EMP when not flesh, the mech band
// shockwave when a mechanoid and NerveStun when not one (an Anomaly awoken
// corpse, never stunned, is not modelled); any other thing takes every
// stunning type but NerveStun.
bool can_be_stunned_by_damage(const Thing& parent, const DamageDef& def) {
  if (!def.cause_stun) return false;
  const CompProperties_Stunnable* stunnable = parent.def->comp_properties<CompProperties_Stunnable>();
  if (stunnable != nullptr && !contains(stunnable->affected_damage_defs, &def)) return false;
  if (const Pawn* pawn = as_pawn(parent)) {
    if (pawn->downed() || pawn->dead()) return false;
    if (def.def_name == "Stun") return true;
    if (def.def_name == "EMP") return !health::is_flesh(*pawn);
    if (def.def_name == "MechBandShockwave") return race_props(*pawn).is_mechanoid();
    if (def.def_name == "NerveStun") return !race_props(*pawn).is_mechanoid();
    return false;
  }
  return def.def_name != "NerveStun";
}

// StunHandler.CanAdaptToDamage: a CompStunnable's adaptable types, and EMP for
// a mechanoid pawn.
bool can_adapt_to_damage(const Thing& parent, const DamageDef& def) {
  if (def.stun_adaptation_ticks <= 0) return false;
  const CompProperties_Stunnable* stunnable = parent.def->comp_properties<CompProperties_Stunnable>();
  if (stunnable != nullptr && contains(stunnable->adaptable_damage_defs, &def)) return true;
  if (const Pawn* pawn = as_pawn(parent)) return def.def_name == "EMP" && race_props(*pawn).is_mechanoid();
  return false;
}

void vanilla_stun_notify_damage_applied(World& world, Thing& parent, StunHandlerState& stunner,
                                        const DamageInfo& dinfo);

// CombatExtended's CompShield_PatchCheckPreAbsorbDamage, which replaces
// CompShield.PostPreApplyDamage: an active belt absorbs ranged, explosive and
// EMP damage, losing energy for the hit times the projectile's (else the
// damage type's) shield damage multiplier plus each secondary damage that
// harms health (or overrides the shield) and passes its chance.
bool ce_shield_absorb(World& world, Pawn& pawn, ShieldState& state, const CompProperties_Shield& props,
                      const DamageInfo& dinfo) {
  const DamageDef& emp = ce::CeDefOf::of(world.pack()).emp;
  if (dinfo.def->ignore_shields) return false;
  if (!dinfo.def->is_ranged && !dinfo.def->is_explosive && dinfo.def != &emp) return false;
  float shield_damage_multiplier = 1.0f;
  float secondary_shield_damage = 0.0f;
  if (dinfo.weapon != nullptr && dinfo.weapon->projectile.has_value() && dinfo.weapon->projectile->ce != nullptr) {
    const ProjectilePropertiesCE& projectile = *dinfo.weapon->projectile->ce;
    shield_damage_multiplier = projectile.shield_damage_multiplier;
    if (!projectile.secondary_damage.empty()) {
      Rand rand = detail::open_stream(world, pawn, rng::kDamageApplication);
      for (const SecondaryDamage& secondary : projectile.secondary_damage) {
        const DamageDefExtensionCE* ext = secondary.def->mod_extension<DamageDefExtensionCE>();
        if ((secondary.def->harms_health || (ext != nullptr && ext->secondary_damage_shield_override)) &&
            rand.chance(secondary.chance)) {
          float multiplier = secondary.shield_damage_multiplier;
          if (multiplier == 1.0f && ext != nullptr && ext->shield_damage_multiplier != multiplier) {
            multiplier = ext->shield_damage_multiplier;
          }
          secondary_shield_damage += static_cast<float>(secondary.amount) * multiplier;
        }
      }
    }
  }
  if (shield_damage_multiplier == 1.0f) {
    const DamageDefExtensionCE* ext = dinfo.def->mod_extension<DamageDefExtensionCE>();
    if (ext != nullptr && ext->shield_damage_multiplier != shield_damage_multiplier) {
      shield_damage_multiplier = ext->shield_damage_multiplier;
    }
  }
  const float primary_damage = dinfo.amount * shield_damage_multiplier;
  state.energy -= (primary_damage + secondary_shield_damage) * props.energy_loss_per_damage;
  if (state.energy < 0.0f) {
    state.energy = 0.0f;
    state.ticks_to_reset = props.starting_ticks_to_reset;
  } else {
    state.last_absorb_damage_tick = world.tick();
  }
  return true;
}

// CombatExtended's Harmony_StunHandler_Notify_DamageApplied: an adaptable stun
// (EMP on a mechanoid) adapts by 45 ticks a point times the body size, and
// while adapted a draw against 15 times the adapted share of a new stun
// decides whether the pawn resists; the postfix makes EMP burn the parent
// with Electrical damage (a quarter on flesh). Both run whatever the
// prefix decides.
void ce_stun_notify_damage_applied(World& world, Thing& parent, StunHandlerState& stunner, const DamageInfo& dinfo) {
  const ce::CeDefOf& defs = ce::CeDefOf::of(world.pack());
  // The prefix; it returns true (letting StunHandler.Notify_DamageApplied
  // run) only for a stun that cannot adapt.
  bool run_original = false;
  if (can_be_stunned_by_damage(parent, *dinfo.def)) {
    const Pawn* pawn = as_pawn(parent);
    float body = 1.0f;
    float resistance = 0.0f;
    bool stunnable = true;
    if (pawn != nullptr) {
      if (pawn->downed() || pawn->dead()) {
        stunnable = false;
      } else {
        body = body_size(*pawn);
        // StatWorker.IsDisabledFor holds only for a stat with skill needs,
        // which no stunResistStat has.
        if (dinfo.def->stun_resist_stat != nullptr) {
          resistance = world.stats->stat_value(parent, *dinfo.def->stun_resist_stat, true);
        }
      }
    }
    if (stunnable) {
      const float stun_ticks = dinfo.def->constant_stun_duration_ticks.has_value()
                                   ? static_cast<float>(*dinfo.def->constant_stun_duration_ticks)
                                   : dinfo.amount * 30.0f;
      if (can_adapt_to_damage(parent, *dinfo.def)) {
        const int new_adapted_ticks = mathf::round_to_int(dinfo.amount * 45.0f * body);
        int new_stun_ticks = mathf::round_to_int(stun_ticks * mathf::clamp01(1.0f - resistance));
        auto adaptation = std::ranges::find_if(stunner.adaptation_ticks_left,
                                               [&](const auto& entry) { return entry.first == dinfo.def; });
        if (adaptation != stunner.adaptation_ticks_left.end() && adaptation->second > 0) {
          const int adapted_ticks_left = adaptation->second;
          const float resist_chance =
              static_cast<float>(adapted_ticks_left) / static_cast<float>(new_adapted_ticks) * 15.0f;
          Rand rand = detail::open_stream(world, parent, rng::kDamageApplication);
          if (rand.value() * 100.0f > resist_chance) {
            adaptation->second += new_adapted_ticks;
            stunner.stun_from_emp = dinfo.def == &defs.emp;
            detail::stun_for(stunner, new_stun_ticks);
          } else {
            // Adapted: the adaptation shrinks by the root of the damage's
            // ticks. The C# ratio divides two ints, so it is 0 whenever any
            // adaptation was left.
            const int reduction = mathf::round_to_int(mathf::sqrt(dinfo.amount * 45.0f));
            if (reduction < adapted_ticks_left) {
              adaptation->second -= reduction;
            } else {
              const auto ratio = static_cast<float>((reduction - adapted_ticks_left) / reduction);
              adaptation->second = mathf::round_to_int(static_cast<float>(new_adapted_ticks) * ratio);
              new_stun_ticks = mathf::round_to_int(static_cast<float>(new_stun_ticks) * ratio);
              stunner.stun_from_emp = dinfo.def == &defs.emp;
              detail::stun_for(stunner, new_stun_ticks);
            }
          }
        } else {
          stunner.stun_from_emp = dinfo.def == &defs.emp;
          detail::stun_for(stunner, new_stun_ticks);
          if (adaptation != stunner.adaptation_ticks_left.end()) {
            adaptation->second = new_adapted_ticks;
          } else {
            stunner.adaptation_ticks_left.emplace_back(dinfo.def, new_adapted_ticks);
          }
        }
      } else {
        run_original = true;
      }
    }
  }
  if (run_original) vanilla_stun_notify_damage_applied(world, parent, stunner, dinfo);
  // The postfix.
  if (dinfo.def == &defs.emp) {
    float amount = dinfo.amount;
    if (const Pawn* pawn = as_pawn(parent); pawn != nullptr && race_props(*pawn).is_flesh()) {
      amount = static_cast<float>(mathf::round_to_int(amount * 0.25f));
    }
    // A new DamageInfo; its penetration of 9999 keeps the armor from
    // reducing it a second time.
    DamageInfo electrical;
    electrical.def = &defs.electrical;
    electrical.amount = amount;
    electrical.armor_penetration = 9999.0f;
    electrical.angle = dinfo.angle;
    electrical.instigator = dinfo.instigator;
    electrical.hit_part = dinfo.hit_part;
    electrical.weapon = dinfo.weapon;
    electrical.category = dinfo.category;
    electrical.instigator_guilty = dinfo.instigator_guilty;
    take_damage(world, parent, electrical);
  }
}

}  // namespace

bool pre_absorb_damage(World& world, Pawn& pawn, DamageInfo& dinfo) {
  if (dinfo.def == nullptr || dinfo.ignore_armor) return false;
  ShieldState* state = current_shield(pawn, true);
  if (state == nullptr || state->ticks_to_reset > 0 ||
      (state->apparel == pawn.id && !comp_can_be_dormant_awake(world, pawn))) return false;
  const CompProperties_Shield& props = shield_properties(world, *state);
  if (world.ruleset() == Ruleset::CombatExtended) return ce_shield_absorb(world, pawn, *state, props, dinfo);

  if (dinfo.def->def_name == "EMP") {
    state->energy = 0.0f;
    state->ticks_to_reset = props.starting_ticks_to_reset;
    return false;
  }
  if (dinfo.def->ignore_shields || (!dinfo.def->is_ranged && !dinfo.def->is_explosive)) return false;

  state->energy -= dinfo.amount * props.energy_loss_per_damage;
  if (state->energy < 0.0f) {
    state->energy = 0.0f;
    state->ticks_to_reset = props.starting_ticks_to_reset;
  } else {
    state->last_absorb_damage_tick = world.tick();
  }
  return true;
}

namespace ce {

bool apparel_prevents_shooting(const Pawn& pawn, const VerbProperties& properties) {
  // Verb.FirstApparelPreventingShooting over Apparel.AllowVerbCast. A
  // Combat Extended shield (Apparel_Shield.AllowVerbCast) allows a verb only
  // with no primary or a one-handed one; a shield belt
  // (CompShield_PatchCompAllowVerbCast) blocks a projectile verb only while
  // active, and never an artillery marker's.
  const Thing* weapon = primary(pawn);
  for (const Thing* apparel : pawn.apparel) {
    if (is_a(*apparel, "Apparel_Shield")) {
      if (weapon != nullptr && std::ranges::find(weapon->def->weapon_tags, "CE_OneHandedWeapon") ==
                                   weapon->def->weapon_tags.end()) {
        return true;
      }
      continue;
    }
    const CompProperties_Shield* shield = apparel->def->comp_properties<CompProperties_Shield>();
    if (shield == nullptr || !shield->blocks_ranged_weapons) continue;
    // CompShield.ShieldState: Active until a break starts its reset (a
    // belt's state is made at its first tick or hit, and starts Active).
    const bool active = !pawn.combat.shield.has_value() || pawn.combat.shield->apparel != apparel->id ||
                        pawn.combat.shield->ticks_to_reset <= 0;
    if (active && properties.verb_class != "Verb_MarkForArtillery" && properties.launches_projectile()) return true;
  }
  return false;
}

}  // namespace ce

void stun_damage_applied(World& world, Pawn& pawn, const DamageInfo& dinfo) {
  detail::stun_notify_damage_applied(world, pawn, pawn.combat.stunner, dinfo);
}

void stun_for(Pawn& pawn, int ticks, bool disable_rotation) {
  detail::stun_for(pawn.combat.stunner, ticks, disable_rotation);
}

namespace detail {

void stun_notify_damage_applied(World& world, Thing& parent, StunHandlerState& stunner, const DamageInfo& dinfo) {
  if (dinfo.def == nullptr) return;
  if (world.ruleset() == Ruleset::CombatExtended) {
    ce_stun_notify_damage_applied(world, parent, stunner, dinfo);
    return;
  }
  vanilla_stun_notify_damage_applied(world, parent, stunner, dinfo);
}

}  // namespace detail

namespace {

// StunHandler.Notify_DamageApplied.
void vanilla_stun_notify_damage_applied(World& world, Thing& parent, StunHandlerState& stunner,
                                        const DamageInfo& dinfo) {
  if (!can_be_stunned_by_damage(parent, *dinfo.def)) return;

  float duration = dinfo.def->constant_stun_duration_ticks.has_value()
                       ? static_cast<float>(*dinfo.def->constant_stun_duration_ticks)
                       : dinfo.amount * 30.0f;
  if (can_adapt_to_damage(parent, *dinfo.def)) {
    auto adaptation = std::ranges::find_if(stunner.adaptation_ticks_left, [&](const auto& entry) {
      return entry.first == dinfo.def;
    });
    if (adaptation != stunner.adaptation_ticks_left.end() && adaptation->second != 0) {
      duration = 0.0f;
    } else if (adaptation == stunner.adaptation_ticks_left.end()) {
      stunner.adaptation_ticks_left.emplace_back(dinfo.def, dinfo.def->stun_adaptation_ticks);
    } else {
      adaptation->second = dinfo.def->stun_adaptation_ticks;
    }
  }

  if (duration <= 0.0f) return;
  // StatWorker.IsDisabledFor holds only for a stat with skill needs, which
  // stunResistStat (EMPResistance) has not.
  if (dinfo.def->stun_resist_stat != nullptr) {
    if (world.stats == nullptr) throw std::logic_error("stun resistance requires World.stats");
    const float resistance = world.stats->stat_value(parent, *dinfo.def->stun_resist_stat, true);
    duration *= mathf::clamp01(1.0f - resistance);
  }
  if (dinfo.def->def_name == "EMP") stunner.stun_from_emp = true;
  detail::stun_for(stunner, mathf::round_to_int(duration));
}

}  // namespace

namespace detail {

void stun_for(StunHandlerState& stunner, int ticks, bool disable_rotation) {
  stunner.stun_ticks_left = std::max(stunner.stun_ticks_left, ticks);
  stunner.disable_rotation = disable_rotation;
}

void stun_handler_tick(StunHandlerState& stunner, const Thing& parent) {
  if (stunner.hypnosis_ticks_left > 0) --stunner.hypnosis_ticks_left;
  for (auto& [def, ticks] : stunner.adaptation_ticks_left) {
    if (ticks > 0) --ticks;
  }
  if (stunner.stun_ticks_left > 0) {
    --stunner.stun_ticks_left;
    if (const Pawn* pawn = as_pawn(parent); pawn != nullptr && pawn->downed()) stunner.stun_ticks_left = 0;
    if (stunner.stun_from_emp) stunner.emp_effecter = true;
    return;
  }
  if (stunner.emp_effecter) {
    stunner.emp_effecter = false;
    stunner.stun_from_emp = false;
  }
  stunner.disable_rotation = false;
}

void stagger_handler_tick(Pawn& pawn) {
  CombatState& combat = pawn.combat;
  if (combat.stagger_ticks_left > 0) {
    --combat.stagger_ticks_left;
    if (combat.stagger_ticks_left <= 0) combat.stagger_move_speed_factor = 0.17f;
  }
}

}  // namespace detail

bool stagger_for(World& world, Pawn& pawn, int ticks, float move_speed_factor) {
  if (world.stats == nullptr) throw std::logic_error("stagger duration requires World.stats");
  const stats::StatDefOf& defs = stats::StatDefOf::of(world.pack());
  const float duration_factor = world.stats->stat_value(pawn, defs.stagger_duration_factor, true);
  const int adjusted_ticks = mathf::round_to_int(static_cast<float>(ticks) * duration_factor);
  if (adjusted_ticks <= 0) return false;
  pawn.combat.stagger_ticks_left = std::max(pawn.combat.stagger_ticks_left, adjusted_ticks);
  pawn.combat.stagger_move_speed_factor = mathf::min(pawn.combat.stagger_move_speed_factor, move_speed_factor);
  return true;
}

void notify_bullet_impact(World& world, Pawn& pawn, float stopping_power) {
  const RaceProperties& race = race_props(pawn);
  if (!race.bullet_stagger_ignore_body_size && body_size(pawn) > stopping_power + 0.001f) return;
  const int delay = race.bullet_stagger_delay_ticks.value_or(95);
  const float speed_factor = race.bullet_stagger_speed_factor.value_or(0.17f);
  stagger_for(world, pawn, delay, speed_factor);
}

void gear_tick(World& world, Pawn& pawn) {
  ShieldState* state = current_shield(pawn, true);
  if (state == nullptr || (state->apparel == pawn.id && !comp_can_be_dormant_awake(world, pawn))) return;
  const CompProperties_Shield& props = shield_properties(world, *state);
  if (state->ticks_to_reset > 0) {
    --state->ticks_to_reset;
    if (state->ticks_to_reset <= 0) {
      state->ticks_to_reset = -1;
      state->energy = props.energy_on_reset;
    }
    return;
  }

  if (world.stats == nullptr) throw std::logic_error("shield recharge requires World.stats");
  const stats::StatDefOf& defs = stats::StatDefOf::of(world.pack());
  Thing& parent = shield_thing(world, *state);
  const float max_energy = world.stats->stat_value(parent, defs.energy_shield_energy_max, true);
  const float recharge = world.stats->stat_value(parent, defs.energy_shield_recharge_rate, true) / 60.0f;
  state->energy = mathf::min(state->energy + recharge, max_energy);
}

}  // namespace rwsim::combat
