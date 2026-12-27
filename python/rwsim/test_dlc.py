"""The DLC layouts extend gear observations without changing the actions."""

import unittest

import numpy as np

import rwsim


class DlcSchemaTests(unittest.TestCase):
    def test_dlc_encounters_report_live_enemy_attacks(self):
        examples = {
            "dlc_entity_assault": ("consume_range", "shambler", "innate_shot"),
            "dlc_mech_support": ("carrier_reserve", "resurrect_charges", "mounted_gun"),
        }
        for prefix, schema in (("", "v4_dlc"), ("ce_", "v4_ce_dlc")):
            for encounter, expected in examples.items():
                name = prefix + encounter
                config = rwsim.env_config(name, control=["policy", "vanilla"], observation_schema=schema)
                with self.subTest(scenario=name), rwsim.Env(config) as env:
                    state = env.reset(seed=1)
                    fields = env.schema.families["enemy"].fields
                    self.assertTrue(len(state.decisions))
                    slot = state.decisions[0]["slot"]
                    enemies = env.schema.rows(state.features[slot])["enemy"]
                    for field in expected:
                        self.assertTrue(np.any(enemies[:, fields[field].offset] > 0), field)
                    self.assertTrue(np.isfinite(state.features).all())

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
