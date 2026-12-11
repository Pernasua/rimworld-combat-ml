#pragma once

// Shared setup for the ability tests: a psylink of a level, gaining an
// ability by def name, looking an ability up by id, and a drafted colonist
// psycaster facing an unarmed pirate whose casts go through the legality
// query and the cast path alike.

#include <string_view>
#include <utility>

#include "game_fixture.hpp"
#include "rwsim/ai/abilities.hpp"
#include "rwsim/combat/ability.hpp"
#include "rwsim/data/ability_defs.hpp"
#include "rwsim/data/hediff_defs.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/test/test.hpp"
#include "rwsim/world/stat_source.hpp"

namespace rwsim::game_test {

inline const AbilityDef& ability_def(const Fight& fight, std::string_view name) { return fight.pack->get<AbilityDef>(name); }

// A psylink neuroformer's hediff of the level on the brain:
// Hediff_Psylink.PostAdd gives a psycast of the level when the pawn has none
// and raises psyfocus to 0.75; the severity follows the level
// (Hediff_Level.TickInterval), set here before the first tick.
inline void give_psylink(Fight& fight, Pawn& pawn, int level) {
  const HediffDef& def = fight.pack->get<HediffDef>("PsychicAmplifier");
  const BodyPartRecord* brain = health::brain(pawn);
  HediffRecord hediff = health::make_hediff(fight.world, pawn, def, brain);
  hediff.level = level;
  health::hediff_severity_set(fight.world, pawn, hediff, static_cast<float>(level));
  health::add_hediff(fight.world, pawn, std::move(hediff), brain);
}

// The pawn's ability of the def, gained when it has none. A reference into
// the tracker's list is good until the pawn gains another ability, so the
// tests look it up again (by id) after each gain.
inline int gain(Fight& fight, Pawn& pawn, std::string_view name) {
  const AbilityDef& def = ability_def(fight, name);
  combat::gain_ability(pawn, def);
  const AbilityState* ability = combat::get_ability(pawn, def);
  REQUIRE(ability != nullptr);
  return ability->id;
}

inline AbilityState& ability_of(Pawn& pawn, int id) {
  AbilityState* ability = combat::find_ability(pawn, id);
  REQUIRE(ability != nullptr);
  return *ability;
}

inline float stat(const Fight& fight, const Pawn& pawn, std::string_view name) {
  return fight.world.stats->stat_value(pawn, fight.pack->get<StatDef>(name), true);
}

inline bool casting_job(const Pawn& pawn, int ability) {
  return pawn.ai.cur_job.has_value() && pawn.ai.cur_job->ability == ability &&
         pawn.ai.cur_job->def->def_name == "CastAbilityOnThing";
}

// A drafted colonist psycaster at (5, 10) and an unarmed pirate at (15, 10),
// both spawned and the simulation started.
struct Psycaster {
  Fight fight;
  Pawn& caster;
  Pawn& target;

  explicit Psycaster(int level)
      : caster(fight.spawn_human(fight.colony, Cell(5, 10))), target(fight.spawn_human(fight.pirates, Cell(15, 10))) {
    fight.sim.start();
    give_psylink(fight, caster, level);
    set_drafted(fight.world, fight.sim.ai(), caster, true);
  }

  combat::CastRefusal cast(int ability, LocalTarget at, LocalTarget destination = {}) {
    return queue_casting_job(fight.world, fight.sim.ai(), caster, ability, at, destination);
  }
  combat::CastRefusal legality(int ability, LocalTarget at, LocalTarget destination = {}) {
    return combat::cast_refusal(fight.world, caster, ability, at, destination);
  }
  // The query and the cast path refuse alike, and a refused cast starts no
  // job.
  void check_refused(int ability, LocalTarget at, combat::CastRefusal expected, LocalTarget destination = {}) {
    CHECK(legality(ability, at, destination) == expected);
    CHECK(cast(ability, at, destination) == expected);
    CHECK(!casting_job(caster, ability));
  }
};

}  // namespace rwsim::game_test
