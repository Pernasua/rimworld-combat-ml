"""Harrow Ridge Colony: a grown mid-game player colony under a ridge, with its road, farms and woods, 120 by 100.

The colony stands behind one curtain wall: a west gate killbox with a chute, a sandbag line
and two wired turrets; a cross of corridors behind it; armory, hospital, prison, lab, kitchen
and freezer, six bedrooms, a guard room by the south postern and a back door east. The power
room feeds the turrets through an exposed run inside the killbox, so the killbox can be
blacked out.

The west road reaches it over a plank bridge on the brook, thirty cells after a bar: a
blockhouse north of the road and a gun pit south of it. South of the walls lie four potato
fields and a farmstead on the south road. The ridge closes the north of the map, and an old
mine runs into its spur behind a door. A ruined chapel and a burying ground stand on the
knoll above the mere, a ranger's cabin and a woodcutters' cabin in the woods.
"""
from tools.maps.authored.builder import Builder, ellipse, line, outline, rect_iter
from tools.maps.authored.grounds import Country, fence, field
from tools.maps.authored.wilds import Wilds, noise

G, SLATE, STEEL, WOOD = "BlocksGranite", "BlocksSlate", "Steel", "WoodLog"
FLAG, PLANK, CONCRETE = "FlagstoneGranite", "WoodPlankFloor", "Concrete"
W, H = 120, 100
OX, OZ = 54, 40                                           # where the colony's own map sits in the large one
SEED = 6113
BROOK = [(46, 93), (47, 84), (43, 74), (42, 66), (40, 58), (33, 48), (27, 36), (20, 24), (15, 10), (12, 0)]


def core():
    """The colony and the ground just outside its walls, as a map of its own."""
    b = Builder("harrow_ridge_colony", 55, 50)

    # ---- ground outside ----------------------------------------------------
    b.fill((0, 24, 8, 28), "Gravel")                      # road to the west gate
    b.fill((40, 0, 45, 7), "Gravel")                      # track to the south postern
    b.fill((12, 2, 24, 5), "SoilRich")                    # tilled fields south of the wall
    b.fill((27, 2, 37, 5), "SoilRich")
    b.ground(ellipse(4, 41, 3.2, 2.6), "WaterShallow")    # stock pond
    b.ground(ellipse(4, 41, 1.6, 1.2), "WaterDeep")

    # ---- curtain wall and the west blocks ---------------------------------
    b.wall(outline((9, 8, 49, 44)), G)
    b.wall(line(23, 8, 23, 44), G)                        # east wall of the west blocks
    b.wall(line(9, 18, 23, 18), G)                        # killbox south wall
    b.wall(line(9, 34, 23, 34), G)                        # killbox north wall
    b.wall(line(16, 8, 16, 18), G)                        # power room | grow room
    b.wall(line(16, 34, 16, 44), G)                       # warehouse | workshop

    # ---- central and east blocks ------------------------------------------
    b.wall(line(26, 8, 26, 24), G)
    b.wall(line(26, 28, 26, 44), G)
    b.wall(line(26, 24, 41, 24), G)
    b.wall(line(44, 24, 49, 24), G)
    b.wall(line(26, 28, 41, 28), G)
    b.wall(line(44, 28, 49, 28), G)
    b.wall(line(41, 8, 41, 24), G)                        # east corridor walls
    b.wall(line(44, 8, 44, 24), G)
    b.wall(line(41, 28, 41, 44), G)
    b.wall(line(44, 28, 44, 44), G)
    b.wall(line(34, 8, 34, 24), G)                        # armory, hospital | prison, lab
    b.wall(line(26, 16, 41, 16), G)
    b.wall(line(44, 16, 49, 16), G)                       # rec room | guard room
    b.wall(line(36, 28, 36, 44), G)                       # hall | bedrooms
    b.wall(line(26, 38, 36, 38), G)                       # hall | kitchen, freezer
    b.wall(line(31, 38, 31, 44), G)
    b.wall(line(36, 33, 41, 33), G)                       # bedroom rows
    b.wall(line(36, 38, 41, 38), G)
    b.wall(line(44, 33, 49, 33), G)
    b.wall(line(44, 38, 49, 38), G)

    # ---- floors ------------------------------------------------------------
    flag, wood, sterile, metal, concrete = "FlagstoneGranite", "WoodPlankFloor", "SterileTile", "MetalTile", "Concrete"
    b.fill((24, 9, 25, 43), flag)                         # west corridor
    b.fill((24, 25, 48, 27), flag)                        # main corridor
    b.fill((42, 9, 43, 43), flag)                         # east corridor
    b.fill((20, 19, 22, 33), flag)                        # firing step
    b.fill((10, 9, 15, 17), concrete)                     # power room
    b.fill((17, 9, 22, 17), metal)                        # grow room
    b.fill((10, 35, 15, 43), concrete)                    # warehouse
    b.fill((17, 35, 22, 43), concrete)                    # workshop
    b.fill((27, 9, 33, 15), metal)                        # armory
    b.fill((27, 17, 33, 23), sterile)                     # hospital
    b.fill((35, 9, 40, 15), concrete)                     # prison
    b.fill((35, 17, 40, 23), sterile)                     # lab
    b.fill((45, 9, 48, 15), wood)                         # guard room
    b.fill((45, 17, 48, 23), wood)                        # rec room
    b.fill((27, 29, 35, 37), wood)                        # dining hall
    b.fill((27, 39, 30, 43), sterile)                     # kitchen
    b.fill((32, 39, 35, 43), metal)                       # freezer
    for rect in ((37, 29, 40, 32), (37, 34, 40, 37), (37, 39, 40, 43),
                 (45, 29, 48, 32), (45, 34, 48, 37), (45, 39, 48, 43)):
        b.fill(rect, wood)                                # bedrooms

    # ---- roofs: everything inside the curtain wall but the killbox yard ----
    b.roof(rect_iter((9, 8, 49, 44)))
    b.unroof(rect_iter((10, 19, 22, 33)))

    # ---- killbox -----------------------------------------------------------
    b.clear(line(9, 25, 9, 27))                           # the gate gap
    b.fill((9, 25, 11, 27), "Gravel")
    b.wall(line(10, 24, 11, 24), G)                       # chute
    b.wall(line(10, 28, 11, 28), G)
    b.each("TrapSpike", [(10, 26), (11, 25), (11, 27)], stuff=STEEL)
    b.sandbags(line(19, 21, 19, 25) + line(19, 27, 19, 31))
    b.barricade([(19, 26)], G)
    b.turret(17, 20)
    b.turret(17, 32)
    b.chunks([(14, 21), (15, 30), (12, 31)])
    b.door(23, 22, STEEL)                                 # fallback doors
    b.door(23, 30, STEEL)

    # ---- doors -------------------------------------------------------------
    b.door(42, 8, STEEL)                                  # south postern
    b.door(49, 26, STEEL)                                 # east back door
    b.door(23, 13)                                        # grow room
    b.door(16, 13)                                        # power room
    b.door(23, 39)                                        # workshop
    b.door(16, 39)                                        # warehouse
    b.door(26, 12, STEEL, "Autodoor")                     # armory
    b.door(30, 24)                                        # hospital
    b.door(26, 20)
    b.door(38, 24)                                        # lab
    b.door(41, 12, STEEL)                                 # prison
    b.door(44, 12)                                        # guard room
    b.door(44, 20)                                        # rec room
    b.door(31, 28)                                        # dining hall
    b.door(29, 38)                                        # kitchen
    b.door(31, 41)                                        # freezer
    for cell in ((41, 30), (41, 35), (41, 41), (44, 31), (44, 36), (44, 40)):
        b.door(*cell)                                     # bedrooms

    # ---- power room and wiring --------------------------------------------
    b.generator(11, 15)
    b.generator(11, 12)
    b.generator(14, 15)
    for x in (10, 12, 14):
        b.put("Battery", x, 9)
    b.item("Chemfuel", 15, 11)
    b.items("WoodLog", [(13, 12), (14, 12), (15, 12)])
    b.put("StandingLamp", 13, 17)
    # ---- grow room ---------------------------------------------------------
    for x in (18, 20, 22):
        b.put("HydroponicsBasin", x, 15)                  # z 14..17
        b.put("HydroponicsBasin", x, 10)                  # z 9..12, leaving the aisle on z 13
    b.put("StandingLamp", 19, 17)

    # ---- warehouse and workshop -------------------------------------------
    for z in (36, 38, 40, 42):
        b.put("Shelf", 10, z, stuff=STEEL, rot="north")
        b.put("Shelf", 13, z, stuff=STEEL, rot="north")
    b.items("Steel", [(12, 36), (12, 37), (15, 36)])
    b.items("WoodLog", [(12, 39), (15, 38)])
    b.items("ComponentIndustrial", [(12, 41), (15, 42)])
    b.chunks([(15, 43), (12, 43)])
    b.put("StandingLamp", 15, 41)
    b.put("ElectricSmithy", 18, 43, rot="south")
    b.put("TableMachining", 21, 35, rot="south")
    b.put("TableStonecutter", 18, 35, stuff=STEEL, rot="south")
    b.put("DiningChair", 18, 42, stuff=STEEL, rot="north")
    b.put("ShelfSmall", 22, 43, stuff=STEEL)
    b.item("Steel", 22, 41)
    b.put("StandingLamp", 22, 38)

    # ---- armory: racks on the north wall, outfit stands on the south and east, the door's lane clear ----
    b.put("StandingLamp", 27, 15)
    b.put("ShelfSmall", 27, 14, stuff=STEEL)
    for x in (28, 30, 32):
        b.put("Shelf", x, 15, stuff=STEEL)
    b.items("Gun_AssaultRifle", [(27, 13), (28, 13)])
    b.items("Gun_BoltActionRifle", [(29, 13), (30, 13)])
    b.items("Gun_PumpShotgun", [(31, 13), (32, 13)])
    b.item("Gun_LMG", 33, 13)
    b.items("Gun_Revolver", [(27, 11), (28, 11)])
    b.items("Gun_Autopistol", [(29, 11), (30, 11)])
    b.item("Gun_HeavySMG", 31, 11)
    b.item("Gun_SniperRifle", 32, 11)
    b.item("MeleeWeapon_LongSword", 28, 14, stuff=STEEL)
    b.item("MeleeWeapon_Gladius", 29, 14, stuff=STEEL)
    b.item("MeleeWeapon_Knife", 30, 14, stuff=STEEL)
    b.items("Weapon_GrenadeFrag", [(31, 14), (32, 14)])
    b.item("Weapon_GrenadeMolotov", 33, 14)
    b.items("Apparel_SimpleHelmet", [(29, 9), (30, 9), (31, 9)], stuff=STEEL)
    b.item("Apparel_ShieldBelt", 32, 9)
    b.items("Apparel_ArmorRecon", [(33, 9), (33, 10), (33, 11)])

    # ---- hospital ----------------------------------------------------------
    for x in (27, 29, 31, 33):
        b.put("HospitalBed", x, 22, stuff=STEEL)
    b.put("VitalsMonitor", 28, 23)
    b.put("VitalsMonitor", 32, 23)
    b.put("ShelfSmall", 33, 17, stuff=STEEL)
    b.items("MedicineIndustrial", [(31, 17), (32, 17), (31, 18)])
    b.items("MedicineHerbal", [(27, 17), (28, 17)])
    b.put("StandingLamp", 30, 20)

    # ---- prison ------------------------------------------------------------
    for x in (35, 37, 39):
        b.put("Bed", x, 9, stuff=WOOD)
    b.put("Table1x2c", 37, 14, stuff=WOOD)
    b.put("DiningChair", 36, 14, stuff=WOOD, rot="east")
    b.put("DiningChair", 38, 15, stuff=WOOD, rot="west")
    b.put("StandingLamp", 40, 15)

    # ---- lab ---------------------------------------------------------------
    b.put("SimpleResearchBench", 36, 22, stuff=WOOD)
    b.put("SimpleResearchBench", 39, 18, stuff=WOOD, rot="south")
    b.put("DiningChair", 36, 21, stuff=STEEL)
    b.put("ShelfSmall", 35, 17, stuff=STEEL)
    b.put("ShelfSmall", 40, 23, stuff=STEEL)
    b.put("StandingLamp", 35, 20)

    # ---- guard room and rec room ------------------------------------------
    b.put("Bed", 46, 9, stuff=STEEL)
    b.put("Bed", 48, 9, stuff=STEEL)
    b.put("Bed", 48, 13, stuff=STEEL)
    b.put("ShelfSmall", 48, 15, stuff=STEEL)
    b.item("Gun_BoltActionRifle", 46, 15)
    b.item("Apparel_ArmorRecon", 47, 15)
    b.put("StandingLamp", 45, 15)
    b.barricade([(43, 10), (42, 13)], G)                  # postern guard post
    b.put("ChessTable", 46, 22, stuff=STEEL)
    b.put("DiningChair", 45, 22, stuff=WOOD, rot="east")
    b.put("DiningChair", 47, 22, stuff=WOOD, rot="west")
    b.put("Table2x2c", 46, 18, stuff=WOOD)
    b.put("DiningChair", 45, 18, stuff=WOOD, rot="east")
    b.put("DiningChair", 48, 19, stuff=WOOD, rot="west")
    b.put("StandingLamp", 48, 23)

    # ---- dining hall, kitchen, freezer ------------------------------------
    for x, z in ((29, 31), (33, 31), (29, 35), (33, 35)):
        b.put("Table2x2c", x, z, stuff=WOOD)
        b.put("DiningChair", x - 1, z, stuff=WOOD, rot="east")
        b.put("DiningChair", x + 2, z + 1, stuff=WOOD, rot="west")
        b.put("DiningChair", x, z - 1, stuff=WOOD, rot="north")
        b.put("DiningChair", x + 1, z + 2, stuff=WOOD, rot="south")
    b.put("StandingLamp", 27, 37)
    b.put("StandingLamp", 35, 29)
    b.put("ElectricStove", 28, 43, rot="south")
    b.put("TableButcher", 27, 41, stuff=WOOD, rot="east")
    b.put("ShelfSmall", 27, 39, stuff=STEEL)
    b.put("StandingLamp", 30, 43)
    for z in (39, 41, 43):
        b.put("Shelf", 34, z, stuff=STEEL)
    b.put("Shelf", 32, 43, stuff=STEEL)
    b.put("Cooler", 33, 44, replace=True)
    b.put("StandingLamp", 32, 39)

    # ---- bedrooms ----------------------------------------------------------
    for x, z in ((37, 31), (37, 36), (37, 42)):
        b.put("Bed", x, z, stuff=WOOD)
        b.put("Dresser", 39, z + 1, stuff=WOOD, rot="south")
    for x, z in ((48, 29), (48, 34), (48, 39)):
        b.put("Bed", x, z, stuff=WOOD)
        b.put("Dresser", 46, z, stuff=WOOD)
    for z in (32, 37, 43):                                # a lamp in each bedroom's back corner
        b.put("StandingLamp", 40, z)
        b.put("StandingLamp", 48, z)
    b.barricade([(25, 23), (25, 29)], G)                  # corridor cover behind the fallback doors
    b.barricade([(33, 25), (38, 27)], G)
    # Corridor lamps against the walls, clear of the doors and the trunk under the floor.
    for cell in ((25, 15), (25, 39), (27, 25), (43, 9), (42, 21), (42, 37)):
        b.put("StandingLamp", *cell)

    # ---- approaches --------------------------------------------------------
    b.trees([(3, 33), (6, 36), (2, 18), (5, 14), (7, 20), (3, 8), (6, 4), (15, 6), (26, 6), (38, 6),
             (48, 3), (52, 6), (52, 20), (51, 33), (53, 44), (30, 47), (18, 47), (8, 46), (44, 47), (1, 46)])
    b.chunks([(5, 23), (7, 30), (3, 27), (20, 3), (33, 3), (47, 5)])
    b.sandbags([(6, 23), (7, 23), (6, 29), (7, 29)])      # an old outer picket by the road

    # ---- yard and gate lamps: the yard's and the gate's hang off the exposed feed, the postern's off the trunk ----
    b.put("StandingLamp", 13, 19)
    b.put("StandingLamp", 13, 33)
    b.put("StandingLamp", 8, 23)                          # outside the gate, at the old picket
    b.put("StandingLamp", 44, 7)                          # outside the south postern

    # ---- wiring, last so no run ends up under furniture ---------------------
    # Exposed feed: out of the power room, along the yard's south, east and north edges.
    b.conduit((15, 17), (15, 19), (22, 19), (22, 33), (17, 33))
    b.conduit((15, 18), (9, 18), (9, 22), hidden=True)   # on inside the walls to the lamp outside the gate
    # Hidden trunk under the corridors and inside the walls for the rest of the base.
    b.conduit((15, 13), (24, 13), (24, 26), (43, 26), (43, 40), hidden=True)
    b.conduit((24, 26), (24, 40), (20, 40), hidden=True)
    b.conduit((43, 26), (43, 12), hidden=True)
    b.conduit((26, 26), (26, 44), (32, 44), hidden=True)
    # Inside the power room: the batteries and all three generators onto the trunk.
    b.conduit((14, 11), (10, 11), (10, 14), (13, 14), (13, 16))
    b.conduit((13, 14), (13, 13), (15, 13))

    b.zones(
        defender_cells=[(20, 22), (20, 24), (20, 26), (20, 28), (20, 30), (21, 23), (21, 29),
                        (24, 26), (42, 12), (42, 10), (30, 26), (37, 26)],
        attacker_edges=["west", "south"],
        colony_center=(31, 26))
    return b


def ridge(x):
    """The row the ridge starts at: ragged, and never lower than the colony's own ground."""
    return 93 + round(4 * noise(SEED, x, 0, 6)) - 2


def ground(b, wilds):
    # ---- water: the brook down from the ridge, the feeder to the colony's pond, the mere ----
    b.ground(wilds.band(BROOK, 3.0, wobble=0.5), "WaterShallow")
    b.ground(wilds.band([(47, 82), (57, 81)], 1.8), "WaterShallow")
    b.ground(wilds.blob(27, 36, 5.5, 3.6, rough=0.25), "WaterShallow")
    b.ground(wilds.blob(27, 36, 3.2, 1.9, rough=0.2), "WaterDeep")

    # ---- roads -------------------------------------------------------------
    b.fill((0, 64, 38, 68), "Gravel")                     # the west road, up to the colony's own stretch
    b.bridge(rect_iter((39, 64, 45, 68)))
    b.fill((46, 64, 53, 68), "Gravel")
    b.fill((95, 0, 100, 39), "Gravel")                    # the south road
    b.fill((77, 6, 78, 33), "Gravel")                     # the lanes between the fields
    b.fill((60, 19, 94, 20), "Gravel")
    b.fill((101, 18, 114, 19), "Gravel")                  # the farm track off the south road
    b.ground(wilds.band([(24, 70), (24, 78), (24, 86)], 1.6), "Gravel")       # the path up to the old mine
    b.ground(wilds.band([(14, 63), (12, 54), (11, 48)], 1.6), "Gravel")       # the path to the chapel

    # ---- rock: the ridge, its spur over the old mine, the knoll --------------
    b.rock([(x, z) for x in range(W) for z in range(H) if z >= ridge(x)])
    b.rock(wilds.blob(24, 94, 14, 12, rough=0.3))
    b.rock(wilds.blob(8, 34, 4.5, 3.5), "Slate", roof=None)
    wilds.fill_pockets()


def bar(b):
    """The picket on the west road: a blockhouse north of it, a gun pit south of it, a chicane across it."""
    b.room((26, 71, 33, 77), G, CONCRETE, doors=[(29, 71)], door_stuff=STEEL)
    b.put("Bed", 27, 75, stuff=WOOD)
    b.put("Bed", 28, 75, stuff=WOOD)
    b.put("Table1x2c", 32, 73, stuff=WOOD)
    b.put("DiningChair", 31, 73, stuff=WOOD, rot="east")
    b.put("Shelf", 30, 76, stuff=WOOD)
    b.item("Gun_BoltActionRifle", 27, 72)
    b.item("Gun_PumpShotgun", 28, 72)
    b.item("MedicineHerbal", 32, 72)
    b.barricade([(27, 64), (27, 65), (31, 66), (31, 67), (31, 68)], STEEL)
    b.sandbags([c for c in outline((26, 57, 33, 61)) if c != (33, 59)])
    b.turret(30, 59)
    b.generator(27, 58)
    b.sandbags([(24, 72), (24, 73), (24, 74), (24, 75)])
    b.put("StandingLamp", 27, 60)
    b.put("StandingLamp", 32, 76)
    # The pit's generator lights the blockhouse too: out of the pit's mouth, over the road, up its wall.
    b.conduit((29, 58), (32, 58), (32, 59), (34, 59), (34, 71))
    b.conduit((34, 71), (33, 71), (33, 75), hidden=True)


def mine(b):
    """The old mine in the spur: a path to a door in the rock, a one-wide adit, a gallery with what was left."""
    b.door(24, 87, WOOD)
    b.carve(line(24, 80, 24, 86) + line(24, 88, 24, 89), "Gravel")
    b.carve(rect_iter((18, 90, 31, 95)), "Gravel")
    b.chunks([(19, 91), (23, 95), (28, 90), (31, 93)])
    b.items("Steel", [(18, 94), (19, 94), (18, 95)])
    b.items("ComponentIndustrial", [(30, 95), (31, 95)])
    b.item("Gun_BoltActionRifle", 29, 92)
    b.item("Weapon_GrenadeMolotov", 30, 92)
    b.put("Bed", 21, 93, stuff=WOOD)


def farm(b):
    # ---- four fields south of the walls, fenced on the west and north --------
    for rect in ((62, 8, 76, 17), (79, 8, 93, 17), (62, 22, 76, 31), (79, 22, 93, 31)):
        field(b, rect)
    fence(b, line(60, 8, 60, 31), gaps=[(60, 19), (60, 20)])
    fence(b, line(61, 33, 93, 33), gaps=[(77, 33), (78, 33)])

    # ---- farmhouse, east of the south road -------------------------------------
    b.room((104, 21, 113, 29), WOOD, PLANK, doors=[(107, 21), (113, 26)])
    b.wall(line(109, 21, 109, 29), WOOD)
    b.door(109, 25, WOOD)
    b.put("Table2x2c", 105, 26, stuff=WOOD)
    b.put("DiningChair", 107, 26, stuff=WOOD, rot="west")
    b.put("DiningChair", 105, 28, stuff=WOOD, rot="south")
    b.put("TableButcher", 105, 23, stuff=WOOD, rot="east")
    b.put("ShelfSmall", 108, 28, stuff=WOOD)
    b.item("MeleeWeapon_Knife", 108, 22, stuff=STEEL)
    b.put("Bed", 110, 27, stuff=WOOD)
    b.put("Bed", 111, 27, stuff=WOOD)
    b.put("Dresser", 110, 22, stuff=WOOD)
    b.item("Gun_PumpShotgun", 112, 22)

    # ---- barn, with three stalls along its north wall ---------------------------
    b.room((103, 6, 114, 15), WOOD, PLANK, doors=[(108, 6), (114, 11)])
    b.barricade([(107, 12), (107, 13), (107, 14), (110, 12), (110, 13), (110, 14)], WOOD)
    b.put("Shelf", 104, 7, stuff=WOOD)
    b.put("Shelf", 111, 7, stuff=WOOD)
    b.items("WoodLog", [(112, 13), (113, 13), (112, 14)])
    b.item("Steel", 104, 10)
    b.ground([(102, 16)], "WaterShallow")                 # the yard well

    # ---- the farm's generator in the yard: along inside the barn wall, over the track to the house ----
    b.generator(110, 16)
    b.conduit((104, 15), (113, 15), hidden=True)
    b.conduit((110, 18), (110, 21))
    for cell in ((104, 14), (113, 14), (108, 23), (112, 23)):
        b.put("StandingLamp", *cell)

    # ---- paddock ------------------------------------------------------------------
    fence(b, outline((104, 31, 114, 38)), gaps=[(104, 35)])
    b.ground([(112, 36), (113, 36)], "WaterShallow")


def outliers(b):
    # ---- the orchard and its shed, outside the back door ------------------------
    b.trees([(x, z) for x in (111, 114, 117) for z in range(52, 76, 3)])
    b.room((110, 78, 116, 83), WOOD, PLANK, doors=[(113, 78)])
    b.put("Shelf", 111, 82, stuff=WOOD)
    b.items("WoodLog", [(115, 80), (115, 81)])

    # ---- the ruined chapel on the knoll: a slate shell with no roof --------------
    shell = [c for c in outline((6, 40, 14, 47))
             if c not in ((10, 40), (6, 43), (6, 44), (14, 45), (11, 47), (12, 47), (13, 47), (14, 47), (14, 46))]
    b.wall(shell, SLATE)
    b.fill((7, 41, 13, 46), FLAG)
    for cell in ((6, 42), (14, 44), (10, 47)):
        b.put("Wall", *cell, stuff=SLATE, replace=True, hp_ratio=0.4)
    b.chunks([(12, 48), (15, 46), (13, 45), (8, 42), (5, 44)], "ChunkSlate")

    # ---- the burying ground beside it ----------------------------------------------
    fence(b, outline((17, 41, 24, 47)), gaps=[(17, 44)], stuff=G)
    b.chunks([(x, z) for x in (19, 21, 23) for z in (43, 45)])

    # ---- the ranger's cabin, north of the road -------------------------------------
    b.room((3, 79, 9, 84), WOOD, PLANK, doors=[(6, 79)])
    b.put("Bed", 4, 82, stuff=WOOD)
    b.put("Table1x2c", 8, 81, stuff=WOOD)
    b.put("DiningChair", 7, 81, stuff=WOOD, rot="east")
    b.item("Gun_SniperRifle", 5, 80)
    b.item("MedicineHerbal", 4, 80)
    b.put("StandingLamp", 8, 83)
    b.generator(5, 85)                                    # behind the cabin

    # ---- the woodcutters' cabin in Harrow wood -------------------------------------
    b.room((36, 12, 42, 17), WOOD, PLANK, doors=[(39, 12)])
    b.put("Bed", 37, 15, stuff=WOOD)
    b.put("Table1x2c", 41, 14, stuff=WOOD)
    b.put("DiningChair", 40, 14, stuff=WOOD, rot="east")
    b.items("WoodLog", [(44, 13), (44, 14), (45, 13), (37, 13)])
    b.put("StandingLamp", 41, 16)
    b.generator(43, 15)                                   # by the log pile

    # ---- trees along the west road ---------------------------------------------------
    b.trees([(x, z) for x in (8, 12, 16, 20) for z in (62, 70)] + [(48, 62), (51, 62), (48, 70), (51, 70)])


def battery(b):
    """The mortar pit behind the back door, on the side away from the raids, with its shells in the orchard shed.

    The corridor trunk runs on under the back door and up inside the wall to the pit, where a
    fourth generator joins the colony's net; the same run lights the door, the pit and the shed.
    """
    b.conduit((97, 66), (103, 66), (103, 76), hidden=True)
    b.conduit((103, 76), (108, 76), (108, 79))
    b.generator(108, 80)
    b.mortar(105, 79)
    b.sandbags([c for c in outline((104, 77, 107, 81)) if c != (105, 77)])
    b.put("StandingLamp", 106, 78)
    b.put("StandingLamp", 104, 64)                        # outside the back door
    b.items("Shell_HighExplosive", [(111, 79), (111, 80), (111, 81), (112, 80), (112, 81)])
    b.put("StandingLamp", 114, 82)                        # the shed


def country(b, wilds):
    land = Country(b, wilds, open=[(44, 36, 119, 91)])   # the colony keeps its field of fire clear
    land.woods((1, 1, 58, 56), 0.2, 0.9)                  # Harrow wood
    land.woods((1, 69, 52, 92), 0.18, 0.8)                # the woods under the spur
    land.woods((100, 1, 118, 5), 0.1)
    land.woods((1, 1, 118, 98), 0.012, 0.0)               # loose trees everywhere else
    land.stones((1, 1, 118, 98), 0.006)
    land.stones((1, 84, 118, 92), 0.04)                   # scree under the ridge


def build():
    colony = core()
    b = Builder("harrow_ridge_colony", W, H)
    b.zones(
        defender_cells=[(x + OX, z + OZ) for x, z in colony.defender_cells] + [(29, 74), (31, 60)],
        attacker_edges=colony.attacker_edges,
        colony_center=(colony.colony_center[0] + OX, colony.colony_center[1] + OZ))
    wilds = Wilds(b, SEED)
    ground(b, wilds)
    b.stamp(colony, OX, OZ)
    bar(b)
    mine(b)
    farm(b)
    outliers(b)
    battery(b)
    country(b, wilds)
    wilds.landscape(("Plant_TreeBirch", "Plant_TreeMaple"), "Riverbank", [
        ("GrasslandSoil", 16, [(6, 78), (23, 86), (37, 77), (62, 91)]),
        ("MarshyTerrain", 7, [(7, 13), (18, 28), (35, 39), (37, 54)]),
        ("PackedDirt", 4, [(23, 21), (31, 15), (44, 13), (57, 22)]),
    ])
    return b
