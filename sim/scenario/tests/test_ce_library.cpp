// The Combat Extended library (scenario_spec.hpp kCeLibraryScenarios,
// data/scenarios/ce_*.json) on its pack set: each scenario names the Combat
// Extended pack set and reads and writes back member for member; it builds
// the instance its spec describes (each listed pawn's gun loaded with a full
// magazine, its rounds and grenades carried, no two-handed gun beside a
// shield, the raid bases' embrasures and loaded turrets); the same seed builds
// the same map and forces and another seed others; a skirmish fields the
// same squads for two factions on mirrored cells; and the short soak
// check.sh runs plays each over three seeds to its end under the vanilla AI
// with a sound state (scenario/soak.hpp).

#include <algorithm>
#include <array>
#include <cstdio>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "ce_scenario_fixture.hpp"
#include "rwsim/ai/lord.hpp"
#include "rwsim/combat/ability.hpp"
#include "rwsim/combat/ce_ammo.hpp"
#include "rwsim/data/ability_defs.hpp"
#include "rwsim/data/ce_comp_properties.hpp"
#include "rwsim/data/job_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/health/psychic_entropy.hpp"
#include "rwsim/scenario/soak.hpp"
#include "rwsim/world/thing_class.hpp"
#include "scenario_run_fixture.hpp"

using namespace rwsim;
using namespace rwsim::scenario;
using namespace rwsim::scenario_test;

namespace {

namespace ce = combat::ce;

Pawn& ce_pawn_of(game::Simulation& sim, ThingId id) { return *as_pawn(*sim.world().find(id)); }

bool two_handed(const Thing& weapon) {
  return std::ranges::find(weapon.def->weapon_tags, "CE_OneHandedWeapon") == weapon.def->weapon_tags.end();
}

// What a pawn holds, for comparing two builds: kind, the primary with its
// loaded round and count, the worn apparel and the carried stacks in order.
std::string gear_of(const Pawn& pawn) {
  std::string out = pawn.kind_def->def_name + " at " + to_string(pawn.position);
  for (const Thing* thing : pawn.equipment) {
    out += " equipped " + thing->def->def_name;
    if (ce::has_ammo_user(*thing)) {
      const ThingDef* loaded = ce::current_ammo(*thing);
      out += " loaded " + (loaded != nullptr ? loaded->def_name : std::string("-")) + " x" +
             std::to_string(ce::cur_mag_count(*thing));
    }
  }
  for (const Thing* thing : pawn.apparel) out += " worn " + thing->def->def_name;
  for (const Thing* thing : pawn.inventory) out += " carried " + thing->def->def_name + " x" + std::to_string(thing->stack_count);
  return out;
}

std::vector<std::string> forces_of(game::Simulation& sim, const ScenarioInstance& instance) {
  std::vector<std::string> forces;
  for (const ThingId id : instance.pawns()) forces.push_back(gear_of(ce_pawn_of(sim, id)));
  return forces;
}

// A listed pawn holds what its spec gives: the weapon, a full magazine of
// its loaded round (the spec's, else the set's first), the rounds it carries,
// the genes, psycasts, apparel and drug doses, and no shield beside a
// two-handed primary.
void check_listed_pawn(const std::string& label, World& world, const Pawn& pawn, const PawnSpec& spec) {
  const auto fail = [&](const std::string& what) {
    test::fail(__FILE__, __LINE__, label + ": " + describe(pawn) + " " + what);
  };
  const Thing* weapon = primary(pawn);
  if (!spec.weapon.empty() && (weapon == nullptr || weapon->def->def_name != spec.weapon)) fail("lacks " + spec.weapon);
  if (weapon != nullptr && ce::has_ammo_user(*weapon) && ce::has_magazine(world, *weapon)) {
    if (ce::cur_mag_count(*weapon) != ce::mag_size(world, *weapon)) fail("has a partial magazine");
    if (!spec.loaded_ammo.empty() && ce::current_ammo(*weapon)->def_name != spec.loaded_ammo) {
      fail("is not loaded with " + spec.loaded_ammo);
    }
  }
  if (weapon != nullptr && two_handed(*weapon) &&
      std::ranges::any_of(pawn.apparel, [](const Thing* worn) { return is_a(*worn, "Apparel_Shield"); })) {
    fail("wears a shield beside a two-handed gun");
  }
  if (spec.ammo.has_value()) {
    for (const AmmoSpec& round : *spec.ammo) {
      const int carried = ce::ammo_count_of_def(pawn, world.pack().get<ThingDef>(round.def));
      if (carried != round.count) fail("carries " + std::to_string(carried) + " " + round.def);
    }
  }
  for (const std::string& gene : spec.genes) {
    if (std::ranges::none_of(pawn.genes, [&](const GeneRecord& g) { return g.def->def_name == gene; })) {
      fail("lacks the gene " + gene);
    }
  }
  if (spec.psycasts.has_value() && health::psylink_level(pawn) != spec.psycasts->psylink_level) {
    fail("has another psylink level");
  }
  for (const ApparelSpec& apparel : spec.apparel) {
    if (std::ranges::none_of(pawn.apparel, [&](const Thing* t) { return t->def->def_name == apparel.def; })) {
      fail("does not wear " + apparel.def);
    }
  }
  if (spec.drugs.has_value()) {
    for (const DrugSpec& drug : *spec.drugs) {
      int held = 0;
      for (const Thing* item : pawn.inventory) {
        if (item->def->def_name == drug.def) held += item->stack_count;
      }
      if (pawn.carried != nullptr && pawn.carried->def->def_name == drug.def) held += pawn.carried->stack_count;
      if (held != drug.count) fail("carries " + std::to_string(held) + " " + drug.def);
    }
  }
}

}  // namespace

TEST_CASE("ce library: every scenario names the Combat Extended pack set and writes back member for member") {
  const PackSet ce_set{Ruleset::CombatExtended, {"mods/combat_extended.json"}};
  for (const std::string_view name : kCeLibraryScenarios) {
    const std::string label(name);
    const std::string relative = "data/scenarios/" + label + ".json";
    CHECK(scenario_file_pack_set(test::source_path(relative)) == ce_set);
    const Json json = read_json(relative);
    const ScenarioSpec spec = ScenarioSpec::from_json(json, *ce_pack());
    CHECK_EQ(spec.name, label);
    CHECK(spec.pack_set == ce_set);
    CHECK(spec.to_json() == json);
    CHECK(ScenarioSpec::from_json(spec.to_json(), *ce_pack()) == spec);
    // The vanilla pack set refuses it before any def name.
    CHECK_THROWS_AS(ScenarioSpec::from_json(json, *vanilla_pack()), std::invalid_argument);
  }
  // The runners' library: the vanilla one, then the Combat Extended one.
  std::vector<std::string_view> expected(std::begin(kLibraryScenarios), std::end(kLibraryScenarios));
  expected.insert(expected.end(), std::begin(kCeLibraryScenarios), std::end(kCeLibraryScenarios));
  CHECK(library_scenarios() == expected);
}

TEST_CASE("ce library: every scenario builds the instance its spec describes, guns loaded and rounds carried") {
  for (const std::string_view name : kCeLibraryScenarios) {
    const std::string label(name);
    const ScenarioSpec spec = ce_library_spec(name);
    BuiltScenario built = ce_build(spec, 5);
    game::Simulation& sim = *built.sim;
    World& world = sim.world();
    const ScenarioInstance& instance = built.instance;
    CHECK(world.ruleset() == Ruleset::CombatExtended);
    REQUIRE(instance.teams.size() == spec.teams.size());
    const bool raid = spec.raid.has_value() || defending_team(spec, *ce_pack()) >= 0;
    for (std::size_t t = 0; t < spec.teams.size(); ++t) {
      const TeamInstance& team = instance.teams[t];
      CHECK_EQ(team.faction_def, spec.teams[t].faction);
      const Faction* f = world.find_faction(team.faction);
      const bool player = f != nullptr && f->def->is_player;
      CHECK(team.role == (!raid ? TeamRole::Skirmisher : (player ? TeamRole::Defender : TeamRole::Attacker)));
      REQUIRE(team.squads.size() == spec.teams[t].squads.size());
      for (std::size_t s = 0; s < team.squads.size(); ++s) {
        const SquadSpec& squad_spec = spec.teams[t].squads[s];
        if (squad_spec.manhunter) {
          CHECK(team.squads[s].pawns.size() >= 2u);
          for (const PawnInstance& ip : team.squads[s].pawns) {
            const Pawn& pawn = ce_pawn_of(sim, ip.pawn);
            CHECK(pawn.spawned);
            CHECK_EQ(pawn.faction, kNoFaction);
            CHECK(race_props(pawn).animal());
            REQUIRE(pawn.mental_state_def() != nullptr);
            CHECK_EQ(pawn.mental_state_def()->def_name, std::string("ManhunterPermanent"));
          }
          continue;
        }
        if (spec.chaos_kits.has_value()) {
          CHECK(team.squads[s].pawns.size() >= 4u);
          CHECK(team.squads[s].pawns.size() <= 8u);
          CHECK(team.squads[s].pawns.size() == instance.teams[1 - t].squads[s].pawns.size());
          continue;
        }
        REQUIRE(team.squads[s].pawns.size() == squad_spec.pawns.size());
        for (std::size_t p = 0; p < squad_spec.pawns.size(); ++p) {
          const Pawn& pawn = ce_pawn_of(sim, team.squads[s].pawns[p].pawn);
          CHECK(pawn.spawned);
          CHECK_EQ(pawn.kind_def->def_name, squad_spec.pawns[p].kind);
          CHECK_EQ(pawn.drafted, squad_spec.drafted);
          check_listed_pawn(label, world, pawn, squad_spec.pawns[p]);
        }
      }
    }
    // A raid base's embrasures and its loaded turrets (the player's, which a
    // Combat Extended turret's first spawn would leave empty).
    if (spec.map.generator.has_value() && is_raid_generator(*spec.map.generator)) {
      CHECK_EQ(things_of(world, "CE_Embrasure").empty(), spec.map.embrasure.empty());
      const std::vector<Thing*> turrets = things_of(world, "Turret_MiniTurret");
      CHECK_EQ(static_cast<int>(turrets.size()),
               spec.map.turrets.value_or(default_turret_count(*spec.map.generator, spec.map.size)));
      for (Thing* turret : turrets) {
        const Thing* gun = ce::turret_ammo_gun(*as_building(*turret));
        REQUIRE(gun != nullptr);
        CHECK_EQ(ce::cur_mag_count(*gun), ce::mag_size(world, *gun));
      }
    }
  }
}

TEST_CASE("ce library: the same seed builds the same map and forces, another seed others") {
  for (const std::string_view name : kCeLibraryScenarios) {
    const std::string label(name);
    const ScenarioSpec spec = ce_library_spec(name);
    BuiltScenario a = ce_build(spec, 7);
    BuiltScenario b = ce_build(spec, 7);
    BuiltScenario c = ce_build(spec, 8);
    CHECK(a.sim->state_hash() == b.sim->state_hash());
    CHECK(forces_of(*a.sim, a.instance) == forces_of(*b.sim, b.instance));
    if (a.sim->state_hash() == c.sim->state_hash()) test::fail(__FILE__, __LINE__, label + " ignores the seed");
    // The fights replay tick for tick.
    a.sim->run(300);
    b.sim->run(300);
    if (a.sim->state_hash() != b.sim->state_hash()) test::fail(__FILE__, __LINE__, label + " does not replay");
  }
}

TEST_CASE("ce library: a skirmish fields the same squads for two hostile factions on mirrored cells") {
  int skirmishes = 0;
  for (const std::string_view name : kCeLibraryScenarios) {
    const ScenarioSpec spec = ce_library_spec(name);
    if (spec.raid.has_value() || defending_team(spec, *ce_pack()) >= 0) continue;
    // The mechanoid skirmish intentionally pits different forces on even ground.
    if (std::ranges::any_of(spec.teams, [](const TeamSpec& team) { return team.faction == "Mechanoid"; })) continue;
    ++skirmishes;
    const std::string label(name);
    REQUIRE(spec.teams.size() == 2u);
    CHECK(spec.map.mirror);
    CHECK(spec.teams[0].side == TeamSide::West);
    CHECK(spec.teams[1].side == TeamSide::East);
    CHECK(spec.teams[0].squads == spec.teams[1].squads);
    CHECK_EQ(spec.teams[0].faction, "Pirate");
    CHECK_EQ(spec.teams[1].faction, "CannibalPirate");
    BuiltScenario built = ce_build(spec, 9);
    const ScenarioInstance& instance = built.instance;
    if (!map_mirrored(built.sim->world().map())) test::fail(__FILE__, __LINE__, label + ": the map is not mirrored");
    const IntVec2 size = built.sim->world().map().size();
    for (std::size_t s = 0; s < instance.teams[0].squads.size(); ++s) {
      for (std::size_t p = 0; p < instance.teams[0].squads[s].pawns.size(); ++p) {
        const Cell west = instance.teams[0].squads[s].pawns[p].start.cell;
        CHECK(instance.teams[1].squads[s].pawns[p].start.cell == Cell(size.x - 1 - west.x, west.z));
      }
    }
  }
  CHECK_EQ(skirmishes, 5);
}

TEST_CASE("soak: every Combat Extended library scenario runs three seeds to its end") {
  for (const std::string_view name : kCeLibraryScenarios) {
    const std::string label(name);
    for (std::uint64_t seed = 1; seed <= 3; ++seed) {
      BuiltScenario built = ce_build(ce_library_spec(name), seed);
      game::Simulation& sim = *built.sim;
      bool decided_early = false;
      const FightResult result = run_to_end(sim, built.instance, [&](const game::Simulation& ticked) {
        if (ticked.world().tick() < built.instance.timeout_ticks && fight_decided(ticked, built.instance)) {
          decided_early = true;
        }
      });
      std::printf("soak: %s seed %llu: %d ticks%s\n", label.c_str(), static_cast<unsigned long long>(seed),
                  result.ticks, result.timed_out ? " (timeout)" : "");
      if (result.timed_out) {
        CHECK_EQ(result.ticks, built.instance.timeout_ticks);
        CHECK(!decided_early);
      } else {
        CHECK(fight_decided(sim, built.instance));
      }
    }
  }
}

namespace {

// What a Combat Extended fight's pawns did: the shots by the shooter's aim
// mode when its projectile launched, the reload jobs started, the grenades
// and spines thrown, and the pawns that were ever suppressed.
struct CeMechanicsTap : WorldListener {
  std::map<std::string, int> counts;
  std::vector<Thing*> launched;
  std::set<ThingId> suppressed;
  std::set<std::pair<ThingId, int>> reloads;

  void thing_spawned(World&, Thing& thing) override {
    if (thing.projectile_ce.has_value()) launched.push_back(&thing);
  }
  // After each tick, when the launches have set each projectile's launcher.
  // A shot is a projectile a pawn's gun launched (its equipment the pawn's
  // primary; a fragment is its own equipment), a shell's pellets one shot as
  // they fly in one tick; grenades and the piercing spine count by their def.
  void after_tick(game::Simulation& sim, const ScenarioInstance& instance) {
    std::set<const Thing*> guns_fired;
    for (Thing* projectile : launched) {
      if (projectile->destroyed || !projectile->projectile_ce.has_value()) continue;
      const std::string& def = projectile->def->def_name;
      if (def.find("Grenade") != std::string::npos || def == "PiercingSpine") {
        ++counts[def];
        continue;
      }
      const Thing* launcher = projectile->projectile_ce->launcher;
      const Pawn* pawn = launcher != nullptr ? as_pawn(*launcher) : nullptr;
      const Thing* weapon = pawn != nullptr ? primary(*pawn) : nullptr;
      if (weapon != nullptr && weapon->fire_modes.has_value() && projectile->projectile_ce->equipment == weapon &&
          guns_fired.insert(weapon).second) {
        ++counts[std::string("shot ") + std::string(enum_name(weapon->fire_modes->current_aim_mode))];
      }
    }
    launched.clear();
    for (const ThingId id : instance.pawns()) {
      const Pawn& pawn = ce_pawn_of(sim, id);
      if (!pawn.spawned) continue;
      if (pawn.combat.ce.suppressable.has_value() && pawn.combat.ce.suppressable->is_suppressed) suppressed.insert(id);
      if (pawn.ai.cur_job.has_value() && pawn.ai.cur_job->def->def_name == "ReloadWeapon") {
        reloads.insert({id, pawn.ai.cur_job->load_id});
      }
    }
  }
};

}  // namespace

TEST_CASE("soak: the Combat Extended library's fights reload, suppress, aim and snap, throw grenades and use the suite") {
  // Over four seeds of each scenario under the vanilla AI, CompFireSelection
  // picks aimed shots and snapshots, magazines run dry and CompReload or
  // JobGiver_CheckReload start reloads, near misses suppress (CompSuppressable),
  // the fireteam's smoke grenadier throws its smoke and the bunker's raiders
  // their grenades (CompOpportunisticSwitch, SuppressionUtility.TryRequestHelp),
  // and the full suite's raiders cast the piercing spine (its CE launch) and
  // use their packs (UseCounter) as the vanilla AI's full suite does.
  std::map<std::string, std::map<std::string, int>> totals;
  for (const std::string_view name : kCeLibraryScenarios) {
    const std::string label(name);
    // On the wired killbox, seed 6 reaches a PiercingSpine cast at tick 2896.
    const std::array<std::uint64_t, 4> seeds{1, 2, 3, name == "ce_raid_full_suite" ? 6u : 4u};
    for (const std::uint64_t seed : seeds) {
      BuiltScenario built = ce_build(ce_library_spec(name), seed);
      game::Simulation& sim = *built.sim;
      CeMechanicsTap tap;
      UseCounter uses(sim, built.instance);
      // UseCounter takes the tap; the mechanics tap reads the spawns through
      // a second listener chained by hand.
      struct Both : WorldListener {
        CeMechanicsTap* mechanics;
        UseCounter* uses;
        void thing_spawned(World& world, Thing& thing) override { mechanics->thing_spawned(world, thing); }
        void ability_activated(World& world, Pawn& caster, const AbilityDef& ability, const LocalTarget& target,
                               const LocalTarget& destination) override {
          uses->ability_activated(world, caster, ability, target, destination);
        }
      } both;
      both.mechanics = &tap;
      both.uses = &uses;
      sim.set_tap(&both);
      run_to_end(sim, built.instance, [&](const game::Simulation& ticked) {
        tap.after_tick(sim, built.instance);
        uses.after_tick(ticked);
      });
      sim.set_tap(nullptr);
      std::map<std::string, int>& total = totals[label];
      for (const auto& [key, count] : tap.counts) total[key] += count;
      total["suppressed pawns"] += static_cast<int>(tap.suppressed.size());
      total["reloads"] += static_cast<int>(tap.reloads.size());
      for (const auto& [def, count] : uses.counts().casts) total["cast " + def] += count;
      for (const auto& [def, count] : uses.counts().packs) total["pack " + def] += count;
      for (const auto& [def, count] : uses.counts().drugs) total["drug " + def] += count;
    }
    std::string line = "ce library uses: " + label + " seeds 1, 2, 3 and " + std::to_string(seeds.back()) + ":";
    for (const auto& [key, count] : totals[label]) line += " " + key + " " + std::to_string(count) + ",";
    std::printf("%s\n", line.c_str());
    std::map<std::string, int>& total = totals[label];
    CHECK(total["shot AimedShot"] > 0);
    // The compact breach room can be resolved before the first reload.
    if (name != "ce_raid_orbital_breach") {
      CHECK(total["shot Snapshot"] > 0);
      CHECK(total["reloads"] > 0);
    }
    const ScenarioSpec checked_spec = ce_library_spec(name);
    if (std::ranges::none_of(checked_spec.teams, is_manhunter_team)) {
      CHECK(total["suppressed pawns"] > 0);
    }
  }
  CHECK(totals["ce_squad_4v4_fireteam"]["CE_Proj_GrenadeSmoke"] > 0);
  CHECK(totals["ce_squad_4v4_fireteam"]["drug GoJuice"] + totals["ce_squad_4v4_fireteam"]["drug Yayo"] > 0);
  CHECK(totals["ce_raid_embrasure_bunker"]["Proj_GrenadeFrag"] + totals["ce_raid_embrasure_bunker"]["CE_Proj_GrenadeSmoke"] > 0);
  CHECK(totals["ce_raid_full_suite"]["cast PiercingSpine"] > 0);
  CHECK(totals["ce_raid_full_suite"]["pack Apparel_PackBroadshield"] > 0);
}
