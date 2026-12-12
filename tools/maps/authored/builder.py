"""A small authoring kit for rwsim-map-1 maps: rooms, rock, furniture, power and zones.

Every placement checks its footprint, so a layout that overlaps or leaves the map fails
while it is being written rather than in the loader.
"""
import collections

from tools.maps.authored.checks import ROT, SIZE
from tools.maps.layout import occupied_rect, rect_cells
from tools.maps.validate import write_map

SOURCE = "Original RimWorld-style layout authored for rwsim"
DECK = "MetalTile"
WALLS = {"Wall", "GravshipHull"}
ROCK = {"Granite", "Slate"}
DOORS = {"Door", "Autodoor"}
# What a conduit may share a cell with (the committed orbital maps do all of these).
CONDUIT_OK = WALLS | DOORS | {"VacBarrier"}
TRANSMITTERS = {"Battery", "WoodFiredGenerator", "ChemfuelPoweredGenerator", "SolarGenerator"}
# Defs the loader holds to north: they cannot rotate and are square, or are not buildings.
NORTH_ONLY = {"GravshipHull", "VacBarrier", "Wall", "Door", "Autodoor", "Sandbags", "Barricade", "Turret_MiniTurret", "Turret_Mortar", "WoodFiredGenerator",
              "ChemfuelPoweredGenerator", "StandingLamp", "Table2x2c", "Table3x3c", "Stool", "Column", "TrapSpike",
              "ChessTable", "Heater", "Granite", "Slate", "Plant_TreeOak", "Plant_Potato", "ChunkGranite", "ChunkSlate"}
# Defs the game builds from a chosen material; every other def here takes none.
MADE_FROM_STUFF = {"GravshipHull", "Wall", "Door", "Autodoor", "Barricade", "Sandbags", "Turret_MiniTurret", "Turret_Mortar", "TrapSpike", "Bed",
                   "HospitalBed", "DiningChair", "Table1x2c", "Table2x2c", "Shelf", "ShelfSmall", "Dresser",
                   "ChessTable", "SimpleResearchBench", "TableButcher", "TableStonecutter", "MeleeWeapon_Knife",
                   "MeleeWeapon_Gladius", "MeleeWeapon_LongSword", "MeleeWeapon_Mace", "Apparel_SimpleHelmet",
                   "Building_OutfitStand", "Column"}
# Combat Extended also makes the flak vest from a Steeled stuff.
CE_MADE_FROM_STUFF = MADE_FROM_STUFF | {"Apparel_FlakVest"}
# Lamps are written switched on, the state a running base's save holds them in.
LAMPS = {"StandingLamp", "SunLamp"}
HIGH_VALUE = {"VacBarrier", "OxygenPump", "Battery", "WoodFiredGenerator", "ChemfuelPoweredGenerator", "SimpleResearchBench",
              "HiTechResearchBench", "ElectricStove", "FueledStove", "ElectricSmithy", "FueledSmithy",
              "TableMachining", "ElectricTailoringBench", "HandTailoringBench", "TableButcher",
              "TableStonecutter", "DrugLab", "Brewery", "CommsConsole"}


def rect_iter(rect):
    x0, z0, x1, z1 = rect
    for z in range(min(z0, z1), max(z0, z1) + 1):
        for x in range(min(x0, x1), max(x0, x1) + 1):
            yield (x, z)


def line(x0, z0, x1, z1):
    if x0 != x1 and z0 != z1:
        raise ValueError(f"line ({x0},{z0})-({x1},{z1}) is not straight")
    return list(rect_iter((x0, z0, x1, z1)))


def outline(rect):
    x0, z0, x1, z1 = rect
    return [c for c in rect_iter(rect) if c[0] in (x0, x1) or c[1] in (z0, z1)]


def ellipse(cx, cz, rx, rz):
    """Cells of a filled ellipse, for ponds, outcrops and groves."""
    out = []
    for z in range(int(cz - rz) - 1, int(cz + rz) + 2):
        for x in range(int(cx - rx) - 1, int(cx + rx) + 2):
            if ((x - cx) / rx) ** 2 + ((z - cz) / rz) ** 2 <= 1.0:
                out.append((x, z))
    return out


class Builder:
    def __init__(self, name, width, height, default_terrain="Soil", source=SOURCE, in_vacuum=False,
                 combat_extended=False):
        # An orbital map: Space is the void, every floored cell is deck on substructure, walls are hull.
        self.in_vacuum = in_vacuum
        self.wall_def = "GravshipHull" if in_vacuum else "Wall"
        if in_vacuum:
            default_terrain = "Space"
        self.name, self.w, self.h = name, width, height
        self.made_from_stuff = CE_MADE_FROM_STUFF if combat_extended else MADE_FROM_STUFF
        self.default_terrain, self.source = default_terrain, source
        self.terrain, self.roofs = {}, {}
        self.bridges = set()
        self.things = []          # non-conduit things, spawn order
        self.occ = {}             # cell -> thing (non-conduit)
        self.conduits = {}        # cell -> def name
        self.defender_cells, self.attacker_edges, self.colony_center = [], None, None

    # ---- ground and roofs -------------------------------------------------
    def inside(self, cell):
        return 0 <= cell[0] < self.w and 0 <= cell[1] < self.h

    def ground(self, cells, terrain):
        for cell in cells:
            if not self.inside(cell):
                raise ValueError(f"{self.name}: terrain {terrain} off the map at {cell}")
            self.bridges.discard(cell)
            if terrain == self.default_terrain:
                self.terrain.pop(cell, None)
            else:
                self.terrain[cell] = terrain

    def fill(self, rect, terrain):
        self.ground(rect_iter(rect), terrain)

    def bridge(self, cells):
        """Keep the water below the span. Dry landings get ordinary plank flooring."""
        for cell in cells:
            if self.terrain.get(cell) in ("WaterDeep", "WaterShallow"):
                self.bridges.add(cell)
            else:
                self.ground([cell], "WoodPlankFloor")

    def roof(self, cells, kind="RoofConstructed"):
        for cell in cells:
            if not self.inside(cell):
                raise ValueError(f"{self.name}: roof off the map at {cell}")
            self.roofs[cell] = kind

    def unroof(self, cells):
        for cell in cells:
            self.roofs.pop(cell, None)

    # ---- things -----------------------------------------------------------
    def at(self, cell):
        thing = self.occ.get(cell)
        return thing["def"] if thing else None

    def footprint(self, name, x, z, rot):
        return list(rect_cells(occupied_rect((x, z), ROT[rot], SIZE.get(name, (1, 1)))))

    def put(self, name, x, z, stuff=None, rot="north", faction="defender", replace=False, **state):
        if name in NORTH_ONLY and rot != "north":
            raise ValueError(f"{self.name}: {name} must face north")
        if (stuff is not None) != (name in self.made_from_stuff):
            raise ValueError(f"{self.name}: {name} at ({x},{z}) {'needs' if stuff is None else 'takes no'} stuff")
        cells = self.footprint(name, x, z, rot)
        for cell in cells:
            if not self.inside(cell):
                raise ValueError(f"{self.name}: {name} at ({x},{z}) leaves the map")
            if cell in self.occ:
                if not replace:
                    raise ValueError(f"{self.name}: {name} at ({x},{z}) overlaps {self.occ[cell]['def']} at {cell}")
                self.remove(cell)
            if self.in_vacuum and cell not in self.terrain:
                raise ValueError(f"{self.name}: {name} at ({x},{z}) has no deck under it at {cell}")
            if cell in self.conduits and name not in CONDUIT_OK:
                raise ValueError(f"{self.name}: {name} at ({x},{z}) sits on a conduit at {cell}")
        thing = {"def": name}
        if stuff is not None:
            thing["stuff"] = stuff
        thing["x"], thing["z"] = x, z
        if rot != "north":
            thing["rot"] = rot
        thing["faction"] = faction
        if name in LAMPS:
            state.setdefault("power_on", True)
        if name in HIGH_VALUE and "value_tag" not in state:
            state["value_tag"] = "high_value"
        thing.update(state)
        self.things.append(thing)
        for cell in cells:
            self.occ[cell] = thing
        return thing

    def remove(self, cell):
        thing = self.occ.get(cell)
        if thing is None:
            return
        self.things = [t for t in self.things if t is not thing]
        for other in [c for c, t in self.occ.items() if t is thing]:
            del self.occ[other]

    def clear(self, cells):
        for cell in list(cells):
            self.remove(cell)

    # ---- structure --------------------------------------------------------
    def wall(self, cells, stuff="BlocksGranite", faction="defender", kind=None, **state):
        """Walls on the cells; a cell that already holds a wall or door keeps it (shared walls)."""
        for cell in cells:
            if self.at(cell) in WALLS | DOORS | {"VacBarrier"}:
                continue
            if self.in_vacuum:
                self.terrain.setdefault(cell, DECK)   # hull stands on deck and substructure
            self.put(kind or self.wall_def, cell[0], cell[1], stuff=stuff, faction=faction, replace=self.at(cell) in ROCK, **state)

    def door(self, x, z, stuff="WoodLog", kind="Door", **state):
        if self.at((x, z)) not in WALLS | ROCK:
            raise ValueError(f"{self.name}: door at ({x},{z}) does not replace a wall")
        return self.put(kind, x, z, stuff=stuff, replace=True, **state)

    def room(self, rect, stuff="BlocksGranite", floor=None, doors=(), door_stuff="WoodLog", door_kind="Door",
             roof="RoofConstructed"):
        """A walled rect: walls on its outline, floor inside, roof over all of it, doors in the walls."""
        x0, z0, x1, z1 = rect
        self.wall(outline(rect), stuff)
        if floor:
            self.fill((x0 + 1, z0 + 1, x1 - 1, z1 - 1), floor)
        if roof:
            self.roof(rect_iter(rect), roof)
        for x, z in doors:
            self.door(x, z, door_stuff, door_kind)

    def pressurise(self, cells, stuff="Steel", faction="defender"):
        """Deck and roof for the cells and a closed hull round them, corners included; returns the hull cells."""
        inside = set(cells)
        shell = {(x + dx, z + dz) for x, z in inside for dx in (-1, 0, 1) for dz in (-1, 0, 1)} - inside
        self.ground(sorted(inside | shell), DECK)
        self.roof(sorted(inside | shell))
        self.wall(sorted(shell), stuff, faction)
        return shell

    def rock(self, cells, kind="Granite", roof="RoofRockThick"):
        """Natural rock with the mountain's roof over it; cells already built on are left alone."""
        for cell in cells:
            if not self.inside(cell) or cell in self.occ:
                continue
            self.put(kind, cell[0], cell[1], faction="neutral")
            if roof:
                self.roofs[cell] = roof

    def carve(self, cells, floor=None):
        """Dig rock (or anything else) out of the cells; the roof above stays."""
        for cell in cells:
            self.remove(cell)
            if floor:
                self.ground([cell], floor)

    # ---- shorthand --------------------------------------------------------
    def each(self, name, cells, **kw):
        for x, z in cells:
            self.put(name, x, z, **kw)

    def sandbags(self, cells):
        self.each("Sandbags", cells, stuff="Cloth")

    def barricade(self, cells, stuff="BlocksGranite"):
        self.each("Barricade", cells, stuff=stuff)

    def barrier(self, x, z):
        """A vac barrier in a hull opening: pawns walk through, air stays in while it has power."""
        if self.at((x, z)) not in WALLS:
            raise ValueError(f"{self.name}: vac barrier at ({x},{z}) does not replace hull")
        return self.put("VacBarrier", x, z, replace=True, power_on=True)

    def pump(self, x, z):
        return self.put("OxygenPump", x, z, power_on=True)

    def turret(self, x, z):
        self.put("Turret_MiniTurret", x, z, stuff="Steel", power_on=True)

    def mortar(self, x, z):
        """A steel mortar with a sound barrel, its corner at (x, z). It wants open sky, and its crew stands on (x, z - 1)."""
        return self.put("Turret_Mortar", x, z, stuff="Steel", fuel_ratio=1)

    def generator(self, x, z, kind="WoodFiredGenerator"):
        self.put(kind, x, z, power_on=True, fuel_ratio=1)

    def trees(self, cells):
        for x, z in cells:
            if (x, z) not in self.occ and self.inside((x, z)):
                self.put("Plant_TreeOak", x, z, faction="neutral")

    def crops(self, cells, kind="Plant_Potato"):
        for x, z in cells:
            if (x, z) not in self.occ and self.inside((x, z)):
                self.put(kind, x, z, faction="neutral")

    def chunks(self, cells, kind="ChunkGranite"):
        self.each(kind, cells, faction="neutral")

    def item(self, name, x, z, stuff=None):
        self.put(name, x, z, stuff=stuff, faction="neutral")

    def outfit_stand(self, x, z, contents, stuff="Steel", storage_allow=None):
        """A player's outfit stand holding the apparel and weapon listed, each a def name or (def, stuff)."""
        held = []
        for entry in contents:
            name, made_of = (entry, None) if isinstance(entry, str) else entry
            if (made_of is not None) != (name in self.made_from_stuff):
                raise ValueError(f"{self.name}: {name} on the stand at ({x},{z}) "
                                 f"{'needs' if made_of is None else 'takes no'} stuff")
            held.append({"def": name, "stuff": made_of} if made_of is not None else {"def": name})
        state = {"contents": held}
        if storage_allow:
            state["storage_allow"] = list(storage_allow)
        return self.put("Building_OutfitStand", x, z, stuff=stuff, **state)

    def items(self, name, cells, stuff=None):
        for x, z in cells:
            self.item(name, x, z, stuff)

    def conduit(self, *waypoints, hidden=False):
        """A conduit run through the waypoints in straight segments, skipping transmitter cells."""
        name = "HiddenConduit" if hidden else "PowerConduit"
        for (x0, z0), (x1, z1) in zip(waypoints, waypoints[1:]):
            for cell in line(x0, z0, x1, z1):
                under = self.at(cell)
                if under in TRANSMITTERS:
                    continue
                if under is not None and under not in CONDUIT_OK:
                    raise ValueError(f"{self.name}: conduit under {under} at {cell}")
                self.conduits.setdefault(cell, name)

    def wire(self, *waypoints, hidden=False):
        """A conduit along the shortest clear path through the waypoints: over open floor, under hull and doors."""
        name = "HiddenConduit" if hidden else "PowerConduit"

        def clear(cell):
            floored = cell in self.terrain if self.in_vacuum else self.inside(cell)
            return floored and (self.at(cell) is None or self.at(cell) in CONDUIT_OK | TRANSMITTERS)

        for start, goal in zip(waypoints, waypoints[1:]):
            came = {start: None}
            queue = collections.deque([start])
            while queue and goal not in came:
                x, z = queue.popleft()
                for nxt in ((x + 1, z), (x - 1, z), (x, z + 1), (x, z - 1)):
                    if nxt not in came and clear(nxt):
                        came[nxt] = (x, z)
                        queue.append(nxt)
            if goal not in came or not clear(start):
                raise ValueError(f"{self.name}: no clear run for a conduit from {start} to {goal}")
            cell = goal
            while cell is not None:
                if self.at(cell) not in TRANSMITTERS:
                    self.conduits.setdefault(cell, name)
                cell = came[cell]

    def stamp(self, other, dx, dz):
        """Sets another builder's whole map into this one, its (0, 0) at (dx, dz).

        The rect it covers becomes the other map exactly: whatever ground, roof, thing or wire was
        there goes, and the other map's take their place. Zones are the caller's to set.
        """
        rect = (dx, dz, dx + other.w - 1, dz + other.h - 1)
        if not (self.inside(rect[:2]) and self.inside(rect[2:])):
            raise ValueError(f"{self.name}: {other.name} at ({dx},{dz}) leaves the map")
        for cell in rect_iter(rect):
            self.remove(cell)
            self.roofs.pop(cell, None)
            self.conduits.pop(cell, None)
            self.terrain.pop(cell, None)
            self.bridges.discard(cell)
        if other.default_terrain != self.default_terrain:
            self.ground(rect_iter(rect), other.default_terrain)
        for (x, z), terrain in other.terrain.items():
            self.terrain[(x + dx, z + dz)] = terrain
        self.bridges.update((x + dx, z + dz) for x, z in other.bridges)
        for (x, z), kind in other.roofs.items():
            self.roofs[(x + dx, z + dz)] = kind
        for thing in other.things:
            state = {k: v for k, v in thing.items() if k not in ("def", "stuff", "x", "z", "rot", "faction")}
            self.put(thing["def"], thing["x"] + dx, thing["z"] + dz, stuff=thing.get("stuff"),
                     rot=thing.get("rot", "north"), faction=thing["faction"], **state)
        for (x, z), name in other.conduits.items():
            self.conduits[(x + dx, z + dz)] = name

    def zones(self, defender_cells, attacker_edges, colony_center):
        self.defender_cells, self.attacker_edges, self.colony_center = list(defender_cells), attacker_edges, colony_center

    # ---- output -----------------------------------------------------------
    def doc(self):
        def key(cell):
            return (cell[0], cell[1])
        things = list(self.things) + [
            {"def": name, "x": x, "z": z, "faction": "defender"} for (x, z), name in sorted(self.conduits.items(), key=lambda kv: key(kv[0]))]
        doc = {
            "format": "rwsim-map-1", "name": self.name, "source": self.source,
            "width": self.w, "height": self.h, "default_terrain": self.default_terrain,
            "terrain": [{"x": x, "z": z, "def": d} for (x, z), d in sorted(self.terrain.items())],
            "roofs": [{"x": x, "z": z, "def": d} for (x, z), d in sorted(self.roofs.items())],
            "things": things,
            "zones": {"defender_cells": [{"x": x, "z": z} for x, z in self.defender_cells],
                      "attacker_edges": list(self.attacker_edges),
                      "colony_center": {"x": self.colony_center[0], "z": self.colony_center[1]}},
        }
        if self.in_vacuum:
            doc["in_vacuum"] = True
            doc["foundations"] = [{"x": x, "z": z, "def": "Substructure"} for (x, z) in sorted(self.terrain)]
        elif self.bridges:
            doc["foundations"] = [{"x": x, "z": z, "def": "Bridge"} for x, z in sorted(self.bridges)]
        return doc

    def text(self):
        return write_map(self.doc())
