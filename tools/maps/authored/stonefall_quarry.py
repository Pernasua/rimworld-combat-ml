"""Stonefall Quarry: an open pit in a granite massif, with its haul road, cottages and old workings, 120 by 100.

The massif runs across the north of the map and down its east side. The pit is cut into it,
and three ways lead in through the rock. The haul road is wide, bends twice and ends at the
sandbags of the pit mouth. The south gully is two cells wide and comes out behind the
workers' huts. The old adit is one cell wide, roofed, and ends at a wooden door beside the
foreman's office. Inside the pit: the cutting yard, the powder magazine, the camp, the armory
keyed into the face behind it, and a flooded cut.

Outside, the haul road runs on west to the map edge. Some twenty-five cells out it passes
the gatehouse: a boom between two piers, the guardroom north of the road, a sandbagged turret
pit south of it, and the weighbridge with its weigh house. A wire crosses the road there.
North of the road lie the stone yard and the cutters' shed. South of it stand the crusher
shed, with its chemfuel drums stacked in the open, and the workers' lane down to a row of
five cottages and their potato gardens. In the ridge to the north-west is the old pit,
flooded deep and ringed by rock, reached by its ramp past the abandoned engine house. The
gully track runs south between two spoil heaps, and a track leaves it east to the powder
store dug into a knoll, well away from the camp. Scrub grows on the low ground.
"""
import math

from tools.maps.authored.builder import Builder, ellipse, line, outline, rect_iter
from tools.maps.authored.grounds import Country, fence, field
from tools.maps.authored.wilds import Wilds, noise

G, STEEL, WOOD = "BlocksGranite", "Steel", "WoodLog"
CONCRETE, PLANK = "Concrete", "WoodPlankFloor"
W, H = 120, 100
OX, OZ = 38, 26                                           # where the quarry's own map sits in the large one
SEED = 7741
# The massif's edge: the row it starts at for each column west of the quarry, the column for each row below it.
NORTH = [(0, 84), (8, 80), (18, 78), (28, 81), (36, 79), (42, 78), (47, 77)]
EAST = [(20, 124), (26, 119), (29, 108), (31, 100), (33, 95)]


def swath(points, half):
    """Every cell within `half` of the polyline through the points."""
    cells = set()
    for (x0, z0), (x1, z1) in zip(points, points[1:]):
        steps = max(abs(x1 - x0), abs(z1 - z0)) * 2 or 1
        for i in range(steps + 1):
            px, pz = x0 + (x1 - x0) * i / steps, z0 + (z1 - z0) * i / steps
            r = int(math.ceil(half))
            for dx in range(-r, r + 1):
                for dz in range(-r, r + 1):
                    if dx * dx + dz * dz <= half * half + 0.01:
                        cells.add((round(px) + dx, round(pz) + dz))
    return cells


def core():
    """The pit and the ground just outside the massif, as a map of its own."""
    W, H = 55, 50                                         # the quarry's own map; the module's W, H are the large one
    b = Builder("stonefall_quarry", W, H)

    # ---- the massif: everything behind two ragged faces --------------------
    massif = set()
    for z in range(H):
        for x in range(W):
            west = 9 + round(1.4 * math.sin(z * 0.55 + 0.4))
            south = 8 + round(1.3 * math.sin(x * 0.5 + 1.2))
            if x >= west and z >= south:
                massif.add((x, z))
    pit = set(ellipse(37, 27, 12, 10.5)) | set(ellipse(30, 22, 6, 5)) | set(ellipse(43, 34, 6, 5))
    road = swath([(7, 31), (14, 31), (18, 26), (26, 26)], 1.6)
    gully = swath([(31, 6), (29, 10), (33, 14), (34, 18)], 0.9)
    adit = [(x, 16) for x in range(8, 19)] + [(18, 17), (19, 17), (19, 18), (20, 18), (21, 18), (22, 18), (23, 18)]
    pit |= {(25, 18), (26, 18)}                           # the ledge the adit door opens onto
    pit -= {(24, 22), (43, 39)}                           # ellipse tips that would be dead pockets
    open_ground = {c for c in pit | road | gully if 0 <= c[0] < W - 3 and 0 <= c[1] < H - 3}
    b.rock(sorted(massif - open_ground - set(adit)))
    b.ground(sorted(open_ground & massif), "Gravel")
    b.ground(adit, "Gravel")
    b.roof(adit, "RoofRockThick")
    b.door(24, 18, WOOD)                                  # the adit's end
    b.fill((0, 30, 8, 32), "Gravel")                      # the haul road outside
    b.fill((30, 0, 32, 7), "Gravel")

    # ---- the pit mouth: where the road comes in ----------------------------
    b.sandbags([(27, 24), (27, 25), (27, 27), (27, 28), (28, 23), (28, 29)])
    b.turret(29, 23)
    b.turret(29, 29)
    b.barricade([(22, 25), (23, 27), (19, 26)], WOOD)     # carts left on the road

    # ---- foreman's office, by the adit door --------------------------------
    b.room((25, 19, 30, 22), WOOD, PLANK, doors=[(30, 21)])
    b.put("Table1x2c", 26, 20, stuff=WOOD)
    b.put("DiningChair", 27, 20, stuff=WOOD, rot="west")
    b.put("ShelfSmall", 29, 20, stuff=WOOD)
    b.item("Gun_Revolver", 28, 21)
    b.item("Gun_PumpShotgun", 28, 20)
    b.item("Apparel_SimpleHelmet", 27, 21, stuff=STEEL)

    # ---- the cutting yard --------------------------------------------------
    b.fill((31, 26, 37, 31), CONCRETE)
    b.put("TableStonecutter", 33, 30, stuff=STEEL)
    b.put("TableStonecutter", 33, 27, stuff=STEEL)
    b.chunks([(36, 27), (36, 28), (37, 28), (36, 30), (37, 31), (35, 31), (31, 29)])
    b.items("Steel", [(31, 31), (32, 31)])

    # ---- powder magazine: stone, one steel door ----------------------------
    b.room((40, 19, 45, 23), G, CONCRETE, doors=[(42, 23)], door_stuff=STEEL)
    b.items("Shell_HighExplosive", [(41, 20), (42, 20), (43, 20)])
    b.items("Chemfuel", [(44, 20), (44, 21)])
    b.put("StandingLamp", 44, 22, power_on=True)

    # ---- generator shed, against the magazine wall -------------------------
    b.room((35, 19, 40, 23), WOOD, CONCRETE, doors=[(37, 23)])
    b.generator(36, 20)
    b.put("Battery", 39, 20)

    # ---- the gully yard: between the office and the shed -------------------
    b.sandbags([(31, 20), (32, 20), (34, 20)])
    b.turret(33, 21)
    b.put("StandingLamp", 34, 22, power_on=True)

    # ---- the camp ----------------------------------------------------------
    b.room((39, 28, 44, 32), WOOD, PLANK, doors=[(39, 29)])
    for x in (41, 42, 43):
        b.put("Bed", x, 30, stuff=WOOD)
    b.put("StandingLamp", 40, 31, power_on=True)
    b.room((38, 34, 44, 38), WOOD, PLANK, doors=[(41, 34)])
    b.put("Table2x2c", 40, 36, stuff=WOOD)
    b.put("DiningChair", 39, 36, stuff=WOOD, rot="east")
    b.put("DiningChair", 42, 37, stuff=WOOD, rot="west")
    b.items("MedicineHerbal", [(43, 35), (43, 36)])
    b.item("Gun_BoltActionRifle", 39, 35)
    b.put("StandingLamp", 39, 37, power_on=True)
    b.put("StandingLamp", 38, 31, power_on=True)          # outside, at the corner of the bunk room

    # ---- the armory: stone, keyed into the face behind the camp ------------
    b.room((30, 32, 38, 37), G, CONCRETE, doors=[(34, 32)], door_stuff=STEEL)
    b.put("Shelf", 32, 36, stuff=STEEL)
    b.put("Shelf", 35, 36, stuff=STEEL)
    b.put("StandingLamp", 37, 36, power_on=True)
    b.items("Gun_AssaultRifle", [(32, 35), (33, 35)])
    b.items("Gun_BoltActionRifle", [(32, 34), (33, 34)])
    b.item("Gun_PumpShotgun", 35, 34)
    b.item("Gun_HeavySMG", 36, 34)
    b.item("Weapon_GrenadeFrag", 35, 35)
    b.item("Weapon_GrenadeMolotov", 36, 35)
    b.item("MeleeWeapon_Gladius", 32, 33, stuff=STEEL)
    b.item("MeleeWeapon_Knife", 33, 33, stuff=STEEL)
    b.items("Apparel_ArmorRecon", [(31, 33), (31, 34), (31, 35)])                   # the kit against the side walls
    for z in (33, 34, 35):
        b.item("Apparel_SimpleHelmet", 37, z, stuff=STEEL)
    b.item("Apparel_SmokepopBelt", 31, 36)

    # ---- the flooded cut ---------------------------------------------------
    b.ground(ellipse(46, 27, 2.0, 2.6), "WaterShallow")

    # ---- outside ------------------------------------------------------------
    b.trees([(2, 4), (5, 10), (1, 17), (4, 23), (2, 36), (5, 41), (1, 46), (6, 47), (12, 3), (18, 1), (24, 4),
             (38, 2), (45, 4), (51, 2), (3, 28), (6, 34), (40, 5), (26, 1)])
    b.chunks([(4, 14), (6, 20), (3, 39), (15, 4), (22, 2), (36, 4), (48, 5), (7, 29), (34, 3), (5, 33)])

    # ---- lamps at the mouth, outside it on the road and inside behind the turret, and on the ledge ----
    b.put("StandingLamp", 25, 23, power_on=True)
    b.put("StandingLamp", 30, 29, power_on=True)
    b.put("StandingLamp", 30, 17, power_on=True)          # in a notch of the face, over the adit door and the gully's end

    # ---- wiring ------------------------------------------------------------
    b.conduit((37, 22), (37, 24), (30, 24), (30, 28))     # out of the shed door and across the yard to the mouth
    b.conduit((37, 22), (39, 22))                         # the battery onto the generator
    b.conduit((30, 24), (30, 19))                         # down the office wall to the ledge
    b.conduit((37, 24), (39, 24), (39, 33))               # to the camp and the armory

    b.zones(
        defender_cells=[(28, 25), (28, 27), (29, 24), (29, 28), (31, 25), (32, 21), (34, 21), (37, 25),
                        (40, 26), (38, 30), (41, 33), (32, 23)],
        attacker_edges=["west", "south"],
        colony_center=(35, 25))
    return b


def along(points, t):
    """The polyline through the points read at t, held level beyond its ends."""
    for (t0, v0), (t1, v1) in zip(points, points[1:]):
        if t <= t1:
            return v0 + (v1 - v0) * max(0, t - t0) / (t1 - t0)
    return points[-1][1]


def massif(x, z):
    """Whether the massif covers a cell: straight on from the quarry's rock beside it, with a ragged face elsewhere."""
    if (x >= OX + 10 and z >= OZ + 50) or (x >= OX + 55 and z >= OZ + 8):
        return True
    rough = 6 * noise(SEED, x, z, 5) - 3
    return z + rough >= along(NORTH, x) or x + rough >= along(EAST, z)


def ground(b, wilds):
    quarry = set(rect_iter((OX, OZ, OX + 54, OZ + 49)))

    # ---- the old pit: deep water in the ridge, an old ramp down to a landing ----
    pit = set(wilds.blob(23, 88, 6, 4.2, rough=0.2))
    landing = set(wilds.blob(19, 84, 2.2, 1.6, rough=0.2))
    ramp = set(wilds.band([(13, 73), (16, 79), (19, 83)], 2.6))
    b.ground(sorted(pit), "WaterDeep")
    b.ground(sorted(landing - pit), "WaterShallow")

    # ---- roads and tracks ---------------------------------------------------
    b.ground(sorted(ramp - pit - landing), "Gravel")
    b.fill((0, OZ + 30, OX - 1, OZ + 32), "Gravel")       # the haul road, up to the quarry's own stretch
    b.fill((OX + 30, 0, OX + 32, OZ - 1), "Gravel")       # the gully track, down to the south edge
    b.fill((29, 56, 32, 58), CONCRETE)                    # the weighbridge's slab, the width of the road
    b.fill((27, 45, 28, 55), "Gravel")                    # the track down to the crusher
    b.fill((1, 24, 32, 25), "Gravel")                     # the cottage row
    b.fill((13, 26, 14, 55), "Gravel")                    # the workers' lane up to the haul road
    track = set(wilds.band([(71, 12), (85, 10), (98, 9), (104, 9)], 2.0))
    b.ground(sorted(track), "Gravel")                     # the powder track

    # ---- spoil: the heaps either side of the gully track, at the old ramp's foot, by the crusher ----
    heaps = wilds.blob(56, 15, 6.5, 4, rough=0.35) + wilds.blob(82, 14, 6, 4, rough=0.35)
    heaps += wilds.blob(20, 70, 3.4, 2.2, rough=0.3)
    b.ground(heaps + wilds.blob(19, 39, 2.6, 2.4, rough=0.3), "Gravel")

    # ---- rock: the massif, the knoll in the south-east, rubble on the heaps ----
    rock = {(x, z) for x in range(W) for z in range(H) if massif(x, z)} - pit - landing - ramp - quarry - set(b.terrain)
    b.rock(sorted(rock))
    knoll = wilds.blob(111, 10, 6.5, 4.6, rough=0.35) + wilds.blob(115, 16, 3.6, 3, rough=0.3)
    b.rock(sorted(set(knoll) - set(b.terrain)))
    rubble = set(wilds.blob(54, 16, 3, 2, rough=0.45, grain=2) + wilds.blob(84, 15, 2.6, 1.8, rough=0.45, grain=2)
                 + wilds.blob(59, 13, 1.8, 1.3, rough=0.45, grain=2)) - quarry
    b.rock(sorted(rubble), roof=None)
    b.chunks(wilds.scatter(sorted(set(heaps) - track - rubble), 0.12))
    wilds.fill_pockets()


def gatehouse(b):
    """The gatehouse and the weighbridge: a boom between two piers, the guardroom, a turret pit, the weigh house."""
    b.wall([(20, 55), (20, 59)], G)                       # the gate piers
    b.barricade([(20, 56), (20, 57), (20, 58)], STEEL)    # the boom
    b.room((21, 60, 27, 65), G, CONCRETE, doors=[(24, 60)], door_stuff=STEEL)
    b.put("Bed", 22, 63, stuff=WOOD)
    b.put("Bed", 23, 63, stuff=WOOD)
    b.put("Table1x2c", 26, 61, stuff=WOOD)
    b.put("DiningChair", 25, 61, stuff=WOOD, rot="east")
    b.put("ShelfSmall", 26, 64, stuff=WOOD)
    b.item("Gun_BoltActionRifle", 22, 61)
    b.item("Gun_PumpShotgun", 23, 61)
    b.item("MedicineHerbal", 25, 64)
    b.put("StandingLamp", 26, 63, power_on=True)
    b.sandbags([c for c in outline((20, 48, 26, 53)) if c not in ((26, 50), (26, 51))])
    b.turret(23, 51)
    b.generator(21, 49)
    b.put("StandingLamp", 25, 52, power_on=True)          # in the turret pit
    b.put("StandingLamp", 19, 54, power_on=True)          # outside the boom
    b.put("StandingLamp", 28, 59, power_on=True)          # inside it, by the weighbridge
    b.room((29, 48, 35, 53), WOOD, PLANK, doors=[(32, 53)])                       # the weigh house
    b.put("Table1x2c", 30, 51, stuff=WOOD)
    b.put("DiningChair", 31, 51, stuff=WOOD, rot="west")
    b.put("ShelfSmall", 34, 52, stuff=WOOD)
    b.items("Steel", [(34, 49), (33, 49)])
    b.item("Gun_Revolver", 30, 49)
    b.put("StandingLamp", 34, 50, power_on=True)
    b.conduit((23, 50), (29, 50))                         # out through the gap in the sandbags to the weigh house
    b.conduit((27, 50), (27, 60))                         # and across the road to the guardroom


def stone_yard(b):
    """The stone yard north of the road: the cutters' shed and the chunks stacked in rows to be dressed."""
    b.room((27, 68, 36, 74), G, CONCRETE, doors=[(31, 68)])
    b.put("TableStonecutter", 29, 73, stuff=STEEL)
    b.put("TableStonecutter", 33, 73, stuff=STEEL)
    b.put("TableStonecutter", 28, 70, stuff=STEEL, rot="east")
    b.put("Shelf", 34, 69, stuff=WOOD)
    b.chunks([(35, 72), (35, 71), (31, 72), (30, 70)])
    b.put("StandingLamp", 28, 72, power_on=True)
    b.chunks([(x, z) for z in (61, 63, 65) for x in range(28, 36) if x != 31])
    fence(b, line(37, 60, 37, 67))                        # the guardroom's wall closes the yard's other side
    b.conduit((27, 60), (27, 70))                         # on up from the gatehouse wire


def crusher(b):
    """The crusher shed south of the road, its chemfuel generator, and the drums stacked in the open beside it."""
    b.room((22, 35, 33, 44), STEEL, CONCRETE, doors=[(28, 44)], door_stuff=STEEL)
    b.put("TableMachining", 24, 42, power_on=True)        # the crushers
    b.put("TableMachining", 24, 38, power_on=True)
    b.generator(31, 36, "ChemfuelPoweredGenerator")
    b.put("Shelf", 30, 43, stuff=STEEL)
    b.chunks([(26, 42), (26, 41), (23, 40), (24, 40), (26, 38)])
    b.items("Steel", [(32, 41), (32, 42)])
    b.put("StandingLamp", 29, 39, power_on=True)
    b.conduit((30, 37), (27, 37), (27, 41), hidden=True)
    b.items("Chemfuel", [(20, 41), (20, 42), (19, 41), (19, 42), (20, 43)])       # the fuel store, out in the open
    b.sandbags([(18, 40), (18, 41), (18, 42), (18, 43), (19, 44)])


def cottages(b):
    """The workers' cottages, a row of five on their lane, each with its potato garden across it."""
    for x0 in (2, 8, 16, 22, 28):
        b.room((x0, 26, x0 + 4, 31), WOOD, PLANK, doors=[(x0 + 2, 26)])
        b.put("Bed", x0 + 1, 29, stuff=WOOD)
        field(b, (x0, 17, x0 + 4, 22))
    b.put("Dresser", 4, 30, stuff=WOOD)
    b.item("Gun_Revolver", 3, 27)
    b.put("Bed", 11, 29, stuff=WOOD)
    b.item("MeleeWeapon_Knife", 9, 27, stuff=STEEL)
    b.put("Table1x2c", 19, 29, stuff=WOOD)
    b.put("DiningChair", 18, 30, stuff=WOOD, rot="east")
    b.put("Dresser", 24, 30, stuff=WOOD)
    b.item("Gun_PumpShotgun", 25, 27)
    b.put("ShelfSmall", 31, 30, stuff=WOOD)
    b.item("MedicineHerbal", 31, 27)
    for x, z in ((5, 29), (10, 30), (19, 28), (25, 29), (31, 29)):
        b.put("StandingLamp", x, z, power_on=True)
    b.conduit((27, 37), (27, 25))                         # down from the crusher's generator
    b.conduit((5, 25), (31, 25))                          # along the row, under the doorsteps


def engine_house(b):
    """The old engine house at the foot of the ramp, that pumped the old pit dry while it was worked."""
    b.room((7, 68, 12, 73), G, CONCRETE, doors=[(12, 70)])
    b.put("Wall", 9, 73, stuff=G, replace=True, hp_ratio=0.4)
    b.put("Shelf", 8, 72, stuff=STEEL)
    b.items("Steel", [(11, 72), (11, 71)])
    b.item("ComponentIndustrial", 8, 69)
    b.chunks([(10, 69)])


def powder_store(b):
    """The powder store dug into the knoll, well away from the camp, with a blast wall before its door."""
    b.carve(rect_iter((107, 8, 109, 10)), CONCRETE)
    b.door(106, 9, STEEL)
    b.items("Shell_HighExplosive", [(108, 10), (109, 10), (109, 9)])
    b.items("Chemfuel", [(108, 8), (109, 8)])
    b.items("Weapon_GrenadeFrag", [(107, 10), (107, 8)])
    b.sandbags([(102, 8), (102, 9), (102, 10)])


def country(b, wilds):
    land = Country(b, wilds, open=[(34, 20, 92, 80)])    # the face and the gully mouth keep a clear field of fire

    def grove(outline_cells, share, clump=0.8):
        """Trees over the bare ground inside a ragged outline."""
        inside = set(outline_cells)
        b.trees(wilds.scatter([c for c in land.bare((1, 1, W - 2, H - 2)) if c in inside and c not in land.open],
                              share, clump))

    grove(wilds.blob(18, 7, 20, 9, rough=0.35), 0.16, 0.9)                    # scrub on the low ground
    grove(wilds.blob(98, 20, 14, 7, rough=0.4), 0.1, 0.8)                     # scrub under the massif
    grove(wilds.blob(7, 64, 8, 12, rough=0.35), 0.12)                         # the ridge foot
    land.woods((1, 1, 118, 98), 0.012, 0.0)               # loose trees everywhere else
    land.stones((1, 1, 118, 98), 0.006)
    land.stones((48, 8, 90, 22), 0.05)                    # stones thrown wide of the heaps


def build():
    pit = core()
    b = Builder("stonefall_quarry", W, H)
    b.zones(
        defender_cells=[(x + OX, z + OZ) for x, z in pit.defender_cells] + [(24, 49), (22, 52)],
        attacker_edges=pit.attacker_edges,
        colony_center=(pit.colony_center[0] + OX, pit.colony_center[1] + OZ))
    wilds = Wilds(b, SEED)
    ground(b, wilds)
    b.stamp(pit, OX, OZ)
    gatehouse(b)
    stone_yard(b)
    crusher(b)
    cottages(b)
    engine_house(b)
    powder_store(b)
    country(b, wilds)
    wilds.landscape(("Plant_TreePine", "Plant_TreePoplar"), "Mud", [
        ("DryLakeBed", 12, [(7, 13), (24, 11), (44, 15), (57, 27)]),
        ("Gravel", 10, [(3, 77), (17, 66), (44, 69), (65, 85)]),
        ("SoftSand", 6, [(10, 36), (30, 44), (43, 42), (54, 54)]),
    ])
    return b
