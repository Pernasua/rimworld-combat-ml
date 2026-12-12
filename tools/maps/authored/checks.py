"""A view of an rwsim-map-1 map and the checks a corpus layout has to pass, without the def pack.

Footprints use the repo's own occupied_rect. The def sizes and the passability sets below
are the game's values for the defs the authored layouts use; tools.maps.validate remains
the check against the pack itself.
"""
import collections
import json
import sys
from pathlib import Path

from tools.maps.layout import occupied_rect, rect_cells

ROT = {"north": 0, "east": 1, "south": 2, "west": 3}

# ThingDef.size (x, z) for every def a corpus map may use. 1x1 defs are the default.
SIZE = {
    "Bed": (1, 2), "DoubleBed": (2, 2), "HospitalBed": (1, 2), "Bedroll": (1, 2),
    "Shelf": (2, 1), "Table1x2c": (1, 2), "Table2x2c": (2, 2), "Table2x4c": (2, 4), "Table3x3c": (3, 3),
    "Battery": (1, 2), "WoodFiredGenerator": (2, 2), "ChemfuelPoweredGenerator": (2, 2),
    "HydroponicsBasin": (1, 4), "SimpleResearchBench": (3, 2), "ElectricStove": (3, 1),
    "FueledStove": (3, 1), "Turret_Mortar": (2, 2), "Dresser": (2, 1), "CommsConsole": (3, 2),
    "ElectricSmithy": (3, 1), "FueledSmithy": (3, 1), "TableMachining": (3, 1), "ElectricTailoringBench": (3, 1),
    "HandTailoringBench": (3, 1), "TableButcher": (3, 1), "CraftingSpot": (1, 1), "TableStonecutter": (3, 1),
    "SolarGenerator": (4, 4), "Brewery": (3, 1), "DrugLab": (3, 1), "TableSculpting": (3, 1),
    "GravEngine": (3, 3),
    # Not read from the pack: the largest footprints the committed ship map (orbital_ebon_hawk) leaves room for,
    # so a layout that builds here cannot overlap them whatever their true size turns out to be.
    "LargeChemfuelTank": (3, 4), "SmallThruster": (1, 3),
}

# Things that fully block movement and sight.
SOLID = {"Wall", "Granite", "Slate", "Sandstone", "Limestone", "Marble", "GravshipHull"}
DOORS = {"Door", "Autodoor", "VacBarrier"}
CONDUIT = {"PowerConduit", "HiddenConduit"}
# Impassable machines (ThingDef.passability Impassable).
IMPASSABLE = {"WoodFiredGenerator", "ChemfuelPoweredGenerator", "SolarGenerator", "Cooler", "Vent", "Column",
              "Turret_Mortar", "GravEngine", "LargeChemfuelTank", "SmallThruster"}
# Walkable but not standable (PassThroughOnly): low cover, vegetation, furniture and benches.
LOW = {"OxygenPump", "Sandbags", "Barricade", "Plant_TreeOak", "ChunkGranite", "ChunkSlate", "Shelf", "ShelfSmall", "Battery",
       "Turret_MiniTurret", "SimpleResearchBench", "HiTechResearchBench", "ElectricStove", "FueledStove",
       "HydroponicsBasin", "Dresser", "CommsConsole", "ElectricSmithy", "FueledSmithy", "TableMachining",
       "TableButcher", "ElectricTailoringBench", "HandTailoringBench", "TableStonecutter", "Heater", "Brewery",
       "DrugLab", "TableSculpting", "Table1x2c", "Table2x2c", "Table2x4c", "Table3x3c", "Bed", "DoubleBed",
       "HospitalBed", "DiningChair", "Stool", "Sarcophagus", "ChessTable", "VitalsMonitor", "StandingLamp"}
IMPASSABLE_TERRAIN = {"WaterDeep", "LavaDeep", "Space"}
# Watts drawn and supplied, for the power checks and for sizing a generated station's plant.
POWER_DRAW = {"Turret_MiniTurret": 80, "ElectricStove": 350, "Cooler": 200, "Heater": 175, "HydroponicsBasin": 70,
              "ElectricSmithy": 210, "TableMachining": 350, "StandingLamp": 30, "VitalsMonitor": 80,
              "CommsConsole": 200, "Autodoor": 50, "SunLamp": 2900, "MegascreenTelevision": 450,
              "FabricationBench": 250, "NutrientPasteDispenser": 200, "BiofuelRefinery": 170,
              # Estimates: the pack is not read here, so these two are set high on purpose.
              "OxygenPump": 250, "VacBarrier": 150}
POWER_SUPPLY = {"WoodFiredGenerator": 1000, "ChemfuelPoweredGenerator": 1000}
TRANSMIT = {"PowerConduit", "HiddenConduit", "Battery", "WoodFiredGenerator", "ChemfuelPoweredGenerator"}

GLYPH = {
    "GravshipHull": "#", "VacBarrier": "V", "OxygenPump": "O", "GravEngine": "G",
    "Wall": "#", "Granite": "%", "Slate": "%", "Door": "D", "Autodoor": "A", "Barricade": "b", "Sandbags": "s",
    "Turret_MiniTurret": "T", "Turret_Mortar": "M", "Plant_TreeOak": "t", "Plant_Potato": '"',
    "ChunkGranite": "o", "ChunkSlate": "o",
    "PowerConduit": "=", "HiddenConduit": "-", "Battery": "B", "WoodFiredGenerator": "W",
    "ChemfuelPoweredGenerator": "W", "Bed": "h", "HospitalBed": "h", "DoubleBed": "h", "Shelf": "S",
    "Building_OutfitStand": "&",
    "ShelfSmall": "S", "DiningChair": "c", "Stool": "c", "Table1x2c": "n", "Table2x2c": "n", "Table2x4c": "n",
    "Table3x3c": "n", "TrapSpike": "^", "AncientConcreteBarrier": "a", "Gloomlight": "*", "StandingLamp": "*",
    "SimpleResearchBench": "R", "HydroponicsBasin": "H", "ElectricStove": "E", "FueledStove": "E",
    "Heater": "e", "Cooler": "e", "Vent": "v", "Dresser": "r", "SunLamp": "*", "CommsConsole": "K",
    "ElectricSmithy": "E", "FueledSmithy": "E", "TableMachining": "E", "TableButcher": "E",
    "ElectricTailoringBench": "E", "HandTailoringBench": "E", "TableStonecutter": "E", "SolarGenerator": "W",
    "Brewery": "E", "DrugLab": "E", "TableSculpting": "E", "HiTechResearchBench": "R", "Column": "I",
    "Sarcophagus": "q", "ChessTable": "n", "VitalsMonitor": "e",
}
ITEM_PREFIX = ("Gun_", "Weapon_", "MeleeWeapon_", "Apparel_", "Medicine")
RESOURCES = {"Steel", "WoodLog", "ComponentIndustrial", "Silver", "Plasteel", "Chemfuel", "Shell_HighExplosive",
             "BlocksGranite", "Cloth"}
TERRAIN_GLYPH = {"Space": " ", "Soil": " ", "Gravel": ":", "Sand": ":", "SoilRich": "'", "WaterShallow": ",", "WaterDeep": "~",
                 "Bridge": "=", "Riverbank": ":", "MossyTerrain": "'", "MarshyTerrain": ";", "Mud": ";",
                 "FineTileSlate": ":", "FineTileMarble": ".", "GoldTile": "+", "SilverTile": ".",
                 "DryLakeBed": ":", "SoftSand": ";", "Ice": "_", "LavaDeep": "~", "VolcanicRock": ":",
                 "GrasslandSoil": "'", "GlowforestSoil": "'", "VolcanicRock_Smooth": ".",
                 "Concrete": ".", "WoodPlankFloor": ".", "MetalTile": ".", "SterileTile": ".",
                 "FlagstoneGranite": ".", "FlagstoneSandstone": ".", "FlagstoneSlate": ".",
                 "FlagstoneLimestone": ".", "PavedTile": ".", "TileGranite": ".", "TileSandstone": ".",
                 "TileSlate": ".", "CarpetRed": ".", "CarpetGreen": ".", "CarpetBlue": ".", "PackedDirt": ":"}


def footprint(thing):
    size = SIZE.get(thing["def"], (1, 1))
    return list(rect_cells(occupied_rect((thing["x"], thing["z"]), ROT[thing.get("rot", "north")], size)))


class MapView:
    def __init__(self, doc):
        self.doc = doc
        self.w, self.h = doc["width"], doc["height"]
        self.default_terrain = doc.get("default_terrain", "Soil")
        self.terrain = {(t["x"], t["z"]): t["def"] for t in doc.get("terrain", [])}
        self.terrain.update({(t["x"], t["z"]): "Bridge" for t in doc.get("foundations", []) if t["def"] == "Bridge"})
        self.roof = {(t["x"], t["z"]): t["def"] for t in doc.get("roofs", [])}
        self.cells = collections.defaultdict(list)  # cell -> things covering it
        for thing in doc.get("things", []):
            for cell in footprint(thing):
                self.cells[cell].append(thing)
        zones = doc.get("zones") or {}
        self.defender_cells = [(c["x"], c["z"]) for c in zones.get("defender_cells", [])]
        self.edges = zones.get("attacker_edges", ["north", "east", "south", "west"])
        center = zones.get("colony_center")
        self.center = (center["x"], center["z"]) if center else None

    @classmethod
    def load(cls, path):
        return cls(json.loads(Path(path).read_text(encoding="utf-8")))

    def terrain_at(self, cell):
        return self.terrain.get(cell, self.default_terrain)

    def defs_at(self, cell):
        return [t["def"] for t in self.cells.get(cell, [])]

    def solid(self, cell):
        return any(d in SOLID for d in self.defs_at(cell))

    def door(self, cell):
        return any(d in DOORS for d in self.defs_at(cell))

    def standable(self, cell):
        return self.walkable(cell) and not [d for d in self.defs_at(cell) if d not in CONDUIT]

    def walkable(self, cell, through_doors=True):
        x, z = cell
        if not (0 <= x < self.w and 0 <= z < self.h):
            return False
        if self.terrain_at(cell) in IMPASSABLE_TERRAIN:
            return False
        for d in self.defs_at(cell):
            if d in SOLID or d in IMPASSABLE:
                return False
            if d in DOORS and not through_doors:
                return False
        return True

    def edge_cells(self, edge=None):
        if edge is None:
            return [cell for side in self.edges for cell in self.edge_cells(side)]
        if edge in ("north", "south"):
            return [(x, self.h - 1 if edge == "north" else 0) for x in range(self.w)]
        if edge in ("east", "west"):
            return [(self.w - 1 if edge == "east" else 0, z) for z in range(self.h)]
        raise ValueError(f"unknown attacker edge {edge!r}")

    def flood(self, starts, through_doors=True):
        seen = set()
        queue = collections.deque(c for c in starts if self.walkable(c, through_doors))
        seen.update(queue)
        while queue:
            x, z = queue.popleft()
            for dx in (-1, 0, 1):
                for dz in (-1, 0, 1):
                    if dx == 0 and dz == 0:
                        continue
                    nxt = (x + dx, z + dz)
                    if nxt in seen or not self.walkable(nxt, through_doors):
                        continue
                    # A diagonal step needs both orthogonal neighbours open (no corner cutting).
                    if dx and dz and not (self.walkable((x + dx, z), through_doors) and
                                          self.walkable((x, z + dz), through_doors)):
                        continue
                    seen.add(nxt)
                    queue.append(nxt)
        return seen

    def glyph(self, cell):
        defs = self.defs_at(cell)
        best = None
        for d in defs:  # structure first, conduits last
            if d in CONDUIT:
                continue
            if d.startswith("Plant_"):
                best = "t" if d.startswith("Plant_Tree") else '"'
            else:
                best = GLYPH.get(d) or ("w" if d.startswith(ITEM_PREFIX) else "$" if d in RESOURCES else "?")
            if d in SOLID or d in DOORS:
                break
        if best is None and defs:
            best = GLYPH.get(defs[0], "?")
        if best is not None:
            return best
        if cell == self.center:
            return "C"
        if cell in self.defender_cells:
            return "d"
        return TERRAIN_GLYPH.get(self.terrain_at(cell), "?")

    def ascii(self):
        rows = []
        for z in range(self.h - 1, -1, -1):
            rows.append(f"{z:2d} " + "".join(self.glyph((x, z)) for x in range(self.w)))
        tens = "   " + "".join(str((x // 10) % 10) if x % 10 == 0 else " " for x in range(self.w))
        ones = "   " + "".join(str(x % 10) for x in range(self.w))
        return "\n".join(rows + [tens, ones])

    def problems(self):
        """Geometry faults a player would notice or the sim's loader would refuse."""
        out = []
        reach = self.flood(self.edge_cells())
        for cell in self.defender_cells:
            if not self.standable(cell):
                out.append(f"defender cell {cell} is not standable")
            elif cell not in reach:
                out.append(f"defender cell {cell} is unreachable from the attacker edges")
        # Doors need solid cells on two opposite sides and open cells on the other two.
        for cell in sorted(c for c in self.cells if self.door(c)):
            x, z = cell
            ew = self.solid((x - 1, z)) and self.solid((x + 1, z))
            ns = self.solid((x, z - 1)) and self.solid((x, z + 1))
            if not (ew or ns):
                out.append(f"door at {cell} is not framed by walls on two opposite sides")
            elif ew and not (self.standable((x, z - 1)) and self.standable((x, z + 1))):
                out.append(f"door at {cell} opens onto furniture or a blocked cell")
            elif ns and not ew and not (self.standable((x - 1, z)) and self.standable((x + 1, z))):
                out.append(f"door at {cell} opens onto furniture or a blocked cell")
        # Roofs need support: a roofed cell further than 6 cells from every wall collapses in game.
        solids = [c for c in self.cells if self.solid(c)]
        for cell in sorted(self.roof):
            if self.solid(cell):
                continue
            if not any(abs(cell[0] - s[0]) <= 6 and abs(cell[1] - s[1]) <= 6 and
                       (cell[0] - s[0]) ** 2 + (cell[1] - s[1]) ** 2 <= 6.9 ** 2 for s in solids):
                out.append(f"roof at {cell} has no wall within support range")
        # Walkable pockets nothing can reach, not even through doors.
        open_cells = {(x, z) for x in range(self.w) for z in range(self.h) if self.walkable((x, z))}
        sealed = open_cells - reach
        if sealed:
            out.append(f"{len(sealed)} walkable cells are sealed off from the attacker edges, e.g. {sorted(sealed)[:4]}")
        # A mortar lobs its shells overhead, so it needs open sky, and its crew works from the cell south of it.
        for thing in self.doc.get("things", []):
            if thing["def"] != "Turret_Mortar":
                continue
            spot = (thing["x"], thing["z"])
            if any(cell in self.roof for cell in footprint(thing)):
                out.append(f"mortar at {spot} is under a roof and cannot fire")
            crew = (spot[0], spot[1] - 1)
            if not self.standable(crew) or crew not in reach:
                out.append(f"mortar at {spot}: its crew cell {crew} is blocked or cut off")
        # Things stacked on one cell that are not a conduit under a building.
        for cell, things in sorted(self.cells.items()):
            real = [t["def"] for t in things if t["def"] not in CONDUIT]
            if len(real) > 1:
                out.append(f"{cell} holds {real}")
        # Footprints off the map.
        for cell in self.cells:
            if not (0 <= cell[0] < self.w and 0 <= cell[1] < self.h):
                out.append(f"a footprint leaves the map at {cell}")
        return out

    def stats(self):
        counts = collections.Counter(t["def"] for t in self.doc.get("things", []))
        interior = self.flood(self.edge_cells(), through_doors=True) - self.flood(self.edge_cells(), through_doors=False)
        return {
            "size": f"{self.w}x{self.h}", "things": sum(counts.values()), "counts": dict(counts.most_common()),
            "roofed": len(self.roof), "floored": len(self.terrain), "behind_doors": len(interior),
            "defender_cells": len(self.defender_cells), "edges": self.edges,
        }


if __name__ == "__main__":
    for arg in sys.argv[1:]:
        view = MapView.load(arg)
        stats = view.stats()
        print(f"\n===== {view.doc['name']}  {stats['size']}  things={stats['things']}  roofed={stats['roofed']}  "
              f"floored={stats['floored']}  behind_doors={stats['behind_doors']}  defender_cells={stats['defender_cells']}  "
              f"edges={','.join(stats['edges'])}  default={view.default_terrain}")
        print("  " + ", ".join(f"{k} {v}" for k, v in stats["counts"].items()))
        print(view.ascii())
        for line in view.problems()[:12]:
            print("  ! " + line)
