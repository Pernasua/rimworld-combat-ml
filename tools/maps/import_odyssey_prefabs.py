"""Batch-import locally owned RimWorld 1.7 Odyssey combat PrefabDefs into rwsim-map-1.

Official DLC XML is copyrighted game data and must remain out of git. This tool reads
from the owner's local RimWorld reference tree and writes validated rwsim-map-1 layouts
into a gitignored directory (default: data/maps/local_odyssey/{train,eval}).

    python3 -m tools.maps.import_odyssey_prefabs \
        [--prefabs-dir ~/rimworld-reference/1.7.9833/Data/Odyssey/Defs/PrefabDefs] \
        [--out-dir data/maps/local_odyssey]
"""

from __future__ import annotations

import argparse
from dataclasses import dataclass
import json
from pathlib import Path
import sys

from tools.defs.xmldoc import XmlError
from tools.maps.catalog import DEFAULT_PACK, REPO_ROOT, CatalogError, DefCatalog
from tools.maps.import_blueprint import convert_file, load_mapper
from tools.maps.layout import BlueprintError
from tools.maps.validate import write_map

DEFAULT_PREFABS_DIR = Path.home() / "rimworld-reference" / "1.7.9833" / "Data" / "Odyssey" / "Defs" / "PrefabDefs"
DEFAULT_OUT_DIR = REPO_ROOT / "data" / "maps" / "local_odyssey"


@dataclass(frozen=True)
class OdysseyPrefabSpec:
    split: str
    xml_file: str
    def_name: str
    map_name: str
    margin: int


# Curated multi-building / fortified Odyssey combat prefabs (8 train / 4 eval).
ODYSSEY_COMBAT_PREFABS: tuple[OdysseyPrefabSpec, ...] = (
    # Train split (8)
    OdysseyPrefabSpec("train", "AncientExteriorPrefabs.xml", "Exterior_AncientBunker", "odyssey_ancient_bunker", 12),
    OdysseyPrefabSpec("train", "SatellitePrefabs.xml", "AutoturretBarricade", "odyssey_autoturret_barricade", 10),
    OdysseyPrefabSpec("train", "SatellitePrefabs.xml", "SolarArray", "odyssey_solar_array", 10),
    OdysseyPrefabSpec("train", "AncientExteriorPrefabs.xml", "Exterior_CrashedCrane", "odyssey_crashed_crane", 10),
    OdysseyPrefabSpec(
        "train",
        "AncientExteriorPrefabs.xml",
        "Exterior_ChembarrelStorageBuilding",
        "odyssey_chembarrel_storage",
        10,
    ),
    OdysseyPrefabSpec(
        "train",
        "AncientExteriorPrefabs.xml",
        "Exterior_ChemtruckParkingLot",
        "odyssey_chemtruck_lot",
        10,
    ),
    OdysseyPrefabSpec(
        "train",
        "AncientExteriorPrefabs.xml",
        "Exterior_FourSmallBuildings",
        "odyssey_four_buildings",
        12,
    ),
    OdysseyPrefabSpec("train", "AncientExteriorPrefabs.xml", "Exterior_AncientRoad_Long", "odyssey_ancient_road", 10),
    # Eval split (4)
    OdysseyPrefabSpec("eval", "MechhivePrefabs.xml", "CerebrexCore", "odyssey_cerebrex_core", 6),
    OdysseyPrefabSpec("eval", "AncientExteriorPrefabs.xml", "Exterior_ContainerSite", "odyssey_container_site", 10),
    OdysseyPrefabSpec(
        "eval",
        "AncientExteriorPrefabs.xml",
        "Exterior_AncientTank_Cluster",
        "odyssey_tank_cluster",
        10,
    ),
    OdysseyPrefabSpec("eval", "SitePrefabs.xml", "SurveyScanner", "odyssey_survey_scanner", 12),
)


def import_all(
    prefabs_dir: Path,
    out_dir: Path,
    pack_path: Path = DEFAULT_PACK,
    mapping_path: Path | None = None,
    reports_dir: Path | None = None,
    specs: tuple[OdysseyPrefabSpec, ...] = ODYSSEY_COMBAT_PREFABS,
) -> list[dict]:
    """Convert all curated Odyssey prefabs into out_dir/{train,eval}/*.json."""
    prefabs_dir = Path(prefabs_dir)
    out_dir = Path(out_dir)
    if not prefabs_dir.is_dir():
        raise BlueprintError(f"Odyssey PrefabDefs directory not found: {prefabs_dir}")

    catalog = DefCatalog.load(pack_path)
    mapper = load_mapper(catalog, mapping_path)
    summaries: list[dict] = []

    for spec in specs:
        src = prefabs_dir / spec.xml_file
        if not src.is_file():
            raise BlueprintError(f"Missing Odyssey prefab XML: {src}")
        document, report = convert_file(
            src,
            catalog,
            mapper,
            owner="defender",
            margin=spec.margin,
            name=spec.map_name,
            def_name=spec.def_name,
            libraries=(prefabs_dir,),
        )
        split_dir = out_dir / spec.split
        split_dir.mkdir(parents=True, exist_ok=True)
        out_path = split_dir / f"{spec.map_name}.json"
        out_path.write_text(write_map(document), encoding="utf-8")
        if reports_dir is not None:
            reports_dir = Path(reports_dir)
            reports_dir.mkdir(parents=True, exist_ok=True)
            report["output"] = str(out_path)
            (reports_dir / f"{spec.map_name}.report.json").write_text(
                json.dumps(report, indent=2) + "\n",
                encoding="utf-8",
            )
        summaries.append(
            {
                "split": spec.split,
                "def_name": spec.def_name,
                "map_name": spec.map_name,
                "path": str(out_path),
                "width": document["width"],
                "height": document["height"],
                "kept": report["counts"]["kept"],
                "read": report["counts"]["read"],
                "fallback_mapped": report["counts"]["fallback_mapped"],
                "skipped": report["counts"]["skipped"],
            }
        )

    return summaries


def parse_args(argv=None):
    parser = argparse.ArgumentParser(
        prog="import_odyssey_prefabs",
        description="Batch-import locally owned RimWorld 1.7 Odyssey combat PrefabDefs into rwsim-map-1.",
    )
    parser.add_argument("--prefabs-dir", type=Path, default=DEFAULT_PREFABS_DIR)
    parser.add_argument("--out-dir", type=Path, default=DEFAULT_OUT_DIR)
    parser.add_argument("--pack", type=Path, default=DEFAULT_PACK)
    parser.add_argument("--mapping", type=Path)
    parser.add_argument("--reports-dir", type=Path)
    return parser.parse_args(argv)


def main(argv=None, stdout=None, stderr=None) -> int:
    stdout = sys.stdout if stdout is None else stdout
    stderr = sys.stderr if stderr is None else stderr
    args = parse_args(argv)
    try:
        summaries = import_all(
            args.prefabs_dir,
            args.out_dir,
            pack_path=args.pack,
            mapping_path=args.mapping,
            reports_dir=args.reports_dir,
        )
    except (BlueprintError, CatalogError, XmlError) as error:
        print(f"import_odyssey_prefabs: error: {error}", file=stderr)
        return 1

    for row in summaries:
        print(
            f"import_odyssey_prefabs: [{row['split']}] {row['def_name']} -> {row['map_name']} "
            f"({row['width']}x{row['height']}, kept={row['kept']}/{row['read']}, "
            f"fb={row['fallback_mapped']}, skipped={row['skipped']})",
            file=stdout,
        )
    return 0


if __name__ == "__main__":
    sys.exit(main())
