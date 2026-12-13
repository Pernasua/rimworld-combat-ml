// Golden raids with observations: a killbox and a bunker breach arena on a
// Simulation (raiders on LordJob_AssaultColony against defenders on
// LordJob_DefendPoint, every pawn on the game's Humanlike trees), and the
// raid_killbox_8v5 and raid_bunker_6v4 library scenarios built through
// make_simulation. Every tick's Simulation::state_hash() is folded into one
// FNV-1a 64 digest, and at each checkpoint every spawned participant's
// observation (the feature, token mask and action mask buffers, byte for
// byte) is folded into a second. The digests were recorded on main at
// f6f8c7b, before the performance work (the bunker raid's colonists beat
// fires); an optimization leaves results bit-identical, so every digest
// stays. The bunker arena's and the two library raids' digests were recorded
// again when the bunker's doors came to stand open and held open and the
// library raids were rebalanced (docs/scenario.md "Balance"): those are
// changes of the fights, not of the rules. The seed 21 state digests of both
// library raids were recorded again when the state hash came to cover the
// pawns' abilities (each fight has a Yttakin raider with AnimalWarcall); their
// observations did not move. The raid_killbox_8v5 seed 21 state digest was
// recorded again when worn utility packs came to give their verbs and carry
// their charges (a generated raider wears one, unused in these ticks); its
// observations did not move. Every digest was recorded again when a downed or
// dead pawn came to drop its gear (Pawn.DropAndForbidEverything), which the
// sim had deferred. Every state digest, and the arena raids' observations,
// were recorded again when the game's damage workers came to follow the
// decompile; the library raids' observations did not move. Every digest
// that moved was recorded again when the path follower came to follow the
// decompile (Pawn_PathFollower's last-node TrySetNewPathRequest, blocked
// cells, NeedNewPath and collision branch, PawnUtility.PawnBlockingPathAt and
// the path finder's blocked pawns): the arena raids' states part by tick 500
// (bunker seed 13 from tick 1000), the library raids' from tick 1500
// (raid_killbox_8v5 seed 21) and 1000 (raid_bunker_6v4 seed 22) or not at all
// (raid_killbox_8v5 seed 22, raid_bunker_6v4 seed 21), and every fight's
// observations from tick 500, as the travel costs they read count the
// pawns the path finder now counts. The raid_bunker_6v4 digests were
// recorded again when its raid was retuned into the raids' band with the
// path follower (a Drifter for its third Scavenger, docs/scenario.md
// "Balance"): its pawns differ from generation on, a change of the fight,
// not of the rules. A mismatch prints the digests this build gives.
// The v1 killbox seed 4 observation digests from tick 2000 onward were
// recorded again when spawned ground explosive items (such as a dropped
// Weapon_GrenadeFrag) came to appear in the structure rows as targetable
// power_or_explosive threats; its state hashes did not move.
// Each observation is also built through an observation cache kept for the
// whole run (the sight tables across checkpoints, the stat memo installed)
// and must give the same bytes.
//
// The build writes schema v2; the observation digests fold its projection
// onto v1 (project_observation), so they pin v1 as it was: the projected
// bytes equal the v1 build's that recorded the digests. The arena raids hold
// no v2 mechanic (no psylink, pack, smoke, shield bubble or covered ability),
// so their v2 observations have no ability row; the library raids' raiders
// wear the utility packs pawn generation gives them (ability rows the
// projection drops), and the Yttakin's AnimalWarcall is uncovered and hidden.

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "env_fixture.hpp"
#include "library_scenario.hpp"
#include "rwsim/ai/ai.hpp"
#include "golden_observations.hpp"
#include "rwsim/game/simulation.hpp"
#include "rwsim/test/test.hpp"

using namespace rwsim;
using namespace rwsim::env;
using namespace rwsim::env_test;

namespace {

constexpr int kTicks = 3000;
constexpr int kLibraryTicks = 2000;

// The builders without and with a cache, their buffers, and the projection
// onto v1.
struct Observers {
  ObservationBuilder builder;
  Buffers buffers{ObservationSchema::v2()};
  ObservationCache cache;
  ObservationBuilder cached_builder;
  Buffers cached{ObservationSchema::v2()};
  Buffers v1{ObservationSchema::v1()};
};

// Every spawned participant's observation, in the given order, built with
// and without the cache: the uncached build reads the stat source itself.
void observe_all(World& world, const EpisodeView& episode, const std::vector<Pawn*>& participants, Observers& o,
                 GoldenObservations& observations, bool without_abilities) {
  for (Pawn* pawn : participants) {
    observations.participant(*pawn);
    if (!pawn->spawned) continue;
    {
      const ObservationCache::StatScope stats(&o.cache, world);
      o.cached_builder.build(world, episode, *pawn, o.cached.view(), &o.cache);
    }
    Buffers& buffers = o.buffers;
    o.builder.build(world, episode, *pawn, buffers.view());
    CHECK(o.cached.features == buffers.features);
    CHECK(o.cached.token_mask == buffers.token_mask);
    CHECK(o.cached.action_mask == buffers.action_mask);
    const ObservationSchema& v2 = ObservationSchema::v2();
    if (without_abilities) {
      CHECK_EQ(buffers.token_mask[static_cast<std::size_t>(v2.family("ability").mask_offset)], 0);
      CHECK_EQ(buffers.token_mask[static_cast<std::size_t>(v2.family("ability_cell").mask_offset)], 0);
      CHECK_EQ(buffers.action_mask[static_cast<std::size_t>(ActionKind::UseAbility)], 0);
    }
    project_observation(v2, ObservationSchema::v1(), buffers.view(), o.v1.view());
    observations.observation(world.tick(), pawn->id, o.v1);
  }
}

// Runs the started Simulation for the ticks, folding every tick's state hash
// and the observations at tick 0 and at each checkpoint.
std::vector<std::uint64_t> run_observed(game::Simulation& sim, const EpisodeView& episode,
                                        const std::vector<Pawn*>& participants, int ticks, bool without_abilities,
                                        GoldenObservations& observations) {
  Observers observers;
  return run_golden(sim, ticks, observations, [&] {
    observe_all(sim.world(), episode, participants, observers, observations, without_abilities);
  });
}

struct Raid {
  std::shared_ptr<const DataPack> pack = world_test::vanilla_pack();
  game::Simulation sim;
  World& world;
  Faction* pirates = nullptr;
  Faction* outlanders = nullptr;
  scenario::ArenaLayout layout;
  std::vector<Pawn*> raiders;
  std::vector<Pawn*> defenders;
  EpisodeView episode;

  Raid(const scenario::MapPlan& plan, std::uint64_t seed) : sim(pack, seed), world(sim.world()) {
    Faction& colony = world.make_faction(&pack->get<FactionDef>("PlayerColony"), "Colony");
    pirates = &world.make_faction(&pack->get<FactionDef>("Pirate"), "Pirates");
    outlanders = &world.make_faction(&pack->get<FactionDef>("OutlanderCivil"), "Outlanders");
    set_relation(colony, *pirates, -100, FactionRelationKind::Hostile);
    set_relation(*outlanders, *pirates, -100, FactionRelationKind::Hostile);
    set_relation(*outlanders, colony, 0, FactionRelationKind::Neutral);
    layout = scenario::materialize_map(world, plan, {outlanders->id, pirates->id});
  }

  // A 30-year-old human of the faction's usual kind with Shooting and Melee 8,
  // the weapon equipped, spawned through the Simulation.
  Pawn& spawn_human(const Faction& faction, Cell cell, std::string_view weapon, std::string_view stuff = {}) {
    const PawnKindDef& kind = pack->get<PawnKindDef>(&faction == pirates ? "Pirate" : "Town_Guard");
    Pawn& pawn = *as_pawn(make_thing(world, kind.race));
    pawn.kind_def = &kind;
    pawn.faction = faction.id;
    pawn.age_biological_ticks = static_cast<std::int64_t>(30.0 * ticks::kPerYear);
    pawn.skills.push_back(SkillRecord{&pack->get<SkillDef>("Shooting"), 8});
    pawn.skills.push_back(SkillRecord{&pack->get<SkillDef>("Melee"), 8});
    Thing& gun = make_thing(world, &pack->get<ThingDef>(weapon), stuff.empty() ? nullptr : &pack->get<ThingDef>(stuff));
    pawn.equipment.push_back(&gun);
    gun.holder = &pawn;
    sim.spawn(pawn, cell);
    return pawn;
  }

  // Starts the Simulation, makes the lords and the episode of the two teams.
  void start() {
    sim.start();
    make_lord(world, sim.ai(), *pirates,
              std::make_unique<LordJob_AssaultColony>(pirates, false, true, false, false, false), raiders);
    make_lord(world, sim.ai(), *outlanders, std::make_unique<LordJob_DefendPoint>(layout.colony_center), defenders);
    episode.teams.push_back(team_of("raiders", TeamRole::Attacker, Seat::Raider, raiders));
    episode.teams.push_back(team_of("defenders", TeamRole::Defender, Seat::Ally, defenders));
    episode.teams[0].objectives = {layout.colony_center};
    episode.teams[1].objectives = {layout.colony_center};
    episode.timeout_ticks = 18000;
    for (const scenario::TaggedThing& tagged : layout.tagged_things) {
      if (tagged.tag == "high_value") episode.high_value_things.push_back(tagged.thing);
    }
  }

  std::vector<std::uint64_t> run(GoldenObservations& observations) {
    std::vector<Pawn*> participants = raiders;
    participants.insert(participants.end(), defenders.begin(), defenders.end());
    return run_observed(sim, episode, participants, kTicks, true, observations);
  }
};

// Eight raiders (rifles, autopistols, frag grenades and steel knives) from the
// west edge against five defenders (bolt-action and assault rifles) in the
// killbox, its turrets powered.
std::vector<std::uint64_t> killbox(std::uint64_t seed, GoldenObservations& observations) {
  Raid raid(arena_plan(scenario::ArenaGenerator::Killbox, 60, seed), seed);
  const char* raider_guns[] = {"Gun_AssaultRifle", "Gun_Autopistol", "Weapon_GrenadeFrag", "MeleeWeapon_Knife"};
  for (int i = 0; i < 8; ++i) {
    raid.raiders.push_back(&raid.spawn_human(*raid.pirates, {2 + (i % 4), 20 + 2 * (i / 4) + i % 2}, raider_guns[i % 4],
                                             i % 4 == 3 ? "Steel" : ""));
  }
  for (int i = 0; i < 5; ++i) {
    const Cell cell = raid.layout.defender_zone[static_cast<std::size_t>(i * 7)];
    raid.defenders.push_back(
        &raid.spawn_human(*raid.outlanders, cell, i % 2 == 0 ? "Gun_BoltActionRifle" : "Gun_AssaultRifle"));
  }
  raid.start();
  return raid.run(observations);
}

// Six raiders (rifles, a shotgun, a molotov and a steel longsword) from the
// west zone against four defenders inside the bunker.
std::vector<std::uint64_t> bunker(std::uint64_t seed, GoldenObservations& observations) {
  Raid raid(arena_plan(scenario::ArenaGenerator::BunkerBreach, 60, seed), seed);
  const char* raider_guns[] = {"Gun_AssaultRifle", "Gun_PumpShotgun", "Weapon_GrenadeMolotov", "MeleeWeapon_LongSword",
                               "Gun_AssaultRifle", "Gun_Autopistol"};
  const std::vector<Cell>& west = raid.layout.west_zone;
  for (int i = 0; i < 6; ++i) {
    const Cell cell = west[static_cast<std::size_t>(i) * west.size() / 6];
    raid.raiders.push_back(&raid.spawn_human(*raid.pirates, cell, raider_guns[i], i == 3 ? "Steel" : ""));
  }
  const std::vector<Cell>& zone = raid.layout.defender_zone;
  for (int i = 0; i < 4; ++i) {
    const Cell cell = zone[static_cast<std::size_t>(i) * zone.size() / 4];
    raid.defenders.push_back(
        &raid.spawn_human(*raid.outlanders, cell, i % 2 == 0 ? "Gun_AssaultRifle" : "Gun_BoltActionRifle"));
  }
  raid.start();
  return raid.run(observations);
}

// A library scenario built through make_simulation and run for 2000 ticks.
std::vector<std::uint64_t> library(std::string_view name, std::uint64_t seed, GoldenObservations& observations) {
  scenario::BuiltScenario built = build_library_scenario(name, seed);
  return run_observed(*built.sim, episode_of(built.instance), participants_of(built), kLibraryTicks, false, observations);
}

}  // namespace

TEST_CASE("golden: killbox raids keep their state hashes and observation bytes") {
  check_golden("v1 killbox seed 4", [](GoldenObservations& obs) { return killbox(4, obs); },
               {{0xe250010236ff826aull, 0x96f3ff03f55852a3ull, 0x9023b36b5d869e5aull, 0x523c087bbfd53f88ull,
                 0x5ac88339138bcdb5ull, 0x1090384c47bc7dc6ull},
                {0x53ddf7f1de5d473cull, 0x7d1c4eabb85c5f59ull, 0x00b3ee861d4e480full, 0x00e6e33c856a78eeull,
                 0x1203f2fdee477f71ull, 0x0cd1c936e974fb02ull, 0xbd2ce03bbcfc927dull}});
  check_golden("v1 killbox seed 9", [](GoldenObservations& obs) { return killbox(9, obs); },
               {{0x65d5b4aea491d01bull, 0x1915bf3ba4463cb9ull, 0x963abf3ec3db012eull, 0x5c498333777a1976ull,
                 0x4339bab9e38012d3ull, 0x17a0ad5bd7b30238ull},
                {0x13ceeefe762c54c2ull, 0x4dd8d83d0d4946fdull, 0x314cc00f8f6926a2ull, 0xcd07762f84a795e9ull,
                 0x26945f37dfc1593cull, 0xad23bba6b0bcb008ull, 0x1defa357d46f8d77ull}});
}

TEST_CASE("golden: bunker breach raids keep their state hashes and observation bytes") {
  check_golden("v1 bunker seed 13", [](GoldenObservations& obs) { return bunker(13, obs); },
               {{0xcf0fea6afe4c13b0ull, 0x99eb9669a59694baull, 0xc65a6bfdda4a1cf1ull, 0x7b5643331a1a96aaull,
                 0x7ad3c282034ce004ull, 0x4f1c99417bac9ed2ull},
                {0x95f48ca4c722f7a1ull, 0x3f6634a0e12f76f1ull, 0x73f45c264a6b6727ull, 0xdfd015958787f0e1ull,
                 0xcdf6e2e11b32863aull, 0x5c94c0a15eecb17bull, 0x6e115893db023d49ull}});
  check_golden("v1 bunker seed 14", [](GoldenObservations& obs) { return bunker(14, obs); },
               {{0x63d224c69cd75269ull, 0x9604143964c4f868ull, 0xa99ee72184dcf743ull, 0x044d2c647d51642aull,
                 0x13db30458295c3baull, 0x70d0a8cf993292a9ull},
                {0xa62050927c336454ull, 0x4fd0f92310243c8bull, 0x2fe960ac92de62a5ull, 0x0d46219fe8fa221full,
                 0x97bd92ddf525ba08ull, 0x8785f6497f994aeeull, 0xffef35b17b6ef9f4ull}});
}

TEST_CASE("golden: the killbox and bunker library raids keep their state hashes and observation bytes") {
  check_golden("v1 raid_killbox_8v5 seed 21",
               [](GoldenObservations& obs) { return library("raid_killbox_8v5", 21, obs); },
               {{0x42d3a0334cda1afeull, 0x4a44221d2f7a2763ull, 0x213cf0a326b08c89ull, 0xbdde6d4272c69134ull},
                {0x0f2f2670eec294a0ull, 0x00bf68135c9bd84dull, 0x2f4045ef41d32b36ull, 0xacdc1e5fa54cae76ull,
                 0xdfd22e3ce811e53aull}});
  check_golden("v1 raid_killbox_8v5 seed 22",
               [](GoldenObservations& obs) { return library("raid_killbox_8v5", 22, obs); },
               {{0x6ea8846cb15986c2ull, 0xab399e236582d415ull, 0xe22b7686c6021b21ull, 0x60cf6dcc300837b2ull},
                {0x6045e3149e1a4d2full, 0x91567318ac1a93b9ull, 0x9e4535d6e79a1efcull, 0x6cb052bf01640b30ull,
                 0x2b1a18bfb0b79d9cull}});
  check_golden("v1 raid_bunker_6v4 seed 21",
               [](GoldenObservations& obs) { return library("raid_bunker_6v4", 21, obs); },
               {{0x90b1a7d696007b00ull, 0x054fbd4ab8cbcdc8ull, 0x131bfd9c8026aa8full, 0x17bb0b909ad76d36ull},
                {0x5a2962952c032ba0ull, 0x25df05a29836cc1cull, 0x67aafbec2c12f2c3ull, 0x90a759eeeadcef28ull,
                 0xa7b1970e313db47aull}});
  check_golden("v1 raid_bunker_6v4 seed 22",
               [](GoldenObservations& obs) { return library("raid_bunker_6v4", 22, obs); },
               {{0x7ac1000bec75bd0cull, 0x9d41a07dc2e8bad2ull, 0x5ef6a45843b112baull, 0x0226142fa902dea1ull},
                {0x13476a86a4d03beeull, 0x969642bde43c1b94ull, 0x380ba02322270e81ull, 0x29395d6d6943d07aull,
                 0x428b0f39eabdea57ull}});
}
