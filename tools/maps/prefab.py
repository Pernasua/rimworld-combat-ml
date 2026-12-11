"""Reads RimWorld 1.6 PrefabDef XML (RimWorld.PrefabDef) into a SourceLayout.

The placement is RimWorld.PrefabUtility.SpawnPrefab's, at rotation North with the
prefab's root (its bottom-left internal corner, PrefabUtility.GetRoot) at the
layout origin:

- terrain first (PrefabDef.GetTerrain), then the things that are not wall
  attachments (PrefabDef.GetThings: each entry's rects cell by cell, then its
  positions, else its single position), then the attachments, then each
  sub-prefab (PrefabDef.GetPrefabs) placed recursively;
- a thing's cell is the root plus its local cell turned by the prefab's
  rotation (GetAdjustedLocalPosition), moved by GenAdj.AdjustForRotation from
  its defaultPlacingRot when the def cannot rotate
  (GetAdjustedThingLocalPosition); its facing is the prefab's rotation turned
  by relativeRotation;
- a sub-prefab's position is its local cell turned and adjusted for the
  sub-prefab's size (GetAdjustedPrefabLocalPosition), its rotation the
  parent's turned by relativeRotation, and its own root follows from that
  position (GetRoot of GenAdj.OccupiedRect).

The element forms are those of the classes' LoadDataFromXmlCustom
(XmlHelper.ParseElements): a thing is `<DefName>fields</DefName>` or
`<li>DefName</li>`, a sub-prefab `<DefName>(x,y,z)</DefName>` or
`<DefName>fields</DefName>`, terrain `<DefName><rects>...</rects></DefName>`.
"""

from pathlib import Path

from tools.defs import xmldoc
from tools.maps.catalog import parse_int_vec2
from tools.maps.layout import (SPAWN_PREFAB, BlueprintError, SourceLayout, SourceThing, adjust_for_rotation,
                               occupied_rect, rect_cells, rotate_local, rotated)

FORMAT = "prefab-def"

# RotationDirection by name.
_DIRECTIONS = {"None": 0, "Clockwise": 1, "Opposite": 2, "Counterclockwise": 3}
# RotEnum flags by name.
_ROT_FLAGS = {"North": 1, "East": 2, "South": 4, "West": 8, "All": 15}
_THING_FIELDS = frozenset({"stuff", "colorDef", "color", "stackCountRange", "hp", "chance", "canOverrideData",
                           "quality", "position", "rects", "positions", "relativeRotation"})
_PREFAB_FIELDS = frozenset({"chance", "position", "positions", "relativeRotation"})
_TERRAIN_FIELDS = frozenset({"chance", "color", "rects"})
# PrefabUtility.CanSpawnPrefab gives up at this depth; SpawnPrefab has no limit, so a
# deeper (cyclic) nesting is an input error here.
_MAXIMUM_DEPTH = 15


def parse_int_vec3(text, where):
    """IntVec3.FromString: "(x,y,z)", y ignored on a map."""
    parts = text.strip().lstrip("(").rstrip(")").split(",")
    try:
        return int(parts[0]), int(parts[2])
    except (IndexError, ValueError):
        raise BlueprintError(f"{where}: not an IntVec3: {text!r}") from None


def parse_cell_rect(text, where):
    """CellRect.FromString: "(minX,minZ,maxX,maxZ)", inclusive."""
    parts = text.strip().lstrip("(").rstrip(")").split(",")
    try:
        min_x, min_z, max_x, max_z = (int(p) for p in parts)
    except ValueError:
        raise BlueprintError(f"{where}: not a CellRect: {text!r}") from None
    return min_x, min_z, max_x, max_z


def _text(element):
    return element.inner_text().strip()


def _list_items(element, where):
    items = element.elements()
    for item in items:
        if item.name != "li":
            raise BlueprintError(f"{where}: expected <li> items in <{element.name}>, found <{item.name}>")
    return [_text(item) for item in items]


class Prefab:
    """One PrefabDef as written."""

    def __init__(self, element, path):
        name_element = element.first_element("defName")
        if name_element is None:
            raise BlueprintError(f"{path}: a PrefabDef without a defName")
        self.name = _text(name_element)
        self.path = path
        self.where = f"PrefabDef {self.name}"
        if "ParentName" in element.attrs or "Abstract" in element.attrs:
            raise BlueprintError(f"{path}: {self.where}: XML inheritance (ParentName, Abstract) is not supported")
        self.size = (0, 0)
        self.rotations = 15
        self.things = []
        self.prefabs = []
        self.terrain = []
        for child in element.elements():
            if child.name == "size":
                try:
                    self.size = parse_int_vec2(_text(child))
                except ValueError:
                    raise BlueprintError(f"{path}: {self.where}: not an IntVec2 size: {_text(child)!r}") from None
            elif child.name == "rotations":
                flags = 0
                for part in _text(child).split(","):
                    if part.strip() not in _ROT_FLAGS:
                        raise BlueprintError(f"{path}: {self.where}: unknown rotation {part.strip()!r}")
                    flags |= _ROT_FLAGS[part.strip()]
                self.rotations = flags
            elif child.name == "things":
                self.things = [self._entry(e, i, _THING_FIELDS, "things") for i, e in enumerate(child.elements())]
            elif child.name == "prefabs":
                self.prefabs = [self._entry(e, i, _PREFAB_FIELDS, "prefabs", default_field="position")
                                for i, e in enumerate(child.elements())]
            elif child.name == "terrain":
                self.terrain = [self._entry(e, i, _TERRAIN_FIELDS, "terrain") for i, e in enumerate(child.elements())]
        if self.size[0] < 1 or self.size[1] < 1:
            raise BlueprintError(f"{path}: {self.where}: the size must be at least (1,1)")

    def _entry(self, element, index, fields, list_name, default_field=None):
        """XmlHelper.ParseElements: the def from the element's name (or an <li>'s text), then the fields."""
        where = f"{self.where} {list_name}[{index}]"
        entry = {"def": element.name, "where": where, "unknown": []}
        if element.name == "li":
            entry["def"] = _text(element)
            return entry
        children = element.elements()
        if default_field is not None and not children and _text(element):
            entry[default_field] = _text(element)
            return entry
        for child in children:
            if child.name not in fields:
                entry["unknown"].append(child.name)
            elif child.name in ("rects", "positions"):
                entry[child.name] = _list_items(child, f"{self.path}: {where}")
            else:
                entry[child.name] = _text(child)
        return entry


def read_prefabs(paths):
    """The PrefabDefs of the files, by name, in file order; a later file's def of the same name is an error."""
    prefabs = {}
    for path in paths:
        root = xmldoc.parse(Path(path).read_bytes(), path)
        if root is None:
            continue
        for element in root.elements():
            if element.name != "PrefabDef":
                continue
            prefab = Prefab(element, path)
            if prefab.name in prefabs:
                raise BlueprintError(f"{path}: PrefabDef {prefab.name} is defined twice")
            prefabs[prefab.name] = prefab
    return prefabs


def choose_prefab(prefabs, input_path, def_name):
    """The PrefabDef to convert: the one named, else the input file's only PrefabDef that no
    other PrefabDef of the file uses as a sub-prefab."""
    in_input = [p for p in prefabs.values() if p.path == input_path]
    if def_name is not None:
        if def_name not in prefabs:
            raise BlueprintError(f"{input_path}: no PrefabDef named {def_name}")
        return prefabs[def_name]
    used = {entry["def"] for p in in_input for entry in p.prefabs}
    roots = [p for p in in_input if p.name not in used]
    if len(roots) == 1:
        return roots[0]
    if not roots:
        raise BlueprintError(f"{input_path}: no PrefabDef to convert")
    names = ", ".join(p.name for p in roots)
    raise BlueprintError(f"{input_path}: several PrefabDefs could be the layout ({names}); choose one with --def")


def _validate_rotation(prefab, rot):
    """PrefabUtility.ValidateRotation. Its fallback loop casts 0..3 to RotEnum, and RotEnum 0
    is in every flag set, so a rotation the prefab does not allow becomes North."""
    return rot if prefab.rotations & (1 << rot) else 0


def _get_root(pos, size, rot):
    """PrefabUtility.GetRoot: the internal corner of the occupied rect the rotation starts from."""
    min_x, min_z, max_x, max_z = occupied_rect(pos, rot, size)
    return ((min_x, min_z), (min_x, max_z), (max_x, max_z), (max_x, min_z))[rot]


def _cells_of(entry, path):
    """PrefabDef.GetThings' cells for one entry: its rects' cells, then its positions, else its position."""
    cells = []
    for text in entry.get("rects", ()):
        cells.extend(rect_cells(parse_cell_rect(text, f"{path}: {entry['where']}")))
    for text in entry.get("positions", ()):
        cells.append(parse_int_vec3(text, f"{path}: {entry['where']}"))
    if not cells:
        cells.append(parse_int_vec3(entry["position"], f"{path}: {entry['where']}") if "position" in entry else (0, 0))
    return cells


def _chance(entry, path):
    try:
        return float(entry.get("chance", "1"))
    except ValueError:
        raise BlueprintError(f"{path}: {entry['where']}: not a chance: {entry['chance']!r}") from None


def _direction(entry, path):
    text = entry.get("relativeRotation", "None")
    if text not in _DIRECTIONS:
        raise BlueprintError(f"{path}: {entry['where']}: unknown relativeRotation {text!r}")
    return _DIRECTIONS[text]


def place_prefab(prefab, prefabs, def_info):
    """The SourceLayout of the prefab spawned at rotation North with its root at (0, 0).

    def_info(name) gives (size, rotatable, default_placing_rot, is_attachment) for a thing def,
    or None for a def the converter cannot resolve, which is placed as a 1 x 1 rotatable thing."""
    layout = SourceLayout(name=prefab.name, format=FORMAT,
                          declared_rect=(0, 0, prefab.size[0] - 1, prefab.size[1] - 1), spawn_rule=SPAWN_PREFAB)
    pos = ((prefab.size[0] - 1) // 2, (prefab.size[1] - 1) // 2)
    _spawn(prefab, pos, 0, prefabs, def_info, layout, [])
    return layout


def _spawn(prefab, pos, rot, prefabs, def_info, layout, chain):
    if prefab.name in chain or len(chain) >= _MAXIMUM_DEPTH:
        raise BlueprintError(f"{prefab.path}: sub-prefabs nest in a cycle or deeper than {_MAXIMUM_DEPTH}: "
                             + " > ".join(chain + [prefab.name]))
    chain = chain + [prefab.name]
    rot = _validate_rotation(prefab, rot)
    root = _get_root(pos, prefab.size, rot)
    for entry in prefab.things + prefab.prefabs + prefab.terrain:
        for name in entry["unknown"]:
            note = (entry["where"], f"field <{name}> is not a field of the game's class; ignored")
            if note not in layout.notes:
                layout.notes.append(note)
    for entry in prefab.terrain:
        if "rects" not in entry:
            continue
        for cell in _cells_of(entry, prefab.path):
            local = rotate_local(cell, rot)
            layout.terrain[(root[0] + local[0], root[1] + local[1])] = entry["def"]
    attachments = []
    for entry in prefab.things:
        info = def_info(entry["def"])
        target = attachments if info is not None and info[3] else None
        for cell in _cells_of(entry, prefab.path):
            thing = _thing(entry, cell, rot, root, info, prefab.path)
            if target is not None:
                target.append(thing)
            else:
                layout.things.append(thing)
    layout.things.extend(attachments)
    for entry in prefab.prefabs:
        sub = prefabs.get(entry["def"])
        if sub is None:
            raise BlueprintError(f"{prefab.path}: {entry['where']}: no PrefabDef named {entry['def']} "
                                 "(add its file with --library)")
        positions = [parse_int_vec3(t, f"{prefab.path}: {entry['where']}") for t in entry.get("positions", ())]
        if not positions:
            positions = [parse_int_vec3(entry["position"], f"{prefab.path}: {entry['where']}")
                         if "position" in entry else (0, 0)]
        sub_rot = rotated(rot, _direction(entry, prefab.path))
        chance = _chance(entry, prefab.path)
        first = len(layout.things)
        for cell in positions:
            local, _ = adjust_for_rotation(rotate_local(cell, rot), sub.size, 0, rot)
            _spawn(sub, (root[0] + local[0], root[1] + local[1]), sub_rot, prefabs, def_info, layout, chain)
        for thing in layout.things[first:]:
            thing.chance *= chance


def _thing(entry, cell, rot, root, info, path):
    local = rotate_local(cell, rot)
    if info is not None and not info[1]:
        local, _ = adjust_for_rotation(local, info[0], info[2], rot)
    hp = None
    if "hp" in entry:
        try:
            hp = int(entry["hp"])
        except ValueError:
            raise BlueprintError(f"{path}: {entry['where']}: not an int hp: {entry['hp']!r}") from None
        # PrefabUtility.SpawnThing sets HitPoints only for a positive hp.
        if hp <= 0:
            hp = None
    return SourceThing(def_name=entry["def"], stuff=entry.get("stuff"), cell=(root[0] + local[0], root[1] + local[1]),
                       rot=rotated(rot, _direction(entry, path)), hp=hp, chance=_chance(entry, path),
                       origin=f"{entry['where']} ({entry['def']})")
