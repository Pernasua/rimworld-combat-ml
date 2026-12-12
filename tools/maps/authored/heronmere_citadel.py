"""Heronmere Citadel: a keep on an island in a great lake, and the shores round it, 120 by 100.

The citadel's own lake opens north, east and west into the mere, which has a ragged shore all
the way round and shallows along it. The west causeway is whole: three cells wide, no cover,
straight into an open gate between two towers. The south causeway has fallen in the middle and
has to be waded, and it ends at a shut water gate and a lane one cell wide. Anyone patient can
wade round the island's shallows to the postern on the dock, which opens into the keep itself.
The strongroom behind the keep is the armory. Two mortar pits stand on the island behind the
north wall, with a roofed niche for their shells. Lamps light the gates, the courtyard, the
pits and the larger rooms.

The barbican holds the main causeway's shore end: a tower either side of the west road, a
generator and a turret, a sandbag line across the road and a steel chicane beyond it. The south
road runs through the shore village at the south causeway's head: cottages, a smokehouse and a
hall round a square by the water, a cottage and the net store behind, and the fishing hut on
the shore. A lane runs west to the home farm, its strip fields, byre and sheepfold; a track runs
east along the shore to two boathouses with their jetties, the boatwright's cottage and the
mill on the mere's outflow. From there a path climbs the shore to the slate headland, and a
bar of shallows wades out to the beacon on its islet. A trail leaves the barbican through the
wood round the north-west bay to the woodcutters' lodge. A granite knoll rises in the wood west
of it, and a pool lies in the north-east wood.
"""
import math

from tools.maps.authored.builder import Builder, ellipse, line, outline, rect_iter
from tools.maps.authored.grounds import Country, fence, field
from tools.maps.authored.wilds import Wilds, noise

G, STEEL, WOOD = "BlocksGranite", "Steel", "WoodLog"
FLAG, PLANK, CONCRETE, STERILE = "FlagstoneGranite", "WoodPlankFloor", "Concrete", "SterileTile"
W, H = 120, 100
OX, OZ = 28, 24                                           # where the citadel's own map sits in the large one
SEED = 8443


def core():
    """The island, its lake and the near shores, as a map of its own."""
    b = Builder("heronmere_citadel", 55, 50)

    # ---- the lake and the island -------------------------------------------
    island = set(ellipse(31, 26, 14, 13))
    shallows = set(ellipse(31, 26, 15.6, 14.6))
    deep_part = set(ellipse(30, 26, 20.4, 18.4))
    for cell in ellipse(30, 26, 22, 20):
        if b.inside(cell) and cell not in island:
            b.ground([cell], "WaterDeep" if cell in deep_part and cell not in shallows else "WaterShallow")

    # ---- the two causeways and the dock ------------------------------------
    b.fill((0, 25, 7, 27), "Gravel")
    b.fill((8, 25, 17, 27), FLAG)                         # west causeway, whole
    b.fill((18, 25, 21, 27), "Gravel")
    b.fill((30, 0, 32, 5), "Gravel")
    b.fill((30, 6, 32, 8), FLAG)                          # south causeway, as far as it goes
    b.fill((30, 9, 32, 11), "WaterShallow")               # the fallen span
    b.fill((30, 12, 32, 13), FLAG)
    b.fill((30, 14, 32, 16), "Gravel")
    b.chunks([(30, 10), (32, 9), (31, 11)])
    b.bridge(rect_iter((45, 26, 49, 27)))                 # the dock
    b.fill((42, 26, 44, 27), "Gravel")

    # ---- curtain wall and its three gates ----------------------------------
    b.wall(outline((22, 17, 41, 35)), G)
    b.clear(line(22, 25, 22, 27))                         # west gate, open
    b.door(31, 17, STEEL)                                 # south water gate
    b.fill((22, 22, 31, 30), FLAG)                        # courtyard and gate passage

    # ---- gate towers: a generator below, a guard room above ----------------
    b.room((22, 21, 26, 24), G, CONCRETE, doors=[(26, 23)], door_stuff=STEEL)
    b.generator(23, 22)
    b.room((22, 28, 26, 31), G, FLAG, doors=[(26, 29)], door_stuff=STEEL)
    b.items("Gun_BoltActionRifle", [(23, 30), (24, 30)])
    b.item("Gun_PumpShotgun", 23, 29)
    b.item("Apparel_SimpleHelmet", 24, 29, stuff=STEEL)

    # ---- the keep, built against the east wall -----------------------------
    b.room((32, 22, 41, 31), G, FLAG, doors=[(32, 26)], door_stuff=STEEL)
    b.door(41, 26, WOOD)                                  # the postern onto the dock
    b.wall([(34, 24), (34, 29), (38, 24), (38, 29)], G)   # hall pillars
    b.put("Table2x2c", 35, 26, stuff=WOOD)
    for x, z, rot in ((34, 26, "east"), (34, 27, "east"), (37, 26, "west"), (37, 27, "west"), (35, 28, "south"), (36, 25, "north")):
        b.put("DiningChair", x, z, stuff=WOOD, rot=rot)
    b.put("Bed", 40, 29, stuff=WOOD)                      # the castellan's corner
    b.put("Dresser", 39, 23, stuff=WOOD)
    b.item("MeleeWeapon_LongSword", 40, 24, stuff=STEEL)
    b.item("Apparel_ShieldBelt", 40, 28)

    # ---- strongroom, reached only through the keep: the armory ---------------
    b.room((32, 31, 41, 35), G, CONCRETE, doors=[(36, 31)], door_stuff=STEEL)
    for x in (33, 36):
        b.put("Shelf", x, 34, stuff=WOOD)
    b.items("Gun_AssaultRifle", [(34, 33), (35, 33)])
    b.item("Gun_SniperRifle", 37, 33)
    b.item("Gun_LMG", 38, 33)
    b.item("Gun_HeavySMG", 39, 33)
    b.item("Gun_ChainShotgun", 38, 34)
    b.items("Weapon_GrenadeFrag", [(39, 34), (40, 34)])
    b.item("MeleeWeapon_Gladius", 35, 32, stuff=STEEL)
    b.item("MeleeWeapon_LongSword", 37, 32, stuff=STEEL)
    # the armour along the walls, clear of the door, where the outfit stands go
    b.items("Apparel_ArmorRecon", [(33, 32), (34, 32), (33, 33)])
    b.items("Apparel_SimpleHelmet", [(38, 32), (39, 32), (40, 32)], stuff=STEEL)
    b.item("Apparel_SmokepopBelt", 40, 33)

    # ---- barracks, forge and infirmary against the curtain -----------------
    b.room((22, 31, 31, 35), G, PLANK, doors=[(28, 31)])
    for x in (23, 25, 27, 29):
        b.put("Bed", x, 33, stuff=WOOD)
    b.put("Dresser", 30, 32, stuff=WOOD, rot="west")
    b.room((22, 17, 30, 21), G, CONCRETE, doors=[(28, 21)])
    b.put("ElectricSmithy", 24, 18)
    b.put("TableStonecutter", 24, 20, stuff=STEEL)
    b.items("Steel", [(27, 18), (28, 18)])
    b.item("ComponentIndustrial", 26, 18)
    b.chunks([(29, 18)])
    b.room((32, 17, 41, 22), G, STERILE, doors=[(32, 19)])
    for x in (34, 36, 38):
        b.put("HospitalBed", x, 20, stuff=STEEL)
    b.items("MedicineHerbal", [(34, 18), (35, 18)])
    b.item("MedicineIndustrial", 40, 18)
    b.put("ShelfSmall", 40, 21, stuff=WOOD)

    # ---- the courtyard's defences ------------------------------------------
    b.turret(28, 23)
    b.turret(28, 29)
    b.sandbags([(29, 24), (29, 28), (30, 25), (30, 26), (30, 27)])
    b.sandbags([(19, 24), (19, 28)])                      # the picket at the causeway head
    b.barricade([(13, 25), (11, 27)], G)                  # what cover the causeway has

    # ---- shores ------------------------------------------------------------
    b.room((42, 1, 47, 5), WOOD, PLANK, doors=[(44, 5)])  # fishing hut on the south shore
    b.put("Bed", 43, 2, stuff=WOOD)
    b.put("Table1x2c", 46, 2, stuff=WOOD)
    b.bridge(rect_iter((20, 7, 21, 11)))                  # a jetty
    b.fill((26, 37, 30, 38), "SoilRich")                  # the kitchen garden behind the wall
    b.trees([(19, 20), (20, 32), (26, 38), (36, 38), (44, 21), (43, 32), (25, 14), (37, 14), (19, 30), (44, 30)])
    b.trees([(2, 4), (5, 9), (1, 14), (4, 20), (3, 31), (1, 38), (5, 44), (11, 47), (22, 48), (34, 48),
             (46, 47), (53, 44), (53, 9), (50, 3), (10, 2), (16, 4), (26, 2), (38, 3), (53, 26)])
    b.chunks([(6, 23), (4, 29), (27, 4), (35, 2), (8, 40), (50, 12)])

    # ---- lamps: the rooms, both sides of the three gates, the courtyard -----
    for x, z in ((29, 20), (33, 21), (33, 30), (40, 25), (23, 32), (35, 34),
                 (21, 24), (21, 28), (30, 22), (30, 29), (42, 28), (33, 16)):
        b.put("StandingLamp", x, z, power_on=True)

    # ---- wiring: out of the tower door and across the gate passage; under the forge wall, over the
    # water gate lane, and round the keep and along the north wall to the strongroom and barracks ----
    b.conduit((25, 23), (27, 23), (27, 29))
    b.conduit((25, 22), (25, 21), (30, 21), hidden=True)
    b.conduit((31, 21), (31, 21))
    b.conduit((32, 17), (32, 22), (41, 22), (41, 35), (23, 35), hidden=True)

    b.zones(
        defender_cells=[(31, 25), (31, 26), (31, 27), (29, 23), (29, 29), (31, 20), (28, 30), (33, 25),
                        (37, 28), (43, 27), (20, 25), (20, 27)],
        attacker_edges=["west", "south"],
        colony_center=(31, 26))
    return b


# The greater lake: five lobes, joined smoothly, that spread west, north and east of the citadel's own lake.
LOBES = ((60, 68, 28, 15), (38, 53, 17, 8), (29, 67, 11, 10), (88, 61, 11, 9), (83, 80, 10, 6))
# What stands out of it: the spit at the main causeway's shore end, the headland, the beacon islet.
SPIT, HEADLAND, ISLET = (19, 50, 8, 9), (101, 65, 6, 4), (89, 66, 4.5, 3.5)
BAR = ((94, 66), (97, 65))                                # the wading bar from the headland to the islet


def edge(x, z, cx, cz, rx, rz):
    """Roughly how far a cell lies outside an ellipse's edge, in cells: below nought inside it."""
    return (math.hypot((x - cx) / rx, (z - cz) / rz) - 1) * (rx + rz) / 2


def smin(a, b, k):
    """The lesser of a and b, with the corner where they meet rounded off over k."""
    h = max(k - abs(a - b), 0.0) / k
    return min(a, b) - h * h * k / 4


def off_bar(x, z):
    (ax, az), (bx, bz) = BAR
    t = max(0.0, min(1.0, ((x - ax) * (bx - ax) + (z - az) * (bz - az)) / ((bx - ax) ** 2 + (bz - az) ** 2)))
    return math.hypot(x - ax - t * (bx - ax), z - az - t * (bz - az))


def lake(x, z):
    """How far a cell lies from the lake's shore, in cells: below nought in the water, above it on land.

    The citadel's own lake, an ellipse about the island, runs smoothly into the greater lake, whose shore
    is ragged; the citadel's south shore stays its own. Two cells in from the shore the water is deep.
    """
    own = edge(x, z, OX + 30, OZ + 26, 22, 20)
    great = edge(x, z, *LOBES[0])
    for lobe in LOBES[1:]:
        great = smin(great, edge(x, z, *lobe), 8)
    great += 14 * (noise(SEED, x, z, 14) - 0.5) + 4 * (noise(SEED + 1, x, z, 5) - 0.5)
    depth = smin(own, great, 6)
    for land in (SPIT, HEADLAND, ISLET):
        depth = max(depth, -edge(x, z, *land) + 3 * (noise(SEED + 2, x, z, 4) - 0.5))
    if off_bar(x, z) <= 1.3:                              # the bar is shallows, whatever the lake does round it
        depth = -1.0
    return depth


def water(depth):
    return "WaterDeep" if depth < -2 else "WaterShallow" if depth < 0 else None


def ground(b, wilds):
    # ---- the lake, everywhere; the citadel's rect is set over it -------------
    for z in range(H):
        for x in range(W):
            kind = water(lake(x, z))
            if kind:
                b.ground([(x, z)], kind)

    # ---- roads -------------------------------------------------------------
    shore = max(x for x in range(OX) if water(lake(x, OZ + 26)) is None)
    b.fill((0, OZ + 25, shore, OZ + 27), "Gravel")        # the west road to the barbican
    b.fill((shore + 1, OZ + 25, OX - 1, OZ + 27), FLAG)   # the main causeway's shore end
    b.fill((OX + 30, 0, OX + 32, OZ - 1), "Gravel")       # the south road through the village to the south causeway

    # ---- the woods' own ground: a granite knoll in the north-west, a pool in the north-east ----
    b.rock(wilds.blob(8, 89, 4.5, 3.4, rough=0.3), "Granite", roof=None)
    b.ground(wilds.blob(104, 86, 3.2, 2.2, rough=0.3), "WaterShallow")
    wilds.fill_pockets()


def flood(b):
    """Where the citadel's lake opens into the greater lake.

    The citadel's margin of dry ground floods wherever the greater lake reaches it, taking its trees and
    stones with it; the outer rim of its shallows deepens where the greater lake is deep; and the west
    causeway's last stretch, once a road on the shore, is laid as causeway like the rest.
    """
    for z in range(OZ, OZ + 50):
        for x in range(OX, OX + 55):
            cx, cz = x - OX, z - OZ
            kind = water(lake(x, z))
            if kind is None:
                continue
            if ((cx - 30) / 22) ** 2 + ((cz - 26) / 20) ** 2 > 1.0:          # the citadel's dry margin
                if (x, z) in b.terrain:                   # its roads: the causeway stays above water
                    continue
                if b.at((x, z)) not in (None, "Plant_TreeOak", "ChunkGranite"):
                    raise ValueError(f"flooding {b.at((x, z))} at {(x, z)}")
                b.remove((x, z))
                b.ground([(x, z)], kind)
            elif (b.terrain.get((x, z)) == "WaterShallow" and kind == "WaterDeep"
                  and ((cx - 30) / 20.4) ** 2 + ((cz - 26) / 18.4) ** 2 > 1.0):   # the rim of its shallows
                b.ground([(x, z)], "WaterDeep")
    b.fill((OX, OZ + 25, OX + 7, OZ + 27), FLAG)


STREAM = [(99, 58), (104, 55), (109, 50), (114, 47), (119, 45)]   # the lake's outflow, east to the map edge


def streams(b, wilds):
    """The outflow: a shallow stream from the east shore to the map's east edge."""
    b.ground(wilds.band(STREAM, 2.4, wobble=0.4), "WaterShallow")


def roads(b, wilds):
    """The village square at the south causeway's head, the lanes out of it, the shore path and the wood trail."""
    b.fill((50, 21, 70, 23), "Gravel")                    # the square
    b.fill((10, 21, 49, 22), "Gravel")                    # the farm lane, west out of the square
    b.fill((10, 23, 11, OZ + 24), "Gravel")               # and north to the west road
    track = wilds.band([(70, 22), (80, 23), (87, 29), (90, 37), (91, 44)], 1.8)   # east to the boathouses
    b.ground([c for c in track if c not in b.terrain], "Gravel")
    path = wilds.band([(100, 48), (102, 55), (100, 62)], 2.0)               # up the shore to the headland
    b.bridge(c for c in path if b.terrain.get(c) == "WaterShallow")
    b.ground([c for c in path if c not in b.terrain], "Gravel")
    trail = wilds.band([(13, 52), (14, 62), (12, 72), (17, 81), (28, 86), (40, 87)], 2.0)   # through the wood to the lodge
    b.ground([c for c in trail if c not in b.terrain], "Gravel")


def barbican(b):
    """The outpost: the barbican at the main causeway's shore end, a tower either side of the road, a sandbag line
    across it with its two posts behind it, and a steel chicane in front."""
    b.room((17, 53, 23, 58), G, FLAG, doors=[(20, 53)], door_stuff=STEEL)     # the guard tower
    b.put("Bed", 18, 56, stuff=WOOD)
    b.put("Bed", 19, 56, stuff=WOOD)
    b.put("Table1x2c", 22, 55, stuff=WOOD)
    b.put("DiningChair", 21, 55, stuff=WOOD, rot="east")
    b.put("Shelf", 21, 57, stuff=WOOD)
    b.item("Gun_BoltActionRifle", 18, 54)
    b.item("Gun_ChainShotgun", 19, 54)
    b.item("Apparel_ArmorRecon", 22, 54)
    b.item("MedicineHerbal", 18, 55)
    b.put("StandingLamp", 20, 57, power_on=True)
    b.room((17, 42, 23, 47), G, CONCRETE, doors=[(20, 47)], door_stuff=STEEL)  # the generator tower
    b.generator(18, 43)
    b.put("Battery", 20, 43)
    b.items("WoodLog", [(21, 43), (22, 43), (18, 45)])
    b.put("StandingLamp", 22, 46, power_on=True)
    b.conduit((20, 45), (20, 53))                         # across the road between the towers
    b.turret(22, 48)
    b.sandbags([(15, 48), (15, 49), (15, 51), (15, 52)])
    b.put("StandingLamp", 16, 47, power_on=True)
    b.put("StandingLamp", 16, 53, power_on=True)
    b.barricade([(11, 50), (11, 51), (13, 49), (13, 50)], STEEL)
    b.sandbags([(24, 54), (25, 54), (24, 45), (25, 45)])


def village(b):
    """The shore village at the head of the south causeway: cottages and a smokehouse west of the road, the hall,
    a cottage and the net store east of it, the square by the shore, and the generator behind the hall."""
    b.room((50, 15, 55, 20), WOOD, PLANK, doors=[(55, 17)])
    b.put("Bed", 51, 18, stuff=WOOD)
    b.put("Dresser", 52, 19, stuff=WOOD)
    b.put("Table1x2c", 51, 16, stuff=WOOD)
    b.put("DiningChair", 52, 16, stuff=WOOD, rot="west")
    b.item("MeleeWeapon_Knife", 53, 16, stuff=STEEL)
    b.room((50, 8, 55, 13), WOOD, PLANK, doors=[(55, 10)])
    b.put("Bed", 51, 11, stuff=WOOD)
    b.put("Table1x2c", 53, 11, stuff=WOOD)
    b.put("DiningChair", 52, 11, stuff=WOOD, rot="east")
    b.put("ShelfSmall", 54, 12, stuff=WOOD)
    b.item("Gun_BoltActionRifle", 51, 9)
    b.room((42, 15, 47, 20), G, CONCRETE, doors=[(47, 17)])                    # the smokehouse
    b.put("TableButcher", 44, 19, stuff=WOOD)
    b.put("Shelf", 43, 16, stuff=WOOD)
    b.items("WoodLog", [(45, 16), (46, 16)])
    field(b, (42, 8, 47, 12))
    fence(b, outline((41, 7, 48, 13)), gaps=[(48, 10)])

    b.room((63, 14, 73, 20), WOOD, PLANK, doors=[(63, 17), (68, 20)])         # the hall
    for x in (66, 70):
        b.put("Table2x2c", x, 15, stuff=WOOD)
        for z in (15, 16):
            b.put("DiningChair", x - 1, z, stuff=WOOD, rot="east")
            b.put("DiningChair", x + 2, z, stuff=WOOD, rot="west")
    b.put("Shelf", 64, 19, stuff=WOOD)
    b.put("ChessTable", 70, 19, stuff=WOOD)
    b.put("DiningChair", 71, 19, stuff=WOOD, rot="west")
    b.room((63, 8, 68, 12), WOOD, PLANK, doors=[(63, 10)])
    b.put("Bed", 67, 9, stuff=WOOD)
    b.put("Dresser", 65, 11, stuff=WOOD)
    b.item("Gun_Revolver", 66, 9)
    b.room((70, 8, 75, 12), WOOD, PLANK, doors=[(72, 12)])                    # the net store
    b.put("Shelf", 71, 9, stuff=WOOD)
    b.put("Shelf", 73, 9, stuff=WOOD)
    b.items("WoodLog", [(71, 10), (71, 11)])
    field(b, (77, 13, 84, 20))
    fence(b, outline((76, 12, 85, 21)), gaps=[(76, 17)])
    b.ground([(53, 22)], "WaterShallow")                  # the well on the square

    b.generator(74, 15)
    b.items("WoodLog", [(74, 17), (75, 17)])
    b.conduit((74, 14), (74, 14))
    b.conduit((73, 14), (63, 14), hidden=True)            # under the hall's back wall
    b.conduit((62, 14), (46, 14))                         # along the back lane, over the road
    b.conduit((55, 15), (55, 20), hidden=True)
    b.conduit((63, 15), (63, 20), hidden=True)
    b.conduit((73, 15), (73, 20), hidden=True)
    b.conduit((73, 21), (73, OZ + 1))                     # up to the fishing hut on the shore
    for x, z in ((54, 19), (54, 9), (46, 19), (64, 15), (72, 19), (67, 11), (74, 11), (56, 22), (62, 22),
                 (OX + 46, OZ + 4)):
        b.put("StandingLamp", x, z, power_on=True)


def boathouses(b):
    """Two boathouses on the south-east shore with their slips and jetties, the generator, and the boatwright's cottage."""
    for x0 in (84, 91):
        b.room((x0, 45, x0 + 6, 51), WOOD, PLANK, doors=[(x0 + 3, 51), (x0 + 3, 45)])
        b.fill((x0 + 2, 52, x0 + 4, 56), PLANK)
        b.put("Shelf", x0 + 1, 47, stuff=WOOD, rot="east")
        b.items("WoodLog", [(x0 + 1, 49), (x0 + 1, 50)])
        b.barricade([(x0 + 3, 47), (x0 + 3, 48), (x0 + 3, 49)], WOOD)   # a hull on the slip
        b.put("StandingLamp", x0 + 5, 46, power_on=True)
    b.item("Steel", 89, 50)
    b.item("ComponentIndustrial", 96, 50)
    b.generator(98, 45)
    b.items("WoodLog", [(98, 47), (99, 47)])
    b.conduit((97, 45), (85, 45), hidden=True)            # along the boathouses' back walls
    b.room((94, 36, 100, 41), WOOD, PLANK, doors=[(97, 41)])                  # the boatwright's cottage
    b.put("Bed", 95, 39, stuff=WOOD)
    b.put("Shelf", 95, 37, stuff=WOOD)
    b.put("Table1x2c", 99, 37, stuff=WOOD)
    b.put("DiningChair", 98, 37, stuff=WOOD, rot="east")
    b.item("Gun_PumpShotgun", 99, 40)
    b.put("StandingLamp", 98, 40, power_on=True)


def mill(b):
    """The mill on the outflow's south bank: the mill house with its millstone, and the race beside it."""
    b.ground(line(110, 43, 110, 48), "WaterShallow")      # the race
    b.room((103, 42, 109, 48), G, PLANK, doors=[(103, 45), (106, 48)])
    b.put("TableStonecutter", 106, 43, stuff=STEEL)       # the millstone
    b.put("Shelf", 104, 47, stuff=WOOD)
    b.put("Bed", 108, 46, stuff=WOOD)
    b.items("WoodLog", [(108, 43), (108, 44)])
    b.put("StandingLamp", 104, 43, power_on=True)


def beacon(b):
    """The beacon on its islet off the headland, an open tower round its fire and lamp, and the headland's rock."""
    b.room((87, 64, 92, 68), G, FLAG, doors=[(92, 66)], door_stuff=WOOD, roof=None)
    b.generator(88, 66)
    b.put("StandingLamp", 91, 67, power_on=True)
    b.put("Bed", 90, 65, stuff=WOOD, rot="east")
    b.items("WoodLog", [(88, 65), (89, 65)])
    b.rock([c for c in rect_iter((100, 63, 106, 67)) if water(lake(*c)) is None and abs(c[0] - 103) + abs(c[1] - 65) < 4],
           "Slate", roof=None)
    b.chunks([(98, 64), (99, 67), (105, 62), (106, 68), (97, 62)], "ChunkSlate")


def lodge(b):
    """The woodcutters' lodge in the wood above the north shore, its generator and its log pile."""
    b.room((38, 88, 45, 93), WOOD, PLANK, doors=[(41, 88)])
    b.put("Bed", 39, 91, stuff=WOOD)
    b.put("Bed", 40, 91, stuff=WOOD)
    b.put("Table1x2c", 44, 90, stuff=WOOD)
    b.put("DiningChair", 43, 90, stuff=WOOD, rot="east")
    b.item("Gun_BoltActionRifle", 42, 92)
    b.put("StandingLamp", 39, 89, power_on=True)
    b.generator(35, 89)
    b.items("WoodLog", [(47, 89), (47, 90), (48, 89), (48, 90), (47, 91)])


def farm(b):
    """The citadel's home farm on the west side: a farmhouse and a stone byre on the lane, strip fields, a sheepfold."""
    b.room((13, 24, 21, 31), WOOD, PLANK, doors=[(13, 27)])
    b.wall(line(17, 24, 17, 31), WOOD)
    b.door(17, 28, WOOD)
    b.put("Table2x2c", 14, 29, stuff=WOOD)
    b.put("DiningChair", 16, 29, stuff=WOOD, rot="west")
    b.put("TableButcher", 15, 25, stuff=WOOD)
    b.put("Bed", 18, 29, stuff=WOOD)
    b.put("Bed", 19, 29, stuff=WOOD)
    b.put("Dresser", 19, 25, stuff=WOOD)
    b.item("Gun_PumpShotgun", 20, 27)
    b.room((13, 34, 24, 39), G, PLANK, doors=[(13, 36)])                      # the byre
    b.barricade([(16, 37), (16, 38), (19, 37), (19, 38), (22, 37), (22, 38)], WOOD)
    b.items("WoodLog", [(22, 35), (23, 35)])
    b.generator(22, 32)
    b.conduit((22, 31), (14, 31))
    for x, z in ((16, 30), (20, 30), (18, 35)):
        b.put("StandingLamp", x, z, power_on=True)
    for x0 in (14, 22, 30):
        field(b, (x0, 4, x0 + 5, 18))
    fence(b, outline((13, 3, 36, 19)), gaps=[(20, 19), (21, 19), (28, 19), (29, 19)])
    fence(b, outline((2, 24, 8, 34)), gaps=[(8, 29)], stuff=G)               # the sheepfold
    b.room((3, 31, 5, 33), WOOD, None, doors=[(4, 31)])  # and its shelter


def mortars(b):
    """Two mortar pits on the island behind the citadel's north wall, their lamps, and a roofed niche for the shells."""
    for x in (OX + 31, OX + 34):
        b.mortar(x, OZ + 37)
    b.sandbags([(OX + 30, OZ + 37), (OX + 31, OZ + 39), (OX + 33, OZ + 37), (OX + 36, OZ + 37)])
    for x in (OX + 30, OX + 33):
        b.put("StandingLamp", x, OZ + 38, power_on=True)
    b.wall([(OX + 39, OZ + 36)], G)
    b.roof(rect_iter((OX + 37, OZ + 36, OX + 38, OZ + 37)))
    b.items("Shell_HighExplosive", [(OX + 37, OZ + 37), (OX + 38, OZ + 37), (OX + 38, OZ + 36)])
    b.items("Shell_HighExplosive", [(OX + 26, OZ + 36), (OX + 27, OZ + 36), (OX + 28, OZ + 36)])   # a ready stack by the wall


def country(b, wilds):
    land = Country(b, wilds, open=[(OX, OZ, OX + 54, OZ + 49), (14, 40, 27, 60)])
    land.woods((1, 78, 118, 98), 0.22, 0.9)               # the woods along the north shore
    land.woods((1, 52, 20, 98), 0.2, 0.9)                 # and down the west side
    land.woods((96, 66, 118, 98), 0.2, 0.9)
    land.woods((84, 1, 118, 30), 0.12, 0.8)
    land.woods((1, 1, 40, 46), 0.03, 0.5)
    for rect in ((1, 1, OX - 1, 98), (OX + 55, 1, 118, 98), (OX, 1, OX + 54, OZ - 1), (OX, OZ + 50, OX + 54, 98)):
        land.woods(rect, 0.012, 0.0)
        land.stones(rect, 0.006)
    land.stones((1, 78, 118, 98), 0.01)


def build():
    citadel = core()
    b = Builder("heronmere_citadel", W, H)
    b.zones(
        defender_cells=[(x + OX, z + OZ) for x, z in citadel.defender_cells] + [(16, 49), (16, 51)],
        attacker_edges=citadel.attacker_edges,
        colony_center=(citadel.colony_center[0] + OX, citadel.colony_center[1] + OZ))
    wilds = Wilds(b, SEED)
    ground(b, wilds)
    streams(b, wilds)
    roads(b, wilds)
    b.stamp(citadel, OX, OZ)
    flood(b)
    mortars(b)
    barbican(b)
    village(b)
    boathouses(b)
    mill(b)
    beacon(b)
    lodge(b)
    farm(b)
    country(b, wilds)
    wilds.landscape(("Plant_TreeWillow", "Plant_TreeCypress"), "Riverbank", [
        ("MossyTerrain", 12, [(32, 40), (29, 62), (17, 77), (31, 90)]),
        ("MarshyTerrain", 7, [(75, 16), (87, 25), (94, 43)]),
        ("GrasslandSoil", 13, [(39, 93), (64, 88), (87, 95), (112, 86)]),
    ])
    return b
