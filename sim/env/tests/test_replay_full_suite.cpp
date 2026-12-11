// rwsim-replay-4's full-suite records (replay.hpp) from one scripted fight a
// policy plays through Use ability: a smokepop belt's pop (the gas records),
// a low-shield pack's projector (its shield record), a jump pack's flight,
// a turret pack's tactical turret (its battery), Skip carrying an enemy
// across the field, Wallraise's cross of rocks, Invisibility on the caster
// (its timed effect and the pawn's invisibility), Burden on an enemy and
// Focus on the caster (a debuff and a buff). The replay holds each record the
// format promises with the numbers of the Defs, reads back equal, repeats
// byte for byte, and recording leaves the fight's state hash alone.
//
// Numbers from the Defs: the smokepop belt (Core Apparel_SmokepopBelt) pops
// 4.9 cells of blind smoke, 255 a cell; the burnout low-shield
// (BroadshieldProjector) has a 4.9 radius, no hit points and burns out 1800
// ticks after it spawns (CompDestroyAfterDelay); the tactical turret
// (Anomaly Turret_TacticalTurret) runs 12500 ticks on its CompMechPowerCell;
// a jump flies 12 cells a second, at least 0.5 s (PawnFlyer); Wallraise
// raises five RaisedRocks in a cross; Invisibility lasts 15 s and Burden 20 s
// times the target's psychic sensitivity (Ability_Duration), Focus 60 s; the
// psycasts' neural heat, 25 (Skip), 35 (Wallraise), 8 (Burden), 45
// (Invisibility) and 15 (Focus), tells their ability rows apart (the row's
// entropy_gain over 100).
//
// The fight is also the replay viewer's fixture: with RWSIM_REPLAY_FIXTURES
// set to a directory, the test writes the replay there as full_suite.json
// (tools/replay/testdata/README.md).

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "env_fixture.hpp"
#include "env_run_fixture.hpp"
#include "rwsim/combat/ability.hpp"
#include "rwsim/combat/apparel_verbs.hpp"
#include "rwsim/combat/pawn_flyer.hpp"
#include "rwsim/core/io.hpp"
#include "rwsim/data/ability_defs.hpp"
#include "rwsim/data/hediff_defs.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/world/gas_grid.hpp"
#include "rwsim/world/invisibility.hpp"
#include "rwsim/world/path_follower.hpp"

using namespace rwsim;
using namespace rwsim::env;
using namespace rwsim::env_test;

namespace {

// Six drafted colonists under the policy on the west of an open 40 x 40 map,
// two mercenary gunners holding on the east.
scenario::ScenarioSpec suite_arena() {
  return spec_from(R"({
    "format": "rwsim-scenario-1",
    "name": "full_suite_replay",
    "map": {"generator": "open", "size": 40},
    "teams": [
      {"faction": "PlayerColony", "side": "west", "squads": [
        {"pawns": [{"kind": "Colonist", "weapon": "Gun_Revolver"}, {"kind": "Colonist", "weapon": "Gun_Revolver"},
                   {"kind": "Colonist", "weapon": "Gun_Revolver"}, {"kind": "Colonist", "weapon": "Gun_Revolver"},
                   {"kind": "Colonist", "weapon": "Gun_Revolver"}, {"kind": "Colonist", "weapon": "Gun_Revolver"}],
         "lord": "none", "drafted": true}]},
      {"faction": "Pirate", "side": "east", "squads": [
        {"pawns": [{"kind": "Mercenary_Gunner", "weapon": "Gun_AssaultRifle"},
                   {"kind": "Mercenary_Gunner", "weapon": "Gun_AssaultRifle"}], "lord": "assault_colony"}]}
    ]
  })");
}

constexpr std::uint64_t kSeed = 5;

// A psylink neuroformer's hediff of the level on the brain, as the game tests
// give it (Hediff_Psylink.PostAdd raises psyfocus to 0.75 and gives a psycast
// of the level the pawn lacks).
void give_psylink(World& world, Pawn& pawn, int level) {
  const HediffDef& def = world.pack().get<HediffDef>("PsychicAmplifier");
  const BodyPartRecord* brain = health::brain(pawn);
  HediffRecord hediff = health::make_hediff(world, pawn, def, brain);
  hediff.level = level;
  health::hediff_severity_set(world, pawn, hediff, static_cast<float>(level));
  health::add_hediff(world, pawn, std::move(hediff), brain);
}

void gain(World& world, Pawn& pawn, std::string_view name) {
  combat::gain_ability(pawn, world.pack().get<AbilityDef>(name));
}

void wear(World& world, Pawn& pawn, std::string_view apparel) {
  Thing& thing = make_thing(world, &world.pack().get<ThingDef>(apparel));
  pawn.apparel.push_back(&thing);
  thing.holder = &pawn;
  combat::notify_apparel_added(pawn, thing);
}

// The scripted fight: the colonists' roles, where everyone stands, and the
// uses each makes at its decisions.
struct Suite {
  Env env;
  SlotBuffers buffers;
  const StepResult* last = nullptr;
  std::vector<ThingId> mine;
  std::vector<ThingId> theirs;

  explicit Suite(bool record)
      : env(world_test::vanilla_pack(), config_for(suite_arena(), {"policy", "bot:hold"})), buffers(env) {
    env.set_recording(record, false);
    last = &env.reset(kSeed, buffers.view());
    mine = team_pawns(env, 0);
    theirs = team_pawns(env, 1);
    REQUIRE(mine.size() == 6u);
    REQUIRE(theirs.size() == 2u);
  }

  World& world() { return env.simulation().world(); }
  Pawn& pawn(ThingId id) { return pawn_of(env, id); }
  ThingId caster() const { return mine[0]; }
  ThingId ghost() const { return mine[1]; }
  ThingId jumper() const { return mine[2]; }
  ThingId smoker() const { return mine[3]; }
  ThingId shielder() const { return mine[4]; }
  ThingId gunner() const { return mine[5]; }

  void place(ThingId id, Cell cell) {
    Pawn& p = pawn(id);
    set_position(p, cell);
    notify_teleported(world(), p);
  }

  void set_up() {
    World& w = world();
    give_psylink(w, pawn(caster()), 6);
    gain(w, pawn(caster()), "Skip");
    gain(w, pawn(caster()), "Wallraise");
    gain(w, pawn(caster()), "Burden");
    give_psylink(w, pawn(ghost()), 5);
    gain(w, pawn(ghost()), "Invisibility");
    gain(w, pawn(ghost()), "Focus");
    wear(w, pawn(jumper()), "Apparel_PackJump");
    wear(w, pawn(smoker()), "Apparel_SmokepopBelt");
    wear(w, pawn(shielder()), "Apparel_PackBroadshield");
    wear(w, pawn(gunner()), "Apparel_PackTurret");
    place(caster(), Cell(9, 16));
    place(ghost(), Cell(9, 24));
    place(jumper(), Cell(6, 28));
    place(smoker(), Cell(8, 20));
    place(shielder(), Cell(10, 12));
    place(gunner(), Cell(7, 8));
    place(theirs[0], Cell(29, 18));
    place(theirs[1], Cell(30, 23));
  }

  // The pending decision of the pawn, stepping with every decision answered
  // Continue until it has one.
  const DecisionRequest& until(ThingId id) {
    for (int i = 0; i < 600; ++i) {
      for (const DecisionRequest& d : last->decisions) {
        if (d.pawn == id) return d;
      }
      REQUIRE(last->outcome.state == EpisodeState::Running);
      std::vector<Action> actions(last->decisions.size(), Action{});
      last = &env.step(actions, buffers.view(), 1);
    }
    REQUIRE(false);
    return last->decisions.front();
  }

  float feature(const DecisionRequest& d, std::string_view family, int row, std::string_view field,
                int column = 0) const {
    return slot_feature(env, buffers, d.slot, family, row, field, column);
  }
  std::uint8_t mask(const DecisionRequest& d, int offset) const {
    return buffers.mask(env, d.slot)[static_cast<std::size_t>(offset)];
  }
  int rows(const DecisionRequest& d, std::string_view family) const {
    const TokenFamily& f = env.schema().family(family);
    const std::size_t base = static_cast<std::size_t>(d.slot * env.schema().token_mask_size + f.mask_offset);
    int count = 0;
    for (int row = 0; row < f.max_rows; ++row) count += buffers.token_mask[base + static_cast<std::size_t>(row)];
    return count;
  }
  // The ability row with the effect family (and, for a psycast, its neural
  // heat over 100), -1 for none.
  int row(const DecisionRequest& d, EffectFamily family, float heat = -1.0f) const {
    for (int r = 0; r < rows(d, "ability"); ++r) {
      if (feature(d, "ability", r, "effects", static_cast<int>(family)) == 0.0f) continue;
      if (heat >= 0.0f && std::abs(feature(d, "ability", r, "entropy_gain") - heat) > 1e-4f) continue;
      return r;
    }
    return -1;
  }
  bool target1(const DecisionRequest& d, int row, int slot) const {
    return mask(d, env.schema().ability_target1_mask_offset + row * kAbilityTargets + slot) != 0;
  }
  bool target2(const DecisionRequest& d, int row, int cell) const {
    return mask(d, env.schema().ability_target2_mask_offset + row * kMaxAbilityCells + cell) != 0;
  }
  Cell cell_of(const DecisionRequest& d, int row) {
    const Pawn& self = pawn(d.pawn);
    const int dx = static_cast<int>(std::lround(feature(d, "ability_cell", row, "pos", 0) * 40.0f));
    const int dz = static_cast<int>(std::lround(feature(d, "ability_cell", row, "pos", 1) * 40.0f));
    return {self.position.x + dx, self.position.z + dz};
  }
  // The legal ability cell (as a first target, or as the destination of
  // first) whose cell scores lowest.
  template <class Score>
  int best_cell(const DecisionRequest& d, int row, bool destination, Score score) {
    int best = -1;
    float best_score = 0.0f;
    for (int c = 0; c < rows(d, "ability_cell"); ++c) {
      const bool legal = destination ? target2(d, row, c) : target1(d, row, kAbilityTargetCellBase + c);
      if (!legal) continue;
      const float s = score(cell_of(d, c));
      if (best < 0 || s < best_score) {
        best = c;
        best_score = s;
      }
    }
    return best;
  }
  int first_enemy_slot(const DecisionRequest& d, int row) const {
    for (int e = 0; e < kMaxEnemies; ++e) {
      if (target1(d, row, kAbilityTargetEnemyBase + e)) return kAbilityTargetEnemyBase + e;
    }
    return -1;
  }

  // Answers the pawn's pending decision with the action, every other one
  // with Continue, and runs a tick.
  void act(ThingId id, const Action& action) {
    std::vector<Action> actions(last->decisions.size(), Action{});
    bool found = false;
    for (std::size_t i = 0; i < actions.size(); ++i) {
      if (last->decisions[i].pawn == id) {
        actions[i] = action;
        found = true;
      }
    }
    REQUIRE(found);
    last = &env.step(actions, buffers.view(), 1);
  }
  void run(int ticks) {
    for (int i = 0; i < ticks && last->outcome.state == EpisodeState::Running; ++i) {
      std::vector<Action> actions(last->decisions.size(), Action{});
      last = &env.step(actions, buffers.view(), 1);
    }
  }

  // The script.
  void play() {
    set_up();
    // Invisibility on the ghost itself.
    {
      const DecisionRequest d = until(ghost());
      const int invisibility = row(d, EffectFamily::Invisibility, 0.45f);
      REQUIRE(invisibility >= 0);
      REQUIRE(target1(d, invisibility, kAbilityTargetSelf));
      act(ghost(), Action{ActionKind::UseAbility, invisibility, kAbilityTargetSelf, -1});
    }
    // The smokepop belt pops on its wearer.
    {
      const DecisionRequest d = until(smoker());
      const int smoke = row(d, EffectFamily::Smoke);
      REQUIRE(smoke >= 0);
      REQUIRE(target1(d, smoke, kAbilityTargetSelf));
      act(smoker(), Action{ActionKind::UseAbility, smoke, kAbilityTargetSelf, -1});
    }
    // The low-shield pack drops its projector on its wearer's cell.
    {
      const DecisionRequest d = until(shielder());
      const int shield = row(d, EffectFamily::ShieldBubble);
      REQUIRE(shield >= 0);
      REQUIRE(target1(d, shield, kAbilityTargetSelf));
      act(shielder(), Action{ActionKind::UseAbility, shield, kAbilityTargetSelf, -1});
    }
    // Skip carries an enemy to the legal destination furthest west.
    {
      const DecisionRequest d = until(caster());
      const int skip = row(d, EffectFamily::TeleportOrJump, 0.25f);
      REQUIRE(skip >= 0);
      const int enemy = first_enemy_slot(d, skip);
      REQUIRE(enemy >= 0);
      const int cell = best_cell(d, skip, true, [](Cell c) { return static_cast<float>(c.x); });
      REQUIRE(cell >= 0);
      act(caster(), Action{ActionKind::UseAbility, skip, enemy, cell});
    }
    // Wallraise on the legal cell nearest the middle of the field.
    {
      const DecisionRequest d = until(caster());
      const int wallraise = row(d, EffectFamily::Wallraise, 0.35f);
      REQUIRE(wallraise >= 0);
      const int cell = best_cell(d, wallraise, false, [](Cell c) {
        return static_cast<float>(std::abs(c.x - 20) + std::abs(c.z - 20));
      });
      REQUIRE(cell >= 0);
      act(caster(), Action{ActionKind::UseAbility, wallraise, kAbilityTargetCellBase + cell, -1});
    }
    // The jump pack leaps to the legal cell furthest east.
    {
      const DecisionRequest d = until(jumper());
      const int jump = row(d, EffectFamily::TeleportOrJump);
      REQUIRE(jump >= 0);
      const int cell = best_cell(d, jump, false, [](Cell c) { return -static_cast<float>(c.x); });
      REQUIRE(cell >= 0);
      act(jumper(), Action{ActionKind::UseAbility, jump, kAbilityTargetCellBase + cell, -1});
    }
    // The turret pack deploys its turret on the legal cell nearest (12, 3),
    // clear of the low-shield's bubble (which stops a capsule flying into
    // it).
    {
      const DecisionRequest d = until(gunner());
      const int turret = row(d, EffectFamily::SpawnTurret);
      REQUIRE(turret >= 0);
      const int cell = best_cell(d, turret, false, [](Cell c) {
        return static_cast<float>(std::abs(c.x - 12) + std::abs(c.z - 3));
      });
      REQUIRE(cell >= 0);
      act(gunner(), Action{ActionKind::UseAbility, turret, kAbilityTargetCellBase + cell, -1});
    }
    // Burden on an enemy, Focus on the ghost.
    {
      const DecisionRequest d = until(caster());
      const int burden = row(d, EffectFamily::Debuff, 0.08f);
      REQUIRE(burden >= 0);
      const int enemy = first_enemy_slot(d, burden);
      REQUIRE(enemy >= 0);
      act(caster(), Action{ActionKind::UseAbility, burden, enemy, -1});
    }
    {
      const DecisionRequest d = until(ghost());
      const int focus = row(d, EffectFamily::Buff, 0.15f);
      REQUIRE(focus >= 0);
      REQUIRE(target1(d, focus, kAbilityTargetSelf));
      act(ghost(), Action{ActionKind::UseAbility, focus, kAbilityTargetSelf, -1});
    }
    // Until Invisibility wears off: the casts resolve, the jump lands and
    // falling gas records (ticks divisible by 250) pass meanwhile.
    for (int i = 0; i < 1200 && is_psychologically_invisible(world(), pawn(ghost())); ++i) run(1);
    REQUIRE(!is_psychologically_invisible(world(), pawn(ghost())));
  }
};

template <class T>
std::vector<std::pair<int, T>> events_of(const Replay& replay) {
  std::vector<std::pair<int, T>> out;
  for (const ReplayFrame& frame : replay.frames) {
    for (const ReplayEvent& event : frame.events) {
      if (const auto* e = std::get_if<T>(&event)) out.emplace_back(frame.tick, *e);
    }
  }
  return out;
}

}  // namespace

TEST_CASE("replay: a scripted full-suite fight records its gas, shield, flight, turret battery, casts and effects") {
  Suite suite(true);
  suite.play();
  REQUIRE(suite.last->outcome.state == EpisodeState::Running);
  const Replay& replay = *suite.env.replay();
  World& world = suite.world();
  const int width = replay.map.width;

  // The ability uses as they activate (packs are no abilities): a cast goes
  // off after its warmup, so Skip, ordered after Invisibility, activates
  // before it.
  const auto abilities = events_of<ReplayAbility>(replay);
  std::vector<std::string> cast;
  std::map<std::string, std::pair<int, ReplayAbility>> by_name;
  for (const auto& [tick, a] : abilities) {
    cast.push_back(a.ability);
    by_name.emplace(a.ability, std::make_pair(tick, a));
  }
  REQUIRE(cast == (std::vector<std::string>{"Skip", "Invisibility", "Wallraise", "Burden", "Focus"}));
  const auto& [skip_tick, skip] = by_name.at("Skip");
  CHECK_EQ(skip.caster, suite.caster());
  CHECK(skip.effects == (std::vector<std::string>{"stun", "teleport_or_jump"}));
  REQUIRE(skip.destination.cell.is_valid());
  // The skipped enemy stands on the destination from the cast's tick on (the
  // teleport is part of the activation).
  const ThingId skipped = skip.target.thing;
  CHECK(std::ranges::find(suite.theirs, skipped) != suite.theirs.end());
  Cell skipped_cell = Cell::invalid();
  for (const auto& [tick, p] : events_of<ReplayPawn>(replay)) {
    if (p.id == skipped && p.cell && tick <= skip_tick) skipped_cell = *p.cell;
  }
  CHECK_EQ(skipped_cell, skip.destination.cell);

  // Wallraise: five raised rocks in a cross on the target cell.
  const Cell wall = by_name.at("Wallraise").second.target.cell;
  REQUIRE(wall.is_valid());
  std::set<std::pair<int, int>> rocks;
  for (const auto& [tick, s] : events_of<ReplaySpawn>(replay)) {
    if (s.thing.def == "RaisedRocks") {
      CHECK_EQ(tick, by_name.at("Wallraise").first);
      rocks.insert({s.thing.cell.x - wall.x, s.thing.cell.z - wall.z});
    }
  }
  CHECK(rocks == (std::set<std::pair<int, int>>{{0, 0}, {1, 0}, {-1, 0}, {0, 1}, {0, -1}}));

  // The timed effects: Burden's PsychicBurden on the enemy (a debuff), and on
  // the ghost Invisibility's PsychicInvisibility and Focus's PsychicFocus.
  std::map<std::string, std::pair<int, ReplayEffect>> first_effects;
  for (const auto& [tick, e] : events_of<ReplayEffect>(replay)) {
    if (e.def) first_effects.emplace(*e.def, std::make_pair(tick, e));
  }
  REQUIRE(first_effects.contains("PsychicInvisibility"));
  REQUIRE(first_effects.contains("PsychicBurden"));
  REQUIRE(first_effects.contains("PsychicFocus"));
  const auto& [invisibility_tick, invisibility] = first_effects.at("PsychicInvisibility");
  CHECK_EQ(invisibility_tick, by_name.at("Invisibility").first);
  CHECK_EQ(invisibility.pawn, suite.ghost());
  CHECK_EQ(invisibility.family, std::optional<std::string>("invisibility"));
  CHECK_EQ(first_effects.at("PsychicBurden").second.family, std::optional<std::string>("debuff"));
  CHECK_EQ(first_effects.at("PsychicBurden").first, by_name.at("Burden").first);
  CHECK(std::ranges::find(suite.theirs, first_effects.at("PsychicBurden").second.pawn) != suite.theirs.end());
  CHECK_EQ(first_effects.at("PsychicFocus").second.family, std::optional<std::string>("buff"));
  // Invisibility lasts Ability_Duration 15 s times the ghost's psychic
  // sensitivity; the hediff ticks once on its cast's tick before the record.
  const float sensitivity = world.stats->stat_value(suite.pawn(suite.ghost()),
                                                    world.pack().get<StatDef>("PsychicSensitivity"), true);
  CHECK_NEAR(static_cast<float>(invisibility.ticks.value + 1), 900.0f * sensitivity, 1.0f);
  // The ghost turns invisible on the cast's tick and visible again when its
  // count runs out, the tick its effect ends.
  std::vector<std::pair<int, bool>> visibility;
  for (const auto& [tick, p] : events_of<ReplayPawn>(replay)) {
    if (p.id == suite.ghost() && p.invisible) visibility.emplace_back(tick, *p.invisible);
  }
  int invisibility_end = -1;
  for (const auto& [tick, e] : events_of<ReplayEffectEnd>(replay)) {
    if (e.pawn == invisibility.pawn && e.hediff == invisibility.hediff) invisibility_end = tick;
  }
  CHECK_EQ(invisibility_end, invisibility_tick + invisibility.ticks.value);
  CHECK(visibility == (std::vector<std::pair<int, bool>>{{replay.start_tick, false}, {invisibility_tick, true},
                                                         {invisibility_end, false}}));
  CHECK(!is_psychologically_invisible(world, suite.pawn(suite.ghost())));
  // The effects still on: their records give the live ticks left.
  for (const auto& [name, first] : first_effects) {
    const auto& [tick, e] = first;
    const Pawn& target = suite.pawn(e.pawn);
    const auto live = std::ranges::find_if(target.health.hediffs, [&](const HediffRecord& h) {
      return h.load_id == e.hediff;
    });
    if (name == "PsychicInvisibility") {
      CHECK(live == target.health.hediffs.end());
      continue;
    }
    REQUIRE(live != target.health.hediffs.end());
    ReplayCountdown last = e.ticks;
    int last_tick = tick;
    for (const auto& [t, later] : events_of<ReplayEffect>(replay)) {
      if (later.pawn == e.pawn && later.hediff == e.hediff && t > last_tick) {
        last = later.ticks;
        last_tick = t;
      }
    }
    CHECK_EQ(last.at(last_tick, world.tick()), live->ticks_to_disappear);
  }

  // The smokepop: its Smoke explosion spreads over a few ticks, and each
  // cell it affects holds 255 blind smoke on that tick, the 69 cells within
  // 4.9 of the smoker (GenRadial.NumCellsInRadius); the falling records come
  // on the ticks divisible by 250, and the gas the replay gives at such a
  // tick is the live grid's.
  const auto gas = events_of<ReplayGas>(replay);
  REQUIRE(!gas.empty());
  CHECK_EQ(gas.front().second.gas, "BlindSmoke");
  std::set<std::pair<int, int>> blasted;
  for (const auto& [tick, b] : events_of<ReplayBlast>(replay)) {
    for (const Cell c : b.cells) blasted.insert({tick, c.z * width + c.x});
  }
  std::set<std::pair<int, int>> filled;
  for (const auto& [tick, g] : gas) {
    for (const auto& [index, density] : g.cells) {
      if (density == 255) filled.insert({tick, index});
    }
  }
  CHECK_EQ(filled.size(), 69u);
  CHECK(filled == blasted);
  std::vector<int> densities(static_cast<std::size_t>(width * replay.map.height), 0);
  int falling = 0;
  for (const auto& [tick, g] : gas) {
    for (const auto& [index, density] : g.cells) {
      falling += density > 0 && density < densities[static_cast<std::size_t>(index)] ? 1 : 0;
      if (density > 0 && density < densities[static_cast<std::size_t>(index)]) CHECK_EQ(tick % 250, 0);
      densities[static_cast<std::size_t>(index)] = density;
    }
  }
  CHECK(falling > 0);
  suite.run(250 - world.tick() % 250);
  const Replay& later = *suite.env.replay();
  std::fill(densities.begin(), densities.end(), 0);
  for (const auto& [tick, g] : events_of<ReplayGas>(later)) {
    for (const auto& [index, density] : g.cells) densities[static_cast<std::size_t>(index)] = density;
  }
  CHECK_EQ(world.tick() % 250, 0);
  int mismatches = 0;
  for (int index = 0; index < width * later.map.height; ++index) {
    const Cell c(index % width, index / width);
    mismatches += densities[static_cast<std::size_t>(index)] != world.map().gas_grid().density_at(c, GasType::BlindSmoke)
                      ? 1
                      : 0;
  }
  CHECK_EQ(mismatches, 0);

  // The low-shield's projector: a 4.9 radius bubble without hit points,
  // active, burning out 1800 ticks after its spawn.
  const auto shields = events_of<ReplayShield>(later);
  REQUIRE(!shields.empty());
  const auto& [shield_tick, shield] = shields.front();
  CHECK_NEAR(*shield.radius, 4.9f, 1e-6f);
  CHECK_EQ(*shield.hit_points, -1);
  CHECK_EQ(*shield.max_hit_points, -1);
  CHECK_EQ(*shield.active, true);
  CHECK_EQ(shield.expires->value, 1800);
  CHECK(!shield.expires->held);
  const Thing* projector = world.find(shield.id);
  CHECK_EQ(projector->def->def_name, "BroadshieldProjector");
  CHECK_EQ(projector->spawned_tick, shield_tick);

  // The jump: a flight record for the jumper from its take-off cell to the
  // landing, the pawn back on the map there once the flight time passed.
  const auto flights = events_of<ReplayFlight>(later);
  REQUIRE(flights.size() == 1u);
  const auto& [flight_tick, flight] = flights.front();
  CHECK_EQ(flight.pawn, suite.jumper());
  CHECK_EQ(flight.flying, 0);
  CHECK_EQ(flight.ticks, combat::flight_ticks(world.pack().get<ThingDef>("PawnFlyer"),
                                              Cell(6, 28).distance_to(flight.cell)));
  CHECK_NEAR(flight.origin_x, 6.5f, 1e-4f);
  CHECK_NEAR(flight.origin_z, 28.5f, 1e-4f);
  CHECK_EQ(suite.pawn(suite.jumper()).position, flight.cell);
  int landed = -1;
  for (const auto& [tick, d] : events_of<ReplayDespawn>(later)) {
    if (d.id == flight.id) landed = tick;
  }
  CHECK_EQ(landed, flight_tick + flight.ticks + 1);

  // The tactical turret: its battery of 12500 ticks on its first record,
  // counting down from the turret's spawn.
  bool battery = false;
  for (const auto& [tick, t] : events_of<ReplayTurret>(later)) {
    if (!t.battery) continue;
    const Thing& turret = *world.find(t.id);
    CHECK_EQ(turret.def->def_name, "Turret_TacticalTurret");
    CHECK_EQ(turret.faction, suite.pawn(suite.gunner()).faction);
    if (!battery) CHECK_EQ(t.battery->value, 12500);
    battery = true;
  }
  CHECK(battery);

  // The decisions' uses name the packs and abilities.
  std::vector<std::string> uses;
  for (const auto& [tick, d] : events_of<ReplayDecision>(later)) {
    if (d.use) uses.push_back(d.use->usable + " " + d.use->def);
  }
  CHECK(uses == (std::vector<std::string>{"ability Invisibility", "pack Apparel_SmokepopBelt",
                                          "pack Apparel_PackBroadshield", "ability Skip", "ability Wallraise",
                                          "pack Apparel_PackJump", "pack Apparel_PackTurret", "ability Burden",
                                          "ability Focus"}));

  // Written and read back it is the same replay; the same fight gives the
  // same bytes, and recording leaves the fight's state alone.
  const std::string bytes = replay_to_json(later).dump();
  CHECK(replay_from_json(Json::parse(bytes)) == later);
  Suite again(true);
  again.play();
  again.run(250 - again.world().tick() % 250);
  CHECK(replay_to_json(*again.env.replay()).dump() == bytes);
  Suite unrecorded(false);
  unrecorded.play();
  unrecorded.run(250 - unrecorded.world().tick() % 250);
  CHECK_EQ(unrecorded.env.simulation().state_hash(), suite.env.simulation().state_hash());

  if (const char* dir = std::getenv("RWSIM_REPLAY_FIXTURES"); dir != nullptr) {
    io::write_file((std::filesystem::path(dir) / "full_suite.json").string(), bytes);
  } else {
    // A vanilla fight's replay keeps its bytes: the viewer's fixture recorded
    // from this fight is the same file (tools/replay/testdata/README.md
    // regenerates both together).
    CHECK(bytes == io::read_file(test::source_path("tools/replay/testdata/full_suite.json")));
  }
}
