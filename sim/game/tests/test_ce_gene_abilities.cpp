// Combat Extended's piercing spine through the Simulation on the vanilla pack
// with the Combat Extended overlay. The pack's PiercingSpine projectile is a
// BulletCE with ProjectilePropertiesCE (RangedStab 15, 14 mm RHA sharp and 21
// MPa blunt penetration, speed 30) and the ability's Verb_CastAbility reaches
// 5.9 cells; Harmony_CompAbilityEffect_LaunchProjectile launches it as
// CE_Utility.LaunchProjectileCE does instead of the vanilla Projectile.Launch,
// so the spine flies CE's arc and strikes with CE's damage and armor.

#include <cmath>
#include <string_view>
#include <vector>

#include "ability_fixture.hpp"
#include "rwsim/ai/abilities.hpp"
#include "rwsim/ai/draft.hpp"
#include "rwsim/combat/ce_collision.hpp"
#include "rwsim/combat/ce_projectile.hpp"
#include "rwsim/combat/projectile.hpp"
#include "rwsim/health/hemogen.hpp"
#include "rwsim/test/test.hpp"

using namespace rwsim;
using namespace rwsim::game_test;

namespace {

// Pawn_GeneTracker.AddGene of a xenogene: Gene_Resource.PostAdd fills a
// resource gene, and the gene's abilities join the pawn.
void give_gene(Fight& fight, Pawn& pawn, std::string_view name) {
  GeneRecord gene{&fight.pack->get<GeneDef>(name), true, false};
  health::gene_post_add(gene);
  pawn.genes.push_back(gene);
  for (const AbilityDef* ability : gene.def->abilities) combat::gain_ability(pawn, *ability);
}

std::vector<Thing*> spines_of(Fight& fight) {
  std::vector<Thing*> found;
  for (const auto& thing : fight.world.things()) {
    if (thing->spawned && thing->def->def_name == "PiercingSpine") found.push_back(thing.get());
  }
  return found;
}

}  // namespace

TEST_CASE("ce gene abilities: Piercing spine launches Combat Extended's spine as LaunchProjectileCE does and stabs") {
  Fight fight(ce_pack(), {40, 21}, 7);
  Pawn& caster = fight.make_human(fight.colony);
  give_gene(fight, caster, "Hemogenic");
  give_gene(fight, caster, "PiercingSpine");
  fight.sim.spawn(caster, Cell(5, 10));
  // Five cells east: beyond the vanilla verb's 3.9, within CE's 5.9.
  Pawn& target = fight.spawn_human(fight.colony, Cell(10, 10));
  fight.sim.start();
  set_drafted(fight.world, fight.sim.ai(), caster, true);
  set_drafted(fight.world, fight.sim.ai(), target, true);

  const AbilityDef& def = ability_def(fight, "PiercingSpine");
  // The CE spine's flight and hit are ported, so the cast is.
  CHECK(ability_cast_ported(def));
  const int spine = combat::get_ability(caster, def)->id;
  CHECK_EQ(combat::effective_range(fight.world, caster, ability_of(caster, spine)), 5.9f);
  REQUIRE(queue_casting_job(fight.world, fight.sim.ai(), caster, spine, LocalTarget(&target)) ==
          combat::CastRefusal::None);
  int cast = -1;
  for (int i = 0; i < 40 && cast < 0; ++i) {
    fight.sim.tick();
    if (ability_of(caster, spine).in_cooldown) cast = fight.world.tick();
  }
  REQUIRE(cast > 0);
  // CompAbilityEffect_HemogenCost: 0.2 spent.
  CHECK(health::hemogen_value(caster) < 0.81f);

  // The spine is a ProjectileCE launched by CE_Utility.LaunchProjectileCE:
  // the caster its launcher and its equipment, aimed at the target, unable
  // to hit the caster, colliding from a cell away, AccuracyFactor 1; from the
  // caster's DrawPos (5.5, 10.5) at its CollisionVertical shot height, toward
  // the target due east: ShotRotation is (-90 + atan2(0, 5) in degrees) %
  // 360, -90.
  const std::vector<Thing*> spines = spines_of(fight);
  REQUIRE(spines.size() == 1u);
  Thing& projectile = *spines[0];
  REQUIRE(projectile.projectile_ce.has_value());
  const ProjectileCeState& state = *projectile.projectile_ce;
  CHECK(state.launcher == &caster);
  CHECK(state.equipment == &caster);
  CHECK(state.equipment_def == caster.def);
  CHECK(state.intended_target.thing == &target);
  CHECK(!state.can_target_self);
  CHECK_EQ(state.min_collision_distance, 1.0f);
  CHECK_EQ(state.accuracy_factor, 1.0f);
  CHECK_EQ(state.origin.x, 5.5f);
  CHECK_EQ(state.origin.y, 10.5f);
  CHECK_EQ(state.shot_rotation, -90.0f);
  // CollisionVertical of the caster standing to cast (its cast job is no
  // crouch job): 0 to 1 (Humanoid's height factor), shooting from 1 less
  // 1 * (1 - BodyRegionMiddleHeight 0.85).
  CHECK_EQ(state.shot_height, 1.0f - 1.0f * (1.0f - 0.85f));
  // BulletCE's DamageInfo: 15 damage and 14 mm RHA (RangedStab is sharp),
  // the RangedWeapon multipliers of the caster (a pawn's are 1).
  CHECK_EQ(combat::ce::damage_amount(fight.world, projectile), 15.0f);
  CHECK_EQ(combat::ce::penetration_amount(fight.world, projectile), 14.0f);

  // It strikes the target: a stab wound or a part it destroyed.
  for (int i = 0; i < 40 && !spines_of(fight).empty(); ++i) fight.sim.tick();
  CHECK(spines_of(fight).empty());
  const bool stabbed = health::has_hediff(target, fight.pack->get<HediffDef>("Stab")) ||
                       health::has_hediff(target, fight.pack->get<HediffDef>("MissingBodyPart"));
  CHECK(stabbed);
}
