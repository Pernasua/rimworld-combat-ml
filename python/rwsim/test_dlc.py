"""The DLC layouts extend gear observations without changing the actions."""

import unittest

import numpy as np

import rwsim


def active_rows(env, state, family, team=0):
    decision = next(d for d in state.decisions if d["team"] == team)
    slot = decision["slot"]
    spec = env.schema.families[family]
    mask = state.token_mask[slot, spec.mask_offset:spec.mask_offset + spec.max_rows]
    rows = env.schema.rows(state.features[slot])[family][mask.astype(bool)]
    return {name: rows[:, field.offset:field.offset + field.width] for name, field in spec.fields.items()}


class DlcSchemaTests(unittest.TestCase):
    def test_empty_turrets_keep_their_arc_but_are_not_active(self):
        for name, schema in (("dlc_raid_battery", "v4_dlc"), ("ce_dlc_raid_battery", "v4_ce_dlc")):
            config = rwsim.env_config(name, control=["policy", "policy"], observation_schema=schema)
            with self.subTest(scenario=name), rwsim.Env(config) as env:
                state = env.reset(seed=1)
                structures = active_rows(env, state, "structure", team=1)
                guns = structures["turret"][:, 0] > 0
                self.assertEqual(guns.sum(), 3)
                self.assertEqual(structures["turret_can_hit_me"][guns].sum(), 3)
                # Two nearby turrets are empty. Only the distant turret has ammunition.
                dx = structures["pos"][guns, 0]
                ready = structures["turret_active"][guns, 0]
                np.testing.assert_array_equal(ready[np.argsort(abs(dx))], [0, 0, 1])
                if name.startswith("ce_"):
                    owner = active_rows(env, state, "self", team=1)
                    self.assertAlmostEqual(float(owner["mag_frac"][0, 0]), 1 / 10)
                    self.assertEqual(owner["reserve_ammo_frac"][0, 0], 0)

    def test_dlc_encounters_report_live_enemy_attacks(self):
        examples = {
            "dlc_entity_assault": ("consume_range", "shambler", "innate_shot"),
            "dlc_mech_support": ("carrier_reserve", "resurrect_charges", "mounted_gun"),
            "dlc_raid_orbital_wasps": ("airborne",),
            "dlc_hive_queen": ("spray_range",),
            "dlc_manhunter_thrumbo": ("roar_range",),
            "dlc_nociosphere": ("entity_skip_range", "pulse_range"),
            "dlc_cult": ("ghoul", "death_refusal_uses"),
        }
        for prefix, schema in (("", "v4_dlc"), ("ce_", "v4_ce_dlc")):
            for encounter, expected in examples.items():
                name = prefix + encounter
                config = rwsim.env_config(name, control=["policy", "vanilla"], observation_schema=schema)
                with self.subTest(scenario=name), rwsim.Env(config) as env:
                    state = env.reset(seed=1)
                    enemies = active_rows(env, state, "enemy")
                    for field in expected:
                        self.assertTrue(np.any(enemies[field] > 0), field)
                    self.assertTrue(np.isfinite(state.features).all())

    def test_distant_shambler_stays_in_the_encounter(self):
        for prefix, schema in (("", "v4_dlc"), ("ce_", "v4_ce_dlc")):
            config = rwsim.env_config(prefix + "dlc_shambler_watch", control=["policy", "vanilla"],
                                      observation_schema=schema)
            with self.subTest(schema=schema), rwsim.Env(config) as env:
                state = env.reset(seed=1)
                enemy = active_rows(env, state, "enemy")
                self.assertEqual(enemy["shambler"][0, 0], 1)
                self.assertAlmostEqual(enemy["pos"][0, 0], 235 / 40)
                # A lordless non-player pawn would count as leaving on the first tick.
                while not state.done and state.tick < 200:
                    state = env.step([(rwsim.CONTINUE, -1, -1, -1)] * len(state.decisions))
                self.assertFalse(state.done)

    def test_quarry_survivor_keeps_fighting_when_the_other_raider_is_downed(self):
        for prefix, schema in (("", "v4_dlc"), ("ce_", "v4_ce_dlc")):
            config = rwsim.env_config(prefix + "dlc_raid_quarry", control=["policy", "policy"],
                                      observation_schema=schema)
            with self.subTest(schema=schema), rwsim.Env(config) as env:
                # In a shared squad the starting casualty triggers panic on this seed.
                state = env.reset(seed=102)
                self.assertEqual(active_rows(env, state, "enemy")["downed"].sum(), 1)
                while not state.done and state.tick < 120:
                    state = env.step([(rwsim.CONTINUE, -1, -1, -1)] * len(state.decisions))
                self.assertFalse(state.done)

    def test_close_firing_lane_uses_the_rulesets_friendly_fire_distance(self):
        for prefix, schema, warning in (("", "v4_dlc", 0), ("ce_", "v4_ce_dlc", 1)):
            config = rwsim.env_config(prefix + "dlc_manhunter_close", control=["policy", "vanilla"],
                                      observation_schema=schema)
            with self.subTest(schema=schema), rwsim.Env(config) as env:
                state = env.reset(seed=1)
                enemy = active_rows(env, state, "enemy")
                self.assertEqual(enemy["ally_in_line_of_fire"][0, 0], warning)

    def test_hunter_drone_arms_in_melee_range(self):
        for prefix, schema in (("", "v4_dlc"), ("ce_", "v4_ce_dlc")):
            config = rwsim.env_config(prefix + "dlc_hunter_fuse", control=["policy", "vanilla"],
                                      observation_schema=schema)
            with self.subTest(schema=schema), rwsim.Env(config) as env:
                state = env.reset(seed=1)
                while not state.done and state.tick < 120:
                    hazard = active_rows(env, state, "hazard")
                    if np.any(hazard["blast_radius"] > 0):
                        self.assertAlmostEqual(hazard["blast_radius"][0, 0], 2.9 / 10)
                        self.assertGreater(hazard["ticks_to_blast"][0, 0], 0)
                        break
                    state = env.step([(rwsim.CONTINUE, -1, -1, -1)] * len(state.decisions))
                else:
                    self.fail("no decision with an armed drone")

    def test_decisions_and_gear_features_survive_the_extension(self):
        for scenario, prefix in (("raid_armory_suitup", "v4"), ("ce_raid_armory_suitup", "v4_ce")):
            def config(suffix):
                return rwsim.env_config(scenario, control=["policy", "vanilla"],
                                        observation_schema=f"{prefix}_{suffix}")

            with self.subTest(scenario=scenario), rwsim.Env(config("gear")) as base, rwsim.Env(config("dlc")) as dlc:
                self.assertEqual(dlc.schema.name, f"{prefix}_dlc")
                enemy = dlc.schema.families["enemy"]
                self.assertIn("consume_body_eligible", enemy.fields)
                self.assertIn("mounted_hit_chance", enemy.fields)
                self.assertIn("can_attack_crawling", enemy.fields)
                self.assertGreater(enemy.width, base.schema.families["enemy"].width)
                original, extended = base.reset(1), dlc.reset(1)
                self.assertTrue(len(original.decisions))
                for _ in range(6):
                    self.assertEqual(original.tick, extended.tick)
                    np.testing.assert_array_equal(original.decisions, extended.decisions)
                    np.testing.assert_array_equal(original.token_mask, extended.token_mask)
                    np.testing.assert_array_equal(original.action_mask, extended.action_mask)
                    for decision in extended.decisions:
                        slot = int(decision["slot"])
                        old = base.schema.rows(original.features[slot])
                        new = dlc.schema.rows(extended.features[slot])
                        for name, rows in old.items():
                            np.testing.assert_array_equal(rows, new[name][:, :rows.shape[1]], err_msg=name)
                        self.assertTrue(np.isfinite(extended.features[slot]).all())
                    orders = [(rwsim.CONTINUE, -1, -1, -1)] * len(original.decisions)
                    original, extended = base.step(orders), dlc.step(orders)


if __name__ == "__main__":
    unittest.main()
