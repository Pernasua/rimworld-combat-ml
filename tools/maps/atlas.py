"""Write a self-contained, zoomable field atlas of the committed authored maps."""

import argparse
import json
from pathlib import Path

from tools.maps.authored.checks import CONDUIT, footprint
from tools.maps.authored.gen import LAYOUTS
from tools.maps.catalog import REPO_ROOT


def atlas_map(doc, folder):
    """Pack coordinates in screen order. Keep the simulation's north at the top."""
    w, h = doc["width"], doc["height"]

    def index(cell):
        return (h - 1 - cell["z"]) * w + cell["x"]

    layers = {}
    for layer in ("terrain", "foundations", "roofs"):
        cells = {}
        for t in doc.get(layer, []):
            cells.setdefault(t["def"], []).append(index(t))
        layers[layer] = cells

    things, wires = {}, {}
    for thing in doc["things"]:
        name = thing["def"]
        if name in CONDUIT:
            wires.setdefault(name, []).append(index(thing))
            continue
        # OccupiedRect handles even-sized and rotated furniture, whose root can be off centre.
        cells = footprint(thing)
        x = min(c[0] for c in cells)
        z = max(c[1] for c in cells)
        width = max(c[0] for c in cells) - x + 1
        height = z - min(c[1] for c in cells) + 1
        key = name + ("/" + thing["stuff"] if "stuff" in thing else "")
        things.setdefault(key, []).append([(h - 1 - z) * w + x, width, height])
    zones = doc["zones"]
    return dict(name=doc["name"], folder=folder, w=w, h=h, ground=doc["default_terrain"],
                posts=[index(c) for c in zones["defender_cells"]], edges=zones["attacker_edges"],
                center=index(zones["colony_center"]), things=things, wires=wires, **layers)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out", type=Path, default=Path("out/atlas.html"))
    output = parser.parse_args().out
    maps = []
    for name, (folder, _, _) in LAYOUTS.items():
        path = REPO_ROOT / "data/maps" / folder / f"{name}.json"
        maps.append(atlas_map(json.loads(path.read_text(encoding="utf-8")), folder))
    template = Path(__file__).with_suffix(".html").read_text(encoding="utf-8")
    script = Path(__file__).with_suffix(".js").read_text(encoding="utf-8")
    data = json.dumps(maps, separators=(",", ":")).replace("<", "\\u003c")
    output.parent.mkdir(parents=True, exist_ok=True)
    output.write_text(template.replace("/* atlas.js */", script).replace("/* maps */", data), encoding="utf-8")
    print(f"Wrote {len(maps)} layouts to {output}")


if __name__ == "__main__":
    main()
