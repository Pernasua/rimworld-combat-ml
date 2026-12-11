"""The gear layouts over the C ABI: their exported bytes, and wear and swap orders in the armory raids."""

import json
from pathlib import Path
import unittest

import rwsim


class GearSchemaTests(unittest.TestCase):
    def test_gear_schema_bytes_and_the_armory_orders(self):
        fixtures = Path(__file__).resolve().parents[2] / "sim" / "env" / "tests" / "data"
        for scenario, name in (("raid_armory_suitup", "v4_gear"), ("ce_raid_armory_suitup", "v4_ce_gear")):
            with self.subTest(schema=name), rwsim.Env(rwsim.env_config(
                    scenario, control=["policy", "vanilla"], observation_schema=name)) as env:
                schema = env.schema
                self.assertEqual(schema.name, name)
                expected = json.loads((fixtures / f"schema_{name}.json").read_text())
                self.assertEqual(schema.json, expected)
                mount = {"v4_gear": (7014, 893), "v4_ce_gear": (7616, 973)}[name]
                self.assertEqual(schema.action_mask_size, mount[1])
                self.assertGreater(schema.feature_size, mount[0])
                ability = schema.families["ability"]
                cells = schema.families["ability_cell"]
                result = env.reset(1)
                seen = set()
                for _ in range(64):
                    for decision in result.decisions:
                        slot = int(decision["slot"])
                        rows = schema.rows(result.features[slot])
                        for action in rwsim.legal_actions(result.action_mask[slot], schema):
                            if action[0] != rwsim.USE_ABILITY:
                                continue
                            for flag in ("is_wear_apparel", "is_use_outfit_stand"):
                                if rows["ability"][action[1], ability.fields[flag].offset] == 1.0:
                                    seen.add(flag)
                                    # The order's target is a gear cell.
                                    self.assertTrue((rows["ability_cell"][:, cells.fields["generator_gear"].offset]
                                                     == 1.0).any())
                    if len(seen) == 2:
                        break
                    result = env.step([(rwsim.CONTINUE, -1, -1, -1)] * len(result.decisions))
                self.assertEqual(seen, {"is_wear_apparel", "is_use_outfit_stand"})


if __name__ == "__main__":
    unittest.main()
