"""Pack sets through the package: an Env config with mod_packs runs on that
pack set (the vanilla pack with the overlay packs, rwsim_pack_load_with_mods),
env_config names the pack set its scenario names, a config or scenario naming
another pack set than the env's is refused with the library's message, and an
env's schema (rwsim_env_schema_json) is the package's v2 schema, the overlay
fixture being of the vanilla ruleset.

The packs are a temporary data directory: packs/vanilla.json links to the
repository's generated pack and packs/mods/overlay_fixture.json is the
committed fixture (sim/data/tests/data/overlay_fixture.json) made against it.
"""

import json
import shutil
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

FIXTURE = "mods/overlay_fixture.json"


def fixture_duel():
    """The library pistol duel on the fixture's pack set, the west pawn with the fixture's carbine."""
    duel = json.loads((REPO / "data" / "scenarios" / "duel_pistols.json").read_text(encoding="utf-8"))
    scenario = {}
    for key, value in duel.items():
        scenario[key] = value
        if key == "name":
            scenario["mod_packs"] = [FIXTURE]
    scenario["name"] = "fixture_duel"
    scenario["teams"][0]["squads"][0]["pawns"][0]["weapon"] = "Gun_FixtureCarbine"
    return scenario


class PackSetTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.data = Path(tempfile.mkdtemp(prefix="rwsim_python_packs_"))
        (cls.data / "packs" / "mods").mkdir(parents=True)
        (cls.data / "packs" / "vanilla.json").symlink_to(REPO / "data" / "packs" / "vanilla.json")
        manifest = json.loads((REPO / "data" / "manifest.json").read_text(encoding="utf-8"))
        overlay = json.loads((REPO / "sim" / "data" / "tests" / "data" / "overlay_fixture.json").read_text(
            encoding="utf-8"))
        overlay["base_source_hash"] = manifest["source_hash"]
        (cls.data / "packs" / FIXTURE).write_text(json.dumps(overlay), encoding="utf-8")
        (cls.data / "scenarios").mkdir()
        (cls.data / "scenarios" / "fixture_duel.json").write_text(json.dumps(fixture_duel()), encoding="utf-8")

    @classmethod
    def tearDownClass(cls):
        shutil.rmtree(cls.data)

    def config(self, control=("policy", "bot:rush"), **options):
        return rwsim.env_config("fixture_duel", control=list(control), data_dir=str(self.data), **options)

    def test_a_config_naming_mod_packs_runs_on_that_pack_set(self):
        config = self.config()
        # env_config names the pack set the scenario file names.
        self.assertEqual(config["mod_packs"], [FIXTURE])
        self.assertNotIn("ruleset", config)
        first = play(rwsim.Env(config, data=self.data), 2, rng_seed=2)
        second = play(rwsim.Env(config, data=self.data), 2, rng_seed=2)
        self.assertNotEqual(first.state, rwsim.RUNNING)
        self.assertTrue(first.finite)
        self.assertTrue(same(first, second))
        env = rwsim.Env(config, data=self.data)
        self.assertEqual(env.config()["mod_packs"], [FIXTURE])
        # One pack set per data directory and overlay list, and the v2 schema of
        # every env of the vanilla ruleset.
        self.assertIs(env._pack, rwsim.Env(config, data=self.data)._pack)
        vanilla = rwsim.env_config("duel_pistols", control=["policy", "bot:rush"], data_dir=str(REPO / "data"))
        self.assertIsNot(env._pack, rwsim.Env(vanilla, data=self.data)._pack)
        self.assertIs(env.schema, rwsim.schema())
        # The west pawn holds the carbine only the overlay defines.
        env.set_recording(True, False)
        env.reset(2)
        west = [p["pawn"] for p in env.participants() if p["team"] == 0]
        weapons = {thing["id"]: thing["weapon"] for thing in json.loads(env.replay_json())["things"]}
        self.assertEqual([weapons[pawn] for pawn in west], ["Gun_FixtureCarbine"])
        # An inline scenario names its pack set the same way.
        inline = rwsim.env_config(fixture_duel(), control=["bot:rush", "bot:hold"])
        self.assertEqual(inline["mod_packs"], [FIXTURE])
        end = rwsim.Env(inline, data=self.data)
        end.reset(1)
        self.assertNotEqual(end.step().state, rwsim.RUNNING)

    def test_the_viewer_draws_a_fight_with_the_pack_set_its_scenario_names(self):
        env = rwsim.Env(self.config(control=("bot:rush", "bot:hold")), data=self.data)
        env.set_recording(True, False)
        env.reset(5)
        self.assertNotEqual(env.step().state, rwsim.RUNNING)
        replay_path = self.data / "fixture_duel.replay.json"
        replay_path.write_text(env.replay_json(), encoding="utf-8")
        timeline, scene, size = write_viewer(replay_path, self.data / "fixture_duel.html",
                                             pack=self.data / "packs" / "vanilla.json")
        # The carbine's label is the overlay's, and the vanilla pack is the one the fight recorded.
        self.assertEqual(scene.weapon_labels, {"Gun_Revolver": "revolver", "Gun_FixtureCarbine": "fixture carbine"})
        self.assertEqual(scene.notes, [])
        self.assertIn("fixture carbine", (self.data / "fixture_duel.html").read_text(encoding="utf-8"))

    def test_a_pack_set_the_env_was_not_given_is_an_argument_error(self):
        # The scenario names the overlay; a config that names none is refused.
        config = self.config()
        del config["mod_packs"]
        with self.assertRaises(rwsim.RwsimError) as caught:
            rwsim.Env(config, data=self.data)
        self.assertEqual(caught.exception.status, rwsim.ERROR_ARGUMENT)
        self.assertIn("rwsim-scenario-1: mod_packs: the scenario runs on the pack set ruleset vanilla, mod packs "
                      "[mods/overlay_fixture.json], not the loaded ruleset vanilla, mod packs []",
                      str(caught.exception))
        # A config naming a ruleset its overlays do not declare.
        with self.assertRaises(rwsim.RwsimError) as caught:
            rwsim.Env(self.config(ruleset="combat_extended"), data=self.data)
        self.assertEqual(caught.exception.status, rwsim.ERROR_ARGUMENT)
        self.assertIn("the config runs on the pack set ruleset combat_extended", str(caught.exception))
        # An overlay that is not there.
        with self.assertRaises(rwsim.RwsimError) as caught:
            rwsim.Env(self.config(mod_packs=["mods/none.json"]), data=self.data)
        self.assertEqual(caught.exception.status, rwsim.ERROR_IO)
        self.assertIn("no mod pack at", str(caught.exception))
        # A malformed mod_packs is the library reader's to refuse.
        with self.assertRaises(rwsim.RwsimError) as caught:
            rwsim.Env(self.config(mod_packs="mods/overlay_fixture.json"), data=self.data)
        self.assertEqual(caught.exception.status, rwsim.ERROR_ARGUMENT)
        self.assertIn("rwsim-env-config-1: mod_packs: expected an array", str(caught.exception))


if __name__ == "__main__":
    unittest.main()
