"""Ironvein Hold: a fortress cut into a granite mountain, with its valley road, village and mine, 120 by 100.

The massif fills the north and the east of the map, and the hold is cut into its south-west
face. Three ways in. The west gate: a walled forecourt under two turrets, then an S-bend of
spike traps into the great hall. The cave: a narrow natural passage in the north-west that
ends at the storeroom door. The sally port: one steel door on the south face behind the
forge. Inside: a pillared great hall, barracks, an armory vault, an infirmary, a forge and the
generator hall whose exposed feed runs the length of the trap corridor. A short passage from
the barracks leads up to the mortar court, two mortars in a pit dug open to the sky.

The valley road climbs from the west edge over a plank bridge on the stream to the
forecourt. Twenty cells down it a barbican holds the narrows: two towers keyed into the rock,
a turret behind the gate and a wire across the road. Above it a watch post sits on the
Shoulder, and a herdsman's bothy stands by the tarn the stream runs out of. South of the road
stand the Knuckles. The mule track leaves the road below them, sends a path to the charcoal
burners' camp in the woods, and goes round under the mountain past the slag below the sally
port to the miners' village: three houses, a tavern and a smithy round a green, the potato
fields behind them. Above the village are the ore tips, the sorting shed and the adit into
the buttress where the slate vein is worked.
"""
import math

from tools.maps.authored.builder import Builder, ellipse, line, rect_iter
from tools.maps.authored.grounds import Country, fence, field
from tools.maps.authored.wilds import Wilds, noise

G, SLATE, STEEL, WOOD = "BlocksGranite", "BlocksSlate", "Steel", "WoodLog"
FLAG, CONCRETE, METAL, STERILE, PLANK = "FlagstoneGranite", "Concrete", "MetalTile", "SterileTile", "WoodPlankFloor"
W, H = 120, 100
OX, OZ = 38, 36                                           # where the hold's own map sits in the large one
SEED = 5309
STREAM = [(14, 81), (15, 75), (17, 69), (16, 64), (12, 58), (8, 53), (4, 49), (0, 47)]
# The massif's edge: the row it starts at for each column west of the hold, the column for each row south-east of it.
NORTH = [(0, 80), (5, 79), (20, 78), (22, 74), (30, 73), (33, 79), (37, 88), (46, 90), (53, 85)]
EAST = [(16, 124), (21, 119), (24, 118), (27, 113), (30, 112), (33, 106), (36, 104), (38, 98), (42, 96), (45, 94)]
VEIN = [(97, 36), (104, 47), (110, 58), (116, 72), (119, 80)]
MULE = [(17, 61), (16, 54), (17, 47), (22, 42), (30, 38), (40, 33), (52, 30), (63, 31), (72, 35), (80, 33),
        (88, 32), (95, 29), (100, 24)]


def mountain_cells():
    """The massif: everything east and north of a ragged face, plus two spurs."""
    cells = set()
    for z in range(0, 48):
        for x in range(0, 55):
            # The faces wander a cell either way in runs a few cells long.
            west = 17 + round(1.3 * math.sin(z * 0.5 + 1.0))
            south = 11 + round(1.2 * math.sin(x * 0.45))
            if x >= west and z >= south:
                cells.add((x, z))
    cells.update(ellipse(17, 40, 3.5, 5.0))               # north-west spur over the cave
    cells.update(ellipse(46, 10, 5.0, 2.5))               # south-east foot
    return {c for c in cells if 0 <= c[0] < 55 and 0 <= c[1] < 48}


def core():
    """The hold and the ground just outside it, as a map of its own."""
    b = Builder("ironvein_hold", 55, 48)

    # ---- ground outside ----------------------------------------------------
    b.fill((0, 26, 16, 30), "Gravel")                     # the road to the gate
    b.ground(ellipse(12, 28, 6.5, 5.5), "Gravel")         # forecourt scree
    b.ground([c for c in ellipse(34, 6, 9.0, 4.0) if c[1] >= 0], "Gravel")   # scree below the sally port
    b.fill((33, 0, 35, 9), "Gravel")

    # ---- the mountain ------------------------------------------------------
    b.rock(sorted(mountain_cells()))
    for cx, cz, rx, rz in ((6, 18, 2.2, 1.6), (9, 39, 1.8, 2.4), (5, 6, 2.4, 1.8), (22, 4, 2.6, 1.6), (47, 3, 2.0, 1.4)):
        b.rock(ellipse(cx, cz, rx, rz), roof=None)        # outcrops on the approaches

    def dig(rect, floor):
        b.carve(rect_iter(rect), floor)
        b.roof(rect_iter(rect), "RoofRockThick")

    # ---- west gate: forecourt, mouth and the S-bend ------------------------
    b.wall(line(10, 23, 16, 23), G)                       # forecourt wings, built stone
    b.wall(line(10, 33, 16, 33), G)
    b.wall(line(10, 23, 10, 25), G)
    b.wall(line(10, 31, 10, 33), G)
    dig((17, 27, 23, 29), FLAG)                           # the mouth
    dig((21, 29, 23, 35), FLAG)                           # north leg
    dig((21, 33, 29, 35), FLAG)                           # east leg
    dig((27, 27, 29, 35), FLAG)                           # south leg, into the hall
    dig((16, 25, 17, 25), CONCRETE)                       # turret niches in the face
    dig((16, 31, 17, 31), CONCRETE)
    b.turret(16, 25)
    b.turret(16, 31)
    b.sandbags([(19, 27), (19, 28)])
    b.each("TrapSpike", [(21, 31), (23, 33), (24, 35), (26, 33), (29, 32), (27, 30)], stuff=STEEL)
    b.barricade([(29, 27), (29, 29)], G)                  # the hall's inner guard post
    b.chunks([(13, 26), (12, 30), (14, 28), (8, 27)])
    b.put("StandingLamp", 14, 24, power_on=True)          # the forecourt, lit inside both wings
    b.put("StandingLamp", 14, 32, power_on=True)
    b.put("StandingLamp", 21, 35, power_on=True)          # the S-bend's outer corner, over the mouth and the traps

    # ---- great hall --------------------------------------------------------
    dig((30, 22, 40, 34), FLAG)
    for cell in ((33, 25), (37, 25), (33, 31), (37, 31)):
        b.put("Granite", cell[0], cell[1], faction="neutral")   # pillars left standing
    for x, z in ((34, 27), (34, 29)):
        b.put("Table2x2c", x, z, stuff=WOOD)
    b.put("Table2x2c", 36, 27, stuff=WOOD)
    b.put("Table2x2c", 36, 29, stuff=WOOD)
    for z in (27, 28, 29, 30):
        b.put("DiningChair", 33, z, stuff=WOOD, rot="east")
        b.put("DiningChair", 38, z, stuff=WOOD, rot="west")
    b.put("StandingLamp", 30, 34)
    b.put("StandingLamp", 38, 22)
    b.put("StandingLamp", 40, 34, power_on=True)

    # ---- barracks (north) --------------------------------------------------
    dig((30, 36, 40, 42), PLANK)
    b.door(35, 35, WOOD)
    for x in (30, 32, 34, 36, 38, 40):
        b.put("Bed", x, 41, stuff=WOOD)
    for x in (30, 32, 38, 40):
        b.put("Bed", x, 36, stuff=WOOD)
    b.put("Dresser", 36, 36, stuff=WOOD)
    b.put("ChessTable", 37, 38, stuff=STEEL)
    b.put("DiningChair", 36, 38, stuff=WOOD, rot="east")
    b.put("StandingLamp", 31, 42, power_on=True)          # between the beds on the back wall
    b.put("StandingLamp", 39, 42, power_on=True)

    # ---- armory vault and infirmary (east) ---------------------------------
    dig((42, 29, 48, 34), METAL)
    b.door(41, 31, STEEL, "Autodoor")
    for x in (43, 45, 47):
        b.put("Shelf", x, 34, stuff=STEEL)
    b.put("StandingLamp", 42, 34, power_on=True)
    b.items("Gun_AssaultRifle", [(43, 32), (44, 32), (45, 32)])
    b.items("Gun_BoltActionRifle", [(46, 32), (47, 32)])
    b.item("Gun_LMG", 48, 32)
    b.items("Gun_PumpShotgun", [(43, 30), (44, 30)])
    b.item("Gun_ChainShotgun", 45, 30)
    b.item("Gun_HeavySMG", 46, 30)
    b.items("Weapon_GrenadeFrag", [(47, 30), (48, 30)])
    b.item("MeleeWeapon_LongSword", 43, 33, stuff=STEEL)
    b.item("MeleeWeapon_Gladius", 44, 33, stuff=STEEL)
    b.items("Apparel_ArmorRecon", [(42, 29), (43, 29), (44, 29)])   # the kit along the back wall, clear of the door's lane
    for x in (45, 46, 47):
        b.item("Apparel_SimpleHelmet", x, 29, stuff=STEEL)
    b.item("Apparel_ShieldBelt", 48, 29)

    dig((42, 22, 48, 27), STERILE)
    b.door(41, 25, WOOD)
    for x in (43, 45, 47):
        b.put("HospitalBed", x, 26, stuff=STEEL)
    b.put("VitalsMonitor", 44, 27)
    b.put("ShelfSmall", 48, 22, stuff=STEEL)
    b.items("MedicineIndustrial", [(46, 22), (47, 22)])
    b.item("MedicineHerbal", 45, 22)
    b.put("StandingLamp", 42, 22)

    # ---- forge and generator hall (south) ----------------------------------
    dig((30, 14, 35, 20), CONCRETE)
    b.door(34, 21, WOOD)
    b.put("ElectricSmithy", 31, 20, rot="south")
    b.put("TableMachining", 30, 17, rot="east")
    b.put("TableStonecutter", 31, 14, stuff=STEEL)
    b.put("ShelfSmall", 35, 20, stuff=STEEL)
    b.items("Steel", [(32, 16), (32, 17)])
    b.chunks([(35, 14), (35, 15)])
    b.put("StandingLamp", 33, 14, power_on=True)

    dig((37, 14, 44, 20), CONCRETE)
    b.door(40, 21, STEEL)
    b.generator(38, 19)
    b.generator(41, 19)
    b.generator(38, 15)
    for x in (41, 43):
        b.put("Battery", x, 14)
    b.put("StandingLamp", 40, 14, power_on=True)
    b.item("Chemfuel", 44, 17)
    b.items("WoodLog", [(43, 19), (44, 19)])
    b.door(36, 17, WOOD)                                  # forge to generator hall

    # ---- sally port (south face) -------------------------------------------
    dig((34, 10, 34, 12), FLAG)
    b.door(34, 13, STEEL)
    b.barricade([(33, 8), (35, 8)], G)
    b.put("StandingLamp", 36, 9, power_on=True)           # outside the door

    # ---- storeroom and the cave (north-west) -------------------------------
    dig((22, 37, 28, 42), CONCRETE)
    b.door(25, 36, WOOD)
    for z in (38, 40, 42):
        b.put("Shelf", 27, z, stuff=STEEL)
    b.put("StandingLamp", 22, 37, power_on=True)
    b.items("Steel", [(22, 42), (23, 42)])
    b.items("ComponentIndustrial", [(24, 42)])
    b.items("WoodLog", [(23, 41), (24, 41)])
    b.chunks([(25, 42), (26, 40)])
    cave = [(14, 41), (15, 41), (15, 42), (16, 42), (17, 42), (17, 41), (18, 41), (18, 40), (19, 40), (20, 40)]
    b.carve(cave, None)
    b.roof(cave, "RoofRockThick")
    b.ground(cave, "Gravel")
    b.door(21, 40, WOOD)                                  # the cave's end, into the storeroom
    b.barricade([(23, 39)], WOOD)

    # ---- approaches --------------------------------------------------------
    b.trees([(2, 22), (4, 33), (7, 36), (3, 41), (11, 44), (6, 45), (2, 12), (9, 13), (12, 8), (15, 3),
             (27, 2), (41, 2), (52, 5), (30, 8), (13, 17), (4, 2)])
    b.chunks([(6, 24), (9, 31), (5, 29), (38, 5), (30, 4), (12, 20), (11, 36)])

    # ---- wiring ------------------------------------------------------------
    # Hidden from the generator hall across the great hall; exposed along the trap corridor.
    b.conduit((40, 20), (40, 23), (31, 23), (31, 28), hidden=True)
    b.conduit((30, 28), (28, 28), (28, 34), (22, 34), (22, 29), (18, 29), (18, 27))
    b.conduit((40, 23), (40, 31), (40, 33), (35, 33), (35, 42), hidden=True)   # on through the barracks door
    b.conduit((40, 20), (40, 17), (33, 17), hidden=True)   # through the forge door
    b.conduit((40, 17), (40, 15), (42, 15), hidden=True)  # the batteries onto the generators
    b.conduit((34, 17), (34, 9), hidden=True)             # down through the sally port

    b.zones(
        defender_cells=[(20, 27), (20, 28), (20, 29), (22, 28), (28, 29), (30, 27), (30, 29), (32, 28),
                        (34, 12), (33, 19), (24, 38), (35, 33)],
        attacker_edges=["west", "south"],
        colony_center=(35, 28))
    return b


def along(points, t):
    """The polyline through the points read at t, held level beyond its ends."""
    for (t0, v0), (t1, v1) in zip(points, points[1:]):
        if t <= t1:
            return v0 + (v1 - v0) * max(0, t - t0) / (t1 - t0)
    return points[-1][1]


def massif(x, z):
    """Whether the massif covers a cell: straight on from the hold's rock beside it, with a ragged face elsewhere."""
    if (x >= OX + 16 and z >= OZ + 48) or (x >= OX + 55 and z >= OZ + 10):
        return True
    rough = 7 * noise(SEED, x, z, 4) - 3.5
    return z + rough >= along(NORTH, x) or x + rough >= along(EAST, z)


def ground(b, wilds):
    hold = set(rect_iter((OX, OZ, OX + 54, OZ + 47)))

    # ---- water: the tarn in its cirque and the stream out of it ------------
    b.ground(wilds.blob(13, 85, 4.5, 3, rough=0.25) + wilds.band(STREAM, 3.0, wobble=0.6), "WaterShallow")
    b.ground(wilds.blob(13, 85.5, 2.8, 1.7, rough=0.2), "WaterDeep")

    # ---- roads and tracks ---------------------------------------------------
    b.ground(wilds.band([(32, 37), (31, 33), (24, 27)], 1.6), "Gravel")              # the path to the charcoal burners
    mule = set(wilds.band(MULE, 2.2))
    b.ground(sorted(mule), "Gravel")                      # the mule track round to the sally port and on to the village
    b.ground(wilds.band([(99, 26), (100, 18), (100, 9), (99, 0)], 2.6), "Gravel")    # the village street
    b.fill((78, 15, 98, 16), "Gravel")                    # the lane out to the fields
    b.fill((0, OZ + 26, 11, OZ + 30), "Gravel")           # the valley road, up to the hold's own stretch
    b.bridge(rect_iter((12, OZ + 26, 18, OZ + 30)))
    b.fill((19, OZ + 26, OX - 1, OZ + 30), "Gravel")
    b.fill((19, 67, 20, 73), "Gravel")                    # the path up past the north tower to the bothy
    b.fill((20, 74, 20, 78), "Gravel")
    b.fill((33, 67, 33, 71), "Gravel")                    # the steps up to the watch post

    # ---- rock: the massif with the tarn's cirque cut into it, the Knuckles ----
    cirque = set(wilds.blob(14, 83, 8.5, 6, rough=0.2))
    rock = {(x, z) for x in range(W) for z in range(H) if massif(x, z)} - cirque - hold - set(b.terrain)
    vein = set(wilds.band(VEIN, 3.0, wobble=1.0))         # the slate the hold is named for, through the granite
    b.rock(sorted(rock - vein))
    b.rock(sorted(rock & vein), "Slate")
    knuckles = wilds.blob(24, 52, 4.5, 4) + wilds.blob(31, 49, 3.6, 2.8)
    b.rock(sorted(set(knuckles) - hold - set(b.terrain)), roof=None)
    b.ground(wilds.blob(96, 34, 4.5, 2.4, rough=0.35) + wilds.blob(101, 31, 3, 2, rough=0.3), "Gravel")   # the ore tips
    slag = []                                             # slag from the forge by the sally port, and from the smithy
    for cx, cz, rx, rz in ((63, 32, 3.2, 1.9), (79, 29, 2.6, 1.7), (56, 26, 2.2, 1.6), (92, 33, 2.2, 1.5)):
        slag += wilds.blob(cx, cz, rx, rz, rough=0.25)
    b.rock(sorted(set(slag) - hold - mule), "Slate", roof=None)
    wilds.fill_pockets()


def mortar_court(b):
    """The mortar court: a pit dug open to the sky behind the barracks, out of sight of both approaches."""
    b.carve(rect_iter((68, 82, 78, 87)), FLAG)
    b.unroof(rect_iter((68, 82, 78, 87)))
    b.carve([(73, 80), (73, 81)], FLAG)                   # the stair up from the barracks, under the rock
    b.carve(rect_iter((72, 88, 74, 89)), FLAG)            # the shell niche, under the rock
    b.door(73, 79, STEEL)                                 # in the barracks' back wall
    for x in (70, 75):
        b.mortar(x, 85)
        b.sandbags([(x - 1, 84), (x - 1, 85), (x - 1, 86), (x - 1, 87), (x, 87), (x + 1, 87), (x + 2, 87),
                    (x + 2, 86), (x + 2, 85), (x + 2, 84), (x + 1, 84)])          # open at the crew's cell, (x, 84)
    b.items("Shell_HighExplosive", [(72, 88), (72, 89), (73, 89), (74, 89), (74, 88)])
    b.items("Shell_HighExplosive", [(68, 86), (68, 87), (78, 86), (78, 87)])      # ready rounds beside each pit
    b.put("StandingLamp", 68, 85, power_on=True)
    b.put("StandingLamp", 78, 85, power_on=True)
    b.conduit((73, 78), (73, 83), hidden=True)            # on from the barracks' wire


def barbican(b):
    """The outer barbican: two towers astride the valley road, keyed into the rock either side, a turret behind the gate."""
    for rect in ((21, 55, 27, 61), (21, 67, 27, 73)):
        b.carve(rect_iter(rect))
    b.room((21, 55, 27, 61), G, CONCRETE, doors=[(27, 58)], door_stuff=STEEL)      # the south tower: the generator
    b.generator(22, 56)
    b.items("WoodLog", [(22, 59), (23, 59), (22, 60)])
    b.put("Shelf", 25, 60, stuff=WOOD)
    b.item("Steel", 25, 56)
    b.put("StandingLamp", 26, 56, power_on=True)
    b.room((21, 67, 27, 73), G, CONCRETE, doors=[(27, 70)], door_stuff=STEEL)      # the north tower: the guardroom
    b.put("Bed", 22, 71, stuff=WOOD)
    b.put("Bed", 23, 71, stuff=WOOD)
    b.put("Table1x2c", 26, 68, stuff=WOOD)
    b.put("DiningChair", 25, 68, stuff=WOOD, rot="east")
    b.put("ShelfSmall", 24, 72, stuff=WOOD)
    b.put("StandingLamp", 26, 72, power_on=True)
    b.item("Gun_BoltActionRifle", 22, 68)
    b.item("Gun_PumpShotgun", 23, 68)
    b.item("MedicineHerbal", 25, 72)
    b.barricade([(19, 62), (19, 63), (20, 65), (20, 66)], STEEL)                   # a chicane off the bridge
    b.sandbags([(30, 61), (30, 62), (30, 63), (30, 65), (30, 66), (30, 67)])
    b.turret(31, 64)
    b.put("StandingLamp", 20, 61, power_on=True)          # the road outside the gate
    b.put("StandingLamp", 32, 61, power_on=True)          # the turret's nest inside it
    b.conduit((24, 57), (28, 57), (28, 60), (31, 60), (31, 63))
    b.conduit((28, 60), (28, 70))                         # across the road to the guardroom


def watch_post(b):
    """The watch post on the Shoulder, over the barbican's back and the road up to the forecourt."""
    b.carve(rect_iter((31, 75, 36, 80)))
    b.unroof(rect_iter((31, 75, 36, 80)))
    b.room((31, 75, 36, 80), SLATE, FLAG, doors=[(33, 75)])
    b.put("Bed", 32, 78, stuff=WOOD)
    b.put("Table1x2c", 35, 77, stuff=WOOD)
    b.put("DiningChair", 34, 77, stuff=WOOD, rot="east")
    b.item("Gun_SniperRifle", 32, 76)
    b.item("Apparel_SimpleHelmet", 35, 79, stuff=STEEL)
    b.item("MedicineHerbal", 33, 79)
    b.sandbags([(32, 73), (33, 72), (34, 72), (35, 73)])
    b.put("StandingLamp", 35, 76, power_on=True)
    b.put("StandingLamp", 36, 73, power_on=True)          # over the sandbags
    b.conduit((28, 70), (31, 70), (31, 74), (33, 74))     # up from the barbican's wire


def bothy(b):
    """The herdsman's bothy on the tarn's shore, where the stream leaves it: one room, no lamp."""
    b.room((18, 79, 22, 83), WOOD, PLANK, doors=[(20, 79)])
    b.put("Bed", 19, 81, stuff=WOOD)
    b.put("Table1x2c", 21, 81, stuff=WOOD)
    b.put("DiningChair", 20, 81, stuff=WOOD, rot="east")
    b.item("MedicineHerbal", 19, 80)
    b.item("Gun_BoltActionRifle", 21, 80)
    b.item("WoodLog", 20, 82)


def mine(b):
    """The Ironvein itself: an adit up into the buttress over the tips, and the gallery where the vein is worked."""
    b.door(102, 37, WOOD)
    b.carve(line(102, 38, 102, 45), "Gravel")
    b.carve(rect_iter((100, 46, 112, 51)), "Gravel")
    b.rock([(103, 48), (106, 49), (109, 48)], "Slate")    # pillars left in the gallery
    b.barricade([(101, 49), (102, 49), (108, 46)], STEEL)                          # ore carts
    b.barricade([(100, 46), (112, 50), (105, 51)], WOOD)                           # timber props
    b.chunks([(101, 51), (105, 47), (107, 46), (110, 50), (111, 51), (110, 47)], "ChunkSlate")
    b.items("Steel", [(100, 48), (100, 49)])
    b.items("WoodLog", [(111, 47), (111, 48)])
    b.put("Bed", 107, 50, stuff=WOOD)
    b.item("Gun_Revolver", 104, 51)


def tips(b):
    """The ore tips and slag heaps under the buttress, and the shed where the ore is sorted."""
    b.room((88, 25, 94, 30), WOOD, CONCRETE, doors=[(91, 30)])
    b.put("TableStonecutter", 91, 26, stuff=STEEL)
    b.put("Shelf", 92, 29, stuff=WOOD)
    b.chunks([(89, 29), (93, 26), (93, 27)], "ChunkSlate")
    b.items("Steel", [(89, 26), (89, 27)])
    b.put("StandingLamp", 93, 28, power_on=True)
    b.conduit((99, 16), (99, 27), (94, 27))               # up the street from the village wire
    b.chunks([(94, 35), (95, 38), (97, 33), (99, 35), (101, 33), (90, 35), (96, 37)], "ChunkSlate")
    b.chunks([(86, 33), (87, 35), (97, 30)])


def village(b):
    """The miners' village at the foot of the massif: three houses, a tavern and a smithy round a green with a well."""
    b.ground([(104, 13)], "WaterShallow")                 # the well on the green
    b.trees([(107, 16), (103, 10)])

    b.room((93, 18, 98, 23), WOOD, PLANK, doors=[(98, 20)])
    b.put("Bed", 94, 21, stuff=WOOD)
    b.put("Bed", 95, 21, stuff=WOOD)
    b.put("Dresser", 96, 22, stuff=WOOD)
    b.put("Table1x2c", 94, 19, stuff=WOOD, rot="east")
    b.item("MeleeWeapon_Knife", 97, 19, stuff=STEEL)
    b.put("StandingLamp", 96, 19, power_on=True)

    b.room((93, 9, 98, 14), WOOD, PLANK, doors=[(98, 11)])
    b.put("Bed", 94, 12, stuff=WOOD)
    b.put("Dresser", 95, 13, stuff=WOOD)
    b.put("Table1x2c", 96, 10, stuff=WOOD, rot="east")
    b.put("DiningChair", 95, 10, stuff=WOOD, rot="east")
    b.item("Gun_PumpShotgun", 94, 10)
    b.put("StandingLamp", 97, 13, power_on=True)

    b.room((103, 20, 108, 25), WOOD, PLANK, doors=[(105, 20)])
    b.put("Bed", 104, 23, stuff=WOOD)
    b.put("Bed", 107, 23, stuff=WOOD)
    b.put("Dresser", 105, 24, stuff=WOOD)
    b.put("ShelfSmall", 107, 21, stuff=WOOD)
    b.item("Gun_Revolver", 104, 21)
    b.put("StandingLamp", 107, 22, power_on=True)

    # ---- the tavern: a taproom and a back room of beds for the drovers ----------
    b.room((110, 8, 118, 18), WOOD, PLANK, doors=[(110, 12)])
    b.wall(line(110, 15, 118, 15), WOOD)
    b.door(114, 15, WOOD)
    for x, z in ((112, 10), (115, 10)):
        b.put("Table2x2c", x, z, stuff=WOOD)
        b.put("DiningChair", x - 1, z, stuff=WOOD, rot="east")
        b.put("DiningChair", x + 2, z + 1, stuff=WOOD, rot="west")
    b.put("ChessTable", 116, 13, stuff=WOOD)
    b.put("DiningChair", 117, 13, stuff=WOOD, rot="west")
    b.put("Shelf", 111, 14, stuff=WOOD)
    b.put("StandingLamp", 113, 14, power_on=True)
    for x in (111, 112, 116, 117):
        b.put("Bed", x, 16, stuff=WOOD)
    b.put("StandingLamp", 113, 17, power_on=True)

    # ---- the smithy, whose generator lights the village ---------------------------
    b.room((103, 1, 110, 6), G, CONCRETE, doors=[(106, 6)])
    b.put("ElectricSmithy", 105, 2, power_on=True)
    b.generator(108, 2)
    b.put("Shelf", 104, 5, stuff=STEEL)
    b.put("StandingLamp", 104, 3, power_on=True)
    b.items("Steel", [(108, 5), (109, 5)])
    b.chunks([(109, 4), (104, 4)], "ChunkSlate")
    b.conduit((110, 3), (110, 16), hidden=True)           # up the tavern's wall
    b.conduit((108, 4), (106, 4), (106, 19))              # out of the smithy door and up the green to the houses
    b.conduit((106, 16), (96, 16))

    # ---- the potato fields behind the houses ---------------------------------------
    for rect in ((79, 6, 91, 13), (79, 18, 91, 23)):
        field(b, rect)
    fence(b, line(77, 6, 77, 23), gaps=[(77, 15), (77, 16)])


def charcoal(b):
    """The charcoal burners' camp in the woods under the Knuckles: a hut, the log stacks and two clamps."""
    b.room((22, 22, 26, 26), WOOD, PLANK, doors=[(24, 26)])
    b.put("Bed", 23, 23, stuff=WOOD)
    b.put("Table1x2c", 25, 23, stuff=WOOD)
    b.put("DiningChair", 24, 23, stuff=WOOD, rot="east")
    b.item("MeleeWeapon_Knife", 23, 25, stuff=STEEL)
    b.items("WoodLog", [(29, 23), (30, 23), (29, 24), (30, 24), (31, 23), (29, 25)])
    for cx, cz in ((34, 29), (28, 32)):
        b.ground(ellipse(cx, cz, 2.7, 2.7), "Gravel")
        b.chunks([(cx - 3, cz), (cx + 3, cz), (cx, cz - 3), (cx, cz + 3)], "ChunkSlate")


def country(b, wilds):
    land = Country(b, wilds, open=[(28, 22, 92, 84)])    # the hold keeps its approaches clear

    def grove(outline_cells, share, clump=0.8):
        """Trees over the bare ground inside a ragged outline."""
        inside = set(outline_cells)
        b.trees(wilds.scatter([c for c in land.bare((1, 1, W - 2, H - 2)) if c in inside and c not in land.open],
                              share, clump))

    grove(wilds.blob(16, 22, 21, 18, rough=0.35), 0.22, 0.9)                  # the woods under the Knuckles
    grove(wilds.blob(9, 72, 11, 6, rough=0.35), 0.14)                         # the valley side under the cirque
    grove(wilds.blob(55, 9, 16, 8, rough=0.4), 0.07, 0.6)                     # scrub on the low ground
    grove(wilds.blob(113, 26, 7, 5, rough=0.3), 0.12)                         # the copse under the foot
    land.woods((1, 1, 118, 98), 0.012, 0.0)               # loose trees everywhere else
    land.stones((1, 1, 118, 98), 0.006)
    land.stones((84, 24, 104, 40), 0.06, "ChunkSlate")    # spoil on the tips


def build():
    hold = core()
    b = Builder("ironvein_hold", W, H)
    b.zones(
        defender_cells=[(x + OX, z + OZ) for x, z in hold.defender_cells] + [(31, 62), (31, 66)],
        attacker_edges=hold.attacker_edges,
        colony_center=(hold.colony_center[0] + OX, hold.colony_center[1] + OZ))
    wilds = Wilds(b, SEED)
    ground(b, wilds)
    b.stamp(hold, OX, OZ)
    mortar_court(b)
    barbican(b)
    watch_post(b)
    bothy(b)
    mine(b)
    tips(b)
    village(b)
    charcoal(b)
    country(b, wilds)
    wilds.landscape(("Plant_TreePine", "Plant_TreeBirch"), "Riverbank", [
        ("Ice", 7, [(6, 92), (12, 86), (22, 80), (28, 84)]),
        ("MossyTerrain", 16, [(3, 19), (13, 26), (31, 22), (48, 10)]),
        ("Mud", 6, [(34, 50), (49, 40), (68, 32), (79, 27)]),
    ])
    return b
