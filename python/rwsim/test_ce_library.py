"""The Combat Extended library through the package: each library scenario
(ce_duel_cover, ce_squad_4v4_fireteam, ce_raid_embrasure_bunker,
ce_raid_full_suite; scenario_spec.hpp kCeLibraryScenarios) gives an env config
on the Combat Extended pack set, its env observes schema v3_ce, and a fight
plays to its end under the vanilla AI, and for the duel, the fireteam and the
bunker's colonists with random legal actions (Use ability's Reload and
SwitchAmmo among them), twice alike with finite values; a reload that
raises the game's NullReferenceException is logged in the replay and the
fight goes on; the replay viewer draws a fight of each.
"""

import json
import sys
import tempfile
import unittest
from pathlib import Path

import numpy as np

import rwsim
from rwsim.env import REPO
from rwsim.handoff import CE_HANDOFF_SCENARIOS, play, same

if str(REPO) not in sys.path:
    sys.path.insert(0, str(REPO))

from tools.replay.viewer import write_viewer  # noqa: E402

CE_LIBRARY = ("ce_duel_cover", "ce_squad_4v4_fireteam", "ce_raid_embrasure_bunker", "ce_raid_full_suite")

class CombatExtendedLibraryTest(unittest.TestCase):
    def test_each_scenario_names_the_combat_extended_pack_set_and_plays_to_its_end(self):
        for name in CE_LIBRARY:
            with self.subTest(name=name):
                config = rwsim.env_config(name, control=["vanilla", "vanilla"])
                self.assertEqual(config["ruleset"], "combat_extended")
                self.assertEqual(config["mod_packs"], ["mods/combat_extended.json"])
                env = rwsim.Env(config)
                self.assertEqual(env.schema.version, 3)
                first = play(env, 4, rng_seed=4)
                second = play(rwsim.Env(config), 4, rng_seed=4)
                self.assertNotEqual(first.state, rwsim.RUNNING)
                self.assertTrue(first.finite)
                self.assertTrue(same(first, second))

    def test_random_legal_play_for_one_team_repeats_and_uses_abilities(self):
        for name, control in (("ce_duel_cover", ["policy", "vanilla"]), ("ce_squad_4v4_fireteam", ["policy", "vanilla"]),
                              ("ce_raid_embrasure_bunker", ["policy", "vanilla"])):
            with self.subTest(name=name):
                config = rwsim.env_config(name, control=control)
                first = play(rwsim.Env(config), 1, rng_seed=1)
                second = play(rwsim.Env(config), 1, rng_seed=1)
                self.assertNotEqual(first.state, rwsim.RUNNING)
                self.assertTrue(first.finite)
                self.assertTrue(same(first, second))
                self.assertGreater(first.decisions, 0)
                self.assertGreater(first.ability_uses, 0)

    def test_the_handoff_check_plays_the_combat_extended_library(self):
        # The duel and the fireteam of the handoff's Combat Extended cases
        # (the raids are the full check's): each ends alike twice in schema
        # v3_ce, and between them the policy took aimed shots, snapshots,
        # suppressive fire, reloads, ammo switches and Use abilities.
        cases = {name: CE_HANDOFF_SCENARIOS[name] for name in ("ce_duel_cover", "ce_squad_4v4_fireteam")}
        seed = 2
        summary = rwsim.handoff_check(seeds=(seed,), scenarios=cases)
        self.assertEqual(summary["schema"]["version"], 2)
        self.assertEqual(summary["schema_v3_ce"], {"version": 3, "feature_size": 6858, "token_mask_size": 141,
                                                    "action_mask_size": 973})
        for name in cases:
            entry = summary[f"{name}/{seed}"]
            self.assertEqual(entry["schema_version"], 3)
            self.assertEqual(entry["state"], rwsim.TERMINATED)
            self.assertGreater(entry["reloads"], 0)
        total = summary["combat_extended"]
        for key in ("aimed_shot", "snapshot", "suppress_fire", "melee", "reloads", "ammo_switches", "ability_uses"):
            self.assertGreater(total[key], 0, key)
        self.assertGreater(summary[f"ce_squad_4v4_fireteam/{seed}"]["ammo_switches"], 0)

    def test_a_command_that_raises_the_games_exception_is_logged_and_the_fight_goes_on(self):
        # The drafted rifleman auto-melees the charging slasher. A reload
        # at tick 232 cancels melee cooldown, and CE's riposte kills it.
        case = REPO / "sim/env/tests/data/ce_reload_exception.json"
        env = rwsim.Env(rwsim.env_config(json.loads(case.read_text()), control=["policy", "policy"]))
        env.set_recording(True, False)
        result = env.reset(4)
        melee = env.schema.attack_option(0, "melee")
        reload_row = 2
        while result.state == rwsim.RUNNING:
            actions = []
            for decision in result.decisions:
                team = int(decision["team"])
                mask = result.action_mask[int(decision["slot"])]
                if team == 0 and result.tick == 232:
                    rows, targets, _ = env.schema.ability_parts(mask)
                    self.assertTrue(rows[reload_row] and targets[reload_row, 0])
                    actions.append((rwsim.USE_ABILITY, reload_row, 0, -1))
                elif team == 1 and env.schema.action_parts(mask)[2][melee]:
                    actions.append((rwsim.ATTACK, melee, -1, -1))
                else:
                    actions.append((rwsim.CONTINUE, -1, -1, -1))
            result = env.step(actions)
        self.assertGreater(result.end_tick, 232)
        errors = [(frame["tick"], event) for frame in json.loads(env.replay_json())["frames"]
                  for event in frame["events"] if event["type"] == "command_error"]
        self.assertEqual([(tick, e["pawn"], e["command"]) for tick, e in errors], [(232, 102, "reload")])
        self.assertIn("killed as its busy stance was cancelled", errors[0][1]["exception"])

    def test_the_viewer_draws_a_fight_of_each(self):
        with tempfile.TemporaryDirectory(prefix="rwsim_ce_library_") as directory:
            for name in CE_LIBRARY:
                with self.subTest(name=name):
                    env = rwsim.Env(rwsim.env_config(name, control=["vanilla", "vanilla"]))
                    env.set_recording(True, False)
                    env.reset(2)
                    self.assertNotEqual(env.step().state, rwsim.RUNNING)
                    replay = Path(directory) / f"{name}.replay.json"
                    replay.write_text(env.replay_json(), encoding="utf-8")
                    self.assertEqual(json.loads(replay.read_text(encoding="utf-8"))["scenario"]["name"], name)
                    page = Path(directory) / f"{name}.html"
                    timeline, scene, size = write_viewer(replay, page)
                    self.assertEqual(scene.notes, [])
                    self.assertGreater(page.stat().st_size, 0)


if __name__ == "__main__":
    unittest.main()
