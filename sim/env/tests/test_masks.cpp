// Legal action masks (mask.hpp; DESIGN.md "Masking"; SIM-BUILD-PLAYBOOK
// Override 2): Continue always, nothing else for a pawn that cannot act,
// Continue and Idle for a stunned one; no attack on a downed enemy; the
// adjacent melee threat locks a raider's gun (Verb_LaunchProjectile.Available)
// but not a colonist's; ground targets for a verb that targets cells; Use
// ability always masked; teammate intents hidden for vanilla teammates and
// with see_intents off.

#include <algorithm>

#include "env_fixture.hpp"
#include "rwsim/test/test.hpp"

using namespace rwsim;
using namespace rwsim::env;
using namespace rwsim::env_test;

namespace {

constexpr std::size_t kind(ActionKind k) { return static_cast<std::size_t>(k); }

int legal_attacks(const ActionMask& mask) {
  return static_cast<int>(std::ranges::count(mask.attack, std::uint8_t{1}));
}

}  // namespace

TEST_CASE("masks: a standing pawn may Continue, Idle, Move and Attack; Use ability without a usable thing is masked") {
  Scene scene({30, 20});
  Pawn& me = scene.spawn_human(scene.colony, {5, 10});
  scene.equip(me, "Gun_AssaultRifle");
  Pawn& enemy = scene.spawn_human(scene.pirates, {15, 10});
  const EpisodeView episode = skirmish({&me}, {&enemy});
  scene.observe(episode, me);
  const ActionMask& mask = scene.builder.mask();
  CHECK_EQ(mask.kinds[kind(ActionKind::Continue)], 1);
  CHECK_EQ(mask.kinds[kind(ActionKind::Idle)], 1);
  CHECK_EQ(mask.kinds[kind(ActionKind::Move)], 1);
  CHECK_EQ(mask.kinds[kind(ActionKind::Attack)], 1);
  CHECK_EQ(mask.kinds[kind(ActionKind::UseAbility)], 0);
  CHECK_EQ(mask.move[0], 1);
  // Rows past the candidates and attack slots past the targets stay masked.
  for (std::size_t row = scene.builder.candidates().size(); row < mask.move.size(); ++row) CHECK_EQ(mask.move[row], 0);
  for (int slot = 1; slot < kAttackTargetSlots; ++slot) {
    for (int verb = 0; verb < kMaxVerbSlots; ++verb) CHECK_EQ(mask.attack[attack_option(slot, verb)], 0);
  }
  const ResolvedAction attack = scene.builder.resolve({ActionKind::Attack, attack_option(0, kVerbSlotPrimary)});
  CHECK(attack.target.thing == &enemy);
  CHECK(attack.verb == scene.builder.context().verbs[kVerbSlotPrimary].ref);
  CHECK(attack.verb.owner == me.equipment.front()->id);
  const ResolvedAction move = scene.builder.resolve({ActionKind::Move, 1});
  CHECK_EQ(move.cell, scene.builder.candidates()[1].cell);
  CHECK_THROWS_AS(scene.builder.resolve({ActionKind::UseAbility, 0}), std::invalid_argument);
  CHECK_THROWS_AS(scene.builder.resolve({ActionKind::Attack, attack_option(3, 0)}), std::invalid_argument);
}

TEST_CASE("masks: a downed pawn may only Continue, a stunned one Continue or Idle") {
  Scene scene({30, 20});
  Pawn& me = scene.spawn_human(scene.colony, {5, 10});
  scene.equip(me, "Gun_AssaultRifle");
  Pawn& enemy = scene.spawn_human(scene.pirates, {15, 10});
  const EpisodeView episode = skirmish({&me}, {&enemy});

  combat::stun_for(me, 30);
  scene.observe(episode, me);
  CHECK_EQ(scene.builder.mask().kinds[kind(ActionKind::Continue)], 1);
  CHECK_EQ(scene.builder.mask().kinds[kind(ActionKind::Idle)], 1);
  CHECK_EQ(scene.builder.mask().kinds[kind(ActionKind::Move)], 0);
  CHECK_EQ(scene.builder.mask().kinds[kind(ActionKind::Attack)], 0);
  CHECK_EQ(legal_attacks(scene.builder.mask()), 0);
  me.combat.stunner.stun_ticks_left = 0;

  me.health.state = PawnHealthState::Down;
  scene.observe(episode, me);
  CHECK_EQ(scene.builder.mask().kinds[kind(ActionKind::Continue)], 1);
  CHECK_EQ(scene.builder.mask().kinds[kind(ActionKind::Idle)], 0);
  CHECK_EQ(scene.builder.mask().kinds[kind(ActionKind::Move)], 0);
  CHECK_EQ(scene.builder.mask().kinds[kind(ActionKind::Attack)], 0);
  CHECK_EQ(scene.feature("self", 0, "downed"), 1.0f);
  // Row 0 still describes where it lies.
  REQUIRE(scene.builder.candidates().size() == 1u);
  CHECK_EQ(scene.builder.candidates().front().cell, me.position);
}

TEST_CASE("masks: no attack on a downed enemy, which stays observed") {
  Scene scene({30, 20});
  Pawn& me = scene.spawn_human(scene.colony, {5, 10});
  scene.equip(me, "Gun_AssaultRifle");
  Pawn& standing = scene.spawn_human(scene.pirates, {15, 12});
  Pawn& fallen = scene.spawn_human(scene.pirates, {6, 10});
  fallen.health.state = PawnHealthState::Down;
  const EpisodeView episode = skirmish({&me}, {&standing, &fallen});
  scene.observe(episode, me);
  // Standing enemies first, then the downed one.
  CHECK_EQ(enemy_row(scene.builder, standing), 0);
  CHECK_EQ(enemy_row(scene.builder, fallen), 1);
  CHECK_EQ(scene.feature("enemy", 1, "downed"), 1.0f);
  CHECK_EQ(scene.builder.mask().attack[attack_option(0, kVerbSlotPrimary)], 1);
  CHECK_EQ(scene.builder.mask().attack[attack_option(1, kVerbSlotPrimary)], 0);
  CHECK_EQ(scene.builder.mask().attack[attack_option(1, kVerbSlotMelee)], 0);
}

TEST_CASE("masks: an adjacent melee threat locks a raider's gun but not a colonist's") {
  for (const bool raider : {true, false}) {
    Scene scene({30, 20});
    Faction* own = raider ? scene.pirates : scene.colony;
    Faction* other = raider ? scene.colony : scene.pirates;
    Pawn& me = scene.spawn_human(own, {5, 10});
    scene.equip(me, "Gun_AssaultRifle");
    Pawn& brawler = scene.spawn_human(other, {6, 10});
    Pawn& shooter = scene.spawn_human(other, {15, 12});
    // Pawn_MindState.meleeThreat, harmed this tick (MeleeThreatStillThreat).
    scene.world.set_tick(50);
    me.ai.mind.melee_threat = &brawler;
    me.ai.mind.last_melee_threat_harm_tick = 50;
    const EpisodeView episode = skirmish({&me}, {&brawler, &shooter});
    scene.observe(episode, me);
    const int far = enemy_row(scene.builder, shooter);
    const int near = enemy_row(scene.builder, brawler);
    REQUIRE(far >= 0);
    REQUIRE(near >= 0);
    CHECK_EQ(scene.builder.mask().attack[attack_option(far, kVerbSlotPrimary)], raider ? 0 : 1);
    CHECK_EQ(scene.feature("self", 0, "melee_locked"), raider ? 1.0f : 0.0f);
    // An adjacent standing enemy is inside the rifle's minimum range for both
    // (VerbProperties.EffectiveMinRange 1.421); melee is legal for both.
    CHECK_EQ(scene.builder.mask().attack[attack_option(near, kVerbSlotPrimary)], 0);
    CHECK_EQ(scene.builder.mask().attack[attack_option(near, kVerbSlotMelee)], 1);
    CHECK_EQ(scene.feature("verb", kVerbSlotPrimary, "available"), raider ? 0.0f : 1.0f);
  }
}

TEST_CASE("masks: a frag grenade targets the cells of enemies in its range") {
  Scene scene({40, 20});
  Pawn& me = scene.spawn_human(scene.colony, {5, 10});
  scene.equip(me, "Weapon_GrenadeFrag");
  Pawn& near = scene.spawn_human(scene.pirates, {13, 10});
  Pawn& beside = scene.spawn_human(scene.pirates, {13, 11});
  Pawn& far = scene.spawn_human(scene.pirates, {30, 10});
  const EpisodeView episode = skirmish({&me}, {&near, &beside, &far});
  scene.observe(episode, me);
  const Targets& targets = scene.builder.targets();
  // Weapon_GrenadeFrag throws Proj_GrenadeFrag, explosionRadius 1.9.
  CHECK_NEAR(targets.cell_blast_radius, 1.9f, 1e-6f);
  REQUIRE(targets.cells.size() == 3u);
  CHECK_EQ(targets.cells[0].cell, near.position);
  CHECK_EQ(targets.cells[0].enemies_in_blast, 2);
  CHECK_EQ(targets.cells[0].allies_in_blast, 0);
  CHECK_EQ(scene.valid_rows("cell_target"), 3);
  CHECK_EQ(scene.feature("cell_target", 0, "can_hit_now"), 1.0f);
  // Range 12.9: the cell 8 away is legal, the one 25 away is not.
  CHECK_EQ(scene.builder.mask().attack[attack_option(kCellSlotBase + 0, kVerbSlotPrimary)], 1);
  CHECK_EQ(scene.builder.mask().attack[attack_option(kCellSlotBase + 2, kVerbSlotPrimary)], 0);
  // A melee blow takes no cell.
  CHECK_EQ(scene.builder.mask().attack[attack_option(kCellSlotBase + 0, kVerbSlotMelee)], 0);
  const ResolvedAction throw_at = scene.builder.resolve({ActionKind::Attack, attack_option(kCellSlotBase, kVerbSlotPrimary)});
  CHECK(!throw_at.target.has_thing());
  CHECK_EQ(throw_at.target.cell, near.position);
  CHECK_EQ(scene.feature("verb", kVerbSlotPrimary, "targets_cells"), 1.0f);
}

TEST_CASE("masks: a hidden conduit adds no structure or grenade target") {
  Scene scene({30, 20});
  Pawn& me = scene.spawn_human(scene.colony, {5, 10});
  scene.equip(me, "Weapon_GrenadeFrag");
  Pawn& enemy = scene.spawn_human(scene.pirates, {13, 10});
  Building& hidden = scene.spawn_building("HiddenConduit", {13, 10});
  hidden.faction = scene.pirates->id;
  Building& empty = scene.spawn_building("HiddenConduit", {12, 8});
  empty.faction = scene.pirates->id;
  EpisodeView episode = skirmish({&me}, {&enemy});
  // Even a scenario tag cannot make stock HiddenConduit eligible.
  episode.high_value_things.push_back(hidden.id);
  episode.high_value_things.push_back(empty.id);
  scene.observe(episode, me);
  CHECK_EQ(structure_row(scene.builder, hidden), -1);
  CHECK_EQ(structure_row(scene.builder, empty), -1);
  CHECK(!attack_legal(scene.builder.context(), LocalTarget(&hidden), kVerbSlotMelee));

  // A legitimate grenade target still exists on the overlaid pawn cell.
  REQUIRE(scene.builder.targets().cells.size() == 1u);
  CHECK_EQ(scene.builder.targets().cells.front().cell, enemy.position);
  CHECK_EQ(scene.builder.mask().attack[attack_option(kCellSlotBase, kVerbSlotPrimary)], 1);
}

TEST_CASE("masks: teammate intents are hidden for vanilla teammates and with see_intents off") {
  Scene scene({30, 20});
  Pawn& me = scene.spawn_human(scene.colony, {5, 10});
  Pawn& mate = scene.spawn_human(scene.colony, {6, 12});
  Pawn& enemy = scene.spawn_human(scene.pirates, {20, 10});
  mate.ai.intent = PawnIntent{IntentKind::Move, LocalTarget(Cell(9, 12)), {}};
  EpisodeView episode = skirmish({&me, &mate}, {&enemy});
  episode.teams[0].participants[1].intent_tick = 0;
  scene.world.set_tick(30);

  scene.observe(episode, me);
  CHECK_EQ(scene.feature("teammate", 0, "intent_known"), 1.0f);
  CHECK_EQ(scene.feature("teammate", 0, "intent", 2), 1.0f);
  CHECK_EQ(scene.feature("teammate", 0, "controller", 1), 1.0f);
  // The Move target (9, 12) relative to the pawn at (5, 10).
  CHECK_NEAR(scene.feature("teammate", 0, "intent_target", 0), 4.0f / 40.0f, 1e-6f);
  CHECK_NEAR(scene.feature("teammate", 0, "intent_target", 1), 2.0f / 40.0f, 1e-6f);
  CHECK_EQ(scene.feature("teammate", 0, "intent_age", 1), 1.0f);

  episode.teams[0].participants[1].controller = ControllerKind::Vanilla;
  scene.observe(episode, me);
  CHECK_EQ(scene.feature("teammate", 0, "intent_known"), 0.0f);
  CHECK_EQ(scene.feature("teammate", 0, "controller", 0), 1.0f);
  for (int k = 0; k < 4; ++k) CHECK_EQ(scene.feature("teammate", 0, "intent", k), 0.0f);
  CHECK_EQ(scene.feature("teammate", 0, "intent_target", 0), 0.0f);

  episode.teams[0].participants[1].controller = ControllerKind::Policy;
  episode.teams[0].tier.see_intents = false;
  scene.observe(episode, me);
  CHECK_EQ(scene.feature("teammate", 0, "intent_known"), 0.0f);
  CHECK_EQ(scene.feature("teammate", 0, "intent", 2), 0.0f);
}

TEST_CASE("masks: attention caps the enemy rows, standing enemies nearest first") {
  Scene scene({40, 20});
  Pawn& me = scene.spawn_human(scene.colony, {5, 10});
  std::vector<Pawn*> enemies;
  for (int i = 0; i < 6; ++i) enemies.push_back(&scene.spawn_human(scene.pirates, {30 - 3 * i, 10}));
  EpisodeView episode = skirmish({&me}, enemies);
  episode.teams[0].tier = TierSettings::low();
  scene.observe(episode, me);
  CHECK_EQ(scene.valid_rows("enemy"), 3);
  CHECK_EQ(enemy_row(scene.builder, *enemies[5]), 0);
  CHECK_EQ(enemy_row(scene.builder, *enemies[4]), 1);
  CHECK_EQ(enemy_row(scene.builder, *enemies[3]), 2);
  CHECK_EQ(scene.valid_rows("candidate"), 3);
  // Full map awareness still counts every enemy.
  CHECK_NEAR(scene.feature("context", 0, "standing_enemies"), std::log1p(6.0f), 1e-6f);
}

TEST_CASE("masks: hidden teammate orders cannot change targeting, crossfire or destination choices") {
  Scene scene({40, 30});
  Pawn& me = scene.spawn_human(scene.colony, {12, 12});
  scene.equip(me, "Gun_AssaultRifle");
  Pawn& mate = scene.spawn_human(scene.colony, {10, 15});
  Pawn& enemy = scene.spawn_human(scene.pirates, {22, 15});
  EpisodeView episode = skirmish({&me, &mate}, {&enemy});
  episode.teams[0].tier.see_intents = false;
  scene.observe(episode, me);
  const auto original = scene.buffers.features;
  REQUIRE(scene.builder.candidates().size() > 1);
  const Cell destination = scene.builder.candidates()[1].cell;

  mate.ai.intent = PawnIntent{IntentKind::Attack, LocalTarget(&enemy), {}};
  scene.observe(episode, me);
  CHECK_EQ(scene.feature("enemy", 0, "teammates_targeting"), 0.0f);
  CHECK(scene.buffers.features == original);

  mate.ai.intent = PawnIntent{IntentKind::Move, LocalTarget(destination), {}};
  scene.observe(episode, me);
  CHECK(scene.buffers.features == original);

  // A visible warmup still counts even when the teammate's next order is hidden.
  mate.combat.stance.kind = StanceKind::Warmup;
  mate.combat.stance.focus = LocalTarget(&enemy);
  scene.observe(episode, me);
  CHECK_EQ(scene.feature("enemy", 0, "teammates_targeting"), 0.25f);
}
