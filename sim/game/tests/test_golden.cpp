// Golden state hashes: fights whose Simulation::state_hash() of every tick
// (and of the state after the lords are made) is folded into one FNV-1a 64
// digest, kept at checkpoints. The digests were recorded on main at f6f8c7b,
// before the performance work; an optimization leaves results bit-identical,
// so every digest stays. Every digest was recorded again when a downed or
// dead pawn came to drop its gear (Pawn.DropAndForbidEverything: the
// equipment forbidden, the inventory, the dropped weapon remembered), which
// the sim had deferred: a change of the fights, not of the rules they had.
// Every digest was recorded again when the game's damage workers came to
// follow the decompile (DamageWorker_Cut's cleave, DamageWorker_Scratch's
// second part, DamageWorker_Blunt's inner bone, DamageWorker_Stab's forced
// inner part, the outer copies' total, FinalizeAndAddInjury's permanence
// roll, ApplySmallPawnDamagePropagation): the fights part by tick 500. The
// 5v5, 8v8 and mixed fights' digests were recorded again when the path
// follower came to follow the decompile (Pawn_PathFollower.TryEnterNextPathCell
// keeping a pending request on a path's last node, its blocked cells, the
// request from nextCell, NeedNewPath, PatherTick's collision branch,
// PawnUtility.PawnBlockingPathAt with the job def's collideWithPawns and the
// path finder's blocked pawns): they part by tick 500; the 1v1 duels and the
// rate-15 fight did not move. A mismatch prints the digests this build gives,
// and the first checkpoint that differs bounds the tick where the fights
// parted.

#include <cinttypes>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <string>
#include <vector>

#include "game_fixture.hpp"
#include "rwsim/core/hashing.hpp"
#include "rwsim/test/test.hpp"

using namespace rwsim;
using game_test::Fight;

namespace {

constexpr int kTicks = 3000;
constexpr int kCheckpointEvery = 500;

// The fold of every tick's state hash, at each checkpoint.
std::vector<std::uint64_t> digests(Fight& fight, Cell defend_point) {
  fight.sim.start();
  fight.make_lords(defend_point);
  Fnv1a64 fold;
  fold.u64(fight.sim.state_hash());
  std::vector<std::uint64_t> result;
  for (int i = 1; i <= kTicks; ++i) {
    fight.sim.tick();
    fold.u64(fight.sim.state_hash());
    if (i % kCheckpointEvery == 0) result.push_back(fold.value());
  }
  return result;
}

void check_golden(const std::string& name, const std::vector<std::uint64_t>& actual,
                  const std::vector<std::uint64_t>& expected) {
  CHECK(actual == expected);
  if (actual == expected) return;
  std::printf("golden %s: {", name.c_str());
  for (std::size_t i = 0; i < actual.size(); ++i) std::printf("%s0x%016" PRIx64 "ull", i == 0 ? "" : ", ", actual[i]);
  std::printf("}\n");
}

// The speed test's fight: assault rifles on a 60 by 60 soil map, raiders
// walking in from the west against defenders holding the east edge.
std::vector<std::uint64_t> rifles(int per_side, std::uint64_t seed, int update_rate_ticks = 1) {
  game::SimulationSettings settings;
  settings.update_rate_ticks = update_rate_ticks;
  Fight fight({60, 60}, seed, settings);
  for (int i = 0; i < per_side; ++i) {
    const int z = 30 - per_side + 2 * i;
    fight.raider(Cell(5, z), "Gun_AssaultRifle");
    fight.defender(Cell(54, z), "Gun_AssaultRifle");
  }
  return digests(fight, Cell(54, 30));
}

// Four against four with mixed arms and armor: rifles, a shotgun, an LMG,
// frag grenades, a molotov, melee weapons of stuff, a shield belt, helmets
// and flak.
std::vector<std::uint64_t> mixed(std::uint64_t seed) {
  Fight fight({50, 30}, seed);
  Pawn& rifle = fight.raider(Cell(3, 11), "Gun_AssaultRifle");
  fight.wear(rifle, "Apparel_FlakVest");
  fight.wear(rifle, "Apparel_SimpleHelmet", "Steel");
  Pawn& grenadier = fight.raider(Cell(3, 13), "Weapon_GrenadeFrag");
  fight.wear(grenadier, "Apparel_FlakPants");
  Pawn& sword = fight.raider(Cell(4, 15), "MeleeWeapon_LongSword", "Plasteel");
  fight.wear(sword, "Apparel_ShieldBelt");
  fight.raider(Cell(3, 17), "Gun_PumpShotgun");
  Pawn& gunner = fight.defender(Cell(46, 12), "Gun_LMG");
  fight.wear(gunner, "Apparel_AdvancedHelmet", "Plasteel");
  fight.defender(Cell(46, 14), "Gun_BoltActionRifle");
  fight.defender(Cell(45, 16), "MeleeWeapon_Club", "WoodLog");
  fight.defender(Cell(46, 18), "Weapon_GrenadeMolotov");
  return digests(fight, Cell(46, 15));
}

}  // namespace

TEST_CASE("golden: rifle fights of the speed test keep their state hashes tick for tick") {
  check_golden("rifles 1v1 seed 3", rifles(1, 3),
               {0xea370b1b0cb3fa71ull, 0xaeabfa107940c846ull, 0x843ee43c0297772bull, 0xa9e1086e101ef5d2ull,
                0x24e3f1701adedad9ull, 0x41f5e89a10c41ff9ull});
  check_golden("rifles 1v1 seed 11", rifles(1, 11),
               {0xa9917713de26a37bull, 0xe09a68c0c4d58062ull, 0xb8c40344d2f7a4b2ull, 0xa033feec2d8e7571ull,
                0x4326189b32d0fef2ull, 0x24e5a2b7dc383c7eull});
  check_golden("rifles 5v5 seed 3", rifles(5, 3),
               {0x42d35c8e22071becull, 0x2ff14d081b37bc5eull, 0x45e5b35bf3a0ed5bull, 0x336e69c722ca2417ull,
                0x126ad28759c34adcull, 0x23f6e3bd1f4fc9fdull});
  check_golden("rifles 5v5 seed 11", rifles(5, 11),
               {0x2141dbfd9409e038ull, 0xe251dfa0ed15f68cull, 0x26871e14248f8115ull, 0x90d9639af67ed354ull,
                0x874278d10fe1ed7dull, 0x7067b871ce0c475bull});
  check_golden("rifles 8v8 seed 3", rifles(8, 3),
               {0x26785c1b889ff62bull, 0x64e2620934ea4ce1ull, 0xedeb9146ffccdc76ull, 0x342ce00e80d03dffull,
                0x73b904ec0dab4f7full, 0x8e81b0e5c8cdea10ull});
  check_golden("rifles 8v8 seed 11", rifles(8, 11),
               {0xa535b5359aec2b76ull, 0xafb16da909b02bdaull, 0x7b4947ff6420a427ull, 0xdfb569877ec0cb11ull,
                0x91ad87e635a382d3ull, 0x47f3628f43bf4a39ull});
  check_golden("rifles 5v5 seed 3 rate 15", rifles(5, 3, 15),
               {0xe91c16d6598dd06cull, 0xb38913af7574fe76ull, 0x9b380ce4f2ad21daull, 0x7abd09bcb9d3c1ddull,
                0x021ec286eeb260aaull, 0x75770e79fc7d24d2ull});
}

TEST_CASE("golden: mixed arms and armor fights keep their state hashes tick for tick") {
  check_golden("mixed 4v4 seed 5", mixed(5),
               {0x7acb27eacb3c726eull, 0xe14e70d2fad2f7cdull, 0xddef59edeefda541ull, 0xb17e27acc47fd1b2ull,
                0x6fe4aeecaaba4372ull, 0x5c52cb8b7e3cc4f7ull});
  check_golden("mixed 4v4 seed 6", mixed(6),
               {0x70d64649fc141d75ull, 0x83e7e3499aeafa95ull, 0xe2b064dee304a22cull, 0x82c73cab8597bdedull,
                0xadee2fd56c0f87aaull, 0x32f1424da0c96c15ull});
}
