"""Sunwheel Gardens. Four open avenues meet in a public garden, with no outer wall.

Two bridges carry the east-west road across the irrigation ring. The north and south
avenues ford it. Diagonal footpaths reach the backs of four different pavilions.
"""
from tools.maps.authored.builder import Builder, line, outline, rect_iter
from tools.maps.authored.grounds import Country, stock_armory
from tools.maps.authored.wilds import Wilds

STONE, SLATE, WOOD, STEEL = "BlocksSandstone", "BlocksSlate", "WoodLog", "Steel"
PAVING = "FlagstoneSandstone"


def garden(b):
    for x, z in rect_iter((0, 0, 92, 92)):
        u, v = abs(x - 46), abs(z - 46)
        r2 = u * u + v * v
        axis = min(u, v)
        diagonal = abs(u - v)
        cell = [(x, z)]
        if 30**2 <= r2 < 34**2:
            # Two deep crescents. The broken, shallow diagonal crossings line up with the orchard paths.
            deep = 31**2 <= r2 < 33**2 and u > 2 and diagonal > 2
            b.ground(cell, "WaterDeep" if deep else "WaterShallow")
            if v <= 1:
                b.bridge(cell)
        elif axis <= 1:
            b.ground(cell, PAVING if r2 < 36**2 else "PackedDirt")
        elif r2 < 6**2:
            b.ground(cell, "TileSandstone" if diagonal > 1 else "TileSlate")
        elif r2 < 10**2:
            b.ground(cell, "WaterShallow" if diagonal > 1 else PAVING)
        elif r2 < 13**2 or 27**2 <= r2 < 30**2 or 34**2 <= r2 < 36**2:
            b.ground(cell, PAVING)
        elif r2 < 27**2 or (r2 < 39**2 and diagonal > 3 and axis > 3):
            if diagonal <= 1 or axis <= 2:
                b.ground(cell, "Gravel")
            else:
                b.ground(cell, "SoilRich")
                if (r2 >= 36**2 or (r2 >= 14**2 and axis <= 5)) and (x + z) % 2 == 0:
                    b.crops(cell, "Plant_Corn" if u > v else "Plant_Rice")

    # Low arcs of stone alternate with full-height piers. Each road bends around its own screen.
    for sign in (-1, 1):
        for offset in (-1, 1):
            x, z = 46 + 7 * sign, 46 + 7 * offset
            b.wall([(x, z), (x - sign, z), (x, z - offset)], SLATE)
            b.barricade([(x + sign, z - 2 * offset), (x - 2 * sign, z + offset)], STONE)
            b.put("StandingLamp", x - sign, z - offset)
            b.trees([(46 + sign * 6, 46 + offset * d) for d in (15, 18, 21, 24)])
            b.trees([(46 + sign * d, 46 + offset * 6) for d in (15, 18, 21, 24)])
        b.wall(line(46 + 20 * sign, 45, 46 + 20 * sign, 46), STONE)
        b.wall(line(46, 46 + 17 * sign, 47, 46 + 17 * sign), STONE)
        b.barricade(line(46 + 12 * sign, 47, 46 + 12 * sign, 49), SLATE)
        b.barricade(line(43, 46 + 12 * sign, 45, 46 + 12 * sign), SLATE)
        b.turret(46 + 10 * sign, 46 - sign)
    for x, z in ((43, 43), (49, 43), (43, 49), (49, 49)):
        b.put("Column", x, z, stuff=STONE)


def pavilions(b):
    # The clinic has doors into two avenues. A separate arcade leads to the store.
    b.room((28, 54, 38, 64), STONE, "SterileTile", doors=[(38, 58), (32, 54)])
    for x in (29, 32, 35):
        b.put("HospitalBed", x, 61, stuff=STEEL)
        b.item("MedicineIndustrial", x + 1, 62)
    b.put("Shelf", 29, 56, stuff=WOOD)
    b.put("StandingLamp", 34, 59)
    b.room((54, 28, 64, 38), SLATE, "MetalTile", doors=[(54, 33), (60, 38)], door_stuff=STEEL)
    stock_armory(b, 56, 31)
    b.put("StandingLamp", 55, 35)
    b.barricade(line(57, 29, 60, 29), STEEL)

    # The dining room and greenhouse break the rotational symmetry of the garden.
    b.room((28, 28, 38, 38), WOOD, "WoodPlankFloor", doors=[(38, 33), (33, 38), (28, 31)])
    for x in (30, 34):
        b.put("Table2x2c", x, 32, stuff=WOOD)
        for z in (31, 34):
            b.put("DiningChair", x, z, stuff=WOOD)
    b.put("FueledStove", 31, 36)
    b.put("StandingLamp", 35, 36)
    b.room((54, 54, 64, 64), STONE, "Concrete", doors=[(54, 59), (59, 54), (64, 61)])
    b.generator(61, 56, "ChemfuelPoweredGenerator")
    b.generator(61, 59, "ChemfuelPoweredGenerator")
    b.put("Battery", 60, 62, rot="east")
    b.put("StandingLamp", 58, 59)
    for x in (55, 57):
        b.put("HydroponicsBasin", x, 61, power_on=True)
        b.put("HydroponicsBasin", x, 56, power_on=True)

    # A broken loop around the plaza. The western arc has no direct feed back to the plant.
    b.wire((61, 56), (61, 59), (60, 62), (58, 62), (58, 54), hidden=True)
    b.wire((58, 54), (58, 40), (57, 36))
    b.wire((58, 40), (53, 39), (39, 39), (35, 38))
    b.wire((58, 54), (52, 54), (39, 54), (34, 54), (33, 59))
    b.wire((39, 54), (39, 46))


def build():
    b = Builder("sunwheel_gardens", 93, 93)
    b.zones([(41, 46), (46, 41), (51, 46), (46, 51), (42, 42), (50, 50), (42, 50), (50, 42),
             (35, 45), (57, 47), (45, 35), (47, 57), (33, 41), (59, 51), (51, 33), (41, 59)],
            ["west", "north", "east", "south"], (46, 46))
    garden(b)
    pavilions(b)

    wilds = Wilds(b, 8161)
    # The four corners have different silhouettes and different ways through.
    for x, z, rx, rz in ((9, 16, 6, 12), (16, 8, 8, 3), (74, 86, 10, 4), (84, 78, 5, 7)):
        b.rock([c for c in wilds.blob(x, z, rx, rz) if c not in b.terrain], "Slate", roof=None)
    pond = set(wilds.bare(wilds.blob(12, 80, 10, 6)))
    b.ground(pond, "WaterShallow")
    b.ground(pond.intersection(wilds.blob(11, 81, 7, 4)), "WaterDeep")
    for rect in ((70, 5, 78, 11), (81, 14, 88, 24)):
        b.fill(rect, "FlagstoneSlate")
        b.wall(wilds.scatter(outline(rect), 0.74), SLATE, faction="neutral", hp_ratio=0.45)
    country = Country(b, wilds)
    country.woods((2, 57, 38, 90), 0.18)
    country.woods((57, 2, 90, 32), 0.09)
    country.stones((2, 2, 90, 90), 0.035, "ChunkSlate")
    wilds.fill_pockets("Slate")
    wilds.landscape(("Plant_TreeMaple", "Plant_TreeBirch"), "Riverbank", [
        ("MossyTerrain", 8, [(4, 67), (15, 78), (32, 87)]),
        ("GrasslandSoil", 10, [(53, 3), (73, 12), (89, 34)]),
    ])
    return b
