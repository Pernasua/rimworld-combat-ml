// The weapon orders of schemas v4 and v4_ce through the Env (usable.hpp's
// SwitchWeapon, Pickup and PickupToInventory): each is a Use ability row its
// own legality query masks and its own entry point carries out, as the
// player's orders (ai/equip.hpp). A policy pawn switches to the weapon it
// carries (under the vanilla ruleset the gear tab's drop and the Equip order,
// under Combat Extended CompInventory.TrySwitchToWeapon), equips the weapon a
// downed ally dropped from the ability cell it lies on, and can take a
// spare through Simple Sidearms or Combat Extended.
// The masks refuse what the queries refuse; v2 and v3_ce show none of it.

#include <algorithm>
#include <cmath>
#include <span>
#include <string>
#include <vector>

#include "ce_env_fixture.hpp"
#include "env_run_fixture.hpp"
#include "rwsim/ai/equip.hpp"
#include "rwsim/combat/ce_ammo.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/env/replay.hpp"
#include "rwsim/world/lister_things.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/forbiddable.hpp"

using namespace rwsim;
using namespace rwsim::env;
using namespace rwsim::env_test;

namespace {

// Drafted colonists under the policy on the west of an open 40 x 40 map and a
// mercenary on the east, which a hold bot keeps idle; on the Combat Extended
// pack set with ce.
scenario::ScenarioSpec weapon_arena(std::string_view colonists, bool ce = false) {
  const std::string json = std::string(R"({
    "format": "rwsim-scenario-1",
    "name": "weapon_arena",
    "map": {"generator": "open", "size": 40},
    "teams": [
      {"faction": "PlayerColony", "side": "west", "squads": [
        {"pawns": [)") + std::string(colonists) + R"(], "lord": "none", "drafted": true}]},
      {"faction": "Pirate", "side": "east", "squads": [
        {"pawns": [{"kind": "Mercenary_Gunner", "weapon": "Gun_Revolver"}], "lord": "assault_colony"}]}
    ])" + (ce ? R"(, "ruleset": "combat_extended", "mod_packs": ["mods/combat_extended.json"])" : "") + "}";
  return ce ? ce_spec_from(json) : spec_from(json);
}

constexpr std::string_view kArmed = R"({"kind": "Colonist", "weapon": "Gun_Revolver", "sidearms": ["Gun_Autopistol"]})";
constexpr std::string_view kColonist = R"({"kind": "Colonist", "weapon": "Gun_Revolver"})";
// A colonist the starting injuries down: its downing drops its gun.
constexpr std::string_view kDownedRifleman = R"({"kind": "Colonist", "weapon": "Gun_AssaultRifle",
    "injuries": [{"def": "Cut", "part": "Torso", "severity": 30}, {"def": "Cut", "part": "left leg", "severity": 20},
                 {"def": "Cut", "part": "right leg", "severity": 20}]})";

struct WeaponFight {
  Env env;
  SlotBuffers buffers;
  std::vector<ThingId> mine;
  const StepResult* last = nullptr;

  static EnvConfig config(const scenario::ScenarioSpec& spec, std::string_view schema, bool record) {
    EnvConfig c = config_for(spec, {"policy", "bot:hold"});
    c.pack_set = spec.pack_set;
    c.observation_schema = std::string(schema);
    c.record_replay = record;
    return c;
  }

  WeaponFight(const scenario::ScenarioSpec& spec, std::string_view schema, bool record = false)
      : env(spec.pack_set.ruleset == Ruleset::CombatExtended ? ce_pack() : world_test::vanilla_pack(),
            config(spec, schema, record)),
        buffers(env) {
    last = &env.reset(3, buffers.view());
    mine = team_pawns(env, 0);
    REQUIRE(!last->decisions.empty());
    REQUIRE(last->decisions.front().pawn == mine[0]);
  }

  World& world() { return env.simulation().world(); }
  Pawn& me() { return pawn_of(env, mine[0]); }
  // My first pawn's observation now, into slot 0 (after a change the test
  // made to the world).
  void observe_me() {
    const ObservationSchema& s = env.schema();
    env.observe(mine[0], ObservationBuffers{std::span<float>(buffers.features).first(s.feature_size),
                                            std::span<std::uint8_t>(buffers.token_mask).first(s.token_mask_size),
                                            std::span<std::uint8_t>(buffers.action_mask).first(s.action_mask_size)});
  }
  Pawn& ally() { return pawn_of(env, mine[1]); }

  // Answers the pending decisions, the action for my first pawn's and
  // Continue for the rest, and runs a tick.
  void act(Action action) {
    std::vector<Action> actions(last->decisions.size(), Action{});
    REQUIRE(last->decisions.front().pawn == mine[0]);
    actions.front() = action;
    last = &env.step(actions, buffers.view(), 1);
  }
  template <class Condition>
  int run_until(int limit, Condition condition) {
    for (int i = 0; i < limit && last->outcome.state == EpisodeState::Running; ++i) {
      std::vector<Action> actions(last->decisions.size(), Action{});
      last = &env.step(actions, buffers.view(), 1);
      if (condition()) return i + 1;
    }
    return -1;
  }

  float feature(std::string_view family, int row, std::string_view field, int column = 0) const {
    return slot_feature(env, buffers, 0, family, row, field, column);
  }
  std::uint8_t mask(int offset) const { return buffers.mask(env, 0)[static_cast<std::size_t>(offset)]; }
  std::uint8_t ability(int row) const { return mask(env.schema().ability_mask_offset + row); }
  std::vector<int> targets1(int row) const {
    std::vector<int> out;
    for (int slot = 0; slot < kAbilityTargets; ++slot) {
      if (mask(env.schema().ability_target1_mask_offset + row * kAbilityTargets + slot) != 0) out.push_back(slot);
    }
    return out;
  }
  int rows(std::string_view family) const {
    const TokenFamily& f = env.schema().family(family);
    int count = 0;
    for (int row = 0; row < f.max_rows; ++row) count += buffers.token_mask[static_cast<std::size_t>(f.mask_offset + row)];
    return count;
  }
  // The first ability row whose flag field is set, -1 for none.
  int row_flagged(std::string_view flag) const {
    for (int row = 0; row < rows("ability"); ++row) {
      if (feature("ability", row, flag) != 0.0f) return row;
    }
    return -1;
  }
  Cell cell_of(int row) {
    const Pawn& self = me();
    const int dx = static_cast<int>(std::lround(feature("ability_cell", row, "pos", 0) * 40.0f));
    const int dz = static_cast<int>(std::lround(feature("ability_cell", row, "pos", 1) * 40.0f));
    return {self.position.x + dx, self.position.z + dz};
  }
  // The ability cell row of the cell, -1 for none.
  int cell_row(Cell cell) {
    for (int row = 0; row < rows("ability_cell"); ++row) {
      if (cell_of(row) == cell) return row;
    }
    return -1;
  }
};

Action use(int row, int target) { return Action{ActionKind::UseAbility, row, target, -1}; }

bool carries(const Pawn& pawn, const Thing& thing) {
  return std::ranges::find(pawn.inventory, &thing) != pawn.inventory.end();
}

Thing& carried(const Pawn& pawn, std::string_view def) {
  for (Thing* thing : pawn.inventory) {
    if (thing->def->def_name == def) return *thing;
  }
  throw std::invalid_argument("no carried " + std::string(def));
}

}  // namespace

TEST_CASE("weapon orders: a carried weapon is a switch row on the pawn itself, and the switch equips it") {
  for (const bool ce : {false, true}) {
    WeaponFight fight(weapon_arena(kArmed, ce), ce ? "v4_ce" : "v4");
    Pawn& me = fight.me();
    Thing& revolver = *primary(me);
    Thing& pistol = carried(me, "Gun_Autopistol");
    const int row = fight.row_flagged("is_weapon_switch");
    REQUIRE(row >= 0);
    // The row shows the carried weapon: a ranged one with its range.
    CHECK_EQ(fight.feature("ability", row, "weapon_ranged"), 1.0f);
    CHECK(fight.feature("ability", row, "weapon_range") > 0.0f);
    CHECK(fight.feature("ability", row, "weapon_dps") > 0.0f);
    CHECK_EQ(fight.feature("ability", row, "has_legal_use"), 1.0f);
    // It takes the pawn itself, no other slot.
    CHECK(fight.targets1(row) == std::vector<int>{kAbilityTargetSelf});
    // No weapon lies on the map: no pick-up row.
    CHECK_EQ(fight.row_flagged("is_weapon_pickup"), -1);
    CHECK_EQ(fight.row_flagged("is_pickup_to_inventory"), -1);

    fight.act(use(row, kAbilityTargetSelf));
    CHECK(primary(me) == &pistol);
    if (ce) {
      // CompInventory.TrySwitchToWeapon: the revolver fits, so it is put away.
      CHECK(carries(me, revolver));
    } else {
      // The gear tab's drop and the Equip order: the revolver goes to the
      // ground where the colonist stands (MakeRoomFor), unforbidden.
      CHECK(revolver.spawned);
      CHECK(revolver.position == me.position);
      CHECK(!revolver.forbidden);
    }
  }
}

TEST_CASE("Simple Sidearms: a weapon order stows the exact primary and keeps the current job") {
  for (const bool ce : {false, true}) {
    auto spec = weapon_arena(kArmed, ce);
    spec.options.simple_sidearms = true;
    WeaponFight fight(spec, ce ? "v4_ce" : "v4");
    Pawn& pawn = fight.me();
    Thing& original = *primary(pawn);
    Thing& sidearm = carried(pawn, "Gun_Autopistol");
    const int rounds = ce ? combat::ce::cur_mag_count(sidearm) : 0;
    const int row = fight.row_flagged("is_weapon_switch");
    REQUIRE(row >= 0);
    const auto before = pawn.ai.cur_job;
    fight.act(use(row, kAbilityTargetSelf));
    CHECK(primary(pawn) == &sidearm);
    CHECK(carries(pawn, original));
    CHECK(!carries(pawn, sidearm));
    CHECK(!original.spawned);
    CHECK(original.holder == &pawn);
    if (before) {
      REQUIRE(pawn.ai.cur_job);
      CHECK_EQ(pawn.ai.cur_job->load_id, before->load_id);
    }
    if (ce) CHECK_EQ(combat::ce::cur_mag_count(sidearm), rounds);
    CHECK(order_switch_weapon(fight.world(), fight.env.simulation().ai(), pawn, original) == WeaponOrderRefusal::None);
    CHECK(primary(pawn) == &original);
    CHECK(carries(pawn, sidearm));
    CHECK(!carries(pawn, original));
  }
}

TEST_CASE("Run and Gun: the same Move action fires a CE round on the way, only when enabled") {
  for (bool enabled : {false, true}) {
    auto spec = weapon_arena(R"({"kind":"Colonist","weapon":"Gun_BoltActionRifle"})", true);
    spec.options.run_and_gun = enabled;
    spec.options.simple_sidearms = true;
    WeaponFight fight(spec, "v4_ce");
    Pawn& pawn = fight.me();
    const Thing* rifle = primary(pawn);
    REQUIRE(rifle != nullptr);
    const int loaded = combat::ce::cur_mag_count(*rifle);
    REQUIRE(loaded > 0);
    // Walk east as far as the candidates allow. Continue gives no attack order.
    Cell goal = pawn.position;
    Action move;
    for (int row = 1; row < kMaxCandidates; ++row) {
      if (!fight.mask(fight.env.schema().move_mask_offset + row)) continue;
      const Action action{ActionKind::Move, row};
      const Cell cell = fight.env.resolve(0, action).cell;
      if (cell.x > goal.x) {
        move = action;
        goal = cell;
      }
    }
    const Cell start = pawn.position;
    REQUIRE(goal.x > start.x);
    fight.act(move);
    const int elapsed = fight.run_until(1500, [&] {
      return !pawn.pather.moving || combat::ce::cur_mag_count(*rifle) < loaded;
    });
    REQUIRE(elapsed > 0);
    CHECK(pawn.position != start);
    CHECK_EQ(combat::ce::cur_mag_count(*rifle), loaded - (enabled ? 1 : 0));
    CHECK_EQ(pawn.pather.moving, enabled);
  }
}

TEST_CASE("weapon orders: CE skips an interchangeable grenade but can draw another type or a second pistol") {
  constexpr auto grenades = R"({"kind":"Colonist","weapon":"Weapon_GrenadeTox","sidearms":["Weapon_GrenadeTox"]})";
  constexpr auto pistols = R"({"kind":"Colonist","weapon":"Gun_Autopistol","sidearms":["Gun_Autopistol"]})";
  for (const bool sidearms : {false, true}) {
    auto spec = weapon_arena(grenades, true);
    spec.options.simple_sidearms = sidearms;
    WeaponFight fight(spec, "v4_ce");
    Pawn& pawn = fight.me();
    Thing* held = primary(pawn);
    REQUIRE(held);
    Thing& spare = carried(pawn, "Weapon_GrenadeTox");
    const int row = fight.row_flagged("is_weapon_switch");
    REQUIRE(row >= 0);
    CHECK(!fight.ability(row));
    CHECK(fight.targets1(row).empty());
    auto& ai = fight.env.simulation().ai();
    CHECK(order_switch_weapon(fight.world(), ai, pawn, spare) == WeaponOrderRefusal::NotOffered);
    CHECK(primary(pawn) == held);
    CHECK(carries(pawn, spare));

    Thing& frag = make_thing(fight.world(), &fight.world().pack().get<ThingDef>("Weapon_GrenadeFrag"));
    combat::ce::inventory_add(fight.world(), pawn, frag);
    CHECK(order_switch_weapon(fight.world(), ai, pawn, frag) == WeaponOrderRefusal::None);
    CHECK(primary(pawn) == &frag);

    // Matching guns have their own magazines even when CanStackWith returns true.
    auto guns = weapon_arena(pistols, true);
    guns.options.simple_sidearms = sidearms;
    WeaponFight shooter(guns, "v4_ce");
    Thing& pistol = carried(shooter.me(), "Gun_Autopistol");
    const int other = shooter.row_flagged("is_weapon_switch");
    REQUIRE(other >= 0);
    REQUIRE(shooter.ability(other));
    shooter.act(use(other, kAbilityTargetSelf));
    CHECK(primary(shooter.me()) == &pistol);
  }
}

TEST_CASE("weapon orders: CE will stow an empty sidearm unless the pawn carries compatible rounds") {
  WeaponFight fight(weapon_arena(kArmed, true), "v4_ce");
  Pawn& pawn = fight.me();
  Thing& pistol = carried(pawn, "Gun_Autopistol");
  const ThingDef* rounds = combat::ce::current_ammo(pistol);
  REQUIRE(rounds != nullptr);
  const int row = fight.row_flagged("is_weapon_switch");
  REQUIRE(row >= 0);
  REQUIRE(fight.ability(row));
  combat::ce::set_cur_mag_count(fight.world(), pistol, 0);
  fight.observe_me();
  CHECK(!fight.ability(row));
  CHECK(fight.targets1(row).empty());
  CHECK(switch_weapon_refusal(fight.world(), pawn, pistol) == WeaponOrderRefusal::NoAmmunition);
  Thing& wrong = make_thing(fight.world(), &fight.world().pack().get<ThingDef>("Ammo_556x45mmNATO_FMJ"));
  combat::ce::inventory_add(fight.world(), pawn, wrong);
  CHECK(switch_weapon_refusal(fight.world(), pawn, pistol) == WeaponOrderRefusal::NoAmmunition);

  Thing& reserve = make_thing(fight.world(), rounds);
  combat::ce::inventory_add(fight.world(), pawn, reserve);
  fight.observe_me();
  CHECK(fight.ability(row));
  CHECK(fight.targets1(row) == std::vector<int>{kAbilityTargetSelf});
  fight.act(use(row, kAbilityTargetSelf));
  CHECK(primary(pawn) == &pistol);
}

TEST_CASE("weapon orders: the gun a downed ally dropped is an ability cell the Equip order takes it from") {
  WeaponFight fight(weapon_arena(std::string(kColonist) + "," + std::string(kDownedRifleman)), "v4", true);
  Pawn& me = fight.me();
  Pawn& ally = fight.ally();
  REQUIRE(ally.downed());
  REQUIRE(ally.equipment.empty());
  Thing* rifle = nullptr;
  for (Thing* thing : fight.world().map().lister_things().all_things()) {
    if (thing->def->def_name == "Gun_AssaultRifle") rifle = thing;
  }
  REQUIRE(rifle != nullptr);
  REQUIRE(rifle->forbidden);

  const int row = fight.row_flagged("is_weapon_pickup");
  REQUIRE(row >= 0);
  CHECK_EQ(fight.row_flagged("is_pickup_to_inventory"), -1);
  const int cell = fight.cell_row(rifle->position);
  REQUIRE(cell >= 0);
  // The cell shows the weapon generator's bit and the rifle.
  CHECK_EQ(fight.feature("ability_cell", cell, "generators_v4", 0), 1.0f);
  CHECK_EQ(fight.feature("ability_cell", cell, "has_weapon"), 1.0f);
  CHECK_EQ(fight.feature("ability_cell", cell, "weapon_ranged"), 1.0f);
  // The pick-up takes ability cells only, and only a cell a weapon lies on:
  // the mask agrees with the query on every cell row.
  const std::vector<int> targets = fight.targets1(row);
  CHECK(std::ranges::find(targets, kAbilityTargetCellBase + cell) != targets.end());
  for (int slot = 0; slot < kAbilityTargets; ++slot) {
    const bool masked = std::ranges::find(targets, slot) != targets.end();
    if (slot < kAbilityTargetCellBase) {
      CHECK(!masked);
      continue;
    }
    const Thing* lying = weapon_at(fight.world(), fight.cell_of(slot - kAbilityTargetCellBase));
    CHECK_EQ(masked, lying != nullptr && equip_refusal(fight.world(), me, *lying) == WeaponOrderRefusal::None);
  }

  fight.act(use(row, kAbilityTargetCellBase + cell));
  // The Equip order unforbade the rifle; the colonist walks to it and equips
  // it, its revolver dropped where it stands.
  CHECK(!rifle->forbidden);
  CHECK(fight.run_until(600, [&] { return primary(me) == rifle; }) > 0);
  CHECK(primary(me) == rifle);
  const Replay* replay = fight.env.replay();
  REQUIRE(replay != nullptr);
  const std::vector<std::string> uses = [&] {
    std::vector<std::string> out;
    for (const ReplayFrame& frame : replay->frames) {
      for (const ReplayEvent& event : frame.events) {
        if (const auto* d = std::get_if<ReplayDecision>(&event); d != nullptr && d->use) {
          out.push_back(d->use->usable + " " + d->use->def);
        }
      }
    }
    return out;
  }();
  CHECK(uses == std::vector<std::string>{"pickup Gun_AssaultRifle"});
}

TEST_CASE("weapon orders: Simple Sidearms picks up a spare without replacing the held weapon") {
  auto spec = weapon_arena(std::string(kColonist) + "," + std::string(kDownedRifleman));
  spec.teams[0].squads[0].pawns[1].weapon = "Gun_Autopistol";
  spec.options.simple_sidearms = true;
  WeaponFight fight(spec, "v4");
  Pawn& pawn = fight.me();
  Thing* pistol = nullptr;
  for (Thing* item : fight.world().map().lister_things().all_things()) {
    if (item->def->def_name == "Gun_Autopistol") pistol = item;
  }
  REQUIRE(pistol);
  const int row = fight.row_flagged("is_pickup_to_inventory");
  REQUIRE(row >= 0);
  const int cell = fight.cell_row(pistol->position);
  REQUIRE(cell >= 0);
  REQUIRE(fight.ability(row) != 0);
  Thing* original = primary(pawn);
  fight.act(use(row, kAbilityTargetCellBase + cell));
  CHECK(fight.run_until(600, [&] { return carries(pawn, *pistol); }) > 0);
  CHECK(primary(pawn) == original);
  CHECK(pistol->holder == &pawn);
  CHECK(!pistol->spawned);
}

TEST_CASE("weapon orders: Simple Sidearms pickup respects the Basic preset and free space") {
  // A 3.5 kg assault rifle exceeds the 2.7 kg ranged limit. A pistol
  // fits individually, but the revolver and another pistol fill both slots.
  for (const bool heavy : {false, true}) {
    auto spec = weapon_arena(std::string(heavy ? kColonist : kArmed) + "," + std::string(kDownedRifleman));
    if (!heavy) spec.teams[0].squads[0].pawns[1].weapon = "Gun_Autopistol";
    spec.options.simple_sidearms = true;
    WeaponFight fight(spec, "v4");
    const int pickup = fight.row_flagged("is_pickup_to_inventory");
    const int equip = fight.row_flagged("is_weapon_pickup");
    REQUIRE(pickup >= 0);
    REQUIRE(equip >= 0);
    CHECK_EQ(fight.ability(pickup), 0);
    CHECK(fight.ability(equip) != 0);
  }
}

TEST_CASE("weapon orders: under Combat Extended the pick-up takes the gun into the inventory, unless it has no room") {
  {
    WeaponFight fight(weapon_arena(std::string(kColonist) + "," + std::string(kDownedRifleman), true), "v4_ce");
    Pawn& me = fight.me();
    Thing* rifle = nullptr;
    for (Thing* thing : fight.world().map().lister_things().all_things()) {
      if (thing->def->def_name == "Gun_AssaultRifle") rifle = thing;
    }
    REQUIRE(rifle != nullptr);
    const int row = fight.row_flagged("is_pickup_to_inventory");
    REQUIRE(row >= 0);
    const int cell = fight.cell_row(rifle->position);
    REQUIRE(cell >= 0);
    REQUIRE(fight.ability(row) != 0);
    fight.act(use(row, kAbilityTargetCellBase + cell));
    CHECK(fight.run_until(600, [&] { return carries(me, *rifle); }) > 0);
    CHECK(primary(me)->def->def_name == "Gun_Revolver");
  }
  {
    // A colonist carrying steel past its CompInventory's weight: no room for
    // the rifle, so the pick-up into the inventory is masked while the Equip
    // order (which drops the revolver) stays legal.
    WeaponFight fight(weapon_arena(std::string(kColonist) + "," + std::string(kDownedRifleman), true), "v4_ce");
    Pawn& me = fight.me();
    const Thing* rifle = nullptr;
    for (const Thing* thing : fight.world().map().lister_things().all_things()) {
      if (thing->def->def_name == "Gun_AssaultRifle") rifle = thing;
    }
    REQUIRE(rifle != nullptr);
    for (int i = 0; i < 40 && combat::ce::can_fit_in_inventory(fight.world(), me, *rifle) > 0; ++i) {
      Thing& steel = make_thing(fight.world(), &fight.world().pack().get<ThingDef>("Steel"));
      steel.stack_count = 75;
      combat::ce::inventory_add(fight.world(), me, steel);
    }
    // CompInventory.CanFitInInventory's count: none fit (below 1).
    REQUIRE(combat::ce::can_fit_in_inventory(fight.world(), me, *rifle) <= 0);
    fight.observe_me();
    const int into_inventory = fight.row_flagged("is_pickup_to_inventory");
    const int equip = fight.row_flagged("is_weapon_pickup");
    REQUIRE(into_inventory >= 0);
    REQUIRE(equip >= 0);
    CHECK_EQ(fight.ability(into_inventory), 0);
    CHECK_EQ(fight.feature("ability", into_inventory, "has_legal_use"), 0.0f);
    CHECK(fight.ability(equip) != 0);
  }
}

TEST_CASE("weapon orders: v2 and v3_ce show no weapon order, and their bytes do not move") {
  for (const bool ce : {false, true}) {
    WeaponFight fight(weapon_arena(std::string(kArmed) + "," + std::string(kDownedRifleman), ce), "");
    CHECK_EQ(fight.env.schema().name, ce ? "v3_ce" : "v2");
    // The schema has no weapon fields; every ability row is the pawn's
    // ammunition, packs, drugs or abilities.
    const TokenFamily& ability = fight.env.schema().family("ability");
    CHECK(std::ranges::none_of(ability.fields, [](const FeatureField& f) { return f.name == "is_weapon_switch"; }));
    std::vector<Usable> usables;
    usable_things(fight.world(), fight.me(), usables, UsableSet::Base);
    CHECK(std::ranges::none_of(usables, [](const Usable& u) {
      return u.kind == UsableKind::SwitchWeapon || u.kind == UsableKind::Pickup ||
             u.kind == UsableKind::PickupToInventory;
    }));
  }
}
