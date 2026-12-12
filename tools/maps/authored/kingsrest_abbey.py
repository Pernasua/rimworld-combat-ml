"""Kingsrest Abbey: a walled monastery among its lands, with its farm, vines, stews, mill and woods, 120 by 100.

The south gate runs between two gate towers into the outer court. Round the court: the
infirmary, the scriptorium, the refectory range, a guesthouse and the treasury, which keeps the
abbey's arms. Behind the refectory lies the cloister with its garth, the dormitory and the
church, whose south porch faces the court. A postern in the east wall opens onto the orchard
road. Two generators in the east gate tower feed a bus round the curtain wall; lamps light
every room, the court and both sides of both gates.

The south road comes up from the map's edge to the gate lodge, twenty-three cells short of the
gate: a porter's lodge and a gun room either side of an arch, and a gun pit beside it. Between
the lodge and the abbey the pilgrims' hospice and its sheep walk stand east of the road, the
vineyard and its press house west of it, and a coppice runs down towards the stream. The home
farm lies west of the abbey: a tithe barn, a farmhouse and a cart shed round a yard, a paddock,
and four fields to the south. The orchard road leaves the postern past three stew ponds and the
stew-keeper's hut and crosses the stream on a plank bridge; the mill stands on the stream below
its pond. A corpse road runs from the hermit's cell in the wood under the knoll, through the
walled burying ground and past its mortuary chapel, to the mill. The lodge, the farm and the
mill each run a generator of their own; the chapel is wired from the abbey.
"""
from tools.maps.authored.builder import Builder, ellipse, line, outline, rect_iter
from tools.maps.authored.grounds import Country, fence, field
from tools.maps.authored.wilds import Wilds

LIME, SAND, STEEL, WOOD = "BlocksLimestone", "BlocksSandstone", "Steel", "WoodLog"
FLAG, PLANK, STERILE, CONCRETE = "FlagstoneGranite", "WoodPlankFloor", "SterileTile", "Concrete"
W, H = 120, 100
OX, OZ = 30, 36                                           # where the abbey's own map sits in the large one
SEED = 5309
STREAM = [(104, 99), (101, 93), (100, 88), (103, 80), (106, 71), (105, 62), (106, 52), (109, 42), (110, 31),
          (112, 19), (111, 9), (114, 0)]


def core():
    """The abbey and the ground just outside its walls, as a map of its own."""
    b = Builder("kingsrest_abbey", 55, 50)

    # ---- ground ------------------------------------------------------------
    b.fill((29, 0, 31, 9), "Gravel")                      # the south road
    b.fill((48, 28, 54, 30), "Gravel")                    # the orchard road
    for z in (3, 5, 7):
        b.fill((6, z, 24, z), "SoilRich")                 # vineyard rows
    b.ground(ellipse(51, 17, 2.4, 3.2), "WaterShallow")   # the fish pond
    b.fill((4, 11, 46, 33), "Soil")
    b.fill((29, 10, 31, 33), FLAG)                        # the court's paved way
    b.fill((31, 31, 35, 33), FLAG)
    b.fill((13, 16, 39, 16), "Gravel")
    b.fill((14, 11, 21, 14), "SoilRich")                  # the physic garden
    b.ground([(19, 20), (20, 20), (19, 21), (20, 21)], "WaterShallow")     # the well

    # ---- gate towers (stone first, so the curtain keeps their walls) -------
    b.room((23, 10, 28, 15), LIME, FLAG, doors=[(26, 15)], door_stuff=STEEL)   # guard room
    b.room((32, 10, 37, 15), LIME, CONCRETE, doors=[(34, 15)], door_stuff=STEEL)  # engine room
    b.items("Gun_BoltActionRifle", [(24, 13), (25, 13)])
    b.item("Gun_Revolver", 24, 11)
    b.item("Gun_PumpShotgun", 25, 11)
    b.item("Apparel_ArmorRecon", 27, 11)
    b.item("Apparel_SimpleHelmet", 27, 13, stuff=STEEL)
    b.generator(33, 11)
    b.generator(35, 11)                                   # the second, for the lamps
    b.put("Battery", 36, 13)

    # ---- church (north-east) -----------------------------------------------
    b.room((24, 34, 47, 46), LIME, FLAG, doors=[(34, 34), (24, 40)])
    for x in (28, 32, 36, 40):
        b.wall([(x, 38), (x, 42)], LIME)                  # the nave arcade
    for x in (27, 29, 31, 33, 35, 37, 39):
        b.put("DiningChair", x, 39, stuff=WOOD, rot="east")   # pews either side of the aisle
        b.put("DiningChair", x, 41, stuff=WOOD, rot="east")
    b.put("Table2x2c", 44, 40, stuff=WOOD)                # the high altar
    b.wall([(42, 37), (42, 43)], LIME)                    # chancel piers
    b.put("Shelf", 45, 45, stuff=WOOD)                    # reliquary shelves
    b.put("Shelf", 45, 35, stuff=WOOD)

    # ---- the ranges round the outer court ----------------------------------
    b.room((3, 10, 12, 18), SAND, STERILE, doors=[(12, 14)])                 # infirmary
    for x in (4, 6, 8, 10):
        b.put("HospitalBed", x, 16, stuff=STEEL)
    b.put("ShelfSmall", 4, 11, stuff=WOOD)
    b.items("MedicineHerbal", [(6, 11), (7, 11)])
    b.item("MedicineIndustrial", 8, 11)
    b.put("Table1x2c", 10, 11, stuff=WOOD)
    b.put("DiningChair", 11, 12, stuff=WOOD, rot="west")

    b.room((3, 18, 12, 24), SAND, PLANK, doors=[(12, 21)])                   # scriptorium
    b.put("SimpleResearchBench", 5, 22, stuff=WOOD)
    for x in (4, 7, 10):
        b.put("Shelf", x, 19, stuff=WOOD)
    b.put("Table1x2c", 9, 22, stuff=WOOD)
    b.put("DiningChair", 10, 22, stuff=WOOD, rot="west")

    b.room((3, 24, 24, 31), SAND, PLANK, doors=[(16, 24), (17, 31)])          # kitchen and refectory
    b.wall(line(11, 24, 11, 31), SAND)
    b.door(11, 27, WOOD)
    b.put("TableButcher", 5, 30, stuff=WOOD, rot="south")
    b.put("Shelf", 4, 25, stuff=WOOD)
    b.put("Shelf", 7, 25, stuff=WOOD)
    b.items("WoodLog", [(9, 30), (10, 30)])
    for x in (14, 16, 18, 20):
        b.put("Table2x2c", x, 27, stuff=WOOD)             # one long table
        b.put("DiningChair", x, 26, stuff=WOOD)
        b.put("DiningChair", x + 1, 29, stuff=WOOD, rot="south")

    b.room((3, 31, 8, 46), SAND, PLANK, doors=[(8, 38)])                     # dormitory
    for z in (33, 35, 37, 40, 42, 44):
        b.put("Bed", 4, z, stuff=WOOD, rot="east")
    b.put("Dresser", 7, 34, stuff=WOOD, rot="west")
    b.put("Dresser", 7, 42, stuff=WOOD, rot="west")

    b.room((40, 10, 47, 17), LIME, FLAG, doors=[(40, 13)], door_stuff=STEEL)  # treasury and armory
    b.put("Shelf", 41, 16, stuff=STEEL)                   # the racks; the row in from the door stays clear
    b.put("Shelf", 44, 16, stuff=STEEL)
    b.item("Gun_SniperRifle", 42, 15)
    b.items("Gun_BoltActionRifle", [(43, 15), (44, 15)])
    b.items("Gun_PumpShotgun", [(45, 15), (45, 14)])
    b.item("Gun_Revolver", 42, 14)
    b.item("MeleeWeapon_LongSword", 43, 14, stuff=STEEL)
    b.item("MeleeWeapon_Gladius", 44, 14, stuff=STEEL)
    b.item("Weapon_GrenadeFrag", 41, 14)
    b.item("Weapon_GrenadeMolotov", 41, 15)
    b.item("MedicineIndustrial", 42, 12)
    b.items("Steel", [(43, 12), (44, 12)])
    b.items("ComponentIndustrial", [(45, 12), (46, 12)])
    b.items("Apparel_ArmorRecon", [(42, 11), (43, 11), (44, 11)])                 # armour along the south wall
    b.items("Apparel_SimpleHelmet", [(41, 11), (45, 11), (46, 11)], stuff=STEEL)
    b.item("Apparel_ShieldBelt", 46, 14)
    b.item("Apparel_SmokepopBelt", 46, 15)

    b.room((40, 20, 47, 26), SAND, PLANK, doors=[(40, 23)])                  # guesthouse
    b.put("Bed", 42, 24, stuff=WOOD)
    b.put("Bed", 44, 24, stuff=WOOD)
    b.put("Table1x2c", 45, 21, stuff=WOOD)
    b.put("DiningChair", 46, 21, stuff=WOOD, rot="west")

    # ---- curtain wall ------------------------------------------------------
    b.wall(outline((3, 10, 47, 46)), LIME)
    b.clear(line(29, 10, 31, 10))                         # the gate arch
    b.door(47, 29, WOOD)                                  # the east postern

    # ---- cloister ----------------------------------------------------------
    walk = [c for c in rect_iter((9, 32, 23, 45)) if not (12 <= c[0] <= 20 and 35 <= c[1] <= 42)]
    b.ground(walk, FLAG)
    b.roof(walk)
    b.fill((12, 35, 20, 42), "SoilRich")                  # the garth
    b.ground([(16, 38), (17, 38), (16, 39), (17, 39)], "WaterShallow")
    piers = [(x, z) for x in (11, 13, 15, 17, 19, 21) for z in (34, 43)]
    piers += [(x, z) for x in (11, 21) for z in (37, 40)]
    b.wall(piers, LIME)                                   # the arcade
    b.wall([(24, 32)], SAND)                              # the slype, closed by a door
    b.wall([(24, 33)], SAND)
    b.door(24, 33, WOOD)
    b.trees([(13, 36), (19, 41)])

    # ---- the court's defences ----------------------------------------------
    b.turret(22, 17)
    b.turret(38, 17)
    b.sandbags([(26, 19), (27, 19), (28, 19), (32, 19), (33, 19), (34, 19)])
    b.barricade([(30, 22)], LIME)
    b.barricade([(36, 31), (37, 31)], WOOD)               # by the porch
    b.sandbags([(27, 7), (28, 7), (32, 7), (33, 7)])      # the picket outside the gate
    b.trees([(15, 21), (22, 22), (37, 22), (44, 31), (26, 28), (38, 28), (26, 32)])
    b.fill((36, 27, 39, 29), "SoilRich")                  # the guesthouse garden
    b.chunks([(14, 19)])

    # ---- outside: graveyard, orchard, woods --------------------------------
    b.chunks([(x, z) for x in (38, 41, 44) for z in (4, 6, 8)])              # headstones
    b.chunks([(47, 4), (47, 8)], "ChunkSlate")
    b.barricade([(36, 3), (36, 4), (36, 6), (36, 7), (38, 2), (39, 2), (43, 2), (44, 2)], LIME)
    b.trees([(x, z) for x in (49, 51, 53) for z in (34, 37, 40, 43)])
    b.trees([(1, 4), (1, 12), (0, 20), (1, 27), (0, 35), (1, 42), (2, 48), (9, 48), (17, 47), (26, 48),
             (35, 48), (44, 47), (52, 48), (50, 8), (53, 3), (49, 24), (3, 1), (26, 1), (34, 4)])
    b.chunks([(50, 12), (53, 22), (27, 4), (12, 1)])

    # ---- wiring: the engine room feeds both turrets across the gate passage ----
    b.conduit((34, 13), (34, 16), (23, 16))
    b.conduit((34, 16), (37, 16))

    # ---- lamps, and a bus round the curtain wall to feed them -----------------
    for x, z in ((24, 14), (4, 14), (4, 21), (4, 28), (12, 29), (23, 26), (4, 39),   # guard room, west range, dormitory
                 (9, 32), (23, 32), (9, 45), (23, 45),                                 # the cloister walk
                 (30, 38), (38, 38), (30, 42), (38, 42),                               # the nave arcade
                 (46, 16), (46, 24),                                                   # armory, guesthouse
                 (28, 9), (32, 9), (28, 17), (32, 17),                                 # both sides of the gate
                 (13, 19), (25, 30), (39, 30), (46, 31), (48, 31)):                    # the court and the postern
        b.put("StandingLamp", x, z, power_on=True)
    b.conduit((32, 10), (47, 10), (47, 46), (3, 46), (3, 10), (28, 10), hidden=True)
    b.conduit((3, 24), (24, 24), hidden=True)             # under the refectory range
    b.conduit((24, 34), (47, 34), hidden=True)            # under the church's south wall

    b.zones(
        defender_cells=[(26, 20), (27, 20), (28, 20), (32, 20), (33, 20), (34, 20), (34, 33), (30, 24),
                        (44, 28), (42, 30), (39, 14), (16, 23)],
        attacker_edges=["south", "east"],
        colony_center=(30, 23))
    return b


def ground(b, wilds):
    # ---- water: the stream down the east of the lands, the millpond on it, the stews off it ----
    b.ground(wilds.band(STREAM, 3.0, wobble=0.5), "WaterShallow")
    b.ground(wilds.blob(101, 93, 5.5, 3.2, rough=0.25), "WaterShallow")
    b.ground(wilds.blob(101, 93, 3.0, 1.6, rough=0.2), "WaterDeep")
    for x0, z0 in ((86, 51), (94, 51), (94, 42)):         # three stew ponds, sluices between them
        b.fill((x0, z0, x0 + 6, z0 + 5), "WaterShallow")
        b.fill((x0 + 1, z0 + 1, x0 + 5, z0 + 4), "WaterDeep")
    b.fill((93, 53, 93, 54), "WaterShallow")
    b.fill((97, 48, 97, 50), "WaterShallow")
    b.fill((101, 54, 104, 54), "WaterShallow")            # the leat in from the stream
    b.fill((101, 44, 107, 44), "WaterShallow")            # the tail back to it
    b.ground(wilds.blob(9, 86, 1.8, 1.3), "WaterShallow")                     # the hermit's spring

    # ---- roads -------------------------------------------------------------
    b.fill((59, 0, 61, 35), "Gravel")                     # the south road, up to the abbey's own stretch
    b.fill((85, 64, 100, 66), "Gravel")                   # the orchard road, on from the postern
    b.bridge(rect_iter((101, 64, 109, 66)))
    b.fill((110, 64, 119, 66), "Gravel")
    b.fill((16, 26, 58, 27), "Gravel")                    # the farm lane
    b.fill((25, 28, 26, 46), "Gravel")                    # the track up to the farmyard
    b.fill((16, 3, 17, 25), "Gravel")                     # the lanes between the fields
    b.fill((3, 12, 30, 13), "Gravel")
    b.fill((96, 67, 97, 79), "Gravel")                    # the mill lane
    b.fill((62, 30, 64, 30), "Gravel")                    # the path to the hospice door
    b.ground(wilds.band([(21, 51), (21, 63), (20, 71), (17, 76), (14, 77)], 1.6), "Gravel")   # the hermitage path
    b.ground(wilds.band([(18, 76), (27, 86), (41, 91), (54, 92)], 1.6), "Gravel")   # the corpse road
    b.ground(wilds.band([(74, 92), (84, 88), (91, 83)], 1.6), "Gravel")

    # ---- rock: the knoll over the hermitage ------------------------------------
    b.rock(wilds.blob(4, 95, 10, 7, rough=0.35))
    wilds.fill_pockets()


def gatehouse(b):
    """The gate lodge across the south road: a porter's lodge and a gun room either side of an arch."""
    b.room((52, 17, 68, 23), LIME, FLAG)
    b.wall(line(58, 17, 58, 23), LIME)
    b.wall(line(62, 17, 62, 23), LIME)
    b.clear(line(59, 17, 61, 17) + line(59, 23, 61, 23))  # the arch, open at both ends
    b.fill((63, 18, 67, 22), CONCRETE)
    b.door(58, 20, STEEL)
    b.door(62, 20, STEEL)
    b.barricade([(59, 18), (61, 22)], LIME)               # the bar across the arch
    # ---- the porter's lodge ----
    b.put("Bed", 53, 21, stuff=WOOD)
    b.put("Bed", 54, 21, stuff=WOOD)
    b.put("Shelf", 53, 18, stuff=WOOD)
    b.put("Table1x2c", 56, 18, stuff=WOOD)
    b.put("DiningChair", 55, 18, stuff=WOOD, rot="east")
    b.item("Gun_BoltActionRifle", 57, 22)
    b.item("Gun_PumpShotgun", 56, 22)
    b.item("MedicineHerbal", 57, 18)
    # ---- the gun room and its pit ----
    b.generator(66, 21)
    b.items("WoodLog", [(63, 22), (64, 22), (63, 21)])
    b.put("Shelf", 66, 18, stuff=WOOD)
    b.item("Steel", 64, 18)
    b.sandbags([c for c in outline((70, 16, 75, 22)) if c != (70, 20)])
    b.turret(73, 19)
    b.conduit((66, 20), (72, 20))
    b.conduit((65, 20), (56, 20))                         # back through the arch to the porter's lodge
    b.sandbags(line(53, 15, 57, 15))                      # a sandbag step before the lodge
    for x, z in ((55, 22), (61, 18), (65, 22), (74, 21),  # lodge, arch, gun room, pit
                 (58, 16), (62, 16), (58, 24), (62, 24)):  # both mouths of the arch
        b.put("StandingLamp", x, z, power_on=True)


def hospice(b):
    """The pilgrims' hospice by the road: a hall with its hearth, a dormitory behind it, lit from the gate lodge."""
    b.room((65, 27, 79, 33), SAND, PLANK, doors=[(65, 30)])
    b.wall(line(71, 27, 71, 33), SAND)
    b.door(71, 30, WOOD)
    b.put("TableButcher", 68, 28, stuff=WOOD)
    b.put("Table2x2c", 68, 31, stuff=WOOD)
    b.put("DiningChair", 67, 31, stuff=WOOD, rot="east")
    b.put("DiningChair", 70, 32, stuff=WOOD, rot="west")
    b.put("ShelfSmall", 66, 32, stuff=WOOD)
    b.item("WoodLog", 66, 28)
    for x in (72, 74, 76, 78):
        b.put("Bed", x, 31, stuff=WOOD)
    for x in (74, 76, 78):
        b.put("Bed", x, 28, stuff=WOOD)
    b.item("MedicineHerbal", 72, 28)
    b.item("Gun_Revolver", 73, 29)
    b.put("StandingLamp", 70, 28, power_on=True)
    b.put("StandingLamp", 78, 30, power_on=True)
    b.conduit((69, 21), (69, 26))                         # fed from the gate lodge
    b.conduit((69, 27), (78, 27), hidden=True)
    b.fill((66, 24, 76, 25), "SoilRich")                  # the hospice's herb garden
    b.crops([(x, 24) for x in range(66, 77, 2)])
    fence(b, outline((86, 27, 103, 39)), gaps=[(86, 31)])  # the hospice's sheep walk, and its trough
    b.ground([(94, 33), (95, 33)], "WaterShallow")


def vineyard(b):
    """Rows of vines on the slope under the abbey, either side of the farm lane, and the press house beside them."""
    for z in range(5, 24, 2):
        b.fill((34, z, 50, z), "SoilRich")
    for z in range(29, 36, 2):                            # the upper rows, under the abbey's own
        b.fill((36, z, 54, z), "SoilRich")
    b.room((28, 28, 33, 34), WOOD, PLANK, doors=[(33, 31)])
    b.put("TableStonecutter", 30, 33, stuff=WOOD)
    b.items("WoodLog", [(29, 29), (30, 29), (29, 30)])
    b.put("ShelfSmall", 32, 29, stuff=WOOD)
    b.put("StandingLamp", 32, 33, power_on=True)          # wired from the farm's generator


def farm(b):
    """The home farm west of the abbey: the tithe barn, the farmhouse and cart shed round a yard, the fields, and the
    generator in the cart shed that lights them and the press house."""
    # ---- the tithe barn ---------------------------------------------------------
    b.room((3, 52, 20, 61), LIME, PLANK, doors=[(11, 52), (20, 57)])
    b.barricade([(8, 58), (8, 59), (8, 60), (15, 58), (15, 59), (15, 60)], WOOD)
    for x in (4, 6, 13, 16):
        b.put("Shelf", x, 53, stuff=WOOD)
    b.items("WoodLog", [(4, 59), (5, 59), (6, 59), (4, 60), (5, 60), (6, 60)])
    b.items("WoodLog", [(17, 60), (18, 60), (19, 60), (18, 59)])
    b.item("Steel", 10, 60)
    b.item("ComponentIndustrial", 11, 60)
    # ---- the farmhouse --------------------------------------------------------------
    b.room((3, 37, 13, 45), WOOD, PLANK, doors=[(6, 45), (13, 40)])
    b.wall(line(8, 37, 8, 45), WOOD)
    b.door(8, 41, WOOD)
    b.put("Bed", 4, 43, stuff=WOOD)
    b.put("Bed", 5, 43, stuff=WOOD)
    b.put("Dresser", 6, 38, stuff=WOOD)
    b.put("Table2x2c", 10, 42, stuff=WOOD)
    b.put("DiningChair", 9, 42, stuff=WOOD, rot="east")
    b.put("DiningChair", 12, 43, stuff=WOOD, rot="west")
    b.put("TableButcher", 10, 38, stuff=WOOD)
    b.put("ShelfSmall", 12, 44, stuff=WOOD)
    b.item("Gun_PumpShotgun", 12, 38)
    b.item("MeleeWeapon_Knife", 9, 44, stuff=STEEL)
    # ---- the cart shed ----------------------------------------------------------------
    b.room((16, 37, 23, 44), WOOD, PLANK, doors=[(19, 44)])
    b.barricade([(17, 39), (18, 39), (21, 41), (21, 42)], WOOD)
    b.put("Shelf", 17, 43, stuff=WOOD)
    b.items("WoodLog", [(22, 38), (22, 39)])
    b.generator(17, 40)                                   # the farm's generator
    for x, z in ((4, 38), (12, 39), (22, 43), (8, 54), (18, 54)):    # farmhouse, cart shed, barn
        b.put("StandingLamp", x, z, power_on=True)
    b.conduit((16, 37), (16, 52), (4, 52))                # up the shed wall, over the yard, along the barn
    b.conduit((15, 37), (4, 37))                          # under the farmhouse
    b.conduit((17, 37), (27, 37), (27, 32), (28, 32))     # to the press house
    # ---- the yard, its well and the paddock -------------------------------------------
    b.fill((3, 47, 26, 50), "Gravel")
    b.ground([(15, 48)], "WaterShallow")
    fence(b, outline((23, 52, 28, 61)), gaps=[(23, 56)])
    b.ground([(26, 59), (27, 59)], "WaterShallow")
    # ---- the fields, fenced ----------------------------------------------------------
    for rect in ((3, 3, 15, 11), (18, 3, 30, 11), (3, 14, 15, 23), (18, 14, 30, 23)):
        field(b, rect)
    fence(b, line(1, 3, 1, 23), gaps=[(1, 12), (1, 13)])
    fence(b, line(3, 1, 30, 1), gaps=[(16, 1), (17, 1)])


def fishponds(b):
    """The stew-keeper's hut by the east road, with the stews behind it."""
    b.room((92, 58, 100, 63), WOOD, PLANK, doors=[(96, 63), (96, 58)])
    b.put("Bed", 93, 61, stuff=WOOD)
    b.put("Table1x2c", 99, 59, stuff=WOOD)
    b.put("DiningChair", 98, 59, stuff=WOOD, rot="east")
    b.put("Shelf", 93, 59, stuff=WOOD)
    b.item("MeleeWeapon_Knife", 95, 59, stuff=STEEL)
    b.items("WoodLog", [(99, 62), (98, 62)])
    b.put("StandingLamp", 99, 61, power_on=True)          # wired from the mill


def orchard(b):
    """The abbey's orchard rows carried on east along the orchard road."""
    b.trees([(x, z) for x in range(85, 94, 2) for z in (70, 73, 76, 79)])


def mill(b):
    """The mill on the bank below its pond, its millstones against the water, and its generator, which also lights
    the stew-keeper's hut."""
    b.room((92, 80, 98, 86), LIME, PLANK, doors=[(97, 80), (92, 83)])
    b.put("TableStonecutter", 97, 83, stuff=WOOD, rot="east")     # the millstones, against the water
    b.put("Shelf", 93, 85, stuff=WOOD)
    b.items("WoodLog", [(93, 81), (94, 81), (93, 82)])
    b.put("Bed", 95, 84, stuff=WOOD)
    b.put("Table1x2c", 96, 81, stuff=WOOD)
    b.put("DiningChair", 95, 81, stuff=WOOD, rot="east")
    b.item("Gun_BoltActionRifle", 96, 85)
    b.put("StandingLamp", 93, 84, power_on=True)
    b.generator(94, 78)                                   # the mill's engine, by its door
    b.conduit((96, 78), (96, 63))                         # down the mill lane to the stew-keeper's hut


def burying_ground(b):
    """The walled burying ground on the corpse road, with its mortuary chapel, lit from the abbey."""
    b.wall(outline((54, 87, 74, 98)), LIME)
    b.door(54, 92, WOOD)
    b.door(74, 92, WOOD)
    b.fill((55, 92, 73, 92), "Gravel")
    b.room((61, 93, 67, 98), LIME, FLAG, doors=[(64, 93)])
    b.put("Table1x2c", 64, 96, stuff=WOOD)
    b.put("DiningChair", 62, 95, stuff=WOOD, rot="east")
    b.put("DiningChair", 66, 95, stuff=WOOD, rot="west")
    b.put("ShelfSmall", 62, 97, stuff=WOOD)
    b.item("MedicineHerbal", 66, 97)
    b.put("StandingLamp", 62, 94, power_on=True)
    b.conduit((64, 83), (64, 93))                         # from the abbey's bus under the church wall
    graves = [(x, z) for x in range(57, 72, 2) for z in (88, 90)] + [(x, z) for x in (57, 59, 69, 71) for z in (94, 96)]
    b.chunks(graves)


def hermitage(b):
    """The hermit's cell in the wood under the knoll, with his garden and his spring. Too small to want a lamp."""
    b.room((12, 78, 16, 82), LIME, FLAG, doors=[(14, 78)])
    b.put("Bed", 13, 80, stuff=WOOD)
    b.put("DiningChair", 15, 80, stuff=WOOD, rot="west")
    b.put("ShelfSmall", 15, 81, stuff=WOOD)
    b.item("MedicineHerbal", 14, 81)
    field(b, (6, 78, 10, 82))
    fence(b, line(5, 77, 5, 83) + line(6, 77, 10, 77) + line(6, 83, 10, 83))


def country(b, wilds):
    land = Country(b, wilds, open=[(24, 28, 100, 88)])   # the abbey keeps its field of fire clear
    land.woods((1, 60, 50, 98), 0.22, 0.9)                # Kingsrest wood, round the hermitage
    land.woods((107, 70, 118, 98), 0.16, 0.8)             # beyond the stream
    land.woods((108, 1, 118, 46), 0.12, 0.8)
    land.woods((72, 1, 106, 25), 0.15, 0.8)               # the coppice south-east of the road
    land.woods((76, 89, 98, 98), 0.1, 0.6)
    land.woods((1, 1, 118, 98), 0.012, 0.0)               # loose trees everywhere else
    land.stones((1, 1, 118, 98), 0.004)


def build():
    abbey = core()
    b = Builder("kingsrest_abbey", W, H)
    b.zones(
        defender_cells=[(x + OX, z + OZ) for x, z in abbey.defender_cells] + [(55, 16), (72, 18)],
        attacker_edges=abbey.attacker_edges,
        colony_center=(abbey.colony_center[0] + OX, abbey.colony_center[1] + OZ))
    wilds = Wilds(b, SEED)
    ground(b, wilds)
    b.stamp(abbey, OX, OZ)
    gatehouse(b)
    hospice(b)
    vineyard(b)
    farm(b)
    fishponds(b)
    orchard(b)
    mill(b)
    burying_ground(b)
    hermitage(b)
    country(b, wilds)
    wilds.landscape(("Plant_TreeMaple", "Plant_TreePoplar"), "Riverbank", [
        ("GrasslandSoil", 13, [(4, 66), (19, 74), (26, 87), (54, 94)]),
        ("MossyTerrain", 9, [(69, 6), (84, 17), (105, 19), (115, 30)]),
        ("MarshyTerrain", 6, [(88, 42), (97, 33), (106, 35), (113, 51)]),
    ])
    return b
