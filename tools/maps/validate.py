"""Checks an rwsim-map-1 document the way the C++ loader does, and writes one.

validate_map mirrors rwsim::scenario::map_plan_from_json and validate_map_plan
(sim/scenario/src/map_file.cpp; docs/scenario.md): the members, the def and stuff
names against the pack, categories, stuff rules, facings, compatible
footprints inside the map, the per-thing state and the zones. The C++ loader
stays the canonical reader; this check lets the converter fail before it writes.
An outfit stand's contents are checked for their defs and stuff; the rules
that read the stand's storage settings and the apparel layers
(validate_outfit_stands) are the C++ loader's.
"""

import argparse
import json
import re
from pathlib import Path

from tools.maps.catalog import DEFAULT_PACK, ROT_NAMES, CatalogError, DefCatalog, shares_conduit_cell
from tools.maps.layout import BlueprintError, occupied_rect, rect_cells

MAP_FORMAT = "rwsim-map-1"
_TOP_KEYS = ("format", "name", "source", "width", "height", "in_vacuum", "default_terrain",
             "terrain", "foundations", "roofs", "things", "zones")
_THING_KEYS = ("def", "stuff", "x", "z", "rot", "faction", "hp_ratio", "power_on", "fuel_ratio", "ammo_ratio",
               "open", "hold_open", "value_tag", "contents", "storage_allow")
_OUTFIT_STAND_CLASSES = ("Building_OutfitStand", "Building_KidOutfitStand")
_CELL_KEYS = ("x", "z", "def")
_ZONE_KEYS = ("defender_cells", "attacker_edges", "colony_center")
OWNERS = ("defender", "attacker", "neutral")
_TAG = re.compile(r"[a-z0-9_]+")


def _is_int(value):
    return isinstance(value, int) and not isinstance(value, bool)


def _is_number(value):
    return isinstance(value, (int, float)) and not isinstance(value, bool)


class _Problems:
    def __init__(self, name):
        self.name = name
        self.lines = []

    def add(self, line):
        self.lines.append(line)

    def raise_if_any(self):
        if self.lines:
            shown = self.lines[:20]
            more = f"\n  ... and {len(self.lines) - 20} more" if len(self.lines) > 20 else ""
            raise BlueprintError(f"{MAP_FORMAT} map {self.name!r} is invalid:\n  " + "\n  ".join(shown) + more)


def validate_map(doc, catalog):
    """Raises BlueprintError listing every rule the document breaks."""
    problems = _Problems(doc.get("name") if isinstance(doc, dict) else None)
    if not isinstance(doc, dict):
        raise BlueprintError(f"{MAP_FORMAT}: the document is not a JSON object")
    for key in doc:
        if key not in _TOP_KEYS:
            problems.add(f"unknown member {key!r}")
    if doc.get("format") != MAP_FORMAT:
        problems.add(f"format: expected {MAP_FORMAT!r}")
    for key in ("name", "source"):
        if not isinstance(doc.get(key), str):
            problems.add(f"{key}: a string is required")
    width, height = doc.get("width"), doc.get("height")
    if not (_is_int(width) and _is_int(height) and width > 0 and height > 0):
        problems.add("width and height: positive integers are required")
        problems.raise_if_any()

    def in_bounds(x, z):
        return 0 <= x < width and 0 <= z < height

    if "in_vacuum" in doc and not isinstance(doc["in_vacuum"], bool):
        problems.add("in_vacuum: expected a boolean")
    default_terrain = doc.get("default_terrain", "Soil")
    if not catalog.is_terrain(default_terrain):
        problems.add(f"default_terrain: unknown TerrainDef {default_terrain!r}")
    elif catalog.terrain_unsupported(default_terrain):
        problems.add(f"default_terrain: {default_terrain} is temporary, which the sim cannot set")
    _check_cells(doc.get("terrain", []), "terrain", in_bounds, problems,
                 lambda name: _terrain_problem(catalog, name))
    _check_cells(doc.get("foundations", []), "foundations", in_bounds, problems,
                 lambda name: _terrain_problem(catalog, name, foundation=True))
    _check_cells(doc.get("roofs", []), "roofs", in_bounds, problems,
                 lambda name: None if name in catalog.roofs else f"unknown RoofDef {name!r}")

    occupant = {}
    things = doc.get("things", [])
    if not isinstance(things, list):
        problems.add("things: a list is required")
        things = []
    for index, thing in enumerate(things):
        _check_thing(thing, index, catalog, in_bounds, occupant, problems)

    zones = doc.get("zones")
    if zones is not None:
        _check_zones(zones, in_bounds, problems)
    problems.raise_if_any()


def _terrain_problem(catalog, name, foundation=False):
    if not catalog.is_terrain(name):
        return f"unknown TerrainDef {name!r}"
    if catalog.terrain_unsupported(name):
        return f"{name} is temporary, which the sim cannot set"
    if foundation and not catalog.is_foundation(name):
        return f"{name} is not a foundation"
    return None


def _check_cells(entries, key, in_bounds, problems, def_problem):
    if not isinstance(entries, list):
        problems.add(f"{key}: a list is required")
        return
    seen = set()
    for index, entry in enumerate(entries):
        where = f"{key}[{index}]"
        if not isinstance(entry, dict) or any(k not in _CELL_KEYS for k in entry) or \
                not all(k in entry for k in _CELL_KEYS):
            problems.add(f"{where}: expected {{x, z, def}}")
            continue
        x, z = entry["x"], entry["z"]
        if not (_is_int(x) and _is_int(z) and in_bounds(x, z)):
            problems.add(f"{where}: the cell ({x}, {z}) is off the map")
            continue
        if (x, z) in seen:
            problems.add(f"{where}: the cell ({x}, {z}) is listed twice")
        seen.add((x, z))
        problem = def_problem(entry["def"]) if isinstance(entry["def"], str) else "def: a string is required"
        if problem is not None:
            problems.add(f"{where}: {problem}")


def _check_thing(thing, index, catalog, in_bounds, occupant, problems):
    if not isinstance(thing, dict):
        problems.add(f"things[{index}]: an object is required")
        return
    name = thing.get("def")
    where = f"things[{index}] ({name} at ({thing.get('x')}, {thing.get('z')}))"
    for key in thing:
        if key not in _THING_KEYS:
            problems.add(f"{where}: unknown member {key!r}")
    info = catalog.thing(name) if isinstance(name, str) else None
    if info is None:
        problems.add(f"{where}: unknown ThingDef {name!r}")
        return
    if info.category not in ("Building", "Plant", "Item"):
        problems.add(f"{where}: only buildings, plants and items belong to a map")
    stuff_name = thing.get("stuff")
    if info.made_from_stuff:
        stuff = catalog.thing(stuff_name) if isinstance(stuff_name, str) else None
        if stuff_name is None:
            problems.add(f"{where}: {name} is made from stuff and needs one")
        elif stuff is None:
            problems.add(f"{where}: unknown ThingDef {stuff_name!r} as stuff")
        elif not catalog.can_make(stuff, info):
            problems.add(f"{where}: {stuff_name} cannot make {name}")
    elif stuff_name is not None:
        problems.add(f"{where}: {name} is not made from stuff")
    if not (_is_int(thing.get("x")) and _is_int(thing.get("z"))):
        problems.add(f"{where}: x and z: integers are required")
        return
    rot_name = thing.get("rot", "north")
    if rot_name not in ROT_NAMES:
        problems.add(f"{where}: rot: expected north, east, south or west")
        return
    rot = ROT_NAMES.index(rot_name)
    if info.keeps_placing_rot and rot != info.default_placing_rot:
        problems.add(f"{where}: {name} cannot rotate and must face {ROT_NAMES[info.default_placing_rot]}")
    if thing.get("faction") not in OWNERS:
        problems.add(f"{where}: faction: expected defender, attacker or neutral")
    rect = occupied_rect((thing["x"], thing["z"]), rot, info.size)
    if not (in_bounds(rect[0], rect[1]) and in_bounds(rect[2], rect[3])):
        problems.add(f"{where}: the footprint leaves the map")
    else:
        for cell in rect_cells(rect):
            here = occupant.setdefault(cell, [])
            for other, desc in here:
                if not shares_conduit_cell(info, other):
                    problems.add(f"{where} overlaps {desc} at {cell}")
            here.append((info, where))
    if "hp_ratio" in thing:
        ratio = thing["hp_ratio"]
        if not (info.use_hit_points and _is_number(ratio) and 0 < ratio <= 1):
            problems.add(f"{where}: hp_ratio needs a def with hit points and a value in (0, 1]")
    if "power_on" in thing and not (info.has_power_trader and isinstance(thing["power_on"], bool)):
        problems.add(f"{where}: power_on needs a def with a CompPowerTrader and a bool")
    if "fuel_ratio" in thing:
        ratio = thing["fuel_ratio"]
        if not ((info.is_refuelable or catalog.turret_gun_uses_ammo(info)) and _is_number(ratio) and 0 <= ratio <= 1):
            problems.add(f"{where}: fuel_ratio needs a refuelable def or a CE ammo turret and a value in [0, 1]")
    if "ammo_ratio" in thing:
        ratio = thing["ammo_ratio"]
        if not (catalog.turret_gun_uses_ammo(info) and _is_number(ratio) and 0 <= ratio <= 1):
            problems.add(f"{where}: ammo_ratio needs a turret whose gun has a CompAmmoUser and a value in [0, 1]")
    for key in ("open", "hold_open"):
        if key in thing and not (info.is_door and isinstance(thing[key], bool)):
            problems.add(f"{where}: {key} needs a door and a bool")
    if "value_tag" in thing:
        tag = thing["value_tag"]
        if not (isinstance(tag, str) and _TAG.fullmatch(tag)):
            problems.add(f"{where}: a value tag is lowercase letters, digits and underscores")
    if ("contents" in thing or "storage_allow" in thing) and info.thing_class not in _OUTFIT_STAND_CLASSES:
        problems.add(f"{where}: contents and storage_allow need an outfit stand")
    allow = thing.get("storage_allow", [])
    if not (isinstance(allow, list) and all(isinstance(name, str) for name in allow)):
        problems.add(f"{where}: storage_allow: a list of ThingCategoryDef names is required")
    contents = thing.get("contents", [])
    if not isinstance(contents, list):
        problems.add(f"{where}: contents: a list is required")
        contents = []
    for number, held in enumerate(contents):
        at = f"{where} contents[{number}]"
        if not (isinstance(held, dict) and set(held) <= {"def", "stuff"} and isinstance(held.get("def"), str)):
            problems.add(f"{at}: expected {{def, stuff}}")
            continue
        held_info = catalog.thing(held["def"])
        if held_info is None or held_info.category != "Item":
            problems.add(f"{at}: {held['def']!r} is no item ThingDef")
            continue
        held_stuff = held.get("stuff")
        if held_info.made_from_stuff:
            stuff = catalog.thing(held_stuff) if isinstance(held_stuff, str) else None
            if stuff is None or not catalog.can_make(stuff, held_info):
                problems.add(f"{at}: {held['def']} needs a stuff that can make it")
        elif held_stuff is not None:
            problems.add(f"{at}: {held['def']} is not made from stuff")


def _check_zones(zones, in_bounds, problems):
    if not isinstance(zones, dict):
        problems.add("zones: an object is required")
        return
    for key in zones:
        if key not in _ZONE_KEYS:
            problems.add(f"zones: unknown member {key!r}")

    def cell_ok(cell):
        return isinstance(cell, dict) and set(cell) == {"x", "z"} and _is_int(cell["x"]) and \
            _is_int(cell["z"]) and in_bounds(cell["x"], cell["z"])

    for index, cell in enumerate(zones.get("defender_cells", [])):
        if not cell_ok(cell):
            problems.add(f"zones.defender_cells[{index}]: a cell {{x, z}} on the map is required")
    if "attacker_edges" in zones:
        edges = zones["attacker_edges"]
        if not isinstance(edges, list) or not edges:
            problems.add("zones.attacker_edges: list at least one edge, or leave attacker_edges out for all four")
        else:
            if any(edge not in ROT_NAMES for edge in edges):
                problems.add("zones.attacker_edges: the edges are north, east, south and west")
            if len(set(map(str, edges))) != len(edges):
                problems.add("zones.attacker_edges: an attacker edge is listed twice")
    if "colony_center" in zones and not cell_ok(zones["colony_center"]):
        problems.add("zones.colony_center: a cell {x, z} on the map is required")


def write_map(doc):
    """The document as text: one member per line and one list entry per line, members in the
    order the C++ writer (map_plan_to_json) uses, as data/maps/sample_base.json is laid out."""
    lines = ["{"]
    members = [key for key in _TOP_KEYS if key in doc]
    for position, key in enumerate(members):
        comma = "," if position < len(members) - 1 else ""
        value = doc[key]
        if key in ("terrain", "foundations", "roofs", "things") and value:
            lines.append(f'  "{key}": [')
            for i, entry in enumerate(value):
                lines.append(f"    {json.dumps(entry, ensure_ascii=False)}" + ("," if i < len(value) - 1 else ""))
            lines.append(f"  ]{comma}")
        elif key == "zones":
            lines.append('  "zones": {')
            zone_keys = [k for k in _ZONE_KEYS if k in value]
            for i, zone in enumerate(zone_keys):
                lines.append(f'    "{zone}": {json.dumps(value[zone])}' + ("," if i < len(zone_keys) - 1 else ""))
            lines.append(f"  }}{comma}")
        else:
            lines.append(f'  "{key}": {json.dumps(value, ensure_ascii=False)}{comma}')
    lines.append("}")
    return "\n".join(lines) + "\n"


def main(argv=None):
    parser = argparse.ArgumentParser(description="Validate rwsim-map-1 blueprints.")
    parser.add_argument("maps", nargs="+", type=Path)
    parser.add_argument("--pack", type=Path, default=DEFAULT_PACK)
    args = parser.parse_args(argv)
    try:
        catalog = DefCatalog.load(args.pack)
        for path in args.maps:
            validate_map(json.loads(path.read_text(encoding="utf-8")), catalog)
    except (OSError, ValueError, CatalogError, BlueprintError) as error:
        parser.exit(1, f"validate: {error}\n")
    print(f"validated {len(args.maps)} blueprints")


if __name__ == "__main__":
    main()
