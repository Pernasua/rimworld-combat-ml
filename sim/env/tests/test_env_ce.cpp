// The Env on the Combat Extended pack set observes schema v3_ce: its own
// sizes, its verb rows (the ways to attack), Combat Extended's fields, the
// Reload and SwitchAmmo rows of Use ability and the v2 projection the weight
// surgery relies on; a vanilla env keeps schema v2.

#include <array>
#include <cmath>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "ce_env_fixture.hpp"
#include "env_fixture.hpp"
#include "rwsim/ai/job_tracker.hpp"
#include "rwsim/combat/apparel_verbs.hpp"
#include "rwsim/combat/ce_ammo.hpp"
#include "rwsim/combat/ce_collision.hpp"
#include "rwsim/combat/ce_fire_modes.hpp"
#include "rwsim/combat/ce_shooting.hpp"
#include "rwsim/combat/ce_suppression.hpp"
#include "rwsim/core/rng.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/stat_defs.hpp"
#include "rwsim/world/stat_source.hpp"
#include "rwsim/data/job_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/sight/shoot_line.hpp"
#include "rwsim/world/game_null_reference.hpp"
#include "rwsim/world/traverse_parms.hpp"

using namespace rwsim;
using namespace rwsim::env;
using namespace rwsim::env_test;

namespace {

// A column of a row of a family in a decision slot's observation.
float feature(const Env& env, const SlotBuffers& buffers, int slot, std::string_view family, int row,
              std::string_view field, int column = 0) {
  return slot_feature(env, buffers, slot, family, row, field, column);
}

bool row_present(const Env& env, const SlotBuffers& buffers, int slot, std::string_view family, int row) {
  const ObservationSchema& schema = env.schema();
  const TokenFamily& f = schema.family(family);
  return buffers.token_mask[static_cast<std::size_t>(slot * schema.token_mask_size + f.mask_offset + row)] != 0;
}

// Plays the policy side with seeded random legal actions (the bench's
// sample_legal_action) for at most the steps, calling check on every
// decision before it is answered.
template <class Check>
void play_random(Env& env, std::uint64_t seed, int steps, Check check) {
  SlotBuffers buffers(env);
  SeededRand rand(seed);
  const StepResult* result = &env.reset(seed, buffers.view());
  for (int step = 0; step < steps && result->outcome.state == EpisodeState::Running; ++step) {
    std::vector<Action> actions;
    for (const DecisionRequest& d : result->decisions) {
      check(d, buffers);
      actions.push_back(sample_legal_action(rand, buffers.mask(env, d.slot), env.schema()));
    }
    result = &env.step(actions, buffers.view());
  }
}

}  // namespace

TEST_CASE("env ce: an env of the Combat Extended ruleset observes schema v3_ce, a vanilla env schema v2") {
  Env ce(ce_pack(), ce_config_for(ce_rifles(), {"policy", "vanilla"}));
  CHECK(&ce.schema() == &ObservationSchema::v3_ce());
  Env vanilla(world_test::vanilla_pack(), config_for(colonist_duel(), {"policy", "vanilla"}));
  CHECK(&vanilla.schema() == &ObservationSchema::v2());

  SlotBuffers buffers(ce);
  CHECK_EQ(buffers.features.size(), static_cast<std::size_t>(6858));
  CHECK_EQ(buffers.action_mask.size(), static_cast<std::size_t>(973));
  const StepResult& result = ce.reset(5, buffers.view());
  REQUIRE(!result.decisions.empty());
  const int slot = result.decisions.front().slot;
  // A colonist's rifle: the three aim modes its CompFireModes offers and its
  // melee attack, each a verb row at its slot.
  for (int row = 0; row < kCeVerbSlots; ++row) {
    CHECK(row_present(ce, buffers, slot, "verb", row));
    CHECK_EQ(feature(ce, buffers, slot, "verb", row, "aim_mode", row), 1.0f);
  }
  // The ranged rows show the primary verb (its v2 slot one-hot), the last the
  // melee attack.
  CHECK_EQ(feature(ce, buffers, slot, "verb", kCeVerbSlotSnapshot, "slot", 0), 1.0f);
  CHECK_EQ(feature(ce, buffers, slot, "verb", kCeVerbSlotMelee, "slot", 1), 1.0f);
  CHECK_EQ(feature(ce, buffers, slot, "verb", kCeVerbSlotMelee, "melee"), 1.0f);
  // A full magazine of ball rounds: 30 of 30, and 90 carried rounds of the
  // set are three magazines (log1p(3)).
  CHECK_EQ(feature(ce, buffers, slot, "self", 0, "mag_frac"), 1.0f);
  CHECK_NEAR(feature(ce, buffers, slot, "self", 0, "reserve_ammo_frac"), std::log1p(3.0f), 1e-6f);
  CHECK_EQ(feature(ce, buffers, slot, "self", 0, "is_reloading"), 0.0f);
  // The 5.56mm ball round: 6 mm RHA and 34.18 MPa (Bullet_556x45mmNATO_FMJ),
  // the rifle's penetration multiplier 1.
  CHECK_NEAR(feature(ce, buffers, slot, "verb", kCeVerbSlotAimedShot, "penetration_rha"), 6.0f * 0.05f, 1e-6f);
  CHECK_NEAR(feature(ce, buffers, slot, "verb", kCeVerbSlotAimedShot, "penetration_mpa"), 34.18f * 0.01f, 1e-5f);
  // A rifle burst on AutoFire spends its rounds a shot and the magazine holds
  // them.
  CHECK_EQ(feature(ce, buffers, slot, "verb", kCeVerbSlotAimedShot, "has_ammo_for_burst"), 1.0f);
  CHECK_EQ(feature(ce, buffers, slot, "verb", kCeVerbSlotMelee, "pellet_count_log"), 0.0f);
}

TEST_CASE("env ce: a v3_ce observation projects onto v2 with every v2 field as v3_ce wrote it") {
  Env env(ce_pack(), ce_config_for(ce_rifles(), {"policy", "vanilla"}));
  const ObservationSchema& v3 = ObservationSchema::v3_ce();
  const ObservationSchema& v2 = ObservationSchema::v2();
  Buffers projected(v2);
  int decisions = 0;
  int verb_rows = 0;
  const auto check = [&](const DecisionRequest& d, SlotBuffers& buffers) {
    ++decisions;
    const std::span<float> features(buffers.features.data() + d.slot * v3.feature_size,
                                    static_cast<std::size_t>(v3.feature_size));
    const std::span<std::uint8_t> tokens(buffers.token_mask.data() + d.slot * v3.token_mask_size,
                                         static_cast<std::size_t>(v3.token_mask_size));
    const std::span<std::uint8_t> mask(buffers.action_mask.data() + d.slot * v3.action_mask_size,
                                       static_cast<std::size_t>(v3.action_mask_size));
    project_observation(v3, v2, {features, tokens, mask}, projected.view());
    for (const TokenFamily& family : v2.families) {
      const TokenFamily& source = v3.family(family.name);
      for (int row = 0; row < family.max_rows; ++row) {
        // The verb rows: v2's primary row is v3_ce's first present ranged
        // row, its melee row v3_ce's melee row.
        int from = row;
        if (family.name == "verb") {
          from = -1;
          for (int r = 0; r < kCeVerbSlots && from < 0; ++r) {
            const bool melee = r == kCeVerbSlotMelee;
            if (melee == (row == kVerbSlotMelee) && tokens[static_cast<std::size_t>(source.mask_offset + r)] != 0) {
              from = r;
            }
          }
          if (from < 0) continue;
          ++verb_rows;
        }
        const bool present = tokens[static_cast<std::size_t>(source.mask_offset + from)] != 0;
        CHECK_EQ(projected.token_mask[static_cast<std::size_t>(family.mask_offset + row)], present ? 1 : 0);
        for (const FeatureField& field : family.fields) {
          for (int c = 0; c < field.width; ++c) {
            const float was =
                features[static_cast<std::size_t>(source.feature_offset + from * source.width + field.offset + c)];
            const float is =
                projected.features[static_cast<std::size_t>(family.feature_offset + row * family.width + field.offset + c)];
            CHECK_EQ(is, present ? was : 0.0f);
          }
        }
      }
    }
    // The action mask: the kinds, Move, the ability parts as they are, an
    // Attack of the primary verb when one of the aim modes is legal.
    for (int i = 0; i < kActionKinds + kMaxCandidates; ++i) {
      CHECK_EQ(projected.action_mask[static_cast<std::size_t>(i)], mask[static_cast<std::size_t>(i)]);
    }
    for (int target = 0; target < kAttackTargetSlots; ++target) {
      std::uint8_t ranged = 0;
      for (int verb = 0; verb < kCeVerbSlotMelee; ++verb) {
        ranged |= mask[static_cast<std::size_t>(v3.attack_mask_offset + attack_option(target, verb, kCeVerbSlots))];
      }
      CHECK_EQ(projected.action_mask[static_cast<std::size_t>(v2.attack_mask_offset + attack_option(target, 0))], ranged);
      CHECK_EQ(projected.action_mask[static_cast<std::size_t>(v2.attack_mask_offset + attack_option(target, 1))],
               mask[static_cast<std::size_t>(v3.attack_mask_offset + attack_option(target, kCeVerbSlotMelee, kCeVerbSlots))]);
    }
    for (int i = 0; i < v2.action_mask_size - v2.ability_mask_offset; ++i) {
      CHECK_EQ(projected.action_mask[static_cast<std::size_t>(v2.ability_mask_offset + i)],
               mask[static_cast<std::size_t>(v3.ability_mask_offset + i)]);
    }
  };
  for (const std::uint64_t seed : {11, 12, 13, 14}) play_random(env, seed, 200, check);
  CHECK(decisions > 20);
  CHECK(verb_rows > 20);
}

namespace {

// The ability row whose flag column is set, -1 for none.
int ability_row_with(const Env& env, const SlotBuffers& buffers, int slot, std::string_view flag) {
  for (int row = 0; row < kMaxAbilities; ++row) {
    if (row_present(env, buffers, slot, "ability", row) && feature(env, buffers, slot, "ability", row, flag) == 1.0f) {
      return row;
    }
  }
  return -1;
}

std::uint8_t ability_target1(const Env& env, const SlotBuffers& buffers, int slot, int row, int target) {
  const ObservationSchema& schema = env.schema();
  return buffers.mask(env, slot)[static_cast<std::size_t>(schema.ability_target1_mask_offset + row * kAbilityTargets +
                                                          target)];
}

}  // namespace

TEST_CASE("env ce: Reload and SwitchAmmo are Use ability rows that reload and switch the rounds") {
  Env env(ce_pack(), ce_config_for(ce_rifles(), {"policy", "vanilla"}));
  SlotBuffers buffers(env);
  const StepResult& first = env.reset(5, buffers.view());
  REQUIRE(!first.decisions.empty());
  const DecisionRequest d = first.decisions.front();
  Pawn& pawn = pawn_of(env, d.pawn);
  Thing& gun = *primary(pawn);
  const DataPack& pack = *ce_pack();
  const ThingDef& ball = pack.get<ThingDef>("Ammo_556x45mmNATO_FMJ");
  const ThingDef& piercing = pack.get<ThingDef>("Ammo_556x45mmNATO_AP");
  CHECK(combat::ce::selected_ammo(gun) == &ball);

  // The rows: Reload (a full magazine still reloads, as Command_Reload's
  // Reload does: TryStartReload unloads and starts the job) and the switch to
  // the armor-piercing rounds it carries, each on the pawn itself.
  const int reload = ability_row_with(env, buffers, d.slot, "is_reload");
  const int switch_row = ability_row_with(env, buffers, d.slot, "is_ammo_switch");
  REQUIRE(reload >= 0);
  REQUIRE(switch_row >= 0);
  CHECK_EQ(ability_target1(env, buffers, d.slot, reload, kAbilityTargetSelf), 1);
  CHECK_EQ(ability_target1(env, buffers, d.slot, reload, kAbilityTargetEnemyBase), 0);
  CHECK_EQ(ability_target1(env, buffers, d.slot, switch_row, kAbilityTargetSelf), 1);
  CHECK_EQ(feature(env, buffers, d.slot, "ability", reload, "available_now"), 1.0f);
  CHECK_EQ(feature(env, buffers, d.slot, "ability", reload, "target_mode", 0), 1.0f);
  // Bullet_556x45mmNATO_AP: 12 mm RHA, 34.18 MPa; the ball round's 6 mm the
  // Reload loads.
  CHECK_NEAR(feature(env, buffers, d.slot, "ability", switch_row, "alt_penetration_rha"), 12.0f * 0.05f, 1e-6f);
  CHECK_NEAR(feature(env, buffers, d.slot, "ability", reload, "alt_penetration_rha"), 6.0f * 0.05f, 1e-6f);
  // The reload's wait (JobDriver_Reload): the rifle's reloadTime of 4 s, 240
  // ticks, times its CE_RangedWeapon_ReloadFactor over the colonist's
  // ReloadSpeed, rounded up.
  const World& world = env.simulation().world();
  const float factor = world.stats->stat_value(gun, pack.get<StatDef>("CE_RangedWeapon_ReloadFactor"), true);
  const float speed = world.stats->stat_value(pawn, pack.get<StatDef>("ReloadSpeed"), true);
  const int wait = mathf::ceil_to_int(240.0f * factor / speed);
  CHECK_NEAR(feature(env, buffers, d.slot, "ability", reload, "warmup_ticks"),
             std::log1p(static_cast<float>(wait) / 60.0f), 1e-6f);
  CHECK_EQ(feature(env, buffers, d.slot, "ability", reload, "warmup_ticks", 1), 1.0f);

  // The switch: the round becomes the selected one and the reload starts.
  std::vector<Action> actions;
  for (const DecisionRequest& decision : first.decisions) {
    actions.push_back(decision.pawn == d.pawn ? Action{ActionKind::UseAbility, switch_row, kAbilityTargetSelf, -1}
                                              : Action{ActionKind::Continue, -1});
  }
  env.step(actions, buffers.view(), 1);
  CHECK(combat::ce::selected_ammo(gun) == &piercing);
  REQUIRE(pawn.ai.cur_job.has_value());
  CHECK_EQ(pawn.ai.cur_job->def->def_name, "ReloadWeapon");
  // The pawn's own row shows the reload and its wait.
  Buffers observed(ObservationSchema::v3_ce());
  env.observe(d.pawn, observed.view());
  const TokenFamily& self = ObservationSchema::v3_ce().family("self");
  const auto self_value = [&](std::string_view field) {
    return observed.features[static_cast<std::size_t>(self.feature_offset + self.field(field).offset)];
  };
  CHECK_EQ(self_value("is_reloading"), 1.0f);
  CHECK(self_value("reload_ticks_left") > 0.0f);
  // The unload put the 30 ball rounds back: 120 carried rounds of the set,
  // four magazines, and an empty magazine.
  CHECK_EQ(self_value("mag_frac"), 0.0f);
  CHECK_NEAR(self_value("reserve_ammo_frac"), std::log1p(4.0f), 1e-6f);
}

TEST_CASE("env ce: a Reload through Use ability starts the reload job") {
  Env env(ce_pack(), ce_config_for(ce_rifles(), {"policy", "vanilla"}));
  SlotBuffers buffers(env);
  const StepResult& first = env.reset(9, buffers.view());
  REQUIRE(!first.decisions.empty());
  const DecisionRequest d = first.decisions.front();
  const int reload = ability_row_with(env, buffers, d.slot, "is_reload");
  REQUIRE(reload >= 0);
  std::vector<Action> actions;
  for (const DecisionRequest& decision : first.decisions) {
    actions.push_back(decision.pawn == d.pawn ? Action{ActionKind::UseAbility, reload, kAbilityTargetSelf, -1}
                                              : Action{ActionKind::Continue, -1});
  }
  env.step(actions, buffers.view(), 1);
  const Pawn& pawn = pawn_of(env, d.pawn);
  REQUIRE(pawn.ai.cur_job.has_value());
  CHECK_EQ(pawn.ai.cur_job->def->def_name, "ReloadWeapon");
  CHECK(pawn.ai.cur_job->player_forced);
}

namespace {

// The ability row whose effect is the effects column's label, -1 for none.
int ability_row_with_effect(const Env& env, const SlotBuffers& buffers, int slot, int effect_column) {
  for (int row = 0; row < kMaxAbilities; ++row) {
    if (row_present(env, buffers, slot, "ability", row) &&
        feature(env, buffers, slot, "ability", row, "effects", effect_column) == 1.0f) {
      return row;
    }
  }
  return -1;
}

}  // namespace

TEST_CASE("env ce: the turret pack and the grenadier armor's launcher are Use ability rows under Combat Extended") {
  Env env(ce_pack(), ce_config_for(ce_packs(), {"policy", "vanilla"}));
  SlotBuffers buffers(env);
  const StepResult* result = &env.reset(3, buffers.view());
  const std::vector<ThingId> colonists = team_pawns(env, 0);
  REQUIRE(colonists.size() == 2);
  // The colonists decide one at a time: answer Continue until the pack
  // wearer and the grenadier have each shown their rows.
  const int spawn_turret = static_cast<int>(EffectFamily::SpawnTurret);
  const int damage = static_cast<int>(EffectFamily::Damage);
  const int cell_mode = static_cast<int>(TargetMode::Cell);
  bool turret_seen = false;
  bool launcher_seen = false;
  std::optional<Action> deploy;
  std::optional<Action> launch;
  for (int step = 0; step < 40 && (!turret_seen || !launcher_seen); ++step) {
    std::vector<Action> actions;
    for (const DecisionRequest& d : result->decisions) {
      Action action{ActionKind::Continue, -1};
      if (d.pawn == colonists[0] && !turret_seen) {
        const int row = ability_row_with_effect(env, buffers, d.slot, spawn_turret);
        REQUIRE(row >= 0);
        turret_seen = true;
        CHECK_EQ(feature(env, buffers, d.slot, "ability", row, "target_mode", cell_mode), 1.0f);
        CHECK_EQ(feature(env, buffers, d.slot, "ability", row, "uses_charges"), 1.0f);
        // Verb_ShootCEOneUseStatic aims at a cell in its 25 cells.
        CHECK_NEAR(feature(env, buffers, d.slot, "ability", row, "range"), 25.0f / 40.0f, 1e-6f);
        for (int slot = kAbilityTargetCellBase; slot < kAbilityTargets && !deploy; ++slot) {
          if (ability_target1(env, buffers, d.slot, row, slot) != 0) deploy = Action{ActionKind::UseAbility, row, slot, -1};
        }
        REQUIRE(deploy.has_value());
        action = *deploy;
      } else if (d.pawn == colonists[1] && !launcher_seen) {
        const int row = ability_row_with_effect(env, buffers, d.slot, damage);
        REQUIRE(row >= 0);
        launcher_seen = true;
        CHECK_EQ(feature(env, buffers, d.slot, "ability", row, "target_mode", cell_mode), 1.0f);
        // The 30x29mm grenade's blast: explosionRadius 1 of Bullet_30x29mmGrenade_HE.
        CHECK_NEAR(feature(env, buffers, d.slot, "ability", row, "effect_radius"), 1.0f * 0.1f, 1e-6f);
        // Two grenades of CompApparelReloadable's maxCharges 2.
        CHECK_EQ(feature(env, buffers, d.slot, "ability", row, "charges_left"), 1.0f);
        for (int slot = kAbilityTargetEnemyBase; slot < kAbilityTargets && !launch; ++slot) {
          if (ability_target1(env, buffers, d.slot, row, slot) != 0) launch = Action{ActionKind::UseAbility, row, slot, -1};
        }
        REQUIRE(launch.has_value());
        action = *launch;
      }
      actions.push_back(action);
    }
    result = &env.step(actions, buffers.view());
  }
  CHECK(turret_seen);
  CHECK(launcher_seen);
  // The deployed pack: its capsule (ProjectileCE_SpawnsThing) lands and the
  // tactical turret, a Building_TurretGunCE, stands on the map; the
  // grenadier fires one of its two grenades.
  const Pawn& grenadier = pawn_of(env, colonists[1]);
  const Thing* armor = nullptr;
  for (const Thing* apparel : grenadier.apparel) {
    if (apparel->def->def_name == "Apparel_ArmorMarineGrenadier") armor = apparel;
  }
  REQUIRE(armor != nullptr);
  const auto turret_stands = [&] {
    for (const Thing* thing : env.simulation().world().map().lister_things().all_things()) {
      if (thing->spawned && thing->def->def_name == "Turret_TacticalTurret") return true;
    }
    return false;
  };
  for (int tick = 0; tick < 600 && result->outcome.state == EpisodeState::Running; ++tick) {
    if (turret_stands() && combat::remaining_charges(*armor) == 1) break;
    std::vector<Action> actions(result->decisions.size(), Action{ActionKind::Continue, -1});
    result = &env.step(actions, buffers.view(), 1);
  }
  CHECK(turret_stands());
  CHECK_EQ(combat::remaining_charges(*armor), 1);
}

TEST_CASE("env ce: a Combat Extended pack whose cast is refused stays no usable, the scenario naming why") {
  std::string message;
  try {
    static_cast<void>(ce_spec_from(R"({
      "format": "rwsim-scenario-1",
      "name": "ce_deadlife",
      "map": {"generator": "open", "size": 40},
      "teams": [
        {"faction": "PlayerColony", "side": "west", "squads": [
          {"pawns": [{"kind": "Colonist", "apparel": ["Apparel_DeadlifePack"]}], "lord": "none"}]},
        {"faction": "Pirate", "side": "east", "squads": [{"pawns": [{"kind": "Pirate"}], "lord": "assault_colony"}]}
      ],
      "ruleset": "combat_extended",
      "mod_packs": ["mods/combat_extended.json"]
    })"));
  } catch (const std::invalid_argument& error) {
    message = error.what();
  }
  CHECK(message.find("Apparel_DeadlifePack's Verb_ShootCEOneUseStatic is not a utility pack's verb, whose cast is "
                     "ported: Grenade_Deadlife: an explosion spawning Shell_Deadlife_Releasing is not ported") !=
        std::string::npos);
}

namespace {

// An observation of one pawn (Env::observe) with its attack options by
// target slot and v3_ce verb slot.
struct Observed {
  const ObservationSchema& schema;
  Buffers buffers;

  explicit Observed(const Env& env) : schema(env.schema()), buffers(env.schema()) {}
  void of(Env& env, ThingId pawn) { env.observe(pawn, buffers.view()); }
  bool attack(int target, int verb) const {
    return buffers.action_mask[static_cast<std::size_t>(schema.attack_mask_offset +
                                                        attack_option(target, verb, kCeVerbSlots))] != 0;
  }
  // The verb slot is legal at some enemy row.
  bool at_an_enemy(int verb) const {
    for (int target = 0; target < kMaxEnemies; ++target) {
      if (attack(target, verb)) return true;
    }
    return false;
  }
  // The verb slot is legal at some cell target row.
  bool at_a_cell(int verb) const {
    for (int row = 0; row < kMaxCellTargets; ++row) {
      if (attack(kMaxEnemies + kMaxStructureTargets + row, verb)) return true;
    }
    return false;
  }
  float feature(std::string_view family, int row, std::string_view field) const {
    const TokenFamily& f = schema.family(family);
    return buffers.features[static_cast<std::size_t>(f.feature_offset + row * f.width + f.field(field).offset)];
  }
  bool row(std::string_view family, int row) const {
    return buffers.token_mask[static_cast<std::size_t>(schema.family(family).mask_offset + row)] != 0;
  }
};

constexpr int kRangedVerbSlots[] = {kCeVerbSlotAimedShot, kCeVerbSlotSnapshot, kCeVerbSlotSuppressFire};

}  // namespace

TEST_CASE("env ce: an empty magazine refuses the aim modes and leaves melee") {
  Env env(ce_pack(), ce_config_for(ce_rifles(), {"policy", "vanilla"}));
  SlotBuffers slots(env);
  const StepResult& result = env.reset(5, slots.view());
  REQUIRE(!result.decisions.empty());
  const ThingId colonist = result.decisions.front().pawn;
  Observed seen(env);
  seen.of(env, colonist);
  for (const int verb : kRangedVerbSlots) CHECK(seen.at_an_enemy(verb));
  CHECK(seen.at_an_enemy(kCeVerbSlotMelee));
  // CompAmmoUser.CanBeFiredNow fails on an empty magazine: CompReload would
  // start the reload instead of the cast.
  Pawn& pawn = pawn_of(env, colonist);
  combat::ce::set_cur_mag_count(env.simulation().world(), *primary(pawn), 0);
  seen.of(env, colonist);
  for (const int verb : kRangedVerbSlots) {
    CHECK(!seen.at_an_enemy(verb));
    CHECK(seen.row("verb", verb));
    CHECK_EQ(seen.feature("verb", verb, "has_ammo_for_burst"), 0.0f);
  }
  CHECK(seen.at_an_enemy(kCeVerbSlotMelee));
  CHECK_EQ(seen.feature("self", 0, "mag_frac"), 0.0f);
}

TEST_CASE("env ce: a hunkering pawn may not attack in any way") {
  Env env(ce_pack(), ce_config_for(ce_rifles(), {"policy", "vanilla"}));
  SlotBuffers slots(env);
  const StepResult& result = env.reset(5, slots.view());
  REQUIRE(!result.decisions.empty());
  const ThingId colonist = result.decisions.front().pawn;
  Observed seen(env);
  World& world = env.simulation().world();
  Pawn& pawn = pawn_of(env, colonist);
  // Rounds flying past from the east until it hunkers (ten times its
  // threshold, CompSuppressable.IsHunkering).
  for (int i = 0; i < 40 && !combat::ce::is_hunkering(world, pawn); ++i) {
    combat::ce::add_suppression(world, pawn, 50.0f, pawn.position + Cell{10, 0});
  }
  REQUIRE(combat::ce::is_hunkering(world, pawn));
  seen.of(env, colonist);
  CHECK_EQ(seen.feature("self", 0, "is_hunkered"), 1.0f);
  for (int verb = 0; verb < kCeVerbSlots; ++verb) {
    CHECK(!seen.at_an_enemy(verb));
    CHECK(!seen.at_a_cell(verb));
  }
  // The other colonist, not suppressed, still may.
  for (const DecisionRequest& d : result.decisions) {
    if (d.pawn == colonist) continue;
    seen.of(env, d.pawn);
    CHECK(seen.at_an_enemy(kCeVerbSlotAimedShot));
  }
}

TEST_CASE("env ce: a pawn whose job Job.Clear emptied is observed as an observer reads it and can use nothing") {
  // IsHunkering's repair clears a HunkerDown job in place (ai's
  // clear_current_job); here the colonist's current job is cleared directly.
  Env env(ce_pack(), ce_config_for(ce_rifles(), {"policy", "vanilla"}));
  SlotBuffers slots(env);
  const StepResult& result = env.reset(5, slots.view());
  REQUIRE(!result.decisions.empty());
  const ThingId colonist = result.decisions.front().pawn;
  Observed seen(env);
  const auto any_use = [&] {
    if (seen.buffers.action_mask[static_cast<std::size_t>(seen.schema.kind_mask_offset) +
                                 static_cast<std::size_t>(ActionKind::UseAbility)] != 0) {
      return true;
    }
    for (int row = 0; row < kMaxAbilities; ++row) {
      if (seen.buffers.action_mask[static_cast<std::size_t>(seen.schema.ability_mask_offset + row)] != 0) return true;
    }
    return false;
  };
  seen.of(env, colonist);
  REQUIRE(any_use());
  Pawn& pawn = pawn_of(env, colonist);
  REQUIRE(pawn.ai.cur_job.has_value());
  clear_current_job(pawn);
  REQUIRE(cur_job_cleared(pawn));
  // The rule's reads raise the game's NullReferenceException (TraverseParms.For
  // of the pawn runs Job.GetCachedDriver), the env's are an observer's: its
  // own observation and its teammate's build, and it is not crouching.
  CHECK_THROWS_AS(TraverseParms::for_pawn(env.simulation().world(), pawn), GameNullReference);
  seen.of(env, colonist);
  CHECK_EQ(seen.feature("self", 0, "is_crouching"), 0.0f);
  for (const DecisionRequest& d : result.decisions) {
    if (d.pawn != colonist) seen.of(env, d.pawn);
  }
  // Every use would order a job, whose read of the cleared job raises first:
  // Use ability offers nothing.
  seen.of(env, colonist);
  CHECK(!any_use());
  // The fight runs on, the pawn holding its cleared job.
  std::vector<Action> actions(result.decisions.size(), Action{ActionKind::Continue, -1});
  env.step(actions, slots.view(), 5);
  CHECK(cur_job_cleared(pawn_of(env, colonist)));
}

TEST_CASE("env ce: frag grenades offer snapshots only, and a grenade launcher fires suppressively at a cell") {
  Env env(ce_pack(), ce_config_for(ce_grenadiers(), {"policy", "vanilla"}));
  SlotBuffers buffers(env);
  const StepResult* result = &env.reset(3, buffers.view());
  Observed seen(env);
  const DataPack& pack = *ce_pack();
  int grenade_snapshots = 0;
  int launcher_cells = 0;
  for (int step = 0; step < 200 && result->outcome.state == EpisodeState::Running; ++step) {
    std::vector<Action> actions;
    for (const DecisionRequest& d : result->decisions) {
      actions.push_back({ActionKind::Continue, -1});
      seen.of(env, d.pawn);
      const Thing* weapon = primary(pawn_of(env, d.pawn));
      if (weapon == nullptr) continue;
      if (weapon->def == &pack.get<ThingDef>("Weapon_GrenadeFrag")) {
        // Verb_ShootCE.ShouldAim needs CompFireModes: no aimed shot, no
        // suppressive fire, at a pawn or a cell.
        CHECK(!seen.row("verb", kCeVerbSlotAimedShot));
        CHECK(!seen.row("verb", kCeVerbSlotSuppressFire));
        CHECK(seen.row("verb", kCeVerbSlotSnapshot));
        for (const int verb : {kCeVerbSlotAimedShot, kCeVerbSlotSuppressFire}) {
          CHECK(!seen.at_an_enemy(verb));
          CHECK(!seen.at_a_cell(verb));
        }
        if (seen.at_an_enemy(kCeVerbSlotSnapshot)) ++grenade_snapshots;
      } else if (weapon->def == &pack.get<ThingDef>("CE_GrenadeLauncher")) {
        // The launcher's verb takes locations: suppressive fire at an
        // enemy's cell.
        if (seen.at_a_cell(kCeVerbSlotSuppressFire)) ++launcher_cells;
      }
    }
    result = &env.step(actions, buffers.view());
  }
  // The slashers come within the grenade's 4 to 10 cells.
  CHECK(grenade_snapshots > 0);
  CHECK(launcher_cells > 0);
}

TEST_CASE("env ce: an observation log of a Combat Extended fight holds schema v3_ce and reads back equal") {
  // The grenade launcher's cell targets are attack options past v2's 80.
  Env env(ce_pack(), ce_config_for(ce_grenadiers(), {"policy", "vanilla"}));
  env.set_recording(false, true);
  const ObservationSchema& v3 = env.schema();
  struct Seen {
    std::vector<float> features;
    std::vector<std::uint8_t> token_mask;
    std::vector<std::uint8_t> action_mask;
  };
  std::vector<Seen> seen;
  SeededRand rand(5);
  const Policy policy = [&](Env& e, const DecisionRequest& d, SlotBuffers& buffers) {
    const auto slice = [&](const auto& all, int size) {
      const auto begin = all.begin() + static_cast<std::ptrdiff_t>(d.slot) * size;
      return std::vector(begin, begin + size);
    };
    seen.push_back({slice(buffers.features, v3.feature_size), slice(buffers.token_mask, v3.token_mask_size),
                    slice(buffers.action_mask, v3.action_mask_size)});
    return sample_legal_action(rand, buffers.mask(e, d.slot), v3);
  };
  run_episode(env, 5, policy, 150);
  REQUIRE(env.observation_log() != nullptr);
  const ObservationLog& log = *env.observation_log();
  CHECK(log.schema == schema_json(v3));
  REQUIRE(log.records.size() == seen.size());
  REQUIRE(!seen.empty());
  const ObservationLog read = read_observation_log(write_observation_log(log), v3);
  CHECK(read == log);
  // Every byte the policy saw, the attack options past v2's 80 among them.
  Buffers buffers(v3);
  int late_options = 0;
  for (std::size_t i = 0; i < seen.size(); ++i) {
    fill_observation(v3, read.records[i], buffers.view());
    CHECK(buffers.features == seen[i].features);
    CHECK(buffers.token_mask == seen[i].token_mask);
    CHECK(buffers.action_mask == seen[i].action_mask);
    for (int option = kMaxAttackOptions; option < v3.attack_options(); ++option) {
      late_options += seen[i].action_mask[static_cast<std::size_t>(v3.attack_mask_offset + option)];
    }
  }
  CHECK(late_options > 0);
}

namespace {

// The launcher mercenary of ce_launcher_raid.
Pawn& launcher_mercenary(Env& env) {
  for (const ThingId id : team_pawns(env, 1)) {
    Pawn& pawn = pawn_of(env, id);
    if (primary(pawn) != nullptr && primary(pawn)->def->def_name == "CE_GrenadeLauncher") return pawn;
  }
  throw std::logic_error("ce_launcher_raid has no launcher mercenary");
}

}  // namespace

TEST_CASE("env ce: CE's fire selection leaves a controlled raider's aim mode to its controller") {
  // CompFireSelection.OnStartCastSuccess sets the modes of a pawn of the
  // game's AI as its cast starts (CE runs it only for pawns that are not the
  // player's): an area weapon's are always Snapshot and AutoFire
  // (OptimizeModes), where the launcher starts in its aiAimMode,
  // SuppressFire. A pawn the env controls is its controller's, as the
  // player's pawns are (ThinkTrees::externally_driven). The launcher
  // mercenary's aim mode as its one loaded round leaves the magazine:
  const auto mode_at_first_shot = [](Env& env) {
    SlotBuffers buffers(env);
    const StepResult* result = &env.reset(4, buffers.view());
    Pawn& raider = launcher_mercenary(env);
    Thing& launcher = *primary(raider);
    REQUIRE(combat::ce::cur_mag_count(launcher) == 1);
    for (int tick = 0; tick < 1500 && result->outcome.state == EpisodeState::Running; ++tick) {
      if (combat::ce::cur_mag_count(launcher) == 0) return std::optional<AimMode>(launcher.fire_modes->current_aim_mode);
      std::vector<Action> actions;
      for (const DecisionRequest& d : result->decisions) {
        // The controller orders aimed shots at the first colonist it may.
        Action action{ActionKind::Continue, -1};
        const std::span<const std::uint8_t> mask = buffers.mask(env, d.slot);
        for (int target = 0; d.pawn == raider.id && target < kMaxEnemies; ++target) {
          const int option = attack_option(target, kCeVerbSlotAimedShot, kCeVerbSlots);
          if (mask[static_cast<std::size_t>(env.schema().attack_mask_offset + option)] != 0) {
            action = {ActionKind::Attack, option};
            break;
          }
        }
        actions.push_back(action);
      }
      result = &env.step(actions, buffers.view(), 1);
    }
    return std::optional<AimMode>();
  };
  Env controlled(ce_pack(), ce_config_for(ce_launcher_raid(), {"vanilla", "policy"}));
  const std::optional<AimMode> chosen = mode_at_first_shot(controlled);
  REQUIRE(chosen.has_value());
  CHECK(*chosen == AimMode::AimedShot);
  // The game's AI raids (the colonists under a policy that only continues).
  Env game_ai(ce_pack(), ce_config_for(ce_launcher_raid(), {"policy", "vanilla"}));
  const std::optional<AimMode> optimized = mode_at_first_shot(game_ai);
  REQUIRE(optimized.has_value());
  CHECK(*optimized == AimMode::Snapshot);
}

TEST_CASE("env ce: each ranged verb row shows its own aim mode's warmup, sustained damage and accuracy") {
  // The colonist's rifle in each way: a new attack's warmup (the aimed shot's
  // aim at half the effective range added), the damage per second of
  // sustained fire (each repeated cast keeping RecalculateWarmupTicks' share
  // of its warmup and aim) and the accuracy at 3, 12, 25 and 40 cells, as
  // combat's CE expectations give them.
  Env env(ce_pack(), ce_config_for(ce_rifles(), {"policy", "vanilla"}));
  SlotBuffers buffers(env);
  const StepResult& result = env.reset(5, buffers.view());
  REQUIRE(!result.decisions.empty());
  const DecisionRequest& d = result.decisions.front();
  Pawn& pawn = pawn_of(env, d.pawn);
  World& world = env.simulation().world();
  const VerbRef ref = *primary_weapon_verb(world, pawn);
  const combat::VerbInfo info = *combat::verb_info(world, pawn, ref, LocalTarget::invalid());
  const int shots = combat::ce::shots_per_burst(world, pawn, ref);
  const int aim = combat::ce::aim_ticks(info.effective_range / 2.0f);
  const auto ticks = [](int t) { return static_cast<float>(std::log1p(static_cast<double>(t) / 60.0)); };
  std::array<float, kCeVerbSlotMelee> dps{};
  std::array<float, kCeVerbSlotMelee> long_range{};
  for (int slot = 0; slot < kCeVerbSlotMelee; ++slot) {
    const AimMode mode = slot == kCeVerbSlotAimedShot ? AimMode::AimedShot
                         : slot == kCeVerbSlotSnapshot ? AimMode::Snapshot
                                                       : AimMode::SuppressFire;
    const bool aims = combat::ce::should_aim_for(world, pawn, ref, mode);
    CHECK_EQ(aims, mode == AimMode::AimedShot);
    const int warmup = info.warmup_ticks + (aims ? aim : 0);
    CHECK_NEAR(feature(env, buffers, d.slot, "verb", slot, "warmup"), ticks(warmup), 1e-6f);
    const float share = combat::ce::repeat_warmup_share(world, pawn, ref, mode);
    const int cycle = static_cast<int>(static_cast<float>(info.warmup_ticks) * share) +
                      (aims ? static_cast<int>(static_cast<float>(aim) * share) : 0) + info.cooldown_ticks +
                      (shots - 1) * info.ticks_between_burst_shots;
    const float expected_dps = info.damage_amount * static_cast<float>(shots) * 60.0f / static_cast<float>(cycle);
    CHECK_NEAR(feature(env, buffers, d.slot, "verb", slot, "dps"), std::log1p(expected_dps * 0.1f), 1e-5f);
    dps[static_cast<std::size_t>(slot)] = expected_dps;
    const std::array<std::pair<std::string_view, float>, 4> bands{
        {{"accuracy_touch", 3.0f}, {"accuracy_short", 12.0f}, {"accuracy_medium", 25.0f}, {"accuracy_long", 40.0f}}};
    for (const auto& [field, distance] : bands) {
      CHECK_EQ(feature(env, buffers, d.slot, "verb", slot, field),
               combat::ce::mechanical_hit_chance(world, pawn, ref, mode, distance));
    }
    long_range[static_cast<std::size_t>(slot)] = feature(env, buffers, d.slot, "verb", slot, "accuracy_medium");
  }
  // Suppressive fire keeps the least of a repeated warmup, the aimed shot
  // spends its aim; aiming steadies the sway.
  CHECK(dps[kCeVerbSlotSuppressFire] > dps[kCeVerbSlotSnapshot]);
  CHECK(dps[kCeVerbSlotSnapshot] > dps[kCeVerbSlotAimedShot]);
  CHECK(long_range[kCeVerbSlotAimedShot] > long_range[kCeVerbSlotSnapshot]);
  CHECK_EQ(long_range[kCeVerbSlotSnapshot], long_range[kCeVerbSlotSuppressFire]);
}

TEST_CASE("env ce: an enemy row's hit chances are CE's estimates in each gun's aim mode") {
  Env env(ce_pack(), ce_config_for(ce_rifles(), {"policy", "vanilla"}));
  SlotBuffers buffers(env);
  const StepResult& result = env.reset(5, buffers.view());
  REQUIRE(!result.decisions.empty());
  const DecisionRequest& d = result.decisions.front();
  Pawn& pawn = pawn_of(env, d.pawn);
  World& world = env.simulation().world();
  const VerbRef mine = *primary_weapon_verb(world, pawn);
  int checked = 0;
  for (int row = 0; row < kMaxEnemies; ++row) {
    if (!row_present(env, buffers, d.slot, "enemy", row)) continue;
    // The rows are the hostile pawns nearest first; find this row's by its
    // offset.
    const float dx = feature(env, buffers, d.slot, "enemy", row, "pos", 0) * 40.0f;
    const float dz = feature(env, buffers, d.slot, "enemy", row, "pos", 1) * 40.0f;
    Pawn* enemy = nullptr;
    for (const ThingId id : team_pawns(env, 1)) {
      Pawn& p = pawn_of(env, id);
      if (std::lround(dx) == p.position.x - pawn.position.x && std::lround(dz) == p.position.z - pawn.position.z) {
        enemy = &p;
      }
    }
    REQUIRE(enemy != nullptr);
    const auto expected = [&](Pawn& shooter, VerbRef verb, Pawn& target) {
      if (!combat::can_hit_target_from(world, shooter, verb, shooter.position, LocalTarget(&target))) return 0.0f;
      const AimMode mode = world.find(verb.owner)->fire_modes->current_aim_mode;
      return combat::ce::burst_hit_chance(world, shooter, verb, mode, shooter.position, target, target.position,
                                          combat::ce::bounds_for(world, &target),
                                          combat::ce::collision_vertical(world, &target));
    };
    CHECK_EQ(feature(env, buffers, d.slot, "enemy", row, "my_hit_chance"), expected(pawn, mine, *enemy));
    CHECK_EQ(feature(env, buffers, d.slot, "enemy", row, "their_hit_chance"),
             expected(*enemy, *primary_weapon_verb(world, *enemy), pawn));
    ++checked;
  }
  CHECK(checked == 2);
}

TEST_CASE("env ce: a candidate's hit chances are CE's estimates from and at the cell, the pawn crouched there") {
  // From the cell, the deciding pawn's burst at each threat where it stands;
  // at the cell, each threat's burst at the pawn crouched there, as it holds
  // or shoots (Wait_Combat and AttackStatic are CE's crouch jobs); each on
  // the game's shot line, the best over the threats.
  Env env(ce_pack(), ce_config_for(ce_rifles(), {"policy", "vanilla"}));
  SlotBuffers buffers(env);
  const StepResult& result = env.reset(5, buffers.view());
  REQUIRE(!result.decisions.empty());
  const DecisionRequest& d = result.decisions.front();
  Pawn& pawn = pawn_of(env, d.pawn);
  World& world = env.simulation().world();
  const VerbRef mine = *primary_weapon_verb(world, pawn);
  const auto aim_mode = [&](VerbRef verb) { return world.find(verb.owner)->fire_modes->current_aim_mode; };
  int checked = 0;
  float best_theirs = 0.0f;
  for (int row = 0; row < kMaxCandidates; ++row) {
    if (!row_present(env, buffers, d.slot, "candidate", row)) continue;
    const auto offset = [&](int column) {
      return static_cast<int>(std::lround(feature(env, buffers, d.slot, "candidate", row, "pos", column) * 40.0f));
    };
    const Cell c(pawn.position.x + offset(0), pawn.position.z + offset(1));
    float my = 0.0f;
    float theirs = 0.0f;
    for (const ThingId id : team_pawns(env, 1)) {
      Pawn& enemy = pawn_of(env, id);
      const combat::VerbInfo my_verb = *combat::verb_info(world, pawn, mine, LocalTarget(&enemy));
      if (find_shoot_line_from_to(world, pawn, c, LocalTarget(&enemy), *my_verb.properties, my_verb.effective_range,
                                  my_verb.effective_min_range)) {
        my = std::max(my, combat::ce::burst_hit_chance(world, pawn, mine, aim_mode(mine), c, enemy, enemy.position,
                                                       combat::ce::bounds_for(world, &enemy),
                                                       combat::ce::collision_vertical(world, &enemy)));
      }
      const VerbRef their_ref = *primary_weapon_verb(world, enemy);
      const combat::VerbInfo their_verb = *combat::verb_info(world, enemy, their_ref, LocalTarget(&pawn));
      const LocalTarget placed = c == pawn.position ? LocalTarget(&pawn) : LocalTarget(c);
      if (find_shoot_line_from_to(world, enemy, enemy.position, placed, *their_verb.properties,
                                  their_verb.effective_range, their_verb.effective_min_range)) {
        const combat::ce::CollisionVertical body =
            combat::ce::pawn_collision_vertical(world, pawn, &world.map(), c, true);
        const float width = combat::ce::collision_width(world, pawn);
        const Bounds box(c.to_vector3_shifted(), Vector3(width, body.height_range.max - body.height_range.min, width));
        theirs = std::max(theirs, combat::ce::burst_hit_chance(world, enemy, their_ref, aim_mode(their_ref),
                                                               enemy.position, pawn, c, box, body));
      }
    }
    CHECK_EQ(feature(env, buffers, d.slot, "candidate", row, "my_hit_chance"), my);
    CHECK_EQ(feature(env, buffers, d.slot, "candidate", row, "their_hit_chance"), theirs);
    best_theirs = std::max(best_theirs, theirs);
    ++checked;
  }
  CHECK(checked > 0);
  CHECK(best_theirs > 0.0f);
}
