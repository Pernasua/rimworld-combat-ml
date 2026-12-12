"""Sunspire Caravanserai: a sandstone inn on a caravan road through the desert, with its oasis and outposts, 120 by 100.

One ring of rooms around an open court. The south gate is an arched passage three cells
wide with the gate guards' arms store in its side. The east range has fallen in: the breach
leads through a roofless ruin straight into the court. Around the court: guest rooms, a
kitchen, the common hall with the strongroom behind it, where the inn keeps its arms, an
infirmary and the generator room whose feed crosses the open court to the gate guns. Lamps
light every room, the arcade, the court and both sides of the gate and of the breach.

The caravan road comes up from the south edge to the gate. Twenty cells short of it the
road crosses the west road and the old road at a toll tower: a stone tower and its
generator shed west of the road, a gun pit east of it fed across the road in the open, a
bar across it. West of the inn an oasis pool waters its grove, the gardens north of it and
the inn's own pool; the caravan camp lies south of the west road with its tents, picket
lines and fuel dump. The escarpment closes the north of the map, and the sun spire stands
out before it with a lookout in its foot. A dry wadi crosses the map from a gully in the
escarpment, where a well house and a cistern stand, to the south edge. The old town lies
half buried on its east bank, across the raiders' way from the east, with its tombs south
of it. The tower, the lookout, the well house, the gardener's hut and the caravan master's
tent each have a lamp and a generator of their own; the old town and the tombs are dark.
"""
from tools.maps.authored.builder import Builder, ellipse, line, outline, rect_iter
from tools.maps.authored.grounds import Country, fence, field
from tools.maps.authored.wilds import NATURAL, Wilds, noise

SAND, LIME, G, STEEL, WOOD = "BlocksSandstone", "BlocksLimestone", "BlocksGranite", "Steel", "WoodLog"
FLAG, CONCRETE, PLANK, STERILE = "FlagstoneGranite", "Concrete", "WoodPlankFloor", "SterileTile"
W, H = 120, 100
OX, OZ = 36, 34                                           # where the caravanserai's own map sits in the large one
SEED = 5281


def core():
    """The caravanserai and the desert just outside its walls, as a map of its own."""
    b = Builder("sunspire_caravanserai", 55, 50, default_terrain="Sand")

    # ---- the desert: a caravan track, an oasis, wind-cut outcrops ----------
    b.fill((25, 0, 27, 11), "Gravel")
    b.ground(ellipse(6, 6, 6.2, 5.2), "SoilRich")
    b.ground(ellipse(6, 6, 4.0, 3.0), "WaterShallow")
    for cx, cz, rx, rz in ((48, 26, 1.6, 2.2), (47, 37, 2.0, 1.4), (49, 13, 1.8, 1.4), (16, 5, 2.0, 1.4),
                           (37, 6, 1.6, 1.8), (4, 44, 2.4, 1.8)):
        b.rock(ellipse(cx, cz, rx, rz), roof=None)

    # ---- the court ---------------------------------------------------------
    b.fill((16, 18, 36, 34), FLAG)
    b.fill((25, 12, 27, 17), FLAG)                        # the gate passage
    b.roof(rect_iter((25, 12, 27, 17)))
    b.fill((25, 25, 27, 27), "WaterShallow")              # the well pool

    # ---- south range: guard room, the gate guards' arms, gate, caravan store, cellar ----
    b.room((10, 12, 17, 17), SAND, PLANK, doors=[(16, 17)])
    b.room((17, 12, 24, 17), SAND, CONCRETE, doors=[(24, 15)], door_stuff=STEEL)
    b.room((28, 12, 35, 17), SAND, CONCRETE, doors=[(31, 17)])
    b.room((35, 12, 42, 17), SAND, CONCRETE, doors=[(36, 17)])
    for x in (11, 13):
        b.put("Bed", x, 13, stuff=WOOD)
    b.put("Table1x2c", 15, 13, stuff=WOOD)
    b.put("DiningChair", 14, 14, stuff=WOOD, rot="east")
    for x in (18, 21):
        b.put("Shelf", x, 16, stuff=WOOD)
    b.items("Gun_BoltActionRifle", [(18, 13), (19, 13)])
    b.item("Gun_PumpShotgun", 20, 13)
    for x in (29, 32):
        b.put("Shelf", x, 13, stuff=WOOD)
    b.items("WoodLog", [(33, 15), (34, 15), (34, 16)])
    b.items("Steel", [(29, 15), (29, 16), (29, 14), (30, 14)])
    b.items("ComponentIndustrial", [(32, 14), (33, 14)])
    b.chunks([(37, 13), (40, 14)])
    b.items("Chemfuel", [(39, 13), (40, 13), (41, 13)])
    b.item("ComponentIndustrial", 41, 15)

    # ---- west range: three guest rooms -------------------------------------
    for z in (17, 23, 29):
        b.room((10, z, 15, z + 6), SAND, PLANK, doors=[(15, z + 3)])
        b.put("Bed", 11, z + 4, stuff=WOOD)
        b.put("Bed", 13, z + 4, stuff=WOOD)
        b.put("Dresser", 11, z + 1, stuff=WOOD)

    # ---- north range: kitchen, common hall, strongroom ---------------------
    b.room((10, 35, 20, 40), SAND, CONCRETE, doors=[(16, 35)])
    b.put("TableButcher", 12, 39, stuff=WOOD, rot="south")
    b.put("Table2x2c", 12, 36, stuff=WOOD)
    b.put("DiningChair", 14, 36, stuff=WOOD, rot="west")
    b.put("Shelf", 18, 39, stuff=WOOD)
    b.items("WoodLog", [(18, 37), (19, 37)])
    b.room((20, 35, 32, 40), SAND, PLANK, doors=[(26, 35)])
    for x in (22, 29):
        b.put("Table2x2c", x, 37, stuff=WOOD)
        b.put("DiningChair", x - 1, 37, stuff=WOOD, rot="east")
        b.put("DiningChair", x + 2, 38, stuff=WOOD, rot="west")
        b.put("DiningChair", x, 39, stuff=WOOD, rot="south")
    b.put("ChessTable", 26, 39, stuff=WOOD)
    b.put("DiningChair", 25, 39, stuff=WOOD, rot="east")
    # The strongroom is the armory: arms beside the shelves on the north wall, armor along the south wall, and
    # row 37 left clear as the lane from the door.
    b.room((32, 35, 42, 40), G, CONCRETE, doors=[(32, 37)], door_stuff=STEEL)
    for x in (34, 37, 40):
        b.put("Shelf", x, 39, stuff=STEEL)
    for x, gun in enumerate(("Gun_SniperRifle", "Gun_AssaultRifle", "Gun_BoltActionRifle", "Gun_PumpShotgun",
                             "Gun_Revolver", "Gun_Autopistol"), start=33):
        b.item(gun, x, 38)
    b.item("MeleeWeapon_LongSword", 39, 38, stuff=STEEL)
    b.item("MeleeWeapon_Gladius", 40, 38, stuff=STEEL)
    b.item("Weapon_GrenadeFrag", 41, 38)
    b.item("Weapon_GrenadeMolotov", 34, 36)
    b.items("MedicineIndustrial", [(33, 39), (39, 39)])
    b.items("Apparel_ArmorRecon", [(35, 36), (36, 36), (37, 36)])
    b.items("Apparel_SimpleHelmet", [(38, 36), (39, 36), (40, 36)], stuff=STEEL)
    b.item("Apparel_ShieldBelt", 41, 36)

    # ---- east range: the ruin, the infirmary, the generator room -----------
    b.room((37, 17, 42, 23), SAND, None, doors=[])
    b.room((37, 23, 42, 29), SAND, STERILE, doors=[(37, 26)])
    b.room((37, 29, 42, 35), SAND, CONCRETE, doors=[(37, 32)], door_stuff=STEEL)
    b.clear(line(42, 19, 42, 21) + line(37, 20, 37, 21))  # the breach, and the gap it left in the court wall
    b.unroof(rect_iter((38, 18, 42, 22)))
    b.unroof(line(37, 20, 37, 21))
    b.chunks([(41, 18), (39, 22), (40, 20), (43, 21), (44, 19), (45, 22)])
    b.put("HospitalBed", 39, 27, stuff=STEEL)
    b.put("HospitalBed", 41, 27, stuff=STEEL)
    b.put("ShelfSmall", 41, 24, stuff=WOOD)
    b.items("MedicineHerbal", [(39, 24), (40, 24)])
    b.generator(39, 31)
    b.generator(39, 33)                                   # a second, for the lamps
    b.put("Battery", 41, 33)
    b.items("WoodLog", [(38, 34), (38, 33)])

    # ---- the arcade along the court's north side ---------------------------
    for x in (18, 22, 30, 34):
        b.wall([(x, 32)], SAND)
    b.roof(rect_iter((16, 32, 36, 34)))

    # ---- holding the court -------------------------------------------------
    b.sandbags([(23, 19), (24, 19), (28, 19), (29, 19)])
    b.turret(22, 20)
    b.turret(30, 20)
    b.barricade([(34, 19), (34, 22)], SAND)               # thrown up facing the breach
    b.turret(36, 24)
    b.put("Shelf", 18, 24, stuff=WOOD)                    # market stalls
    b.put("Shelf", 18, 28, stuff=WOOD)
    b.put("Table1x2c", 31, 27, stuff=WOOD)
    b.barricade([(20, 30), (31, 30)], WOOD)               # carts
    b.ground([(17, 19), (17, 30), (33, 30)], "Sand")
    b.trees([(17, 19), (17, 30), (33, 30)])

    # ---- outside -----------------------------------------------------------
    b.barricade([(23, 9), (29, 10), (22, 6)], WOOD)       # a caravan's carts, left at the gate
    b.trees([(1, 3), (11, 4), (3, 11), (9, 10), (12, 7), (1, 8), (7, 1), (10, 1), (46, 44), (50, 46), (3, 36),
             (6, 30), (48, 4), (20, 45), (33, 46)])
    b.chunks([(31, 4), (20, 8), (47, 30), (51, 20), (45, 9), (14, 44), (30, 44), (5, 22)])

    # ---- wiring: out of the generator room and across the open court -------
    b.conduit((38, 32), (35, 32), (35, 21), (22, 21))

    # ---- lights: the rooms and the arcade; then the gate, the court and the breach -----
    b.each("StandingLamp", [(11, 16), (23, 13), (27, 15), (34, 13), (41, 16), (14, 22), (14, 28), (14, 34), (15, 39),
                            (27, 39), (36, 39), (38, 28), (38, 30), (21, 34), (31, 34)], power_on=True)
    b.each("StandingLamp", [(24, 11), (28, 11), (23, 18), (29, 18), (16, 23), (26, 24), (36, 29), (36, 19), (43, 18)],
           power_on=True)
    # The lamps' wiring runs in the walls round the court and in the outer south wall, never within 6 cells of a gate
    # gun, so the guns still take their power only from the open court feed and a cut there still silences them.
    b.conduit((41, 35), (15, 35), (15, 17), (10, 17), (10, 12), (42, 12), (42, 17))

    b.zones(
        defender_cells=[(23, 20), (24, 20), (28, 20), (29, 20), (26, 22), (33, 19), (33, 22), (35, 25),
                        (24, 28), (28, 28), (20, 33), (32, 33)],
        attacker_edges=["south", "east"],
        colony_center=(26, 26))
    return b


SCARP = [(0, 80), (14, 81), (26, 86), (34, 90), (62, 93), (88, 91), (98, 87), (119, 84)]
WADI = [(104, 99), (100, 90), (103, 80), (98, 68), (102, 56), (97, 44), (101, 32), (96, 20), (99, 9), (95, 0)]
OLD_ROAD = [(64, 27), (80, 28), (92, 32), (99, 40), (112, 42), (119, 45)]


def scarp(x):
    """The row the escarpment starts at: low behind the spire in the west, high over the caravanserai."""
    for (x0, z0), (x1, z1) in zip(SCARP, SCARP[1:]):
        if x0 <= x <= x1:
            return round(z0 + (z1 - z0) * (x - x0) / (x1 - x0) + 8 * noise(SEED, x, 0, 5)) - 4


def ground(b, wilds):
    # ---- the oasis: a pool, and the soil it keeps green --------------------
    soil = wilds.blob(20, 41, 12.5, 9, rough=0.25) + wilds.blob(31, 40, 5, 3, rough=0.15)
    b.ground([c for c in soil if c[0] < OX], "SoilRich")
    b.ground(wilds.blob(20, 41, 7.5, 5, rough=0.25), "WaterShallow")
    b.ground(wilds.blob(19, 41, 4, 2.4, rough=0.2), "WaterDeep")

    # ---- the wadi, dry from the escarpment to the south edge ----------------
    wadi = set(wilds.band(WADI, 6, wobble=1.2))
    b.ground(sorted(wadi), "Gravel")

    # ---- roads -------------------------------------------------------------
    b.fill((61, 0, 63, 33), "Gravel")                     # the caravan road, up to the gate's own track
    b.fill((0, 26, 60, 28), "Gravel")                     # the west road
    old = wilds.band(OLD_ROAD, 2.6)
    b.ground([c for c in old if noise(SEED + 1, c[0], c[1], 3) > 0.32 and c not in wadi], FLAG)
    b.ground(wilds.band([(31, 29), (31, 39), (30, 50), (29, 61)], 1.6), "Gravel")     # the path up to the lookout
    street = wilds.band([(112, 41), (112, 31), (111, 25)], 2.0)                      # the street down to the tombs
    b.ground([c for c in street if noise(SEED + 1, c[0], c[1], 3) > 0.32], FLAG)
    for cx, cz, rx, rz in ((91, 17, 3.5, 2.5), (105, 5, 3.0, 2.0), (95, 64, 2.0, 3.5)):
        b.ground(wilds.blob(cx, cz, rx, rz, rough=0.35), "Gravel")               # gravel flats where the wadi spread

    # ---- rock: the escarpment and its buttresses, the sun spire, outcrops ---
    b.rock([(x, z) for x in range(W) for z in range(H) if z >= scarp(x) and (x, z) not in wadi])
    for cx, cz, rx, rz in ((7, 80, 4, 3), (47, 90, 5, 3), (77, 91, 6, 3)):
        b.rock(wilds.blob(cx, cz, rx, rz, rough=0.35))
    b.rock(wilds.blob(26, 71, 4, 7.5, rough=0.3, grain=4))                        # the sun spire
    for cx, cz, rx, rz in ((3, 18, 2.0, 2.6), (8, 4, 2.2, 1.6), (78, 12, 2.6, 1.8), (88, 22, 2.0, 3.0),
                           (84, 5, 1.8, 1.5), (8, 66, 3.0, 2.4), (14, 74, 2.0, 1.6), (70, 9, 1.5, 1.2),
                           (56, 8, 1.4, 1.2), (74, 22, 1.4, 1.2), (3, 44, 2.0, 3.0), (116, 77, 1.8, 1.5),
                           (95, 70, 1.6, 2.2), (93, 25, 1.5, 2.0)):
        b.rock(wilds.blob(cx, cz, rx, rz, rough=0.3), roof=None)
    wilds.fill_pockets()


def toll_tower(b):
    """The toll tower at the crossroads: a stone tower and its generator shed west of the road, a gun pit east of it."""
    b.room((52, 16, 58, 22), SAND, FLAG, doors=[(58, 19)], door_stuff=STEEL)
    b.room((52, 12, 58, 16), SAND, CONCRETE, doors=[(55, 16)])
    b.put("Bed", 53, 20, stuff=WOOD)
    b.put("Bed", 54, 20, stuff=WOOD)
    b.put("Table1x2c", 57, 20, stuff=WOOD)
    b.put("DiningChair", 56, 20, stuff=WOOD, rot="east")
    b.put("Shelf", 53, 17, stuff=WOOD)
    b.items("Steel", [(53, 18), (54, 18)])                # the takings
    b.item("ComponentIndustrial", 53, 19)
    b.item("Gun_BoltActionRifle", 56, 17)
    b.item("Gun_PumpShotgun", 57, 17)
    b.item("MedicineHerbal", 56, 21)
    b.put("StandingLamp", 57, 18, power_on=True)
    b.generator(53, 13)
    b.put("Battery", 55, 13)
    b.conduit((56, 14), (64, 14), (64, 17), (68, 17))     # out of the shed and across the road, in the open
    b.items("WoodLog", [(57, 13), (57, 15), (56, 13)])
    b.sandbags([c for c in outline((66, 14, 72, 20)) if c not in ((66, 16), (66, 17))])
    b.turret(69, 18)
    b.put("StandingLamp", 67, 19, power_on=True)
    b.barricade([(61, 24), (62, 24), (62, 22), (63, 22)], WOOD)     # the toll bar


def camp(b):
    """The caravan camp on the west road: tents round a fire, the picket lines, carts and the fuel dump."""
    for rect, door in (((20, 14, 24, 18), (24, 16)), ((26, 18, 30, 22), (28, 18)), ((33, 18, 37, 22), (35, 18)),
                       ((38, 10, 42, 14), (38, 12)), ((20, 6, 24, 10), (24, 8)), ((27, 2, 35, 7), (31, 7))):
        b.room(rect, WOOD, None, doors=[door])
    b.put("Bed", 21, 15, stuff=WOOD)
    b.put("ShelfSmall", 21, 17, stuff=WOOD)
    b.item("Gun_Revolver", 23, 17)
    b.put("Bed", 27, 20, stuff=WOOD)
    b.put("Bed", 29, 20, stuff=WOOD)
    b.item("MedicineHerbal", 28, 21)
    b.put("Bed", 34, 20, stuff=WOOD)
    b.put("Dresser", 35, 21, stuff=WOOD)
    b.item("Gun_BoltActionRifle", 36, 19)
    b.put("Bed", 41, 11, stuff=WOOD)
    b.put("ShelfSmall", 41, 13, stuff=WOOD)
    b.items("ComponentIndustrial", [(39, 13), (40, 13)])
    b.put("Bed", 21, 8, stuff=WOOD)
    b.put("ShelfSmall", 21, 7, stuff=WOOD)
    b.item("Gun_PumpShotgun", 23, 9)
    # ---- the caravan master's tent -----------------------------------------
    b.put("Table2x2c", 29, 4, stuff=WOOD)
    b.put("DiningChair", 28, 4, stuff=WOOD, rot="east")
    b.put("DiningChair", 31, 5, stuff=WOOD, rot="west")
    b.put("Bed", 34, 3, stuff=WOOD)
    b.put("Bed", 33, 3, stuff=WOOD)
    b.put("Shelf", 33, 6, stuff=WOOD)
    b.item("Gun_AssaultRifle", 28, 6)
    b.item("Apparel_ArmorRecon", 29, 6)
    b.item("MedicineIndustrial", 28, 3)
    b.put("StandingLamp", 34, 5, power_on=True)
    b.generator(36, 4, kind="ChemfuelPoweredGenerator")   # the caravan's own, outside the tent
    # ---- the fire, the picket lines and the trough, carts, the fuel dump ----
    b.chunks([(31, 15), (33, 14), (34, 12), (33, 10), (31, 9), (29, 10), (28, 12), (29, 14)])
    b.items("WoodLog", [(26, 12), (26, 13)])
    fence(b, line(8, 9, 17, 9), gaps=[(12, 9)])
    fence(b, line(8, 15, 17, 15), gaps=[(13, 15)])
    b.ground(line(10, 12, 15, 12), "WaterShallow")
    fence(b, line(8, 4, 17, 4), gaps=[(12, 4)])
    b.ground(line(10, 7, 15, 7), "WaterShallow")
    b.put("TableButcher", 36, 15, stuff=WOOD)
    b.items("WoodLog", [(38, 16), (39, 16), (38, 17)])
    b.barricade([(44, 17), (45, 17), (44, 21), (45, 21), (16, 20), (17, 20), (24, 3), (25, 3), (12, 21), (13, 21),
                 (40, 19), (41, 19), (44, 12), (45, 12)], WOOD)
    b.items("Steel", [(46, 17), (46, 18), (46, 12)])
    b.items("ComponentIndustrial", [(46, 21), (14, 22)])
    b.item("WoodLog", 11, 21)
    fence(b, outline((42, 3, 47, 8)), gaps=[(42, 5)])
    b.items("Chemfuel", [(44, 5), (45, 5), (46, 5), (44, 6), (45, 6), (46, 6)])


def oasis(b, wilds):
    """The gardens north of the pool, watered by a channel out of it; the gardener's hut; the grove."""
    field(b, (9, 52, 16, 57), "Plant_Cotton")
    field(b, (20, 52, 27, 57), "Plant_Rice")
    b.ground(line(18, 45, 18, 57), "WaterShallow")
    fence(b, outline((8, 51, 28, 58)), gaps=[(18, 51), (8, 54), (28, 54)])
    b.room((1, 52, 6, 57), SAND, PLANK, doors=[(6, 54)])
    b.put("Bed", 2, 55, stuff=WOOD)
    b.put("Table1x2c", 5, 55, stuff=WOOD)
    b.put("DiningChair", 4, 55, stuff=WOOD, rot="east")
    b.put("ShelfSmall", 2, 53, stuff=WOOD)
    b.items("MedicineHerbal", [(3, 53), (4, 53)])
    b.item("MeleeWeapon_Knife", 2, 54, stuff=STEEL)
    b.put("StandingLamp", 3, 56, power_on=True)
    b.generator(2, 58)                                    # behind the hut
    grove = [c for c in rect_iter((5, 29, 35, 51)) if b.terrain.get(c) == "SoilRich"]
    b.trees(wilds.scatter(grove, 0.3, 0.5))


def lookout(b):
    """The lookout on the sun spire: a stone post set into a notch in its south-east face, its generator outside."""
    b.carve(rect_iter((27, 64, 32, 69)))
    b.unroof(rect_iter((27, 64, 32, 69)))
    b.room((27, 64, 32, 69), SAND, FLAG, doors=[(29, 64)])
    b.put("Bed", 28, 67, stuff=WOOD)
    b.put("Table1x2c", 31, 66, stuff=WOOD)
    b.put("DiningChair", 30, 66, stuff=WOOD, rot="east")
    b.put("ShelfSmall", 31, 68, stuff=WOOD)
    b.item("Gun_SniperRifle", 28, 65)
    b.item("Apparel_SimpleHelmet", 30, 68, stuff=STEEL)
    b.item("MedicineHerbal", 31, 65)
    b.sandbags([(27, 62), (28, 62), (30, 62), (31, 62), (32, 62)])
    b.generator(33, 66)
    b.each("StandingLamp", [(29, 68), (33, 62)], power_on=True)    # the room, and the sandbag line


def well_house(b):
    """The well house at the head of the wadi, where water lies under the dry bed, and the cistern under the cliff."""
    b.room((106, 76, 112, 81), SAND, FLAG, doors=[(106, 78)])
    b.ground([(108, 78), (109, 78), (108, 79), (109, 79)], "WaterDeep")
    b.put("Bed", 111, 79, stuff=WOOD)
    b.put("Shelf", 110, 77, stuff=WOOD)
    b.item("MedicineHerbal", 107, 80)
    b.item("Gun_Revolver", 107, 77)
    b.put("StandingLamp", 111, 78, power_on=True)
    b.generator(113, 78)
    b.carve(rect_iter((106, 83, 112, 87)))
    b.unroof(rect_iter((106, 83, 112, 87)))
    b.wall(outline((106, 83, 112, 87)), SAND)
    b.fill((107, 84, 111, 86), "WaterDeep")
    b.trees([(113, 82), (104, 75), (113, 77), (105, 86)])


def ruin(b, rect, missing, floor=True):
    """A roofless limestone shell half under the sand: its outline less the fallen stretches, every wall worn."""
    x0, z0, x1, z1 = rect
    for i, cell in enumerate([c for c in outline(rect) if c not in missing]):
        b.wall([cell], LIME, faction="neutral", hp_ratio=(0.35, 0.6, 0.8, 0.5, 0.7)[i % 5])
    if floor:
        inside = rect_iter((x0 + 1, z0 + 1, x1 - 1, z1 - 1))
        b.ground([c for c in inside if noise(SEED + 2, c[0], c[1], 3) > 0.62], FLAG)


def old_town(b):
    """The old town on the wadi's east bank: houses along the old road, a shrine, a den made of one shell."""
    ruin(b, (105, 32, 111, 38), [(105, 35), (105, 36), (108, 38), (109, 38), (110, 38), (111, 38), (111, 37)])
    ruin(b, (113, 33, 118, 39), [(115, 39), (116, 39), (118, 34), (118, 35), (118, 36), (113, 33), (114, 33)])
    ruin(b, (105, 44, 110, 49), [(107, 44), (110, 46), (110, 47), (110, 48), (105, 49), (106, 49)])
    ruin(b, (106, 69, 111, 73), [(106, 71), (108, 73), (109, 73), (111, 70)])
    # ---- the shrine: four piers inside a broken shell -----------------------
    ruin(b, (105, 61, 111, 67), [(108, 61), (105, 64), (105, 65), (111, 66), (111, 67), (110, 67)])
    for cell in ((107, 63), (109, 63), (107, 65), (109, 65)):
        b.wall([cell], LIME, faction="neutral", hp_ratio=0.6)
    b.chunks([(108, 66), (106, 62), (110, 64)])
    # ---- the den: one shell walled up again, with a door and no roof ---------
    b.wall(outline((106, 52, 111, 58)), LIME)
    for cell in ((108, 58), (111, 54), (109, 52)):
        b.put("Wall", *cell, stuff=LIME, replace=True, hp_ratio=0.5)
    b.door(106, 55, WOOD)
    b.put("Bed", 107, 56, stuff=WOOD)
    b.put("ShelfSmall", 110, 57, stuff=WOOD)
    b.items("Steel", [(108, 53), (109, 53)])
    b.item("ComponentIndustrial", 107, 53)
    b.chunks([(109, 55), (108, 56)])                      # a fire ring
    ruin(b, (91, 63, 95, 68), [(93, 63), (95, 65), (95, 66), (91, 68)])
    b.wall([(x, 30) for x in range(104, 119) if x not in (106, 110, 111, 112, 116)], LIME, faction="neutral",
           hp_ratio=0.4)
    # ---- the town wall on the west bank, and rubble everywhere --------------
    b.wall([(93, z) for z in range(34, 48) if z not in (37, 38, 42, 45)], LIME, faction="neutral", hp_ratio=0.45)
    b.chunks([(94, 39), (92, 43), (95, 46), (91, 36), (104, 40), (112, 44), (112, 36), (104, 51), (112, 60),
              (104, 69), (112, 71), (107, 75), (103, 58)])


def tombs(b):
    """The old town's tombs south of it: a mausoleum behind a low wall, and rows of headstones."""
    fence(b, outline((104, 6, 117, 24)), gaps=[(111, 24), (104, 14)], stuff=LIME)
    b.room((108, 15, 114, 21), LIME, FLAG, doors=[(111, 15)], door_stuff=STEEL)
    b.put("Shelf", 109, 20, stuff=WOOD)
    b.put("Shelf", 112, 20, stuff=WOOD)
    b.item("MeleeWeapon_LongSword", 109, 18, stuff=STEEL)
    b.item("MeleeWeapon_Gladius", 113, 18, stuff=STEEL)
    b.item("Apparel_SimpleHelmet", 111, 20, stuff=STEEL)
    b.item("ComponentIndustrial", 113, 16)
    b.chunks([(x, z) for x in (106, 108, 110, 112, 114) for z in (9, 11)])
    b.chunks([(106, z) for z in (17, 19, 21)] + [(116, z) for z in (17, 19, 21)])


def country(b, wilds):
    land = Country(b, wilds, open=[(36, 24, 96, 90)])     # the caravanserai keeps its field of fire clear
    land.stones((1, 1, 118, 98), 0.008)
    land.woods((2, 29, 35, 51), 0.07, 0.5)                # a few trees on the sand round the oasis
    land.stones((1, 76, 118, 95), 0.05)                   # scree under the escarpment
    # ---- stony dunes: low ridges of wind-sorted stones, lying south-west to north-east ----
    for points in (((66, 2), (80, 7), (92, 11)), ((72, 15), (84, 19)), ((104, 26), (117, 28)), ((112, 74), (118, 80)),
                   ((1, 70), (12, 78)), ((1, 31), (6, 38))):
        ridge = set(wilds.band(points, 2.6, wobble=0.6))
        xs, zs = [p[0] for p in points], [p[1] for p in points]
        cells = land.bare((min(xs) - 3, min(zs) - 3, max(xs) + 3, max(zs) + 3), 1)
        b.chunks(wilds.scatter([c for c in cells if c in ridge and c not in land.arrivals], 0.24))
    # ---- boulders in the wadi's bed ------------------------------------------------
    near = {(x + dx, z + dz) for (x, z), thing in b.occ.items() if thing["def"] not in NATURAL
            for dx in (-1, 0, 1) for dz in (-1, 0, 1)}
    bed = sorted(c for c, kind in b.terrain.items()
                 if kind == "Gravel" and c[0] >= 86 and c not in b.occ and c not in near and c not in land.arrivals)
    b.chunks(wilds.scatter(bed, 0.05))


def build():
    inn = core()
    b = Builder("sunspire_caravanserai", W, H, default_terrain="Sand")
    b.zones(
        defender_cells=[(x + OX, z + OZ) for x, z in inn.defender_cells] + [(68, 15), (70, 19)],
        attacker_edges=inn.attacker_edges,
        colony_center=(inn.colony_center[0] + OX, inn.colony_center[1] + OZ))
    wilds = Wilds(b, SEED)
    ground(b, wilds)
    b.stamp(inn, OX, OZ)
    toll_tower(b)
    camp(b)
    oasis(b, wilds)
    lookout(b)
    well_house(b)
    old_town(b)
    tombs(b)
    country(b, wilds)
    wilds.landscape(("Plant_TreePalm", "Plant_TreeDrago"), "SoilRich", [
        ("SoftSand", 7, [(4, 62), (22, 71), (44, 76), (57, 86)]),
        ("SoftSand", 6, [(50, 4), (68, 12), (82, 14), (105, 27)]),
        ("DryLakeBed", 12, [(98, 37), (86, 54), (98, 73), (112, 79)]),
    ])
    return b
