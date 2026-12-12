"""Builds the authored corpus layouts, checks them and draws them.

Usage: python3 -m tools.maps.authored.gen [--write] [--also DIR] [--quiet] [name ...]

--write puts each layout in its directory under data/maps. --also DIR writes a second
copy of each ground layout there (a mod's embedded demo maps, for instance). The checks here need no
def pack; run tools.maps.validate on the written files for the check against the pack.
"""
import argparse
import importlib
import sys
from pathlib import Path

from tools.maps.authored.checks import POWER_DRAW, POWER_SUPPLY, TRANSMIT, MapView
from tools.maps.authored.large_fortresses import LARGE_LAYOUTS
from tools.maps.catalog import REPO_ROOT

# name: (directory under data/maps, module in this package, build arguments)
LAYOUTS = {
    "harrow_ridge_colony": ("train", "harrow_ridge_colony", {}),
    "ironvein_hold": ("train", "ironvein_hold", {}),
    "saltmarsh_crossing": ("train", "saltmarsh_crossing", {}),
    "heronmere_citadel": ("train", "heronmere_citadel", {}),
    "firebase_kestrel": ("train", "firebase_kestrel", {}),
    "stonefall_quarry": ("train", "stonefall_quarry", {}),
    "amberfield_freehold": ("train", "amberfield_freehold", {}),
    "sunwheel_gardens": ("train", "sunwheel_gardens", {}),
    "kingsrest_abbey": ("eval", "kingsrest_abbey", {}),
    "blackreach_depot": ("eval", "blackreach_depot", {}),
    "sunspire_caravanserai": ("eval", "sunspire_caravanserai", {}),
    "greywatch_prison": ("eval", "greywatch_prison", {}),
    "cinderpeak_works": ("eval", "cinderpeak_works", {}),
    "lantern_quay": ("eval", "lantern_quay", {}),
    "halcyon_ring": ("orbital/train", "halcyon_ring", {}),
    "kepler_drydock": ("orbital/train", "kepler_drydock", {}),
    "tessaly_drift": ("orbital/eval", "tessaly_drift", {}),
    "vesper_hangar": ("orbital/train", "vesper_hangar", {}),
    "meridian_port": ("orbital/train", "meridian_port", {}),
    "waystation_1107": ("orbital/train", "waystation", {"seed": 1107}),
    "ninefold_lattice": ("orbital/eval", "ninefold_lattice", {}),
    "waystation_2311": ("orbital/eval", "waystation", {"seed": 2311}),
    **{name: (folder, "large_fortresses", dict(options, name=name))
       for name, (folder, options) in LARGE_LAYOUTS.items()},
}
# The demo arena lines raiders up this far either side of the colony centre.
ARRIVAL_SPREAD = 8


def power_checks(view):
    """Each net's supply against what it feeds, and every consumer within reach of a net that has a generator on it."""
    out = []
    things = view.doc["things"]
    net = {}                                              # transmitter cell -> net number
    for start in sorted(c for c, here in view.cells.items() if any(t["def"] in TRANSMIT for t in here)):
        if start in net:
            continue
        net[start] = len(set(net.values()))
        queue = [start]
        while queue:
            x, z = queue.pop()
            for nxt in ((x + 1, z), (x - 1, z), (x, z + 1), (x, z - 1)):
                if nxt not in net and any(t["def"] in TRANSMIT for t in view.cells.get(nxt, [])):
                    net[nxt] = net[start]
                    queue.append(nxt)
    made, used, where = {}, {}, {}                        # per net: watts supplied, watts drawn, a generator's cell
    for thing in things:
        if thing["def"] in POWER_SUPPLY:
            number = net[(thing["x"], thing["z"])]
            made[number] = made.get(number, 0) + POWER_SUPPLY[thing["def"]]
            where.setdefault(number, (thing["x"], thing["z"]))
    for thing in things:
        if thing["def"] in POWER_DRAW:
            x, z = thing["x"], thing["z"]
            near = sorted(((x - tx) ** 2 + (z - tz) ** 2, (tx, tz)) for tx, tz in net
                          if (x - tx) ** 2 + (z - tz) ** 2 <= 36)
            if not near:
                out.append(f"power: {thing['def']} at ({x}, {z}) has no transmitter within 6 cells")
            elif net[near[0][1]] not in made:
                out.append(f"power: {thing['def']} at ({x}, {z}) would join a net with no generator on it")
            else:
                used[net[near[0][1]]] = used.get(net[near[0][1]], 0) + POWER_DRAW[thing["def"]]
    # A net that draws more than it makes runs its batteries flat, and then everything on it goes dark.
    for number in sorted(used):
        if used[number] > made[number]:
            out.append(f"power: the net with the generator at {where[number]} draws {used[number]} W on {made[number]} W")
    return out, f"power: supply {sum(made.values())} W, draw {sum(used.values())} W"


def ground_checks(view):
    """What a ground layout owes beyond a loadable map: room to arrive and cells to hold."""
    out = []
    cx, cz = view.center
    for edge in view.edges:
        ring = view.edge_cells(edge)
        blocked = [c for c in ring if not view.standable(c)]
        if len(blocked) > len(ring) // 4:
            out.append(f"{edge} edge: {len(blocked)} of {len(ring)} edge cells are not standable")
        for offset in range(-ARRIVAL_SPREAD, ARRIVAL_SPREAD + 1):
            cell = {"west": (2, cz + offset), "east": (view.w - 3, cz + offset),
                    "south": (cx + offset, 2), "north": (cx + offset, view.h - 3)}[edge]
            if not view.walkable(cell):
                out.append(f"{edge} edge: the arrival line two cells in is blocked at {cell}")
    if len(view.defender_cells) < 10:
        out.append(f"only {len(view.defender_cells)} defender cells; a squad of 8 wants spares")
    return out


def room_of(view, start):
    """The cells that share air with start: open cells joined edge to edge, stopping at hull, doors and barriers."""
    seen, queue = {start}, [start]
    while queue:
        x, z = queue.pop()
        for nxt in ((x + 1, z), (x - 1, z), (x, z + 1), (x, z - 1)):
            if nxt in seen or not (0 <= nxt[0] < view.w and 0 <= nxt[1] < view.h):
                continue
            if view.solid(nxt) or view.door(nxt):
                continue
            seen.add(nxt)
            queue.append(nxt)
    return seen


def orbital_checks(view):
    """What an orbital layout owes: deck to board from, and compartments that hold air."""
    out = []
    for edge in view.edges:
        ring = view.edge_cells(edge)
        landing = [c for c in ring if view.standable(c)]
        if len(landing) < 6:
            out.append(f"{edge} edge: only {len(landing)} deck cells to board from; the committed stations give 6 or more")
    if view.doc.get("foundations") is None or len(view.doc["foundations"]) != len(view.doc["terrain"]):
        out.append("every deck cell needs substructure under it")
    pumps = [(t["x"], t["z"]) for t in view.doc["things"] if t["def"] == "OxygenPump"]
    aired = set()
    for pump in pumps:
        room = room_of(view, pump)
        leak = sorted(c for c in room if c not in view.roof or c not in view.terrain)
        if leak:
            out.append(f"oxygen pump at {pump}: its compartment is open to space at {leak[0]}")
        aired |= room
    # A roofed cell is meant to be indoors: its compartment has to be closed too, pump or no pump.
    checked = set(aired)
    dry = 0
    for cell in sorted(view.roof):
        if cell in checked or view.solid(cell) or view.door(cell) or cell not in view.terrain:
            continue
        room = room_of(view, cell)
        checked |= room
        leak = sorted(c for c in room if c not in view.roof or c not in view.terrain)
        if leak:
            out.append(f"the roofed compartment at {cell} is open to space at {leak[0]}")
        else:
            dry += 1
    if not pumps:
        out.append("no oxygen pump")
    # Half of the defending squad wears no vacsuit, so every post has to be in pumped air.
    for cell in view.defender_cells:
        if cell not in aired:
            out.append(f"defender cell {cell} is not in a compartment with an oxygen pump")
    # Boarders should be able to walk in: across deck and through vac barriers, without breaking a door.
    seen = {c for c in view.edge_cells() if view.walkable(c)}
    queue = list(seen)
    while queue:
        x, z = queue.pop()
        for nxt in ((x + 1, z), (x - 1, z), (x, z + 1), (x, z - 1)):
            if nxt in seen or not view.walkable(nxt) or {"Door", "Autodoor"} & set(view.defs_at(nxt)):
                continue
            seen.add(nxt)
            queue.append(nxt)
    if not any(cell in seen for cell in view.defender_cells):
        out.append("no defender post can be reached without breaking a door: put a vac barrier on the way in")
    if len(view.defender_cells) < 7:
        out.append(f"only {len(view.defender_cells)} defender cells")
    return out, f"{len(pumps)} pumps, {dry} sealed compartments without one"


def build(name):
    directory, module, arguments = LAYOUTS[name]
    return importlib.import_module(f"tools.maps.authored.{module}").build(**arguments)


def findings(builder):
    """A layout's problems, and the notes that go on its summary line."""
    view = MapView(builder.doc())
    problems, power = power_checks(view)
    notes = [power]
    if builder.in_vacuum:
        more, air = orbital_checks(view)
        notes.append(air)
    else:
        more = ground_checks(view)
    return view.problems() + more + problems, notes


def report(name, builder, quiet=False):
    """Prints a layout's summary, drawing and problems; returns the number of problems."""
    view = MapView(builder.doc())
    stats = view.stats()
    problems, notes = findings(builder)
    print(f"{name}  {stats['size']}  things={stats['things']}  roofed={stats['roofed']}  "
          f"floored={stats['floored']}  " + "  ".join(notes))
    if not quiet:
        print(view.ascii())
    for problem in problems:
        print("  ! " + problem)
    return len(problems)


def main(argv=None):
    parser = argparse.ArgumentParser(description="Build, check and draw the authored corpus layouts.")
    parser.add_argument("names", nargs="*", choices=[[], *LAYOUTS], default=[], metavar="name")
    parser.add_argument("--write", action="store_true", help="write each layout to its directory under data/maps")
    parser.add_argument("--also", type=Path, help="a second directory to write each ground layout to")
    parser.add_argument("--quiet", action="store_true", help="skip the drawing")
    args = parser.parse_args(argv)
    failed = 0
    for name in args.names or list(LAYOUTS):
        builder = build(name)
        failed += report(name, builder, args.quiet)
        text = builder.text()
        if args.write:
            directory = REPO_ROOT / "data" / "maps" / LAYOUTS[name][0]
            directory.mkdir(parents=True, exist_ok=True)
            (directory / f"{name}.json").write_text(text, encoding="utf-8")
        if args.also is not None and LAYOUTS[name][0] in ("train", "eval"):
            (args.also / f"{name}.json").write_text(text, encoding="utf-8")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
