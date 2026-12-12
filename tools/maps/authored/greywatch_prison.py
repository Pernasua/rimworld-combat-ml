"""Greywatch Prison: a slate-walled gaol on a bleak moor, fenced, lit and watched, 120 by 100.

The west gate is a sally port: a steel door, then two baffle walls to walk round before the
inner door and the yard guns. The armory stands beside it, its door on the yard. The north
delivery door opens into the kitchen and comes out through the mess. Inside the wall:
twenty-four cells in two blocks, the yard between them, and the east range of generator house,
infirmary, arms locker, control room, mess and kitchen. The power bus runs inside the walls and
shows only in short spurs at the edges of the yard. Lamps light every room but the cells, the
yard, and both sides of every gate.

The west road crosses the moor to the outer gatehouse, eighteen cells short of the gate: a
passage between two steel doors, a guard room and a generator room, a gun pit and a chicane on
the road. A steel fence with a lit slate watch post at each corner closes the gaol's bare
ground; its north gate takes the delivery road. Outside that gate stand the generator house and
its fenced fuel yard, and the feed runs from them across open ground to the gaol's bus. East of
the fence lie the stone-breaking yard under the quarry face, with its guard hut and tool store,
and the east lane down to the staff quarters and the warden's house, which run a generator of
their own. South of the gaol are three fenced work fields with their tool shed on the farm
lane, and the burial plot at its west end. The moor round it all is bog pools, slate tors in
their scree, two peat cuttings with turves stacked to dry, and few trees.
"""
from tools.maps.authored.builder import Builder, line, outline, rect_iter
from tools.maps.authored.grounds import Country, fence, field
from tools.maps.authored.wilds import Wilds

SLATE, STEEL, WOOD = "BlocksSlate", "Steel", "WoodLog"
CONCRETE, STERILE, PLANK = "Concrete", "SterileTile", "WoodPlankFloor"
W, H = 120, 100
OX, OZ = 34, 24                                           # where the gaol's own map sits in the large one
SEED = 7741
BOGS = [(12, 63, 5, 3), (9, 28, 4.5, 3), (40, 87, 6, 3.5), (22, 91, 4, 3), (64, 84, 3.5, 2.5), (110, 92, 4, 3),
        (69, 79, 3, 2), (112, 75, 4, 2.5)]
TORS = [(6, 82, 3, 2.5), (44, 94, 2.5, 2), (24, 31, 2.5, 2), (90, 94, 3, 2), (52, 79, 2, 1.6)]
CELL_DOORS = (20, 24, 28, 32, 36, 40)


def cell_block(b, z0):
    """Twelve cells either side of a two-wide corridor; z0 is the block's south wall."""
    low, high = z0 + 4, z0 + 7                            # the corridor's walls
    b.room((18, z0, 42, z0 + 11), SLATE, CONCRETE, doors=[(18, z0 + 5), (42, z0 + 6)], door_stuff=STEEL)
    b.wall(line(18, low, 42, low), SLATE)
    b.wall(line(18, high, 42, high), SLATE)
    for x in (22, 26, 30, 34, 38):
        b.wall(line(x, z0, x, low), SLATE)
        b.wall(line(x, high, x, z0 + 11), SLATE)
    for x in CELL_DOORS:
        b.door(x, low, STEEL)
        b.door(x, high, STEEL)
        b.put("Bed", x - 1, z0 + 1, stuff=STEEL)
        b.put("Bed", x - 1, z0 + 9, stuff=STEEL)


def core():
    """The gaol and the cleared ground just outside its wall, as a map of its own."""
    b = Builder("greywatch_prison", 55, 48)

    # ---- ground: the cleared strip, the roads, the yard --------------------
    b.fill((0, 21, 9, 23), "Gravel")                      # the west road
    b.fill((46, 42, 48, 47), "Gravel")                    # the delivery road
    b.fill((11, 4, 50, 40), "Gravel")                     # everything inside the wall
    b.fill((18, 17, 43, 27), CONCRETE)                    # the yard

    # ---- the perimeter and the sally port ----------------------------------
    b.room((10, 3, 51, 41), SLATE, None, roof=None)
    b.room((10, 19, 17, 25), SLATE, CONCRETE, doors=[(10, 22), (17, 22)], door_stuff=STEEL)
    b.wall(line(13, 20, 13, 23), SLATE)                   # two baffles: no straight line through
    b.wall(line(15, 21, 15, 24), SLATE)

    # ---- the cell blocks ---------------------------------------------------
    cell_block(b, 5)
    cell_block(b, 28)

    # ---- east range, south to north ----------------------------------------
    b.room((44, 3, 51, 10), SLATE, CONCRETE, doors=[(44, 7)], door_stuff=STEEL)        # generator house
    b.generator(46, 4)
    b.generator(46, 8)
    b.put("Battery", 49, 4)
    b.put("Battery", 50, 4)
    b.items("WoodLog", [(49, 8), (50, 8), (50, 9)])
    b.room((44, 10, 51, 17), SLATE, STERILE, doors=[(44, 13)])                         # infirmary
    for x in (46, 48, 50):
        b.put("HospitalBed", x, 14, stuff=STEEL)
    b.put("VitalsMonitor", 47, 16)
    b.put("ShelfSmall", 50, 11, stuff=STEEL)
    b.items("MedicineIndustrial", [(48, 11), (49, 11)])
    b.item("MedicineHerbal", 46, 11)
    b.room((44, 17, 51, 22), SLATE, CONCRETE, doors=[(47, 22)], door_stuff=STEEL)      # the control room's arms locker
    for x in (45, 49):
        b.put("Shelf", x, 18, stuff=STEEL)
    b.items("Gun_Autopistol", [(45, 20), (46, 20)])
    b.item("Gun_PumpShotgun", 49, 20)
    b.room((44, 22, 51, 28), SLATE, CONCRETE, doors=[])                                # control room
    b.door(44, 25, STEEL, "Autodoor", power_on=True)
    b.put("CommsConsole", 49, 26)
    b.put("DiningChair", 49, 25, stuff=STEEL, rot="north")
    b.put("Table1x2c", 45, 26, stuff=STEEL)
    b.room((44, 28, 51, 34), SLATE, PLANK, doors=[(44, 31), (47, 34)])                 # mess
    for x in (46, 49):
        b.put("Table2x2c", x, 30, stuff=WOOD)
        b.put("DiningChair", x, 32, stuff=WOOD, rot="south")
        b.put("DiningChair", x + 1, 29, stuff=WOOD)
    b.room((44, 34, 51, 41), SLATE, CONCRETE, doors=[(47, 41)], door_stuff=STEEL)      # kitchen and delivery door
    b.put("ElectricStove", 49, 36)
    b.put("TableButcher", 49, 39, stuff=WOOD, rot="south")
    b.put("Shelf", 45, 39, stuff=WOOD)
    b.items("WoodLog", [(45, 36), (45, 37)])

    # ---- west strip: workshop, armory by the sally port, guard barracks ----
    b.room((10, 3, 16, 12), SLATE, CONCRETE, doors=[(16, 8)])
    b.put("TableStonecutter", 13, 10, stuff=STEEL)
    b.put("Shelf", 11, 4, stuff=WOOD)
    b.items("Steel", [(14, 4), (15, 4)])
    b.chunks([(11, 7), (12, 6)], "ChunkSlate")
    b.room((10, 12, 16, 19), SLATE, CONCRETE, doors=[(16, 17)], door_stuff=STEEL)     # the armory, its door on the yard
    for x in (11, 14):
        b.put("Shelf", x, 18, stuff=STEEL)                # the row in from the door stays clear
    b.items("Gun_PumpShotgun", [(12, 16), (13, 16)])
    b.items("Gun_AssaultRifle", [(14, 16), (12, 15)])
    b.item("Gun_BoltActionRifle", 13, 15)
    b.item("Gun_HeavySMG", 14, 15)
    b.items("MeleeWeapon_Knife", [(13, 14), (14, 14)], stuff=STEEL)
    b.items("Weapon_GrenadeFrag", [(12, 13), (13, 13)])
    b.item("MedicineIndustrial", 12, 14)
    b.items("Apparel_ArmorRecon", [(11, 14), (11, 15), (11, 16)])                     # stands along the walls
    b.items("Apparel_SimpleHelmet", [(15, 14), (15, 15), (15, 16)], stuff=STEEL)
    b.item("Apparel_SmokepopBelt", 15, 13)
    b.room((10, 31, 16, 41), SLATE, PLANK, doors=[(16, 36)])
    for z in (32, 35, 38):
        b.put("Bed", 11, z, stuff=WOOD)
    b.put("Bed", 13, 38, stuff=WOOD)
    b.put("Table1x2c", 14, 32, stuff=WOOD)
    b.put("DiningChair", 13, 33, stuff=WOOD, rot="east")
    b.put("Dresser", 14, 40, stuff=WOOD)

    # ---- the yard ----------------------------------------------------------
    b.sandbags([(22, 20), (22, 21), (22, 23), (22, 24)])
    b.turret(20, 18)
    b.turret(20, 26)
    for z in (19, 24):
        b.put("Table2x2c", 29, z, stuff=WOOD)
        b.put("DiningChair", 28, z, stuff=WOOD, rot="east")
        b.put("DiningChair", 31, z + 1, stuff=WOOD, rot="west")
    b.barricade([(35, 20), (35, 24)], SLATE)
    b.turret(41, 19)
    b.turret(41, 27)
    b.sandbags([(41, 23), (41, 24)])
    b.barricade([(12, 28), (14, 28)], WOOD)               # handcarts in the west strip

    # ---- outside the wall ---------------------------------------------------
    b.barricade([(5, 19), (5, 20), (5, 24), (5, 25)], STEEL)
    b.sandbags([(7, 20), (7, 24)])
    b.trees([(1, 2), (5, 4), (3, 9), (6, 12), (1, 34), (4, 38), (6, 44), (1, 45), (12, 45), (18, 44), (41, 45),
             (52, 45), (53, 30), (53, 12), (30, 0), (40, 1), (20, 1), (8, 0)])
    b.chunks([(4, 15), (7, 30), (3, 27), (25, 44), (33, 45), (50, 44), (53, 22), (15, 1)], "ChunkSlate")

    # ---- wiring: the bus inside the walls, two spurs across the yard --------
    b.conduit((48, 8), (48, 3), (10, 3), (10, 25), hidden=True)       # both generators, the south wall, the west wall
    b.conduit((44, 3), (44, 41), hidden=True)                         # the east range's wall
    b.conduit((10, 19), (17, 19), hidden=True)                        # along the sally port's walls
    b.conduit((10, 25), (17, 25), hidden=True)
    b.conduit((18, 19), (20, 19))
    b.conduit((18, 25), (20, 25))

    # ---- lamps, and the bus carried on to feed them ------------------------
    for x, z in ((11, 9), (11, 13), (11, 20), (11, 37),                  # workshop, armory, sally port, barracks
                 (22, 11), (38, 11), (22, 33), (38, 33),                 # the two cell-block corridors
                 (50, 7), (45, 16), (45, 21), (46, 23), (45, 29), (45, 40),   # the east range, south to north
                 (18, 20), (18, 24), (30, 17), (30, 27), (43, 17), (43, 27),  # the yard and its inner gate
                 (9, 20), (9, 24), (45, 42), (49, 42)):                  # outside the west gate and the delivery door
        b.put("StandingLamp", x, z, power_on=True)
    b.conduit((10, 25), (10, 41), hidden=True)                        # on up the west wall
    b.conduit((18, 16), (42, 16), hidden=True)                        # along the yard's two long walls
    b.conduit((18, 28), (42, 28), hidden=True)
    b.conduit((43, 16), (44, 16))
    b.conduit((43, 28), (44, 28))

    b.zones(
        defender_cells=[(23, 20), (23, 21), (23, 23), (23, 24), (26, 22), (34, 20), (34, 24), (40, 21),
                        (42, 23), (42, 24), (43, 29), (43, 32)],
        attacker_edges=["west", "north"],
        colony_center=(30, 22))
    return b


def ground(b, wilds):
    # ---- water: bog pools on the moor, ragged and mostly shallow, and the bog drain to the west edge ----
    for cx, cz, rx, rz in BOGS:
        b.ground(wilds.blob(cx, cz, rx, rz, rough=0.45, grain=3), "WaterShallow")
        b.ground(wilds.blob(cx + rx * 0.6, cz - rz * 0.5, rx * 0.6, rz * 0.7, rough=0.45, grain=3), "WaterShallow")
        b.ground(wilds.blob(cx - rx * 0.2, cz + rz * 0.1, rx * 0.35, rz * 0.4, rough=0.3, grain=3), "WaterDeep")
    b.ground(wilds.band([(22, 89), (15, 84), (11, 76), (5, 71), (0, 69)], 1.4, wobble=0.4), "WaterShallow")

    # ---- stony ground: scree round the tors, spoil from the quarry -------------
    for cx, cz, rx, rz in TORS:
        b.ground(wilds.blob(cx, cz, rx * 1.8, rz * 1.8, rough=0.4, grain=3), "Gravel")
    for cx, cz, rx, rz in ((104, 61, 4.5, 2.5), (111, 63, 3.5, 2.2), (106, 32, 4, 2.5)):
        b.ground(wilds.blob(cx, cz, rx, rz, rough=0.4, grain=3), "Gravel")

    # ---- peat cuttings on the north moor ------------------------------------------
    b.fill((33, 79, 45, 81), "SoilRich")
    b.fill((13, 68, 21, 70), "SoilRich")

    # ---- roads -------------------------------------------------------------
    b.fill((0, 45, 33, 47), "Gravel")                     # the west road, up to the gaol's own stretch
    b.fill((80, 72, 82, 99), "Gravel")                    # the delivery road from the north
    b.fill((83, 78, 97, 79), "Gravel")                    # the east lane, round the fence
    b.fill((96, 13, 97, 77), "Gravel")
    b.fill((98, 13, 104, 13), "Gravel")                   # to the warden's door
    b.fill((8, 17, 95, 18), "Gravel")                     # the farm lane
    b.fill((98, 37, 106, 57), "Gravel")                   # the stone-breaking yard

    # ---- rock: tors on the moor, the quarry hill on the east edge -------------
    for cx, cz, rx, rz in TORS:
        b.rock(wilds.blob(cx, cz, rx, rz, rough=0.35, grain=3), "Slate", roof=None)
    b.rock([c for c in wilds.blob(113, 47, 8, 10, rough=0.3) if c[0] >= 107], "Slate")
    wilds.fill_pockets()


def gatehouse(b):
    """The outer gatehouse on the west road: a passage between two steel doors, a guard room and a generator room,
    which also lights the fence's west gate."""
    b.room((18, 40, 26, 52), SLATE, CONCRETE, doors=[(18, 46), (26, 46)], door_stuff=STEEL)
    b.wall(line(19, 45, 25, 45), SLATE)
    b.wall(line(19, 47, 25, 47), SLATE)
    b.door(22, 47, STEEL)
    b.door(22, 45, STEEL)
    # ---- the guard room ----
    b.put("Bed", 19, 50, stuff=WOOD)
    b.put("Bed", 20, 50, stuff=WOOD)
    b.put("Table1x2c", 25, 49, stuff=WOOD)
    b.put("DiningChair", 24, 49, stuff=WOOD, rot="east")
    b.put("Shelf", 22, 51, stuff=STEEL)
    b.item("Gun_BoltActionRifle", 20, 48)
    b.item("Gun_PumpShotgun", 19, 48)
    b.item("Apparel_ArmorRecon", 24, 51)
    # ---- the generator room and the gun pit it feeds ----
    b.generator(24, 42)
    b.put("Battery", 19, 43)
    b.items("WoodLog", [(20, 41), (21, 41), (22, 41)])
    b.sandbags([c for c in outline((11, 38, 16, 43)) if c != (16, 42)])
    b.turret(13, 40)
    b.conduit((23, 43), (23, 44), (18, 44), (18, 42), (14, 42), (14, 41))
    b.barricade([(12, 45), (12, 46), (9, 46), (9, 47)], STEEL)        # a chicane on the road
    b.sandbags(line(15, 49, 15, 53))
    b.conduit((26, 43), (29, 43))                         # out under the east wall to the fence's west gate
    for x, z in ((17, 48), (25, 48), (19, 41), (12, 42),  # the road, guard room, generator room, pit
                 (29, 44), (31, 48)):                     # both sides of the fence's west gate
        b.put("StandingLamp", x, z, power_on=True)


def perimeter(b):
    """The fence round the gaol's ground, a watch post at each corner, gaps for the two roads and the feed, and lamps
    at the north gate and at every post."""
    posts = []
    for x0, z0, door in ((28, 19, (31, 23)), (28, 73, (31, 73)), (90, 73, (91, 73)), (90, 19, (91, 23))):
        b.room((x0, z0, x0 + 4, z0 + 4), SLATE, CONCRETE, doors=[door], door_stuff=STEEL)
        back = z0 + 1 if door[1] > z0 else z0 + 3          # the row away from the door
        b.put("DiningChair", x0 + 1, z0 + 2, stuff=WOOD)
        b.put("ShelfSmall", x0 + 1, back, stuff=STEEL)
        b.item("Gun_BoltActionRifle", x0 + 2, back)
        posts += rect_iter((x0, z0, x0 + 4, z0 + 4))
    gaps = line(30, 45, 30, 47) + line(78, 75, 83, 75) + posts
    fence(b, outline((30, 21, 92, 75)), gaps=gaps, stuff=STEEL)
    for x, z in ((77, 76), (84, 76), (77, 74), (84, 74),  # both sides of the north gate, off the feed
                 (33, 24), (33, 72), (89, 72), (89, 24)):  # a lamp at each watch post's door
        b.put("StandingLamp", x, z, power_on=True)
    b.conduit((44, 26), (44, 25), (34, 25))               # spurs off the gaol's bus to the two west posts
    b.conduit((44, 66), (44, 72), (34, 72))
    b.conduit((79, 73), (89, 73))                         # off the feed to the north-east post


def generator_house(b):
    """The generator house and fuel store by the delivery road, and the feed across open ground to the gaol."""
    b.room((88, 81, 98, 87), SLATE, CONCRETE, doors=[(88, 84), (98, 84)], door_stuff=STEEL)
    b.generator(90, 85, "ChemfuelPoweredGenerator")
    b.generator(93, 85, "ChemfuelPoweredGenerator")
    b.put("Battery", 96, 85)
    b.put("Battery", 97, 85)
    b.put("Shelf", 95, 82, stuff=STEEL)
    b.items("Chemfuel", [(89, 82), (90, 82), (91, 82)])
    b.conduit((89, 84), (97, 84), hidden=True)
    fence(b, outline((100, 80, 106, 86)), gaps=[(100, 84)], stuff=STEEL)   # the fuel yard
    b.items("Chemfuel", [(101, 81), (102, 81), (103, 81), (101, 85), (102, 85), (104, 85), (105, 85), (105, 82)])
    b.fill((83, 84, 87, 84), "Gravel")
    b.conduit((88, 84), (78, 84), (78, 66))               # the feed, in the open all the way
    b.put("StandingLamp", 97, 83, power_on=True)
    b.put("StandingLamp", 99, 82, power_on=True)          # at the fuel yard's gate


def quarry(b):
    """The stone-breaking yard under the quarry face, with its guard hut and tool store."""
    b.room((98, 52, 103, 57), SLATE, CONCRETE, doors=[(100, 52)], door_stuff=STEEL)  # guard hut
    b.put("Bed", 102, 55, stuff=WOOD)
    b.put("DiningChair", 99, 54, stuff=WOOD, rot="south")
    b.put("ShelfSmall", 99, 56, stuff=STEEL)
    b.item("Gun_BoltActionRifle", 101, 56)
    b.room((98, 37, 103, 42), SLATE, CONCRETE, doors=[(100, 42)])                    # tool store
    b.put("Shelf", 99, 38, stuff=STEEL)
    b.put("Shelf", 101, 38, stuff=STEEL)
    b.items("Steel", [(99, 40), (102, 40)])
    b.item("MeleeWeapon_Knife", 102, 39, stuff=STEEL)
    b.put("TableStonecutter", 101, 48, stuff=STEEL)       # the breaking benches
    b.put("TableStonecutter", 101, 45, stuff=STEEL)
    b.chunks([(106, 44), (105, 45), (106, 46), (105, 48), (106, 49), (104, 50), (106, 51), (103, 44)], "ChunkSlate")
    b.barricade([(104, 46), (104, 47)], WOOD)             # the barrows
    b.sandbags([(99, 50), (98, 50)])                      # the guard's step
    for x, z in ((99, 41), (102, 53), (99, 47)):          # tool store, guard hut, the breaking benches
        b.put("StandingLamp", x, z, power_on=True)        # fed up the east lane from the staff village


def staff_village(b):
    """The warden's house with its garden, the staff quarters on the east lane, and their generator, which also lights
    the quarry, the farm's tool shed and the south-east post."""
    b.room((100, 3, 113, 12), SLATE, PLANK, doors=[(104, 12)])
    b.wall(line(107, 3, 107, 12), SLATE)
    b.wall(line(100, 8, 107, 8), SLATE)
    b.door(107, 6, WOOD)
    b.door(104, 8, WOOD)
    b.put("Table2x2c", 102, 4, stuff=WOOD)                # the parlour
    b.put("DiningChair", 101, 4, stuff=WOOD, rot="east")
    b.put("DiningChair", 104, 5, stuff=WOOD, rot="west")
    b.put("TableButcher", 102, 7, stuff=WOOD)
    b.put("SimpleResearchBench", 102, 10, stuff=WOOD)     # the study
    b.put("DiningChair", 102, 9, stuff=WOOD)
    b.put("Shelf", 105, 11, stuff=WOOD)
    b.put("Bed", 112, 10, stuff=WOOD)                     # the warden's room
    b.put("Dresser", 109, 11, stuff=WOOD)
    b.put("ChessTable", 110, 5, stuff=WOOD)
    b.put("DiningChair", 109, 5, stuff=WOOD, rot="east")
    b.item("Gun_Revolver", 112, 4)
    field(b, (115, 3, 118, 11))
    b.trees([(116, 15), (118, 18), (115, 21), (117, 24), (116, 28), (114, 26)])     # the shelter belt
    b.room((99, 16, 114, 23), SLATE, PLANK, doors=[(99, 20)])
    for x in (101, 103, 105, 107, 109, 111):
        b.put("Bed", x, 21, stuff=WOOD)
    for x in (101, 105, 109):
        b.put("Shelf", x, 17, stuff=STEEL)
    b.put("Table2x2c", 112, 18, stuff=WOOD)
    b.put("DiningChair", 111, 18, stuff=WOOD, rot="east")
    b.items("Gun_PumpShotgun", [(104, 19), (108, 19)])
    b.item("Gun_Revolver", 113, 21)
    # ---- the village's own generator, behind the quarters, and what it lights ----
    b.generator(115, 17)
    for x, z in ((103, 17), (111, 17), (101, 6), (106, 9), (108, 11)):    # quarters, parlour, study, warden's room
        b.put("StandingLamp", x, z, power_on=True)
    b.conduit((114, 17), (114, 16), (99, 16), (99, 22))   # round the quarters' walls
    b.conduit((104, 15), (104, 12))                       # over to the warden's door
    b.conduit((100, 12), (113, 12))                       # and under his house's walls
    b.conduit((100, 11), (100, 6), (91, 6))               # across to the farm's tool shed
    b.conduit((98, 22), (94, 22), (94, 23), (90, 23))     # to the south-east watch post
    b.conduit((97, 23), (97, 55))                         # up the east lane to the quarry


def farm(b):
    """The prison farm: three fenced work fields south of the gaol, and the tool shed, lit from the staff village."""
    for rect in ((34, 4, 47, 14), (50, 4, 63, 14), (66, 4, 79, 14)):
        field(b, rect)
    b.room((83, 4, 91, 10), SLATE, CONCRETE, doors=[(87, 10)])
    b.put("Shelf", 84, 5, stuff=WOOD)
    b.items("WoodLog", [(90, 5), (90, 6)])
    b.item("MeleeWeapon_Knife", 84, 8, stuff=STEEL)
    b.put("StandingLamp", 90, 9, power_on=True)
    fence(b, outline((32, 2, 81, 16)), gaps=line(48, 16, 49, 16) + line(64, 16, 65, 16), stuff=WOOD)


def burial_plot(b):
    """The burial plot by the farm lane: unmarked stones in rows inside a slate kerb."""
    fence(b, outline((8, 5, 21, 15)), gaps=[(15, 15)], stuff=SLATE)
    b.chunks([(x, z) for x in range(10, 20, 2) for z in (7, 9, 11, 13)], "ChunkSlate")


def peat(b):
    """Turves stacked to dry beside the two peat cuttings."""
    b.items("WoodLog", [(x, 77) for x in range(34, 45, 2)] + [(x, 71) for x in range(14, 21, 2)])


def country(b, wilds):
    land = Country(b, wilds, open=[(24, 16, 96, 79)])   # the gaol keeps its ground bare
    land.woods((1, 1, 118, 98), 0.006, 0.0)               # a few wind-bent trees
    b.trees([(32, 27), (31, 58), (45, 73), (62, 72), (90, 41), (89, 63), (70, 22)])   # and inside the fence
    land.stones((1, 1, 118, 98), 0.02, "ChunkSlate")
    land.stones((96, 30, 118, 64), 0.06, "ChunkSlate")    # rubble round the quarry
    stony = [c for c, t in b.terrain.items() if t == "Gravel" and c not in b.occ and c not in b.roofs
             and c not in b.conduits and not (77 <= c[0] <= 98 and 72 <= c[1] <= 99)]
    roads = set(rect_iter((0, 45, 33, 47))) | set(rect_iter((80, 72, 82, 99))) | set(rect_iter((83, 78, 97, 79))) \
        | set(rect_iter((96, 13, 104, 77))) | set(rect_iter((8, 17, 95, 18)))
    b.chunks(wilds.scatter([c for c in stony if c not in roads and c not in land.arrivals
                            and not (OX <= c[0] < OX + 55 and OZ <= c[1] < OZ + 48)], 0.12), "ChunkSlate")


def build():
    gaol = core()
    b = Builder("greywatch_prison", W, H)
    b.zones(
        defender_cells=[(x + OX, z + OZ) for x, z in gaol.defender_cells] + [(14, 39), (16, 50)],
        attacker_edges=gaol.attacker_edges,
        colony_center=(gaol.colony_center[0] + OX, gaol.colony_center[1] + OZ))
    wilds = Wilds(b, SEED)
    ground(b, wilds)
    b.stamp(gaol, OX, OZ)
    gatehouse(b)
    perimeter(b)
    generator_house(b)
    quarry(b)
    staff_village(b)
    farm(b)
    burial_plot(b)
    peat(b)
    country(b, wilds)
    wilds.landscape(("Plant_TreeWillow", "Plant_TreeBirch"), "MarshyTerrain", [
        ("MarshyTerrain", 10, [(7, 73), (26, 87), (45, 91), (76, 85)]),
        ("MossyTerrain", 12, [(36, 93), (65, 96), (90, 91), (109, 77)]),
        ("Mud", 6, [(8, 8), (29, 17), (33, 35), (14, 61)]),
    ])
    return b
