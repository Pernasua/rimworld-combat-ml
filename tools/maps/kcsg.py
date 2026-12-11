"""Reads Vanilla Expanded Framework KCSG StructureLayoutDef XML into a SourceLayout.

KCSG (KCSG.StructureLayoutDef, KCSG.SymbolDef, KCSG.LayoutUtils in
VanillaExpandedFramework, the format of Vanilla Base Generation Expanded and the
other VE structure packs) stores a layout as symbol grids:

- `layouts` holds one or more layers, each a list of rows; a row splits on ','
  and '.' is an empty cell. The layer's first row is the south row (z = 0) and
  a row's first symbol the west column (x = 0); the width is the first row's
  symbol count and the height the first layer's row count
  (StructureLayoutDef.ResolveLayouts). LayoutUtils.Generate spawns layer by
  layer, row by row from the south, west to east, each thing at its cell
  (its Position) with GenSpawn.Spawn and the symbol's rotation;
- `terrainGrid` rows name TerrainDefs ('.' none); `roofGrid` rows hold 1
  (RoofConstructed), 2 (RoofRockThin), 3 (RoofRockThick), or 0 and '.' for no
  roof on a fresh map;
- a symbol is a KCSG.SymbolDef of that defName, else one VEF generates at
  startup for each Core and DLC def (StartupActions.CreateSymbols in VEF 1.6:
  `Thing` and `Thing_Stuff`, and PawnKindDef names); a name holding _North,
  _East, _South or _West (tested in that order) is the symbol without it at
  that rotation (StructureLayoutDef.HotGenerateRotationSymbols). The 1.5
  generator's `Thing_Stuff_Rotation` names resolve the same way.

The converter places the layout unrotated with its first cell at the origin.
"""

from pathlib import Path

from tools.defs import xmldoc
from tools.maps.catalog import parse_rot
from tools.maps.layout import BlueprintError, SourceLayout, SourceThing

FORMAT = "kcsg-structure-layout"
LAYOUT_TAGS = ("KCSG.StructureLayoutDef", "StructureLayoutDef")
SYMBOL_TAGS = ("KCSG.SymbolDef", "SymbolDef")
ROOFS = {"1": "RoofConstructed", "2": "RoofRockThin", "3": "RoofRockThick"}
_ROTATION_SUFFIXES = (("_North", 0), ("_East", 1), ("_South", 2), ("_West", 3))
# Grids the sim has no use for, noted when present: foundation, under and temporary terrain
# (validate_map_plan refuses foundations and temporary terrain).
_SKIPPED_GRIDS = ("foundationGrid", "underGrid", "tempGrid")


def _text(element):
    return element.inner_text().strip()


def _rows(element, where):
    rows = []
    for item in element.elements():
        if item.name != "li":
            raise BlueprintError(f"{where}: expected <li> rows in <{element.name}>, found <{item.name}>")
        rows.append(item.inner_text())
    return rows


class Symbol:
    """A resolved KCSG symbol: a thing with its stuff and rotation, or a pawn."""

    def __init__(self, thing=None, stuff=None, rotation=0, pawn=None, fuel_ratio=None, in_faction=True,
                 replacement=None):
        self.thing = thing
        self.stuff = stuff
        self.rotation = rotation
        self.pawn = pawn
        self.fuel_ratio = fuel_ratio
        self.in_faction = in_faction
        self.replacement = replacement


class Layout:
    """One StructureLayoutDef as written."""

    def __init__(self, element, path):
        name_element = element.first_element("defName")
        if name_element is None:
            raise BlueprintError(f"{path}: a StructureLayoutDef without a defName")
        self.name = _text(name_element)
        self.path = path
        where = f"{path}: StructureLayoutDef {self.name}"
        self.where = where
        if "ParentName" in element.attrs:
            raise BlueprintError(f"{where}: XML inheritance (ParentName) is not supported")
        layers = element.first_element("layouts")
        if layers is None or not layers.elements():
            raise BlueprintError(f"{where}: no <layouts>")
        self.layers = []
        for layer in layers.elements():
            if layer.name != "li":
                raise BlueprintError(f"{where}: expected <li> layers in <layouts>, found <{layer.name}>")
            self.layers.append(_rows(layer, where))
        if not self.layers[0]:
            raise BlueprintError(f"{where}: the first layer has no rows")
        self.width = len(self.layers[0][0].split(","))
        self.height = len(self.layers[0])
        grid = element.first_element("terrainGrid")
        self.terrain = _rows(grid, where) if grid is not None else []
        grid = element.first_element("roofGrid")
        self.roofs = _rows(grid, where) if grid is not None else []
        self.skipped_grids = [name for name in _SKIPPED_GRIDS
                              if element.first_element(name) is not None and element.first_element(name).elements()]

    def cells(self, rows):
        """(x, z, symbol) for each cell of a grid within the layout's size, south row first."""
        for z in range(min(self.height, len(rows))):
            symbols = rows[z].split(",")
            for x in range(min(self.width, len(symbols))):
                yield x, z, symbols[x]


class SymbolDefs:
    """KCSG.SymbolDef entries by defName."""

    _FIELDS = ("thing", "stuff", "rotation", "replacementDef", "pawnKindDef", "fuelPercent", "spawnPartOfFaction")

    def __init__(self):
        self.entries = {}

    def add(self, element, path):
        name_element = element.first_element("defName")
        if name_element is None:
            raise BlueprintError(f"{path}: a SymbolDef without a defName")
        name = _text(name_element)
        if "ParentName" in element.attrs:
            raise BlueprintError(f"{path}: SymbolDef {name}: XML inheritance (ParentName) is not supported")
        fields = {}
        for child in element.elements():
            if child.name in self._FIELDS:
                fields[child.name] = _text(child)
        self.entries[name] = (fields, f"{path}: SymbolDef {name}")


def read_layouts(paths):
    """The StructureLayoutDefs and SymbolDefs of the files."""
    layouts = {}
    symbols = SymbolDefs()
    for path in paths:
        root = xmldoc.parse(Path(path).read_bytes(), path)
        if root is None:
            continue
        for element in root.elements():
            if element.name in LAYOUT_TAGS:
                layout = Layout(element, path)
                if layout.name in layouts:
                    raise BlueprintError(f"{path}: StructureLayoutDef {layout.name} is defined twice")
                layouts[layout.name] = layout
            elif element.name in SYMBOL_TAGS:
                symbols.add(element, path)
    return layouts, symbols


def choose_layout(layouts, input_path, def_name):
    if def_name is not None:
        if def_name not in layouts:
            raise BlueprintError(f"{input_path}: no StructureLayoutDef named {def_name}")
        return layouts[def_name]
    in_input = [layout for layout in layouts.values() if layout.path == input_path]
    if len(in_input) == 1:
        return in_input[0]
    if not in_input:
        raise BlueprintError(f"{input_path}: no StructureLayoutDef to convert")
    names = ", ".join(layout.name for layout in in_input)
    raise BlueprintError(f"{input_path}: several StructureLayoutDefs ({names}); choose one with --def")


class SymbolResolver:
    """Turns grid symbols into Symbols. names is the converter's view of the defs:
    thing_known(name, patterns), stuff_known(name) and pawn_kind(name)."""

    def __init__(self, symbol_defs, names):
        self.symbol_defs = symbol_defs
        self.names = names
        self.cache = {}

    def resolve(self, symbol):
        if symbol not in self.cache:
            self.cache[symbol] = self._resolve(symbol)
        return self.cache[symbol]

    def _resolve(self, symbol):
        if symbol in self.symbol_defs.entries:
            return self._from_def(symbol)
        for suffix, rot in _ROTATION_SUFFIXES:
            if suffix in symbol:
                base = self._base(symbol.replace(suffix, ""))
                # HotGenerateRotationSymbols copies the thing, stuff and fuel, not the pawn fields.
                return Symbol(thing=base.thing, stuff=base.stuff, rotation=rot, fuel_ratio=base.fuel_ratio,
                              replacement=base.replacement)
        return self._generated(symbol)

    def _base(self, name):
        if name in self.symbol_defs.entries:
            return self._from_def(name)
        return self._generated(name)

    def _from_def(self, name):
        fields, where = self.symbol_defs.entries[name]
        try:
            rotation = parse_rot(fields.get("rotation", "North"))
        except ValueError:
            raise BlueprintError(f"{where}: unknown rotation {fields['rotation']!r}") from None
        fuel = fields.get("fuelPercent")
        try:
            fuel_ratio = None if fuel is None else float(fuel)
        except ValueError:
            raise BlueprintError(f"{where}: not a fuelPercent: {fuel!r}") from None
        in_faction = fields.get("spawnPartOfFaction", "true").lower() != "false"
        if "pawnKindDef" in fields:
            return Symbol(pawn=fields["pawnKindDef"])
        thing = fields.get("thing")
        # SymbolDef.ResolveReferences: replacementDef stands in when the thing is not loaded.
        replacement = fields.get("replacementDef")
        if thing is not None and not self.names.thing_known(thing, True) and replacement is not None:
            thing = replacement
        return Symbol(thing=thing, stuff=fields.get("stuff"), rotation=rotation, fuel_ratio=fuel_ratio,
                      in_faction=in_faction)

    def _generated(self, name):
        """A symbol VEF generates for a def: the def itself, a def and a stuff joined by '_', or a
        PawnKindDef (and its "Corpse_" twin). Names the pack or a table lists exactly come first;
        then the tables' patterns, tried on the def part of a def and stuff pair before the whole
        name, so a modded "ModWall_Steel" keeps its steel."""
        if self.names.thing_known(name, False):
            return Symbol(thing=name)
        pair = self._split(name, False)
        if pair is not None:
            return pair
        kind = name[len("Corpse_"):] if name.startswith("Corpse_") else name
        if self.names.pawn_kind(kind):
            return Symbol(pawn=kind)
        pair = self._split(name, True)
        if pair is not None:
            return pair
        return Symbol(thing=name)

    def _split(self, name, patterns):
        """The def and stuff a "Thing_Stuff" name joins, trying the shortest stuff first."""
        parts = name.split("_")
        for split in range(len(parts) - 1, 0, -1):
            thing, stuff = "_".join(parts[:split]), "_".join(parts[split:])
            if self.names.stuff_known(stuff) and self.names.thing_known(thing, patterns):
                return Symbol(thing=thing, stuff=stuff)
        return None


def place_layout(layout, symbol_defs, names):
    """The SourceLayout of the StructureLayoutDef spawned unrotated with its first cell at (0, 0)."""
    result = SourceLayout(name=layout.name, format=FORMAT, declared_rect=(0, 0, layout.width - 1, layout.height - 1))
    resolver = SymbolResolver(symbol_defs, names)
    for index, rows in enumerate(layout.layers):
        for x, z, name in layout.cells(rows):
            if name == ".":
                continue
            origin = f"StructureLayoutDef {layout.name} layouts[{index}] ({x}, {z}) {name}"
            symbol = resolver.resolve(name)
            if symbol.pawn is not None:
                result.notes.append((origin, f"pawn kind {symbol.pawn}: pawns come from the scenario's teams"))
                continue
            if symbol.thing is None:
                result.notes.append((origin, "the symbol names no thing, so KCSG spawns nothing"))
                continue
            # LayoutUtils.Generate refuels every refuelable building to its symbol's fuelPercent, full when unset.
            result.things.append(SourceThing(
                def_name=symbol.thing, stuff=symbol.stuff, cell=(x, z), rot=symbol.rotation, origin=origin,
                owner=None if symbol.in_faction else "neutral",
                fuel_ratio=1.0 if symbol.fuel_ratio is None else symbol.fuel_ratio))
    for x, z, name in layout.cells(layout.terrain):
        if name != ".":
            result.terrain[(x, z)] = name
    for x, z, value in layout.cells(layout.roofs):
        if value in ROOFS:
            result.roofs[(x, z)] = ROOFS[value]
    for grid in layout.skipped_grids:
        result.notes.append((f"StructureLayoutDef {layout.name} {grid}",
                             "foundation, under and temporary terrain grids are left out: the sim cannot set them"))
    return result
