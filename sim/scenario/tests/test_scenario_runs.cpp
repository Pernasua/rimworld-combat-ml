// The library scenarios and the rwsim-map-1 fixtures (each under the eight
// dihedral transforms in a raid built around it) built into a Simulation by
// make_simulation and run under vanilla control: the instance matches the
// spec (the loadouts included), every hostile pair reaches each other through bashable doors, a
// mirrored arena stays mirrored with mirrored teams, the same seed replays
// the state hash and another seed changes it, and the fight runs 600 ticks
// and more without throwing, shooting once a hostile comes in range.

#include <algorithm>
#include <cstdio>
#include <string>
#include <string_view>

#include "rwsim/ai/lord.hpp"
#include "rwsim/combat/ability.hpp"
#include "rwsim/data/ability_defs.hpp"
#include "rwsim/data/faction_defs.hpp"
#include "rwsim/data/hediff_defs.hpp"
#include "rwsim/data/job_defs.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/pawn_kind_defs.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/health/psychic_entropy.hpp"
#include "rwsim/scenario/pawn_generator.hpp"
#include "rwsim/scenario/pawn_group.hpp"
#include "rwsim/scenario/rng_purposes.hpp"
#include "rwsim/world/faction.hpp"
#include "scenario_run_fixture.hpp"

using namespace rwsim;
using namespace rwsim::scenario;
using namespace rwsim::scenario_test;

namespace {

// The fight runs at least this long (the acceptance length).
constexpr int kRunTicks = 600;
// The state hashes of two runs are compared after this many ticks.
constexpr int kHashTicks = 100;
// The longest a fight may take from a hostile coming in range to its first
// shot: the decision intervals (a drafted colonist's Wait_Combat looks for a
// target every 4 ticks in JobDriver_Wait.CheckForAutoAttack, a turret every
// 15 in TryStartShootSomething, a raider when its current job ends or
// expires), then the weapon's warmup times AimingDelayFactor.
constexpr int kEngageTicks = 300;
// Past kRunTicks a fight runs on while no shot came after a hostile came in
// range, watching for range up to this tick.
constexpr int kWatchTicks = 1500;

// The fight of seed `seed`: built, checked and run; with shot_required, a
// shot must come within the first kRunTicks whatever the range test saw.
void check_fight(const std::string& label, const ScenarioSpec& spec, std::uint64_t seed, bool shot_required = false) {
  BuiltScenario built = build(spec, seed);
  game::Simulation& sim = *built.sim;
  const ScenarioInstance& instance = built.instance;
  CHECK(sim.started());
  CHECK_EQ(instance.seed, seed);
  CHECK_EQ(instance.timeout_ticks, spec.options.timeout_ticks);

  std::string failure;
  if (!hostile_pairs_reach(sim, instance, failure)) test::fail(__FILE__, __LINE__, label + ": " + failure);

  // Mirroring: the map reflects across the midline and an east team with a
  // west team's squads stands on the reflected cells.
  if (instance.layout.mirrored) {
    if (!map_mirrored(sim.world().map())) test::fail(__FILE__, __LINE__, label + ": the map is not mirrored");
    const IntVec2 size = sim.world().map().size();
    for (const TeamInstance& west : instance.teams) {
      if (west.side != TeamSide::West) continue;
      for (const TeamInstance& east : instance.teams) {
        if (east.side != TeamSide::East || east.squads.size() != west.squads.size()) continue;
        for (std::size_t s = 0; s < west.squads.size(); ++s) {
          REQUIRE(east.squads[s].pawns.size() == west.squads[s].pawns.size());
          for (std::size_t p = 0; p < west.squads[s].pawns.size(); ++p) {
            const Cell c = west.squads[s].pawns[p].start.cell;
            if (east.squads[s].pawns[p].start.cell != Cell(size.x - 1 - c.x, c.z)) {
              test::fail(__FILE__, __LINE__, label + ": the east team does not mirror the west team");
            }
          }
        }
      }
    }
  }

  // Determinism: the same seed gives the same hash after kHashTicks, another
  // seed another.
  BuiltScenario again = build(spec, seed);
  BuiltScenario other = build(spec, seed + 1);
  CHECK(again.sim->state_hash() == sim.state_hash());
  CHECK(other.sim->state_hash() != sim.state_hash());
  again.sim->run(kHashTicks);
  other.sim->run(kHashTicks);

  ShotTap tap;
  sim.set_tap(&tap);
  int first_in_range = -1;
  int shots_by_run = 0;
  for (int tick = 1;; ++tick) {
    sim.tick();
    if (tick == kHashTicks) {
      if (again.sim->state_hash() != sim.state_hash()) {
        test::fail(__FILE__, __LINE__, label + ": the same seed does not replay the state hash");
      }
      if (other.sim->state_hash() == sim.state_hash()) {
        test::fail(__FILE__, __LINE__, label + ": another seed gives the same state hash");
      }
    }
    if (first_in_range < 0 && tick <= kWatchTicks && any_hostile_in_range(sim, instance)) first_in_range = tick;
    if (tick == kRunTicks) shots_by_run = tap.shots();
    const bool awaiting_shot = tap.first_shot_tick < 0 && first_in_range >= 0 && tick < first_in_range + kEngageTicks;
    const bool watching = tap.first_shot_tick < 0 && first_in_range < 0 && tick < kWatchTicks;
    if (tick >= kRunTicks && !awaiting_shot && !watching) break;
  }
  std::printf("scenario run: %s (seed %llu): first hostile in range at tick %d, first shot at tick %d, %d shots by "
              "tick %d\n",
              label.c_str(), static_cast<unsigned long long>(seed), first_in_range, tap.first_shot_tick, shots_by_run,
              kRunTicks);
  // A hostile in range brings a shot within kEngageTicks; in range early
  // enough, the shot comes within the 600 ticks.
  if (first_in_range >= 0 &&
      (tap.first_shot_tick < 0 || tap.first_shot_tick > first_in_range + kEngageTicks)) {
    test::fail(__FILE__, __LINE__, label + ": no shot within " + std::to_string(kEngageTicks) +
                                       " ticks of a hostile coming in range");
  }
  if ((shot_required || (first_in_range >= 0 && first_in_range + kEngageTicks <= kRunTicks)) && shots_by_run == 0) {
    test::fail(__FILE__, __LINE__, label + ": no shot in the first 600 ticks");
  }
  sim.set_tap(nullptr);
}

// The pawn holds the loadout its spec asks for: the apparel worn, the
// psylink level and the listed psycasts, the genes and xenotype, the drug
// doses (in the inventory, or in hand when the assault lord's duty started a
// drug job as it took the pawn).
void check_loadout(const std::string& label, const Pawn& pawn, const PawnSpec& spec) {
  const auto fail = [&](const std::string& what) { test::fail(__FILE__, __LINE__, label + ": " + describe(pawn) + " " + what); };
  for (const ApparelSpec& apparel : spec.apparel) {
    if (std::ranges::none_of(pawn.apparel, [&](const Thing* t) { return t->def->def_name == apparel.def; })) {
      fail("does not wear " + apparel.def);
    }
  }
  if (spec.psycasts.has_value()) {
    if (health::psylink_level(pawn) != spec.psycasts->psylink_level) fail("has another psylink level");
    if (spec.psycasts->abilities.has_value()) {
      std::vector<std::string> held;
      for (const AbilityState& ability : pawn.combat.abilities.abilities) {
        if (ability.def->is_psycast()) held.push_back(ability.def->def_name);
      }
      std::vector<std::string> wanted = *spec.psycasts->abilities;
      std::ranges::sort(held);
      std::ranges::sort(wanted);
      if (held != wanted) fail("holds other psycasts");
    }
  }
  for (const std::string& gene : spec.genes) {
    if (std::ranges::none_of(pawn.genes, [&](const GeneRecord& g) { return g.def->def_name == gene; })) {
      fail("lacks the gene " + gene);
    }
  }
  if (!spec.xenotype.empty() && (pawn.xenotype == nullptr || pawn.xenotype->def_name != spec.xenotype)) {
    fail("is not a " + spec.xenotype);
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

// The instance a library scenario gives: its teams, factions, roles, seats,
// pawns, lords, drafts, loadouts and objectives.
void check_library_instance(std::string_view name) {
  const ScenarioSpec spec = library_spec(name);
  BuiltScenario built = build(spec, 5);
  game::Simulation& sim = *built.sim;
  World& world = sim.world();
  const ScenarioInstance& instance = built.instance;
  const std::string label(name);
  CHECK_EQ(instance.name, label);
  REQUIRE(instance.teams.size() == spec.teams.size());
  const bool raid = spec.raid.has_value() || defending_team(spec, *vanilla_pack()) >= 0;
  for (std::size_t t = 0; t < spec.teams.size(); ++t) {
    const TeamSpec& team_spec = spec.teams[t];
    const TeamInstance& team = instance.teams[t];
    const bool manhunter = is_manhunter_team(team_spec);
    const Faction* faction = world.find_faction(team.faction);
    if (manhunter) {
      CHECK(faction == nullptr);
      CHECK_EQ(team.faction, kNoFaction);
      CHECK_EQ(team.faction_def, std::string());
    } else {
      REQUIRE(faction != nullptr);
      CHECK_EQ(faction->def->def_name, team_spec.faction);
      CHECK_EQ(team.faction_def, team_spec.faction);
    }
    const bool player = faction != nullptr && faction->def->is_player;
    CHECK(team.seat == (player ? TeamSeat::Colonist : TeamSeat::Raider));
    CHECK(team.role == (!raid ? TeamRole::Skirmisher : (player ? TeamRole::Defender : TeamRole::Attacker)));
    if (team.role == TeamRole::Attacker) CHECK(team.objectives == std::vector<Cell>{instance.layout.colony_center});
    if (team.role == TeamRole::Skirmisher) CHECK(team.objectives.empty());
    if (team.role == TeamRole::Defender) CHECK(team.objectives.size() == 1u);
    REQUIRE(team.squads.size() == team_spec.squads.size());
    for (std::size_t s = 0; s < team.squads.size(); ++s) {
      const SquadSpec& squad_spec = team_spec.squads[s];
      const SquadInstance& squad = team.squads[s];
      CHECK_EQ(squad.control, squad_spec.control);
      CHECK(squad.lord == squad_spec.lord);
      CHECK(squad.center.is_valid());
      CHECK_EQ(squad.lords.empty(), squad_spec.lord == SquadLord::None);
      if (squad_spec.manhunter) {
        REQUIRE(squad.pawns.size() >= 2u);
        if (squad_spec.manhunter_max_count.has_value()) {
          CHECK(static_cast<int>(squad.pawns.size()) <= *squad_spec.manhunter_max_count);
        }
        const HediffDef& scaria = world.pack().get<HediffDef>("Scaria");
        for (const PawnInstance& instance_pawn : squad.pawns) {
          const Pawn& pawn = pawn_of(sim, instance_pawn.pawn);
          CHECK(pawn.spawned);
          CHECK_EQ(pawn.faction, kNoFaction);
          CHECK(race_props(pawn).animal());
          CHECK(health::has_hediff(pawn, scaria));
          REQUIRE(pawn.mental_state_def() != nullptr);
          CHECK_EQ(pawn.mental_state_def()->def_name, std::string("ManhunterPermanent"));
          CHECK(pawn.position == instance_pawn.start.cell);
          CHECK_EQ(instance_pawn.lord, kNoLord);
          CHECK_EQ(instance.team_of(instance_pawn.pawn), static_cast<int>(t));
        }
        continue;
      }
      // A points squad's pawns are a Combat group of its faction: kinds of
      // the faction's Combat pawn group makers, drawn.
      if (squad_spec.points.has_value()) {
        REQUIRE(!squad.pawns.empty());
        for (const PawnInstance& instance_pawn : squad.pawns) {
          const Pawn& pawn = pawn_of(sim, instance_pawn.pawn);
          CHECK(pawn.spawned);
          CHECK_EQ(pawn.faction, team.faction);
          CHECK(pawn.position == instance_pawn.start.cell);
          CHECK_EQ(instance_pawn.kind, pawn.kind_def->def_name);
          CHECK_EQ(instance_pawn.vip_value, 0.0f);
          bool combat_option = false;
          for (const PawnGroupMaker& maker : faction->def->pawn_group_makers) {
            if (maker.kind_def == nullptr || maker.kind_def->def_name != "Combat") continue;
            for (const PawnGenOption& option : maker.options) combat_option |= option.kind == pawn.kind_def;
          }
          CHECK(combat_option);
          const Lord* lord = lord_of(sim.ai(), pawn);
          CHECK_EQ(instance_pawn.lord, lord != nullptr ? lord->load_id : kNoLord);
          CHECK_EQ(instance.team_of(instance_pawn.pawn), static_cast<int>(t));
        }
        continue;
      }
      if (spec.chaos_kits.has_value()) {
        CHECK(squad.pawns.size() >= 4u);
        CHECK(squad.pawns.size() <= 8u);
        CHECK(squad.pawns.size() == instance.teams[1 - t].squads[s].pawns.size());
        continue;
      }
      REQUIRE(squad.pawns.size() == squad_spec.pawns.size());
      for (std::size_t p = 0; p < squad.pawns.size(); ++p) {
        const PawnInstance& instance_pawn = squad.pawns[p];
        const Pawn& pawn = pawn_of(sim, instance_pawn.pawn);
        CHECK(pawn.spawned);
        CHECK_EQ(pawn.faction, team.faction);
        CHECK(pawn.position == instance_pawn.start.cell);
        CHECK_EQ(pawn.kind_def->def_name, squad_spec.pawns[p].kind);
        CHECK_EQ(instance_pawn.kind, squad_spec.pawns[p].kind);
        CHECK_EQ(instance_pawn.vip_value, squad_spec.pawns[p].vip_value);
        CHECK_EQ(pawn.drafted, squad_spec.drafted);
        if (squad_spec.drafted) CHECK(pawn.fire_at_will);
        if (!squad_spec.pawns[p].weapon.empty()) {
          const Thing* weapon = primary(pawn);
          REQUIRE(weapon != nullptr);
          CHECK_EQ(weapon->def->def_name, squad_spec.pawns[p].weapon);
          CHECK_EQ(pawn.equipment.size(), 1u);
        }
        check_loadout(label, pawn, squad_spec.pawns[p]);
        const Lord* lord = lord_of(sim.ai(), pawn);
        CHECK_EQ(instance_pawn.lord, lord != nullptr ? lord->load_id : kNoLord);
        CHECK_EQ(instance.team_of(instance_pawn.pawn), static_cast<int>(t));
      }
    }
  }
  // The raid arrived by the spec's groups; one lord per arrival group (none for manhunters).
  if (const int raiders = raid_team(spec); raiders >= 0) {
    REQUIRE(instance.raid.has_value());
    std::vector<LordId> lords;
    for (const SquadInstance& squad : instance.teams[static_cast<std::size_t>(raiders)].squads) {
      for (const LordId lord : squad.lords) {
        if (std::ranges::find(lords, lord) == lords.end()) lords.push_back(lord);
      }
    }
    const std::size_t expected_lords =
        is_manhunter_team(spec.teams[static_cast<std::size_t>(raiders)]) ? 0u : instance.raid->groups.size();
    CHECK_EQ(lords.size(), expected_lords);
  }
}

// What the pawn generator gave a pawn: kind, gender, age, xenotype,
// backstories, skills with passions, traits, gear and hediffs.
std::string make_up(const Pawn& pawn) {
  std::string out = pawn.kind_def->def_name + " gender " + std::to_string(static_cast<int>(pawn.gender)) + " age " +
                    std::to_string(pawn.age_biological_ticks);
  out += " xenotype " + (pawn.xenotype != nullptr ? pawn.xenotype->def_name : std::string("-"));
  out += " story " + (pawn.childhood != nullptr ? pawn.childhood->def_name : std::string("-")) + "/" +
         (pawn.adulthood != nullptr ? pawn.adulthood->def_name : std::string("-"));
  for (const SkillRecord& skill : pawn.skills) {
    out += " " + skill.def->def_name + "=" + std::to_string(skill.level) + "/" +
           std::to_string(static_cast<int>(skill.passion));
  }
  for (const TraitRecord& trait : pawn.traits) out += " trait " + trait.def->def_name + std::to_string(trait.degree);
  const auto gear = [&](const char* label, const std::vector<Thing*>& things) {
    for (const Thing* thing : things) {
      out += std::string(" ") + label + " " + thing->def->def_name + "/" +
             (thing->stuff != nullptr ? thing->stuff->def_name : std::string("-"));
    }
  };
  gear("apparel", pawn.apparel);
  gear("equipment", pawn.equipment);
  gear("inventory", pawn.inventory);
  for (const HediffRecord& hediff : pawn.health.hediffs) out += " hediff " + hediff.def->def_name;
  return out;
}

}  // namespace

TEST_CASE("scenario library: a skirmish fields the same squads for two hostile factions that generate pawns alike") {
  // DESIGN.md "Training > Scenarios": a skirmish is symmetric, the same gear
  // distribution on mirrored sides. Each skirmish's teams list the same
  // kinds, weapons and lords; their factions are two FactionDefs whose
  // generation fields agree (Pirate and CannibalPirate differ only in
  // requiredMemes, which the sim does not model), so a kind drawn from the
  // same stream under either faction comes out the same pawn.
  int skirmishes = 0;
  for (const std::string_view name : kLibraryScenarios) {
    const ScenarioSpec spec = library_spec(name);
    if (spec.raid.has_value() || defending_team(spec, *vanilla_pack()) >= 0) continue;
    // The mechanoid skirmish intentionally pits different forces on even ground.
    if (std::ranges::any_of(spec.teams, [](const TeamSpec& team) { return team.faction == "Mechanoid"; })) continue;
    ++skirmishes;
    const std::string label(name);
    REQUIRE(spec.teams.size() == 2u);
    CHECK(spec.map.mirror);
    CHECK(spec.teams[0].side == TeamSide::West);
    CHECK(spec.teams[1].side == TeamSide::East);
    CHECK(spec.teams[0].squads == spec.teams[1].squads);
    CHECK(spec.teams[0].faction != spec.teams[1].faction);
    BuiltScenario built = build(spec, 7);
    World& world = built.sim->world();
    const Faction* west = world.find_faction(built.instance.teams[0].faction);
    const Faction* east = world.find_faction(built.instance.teams[1].faction);
    CHECK(hostile_to(west, east));
    for (const SquadSpec& squad : spec.teams[0].squads) {
      for (const PawnSpec& listed : squad.pawns) {
        const PawnKindDef& kind = world.pack().get<PawnKindDef>(listed.kind);
        for (int entity = 1000; entity < 1004; ++entity) {
          Rand west_rand = world.rand(rng_purpose::kPawnGen, ThingId{entity});
          Rand east_rand = world.rand(rng_purpose::kPawnGen, ThingId{entity});
          const Pawn& a = generate_pawn(
              world, group_member_request(world, kind, west, RaidStrategy::ImmediateAttack, nullptr), west_rand);
          const Pawn& b = generate_pawn(
              world, group_member_request(world, kind, east, RaidStrategy::ImmediateAttack, nullptr), east_rand);
          if (make_up(a) != make_up(b)) {
            test::fail(__FILE__, __LINE__, label + ": " + listed.kind + " differs by faction: " + make_up(a) +
                                               " versus " + make_up(b));
          }
        }
      }
    }
  }
  CHECK_EQ(skirmishes, 9);
  // The comparison sees a faction's generation fields: under OutlanderRough
  // (Outlander backstories, another xenotype set) the same streams give
  // other pawns.
  BuiltScenario built = build(library_spec("duel_pistols"), 7);
  World& world = built.sim->world();
  const Faction* pirates = world.find_faction(built.instance.teams[0].faction);
  Faction& outlanders = world.make_faction(&world.pack().get<FactionDef>("OutlanderRough"), "OutlanderRough");
  for (Faction& other : world.factions()) {
    if (&other != &outlanders) set_relation(outlanders, other, -100, FactionRelationKind::Hostile);
  }
  const PawnKindDef& gunner = world.pack().get<PawnKindDef>("Mercenary_Gunner");
  int differing = 0;
  for (int entity = 1000; entity < 1004; ++entity) {
    Rand pirate_rand = world.rand(rng_purpose::kPawnGen, ThingId{entity});
    Rand outlander_rand = world.rand(rng_purpose::kPawnGen, ThingId{entity});
    const Pawn& a = generate_pawn(
        world, group_member_request(world, gunner, pirates, RaidStrategy::ImmediateAttack, nullptr), pirate_rand);
    const Pawn& b = generate_pawn(
        world, group_member_request(world, gunner, &outlanders, RaidStrategy::ImmediateAttack, nullptr),
        outlander_rand);
    if (make_up(a) != make_up(b)) ++differing;
  }
  CHECK(differing > 0);
}

TEST_CASE("scenario library: every scenario builds the instance its spec describes") {
  for (const std::string_view name : kLibraryScenarios) check_library_instance(name);
}

TEST_CASE("scenario library: duel_pistols builds, reaches, mirrors, replays and fights 600 ticks") {
  check_fight("duel_pistols", library_spec("duel_pistols"), 21);
}

TEST_CASE("scenario library: duel_cover builds, reaches, mirrors, replays and fights 600 ticks") {
  check_fight("duel_cover", library_spec("duel_cover"), 21);
}

TEST_CASE("scenario library: manhunter pack scenarios generate vanilla packs with Scaria and engage colonists") {
  check_fight("raid_manhunter_pack", library_spec("raid_manhunter_pack"), 11);
  check_fight("raid_manhunter_killbox", library_spec("raid_manhunter_killbox"), 12);
}

TEST_CASE("scenario library: raid_mortar_battery mans mortars and launches live overhead shells") {
  const ScenarioSpec spec = library_spec("raid_mortar_battery");
  check_fight("raid_mortar_battery", spec, 21);
  BuiltScenario built = build(spec, 21);
  game::Simulation& sim = *built.sim;
  int mortar_shells_launched = 0;
  for (int tick = 0; tick < 1800; ++tick) {
    sim.tick();
    for (const auto& thing : sim.world().things()) {
      if (thing->def->def_name == "Bullet_Shell_HighExplosive" && thing->spawned) {
        ++mortar_shells_launched;
        break;
      }
    }
    if (mortar_shells_launched > 0) break;
  }
  CHECK(mortar_shells_launched > 0);
}

TEST_CASE("scenario library: squad_2v2_walls builds, reaches, mirrors, replays and fights 600 ticks") {
  check_fight("squad_2v2_walls", library_spec("squad_2v2_walls"), 21);
}

TEST_CASE("scenario library: squad_4v4_rooms builds, reaches, mirrors, replays and fights 600 ticks") {
  check_fight("squad_4v4_rooms", library_spec("squad_4v4_rooms"), 21);
}

TEST_CASE("scenario library: team_8v8_chokepoint builds, reaches, mirrors, replays and fights 600 ticks") {
  check_fight("team_8v8_chokepoint", library_spec("team_8v8_chokepoint"), 21);
}

TEST_CASE("scenario library: raid_6_vs_4_colonists builds, reaches, replays and shoots within 600 ticks") {
  // The colonists hold the sandbagged slits of the defended east line, which
  // the raid meets first from the east edge.
  check_fight("raid_6_vs_4_colonists", library_spec("raid_6_vs_4_colonists"), 21, true);
  check_fight("raid_6_vs_4_colonists", library_spec("raid_6_vs_4_colonists"), 22, true);
}

TEST_CASE("scenario library: raid_killbox_8v5 builds, reaches, replays and fights 600 ticks") {
  check_fight("raid_killbox_8v5", library_spec("raid_killbox_8v5"), 21);
}

TEST_CASE("scenario library: raid_bunker_6v4 builds, reaches, replays and fights 600 ticks") {
  check_fight("raid_bunker_6v4", library_spec("raid_bunker_6v4"), 21);
}

TEST_CASE("scenario library: squad_4v4_full_suite builds, reaches, mirrors, replays and fights 600 ticks") {
  check_fight("squad_4v4_full_suite", library_spec("squad_4v4_full_suite"), 21);
}

TEST_CASE("scenario library: raid_killbox_full_suite builds, reaches, replays and fights 600 ticks") {
  check_fight("raid_killbox_full_suite", library_spec("raid_killbox_full_suite"), 21);
}

TEST_CASE("scenario library: the realistic raids build, reach, replay and fight 600 ticks") {
  // An outlander raid on the defended wall line, a tribal raid on the
  // killbox and a hostile Empire raid on the bunker: each a Combat group of
  // its faction's points against five colonists.
  for (const std::string_view name : {"raid_walls_outlanders", "raid_killbox_tribals", "raid_bunker_imperials"}) {
    check_fight(std::string(name), library_spec(name), 21);
  }
}

TEST_CASE("scenario map files: sample_base under all eight transforms builds, reaches, replays and fights") {
  for (int t = 0; t < kDihedralTransforms; ++t) {
    check_fight("sample_base t" + std::to_string(t), map_file_raid("maps/sample_base.json", t), 31);
  }
}

TEST_CASE("scenario map files: the imported prefab under all eight transforms builds, reaches, replays and fights") {
  for (int t = 0; t < kDihedralTransforms; ++t) {
    check_fight("imported_prefab_base t" + std::to_string(t),
                map_file_raid("maps/samples/imported_prefab_base.json", t), 31);
  }
}
