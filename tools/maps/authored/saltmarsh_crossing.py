"""Saltmarsh Crossing: a palisaded river town, its two crossings and the salt marsh round it, 120 by 100.

The river runs the length of the map. On its dry east bank stands the town: a stone gatehouse
at the open west gate, a market square with a fountain, a tavern, a chapel built into the
palisade, a smithy, the store that keeps the town's arms, a clinic and two cottages. A plank
bridge leads to the gatehouse, with the west bank's power run across it on the open deck; a
shallow ford further south leads round to the south gate; a postern opens north onto the
ferry road. Lamps light the three gates, the square and the larger rooms.

Beyond the town's strip of fields the west bank is salt marsh: the fleet, a creek that leaves
the river above the town and rejoins it below, with pools, feeder creeks and wooded hummocks
on either side of it. The west road crosses the marsh as a gravel causeway, and at its plank
bridge over the fleet a toll house and a sandbagged gun pit hold it. South of the fleet lie
the salt pans and the boiling house with its fuel yard, on the salt road; north of it the
fishermen's hamlet, whose lane runs down onto the ferry stage. Across the water stand the
ferry house, the town's wharf below the walls, a farmstead with its fields, pigsty and
paddock, the burying ground outside the chapel wall, an orchard, and the north fields under
the wood and its knoll.
"""
import math

from tools.maps.authored.builder import Builder, line, outline, rect_iter
from tools.maps.authored.grounds import Country, fence, field
from tools.maps.authored.wilds import Wilds, noise

G, SAND, LIME, STEEL, WOOD = "BlocksGranite", "BlocksSandstone", "BlocksLimestone", "Steel", "WoodLog"
FLAG, CONCRETE, PLANK, STERILE = "FlagstoneGranite", "Concrete", "WoodPlankFloor", "SterileTile"
W, H = 120, 100
OX, OZ = 28, 30                                           # where the town's own map sits in the large one
SEED = 3907
FORD = range(8, 13)
# The fleet: the marsh's main creek, out of the river above the town, round its west side and back in below it.
FLEET = [(46, 85), (38, 85), (29, 86), (21, 83), (16, 76), (14, 68), (12, 60), (12, 53), (14, 45), (13, 38),
         (14, 31), (19, 27), (27, 25), (34, 24), (41, 21)]


def river_centre(z):
    return 18 + round(2 * math.sin(z * 0.22))


def core():
    """The town, its bridge and ford and a strip of each bank, as a map of its own."""
    b = Builder("saltmarsh_crossing", 55, 50)

    # ---- roads and tracks (laid first so the river and the buildings cut them) ----
    b.fill((0, 25, 26, 27), "Gravel")                     # the west road and the bridgehead
    b.fill((11, 8, 26, 12), "Gravel")                     # the ford's approaches
    b.fill((24, 2, 26, 12), "Gravel")                     # the track round to the south gate
    b.fill((26, 2, 41, 3), "Gravel")
    b.fill((39, 4, 40, 19), "Gravel")                     # south lane
    b.fill((28, 17, 50, 18), "Gravel")                    # lane south of the square
    b.fill((28, 19, 44, 19), "Gravel")
    b.fill((28, 33, 46, 33), "Gravel")                    # lane north of the square
    b.fill((43, 19, 44, 33), "Gravel")                    # lane to the chapel
    b.fill((33, 34, 34, 44), "Gravel")                    # the alley behind the tavern
    b.fill((27, 25, 33, 27), FLAG)                        # main street
    b.fill((34, 20, 42, 32), FLAG)                        # market square
    b.fill((3, 8, 10, 13), "SoilRich")                    # fields
    b.fill((3, 15, 11, 20), "SoilRich")
    b.fill((2, 30, 5, 33), "SoilRich")
    b.fill((47, 34, 50, 44), "SoilRich")                  # the orchard

    # ---- river, ford, bridge and jetty ------------------------------------
    for z in range(b.h):
        c = river_centre(z)
        for x in range(c - 2, c + 4):
            deep = (c - 1 <= x <= c + 2) and z not in FORD
            b.ground([(x, z)], "WaterDeep" if deep else "WaterShallow")
    b.bridge(rect_iter((15, 25, 20, 27)))                 # the bridge deck
    b.bridge(rect_iter((22, 36, 23, 36)))                 # a jetty

    # ---- west bank: toll hut, barn, a sandbagged watch post ---------------
    b.room((7, 29, 11, 33), WOOD, PLANK, doors=[(9, 29)])
    b.put("Table1x2c", 8, 31, stuff=WOOD)
    b.put("DiningChair", 9, 31, stuff=WOOD, rot="west")
    b.put("Bed", 10, 31, stuff=WOOD)
    b.sandbags([(12, 24), (13, 24), (12, 28), (13, 28)])
    b.room((3, 36, 11, 44), WOOD, CONCRETE, doors=[(7, 36)])
    for x in (4, 9):
        b.put("Shelf", x, 43, stuff=WOOD)
        b.put("Shelf", x, 41, stuff=WOOD)
    b.items("WoodLog", [(4, 38), (5, 38)])
    b.chunks([(10, 38)])

    # ---- stone first: the gatehouse towers and the chapel -----------------
    b.room((27, 28, 31, 32), G, FLAG, doors=[(31, 30)], door_stuff=STEEL)      # guard room
    b.room((27, 20, 31, 24), G, CONCRETE, doors=[(31, 22)], door_stuff=STEEL)  # generator shed
    b.room((45, 19, 51, 32), LIME, FLAG, doors=[(45, 26)])                     # chapel

    # ---- palisade ----------------------------------------------------------
    b.wall(outline((27, 5, 51, 45)), WOOD)
    b.clear(line(27, 25, 27, 27))                         # the west gate stands open
    b.door(40, 5, WOOD)                                   # south gate
    b.door(38, 45, WOOD)                                  # north postern

    # ---- gatehouse ---------------------------------------------------------
    b.items("Gun_BoltActionRifle", [(28, 31), (29, 31)])
    b.item("Gun_Revolver", 28, 29)
    b.item("MeleeWeapon_LongSword", 29, 29, stuff=STEEL)
    b.item("Apparel_SimpleHelmet", 30, 31, stuff=STEEL)
    b.item("Weapon_GrenadeMolotov", 30, 29)
    b.generator(28, 21)
    b.put("Battery", 28, 23, rot="east")
    b.turret(33, 23)
    b.turret(33, 29)
    b.sandbags([(30, 25), (30, 27)])
    b.barricade([(24, 24), (24, 28)], WOOD)               # forward posts at the bridgehead
    b.barricade([(35, 25), (35, 27)], G)

    # ---- market square -----------------------------------------------------
    b.ground([(38, 26), (39, 26), (38, 27), (39, 27)], "WaterShallow")        # fountain
    for x, z in ((35, 22), (40, 22), (35, 30), (40, 30)):
        b.put("Shelf", x, z, stuff=WOOD)                  # stalls
    b.put("Table1x2c", 37, 21, stuff=WOOD, rot="east")
    b.put("Table1x2c", 37, 31, stuff=WOOD, rot="east")
    b.barricade([(41, 24), (41, 29)], WOOD)               # carts
    b.ground([(34, 32), (42, 20)], "Soil")
    b.trees([(34, 32), (42, 20)])

    # ---- tavern (north of the square) --------------------------------------
    b.room((35, 34, 46, 43), SAND, PLANK, doors=[(39, 34)])
    b.wall(line(42, 34, 42, 43), SAND)
    b.wall(line(42, 38, 46, 38), SAND)
    b.door(42, 36, WOOD)
    b.door(42, 41, WOOD)
    b.door(46, 40, WOOD)
    for x, z in ((37, 37), (37, 40)):
        b.put("Table2x2c", x, z, stuff=WOOD)
        b.put("DiningChair", x - 1, z, stuff=WOOD, rot="east")
        b.put("DiningChair", x + 2, z + 1, stuff=WOOD, rot="west")
    b.put("Table1x2c", 40, 42, stuff=WOOD, rot="east")    # the bar
    b.put("DiningChair", 40, 41, stuff=WOOD)
    b.put("ChessTable", 41, 35, stuff=WOOD)
    b.put("DiningChair", 40, 35, stuff=WOOD, rot="east")
    b.put("Bed", 44, 35, stuff=WOOD)
    b.put("Bed", 45, 35, stuff=WOOD)
    b.put("TableButcher", 44, 42, stuff=WOOD, rot="south")
    b.put("ShelfSmall", 45, 39, stuff=WOOD)

    # ---- chapel (east of the square), built into the palisade --------------
    b.put("Table1x2c", 48, 30, stuff=WOOD, rot="east")    # altar
    for z in (21, 23, 25, 27):
        for x in (46, 47, 49, 50):
            b.put("DiningChair", x, z, stuff=WOOD)        # pews
    b.wall([(47, 28), (49, 28)], LIME)                    # two piers before the altar

    # ---- smithy and store (south of the square) ----------------------------
    b.room((32, 8, 38, 16), G, CONCRETE, doors=[(35, 16)])
    b.put("ElectricSmithy", 34, 9)
    b.put("TableStonecutter", 37, 12, stuff=WOOD, rot="east")
    b.generator(33, 14)
    b.items("Steel", [(36, 9), (37, 9)])
    b.chunks([(37, 15)])
    b.room((41, 8, 51, 16), SAND, CONCRETE, doors=[(45, 16), (41, 12)])
    for x in (42, 47):
        b.put("Shelf", x, 15, stuff=WOOD)
    for x in (42, 45, 48):
        b.put("Shelf", x, 9, stuff=WOOD)
    # the store keeps the town's arms: guns before the shelves, armour and helmets down the east wall
    b.items("Gun_AssaultRifle", [(42, 10), (43, 10)])
    b.item("Gun_LMG", 46, 10)
    b.item("Gun_HeavySMG", 48, 10)
    b.item("Gun_PumpShotgun", 49, 10)
    b.item("Gun_Autopistol", 42, 14)
    b.item("Weapon_GrenadeFrag", 43, 14)
    b.item("Weapon_GrenadeMolotov", 44, 9)
    b.item("MeleeWeapon_Gladius", 47, 14, stuff=STEEL)
    b.item("MeleeWeapon_LongSword", 48, 14, stuff=STEEL)
    b.item("Apparel_SmokepopBelt", 50, 9)
    b.items("Apparel_ArmorRecon", [(50, 10), (50, 11), (50, 12)])
    b.items("Apparel_SimpleHelmet", [(50, 13), (50, 14), (50, 15)], stuff=STEEL)
    b.items("Steel", [(47, 12), (48, 12)])
    b.item("ComponentIndustrial", 49, 12)

    # ---- clinic and cottages (west side, backed onto the palisade) ---------
    b.room((27, 9, 32, 16), SAND, STERILE, doors=[(30, 16)])
    b.put("HospitalBed", 28, 10, stuff=STEEL)
    b.put("HospitalBed", 30, 10, stuff=STEEL)
    b.put("ShelfSmall", 28, 15, stuff=WOOD)
    b.items("MedicineHerbal", [(28, 13), (29, 13)])
    b.item("MedicineIndustrial", 28, 14)
    b.room((27, 34, 32, 38), WOOD, PLANK, doors=[(32, 36)])
    b.room((27, 38, 32, 42), WOOD, PLANK, doors=[(32, 40)])
    for z in (35, 39):
        b.put("Bed", 28, z, stuff=WOOD)
        b.put("Dresser", 30, z + 2, stuff=WOOD, rot="south")
    b.put("Table1x2c", 30, 35, stuff=WOOD)
    b.put("DiningChair", 31, 35, stuff=WOOD, rot="west")
    b.barricade([(39, 8), (40, 10)], WOOD)                # the south lane's checkpoints

    # ---- trees: the bank, the orchard, the commons -------------------------
    b.trees([(river_centre(z) - 4, z) for z in (16, 19, 22, 31, 34, 38, 42, 46)])
    b.trees([(2, 3), (6, 4), (10, 2), (1, 22), (5, 23), (1, 34), (14, 4), (8, 22), (13, 47), (6, 47), (1, 46)])
    b.trees([(24, 31), (25, 34), (24, 40), (25, 44), (24, 18), (25, 21), (24, 15)])
    b.trees([(30, 1), (36, 0), (46, 2), (52, 2), (53, 12), (53, 24), (53, 38), (46, 47), (33, 47), (53, 47)])
    b.trees([(48, 35), (50, 38), (48, 41), (50, 43), (29, 7), (36, 6), (47, 6)])
    b.chunks([(7, 24), (3, 28), (22, 14), (33, 1), (44, 1), (30, 44), (49, 6)])

    # ---- lamps: in the rooms, at the three gates, in the square, on the west bank ----
    for x, z in ((31, 10), (33, 12), (46, 15), (28, 37), (28, 41), (36, 35), (43, 39), (46, 20), (46, 31),
                 (26, 24), (33, 24), (33, 28), (41, 7), (41, 4), (39, 44), (37, 46), (34, 21), (42, 31),
                 (10, 37), (12, 30)):
        b.put("StandingLamp", x, z, power_on=True)

    # ---- wiring: an exposed run across the street to the second turret and on up behind the cottages,
    # along the lanes to the tavern, the chapel and the store, and over the bridge to the west bank ----
    b.conduit((30, 22), (32, 22), (32, 45), (39, 45))
    b.conduit((32, 33), (44, 33), (44, 16), (41, 16), (41, 8))
    b.conduit((42, 34), (42, 43), hidden=True)            # up the tavern's partition
    b.conduit((27, 23), (25, 23), (25, 25), (11, 25), (11, 36))

    b.zones(
        defender_cells=[(31, 25), (31, 27), (32, 26), (34, 26), (36, 24), (36, 28), (25, 25), (25, 27),
                        (39, 12), (40, 14), (37, 23), (37, 29)],
        attacker_edges=["west", "south"],
        colony_center=(37, 26))
    return b


def smooth(t):
    """Nought below nought, one above one, eased between."""
    t = min(1.0, max(0.0, t))
    return t * t * (3 - 2 * t)


def river(z):
    """Row z of the river in the large map: its west shallows, deep channel and east shallows, as columns.

    Through the town's rows it is the town's own river. Beyond them it keeps the same wander and eases
    away: west and wider, with a broad marshy margin, towards the estuary in the south; a little east in the north.
    """
    zc = z - OZ
    south, north = smooth(-zc / 26), smooth((zc - 49) / 16)
    wobble = (2 * noise(SEED, 0, z, 9) - 1) * (south + north)
    c = OX + 18 + round(2 * math.sin(zc * 0.22) - 7 * south + 3 * north + 1.5 * wobble)
    marsh, deep = round(3 * south + north), round(1.4 * south)
    return c - 2 - marsh, c - 1, c + 2 + deep, c + 3 + deep


def off_town(cells):
    """The cells clear of the town's rect and two cells round it: the marsh's water stops short of the town's own ground."""
    x0, z0, x1, z1 = OX - 2, OZ - 2, OX + 56, OZ + 51
    return [(x, z) for x, z in cells if not (x0 <= x <= x1 and z0 <= z <= z1)]


def ground(b, wilds):
    # ---- the marsh on the low west bank: the fleet, its feeders and the pools ----
    fleet = set(off_town(wilds.band(FLEET, 2.8, wobble=0.6)))
    b.ground(sorted(fleet), "WaterShallow")
    for points in ([(12, 66), (7, 68), (2, 66)], [(13, 41), (8, 43), (3, 40)], [(21, 84), (13, 87), (6, 86)],
                   [(15, 30), (9, 27), (3, 28)], [(14, 74), (8, 77), (5, 82)]):
        b.ground(off_town(wilds.band(points, 1.7, wobble=0.4)), "WaterShallow")
    for cx, cz, rx, rz in ((5, 74, 3.5, 2.4), (8, 61, 2.4, 1.8), (4, 49, 3, 2.2), (7, 35, 2.4, 2.8), (21, 73, 2.2, 1.6),
                           (20, 41, 2, 1.5), (8, 92, 4, 2.8), (15, 96, 3, 1.8), (3, 81, 2.4, 2), (31, 21, 2.4, 1.6),
                           (2, 20, 1.8, 2.4), (5, 56, 3.6, 2.6), (22, 34, 1.8, 1.4), (18, 92, 1.8, 1.4)):
        b.ground(off_town(wilds.blob(cx, cz, rx, rz, rough=0.35)), "WaterShallow")
    b.ground(wilds.blob(115, 28, 2.6, 1.9, rough=0.25), "WaterShallow")      # the farm pond
    b.ground(wilds.blob(110, 66, 2.4, 1.8, rough=0.25), "WaterShallow")      # the pond above the orchard

    # ---- the river, edge to edge, laid over the creeks' mouths ---------------
    for z in range(H):
        x0, d0, d1, x1 = river(z)
        b.ground(line(x0, z, x1, z), "WaterShallow")
        b.ground(line(d0, z, d1, z), "WaterDeep")

    # ---- roads on the marsh: the causeway, the salt road, the hamlet path ----
    causeway = list(rect_iter((0, 55, OX - 1, 57)))      # the west road, up to the town's own stretch
    b.bridge(c for c in causeway if c in fleet)           # the fleet bridge
    b.ground([c for c in causeway if c not in fleet], "Gravel")
    b.ground(wilds.band([(10, 25), (8, 34), (8, 45), (9, 54)], 2.0), "Gravel")   # the salt road
    path = wilds.band([(24, 88), (22, 80), (21, 72), (22, 66)], 1.6)
    b.bridge(c for c in path if c in fleet)               # the footbridge
    b.ground([c for c in path if c not in fleet], "Gravel")

    # ---- roads on the dry bank -----------------------------------------------
    b.fill((67, 0, 68, OZ - 1), "Gravel")                 # the south road, up to the town's track
    b.fill((59, 15, 66, 16), "Gravel")                    # the wharf track
    b.fill((69, 19, 111, 20), "Gravel")                   # the farm track, through to the farmyard
    b.fill((84, 8, 85, 18), "Gravel")                     # the lane between the fields
    b.fill((99, 21, 100, 84), "Gravel")                   # the back lane, up behind the town
    b.fill((66, 83, 98, 84), "Gravel")
    b.ground(wilds.band([(66, OZ + 50), (63, 82), (river(89)[3] + 5, 84)], 1.8), "Gravel")    # the ferry road

    # ---- the one knoll on the dry bank, in the north-east wood ------------------
    b.rock(wilds.blob(109, 81, 4.5, 3.2, rough=0.3), "Slate", roof=None)
    wilds.fill_pockets()


def seams(b):
    """The two places the large map's tracks run onto the town's own ground."""
    b.fill((67, OZ, 68, OZ + 1), "Gravel")                # the south road's last cells, up to the track round to the south gate
    b.fill((66, OZ + 46, 66, OZ + 49), "Gravel")          # out of the north postern


def tollhouse(b):
    """The picket on the causeway at the fleet bridge: a toll house north of it, a gun pit south of it, a chicane on it."""
    b.room((18, 59, 25, 65), G, PLANK, doors=[(21, 59), (22, 65)], door_stuff=STEEL)
    b.put("Bed", 24, 60, stuff=WOOD)
    b.put("Bed", 24, 63, stuff=WOOD)
    b.put("Table1x2c", 19, 61, stuff=WOOD)
    b.put("DiningChair", 20, 61, stuff=WOOD, rot="west")
    b.put("Shelf", 19, 64, stuff=WOOD)
    b.item("Gun_BoltActionRifle", 20, 63)
    b.item("Gun_PumpShotgun", 19, 63)
    b.item("MedicineHerbal", 23, 60)
    b.items("Steel", [(23, 64), (23, 61)])               # the takings
    b.put("StandingLamp", 19, 60, power_on=True)
    b.sandbags([c for c in outline((18, 47, 25, 52)) if c not in ((25, 49), (25, 50))])
    b.generator(19, 48)
    b.turret(22, 50)
    b.items("WoodLog", [(23, 48), (24, 48)])
    b.put("StandingLamp", 19, 51, power_on=True)
    b.barricade([(16, 56), (16, 57), (19, 55), (19, 56)], STEEL)
    b.sandbags([(16, 59), (16, 60), (16, 61), (16, 62)])
    b.put("StandingLamp", 17, 58, power_on=True)
    b.conduit((21, 49), (26, 49), (26, 58), (21, 58), (21, 59))    # out of the pit and over the causeway to the house


def saltworks(b):
    """The salt pans below the town: eight pans in two rows on plank walks, the sluice, the boiling house and its fuel."""
    b.fill((5, 4, 29, 16), PLANK)
    for x in (6, 12, 18, 24):
        for z in (5, 11):
            b.fill((x, z, x + 4, z + 4), "WaterShallow")
    b.fill((30, 13, 36, 13), "WaterShallow")             # the sluice from the river, under the east walk
    b.room((6, 18, 15, 24), SAND, CONCRETE, doors=[(10, 18), (10, 24)])
    b.generator(7, 22)                                    # the furnace
    b.put("ElectricStove", 12, 23, power_on=True)         # the boiling pan
    b.put("Shelf", 13, 19, stuff=WOOD)
    b.items("WoodLog", [(7, 19), (8, 19), (7, 20)])
    b.put("Table1x2c", 14, 21, stuff=WOOD)
    b.put("DiningChair", 13, 21, stuff=WOOD, rot="east")
    b.put("StandingLamp", 9, 21, power_on=True)
    b.fill((10, 17, 10, 17), PLANK)
    fence(b, outline((18, 18, 24, 23)), gaps=[(18, 20)])  # the fuel yard
    b.items("WoodLog", [(19, 19), (20, 19), (21, 19), (19, 22), (20, 22)])
    b.items("Chemfuel", [(22, 21), (23, 21), (23, 22)])


def hamlet(b):
    """The fishermen's hamlet on the west bank above the town: two cottages and the net loft on a lane down to the ferry."""
    b.fill((24, 88, 46, 89), "Gravel")
    for x0 in (27, 34):
        b.room((x0, 90, x0 + 5, 95), WOOD, PLANK, doors=[(x0 + 2, 90)])
        b.put("Bed", x0 + 1, 93, stuff=WOOD)
        b.put("Table1x2c", x0 + 4, 92, stuff=WOOD)
        b.put("DiningChair", x0 + 3, 92, stuff=WOOD, rot="east")
        b.item("MeleeWeapon_Knife", x0 + 1, 91, stuff=STEEL)
        b.put("StandingLamp", x0 + 4, 94, power_on=True)
    b.put("Dresser", 29, 94, stuff=WOOD)
    b.item("Gun_BoltActionRifle", 36, 94)
    b.room((41, 90, 46, 97), WOOD, PLANK, doors=[(43, 90), (46, 94)])
    b.put("TableButcher", 43, 96, stuff=WOOD)
    b.put("Shelf", 42, 93, stuff=WOOD, rot="east")
    b.put("Shelf", 45, 93, stuff=WOOD, rot="east")
    b.items("WoodLog", [(45, 91), (42, 95)])
    b.put("StandingLamp", 45, 96, power_on=True)
    b.generator(33, 96)                                   # behind the cottages, with its wood
    b.items("WoodLog", [(35, 97), (36, 97)])
    b.conduit((35, 96), (41, 96))
    b.bridge(line(47, 94, river(94)[1], 94))              # the net loft's jetty
    for z in (88, 89):
        b.bridge(line(47, z, river(z)[1], z))             # the ferry stage, at the end of the lane


def ferry(b):
    """The ferry house on the east bank, its stage, and the road up from the north postern."""
    fx = river(89)[3] + 2
    for z in (88, 89):
        b.bridge(line(river(z)[2], z, fx - 1, z))
    b.room((fx, 85, fx + 6, 91), WOOD, PLANK, doors=[(fx, 88), (fx + 3, 85)])
    b.put("Bed", fx + 5, 89, stuff=WOOD)
    b.put("Table1x2c", fx + 2, 90, stuff=WOOD, rot="east")
    b.put("DiningChair", fx + 2, 89, stuff=WOOD)
    b.put("Shelf", fx + 5, 87, stuff=WOOD, rot="east")
    b.item("Gun_Revolver", fx + 1, 86)
    b.item("WoodLog", fx + 4, 86)
    b.put("StandingLamp", fx + 1, 90, power_on=True)
    b.wire((OX + 39, OZ + 45), (fx + 3, 85))              # out along the palisade from the postern's run


def wharf(b):
    """The town's wharf on the east bank below the walls: a warehouse, a quay along the water and a jetty."""
    for z in range(10, 22):
        b.bridge(line(river(z)[2] + 1, z, 49, z))
    b.bridge(rect_iter((river(15)[2] - 1, 15, 49, 16)))
    b.room((50, 11, 58, 20), G, CONCRETE, doors=[(50, 16), (58, 16)], door_stuff=WOOD)
    for x, z in ((51, 19), (54, 19), (51, 12), (54, 12)):
        b.put("Shelf", x, z, stuff=WOOD)
    b.generator(56, 12, "ChemfuelPoweredGenerator")      # run off its own stock
    b.put("StandingLamp", 53, 12, power_on=True)
    b.items("Chemfuel", [(56, 14), (57, 14)])
    b.items("Steel", [(56, 19), (57, 19), (57, 18)])
    b.items("WoodLog", [(53, 19), (51, 17), (52, 17)])
    b.item("ComponentIndustrial", 55, 18)
    b.barricade([(48, 13), (48, 19)], WOOD)              # bollards and a cart on the quay
    b.barricade([(60, 13), (61, 13), (62, 18)], WOOD)


def farmstead(b):
    """The farm south-east of the town: house and barn across a yard, a pigsty, a paddock, the pond, two fields."""
    for rect in ((72, 9, 83, 16), (86, 9, 97, 16)):
        field(b, rect)
    fence(b, outline((70, 7, 98, 17)), gaps=[(84, 17), (85, 17)])
    b.fill((101, 12, 111, 18), "Gravel")                  # the yard
    b.room((100, 21, 109, 29), WOOD, PLANK, doors=[(103, 21), (109, 26)])
    b.wall(line(105, 21, 105, 29), WOOD)
    b.door(105, 25, WOOD)
    b.put("Table2x2c", 101, 25, stuff=WOOD)
    b.put("DiningChair", 103, 25, stuff=WOOD, rot="west")
    b.put("DiningChair", 101, 27, stuff=WOOD, rot="south")
    b.put("TableButcher", 102, 28, stuff=WOOD, rot="south")
    b.put("ShelfSmall", 104, 22, stuff=WOOD)
    b.put("Bed", 106, 27, stuff=WOOD)
    b.put("Bed", 107, 27, stuff=WOOD)
    b.put("Dresser", 107, 22, stuff=WOOD)
    b.item("Gun_PumpShotgun", 108, 25)
    b.room((100, 3, 111, 11), WOOD, PLANK, doors=[(105, 11)])
    b.barricade([(103, 4), (103, 5), (103, 6), (106, 4), (106, 5), (106, 6), (109, 4), (109, 5), (109, 6)], WOOD)
    b.put("Shelf", 101, 9, stuff=WOOD, rot="east")
    b.items("WoodLog", [(109, 9), (110, 9), (110, 8)])
    b.item("Steel", 101, 4)
    b.ground([(112, 15)], "WaterShallow")                 # the yard well
    b.items("WoodLog", [(102, 14), (103, 14), (102, 15)])
    b.generator(108, 13)
    b.conduit((108, 15), (108, 20))                       # over the track to the house
    b.conduit((108, 21), (101, 21), hidden=True)
    for x, z in ((101, 22), (106, 22), (106, 10)):
        b.put("StandingLamp", x, z, power_on=True)
    fence(b, outline((113, 3, 118, 9)), gaps=[(113, 6)])  # the pigsty
    b.room((115, 4, 117, 6), WOOD, None, doors=[(116, 6)])
    fence(b, outline((113, 12, 118, 22)), gaps=[(113, 16)])                  # the paddock


def backlands(b):
    """Behind the town, on the back lane: two fields, the burying ground outside the chapel wall, the orchard, the north fields."""
    field(b, (86, 32, 97, 43), "Plant_Rice")
    field(b, (86, 61, 97, 69), "Plant_Cotton")
    fence(b, outline((85, 31, 98, 44)), gaps=[(98, 37)])
    fence(b, outline((85, 60, 98, 70)), gaps=[(98, 65)])
    fence(b, outline((86, 48, 95, 56)), gaps=[(95, 52)], stuff=G)            # the burying ground
    b.chunks([(x, z) for x in (88, 90, 92) for z in (50, 52, 54)])
    b.trees([(x, z) for x in (103, 106, 109, 112, 115) for z in range(33, 61, 3)])     # the orchard
    for rect in ((70, 86, 84, 93), (88, 86, 102, 93)):
        field(b, rect)
    fence(b, outline((69, 85, 103, 94)), gaps=[(86, 85), (87, 85)])


def country(b, wilds):
    land = Country(b, wilds, open=[(OX, OZ, OX + 54, OZ + 49), (46, 8, 94, 29), (83, 30, 85, 82)])
    land.woods((1, 1, 26, 98), 0.24, 0.9)                 # the hummocks of the marsh
    land.woods((1, 82, 44, 98), 0.2, 0.9)
    land.woods((1, 1, 40, 28), 0.15, 0.9)
    land.woods((84, 71, 118, 98), 0.24, 0.9)              # the wood in the north-east
    land.woods((50, 92, 68, 98), 0.16, 0.8)
    land.stones((100, 74, 118, 90), 0.05, "ChunkSlate")   # scree round the knoll
    land.woods((101, 1, 118, 30), 0.07)
    for rect in ((1, 1, OX - 1, 98), (OX + 55, 1, 118, 98), (OX, 1, OX + 54, OZ - 1), (OX, OZ + 50, OX + 54, 98)):
        land.woods(rect, 0.012, 0.0)
        land.stones(rect, 0.006)


def build():
    town = core()
    b = Builder("saltmarsh_crossing", W, H)
    b.zones(
        defender_cells=[(x + OX, z + OZ) for x, z in town.defender_cells] + [(19, 50), (17, 61)],
        attacker_edges=town.attacker_edges,
        colony_center=(town.colony_center[0] + OX, town.colony_center[1] + OZ))
    wilds = Wilds(b, SEED)
    ground(b, wilds)
    b.stamp(town, OX, OZ)
    seams(b)
    tollhouse(b)
    saltworks(b)
    hamlet(b)
    ferry(b)
    wharf(b)
    farmstead(b)
    backlands(b)
    country(b, wilds)
    wilds.landscape(("Plant_TreeWillow", "Plant_TreeCypress"), "MarshyTerrain", [
        ("Mud", 9, [(3, 79), (24, 69), (29, 50), (20, 30)]),
        ("Riverbank", 7, [(42, 4), (43, 23), (55, 36)]),
        ("MossyTerrain", 10, [(78, 90), (93, 84), (114, 92)]),
    ])
    return b
