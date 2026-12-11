"""The blueprint converter's playable-raid check (SIM-BUILD-PLAYBOOK Milestone
6): every committed test blueprint (tools/maps/testdata/*.xml, one per input
format) converted by the converter's command line into an rwsim-map-1 file,
then a raid on that map through librwsim_c: two drafted colonists on the
map's defender cells against three pirates walking in from its edges, the
vanilla AI on both sides, played to its outcome. The fight must load the
converted map, start the colonists inside the base and the raiders at the
edge, end with a winner, and see shots from both sides."""

import json
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

import rwsim
from rwsim.env import REPO

BLUEPRINTS = sorted((REPO / "tools" / "maps" / "testdata").glob("*.xml"))

# EdgeWalkIn.Arrive places each raider within 8 cells of the group's entry
# cell on the map edge (CellFinder.RandomClosewalkCellNear).
ARRIVAL_RADIUS = 8


def raid_on(map_file: Path, name: str) -> dict:
    return {
        "format": "rwsim-scenario-1",
        "name": f"blueprint_raid_{name}",
        "map": {"map_file": str(map_file)},
        "teams": [
            {"faction": "PlayerColony", "side": "defender", "squads": [
                {"pawns": [{"kind": "Colonist", "weapon": "Gun_AssaultRifle"},
                           {"kind": "Colonist", "weapon": "Gun_BoltActionRifle"}], "lord": "none", "drafted": True}]},
            {"faction": "Pirate", "side": "edge", "squads": [
                {"pawns": [{"kind": "Mercenary_Gunner", "weapon": "Gun_AssaultRifle"},
                           {"kind": "Mercenary_Gunner", "weapon": "Gun_Autopistol"},
                           {"kind": "Mercenary_Slasher"}], "lord": "assault_colony"}]},
        ],
        "raid": {},
    }


class BlueprintRaidTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.dir = Path(self.tmp.name)

    def tearDown(self):
        self.tmp.cleanup()

    def convert(self, blueprint: Path) -> Path:
        out = self.dir / (blueprint.name.split(".")[0] + ".json")
        done = subprocess.run([sys.executable, "-m", "tools.maps.import_blueprint", str(blueprint), "-o", str(out)],
                              cwd=REPO, capture_output=True, text=True)
        self.assertEqual(done.returncode, 0, done.stderr)
        self.assertTrue(done.stdout.startswith("import_blueprint: wrote "), done.stdout)
        return out

    def test_every_test_blueprint_converts_into_a_playable_raid(self):
        self.assertEqual(len(BLUEPRINTS), 4)
        for blueprint in BLUEPRINTS:
            with self.subTest(blueprint=blueprint.name):
                map_file = self.convert(blueprint)
                layout = json.loads(map_file.read_text())
                self.assertEqual(layout["format"], "rwsim-map-1")
                env = rwsim.Env(rwsim.env_config(raid_on(map_file, map_file.stem), control=["vanilla", "vanilla"],
                                                 record_replay=True))
                result = env.reset(1)
                while result.state == rwsim.RUNNING:
                    result = env.step()
                self.assertEqual(result.state, rwsim.TERMINATED)
                self.assertIn(rwsim.WIN, list(result.team_results))
                shots = [team["shots"] for team in env.stats()["teams"]]
                self.assertGreater(shots[0], 0)
                self.assertGreater(shots[1], 0)

                replay = json.loads(env.replay_json())
                width, height = replay["map"]["width"], replay["map"]["height"]
                self.assertEqual((width, height), (layout["width"], layout["height"]))
                start = {e["id"]: (e["x"], e["z"]) for e in replay["frames"][0]["events"] if e["type"] == "pawn"}
                colonists, raiders = ([p["pawn"] for p in team["participants"]] for team in replay["teams"])
                # The colonists start among the defender's buildings (the
                # defender cells come from the rect around them when the map
                # lists none), the raiders at the edge.
                base = [(t["x"], t["z"]) for t in layout["things"] if t["faction"] == "defender"]
                low_x, high_x = min(x for x, _ in base), max(x for x, _ in base)
                low_z, high_z = min(z for _, z in base), max(z for _, z in base)
                for pawn in colonists:
                    x, z = start[pawn]
                    self.assertTrue(low_x - 2 <= x <= high_x + 2 and low_z - 2 <= z <= high_z + 2, (pawn, x, z))
                for pawn in raiders:
                    x, z = start[pawn]
                    self.assertLessEqual(min(x, z, width - 1 - x, height - 1 - z), ARRIVAL_RADIUS, (pawn, x, z))
                env.close()


if __name__ == "__main__":
    unittest.main()
