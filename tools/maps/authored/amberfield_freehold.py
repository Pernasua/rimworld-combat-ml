"""Amberfield Freehold: a walled market town with its farms, mill and outposts, on a 120 by 100 map.

The town is four blocks round a crossing: a slate keep, a court of houses, the works and
barracks, and the commons with the tavern, the hospital and the power house. The west gate
stands open between two towers; the south gate and the north postern are doors; the east
wall is breached where it faces the brook. Twenty cells out on the west road a tollgate
blockhouse and a sandbagged gun pit hold the approach. South-west of them lie a farmhouse,
a barn, a paddock, four potato fields and an orchard; north of the town a mill stands over
the brook below its pond; a watchtower sits under the crag in the north-west woods.
"""
from tools.maps.authored.builder import Builder, line, outline, rect_iter
from tools.maps.authored.wilds import Wilds

G, SLATE, SAND, LIME = "BlocksGranite", "BlocksSlate", "BlocksSandstone", "BlocksLimestone"
STEEL, WOOD = "Steel", "WoodLog"
FLAG, PLANK, CONCRETE, STERILE = "FlagstoneGranite", "WoodPlankFloor", "Concrete", "SterileTile"
W, H = 120, 100
BROOK = [(70, 99), (68, 93), (67, 87), (75, 83), (84, 81), (93, 80), (101, 76), (104, 67), (105, 52), (103, 40),
         (106, 26), (104, 12), (107, 0)]


def frame(rect, depth):
    """The cells of a rect within `depth` of its edge."""
    x0, z0, x1, z1 = rect
    return [(x, z) for x, z in rect_iter(rect) if min(x - x0, x1 - x, z - z0, z1 - z) < depth]


def field(b, rect):
    """Tilled soil with a potato furrow in every other row."""
    b.fill(rect, "SoilRich")
    b.crops([(x, z) for x, z in rect_iter(rect) if (z - rect[1]) % 2 == 0])


def fence(b, cells, gaps=()):
    b.barricade([c for c in cells if c not in gaps and c not in b.occ], WOOD)


def ground(b, wilds):
    # ---- water: the brook down from the north edge, the millpond, two pools ----
    b.ground(wilds.band(BROOK, 3.2, wobble=0.5), "WaterShallow")
    b.ground(wilds.blob(67, 87, 7.5, 5, rough=0.25), "WaterShallow")
    b.ground(wilds.blob(67, 87, 5, 3, rough=0.2), "WaterDeep")
    b.ground(wilds.blob(104.5, 60, 1.2, 2.6, rough=0.2), "WaterDeep")
    b.ground(wilds.blob(104.5, 19, 1.2, 2.2, rough=0.2), "WaterDeep")
    b.ground(wilds.blob(13, 42, 3.2, 2.2), "WaterShallow")                    # the duck pond by the track

    # ---- roads -------------------------------------------------------------
    b.fill((0, 49, 47, 51), "Gravel")                     # west road
    b.fill((74, 0, 76, 23), "Gravel")                     # south road
    b.fill((36, 25, 37, 48), "Gravel")                    # farm track, down from the road
    b.fill((8, 25, 35, 26), "Gravel")
    b.fill((21, 6, 22, 24), "Gravel")                     # the lanes between the fields
    b.fill((9, 14, 34, 15), "Gravel")
    b.fill((82, 74, 84, 78), "Gravel")                    # the path from the postern to the mill
    b.ground(wilds.band([(30, 73), (33, 62), (36, 52)], 1.7), "Gravel")       # the tower path
    b.fill((82, 79, 84, 83), PLANK)                       # the mill bridge

    # ---- rock: the crag in the north-west, an outcrop in the south-east ------
    crag = wilds.blob(18, 86, 11, 7, rough=0.35) + wilds.blob(8, 94, 6, 5) + wilds.blob(31, 92, 4, 3)
    b.rock([c for c in crag if c[0] >= 4])
    b.rock([c for c in wilds.blob(113, 10, 4.5, 3.5) if c[1] >= 4], "Slate", roof=None)
    wilds.fill_pockets()


def town(b):
    # ---- curtain wall: open at the west gate, breached on the east ---------
    gate, breach = line(52, 49, 52, 51), line(98, 40, 98, 42)
    b.wall([c for c in outline((52, 27, 98, 73)) if c not in gate + breach], G)
    b.ground(frame((53, 28, 97, 72), 2), "Gravel")        # the lane inside the wall
    b.fill((53, 48, 97, 52), FLAG)                        # the boulevard from the west gate
    b.fill((73, 28, 77, 72), FLAG)                        # the avenue from the south gate
    b.door(75, 27, STEEL)                                 # south gate
    b.door(83, 73, WOOD)                                  # north postern
    b.fill((73, 24, 77, 26), FLAG)
    for cell in ((98, 39), (98, 43)):                     # the wall either side of the breach is cracked
        b.put("Wall", *cell, stuff=G, replace=True, hp_ratio=0.45)
    b.chunks([(99, 40), (100, 42), (97, 41), (99, 43)])

    # ---- west gate: two towers, a passage, a chicane before it ---------------
    b.room((48, 44, 52, 48), G, CONCRETE, doors=[(52, 46)], door_stuff=STEEL)
    b.room((48, 52, 52, 56), G, CONCRETE, doors=[(52, 54)], door_stuff=STEEL)
    b.fill((48, 49, 52, 51), FLAG)
    b.put("Bed", 49, 45, stuff=WOOD)
    b.item("Gun_BoltActionRifle", 50, 47)
    b.item("Apparel_SimpleHelmet", 49, 47, stuff=STEEL)
    b.put("Bed", 49, 53, stuff=WOOD)
    b.item("Gun_PumpShotgun", 50, 55)
    b.item("Weapon_GrenadeFrag", 49, 55)
    b.barricade([(46, 49), (46, 50), (43, 50), (43, 51)], G)
    b.sandbags([(57, 48), (57, 49), (57, 51), (57, 52)])
    b.turret(60, 48)
    b.turret(60, 52)

    # ---- south gate and the crossing ---------------------------------------
    b.barricade([(73, 25), (77, 25)], G)
    b.sandbags([(73, 32), (74, 32), (76, 32), (77, 32)])
    b.turret(73, 35)
    b.turret(80, 52)

    # ---- the keep (north-east block) ---------------------------------------
    b.wall(outline((78, 53, 95, 70)), SLATE)
    for run in (line(86, 53, 86, 70), line(78, 62, 86, 62), line(86, 59, 95, 59), line(86, 65, 95, 65)):
        b.wall(run, SLATE)
    b.roof(rect_iter((78, 53, 95, 70)))
    b.fill((79, 54, 85, 61), FLAG)                        # great hall
    b.fill((87, 54, 94, 58), CONCRETE)                    # armory
    b.fill((87, 60, 94, 64), PLANK)                       # council room
    b.fill((87, 66, 94, 69), CONCRETE)                    # vault
    b.fill((79, 63, 85, 69), PLANK)                       # chambers
    for x, z in ((82, 53), (78, 58), (90, 65)):
        b.door(x, z, STEEL)
    for x, z in ((86, 56), (86, 61), (82, 62)):
        b.door(x, z, WOOD)
    b.put("Table2x2c", 80, 59, stuff=WOOD)
    b.put("DiningChair", 79, 60, stuff=WOOD, rot="east")
    b.put("DiningChair", 80, 61, stuff=WOOD, rot="south")
    b.put("DiningChair", 81, 61, stuff=WOOD, rot="south")
    b.put("Table2x2c", 84, 58, stuff=WOOD)
    b.put("DiningChair", 83, 58, stuff=WOOD, rot="east")
    b.put("DiningChair", 83, 59, stuff=WOOD, rot="east")
    b.put("DiningChair", 84, 60, stuff=WOOD, rot="south")
    b.put("StandingLamp", 79, 54, power_on=True)
    b.put("StandingLamp", 85, 54, power_on=True)
    # The armory: racks on the north wall, outfit stands round the walls, the lane from the door clear.
    for x in (88, 91):
        b.put("Shelf", x, 58, stuff=STEEL)
    b.items("Gun_AssaultRifle", [(89, 54), (90, 54)])
    b.item("Gun_SniperRifle", 92, 54)
    b.item("Gun_LMG", 93, 54)
    b.item("Gun_ChainShotgun", 94, 56)
    b.item("Gun_PumpShotgun", 88, 54)
    b.item("Gun_HeavySMG", 92, 57)
    b.item("MeleeWeapon_LongSword", 88, 57, stuff=STEEL)
    b.item("MeleeWeapon_Gladius", 89, 57, stuff=STEEL)
    b.items("Weapon_GrenadeFrag", [(94, 54), (91, 57)])
    b.items("Apparel_ArmorRecon", [(93, 58), (94, 57), (90, 58)])
    b.items("Apparel_SimpleHelmet", [(87, 54), (87, 58), (94, 55)], stuff=STEEL)
    b.item("Apparel_ShieldBelt", 91, 54)
    b.put("StandingLamp", 94, 58, power_on=True)
    b.put("CommsConsole", 93, 63)
    b.put("Table2x2c", 88, 63, stuff=WOOD)
    b.put("DiningChair", 87, 63, stuff=WOOD, rot="east")
    b.put("DiningChair", 90, 63, stuff=WOOD, rot="west")
    b.put("StandingLamp", 94, 60, power_on=True)
    b.put("Shelf", 87, 69, stuff=STEEL)
    b.put("Shelf", 92, 69, stuff=STEEL)
    b.items("Steel", [(87, 66), (88, 66), (87, 67)])
    b.items("ComponentIndustrial", [(93, 67), (94, 67)])
    b.items("MedicineIndustrial", [(92, 66), (93, 66)])
    b.item("Apparel_ShieldBelt", 94, 66)
    b.item("Apparel_SmokepopBelt", 94, 69)
    b.put("StandingLamp", 91, 66, power_on=True)
    b.put("Bed", 79, 68, stuff=WOOD)
    b.put("Bed", 80, 68, stuff=WOOD)
    b.put("Dresser", 84, 69, stuff=WOOD)
    b.put("Table1x2c", 85, 64, stuff=WOOD)
    b.put("DiningChair", 84, 64, stuff=WOOD, rot="east")
    b.put("ChessTable", 80, 64, stuff=WOOD)
    b.put("StandingLamp", 79, 63, power_on=True)

    # ---- the court of houses (north-west block) ------------------------------
    entry = [(63, 53), (64, 53)]
    b.wall([c for c in outline((55, 53, 72, 70)) if c not in entry], SAND)
    for run in (line(60, 53, 60, 70), line(67, 53, 67, 70), line(55, 58, 60, 58), line(67, 58, 72, 58),
                line(55, 65, 72, 65)):
        b.wall(run, SAND)
    b.roof(rect_iter((55, 53, 72, 70)))
    b.unroof(list(rect_iter((61, 54, 66, 64))) + entry)
    for rect in ((56, 54, 59, 57), (68, 54, 71, 57), (56, 59, 59, 64), (68, 59, 71, 64), (56, 66, 59, 69),
                 (61, 66, 66, 69), (68, 66, 71, 69)):
        b.fill(rect, PLANK)
    b.fill((63, 53, 64, 58), FLAG)
    for x, z in ((58, 53), (69, 53), (60, 61), (67, 61), (72, 62), (57, 70), (63, 65), (72, 68)):
        b.door(x, z, WOOD)
    b.put("Bed", 56, 56, stuff=WOOD)                      # south-west house
    b.put("Dresser", 58, 57, stuff=WOOD)
    b.put("Table1x2c", 56, 54, stuff=WOOD, rot="east")
    b.put("DiningChair", 57, 55, stuff=WOOD, rot="south")
    b.put("Bed", 71, 56, stuff=WOOD)                      # south-east house
    b.put("Dresser", 68, 57, stuff=WOOD)
    b.put("Table1x2c", 70, 54, stuff=WOOD, rot="east")
    b.put("DiningChair", 70, 55, stuff=WOOD, rot="south")
    b.put("Bed", 56, 63, stuff=WOOD)                      # west house
    b.put("Bed", 57, 63, stuff=WOOD)
    b.put("Dresser", 56, 59, stuff=WOOD)
    b.put("Table1x2c", 56, 61, stuff=WOOD)
    b.put("DiningChair", 57, 61, stuff=WOOD, rot="west")
    b.put("ShelfSmall", 59, 64, stuff=WOOD)
    b.put("Bed", 68, 63, stuff=WOOD)                      # east house, with a door to each side
    b.put("Bed", 69, 63, stuff=WOOD)
    b.put("Dresser", 70, 59, stuff=WOOD)
    b.put("ChessTable", 68, 59, stuff=WOOD)
    b.put("DiningChair", 69, 59, stuff=WOOD, rot="west")
    b.put("Bed", 56, 66, stuff=WOOD)                      # north-west house
    b.put("Bed", 59, 66, stuff=WOOD)
    b.put("Dresser", 58, 69, stuff=WOOD)
    b.put("Bed", 61, 68, stuff=WOOD)                      # north house
    b.put("Bed", 62, 68, stuff=WOOD)
    b.put("Bed", 66, 68, stuff=WOOD)
    b.put("Table2x2c", 64, 67, stuff=WOOD)
    b.put("DiningChair", 63, 68, stuff=WOOD, rot="east")
    b.put("DiningChair", 66, 67, stuff=WOOD, rot="west")
    b.put("Bed", 68, 68, stuff=WOOD)                      # north-east house
    b.put("Bed", 69, 68, stuff=WOOD)
    b.put("Dresser", 70, 66, stuff=WOOD)
    b.put("Table1x2c", 68, 66, stuff=WOOD, rot="east")
    b.put("Table2x2c", 63, 59, stuff=WOOD)                # the court
    b.put("DiningChair", 62, 59, stuff=WOOD, rot="east")
    b.put("DiningChair", 65, 60, stuff=WOOD, rot="west")
    b.trees([(62, 63), (65, 56), (61, 55)])
    # A lamp in each house, and one in the court; the feed runs inside the house walls.
    for cell in ((59, 56), (68, 56), (59, 59), (71, 64), (59, 68), (66, 66), (70, 69), (66, 64)):
        b.put("StandingLamp", *cell, power_on=True)

    # ---- the works and the barracks (south-west block) -----------------------
    b.wall(outline((55, 30, 72, 47)), G)
    b.wall(line(55, 38, 72, 38), G)
    b.wall(line(64, 38, 64, 47), G)
    b.roof(rect_iter((55, 30, 72, 47)))
    b.fill((56, 39, 63, 46), CONCRETE)                    # smithy
    b.fill((65, 39, 71, 46), CONCRETE)                    # storehouse
    b.fill((56, 31, 71, 37), PLANK)                       # barracks
    for x, z in ((59, 47), (60, 38), (63, 30)):
        b.door(x, z, WOOD)
    b.door(72, 43, STEEL)
    b.put("ElectricSmithy", 62, 46, power_on=True)
    b.put("TableMachining", 56, 42, rot="east", power_on=True)
    b.put("TableStonecutter", 63, 42, stuff=STEEL, rot="west")
    b.put("Shelf", 56, 39, stuff=STEEL)
    b.items("Steel", [(62, 39), (63, 39)])
    b.put("StandingLamp", 56, 46, power_on=True)
    b.put("StandingLamp", 63, 40, power_on=True)
    for x in (65, 68):
        b.put("Shelf", x, 45, stuff=WOOD)
        b.put("Shelf", x, 41, stuff=WOOD)
    b.items("Steel", [(65, 46), (66, 46), (67, 46)])
    b.items("WoodLog", [(69, 46), (70, 46)])
    b.items("ComponentIndustrial", [(65, 39), (66, 39)])
    b.items("Chemfuel", [(70, 39), (71, 39)])
    b.put("StandingLamp", 68, 39, power_on=True)
    for x in (56, 58, 62, 64, 66, 68, 70):
        b.put("Bed", x, 36, stuff=WOOD)
    for x in (56, 59, 66, 69):
        b.put("Dresser", x, 31, stuff=WOOD)
    b.put("Table2x2c", 61, 32, stuff=WOOD)
    b.put("DiningChair", 60, 32, stuff=WOOD, rot="east")
    b.put("DiningChair", 63, 33, stuff=WOOD, rot="west")
    b.item("Gun_BoltActionRifle", 71, 31)
    b.item("Gun_Autopistol", 71, 32)
    b.item("Apparel_ArmorRecon", 71, 33)
    b.put("StandingLamp", 56, 34, power_on=True)
    b.put("StandingLamp", 71, 35, power_on=True)

    # ---- the commons (south-east block): tavern, kitchen, hospital, power ------
    b.wall(outline((78, 30, 95, 47)), LIME)
    for run in (line(78, 38, 95, 38), line(88, 38, 88, 47), line(87, 30, 87, 38)):
        b.wall(run, LIME)
    b.roof(rect_iter((78, 30, 95, 47)))
    b.fill((79, 39, 87, 46), PLANK)                       # tavern
    b.fill((89, 39, 94, 46), STERILE)                     # kitchen
    b.fill((79, 31, 86, 37), STERILE)                     # hospital
    b.fill((88, 31, 94, 37), CONCRETE)                    # power house
    for x, z in ((82, 47), (82, 38), (88, 43), (95, 44), (78, 34)):
        b.door(x, z, WOOD)
    b.door(91, 30, STEEL)
    for x, z in ((80, 43), (84, 43), (84, 40)):
        b.put("Table2x2c", x, z, stuff=WOOD)
        b.put("DiningChair", x - 1, z, stuff=WOOD, rot="east")
        b.put("DiningChair", x + 2, z + 1, stuff=WOOD, rot="west")
    b.put("ChessTable", 80, 40, stuff=WOOD)
    b.put("DiningChair", 79, 40, stuff=WOOD, rot="east")
    b.put("StandingLamp", 87, 46, power_on=True)
    b.put("StandingLamp", 79, 46, power_on=True)
    b.put("ElectricStove", 92, 46, power_on=True)
    b.put("TableButcher", 93, 39, stuff=WOOD)
    b.put("ShelfSmall", 89, 46, stuff=WOOD)
    b.put("Shelf", 93, 42, stuff=WOOD, rot="east")
    b.put("StandingLamp", 89, 39, power_on=True)
    for x in (80, 82, 84, 86):
        b.put("HospitalBed", x, 31, stuff=STEEL)
    b.put("VitalsMonitor", 81, 31, power_on=True)
    b.put("VitalsMonitor", 85, 31, power_on=True)
    b.items("MedicineIndustrial", [(84, 37), (85, 37), (86, 37)])
    b.items("MedicineHerbal", [(79, 37), (80, 37)])
    b.put("StandingLamp", 86, 35, power_on=True)
    b.generator(88, 35)
    b.generator(91, 35)
    b.generator(93, 32)
    b.put("Battery", 94, 35)
    b.put("Battery", 88, 32)
    b.items("WoodLog", [(89, 32), (89, 31)])
    b.put("StandingLamp", 94, 37, power_on=True)

    # ---- market stalls and carts along the two streets -----------------------
    for x, z in ((66, 48), (66, 52), (86, 48), (90, 52)):
        b.put("Shelf", x, z, stuff=WOOD)
    b.put("Table1x2c", 68, 48, stuff=WOOD, rot="east")
    b.put("Table1x2c", 88, 48, stuff=WOOD, rot="east")
    b.barricade([(66, 50), (67, 50), (88, 50), (89, 50), (86, 52), (87, 52), (75, 41), (76, 41), (74, 60), (75, 60)],
                WOOD)

    # ---- lamps either side of the gates and postern, and at the crossing ------
    for cell in ((53, 48), (47, 48), (73, 28), (77, 26), (85, 72), (85, 74), (78, 52)):
        b.put("StandingLamp", *cell, power_on=True)

    # ---- power: one bus south through the hospital, one north to the keep ------
    b.conduit((88, 34), (94, 34), hidden=True)            # the power house bus
    b.conduit((88, 34), (78, 34), hidden=True)
    b.conduit((77, 34), (73, 34))                         # across the avenue, in the open
    b.conduit((72, 34), (60, 34), (60, 47), hidden=True)  # through the barracks into the smithy wall
    b.conduit((90, 34), (90, 45), (82, 45), (82, 47), hidden=True)
    b.conduit((82, 48), (82, 52))                         # across the boulevard, in the open
    b.conduit((82, 53), (82, 61), (92, 61), hidden=True)  # up the hall to the council room
    # Along the smithy's north wall to the west gate, and across the boulevard into the court's walls.
    b.conduit((61, 47), (55, 47), hidden=True)
    b.conduit((54, 47), (52, 47))
    b.conduit((61, 48), (61, 52))
    b.conduit((61, 53), (60, 53), (60, 65), (67, 65), (67, 58), hidden=True)
    # Down the barracks' east wall and along inside the south wall: the south gate and the field shed.
    b.conduit((72, 34), (72, 30), hidden=True)
    b.conduit((72, 29), (72, 28))
    b.conduit((64, 27), (77, 27), hidden=True)
    b.conduit((64, 26), (64, 25))
    # North through the chambers and out under the postern wall, along the path and over the bridge to the mill.
    b.conduit((82, 61), (82, 70), hidden=True)
    b.conduit((82, 71), (82, 85))


def tollgate(b):
    """The picket on the west road: a blockhouse north of it, a gun pit south of it, a bar across it."""
    b.room((24, 54, 31, 60), G, CONCRETE, doors=[(28, 54)], door_stuff=STEEL)
    b.put("Bed", 25, 58, stuff=WOOD)
    b.put("Bed", 26, 58, stuff=WOOD)
    b.put("Table1x2c", 30, 56, stuff=WOOD)
    b.put("DiningChair", 29, 56, stuff=WOOD, rot="east")
    b.put("Shelf", 29, 59, stuff=WOOD)
    b.item("Gun_BoltActionRifle", 25, 55)
    b.item("Gun_PumpShotgun", 26, 55)
    b.item("MedicineHerbal", 30, 55)
    b.barricade([(25, 49), (25, 50), (29, 50), (29, 51)], STEEL)
    b.sandbags([c for c in outline((24, 43, 31, 47)) if c != (31, 45)])
    b.turret(27, 45)
    b.generator(29, 44)
    b.sandbags([(22, 55), (22, 56), (22, 57), (22, 58)])
    b.put("StandingLamp", 25, 44, power_on=True)
    b.put("StandingLamp", 30, 58, power_on=True)
    # The pit's generator lights the blockhouse too: out of the pit's mouth, over the road, up its wall.
    b.conduit((31, 45), (32, 45), (32, 54))
    b.conduit((32, 54), (31, 54), (31, 58), hidden=True)


def farm(b):
    # ---- farmhouse ----------------------------------------------------------
    b.room((9, 29, 18, 37), WOOD, PLANK, doors=[(12, 29), (18, 34)])
    b.wall(line(14, 29, 14, 37), WOOD)
    b.door(14, 33, WOOD)
    b.put("Table2x2c", 10, 34, stuff=WOOD)
    b.put("DiningChair", 12, 34, stuff=WOOD, rot="west")
    b.put("DiningChair", 10, 36, stuff=WOOD, rot="south")
    b.put("TableButcher", 10, 31, stuff=WOOD, rot="east")
    b.put("ShelfSmall", 13, 36, stuff=WOOD)
    b.item("MeleeWeapon_Knife", 13, 30, stuff=STEEL)
    b.put("Bed", 15, 35, stuff=WOOD)
    b.put("Bed", 16, 35, stuff=WOOD)
    b.put("Dresser", 15, 30, stuff=WOOD)
    b.item("Gun_PumpShotgun", 17, 30)

    # ---- barn, with three stalls along its north wall -------------------------
    b.room((22, 29, 33, 38), WOOD, PLANK, doors=[(27, 29), (33, 34)])
    b.barricade([(26, 35), (26, 36), (26, 37), (29, 35), (29, 36), (29, 37)], WOOD)
    b.put("Shelf", 23, 30, stuff=WOOD)
    b.put("Shelf", 30, 30, stuff=WOOD)
    b.items("WoodLog", [(31, 36), (32, 36), (31, 37)])
    b.item("Steel", 23, 33)
    b.ground([(20, 32)], "WaterShallow")                  # the yard well

    # ---- lit from the tollgate's pit: down to the barn, along inside its wall, across the yard to the house ----
    b.conduit((32, 45), (32, 39))
    b.conduit((32, 38), (22, 38), (22, 35), hidden=True)
    b.conduit((21, 35), (18, 35))
    for cell in ((23, 37), (32, 37), (13, 35), (17, 36)):
        b.put("StandingLamp", *cell, power_on=True)

    # ---- paddock, fields, orchard ----------------------------------------------
    fence(b, outline((39, 29, 46, 37)), gaps=[(39, 33)])
    b.ground([(44, 35), (45, 35)], "WaterShallow")
    for rect in ((9, 6, 20, 13), (23, 6, 34, 13), (9, 16, 20, 23), (23, 16, 34, 23)):
        field(b, rect)
    fence(b, line(7, 6, 7, 23), gaps=[(7, 14), (7, 15)])
    fence(b, line(9, 4, 34, 4), gaps=[(21, 4), (22, 4), (28, 4)])
    b.trees([(x, z) for x in (40, 43, 46, 49) for z in (6, 9, 12, 15, 18, 21)])

    # ---- the fields by the south road and their shed ---------------------------
    field(b, (57, 6, 71, 19))
    field(b, (80, 6, 94, 19))
    fence(b, line(72, 6, 72, 19), gaps=[(72, 12), (72, 13)])
    fence(b, line(78, 6, 78, 19), gaps=[(78, 12), (78, 13)])
    b.room((60, 21, 65, 25), WOOD, PLANK, doors=[(63, 21)])
    b.put("Shelf", 61, 24, stuff=WOOD)
    b.items("WoodLog", [(64, 23), (64, 24)])
    b.put("StandingLamp", 63, 24, power_on=True)          # on the town's feed through the south wall


def outliers(b):
    # ---- the mill, north of the brook ----------------------------------------
    b.room((79, 85, 87, 91), G, PLANK, doors=[(83, 85)])
    b.put("TableStonecutter", 81, 90, stuff=WOOD)
    b.put("Shelf", 85, 90, stuff=WOOD)
    b.put("Table1x2c", 86, 87, stuff=WOOD)
    b.put("DiningChair", 85, 87, stuff=WOOD, rot="east")
    b.put("Bed", 80, 86, stuff=WOOD)
    b.item("WoodLog", 84, 90)
    b.put("StandingLamp", 86, 86, power_on=True)          # on the town's feed over the bridge

    # ---- the watchtower under the crag ----------------------------------------
    b.carve(rect_iter((27, 74, 33, 80)))
    b.unroof(rect_iter((27, 74, 33, 80)))
    b.room((27, 74, 33, 80), SLATE, FLAG, doors=[(30, 74)])
    b.put("Bed", 28, 78, stuff=WOOD)
    b.put("Table1x2c", 32, 76, stuff=WOOD)
    b.put("DiningChair", 31, 76, stuff=WOOD, rot="east")
    b.item("Gun_SniperRifle", 29, 79)
    b.item("Apparel_SimpleHelmet", 30, 79, stuff=STEEL)
    b.item("MedicineHerbal", 28, 75)
    b.sandbags([(28, 72), (29, 72), (31, 72), (32, 72)])
    b.put("StandingLamp", 32, 79, power_on=True)

    # ---- the woodcutters' cabin ------------------------------------------------
    b.room((38, 84, 44, 89), WOOD, PLANK, doors=[(41, 84)])
    b.put("Bed", 39, 87, stuff=WOOD)
    b.put("Table1x2c", 43, 86, stuff=WOOD)
    b.put("DiningChair", 42, 86, stuff=WOOD, rot="east")
    b.items("WoodLog", [(46, 85), (46, 86), (47, 85), (39, 85)])
    b.put("StandingLamp", 39, 86, power_on=True)
    b.generator(35, 82)                                   # in the clearing between the cabin and the tower, lighting both

    # ---- the shepherd's hut and paddock across the brook ---------------------
    b.room((109, 56, 115, 61), WOOD, PLANK, doors=[(112, 56)])
    b.put("Bed", 110, 59, stuff=WOOD)
    b.put("Table1x2c", 114, 58, stuff=WOOD)
    b.put("DiningChair", 113, 58, stuff=WOOD, rot="east")
    b.item("Gun_Revolver", 110, 57)
    b.put("StandingLamp", 114, 60, power_on=True)
    b.generator(112, 62)                                  # behind the hut
    fence(b, outline((108, 44, 116, 53)), gaps=[(112, 53)])

    # ---- the road's trees and the old stones on the common ---------------------
    b.trees([(x, z) for x in (8, 11, 14, 17, 20) for z in (47, 53)] + [(40, 53), (43, 53), (40, 47), (43, 47)])
    b.chunks([(12, 67), (14, 66), (15, 64), (14, 62), (12, 61), (10, 62), (9, 64), (10, 66)])


def country(b, wilds):
    """Woods, loose trees and stones over whatever ground is still bare."""
    def region(x0, z0, x1, z1, margin=2):
        cells = wilds.bare(rect_iter((x0, z0, x1, z1)), margin)
        return [(x, z) for x, z in cells if 0 < x < W - 1 and 0 < z < H - 1]

    glacis = set(rect_iter((45, 22, 102, 78)))            # the town keeps its field of fire clear
    arrivals = set(rect_iter((0, 40, 5, 60))) | set(rect_iter((65, 0, 85, 5)))

    def wooded(cells, share, clump):
        b.trees(wilds.scatter([c for c in cells if c not in glacis and c not in arrivals], share, clump))

    wooded(region(1, 60, 50, 98), 0.26, 0.9)              # the north-west woods
    wooded(region(100, 62, 118, 98), 0.16, 0.8)           # the east bank
    wooded(region(45, 79, 99, 98), 0.07, 0.6)             # round the pond and the mill
    wooded(region(96, 1, 118, 40), 0.06, 0.6)
    wooded(region(1, 1, 118, 98), 0.012, 0.0)             # loose trees everywhere else
    stones = [c for c in region(1, 1, 118, 98, margin=1) if c not in arrivals]
    b.chunks(wilds.scatter(stones, 0.006))
    b.chunks(wilds.scatter(region(1, 70, 40, 98, margin=1), 0.03))


def build():
    b = Builder("amberfield_freehold", W, H)
    b.zones(
        defender_cells=[(58, 49), (58, 51), (74, 49), (76, 51), (74, 33), (76, 33), (83, 55), (81, 57),
                        (65, 33), (67, 33), (75, 62), (86, 42), (27, 57), (26, 46)],
        attacker_edges=["west", "south"],
        colony_center=(75, 50))
    wilds = Wilds(b, 4107)
    ground(b, wilds)
    town(b)
    tollgate(b)
    farm(b)
    outliers(b)
    country(b, wilds)
    return b
