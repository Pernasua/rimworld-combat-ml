"""The two fight runners must run every named scenario or reject the request."""

import os
from pathlib import Path
import subprocess
import unittest

from rwsim.env import REPO


BUILD = Path(os.environ.get("RWSIM_BUILD_DIR", REPO / "build"))


def run_scenarios(tool, names, *args):
    return subprocess.run([BUILD / tool, "--seeds", "1", "--only", names, *args],
                          cwd=REPO, text=True, capture_output=True)


class ScenarioSelectionTest(unittest.TestCase):
    def test_explicit_selection_includes_scenarios_outside_the_default_suite(self):
        for tool in ("rwsim_soak", "rwsim_balance"):
            with self.subTest(tool=tool):
                result = run_scenarios(tool, "duel_cover,raid_armory_suitup,ce_raid_armory_suitup")
                self.assertEqual(result.returncode, 0, result.stderr)
                for name in ("duel_cover", "raid_armory_suitup", "ce_raid_armory_suitup"):
                    self.assertRegex(result.stdout, rf"(?m)^{name}[: ]")

    def test_soak_accepts_a_fixture_alongside_a_scenario(self):
        result = run_scenarios("rwsim_soak", "duel_cover,sample_base", "--transforms", "0")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("sample_base/t0", result.stdout)
        self.assertIn("duel_cover", result.stdout)

    def test_unknown_name_prevents_a_partial_run(self):
        for tool in ("rwsim_soak", "rwsim_balance"):
            with self.subTest(tool=tool):
                result = run_scenarios(tool, "duel_cover,unknown_raid")
                self.assertEqual(result.returncode, 2)
                self.assertIn("unknown_raid", result.stderr)
                self.assertNotIn("duel_cover", result.stdout)
