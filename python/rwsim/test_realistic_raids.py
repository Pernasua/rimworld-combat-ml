"""The library's realistic raids through the package: raid_walls_outlanders,
raid_killbox_tribals and raid_bunker_imperials (an outlander, a tribal and a
hostile Empire raid against five colonists with mid-game gear and medicine)
give env configs on the vanilla pack set whose envs observe schema v2; each
fight plays to its end under the vanilla AI and with random legal actions for
the colonists, twice alike with finite values; the replay viewer draws a
fight of each with every thing it holds, the tribal and imperial gear
included.
"""

import json
import sys
import tempfile
import unittest
from pathlib import Path

import rwsim
from rwsim.env import REPO
from rwsim.handoff import play, same

if str(REPO) not in sys.path:
    sys.path.insert(0, str(REPO))

from tools.replay.viewer import write_viewer  # noqa: E402

RAIDS = ("raid_walls_outlanders", "raid_killbox_tribals", "raid_bunker_imperials")


class RealisticRaidsTest(unittest.TestCase):
    def test_each_raid_plays_to_its_end_under_the_vanilla_ai(self):
        for name in RAIDS:
            with self.subTest(name=name):
                config = rwsim.env_config(name, control=["vanilla", "vanilla"])
                self.assertNotIn("mod_packs", config)
                env = rwsim.Env(config)
                self.assertEqual(env.schema.version, 2)
                first = play(env, 2, rng_seed=2)
                second = play(rwsim.Env(config), 2, rng_seed=2)
                self.assertNotEqual(first.state, rwsim.RUNNING)
                self.assertTrue(first.finite)
                self.assertTrue(same(first, second))

    def test_random_legal_play_for_the_colonists_repeats(self):
        for name in RAIDS:
            with self.subTest(name=name):
                config = rwsim.env_config(name, control=["policy", "vanilla"])
                first = play(rwsim.Env(config), 1, rng_seed=1)
                second = play(rwsim.Env(config), 1, rng_seed=1)
                self.assertNotEqual(first.state, rwsim.RUNNING)
                self.assertTrue(first.finite)
                self.assertTrue(same(first, second))
                self.assertGreater(first.decisions, 0)

    def test_the_viewer_draws_a_fight_of_each(self):
        with tempfile.TemporaryDirectory(prefix="rwsim_realistic_raids_") as directory:
            for name in RAIDS:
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
