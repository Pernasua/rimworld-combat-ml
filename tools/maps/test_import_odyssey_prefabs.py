"""Tests for tools.maps.import_odyssey_prefabs and local Odyssey catalog discovery."""

from pathlib import Path
import tempfile
import unittest

from tools.maps.catalog import DEFAULT_PACK, map_paths
from tools.maps.import_odyssey_prefabs import (
    DEFAULT_PREFABS_DIR,
    ODYSSEY_COMBAT_PREFABS,
    OdysseyPrefabSpec,
    import_all,
)


SYNTHETIC_PREFAB_XML = """<?xml version="1.0" encoding="utf-8"?>
<Defs>
  <PrefabDef>
    <defName>Synthetic_Bunker</defName>
    <size>(5, 5)</size>
    <things>
      <Wall>
        <stuff>BlocksGranite</stuff>
        <rects>
          <li>(0,0,4,0)</li>
        </rects>
      </Wall>
      <Sandbags>
        <stuff>Cloth</stuff>
        <rects>
          <li>(1,2,3,2)</li>
        </rects>
      </Sandbags>
    </things>
  </PrefabDef>
</Defs>
"""


class ImportOdysseyPrefabsTest(unittest.TestCase):
    def test_curated_manifest_has_unique_names_and_valid_splits(self):
        self.assertEqual(len(ODYSSEY_COMBAT_PREFABS), 12)
        train = [s for s in ODYSSEY_COMBAT_PREFABS if s.split == "train"]
        ev = [s for s in ODYSSEY_COMBAT_PREFABS if s.split == "eval"]
        self.assertEqual(len(train), 8)
        self.assertEqual(len(ev), 4)
        self.assertEqual(len({s.def_name for s in ODYSSEY_COMBAT_PREFABS}), 12)
        self.assertEqual(len({s.map_name for s in ODYSSEY_COMBAT_PREFABS}), 12)

    def test_import_all_and_catalog_local_discovery_with_synthetic_prefab(self):
        if not DEFAULT_PACK.is_file():
            self.skipTest("vanilla.json pack not built in this checkout")
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            prefabs_dir = tmp_path / "prefabs"
            prefabs_dir.mkdir()
            (prefabs_dir / "Synth.xml").write_text(SYNTHETIC_PREFAB_XML, encoding="utf-8")

            data_dir = tmp_path / "data"
            (data_dir / "maps" / "train").mkdir(parents=True)
            (data_dir / "maps" / "eval").mkdir(parents=True)
            out_dir = data_dir / "maps" / "local_odyssey"
            reports_dir = tmp_path / "reports"

            specs = (OdysseyPrefabSpec("train", "Synth.xml", "Synthetic_Bunker", "odyssey_synth_bunker", 8),)
            summaries = import_all(prefabs_dir, out_dir, reports_dir=reports_dir, specs=specs)
            self.assertEqual(len(summaries), 1)
            self.assertEqual(summaries[0]["kept"], 8)
            self.assertTrue((out_dir / "train" / "odyssey_synth_bunker.json").is_file())
            self.assertTrue((reports_dir / "odyssey_synth_bunker.report.json").is_file())

            self.assertEqual(map_paths("train", data_dir, include_local_odyssey=False), ())
            self.assertEqual(
                map_paths("train", data_dir, include_local_odyssey=True),
                (Path("maps/local_odyssey/train/odyssey_synth_bunker.json"),),
            )

    def test_real_reference_odyssey_prefabs_import_cleanly_when_present(self):
        if not DEFAULT_PACK.is_file() or not DEFAULT_PREFABS_DIR.is_dir():
            self.skipTest("local RimWorld 1.7 reference or vanilla pack unavailable")
        with tempfile.TemporaryDirectory() as tmp:
            summaries = import_all(DEFAULT_PREFABS_DIR, Path(tmp))
            self.assertEqual(len(summaries), 12)
            for row in summaries:
                self.assertGreater(row["kept"], 0, row["def_name"])
                self.assertEqual(row["skipped"], 0, row["def_name"])
                self.assertLessEqual(row["width"], 64, row["def_name"])
                self.assertLessEqual(row["height"], 64, row["def_name"])


if __name__ == "__main__":
    unittest.main()
