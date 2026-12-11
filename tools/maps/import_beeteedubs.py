"""Generate the attributed Beeteedubs Gaming training and evaluation corpus."""

import argparse
from collections import defaultdict, deque
from hashlib import sha256
import json
from pathlib import Path
import re
import subprocess
from urllib.parse import quote

from tools.defs.xmldoc import XmlError
from tools.maps.catalog import DEFAULT_PACK, REPO_ROOT, CatalogError, DefCatalog, parse_rot
from tools.maps.convert import convert_layout
from tools.maps.import_blueprint import load_mapper, read_layout
from tools.maps.layout import BlueprintError, occupied_rect, rect_cells
from tools.maps.planning_extended import CARDINALS
from tools.maps.validate import validate_map, write_map

UPSTREAM = "https://github.com/beeteedubs-gaming"
FURNISHED = "RWM_BTD_REMIX_GravshipBlueprints"
SHIP_PLANS = "Blueprints_Gravships"
REPOS = (FURNISHED, "Blueprints_Colonies", "Blueprints_Medieval", SHIP_PLANS)
LICENSE = "https://creativecommons.org/licenses/by/4.0/"
EXISTING = {"am_cathedral", "am_keep", "am_vineyard", "hs_citygate", "hs_hunterlodge"}
MARGIN = 12


def _git(*args):
    return subprocess.check_output(["git", *map(str, args)], text=True).strip()


def _checkout(cache_dir, repo, offline):
    path = cache_dir / repo
    url = f"{UPSTREAM}/{repo}"
    if not offline:
        if path.exists():
            _git("-C", path, "pull", "--depth", 1, "--ff-only", url)
        else:
            _git("clone", "--depth", 1, url, path)
    if _git("-C", path, "status", "--porcelain", "--untracked-files=all", "--", "*.btd", "*.pln", "LICENSE.txt"):
        raise BlueprintError(f"{repo}: import requires a clean checkout of the licensed source files")
    commit = _git("-C", path, "rev-parse", "HEAD")
    license_text = _git("-C", path, "show", "HEAD:LICENSE.txt")
    if "Creative Commons Attribution 4.0 International Public License" not in license_text:
        raise BlueprintError(f"{repo}: expected an explicit CC BY 4.0 license")
    return path, commit


def _slug(text):
    return re.sub(r"[^a-z0-9]+", "_", text.casefold()).strip("_")


def _signature(layout):
    cells = list(layout.terrain) + list(layout.foundations) + list(layout.roofs) + [t.cell for t in layout.things]
    if not cells:
        return ()
    left, bottom = min(x for x, z in cells), min(z for x, z in cells)
    return (
        tuple(tuple(sorted((x - left, z - bottom, name) for (x, z), name in layer.items()))
              for layer in (layout.terrain, layout.foundations, layout.roofs)),
        tuple(sorted((t.cell[0] - left, t.cell[1] - bottom, t.def_name, t.stuff, t.rot) for t in layout.things)),
    )


def _defender_cells(doc, catalog):
    """Use the sim's PassDoors reachability, with spawn cells clear of furniture and doors."""
    width, height = doc["width"], doc["height"]
    blocked, occupied, buildings = set(), set(), set()
    for thing in doc.get("things", []):
        info = catalog.thing(thing["def"])
        cells = rect_cells(occupied_rect((thing["x"], thing["z"]), parse_rot(thing.get("rot", "north")), info.size))
        if info.passability == "Impassable" and not info.is_door:
            blocked.update(cells)
        if info.category == "Building":
            buildings.update(cells)
            occupied.update(cells)
        elif info.passability != "Standable":
            occupied.update(cells)
    terrain = {(t["x"], t["z"]): t["def"] for t in doc.get("foundations", [])}
    terrain.update({(t["x"], t["z"]): t["def"] for t in doc.get("terrain", [])})
    blocked.update(cell for cell, name in terrain.items() if catalog.terrain[name].get("passability") == "Impassable")
    edges = {(x, z) for x in range(width) for z in (0, height - 1)}
    edges.update((x, z) for x in (0, width - 1) for z in range(height))
    reached = edges - blocked - occupied
    pending = deque(reached)
    while pending:
        x, z = pending.popleft()
        for dx, dz in CARDINALS:
            cell = x + dx, z + dz
            if 0 <= cell[0] < width and 0 <= cell[1] < height and cell not in reached and cell not in blocked:
                reached.add(cell)
                pending.append(cell)
    free = reached - occupied
    roofed = {(t["x"], t["z"]) for t in doc.get("roofs", [])}
    near = {(x + dx, z + dz) for x, z in buildings for dx in range(-2, 3) for dz in range(-2, 3)}
    spawn = free & roofed
    if len(spawn) < 4:
        spawn = free & (near | terrain.keys())
    if len(spawn) < 4:
        raise BlueprintError(f"{doc['name']}: fewer than four reachable defender spawn cells by the layout")
    return [{"x": x, "z": z} for x, z in sorted(spawn, key=lambda cell: (cell[1], cell[0]))]


def _split(records):
    """Stratify by source theme or furnished ship tier. Use stable hashes within each group."""
    groups = defaultdict(list)
    for record, doc in records:
        groups[record["stratum"]].append((record, doc))
    quotas = {key: len(group) // 4 for key, group in groups.items()}
    remaining = (len(records) + 2) // 4 - sum(quotas.values())
    by_remainder = sorted(groups, key=lambda key: (-(len(groups[key]) % 4), key))
    for key in by_remainder[:remaining]:
        quotas[key] += 1
    for key, group in sorted(groups.items()):
        ordered = sorted(group, key=lambda pair: sha256(pair[0]["path"].encode()).digest())
        for index, (record, doc) in enumerate(ordered):
            yield ("eval" if index < quotas[key] else "train"), record, doc


def import_all(catalog, cache_dir, out_dir, max_dim=120, *, offline=False, include_oversized=False):
    mapper = load_mapper(catalog)
    records, skipped = [], []
    repos = {}
    stems, signatures, used_names = set(EXISTING), set(), set()
    for repo in REPOS:
        root, commit = _checkout(cache_dir, repo, offline)
        url = f"{UPSTREAM}/{repo}"
        repos[repo] = {"url": url, "commit": commit, "license": f"{url}/blob/{commit}/LICENSE.txt"}
        for path in sorted(root.rglob("*.btd" if repo == FURNISHED else "*.pln")):
            relative = path.relative_to(root).as_posix()
            stem = _slug(path.stem)
            source = {"repo": repo, "path": relative, "url": f"{url}/blob/{commit}/{quote(relative)}"}
            if repo != FURNISHED and stem in stems:
                skipped.append(source | {"reason": "duplicate plan name"})
                continue
            if not include_oversized and stem.endswith("fullmap"):
                skipped.append(source | {"reason": "oversized full map"})
                continue
            layout = read_layout(path, mapper, gravship=repo == SHIP_PLANS)
            if repo != FURNISHED:
                signature = _signature(layout)
                if signature in signatures:
                    skipped.append(source | {"reason": "duplicate normalized layout"})
                    continue
            key = _slug(path.parent.name + "_" + stem).removeprefix("btd_") if repo == FURNISHED else stem
            name = f"btd_{key}" if repo == FURNISHED else f"btd_plan_{key}"
            if name in used_names:
                raise BlueprintError(f"duplicate output name {name} for {relative}")
            doc, report = convert_layout(layout, catalog, mapper, source["url"], margin=MARGIN)
            if repo != FURNISHED and not include_oversized and max(doc["width"], doc["height"]) > max_dim:
                skipped.append(source | {"reason": f"oversized {doc['width']}x{doc['height']}"})
                continue
            doc["source"] = f"Beeteedubs Gaming, CC BY 4.0 ({LICENSE}), {source['url']}. Adapted for rwsim."
            doc["zones"] = {"defender_cells": _defender_cells(doc, catalog)}
            validate_map(doc, catalog)
            used_names.add(name)
            if repo != FURNISHED:
                stems.add(stem)
                signatures.add(signature)
            family = path.parent.name
            if repo == SHIP_PLANS:
                family = stem.partition("_")[0]
            stratum = family if repo in ("Blueprints_Colonies", "Blueprints_Medieval") else f"{repo}/{family}"
            records.append((source | {"name": name, "stratum": stratum, "conversion": report["counts"]}, doc))

    manifest = {"author": "Beeteedubs Gaming", "license": "CC-BY-4.0", "license_url": LICENSE,
                "adaptation": "Converted to rwsim geometry and spawn zones. Replaced unsupported mods and inferred "
                              "flooring, roofs and furnishings from Planning Extended marks.",
                "repositories": repos, "maps": [], "skipped": skipped}
    previous = out_dir / "MANIFEST.json"
    old_paths = set()
    if previous.is_file():
        old_paths = {record["output"] for record in json.loads(previous.read_text())["maps"]}
    for split, record, doc in _split(records):
        filename = f"{split}/{record['name']}.json"
        dest = out_dir / filename
        dest.parent.mkdir(parents=True, exist_ok=True)
        dest.write_text(write_map(doc), encoding="utf-8")
        manifest["maps"].append(record | {"output": filename})
        old_paths.discard(filename)
    for filename in old_paths:
        if re.fullmatch(r"(train|eval)/btd_[a-z0-9_]+\.json", filename):
            (out_dir / filename).unlink(missing_ok=True)
    out_dir.mkdir(parents=True, exist_ok=True)
    previous.write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
    return manifest


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cache-dir", type=Path, default=REPO_ROOT / "out/beeteedubs-src")
    parser.add_argument("--out-dir", type=Path, default=REPO_ROOT / "data/maps/beeteedubs")
    parser.add_argument("--max-dim", type=int, default=120)
    parser.add_argument("--offline", action="store_true")
    parser.add_argument("--include-oversized", action="store_true")
    args = parser.parse_args(argv)
    if args.max_dim < 1:
        parser.error("--max-dim must be positive")
    try:
        manifest = import_all(DefCatalog.load(DEFAULT_PACK), args.cache_dir, args.out_dir, args.max_dim,
                              offline=args.offline, include_oversized=args.include_oversized)
    except (BlueprintError, CatalogError, XmlError, OSError, subprocess.CalledProcessError) as error:
        parser.exit(1, f"import_beeteedubs: {error}\n")
    for record in manifest["skipped"]:
        print(f"{record['reason']}: {record['repo']}/{record['path']}")
    eval_count = sum(record["output"].startswith("eval/") for record in manifest["maps"])
    print(f"Imported {len(manifest['maps']) - eval_count} train / {eval_count} eval, "
          f"skipped {len(manifest['skipped'])}. Attribution in {args.out_dir / 'MANIFEST.json'}.")


if __name__ == "__main__":
    main()
