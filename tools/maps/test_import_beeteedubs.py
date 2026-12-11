import json
import subprocess

from tools.maps.catalog import map_paths
from tools.maps.import_beeteedubs import FURNISHED, REPOS, SHIP_PLANS, import_all
from tools.maps.test_import_blueprint import ConverterCase
from tools.maps.validate import validate_map


def _plan(size, offset=0):
    marks = [
        f'<li><position>({x + offset},{z})</position>'
        f'<designation>{"PlanDoors" if (x, z) == (1, 0) else "PlanWall"}</designation></li>'
        for z in range(size) for x in range(size) if x in (0, size - 1) or z in (0, size - 1)
    ]
    return f"<savedPlanInfo><planInfo><PlanLayout><cells>{''.join(marks)}</cells></PlanLayout></planInfo></savedPlanInfo>"


class BeeteedubsImportTest(ConverterCase):
    def test_offline_corpus_is_deduplicated_attributed_and_stable(self):
        cache = self.dir / "cache"
        data = self.dir / "data"
        out = data / "maps/beeteedubs"
        sources = {
            FURNISHED: {"Tier 1/Ship.btd": "BTD_GRAVSHIP_V1\nTILES_START\n"
                        "0,0,0|f:Substructure|t:MetalTile|b:GravshipHull,Steel\nTILES_END\n"},
            "Blueprints_Colonies": {"Village.pln": _plan(5), "AM_Keep.pln": _plan(6), "Large_FullMap.pln": _plan(8)},
            "Blueprints_Medieval": {"RenamedVillage.pln": _plan(5, offset=10)},
            SHIP_PLANS: {"SmallShip.pln": _plan(4), "WideShip.pln": _plan(10)},
        }
        for repo in REPOS:
            path = cache / repo
            path.mkdir(parents=True)
            (path / "LICENSE.txt").write_text("Creative Commons Attribution 4.0 International Public License\n")
            for name, content in sources[repo].items():
                file = path / name
                file.parent.mkdir(parents=True, exist_ok=True)
                file.write_text(content)
            for args in (("init", "-q"), ("add", "."), ("commit", "-qm", "Licensed test source")):
                subprocess.run(["git", "-c", "user.name=Test", "-c", "user.email=test@example.test",
                                "-c", "commit.gpgsign=false", "-C", path, *args], check=True)

        manifest = import_all(self.catalog, cache, out, 32, offline=True)
        self.assertEqual(len(manifest["maps"]), 3)
        self.assertEqual(manifest["license"], "CC-BY-4.0")
        self.assertEqual({entry["reason"] for entry in manifest["skipped"]},
                         {"duplicate plan name", "duplicate normalized layout", "oversized full map", "oversized 34x34"})
        for record in manifest["maps"]:
            doc = json.loads((out / record["output"]).read_text())
            validate_map(doc, self.catalog)
            self.assertGreaterEqual(len(doc["zones"]["defender_cells"]), 4)
            self.assertIn(record["url"], doc["source"])
            if record["repo"] in (FURNISHED, SHIP_PLANS):
                self.assertTrue(doc["foundations"])
        self.assertEqual(len(map_paths("eval", data, include_beeteedubs=True)), 1)
        self.assertEqual(len(map_paths("train", data, include_beeteedubs=True)), 2)
        self.assertEqual(map_paths("train", data), ())
        self.assertEqual(manifest, import_all(self.catalog, cache, out, 32, offline=True))
        expanded = import_all(self.catalog, cache, out, 32, offline=True, include_oversized=True)
        self.assertEqual(len(expanded["maps"]), 5)
        self.assertEqual(len(list(out.glob("*/*.json"))), 5)
