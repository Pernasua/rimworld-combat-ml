"""Reads a Real Ruins snapshot (`.bp`, gzip-compressed XML, or its unpacked
`.bp.xml`) into a SourceLayout.

Real Ruins (RealRuins.SnapshotGenerator writes, RealRuins.BlueprintLoader reads):

    <snapshot version x z width height biomeDef mapSize inGameYear>
      <world .../>
      <cell x z> <terrain def/> <roof/> <item def stuffDef stackCount rot actsAsWall isDoor>...</item> </cell>
    </snapshot>

Cell coordinates are offsets from the saved rect's minimum corner, z north. A
thing is written once, in the cell of its Position, with its Rotation as a byte;
items nested in an item are its contents, not things on the map. A roof is
written without its def, and BlueprintLoader restores RoofConstructed. Hit points
are not saved (the mod randomizes them on spawn), so the converter writes full
hit points.

BlueprintLoader's own replacements apply: CollapsedRocks becomes a granite wall
(ItemTile.WallReplacementItemTile), a MinifiedThing without contents is
dropped, and a thing whose def is missing becomes a Door when its tile says
isDoor or a Wall when it acts as a wall (the actsAsWall attribute, a
single-stack def named like a wall, a Cooler or a Vent), which the converter
expresses as the thing's hint for the mapping tables' "roles".
"""

import gzip
from pathlib import Path

from tools.defs import xmldoc
from tools.maps.layout import BlueprintError, SourceLayout, SourceThing

FORMAT = "real-ruins-snapshot"
_GZIP_MAGIC = b"\x1f\x8b"


def is_gzip(data):
    return data[:2] == _GZIP_MAGIC


def read_snapshot(path, data):
    if is_gzip(data):
        try:
            data = gzip.decompress(data)
        except (OSError, EOFError) as error:
            raise BlueprintError(f"{path}: not a readable gzip file: {error}") from None
    root = xmldoc.parse(data, path)
    if root is None or root.name != "snapshot":
        raise BlueprintError(f"{path}: not a Real Ruins snapshot (no <snapshot> root)")
    return root


def _int_attr(element, name, where):
    try:
        return int(element.attrs[name])
    except KeyError:
        raise BlueprintError(f"{where}: <{element.name}> has no {name} attribute") from None
    except ValueError:
        raise BlueprintError(f"{where}: <{element.name}> {name}={element.attrs[name]!r} is not an int") from None


def place_snapshot(root, path):
    where = str(path)
    width = _int_attr(root, "width", where)
    height = _int_attr(root, "height", where)
    layout = SourceLayout(name=Path(path).name.split(".")[0], format=FORMAT,
                          declared_rect=(0, 0, width - 1, height - 1) if width > 0 and height > 0 else None)
    for cell_index, cell in enumerate(e for e in root.elements() if e.name == "cell"):
        x = _int_attr(cell, "x", where)
        z = _int_attr(cell, "z", where)
        for element in cell.elements():
            origin = f"snapshot cell[{cell_index}] ({x}, {z})"
            if element.name == "terrain":
                if "def" not in element.attrs:
                    raise BlueprintError(f"{where}: {origin}: <terrain> has no def")
                layout.terrain[(x, z)] = element.attrs["def"]
            elif element.name == "roof":
                layout.roofs[(x, z)] = "RoofConstructed"
            elif element.name == "item":
                _item(element, (x, z), origin, layout, where)
    return layout


def _item(element, cell, origin, layout, where):
    name = element.attrs.get("def")
    if name is None:
        raise BlueprintError(f"{where}: {origin}: <item> has no def")
    origin = f"{origin} {name}"
    if name.lower() in ("corpse", "pawn"):
        layout.notes.append((origin, "a corpse or pawn: pawns come from the scenario's teams"))
        return
    contents = [e for e in element.elements() if e.name == "item"]
    if contents:
        layout.notes.append((origin, f"{len(contents)} held item(s) are contents, not things on the map"))
    if name == "MinifiedThing" and not contents:
        layout.notes.append((origin, "an empty MinifiedThing, which BlueprintLoader drops"))
        return
    stuff = element.attrs.get("stuffDef")
    stack = _int_attr(element, "stackCount", where) if "stackCount" in element.attrs else 1
    if name == "CollapsedRocks":
        name, stuff = "Wall", "BlocksGranite"
    hint = None
    if element.attrs.get("isDoor") == "1":
        hint = "door"
    elif (element.attrs.get("actsAsWall") is not None or (stack <= 1 and "wall" in name.lower())
          or name in ("Cooler", "Vent")):
        hint = "wall"
    rot = _int_attr(element, "rot", where) % 4 if "rot" in element.attrs else 0
    layout.things.append(SourceThing(def_name=name, stuff=stuff, cell=cell, rot=rot, origin=origin, hint=hint))
