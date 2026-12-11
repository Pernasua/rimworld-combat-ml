"""Interpret Planning Extended's marks as structures, indoor flooring and furnishings."""

from collections import Counter, deque

from tools.maps.catalog import parse_int_vec2
from tools.maps.layout import BlueprintError, SourceLayout, SourceThing, rect_cells

STRUCTURES = {"PlanWall": ("Wall", "BlocksGranite"), "PlanDoors": ("Door", "WoodLog")}
SHIP_STRUCTURES = {"PlanWall": ("GravshipHull", "Steel"), "PlanDoors": ("Door", "Steel")}
CARDINALS = ((1, 0), (0, 1), (-1, 0), (0, -1))

# Plans store paint colors, without a construction material. These choices use
# the color as a cue for the material of the floor or the kind of furnishing.
FLOORS = {
    "White": "TileMarble", "GrayLight": "Concrete", "Black": "TileGranite",
    "BrownWood": "WoodPlankFloor", "UmberBurnt": "WoodPlankFloor", "YellowPastel": "TileSandstone",
    "Steel": "MetalTile", "Scarlet": "Carpet_MindbendA", "Red": "Carpet_MindbendA",
    "IndigoLight": "Carpet_MindbendB", "BlueSky": "Carpet_MindbendB", "Blue": "Carpet_MindbendB",
    "GreenPine": "Carpet_MindbendC", "GreenForest": "Carpet_MindbendC", "Teal": "Carpet_MindbendC",
    "PurpleDeep": "Carpet_MindbendD", "Plum": "Carpet_MindbendD", "OrangePastel": "Carpet_MindbendE",
}
OBJECTS = {
    "GrayLight": ("ShelfSmall", "WoodLog"),
    "Black": ("Barricade", "WoodLog"),
    "BrownWood": ("EndTable", "WoodLog"),
    "BlueSky": ("DiningChair", "WoodLog"),
}


def _neighbors(cell):
    x, z = cell
    return ((x + dx, z + dz) for dx, dz in CARDINALS)


def _interior(marked, barriers):
    min_x, max_x = min(x for x, _ in marked) - 1, max(x for x, _ in marked) + 1
    min_z, max_z = min(z for _, z in marked) - 1, max(z for _, z in marked) + 1
    outside = {(min_x, min_z)}
    pending = deque(outside)
    while pending:
        for x, z in _neighbors(pending.popleft()):
            cell = x, z
            if (min_x <= x <= max_x and min_z <= z <= max_z and
                    cell not in barriers and cell not in outside):
                outside.add(cell)
                pending.append(cell)
    return set(rect_cells((min_x, min_z, max_x, max_z))) - outside - barriers


def place_plan(root, path, *, gravship=False):
    plan = root.first_element("planInfo")
    layers = plan.first_element("PlanLayout") if plan is not None else None
    cells = layers.first_element("cells") if layers is not None else None
    if cells is None:
        raise BlueprintError(f"{path}: expected Planning Extended's planInfo/PlanLayout/cells")
    title = plan.first_element("Name")
    name = title.inner_text().strip() if title is not None else path.stem
    layout = SourceLayout(name=name, format="planning-extended", declared_rect=None)
    structures = SHIP_STRUCTURES if gravship else STRUCTURES
    barriers, objects, marked = {}, {}, set()
    skipped = Counter()
    for index, element in enumerate(cells.elements()):
        fields = {child.name: child.inner_text().strip() for child in element.elements()}
        mark = fields.get("designation", "").removesuffix("Colored")
        if not mark:
            raise BlueprintError(f"{path}: plan cell {index} requires a designation")
        try:
            cell = parse_int_vec2(fields.get("position", "(0,0)"))
        except ValueError as error:
            raise BlueprintError(f"{path}: plan cell {index}: {error}") from None
        marked.add(cell)
        color = fields.get("color", "").removeprefix("Structure_")
        origin = f"plan cell {index}"
        if mark in structures:
            # Explicit door marks take precedence when a wall was drawn under one.
            if cell not in barriers or mark == "PlanDoors":
                thing, stuff = structures[mark]
                barriers[cell] = SourceThing(thing, stuff, cell, rot=0, origin=origin)
        elif mark == "PlanFloors":
            layout.terrain[cell] = FLOORS.get(color, "MetalTile" if gravship else "FlagstoneGranite")
        elif mark == "PlanObjects":
            objects[cell] = color, origin
        else:
            skipped[mark] += 1

    interior = _interior(marked, set(barriers)) if barriers else set()
    inside = interior | {cell for cell in barriers if any(adjacent in interior for adjacent in _neighbors(cell))}
    layout.things.extend(barriers.values())
    default_floor = "MetalTile" if gravship else "WoodPlankFloor"
    for cell in inside:
        layout.terrain.setdefault(cell, default_floor)
        layout.roofs[cell] = "RoofConstructed"
    if gravship:
        for cell in inside | layout.terrain.keys() | barriers.keys():
            layout.foundations[cell] = "Substructure"
    for cell, (color, origin) in objects.items():
        if cell in interior:
            thing, stuff = OBJECTS.get(color, ("Stool", "WoodLog"))
            layout.things.append(SourceThing(thing, stuff, cell, rot=0, origin=origin))
        else:
            skipped["PlanObjects"] += 1
    for mark, count in sorted(skipped.items()):
        layout.notes.append((name, f"{count} {mark} marks have no concrete building or terrain def"))
    return layout
