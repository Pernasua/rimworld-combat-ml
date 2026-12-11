"""The C ABI exports the pinned layouts and the Python package can use them."""

import json
from pathlib import Path
import unittest

import rwsim


class MountSchemaTests(unittest.TestCase):
    def test_mount_schema_bytes_and_initial_mount_mask(self):
        fixtures = Path(__file__).resolve().parents[2] / "sim" / "env" / "tests" / "data"
        for scenario, name in (("raid_firebase_mortars", "v4_mount"), ("ce_raid_manned_battery", "v4_ce_mount")):
            with self.subTest(schema=name), rwsim.Env(rwsim.env_config(
                    scenario, control=["policy", "vanilla"], observation_schema=name)) as env:
                schema = env.schema
                self.assertEqual(schema.name, name)
                expected = json.loads((fixtures / f"schema_{name}.json").read_text())
                self.assertEqual(schema.json, expected)
                self.assertEqual(schema.action_mask_size, expected["actions"]["ability_target2_offset"] + 8 * 32)
                result = env.reset(1)
                seen = False
                for _ in range(32):
                    for decision in result.decisions:
                        slot = int(decision["slot"])
                        ability = schema.rows(result.features[slot])["ability"]
                        field = schema.families["ability"].fields["is_man_turret"]
                        seen |= any(action[0] == rwsim.USE_ABILITY and ability[action[1], field.offset] == 1.0
                                    for action in rwsim.legal_actions(result.action_mask[slot], schema))
                    if seen:
                        break
                    result = env.step([(rwsim.CONTINUE, -1, -1, -1)] * len(result.decisions))
                self.assertTrue(seen)
