// Combat Extended fights through the Simulation on the vanilla pack with the
// Combat Extended overlay. Raiders on LordJob_AssaultColony against
// defenders on LordJob_DefendPoint, every pawn with an assault rifle
// (Verb_ShootCE firing 5.56mm FMJ BulletCE), walk, take cover and shoot on the
// game's Humanlike trees until one side is down, dead or gone; the same seed
// replays the fight's state hash tick for tick and another seed plays a
// different fight. Drafted riflemen against a pirate mini-turret
// (Building_TurretGunCE firing the same rounds) fight until the turret falls
// or the colonists do.

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

#include "game_fixture.hpp"
#include "rwsim/ai/draft.hpp"
#include "rwsim/ai/lord.hpp"
#include "rwsim/combat/ce_ammo.hpp"
#include "rwsim/combat/combat.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/test/test.hpp"
#include "rwsim/world/thing_lifecycle.hpp"

using namespace rwsim;

namespace {

using game_test::ce_pack;

// The game fixture's factions on the Combat Extended pack set: the player
// colony, pirates and outlanders (hostile to the pirates).
struct CeFight {
  std::shared_ptr<const DataPack> pack = ce_pack();
  game::Simulation sim;
  World& world;
  Faction* colony = nullptr;
  Faction* pirates = nullptr;
  Faction* outlanders = nullptr;
  std::vector<Pawn*> raiders;
  std::vector<Pawn*> defenders;

  explicit CeFight(std::uint64_t seed, game::SimulationSettings settings = {})
      : sim(pack, seed, std::move(settings)), world(sim.world()) {
    colony = &world.make_faction(&pack->get<FactionDef>("PlayerColony"), "Colony");
    pirates = &world.make_faction(&pack->get<FactionDef>("Pirate"), "Pirates");
    outlanders = &world.make_faction(&pack->get<FactionDef>("OutlanderCivil"), "Outlanders");
    set_relation(*colony, *pirates, -100, FactionRelationKind::Hostile);
    set_relation(*outlanders, *pirates, -100, FactionRelationKind::Hostile);
    set_relation(*outlanders, *colony, 0, FactionRelationKind::Neutral);
    world.create_map({40, 21});
  }

  // A 30-year-old human of the faction's usual kind with Shooting and Melee
  // 8, an assault rifle with a full magazine of its selected round (5.56mm
  // FMJ, as CompAmmoUser.ResetAmmoCount loads a generated gun) and three
  // more magazines of it carried, and no apparel.
  Pawn& spawn_rifleman(const Faction* faction, Cell cell, int spare_magazines = 3) {
    const char* kind_name = faction == colony ? "Colonist" : faction == pirates ? "Pirate" : "Town_Guard";
    const PawnKindDef& kind = pack->get<PawnKindDef>(kind_name);
    Pawn& pawn = *as_pawn(make_thing(world, kind.race));
    pawn.kind_def = &kind;
    pawn.faction = faction->id;
    pawn.age_biological_ticks = static_cast<std::int64_t>(30.0 * ticks::kPerYear);
    pawn.skills.push_back(SkillRecord{&pack->get<SkillDef>("Shooting"), 8});
    pawn.skills.push_back(SkillRecord{&pack->get<SkillDef>("Melee"), 8});
    Thing& rifle = make_thing(world, &pack->get<ThingDef>("Gun_AssaultRifle"));
    pawn.equipment.push_back(&rifle);
    rifle.holder = &pawn;
    combat::notify_equipped(pawn, rifle);
    combat::ce::reset_ammo_count(world, rifle);
    if (spare_magazines > 0) {
      Thing& rounds = make_thing(world, combat::ce::selected_ammo(rifle));
      rounds.stack_count = spare_magazines * combat::ce::mag_size(world, rifle);
      combat::ce::inventory_add(world, pawn, rounds);
    }
    sim.spawn(pawn, cell);
    return pawn;
  }

  static bool out_of_fight(const Pawn* pawn) { return pawn->dead() || pawn->downed() || !pawn->spawned; }

  int ce_projectiles() const {
    return static_cast<int>(std::ranges::count_if(
        world.things(), [](const auto& thing) { return thing->projectile_ce.has_value(); }));
  }
};

struct FightRecord {
  std::vector<std::uint64_t> hashes;
  bool decided = false;
  int raiders_hurt = 0;
  int defenders_hurt = 0;
  int projectiles = 0;
};

FightRecord run_fight(std::uint64_t seed) {
  CeFight fight(seed);
  for (const Cell cell : {Cell(3, 6), Cell(3, 10), Cell(3, 14)}) {
    fight.raiders.push_back(&fight.spawn_rifleman(fight.pirates, cell));
  }
  for (const Cell cell : {Cell(36, 8), Cell(36, 12)}) {
    fight.defenders.push_back(&fight.spawn_rifleman(fight.outlanders, cell));
  }
  fight.sim.start();
  make_lord(fight.world, fight.sim.ai(), *fight.pirates,
            std::make_unique<LordJob_AssaultColony>(fight.pirates, false, true, false, false, false), fight.raiders);
  make_lord(fight.world, fight.sim.ai(), *fight.outlanders, std::make_unique<LordJob_DefendPoint>(Cell(35, 10)),
            fight.defenders);
  FightRecord record;
  const auto decided = [&] {
    return std::ranges::all_of(fight.raiders, CeFight::out_of_fight) ||
           std::ranges::all_of(fight.defenders, CeFight::out_of_fight);
  };
  record.hashes.push_back(fight.sim.state_hash());
  for (int i = 0; i < 8000 && !decided(); ++i) {
    fight.sim.tick();
    record.hashes.push_back(fight.sim.state_hash());
  }
  record.decided = decided();
  for (const Pawn* pawn : fight.raiders) record.raiders_hurt += pawn->health.hediffs.empty() ? 0 : 1;
  for (const Pawn* pawn : fight.defenders) record.defenders_hurt += pawn->health.hediffs.empty() ? 0 : 1;
  record.projectiles = fight.ce_projectiles();
  return record;
}

}  // namespace

TEST_CASE("ce fight: three raiders against two defenders with CE rifles fight to an end, replay, vary with the seed") {
  const FightRecord first = run_fight(21);
  // Both sides fired CE bullets and hurt the other; one side ended down,
  // dead or gone.
  CHECK(first.decided);
  CHECK(first.projectiles > 10);
  CHECK(first.raiders_hurt + first.defenders_hurt > 1);
  const FightRecord second = run_fight(21);
  CHECK_EQ(first.hashes.size(), second.hashes.size());
  CHECK(first.hashes == second.hashes);
  const FightRecord other = run_fight(22);
  CHECK(other.decided);
  CHECK(other.hashes != first.hashes);
}

TEST_CASE("ce fight: drafted riflemen against a CE mini-turret fight until one side falls") {
  CeFight fight(31, {.think_tree_inserts = {}, .simulate_power_nets = false});
  std::vector<Pawn*> colonists;
  for (const Cell cell : {Cell(6, 8), Cell(6, 10), Cell(6, 12)}) {
    colonists.push_back(&fight.spawn_rifleman(fight.colony, cell));
  }
  // 16 cells east of the colonists, well inside the gun's range 48.
  Thing& turret = make_thing(fight.world, &fight.pack->get<ThingDef>("Turret_MiniTurret"),
                             &fight.pack->get<ThingDef>("Steel"));
  turret.faction = fight.pirates->id;
  fight.sim.spawn(turret, {22, 10});
  const int turret_hit_points = turret.hit_points;
  fight.sim.start();
  for (Pawn* pawn : colonists) set_drafted(fight.world, fight.sim.ai(), *pawn, true);
  const auto decided = [&] { return turret.destroyed || std::ranges::all_of(colonists, CeFight::out_of_fight); };
  for (int i = 0; i < 6000 && !decided(); ++i) fight.sim.tick();
  REQUIRE(decided());
  // A 5.56mm round flies at most 56 ticks (the level shot's flight time), so
  // 60 more ticks land whatever was still in the air when the fight ended.
  for (int i = 0; i < 60; ++i) fight.sim.tick();
  int turret_shots = 0;
  for (const auto& thing : fight.world.things()) {
    if (thing->projectile_ce.has_value() && thing->projectile_ce->launcher == &turret) ++turret_shots;
  }
  // The turret fired at least one whole burst (Gun_MiniTurret's
  // burstShotCount 10 in AutoFire, CompFireModes' first mode), and its rounds
  // and the colonists' both drew blood.
  CHECK(turret_shots >= 10);
  CHECK(std::ranges::any_of(colonists, [](const Pawn* pawn) { return !pawn->health.hediffs.empty(); }));
  CHECK(turret.destroyed || turret.hit_points < turret_hit_points);
}
