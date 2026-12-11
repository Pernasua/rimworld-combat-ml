// RimWorld.Pawn_NativeVerbs with its two verbs, RimWorld.Verb_BeatFire and
// RimWorld.Verb_Ignite. The verbs' properties and the pawn's native verb list
// are in verbs.cpp (VerbDefsHardcodedNative, CheckCreateVerbProperties).

#include "rwsim/combat/combat.hpp"
#include "internal.hpp"

#include <stdexcept>

#include "rwsim/combat/fire.hpp"
#include "rwsim/combat/rng_purposes.hpp"
#include "rwsim/data/damage_defs.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/world/gen_adj.hpp"

namespace rwsim::combat {

namespace {

// Verb_BeatFire.DamageAmount, and the amount Combat Extended's transpiler puts
// in its place (Harmony_Verb_BeatFire.EditFirePunchingStrength).
constexpr float kBeatFireDamageAmount = 32.0f;
constexpr float kBeatFireDamageAmountCe = 48.0f;
// Verb_Ignite.TryCastShot's fire size.
constexpr float kIgniteFireSize = 0.3f;

bool try_start_native_cast(World& world, Pawn& pawn, std::optional<VerbRef> verb, Thing& target, const char* what) {
  if (!verb) throw std::logic_error(describe(pawn) + " tried to " + what + " but has no such native verb");
  if (pawn.combat.full_body_busy()) return false;
  return start_attack(world, pawn, *verb, LocalTarget(&target));
}

}  // namespace

namespace detail {

bool try_cast_shot_beat_fire(World& world, Pawn& caster, VerbRef ref) {
  Fire* fire = as_fire(*verb_instance(world, caster, ref).current_target.thing);
  if (caster.combat.full_body_busy() || fire->fire.ticks_since_spawn == 0) return false;
  DamageInfo dinfo;
  dinfo.def = &world.pack().get<DamageDef>("Extinguish");
  dinfo.amount = world.ruleset() == Ruleset::CombatExtended ? kBeatFireDamageAmountCe : kBeatFireDamageAmount;
  dinfo.armor_penetration = 0.0f;
  // DamageInfo's constructor draws the angle for its -1 argument.
  Rand rand = open_stream(world, caster, rng::kNativeVerb);
  dinfo.angle = static_cast<float>(rand.range_inclusive(0, 359));
  dinfo.instigator = &caster;
  take_damage(world, *fire, dinfo);
  // Pawn_DrawTracker.Notify_MeleeAttackOn only moves the drawn pawn.
  return true;
}

bool try_cast_shot_ignite(World& world, Pawn& caster, VerbRef ref) {
  const Thing& target = *verb_instance(world, caster, ref).current_target.thing;
  const Cell cell = gen_adj::occupied_rect(target).closest_cell_to(caster.position);
  try_start_fire_in(world, cell, kIgniteFireSize, &caster);
  return true;
}

}  // namespace detail

bool try_beat_fire(World& world, Pawn& pawn, Fire& fire) {
  return try_start_native_cast(world, pawn, beat_fire_verb(pawn), fire, "beat a fire");
}

bool try_start_ignite(World& world, Pawn& pawn, Thing& target) {
  return try_start_native_cast(world, pawn, ignite_verb(pawn), target, "ignite a thing");
}

}  // namespace rwsim::combat
