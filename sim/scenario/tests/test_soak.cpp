// The soak check.sh runs (scenario/soak.hpp, docs/soak.md): every library
// scenario over three seeds and each rwsim-map-1 fixture raid over one, built
// by make_simulation and run to its end under vanilla control without an
// exception and with a sound state (check_state); fights that reach the rules ported for
// the soak (a raider's incinerator, a colonist beating a fire, a raider
// setting a building alight); the full-suite scenarios' packs, gene ability
// and drugs in use (UseCounter); and the soak's stop rule.

#include <cmath>
#include <cstdio>
#include <limits>
#include <map>
#include <string>

#include "rwsim/combat/apparel_verbs.hpp"
#include "rwsim/data/ability_defs.hpp"
#include "rwsim/scenario/soak.hpp"
#include "scenario_run_fixture.hpp"

using namespace rwsim;
using namespace rwsim::scenario;
using namespace rwsim::scenario_test;

namespace {

// What a fight reached of the rules the soak ported: incinerator bursts (each
// spawns a spray), fires beaten and things ignited (the casts of the native
// verbs, Pawn_NativeVerbs).
struct PortedRuleTap : WorldListener {
  int sprays = 0;
  int fires_beaten = 0;
  int ignited = 0;

  void thing_spawned(World&, Thing& thing) override {
    if (thing.def->def_name == "IncineratorSpray") ++sprays;
  }
  void attacked_target(World&, Pawn& pawn, const LocalTarget& target) override {
    if (target.thing == nullptr) return;
    if (as_fire(*target.thing) != nullptr) {
      ++fires_beaten;
    } else if (as_building(*target.thing) != nullptr && pawn.combat.stance.verb.source == VerbSource::NativeVerbs) {
      ++ignited;
    }
  }
};

// Runs the fight to its end and checks what the end means: a timeout runs
// exactly timeout_ticks; otherwise the fight stopped on the first tick no two
// hostile teams both stood.
FightResult soak(const std::string& label, const ScenarioSpec& spec, std::uint64_t seed, WorldListener* tap = nullptr) {
  BuiltScenario built = build(spec, seed);
  game::Simulation& sim = *built.sim;
  sim.set_tap(tap);
  bool decided_early = false;
  const FightResult result = run_to_end(sim, built.instance, [&](const game::Simulation& ticked) {
    if (ticked.world().tick() < built.instance.timeout_ticks && fight_decided(ticked, built.instance)) {
      decided_early = true;
    }
  });
  sim.set_tap(nullptr);
  std::printf("soak: %s seed %llu: %d ticks%s\n", label.c_str(), static_cast<unsigned long long>(seed), result.ticks,
              result.timed_out ? " (timeout)" : "");
  if (result.timed_out) {
    CHECK_EQ(result.ticks, built.instance.timeout_ticks);
    CHECK(!decided_early);
  } else {
    CHECK(fight_decided(sim, built.instance));
    CHECK(result.ticks <= built.instance.timeout_ticks);
  }
  return result;
}

}  // namespace

TEST_CASE("soak: repeated path requests stall only without progress toward the same destination") {
  BuiltScenario built = build(library_spec("duel_pistols"), 11);
  game::Simulation& sim = *built.sim;
  Pawn& pawn = pawn_of(sim, built.instance.pawns().front());
  PathFollowerState& path = pawn.pather;
  path.moving = true;
  path.next_cell = pawn.position + Cell(1, 0);
  path.next_cell_cost_left = 10.0f;
  PathRequestCheck check;
  const auto reissue = [&](Cell destination) {
    World& world = sim.world();
    world.set_tick(world.tick() + 1);
    path.cur_path_request = PathRequestState{};
    path.cur_path_request->tick_created = world.tick();
    path.cur_path_request->dest = destination;
    path.last_pathed_target_position = destination;
    check.after_tick(sim);
  };
  const Cell first = pawn.position + Cell(3, 0);
  const Cell second = pawn.position + Cell(4, 0);
  for (int i = 0; i < 29; ++i) reissue(first);
  for (int i = 0; i < 29; ++i) reissue(second);
  // A pawn can advance toward its next cell without changing tiles this tick.
  path.next_cell_cost_left = 9.0f;
  for (int i = 0; i < 29; ++i) reissue(second);
  CHECK_THROWS_AS(reissue(second), std::logic_error);
}

TEST_CASE("soak: every library scenario runs three seeds to its end") {
  for (const std::string_view name : kLibraryScenarios) {
    for (std::uint64_t seed = 1; seed <= 3; ++seed) soak(std::string(name), library_spec(name), seed);
  }
}

TEST_CASE("soak: the full-suite scenarios put their packs, gene abilities and drugs in play under the vanilla AI") {
  // The vanilla AI's own uses (docs/scenario.md, Balance): the low-shield
  // pack deploys at a hostile bullet landing near its wearer and the
  // smokepop belt pops at a hostile turret's (Bullet.NotifyImpact), the
  // assault duty takes the carried combat drugs, and JobGiver_AIFightEnemy
  // casts the aiCanUse gene abilities (FireSpew, AcidSpray, PiercingSpine)
  // but never a psycast. Uses never exceed what the
  // pawns started with. Seeds 1 to 8: the killbox raid's FireSpew scavenger
  // first casts in seed 7 (0.58 casts a fight over seeds 1 to 200, in 56% of
  // the fights).
  for (const std::string_view name : {"squad_4v4_full_suite", "raid_killbox_full_suite"}) {
    UseCounts total;
    for (std::uint64_t seed = 1; seed <= 8; ++seed) {
      BuiltScenario built = build(library_spec(name), seed);
      game::Simulation& sim = *built.sim;
      std::map<std::string, int> charges;
      std::map<std::string, int> doses;
      for (const ThingId id : built.instance.pawns()) {
        const Pawn& pawn = pawn_of(sim, id);
        for (const Thing* apparel : pawn.apparel) {
          if (apparel->apparel_charges.has_value()) charges[apparel->def->def_name] += combat::remaining_charges(*apparel);
        }
        for (const Thing* item : pawn.inventory) {
          const CompProperties_Drug* drug = item->def->comp_properties<CompProperties_Drug>();
          if (drug != nullptr && drug->is_combat_enhancing_drug) doses[item->def->def_name] += item->stack_count;
        }
        if (pawn.carried != nullptr) doses[pawn.carried->def->def_name] += pawn.carried->stack_count;
      }
      UseCounter uses(sim, built.instance);
      sim.set_tap(&uses);
      run_to_end(sim, built.instance, [&](const game::Simulation& ticked) { uses.after_tick(ticked); });
      sim.set_tap(nullptr);
      for (const auto& [def, count] : uses.counts().packs) {
        CHECK(count <= charges[def]);
        total.packs[def] += count;
      }
      for (const auto& [def, count] : uses.counts().drugs) {
        CHECK(count <= doses[def]);
        total.drugs[def] += count;
      }
      for (const auto& [def, count] : uses.counts().casts) {
        CHECK(!vanilla_pack()->get<AbilityDef>(def).is_psycast());
        total.casts[def] += count;
      }
    }
    const std::string label(name);
    std::printf("soak uses: %s seeds 1 to 8: low-shield %d, smokepop %d, FireSpew %d, AcidSpray %d, PiercingSpine %d, "
                "Longjump %d, go-juice %d, yayo %d\n",
                label.c_str(), total.packs["Apparel_PackBroadshield"], total.packs["Apparel_SmokepopBelt"],
                total.casts["FireSpew"], total.casts["AcidSpray"], total.casts["PiercingSpine"], total.casts["Longjump"],
                total.drugs["GoJuice"], total.drugs["Yayo"]);
    CHECK(total.packs["Apparel_PackBroadshield"] > 0);
    CHECK(total.casts["FireSpew"] > 0);
    CHECK(total.casts["AcidSpray"] > 0);
    CHECK(total.drugs["GoJuice"] + total.drugs["Yayo"] > 0);
    // The killbox's mini-turrets fire on the raiders, whose belts answer.
    if (name == "raid_killbox_full_suite") CHECK(total.packs["Apparel_SmokepopBelt"] > 0);
  }
}

TEST_CASE("soak: each map fixture raid runs to its end") {
  for (const std::string_view fixture : kMapFixtures) soak(std::string(fixture), map_file_raid(fixture, 0), 1);
}

TEST_CASE("soak: killbox fights that reach the incinerator, fire beating and igniting run to their end") {
  // raid_killbox_8v5 seed 9: a raider's incinerator (Gun_Incinerator, which
  // a mercenary gunner's Gun tag can draw) bursts (Verb_ArcSprayIncinerator,
  // each burst a spray) and casts its burner (IncineratorBurner, the
  // weapon's CompEquippableAbility), and a drafted colonist's Wait_Combat
  // beats the fires (Pawn_NativeVerbs.TryBeatFire); before their ports this
  // fight threw. On the wired killbox, a raider in seed 52 sets a battery
  // alight at tick 5733 (TrashUtility.TrashJob's Ignite).
  PortedRuleTap fire;
  soak("raid_killbox_8v5", library_spec("raid_killbox_8v5"), 9, &fire);
  CHECK(fire.sprays > 0);
  CHECK(fire.fires_beaten > 0);
  PortedRuleTap ignite;
  soak("raid_killbox_8v5", library_spec("raid_killbox_8v5"), 52, &ignite);
  CHECK(ignite.ignited > 0);
}

TEST_CASE("soak: the stop rule ends a fight once one side no longer stands, else at the timeout") {
  ScenarioSpec spec = library_spec("duel_pistols");
  spec.options.timeout_ticks = 40;
  BuiltScenario built = build(spec, 1);
  game::Simulation& sim = *built.sim;
  const ScenarioInstance& instance = built.instance;
  // Both duellists stand: undecided; a short timeout ends the fight there.
  CHECK(!fight_decided(sim, instance));
  const FightResult result = run_to_end(sim, instance);
  CHECK(result.timed_out);
  CHECK_EQ(result.ticks, 40);
  CHECK_EQ(result.standing.size(), 2u);

  // A pawn that left the map no longer stands: the colonist's team wins.
  Pawn& pirate = pawn_of(sim, instance.teams[1].squads[0].pawns[0].pawn);
  sim.despawn(pirate);
  CHECK(!team_standing(sim, instance.teams[1]));
  CHECK(fight_decided(sim, instance));
  const FightResult after = run_to_end(sim, instance);
  CHECK(!after.timed_out);
  CHECK_EQ(after.ticks, 0);
  CHECK(after.standing == std::vector<int>{0});
}

TEST_CASE("soak: check_state throws on a non-finite value or a dead pawn left spawned") {
  BuiltScenario built = build(library_spec("duel_pistols"), 1);
  game::Simulation& sim = *built.sim;
  check_state(sim);
  Pawn& pawn = pawn_of(sim, built.instance.pawns().front());
  const float factor = pawn.combat.stagger_move_speed_factor;
  pawn.combat.stagger_move_speed_factor = std::numeric_limits<float>::quiet_NaN();
  CHECK_THROWS_AS(check_state(sim), std::logic_error);
  pawn.combat.stagger_move_speed_factor = factor;
  check_state(sim);
  pawn.health.state = PawnHealthState::Dead;
  CHECK_THROWS_AS(check_state(sim), std::logic_error);
}
