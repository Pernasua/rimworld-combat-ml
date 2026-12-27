#include "rwsim/combat/devourer.hpp"

#include "internal.hpp"
#include "rwsim/combat/ability.hpp"
#include "rwsim/combat/combat.hpp"
#include "rwsim/combat/rng_purposes.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/ability_defs.hpp"
#include "rwsim/data/damage_defs.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/world/gen_place.hpp"
#include "rwsim/world/listener.hpp"

namespace rwsim::combat {
namespace {

DamageInfo acid_burn(World& world, Pawn& devourer, float amount) {
  DamageInfo damage;
  damage.def = &world.pack().get<DamageDef>("AcidBurn");
  damage.instigator = &devourer;
  damage.amount = amount;
  Rand rand = detail::open_stream(world, devourer, rng::kAbility);
  damage.angle = static_cast<float>(rand.range_inclusive(0, 359));
  return damage;
}

}  // namespace

void consume_on_landing(World& world, Pawn& devourer, Pawn* victim) {
  const auto* props = devourer.def->comp_properties<CompProperties_Devourer>();
  if (props == nullptr) return;
  if (victim == nullptr || !victim->spawned) {
    const auto& leap = world.pack().get<AbilityDef>("ConsumeLeap_Devourer");
    if (AbilityState* ability = get_ability(devourer, leap)) ability->in_cooldown = false;
    return;
  }

  // CompDevourer.StartDigesting alerts the lord, without injuring the victim on entry.
  if (world.listener != nullptr) world.listener->lord_pawn_damaged(world, *victim, acid_burn(world, devourer, 99.0f));
  const bool drafted = victim->drafted;
  despawn(world, *victim);
  victim->holder = &devourer;
  const float seconds = props->body_size_digest_time_curve.evaluate(body_size(*victim));
  const int duration = static_cast<int>(mathf::ceil(seconds * 60.0f));
  devourer.combat.digestion.emplace(victim, 0, duration, drafted);
  if (world.listener != nullptr) world.listener->devourer_swallowed(world, devourer, *victim);
}

void digestion_tick(World& world, Pawn& devourer) {
  auto& state = devourer.combat.digestion;
  if (!state) return;
  ++state->ticks;
  if (state->victim->dead()) finish_digestion(world, devourer);
}

void finish_digestion(World& world, Pawn& devourer, bool rescued) {
  if (!devourer.combat.digestion) return;
  const auto state = *devourer.combat.digestion;
  Pawn& victim = *state.victim;
  devourer.combat.digestion.reset();
  victim.holder = nullptr;
  // The simulator has no corpse objects to drop.
  if (victim.dead()) return;
  if (!try_drop_spawn(world, victim, devourer.position, ThingPlaceMode::Near)) {
    spawn(world, victim, devourer.position);
  }
  stun_for(victim, 60);
  victim.drafted = state.was_drafted;

  // CompDevourer.DigestJobFinished allows the job to finish up to 30 ticks early.
  const auto& props = *devourer.def->comp_properties<CompProperties_Devourer>();
  const bool complete = !rescued && state.ticks >= state.duration - 30;
  const float amount = complete ? static_cast<float>(props.complete_digestion_damage)
                                : props.time_damage_curve.evaluate(static_cast<float>(state.ticks) / 60.0f);
  DamageInfo damage = acid_burn(world, devourer, amount);
  damage.apply_all_damage = true;
  static_cast<void>(take_damage(world, victim, damage));
}

}  // namespace rwsim::combat
