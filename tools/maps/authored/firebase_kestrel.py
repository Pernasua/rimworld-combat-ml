"""Firebase Kestrel: a forward operating area on a shelled plain, 120 by 100.

The firebase has no wall anywhere. Two belts of wire, a zigzag firing line of sandbags on the
two threatened sides, three pillboxes with barricaded ports, and behind them a second line round
the command bunker; a generator pit feeds four gun nests over wire laid on open ground. Inside the
lines on the east side stand the armory and a battery of three mortar pits round a ready-use
magazine, lit and fed from the same pit.

Out on the west road an observation post is dug in under a knoll: a bunker with a radio, a
turret pit across the road and a generator between them. An outer belt of wire runs round the
west and south, with listening posts beyond it, and a ruined farmhouse in no man's land to the
south-west is held as a forward strongpoint on its own generator, joined to the wire by a
trench; the broken sandbags of an older line lie across the south road. Behind the lines a
trench runs back from the battery to the ammunition bunker and the fire direction post, and
there lie a landing pad with a supply dump, a field hospital, and the motor pool with its vehicle
shed and the fuel point on the supply road, whose generator hut feeds the whole rear over one
long run of exposed wire. The ground in front is pocked with shell holes and the wood west of the
road is shattered.
"""
from tools.maps.authored.builder import Builder, ellipse, line, outline, rect_iter
from tools.maps.authored.grounds import Country, fence, field
from tools.maps.authored.wilds import Wilds, chance

G, STEEL, WOOD = "BlocksGranite", "Steel", "WoodLog"
CONCRETE, PLANK, STERILE, METAL = "Concrete", "WoodPlankFloor", "SterileTile", "MetalTile"
W, H = 120, 100
OX, OZ = 30, 26                                           # where the firebase's own map sits in the large one
SEED = 5309
# The outer belt of wire: down the west side, round the south-west corner, along the south.
BELT = [(28, 93), (28, 68), (28, 44), (32, 27), (43, 19), (100, 18), (113, 16)]
# The ground round the firebase, for the country that must not touch it.
AROUND = [(1, 1, 118, OZ - 1), (1, OZ + 48, 118, 98), (1, OZ, OX - 1, OZ + 47), (OX + 55, OZ, 118, OZ + 47)]


def pillbox(b, rect, ports, door):
    """A stone bunker whose firing ports are barricades set in the wall."""
    b.room(rect, G, CONCRETE, doors=[door], door_stuff=STEEL)
    for cell in ports:
        b.clear([cell])
        b.barricade([cell], G)


def core():
    """The firebase and the ground just outside its wire, as a map of its own."""
    b = Builder("firebase_kestrel", 55, 48)

    # ---- ground: roads, shell holes ----------------------------------------
    b.fill((0, 24, 29, 26), "Gravel")                     # west road, to the command bunker
    b.fill((32, 0, 34, 21), "Gravel")                     # south road
    b.fill((24, 16, 44, 40), "Gravel")                    # the trodden ground inside the lines
    for cx, cz, rx, rz in ((8, 17, 1.7, 1.3), (10, 34, 1.3, 1.6), (25, 4, 1.7, 1.2), (42, 3, 1.3, 1.3), (5, 41, 1.5, 1.2),
                           (16, 30, 1.2, 1.2), (47, 21, 1.4, 1.1)):
        b.ground([c for c in ellipse(cx, cz, rx, rz) if b.inside(c)], "WaterShallow")

    # ---- wiring first, so the cover is laid round it -----------------------
    b.conduit((42, 26), (42, 22), (24, 22), (24, 29))     # trunk to the west nests
    b.conduit((33, 22), (33, 15))                         # spur to the south nests
    b.conduit((35, 22), (35, 25))                         # spur into the command bunker
    b.conduit((24, 22), (24, 14))                         # on to the south-west pillbox's lamp
    b.conduit((24, 29), (24, 44))                         # up past the tents to the north-west pillbox
    b.conduit((24, 30), (29, 30), (29, 33))               # through the gap in the second line to the aid tent
    b.conduit((33, 16), (43, 16), (43, 14))               # along behind the south line to the south-east pillbox

    def lay(kind, cells, stuff=None):
        cells = [c for c in cells if c not in b.conduits and c not in b.occ]
        if kind == "Sandbags":
            b.sandbags(cells)
        else:
            b.barricade(cells, stuff)

    # ---- pillboxes at the corners ------------------------------------------
    pillbox(b, (18, 10, 23, 15), [(18, 12), (18, 13), (20, 10), (21, 10)], (23, 13))
    pillbox(b, (18, 41, 23, 46), [(18, 43), (18, 44), (20, 46), (21, 46)], (23, 43))
    pillbox(b, (44, 10, 49, 15), [(46, 10), (47, 10), (49, 12), (49, 13)], (44, 13))
    b.items("Gun_BoltActionRifle", [(21, 14)])
    b.item("Weapon_GrenadeFrag", 20, 14)
    b.item("Gun_LMG", 46, 14)
    for x, z in ((22, 14), (22, 45), (45, 14)):
        b.put("StandingLamp", x, z, power_on=True)

    # ---- command bunker ----------------------------------------------------
    b.room((30, 24, 38, 31), G, CONCRETE, doors=[(34, 31), (30, 27)], door_stuff=STEEL)
    b.put("CommsConsole", 32, 29)
    b.put("DiningChair", 32, 28, stuff=STEEL)
    b.put("Table1x2c", 36, 28, stuff=STEEL)
    b.put("DiningChair", 37, 28, stuff=STEEL, rot="west")
    b.items("Gun_AssaultRifle", [(36, 25), (37, 25)])
    b.item("Weapon_GrenadeFrag", 37, 26)
    b.item("Apparel_ArmorRecon", 31, 25)
    b.item("Apparel_SimpleHelmet", 32, 25, stuff=STEEL)
    b.put("Shelf", 33, 25, stuff=STEEL)
    b.put("StandingLamp", 37, 30, power_on=True)

    # ---- generator pit, ammunition dump ------------------------------------
    b.generator(41, 27)
    b.generator(43, 27)
    b.put("Battery", 41, 29, rot="east")
    lay("Sandbags", [c for c in outline((40, 25, 45, 30)) if c != (42, 25)])
    lay("Sandbags", [c for c in outline((40, 34, 45, 38)) if c not in ((40, 36),)])
    b.items("Shell_HighExplosive", [(42, 36), (43, 36), (42, 35), (43, 35)])
    b.item("Chemfuel", 44, 36)

    # ---- aid tent and bunk tent --------------------------------------------
    b.room((28, 34, 35, 39), WOOD, STERILE, doors=[(31, 34)])
    for x in (29, 31, 33):
        b.put("HospitalBed", x, 37, stuff=STEEL)
    b.items("MedicineIndustrial", [(34, 35), (34, 36)])
    b.item("MedicineHerbal", 29, 35)
    b.put("StandingLamp", 30, 35, power_on=True)
    b.room((28, 41, 35, 45), WOOD, PLANK, doors=[(31, 41)])
    for x in (29, 31, 33):
        b.put("Bed", x, 43, stuff=WOOD)
    b.put("Bed", 34, 42, stuff=WOOD)
    b.put("StandingLamp", 29, 42, power_on=True)

    # ---- lamps on the two roads where they pass the second line, and in the yard ----
    for x, z in ((26, 23), (26, 27), (31, 17), (35, 17), (39, 30)):
        b.put("StandingLamp", x, z, power_on=True)

    # ---- gun nests ---------------------------------------------------------
    for x, z in ((23, 21), (23, 30), (29, 15), (37, 15)):
        b.turret(x, z)

    # ---- the firing line: a zigzag of sandbags, gapped at the two roads -----
    west = [(20 if (z // 4) % 2 == 0 else 21, z) for z in range(17, 41) if z not in (19, 23, 24, 25, 26, 27, 33)]
    south = [(x, 12 if (x // 4) % 2 == 0 else 13) for x in range(25, 43) if x not in (26, 31, 32, 33, 34, 35, 41)]
    lay("Sandbags", west + south)
    # ---- the second line ---------------------------------------------------
    lay("Sandbags", [(27, z) for z in range(18, 35) if z not in (24, 25, 26, 30)])
    lay("Sandbags", [(x, 18) for x in range(28, 43) if x not in (32, 33, 34, 38)])
    # ---- wire: two belts of steel obstacles with lanes through them ---------
    lay("Barricade", [(14, z) for z in range(9, 44) if z % 3 and z not in (23, 24, 25, 26, 27)], STEEL)
    lay("Barricade", [(x, 7) for x in range(15, 51) if x % 3 and x not in (31, 32, 33, 34, 35)], STEEL)
    lay("Barricade", [(9, z) for z in range(12, 40) if z % 4 == 1], STEEL)
    lay("Barricade", [(x, 4) for x in range(18, 48) if x % 4 == 2 and x not in (34,)], STEEL)
    lay("Barricade", [(29, 21), (37, 21), (25, 28), (39, 32)], G)   # odd crates inside the lines

    # ---- the far ground: the last trees and the rubble ----------------------
    b.trees([(2, 3), (4, 8), (1, 13), (5, 19), (3, 31), (1, 37), (4, 44), (10, 46), (8, 2), (15, 1), (22, 2),
             (40, 1), (48, 2), (52, 6), (53, 30), (51, 40), (38, 46), (46, 44), (12, 22), (6, 28)])
    b.chunks([(11, 14), (7, 36), (17, 5), (44, 5), (12, 40), (50, 18), (27, 9), (38, 9), (16, 20)])

    b.zones(
        defender_cells=[(22, 22), (22, 29), (21, 18), (21, 34), (30, 14), (36, 14), (27, 13), (40, 13),
                        (34, 32), (29, 27), (39, 23), (33, 20)],
        attacker_edges=["west", "south"],
        colony_center=(33, 23))
    return b


def trace(points):
    """The cells of a polyline, one for each step along the longer axis of each leg."""
    cells = []
    for (x0, z0), (x1, z1) in zip(points, points[1:]):
        steps = max(abs(x1 - x0), abs(z1 - z0))
        cells += [(x0 + round((x1 - x0) * i / steps), z0 + round((z1 - z0) * i / steps)) for i in range(steps)]
    return cells + [points[-1]]


def trench(b, *legs):
    """Trenches along runs of straight legs: floors trodden to gravel, sandbags along both sides, every leg's ends open."""
    floor = {c for leg in legs for (x0, z0), (x1, z1) in zip(leg, leg[1:]) for c in line(x0, z0, x1, z1)}
    bank = {(x + dx, z + dz) for x, z in floor for dx in (-1, 0, 1) for dz in (-1, 0, 1)} - floor
    for leg in legs:
        for (x, z), (nx, nz) in ((leg[0], leg[1]), (leg[-1], leg[-2])):
            sx, sz = (x > nx) - (x < nx), (z > nz) - (z < nz)
            bank -= {(x + sx + sz * k, z + sz + sx * k) for k in (-1, 0, 1)}
    b.ground(sorted(c for c in floor if c not in b.terrain), "Gravel")
    b.sandbags(sorted(c for c in bank if b.inside(c) and c not in b.occ and c not in b.conduits and c not in b.terrain))


def ground(b, wilds):
    # ---- roads -------------------------------------------------------------
    b.fill((0, 50, 29, 52), "Gravel")                     # the west road, out to the edge
    b.fill((62, 0, 64, 25), "Gravel")                     # the south road
    b.fill((86, 30, 119, 32), "Gravel")                   # the supply road from the rear
    b.ground(wilds.band([(87, 31), (77, 25), (65, 22)], 3.0), "Gravel")      # its spur to the south road
    b.fill((103, 51, 104, 80), "Gravel")                  # the track north past the mortars to the dump
    b.ground(wilds.band([(21, 13), (34, 14), (48, 12), (61, 11)], 1.7), "Gravel")   # the old farm track
    b.ground(wilds.band([(50, 81), (53, 77), (55, 74)], 1.6), "Gravel")             # the casualty path

    # ---- rock: the knoll over the post, the broken ridge in the north-west ----
    b.rock(wilds.blob(16, 60, 7, 4.5, rough=0.3), roof=None)
    ridge = wilds.blob(11, 90, 8, 4.5, rough=0.35) + wilds.blob(23, 95, 6, 3.5) + wilds.blob(34, 97, 4, 2.5)
    b.rock([c for c in ridge if c[0] >= 3], roof=None)

    # ---- water: the farm pond ----------------------------------------------
    b.ground(wilds.blob(5, 15, 2.6, 2.0), "WaterShallow")
    wilds.fill_pockets()


def outpost(b):
    """The observation post on the west road: a bunker cut into the knoll, a turret pit across the road."""
    b.carve(rect_iter((10, 52, 26, 57)))
    pillbox(b, (13, 53, 20, 58), [(13, 55), (13, 56), (15, 53), (16, 53)], (20, 55))
    b.put("CommsConsole", 18, 56)
    b.put("DiningChair", 18, 55, stuff=STEEL)
    b.put("Bed", 14, 56, stuff=WOOD)
    b.put("ShelfSmall", 15, 57, stuff=STEEL)
    b.item("Gun_SniperRifle", 16, 57)
    b.item("Apparel_ArmorRecon", 17, 54)
    b.item("MedicineHerbal", 19, 54)
    b.put("StandingLamp", 18, 54, power_on=True)

    # ---- the generator between them, dug in behind sandbags ------------------
    b.sandbags([c for c in outline((22, 53, 25, 56)) if c != (23, 53)])
    b.generator(23, 54)
    b.items("WoodLog", [(26, 54), (26, 55)])

    # ---- the turret pit, open to the rear, and the trench back to the wire ----
    b.sandbags([c for c in outline((12, 44, 16, 48)) if c not in ((16, 45), (16, 46), (16, 47))])
    b.turret(14, 46)
    b.put("StandingLamp", 13, 47, power_on=True)
    b.conduit((23, 53), (23, 47), (17, 47))              # the feed to the turret, over the road
    trench(b, [(17, 47), (27, 47)])
    fence(b, [(9, 43), (9, 44), (8, 47), (8, 48), (8, 55), (8, 56), (9, 59), (9, 60)], stuff=STEEL)   # wire in front


def wire(b):
    """The outer belt of wire, gapped where roads and trenches pass; the listening posts beyond it; an old line."""
    def lane(cell):
        return any(b.terrain.get((cell[0] + dx, cell[1] + dz)) == "Gravel" for dx in (-1, 0, 1) for dz in (-1, 0, 1))

    fence(b, [c for i, c in enumerate(trace(BELT)) if i % 3 and not lane(c)], stuff=STEEL)
    for (x, z), back in (((13, 80), (14, 80)), ((47, 7), (47, 8)), ((90, 8), (90, 9))):   # unlit, as listening posts are
        b.sandbags([c for c in outline((x - 1, z - 1, x + 1, z + 1)) if c != back])
    # ---- the line the firebase replaced, overrun and left: broken sandbags across the south road ----
    old = [c for c in trace([(67, 9), (72, 10), (77, 9), (84, 11)]) if chance(SEED + 4, *c) > 0.3]
    b.sandbags([c for c in old if c not in b.occ and c not in b.terrain])
    b.chunks([(70, 12), (75, 8), (80, 12), (68, 7)])


def farmhouse(b):
    """The ruined farmhouse in no man's land, held as a forward strongpoint."""
    # ---- the house: its west end holed and open to the sky, its east end roofed and lived in ----
    holes = [(11, 12), (11, 13), (13, 16), (14, 9)]
    b.wall([c for c in outline((11, 9, 20, 16)) if c not in holes], G)
    b.wall(line(16, 9, 16, 16), G)
    b.fill((12, 10, 19, 15), PLANK)
    b.roof(rect_iter((16, 9, 20, 16)))
    b.door(20, 13, WOOD)
    b.door(16, 12, WOOD)
    for cell, hp in (((11, 10), 0.4), ((12, 16), 0.5), ((15, 9), 0.6), ((11, 15), 0.45), ((14, 16), 0.7)):
        b.put("Wall", *cell, stuff=G, replace=True, hp_ratio=hp)
    b.sandbags([(11, 12), (11, 13), (13, 16)])
    b.chunks([(14, 9), (13, 11), (14, 14), (12, 15)])
    b.put("Bed", 17, 14, stuff=WOOD)
    b.put("Table1x2c", 19, 10, stuff=WOOD)
    b.put("DiningChair", 18, 10, stuff=WOOD, rot="east")
    b.put("ShelfSmall", 19, 15, stuff=WOOD)
    b.item("Gun_LMG", 18, 15)
    b.item("Gun_BoltActionRifle", 17, 13)
    b.items("Weapon_GrenadeFrag", [(19, 14)])
    b.item("MedicineIndustrial", 18, 12)
    # ---- the strongpoint's own generator in the lee of the house, a lamp inside and one by the door ----
    b.generator(21, 10)
    b.put("StandingLamp", 17, 10, power_on=True)
    b.put("StandingLamp", 21, 15, power_on=True)

    # ---- the barn: a shell of broken plank walls --------------------------------
    gone = {(22, 5), (22, 6), (25, 9), (26, 9), (27, 9), (29, 4), (29, 5), (24, 3), (28, 3)}
    for i, cell in enumerate(c for c in outline((22, 3, 29, 9)) if c not in gone):
        b.put("Wall", *cell, stuff=WOOD, faction="neutral", hp_ratio=(0.5, 0.8, 0.35, 0.65)[i % 4])
    b.barricade([(25, 5), (25, 6), (27, 5), (27, 6)], WOOD)
    b.items("WoodLog", [(23, 7), (24, 7), (23, 8)])
    b.chunks([(26, 4), (28, 7)])

    # ---- the yard walls, the fields, the orchard, the trench back to the wire ----
    fence(b, line(9, 18, 22, 18), gaps=[(13, 18), (14, 18), (19, 18)], stuff=G)
    fence(b, line(9, 3, 9, 17), gaps=[(9, 9), (9, 10), (9, 14)], stuff=G)
    field(b, (3, 23, 12, 32))
    b.fill((15, 23, 23, 32), "SoilRich")
    b.crops([(x, z) for x, z in rect_iter((15, 23, 23, 32)) if z % 2 == 1 and chance(SEED, x, z) < 0.4])
    b.trees([(x, z) for x in (33, 36, 39, 42) for z in (4, 7, 10) if chance(SEED + 1, x, z) < 0.6])
    trench(b, [(21, 17), (24, 17), (24, 20), (29, 20), (29, 23), (35, 23)])


def pit(b, x, z, way_in):
    """A mortar pit: sandbags round the mortar and the crew's row south of it, open at the way in."""
    b.sandbags([c for c in outline((x - 1, z - 2, x + 2, z + 2)) if c != way_in])
    b.mortar(x, z)


def mortars(b):
    """The mortar battery inside the lines on the east side, the trench back to the ammunition bunker, the fire direction post."""
    # ---- three pits round a ready-use magazine, lit and wired from the firebase's generator pit ----
    pit(b, 80, 51, (82, 50))
    pit(b, 78, 64, (80, 63))
    pit(b, 86, 58, (85, 57))
    b.room((79, 57, 83, 61), G, CONCRETE, doors=[(83, 59)], door_stuff=STEEL)
    b.items("Shell_HighExplosive", [(80, 58), (80, 59), (80, 60), (81, 58), (81, 60), (82, 58), (82, 60)])
    for x, z in ((78, 52), (81, 64), (89, 56)):
        b.put("StandingLamp", x, z, power_on=True)
    b.conduit((72, 50), (77, 50), (77, 61), (76, 61), (76, 68), (75, 68))   # on to the armory
    b.conduit((77, 55), (84, 55))
    trench(b, [(85, 61), (102, 61)], [(100, 62), (100, 71), (102, 71)])

    b.room((107, 57, 113, 65), G, CONCRETE, doors=[(107, 61)], door_stuff=STEEL)
    for z in (58, 60, 62, 64):
        b.put("Shelf", 111, z, stuff=STEEL)
    b.items("Shell_HighExplosive", [(108, 58), (109, 58), (108, 64), (109, 64), (109, 59), (109, 63)])
    b.item("Weapon_GrenadeFrag", 112, 61)
    b.put("StandingLamp", 110, 64, power_on=True)

    b.room((107, 68, 113, 74), WOOD, PLANK, doors=[(107, 71)])
    b.put("Table2x2c", 109, 69, stuff=WOOD)
    b.put("DiningChair", 111, 69, stuff=WOOD, rot="west")
    b.put("DiningChair", 110, 71, stuff=WOOD, rot="south")
    b.put("CommsConsole", 111, 72)
    b.put("DiningChair", 112, 71, stuff=WOOD)
    b.put("StandingLamp", 112, 69, power_on=True)
    b.item("Gun_Autopistol", 108, 73)


def armory(b):
    """The armory, built inside the lines in the firebase's north-east corner: racks along the walls, outfit stands, a lane from the door."""
    b.room((67, 65, 75, 71), G, CONCRETE, doors=[(68, 65)], door_stuff=STEEL)
    for x, z in ((69, 70), (72, 70), (71, 66)):
        b.put("Shelf", x, z, stuff=STEEL)
    for name, x, z in (("Gun_AssaultRifle", 69, 69), ("Gun_AssaultRifle", 70, 69), ("Gun_LMG", 71, 69),
                       ("Gun_BoltActionRifle", 72, 69), ("Gun_PumpShotgun", 73, 69), ("Gun_HeavySMG", 71, 70),
                       ("Weapon_GrenadeFrag", 70, 67), ("Weapon_GrenadeMolotov", 73, 67), ("MedicineIndustrial", 69, 67)):
        b.item(name, x, z)
    b.item("MeleeWeapon_Knife", 71, 67, stuff=STEEL)
    b.item("MeleeWeapon_Gladius", 72, 67, stuff=STEEL)
    b.items("Apparel_ArmorRecon", [(74, 66), (74, 67), (74, 69)])
    b.items("Apparel_SimpleHelmet", [(68, 69), (68, 70), (73, 66)], stuff=STEEL)
    b.item("Apparel_SmokepopBelt", 69, 66)
    b.put("StandingLamp", 74, 70, power_on=True)


def landing(b):
    """The landing pad north of the firebase, its control hut, and the supply dump beside it."""
    b.fill((64, 82, 76, 94), CONCRETE)
    b.fill((67, 85, 67, 91), STERILE)                     # the H
    b.fill((73, 85, 73, 91), STERILE)
    b.fill((68, 88, 72, 88), STERILE)
    b.fill((58, 85, 63, 87), "Gravel")                    # to the hospital door
    b.fill((78, 81, 85, 82), "Gravel")                    # to the dump's west gate
    for x, z in ((63, 81), (77, 81), (63, 95), (77, 95)):
        b.put("StandingLamp", x, z, power_on=True)

    b.room((79, 84, 83, 89), STEEL, METAL, doors=[(79, 86)])
    b.put("Table1x2c", 82, 85, stuff=STEEL)
    b.put("DiningChair", 81, 85, stuff=STEEL, rot="east")
    b.put("ShelfSmall", 82, 88, stuff=STEEL)
    b.item("Apparel_ArmorRecon", 80, 88)
    b.put("StandingLamp", 80, 85, power_on=True)

    # ---- the supply dump: a fenced apron of crate stacks, a shed, a sandbagged fuel and shell store ----
    b.fill((86, 81, 105, 94), "Gravel")
    for x in (87, 90):
        for z in (82, 85):
            b.barricade(rect_iter((x, z, x + 1, z + 1)), STEEL if (x + z) % 2 else WOOD)
    b.items("Steel", [(94, 82), (95, 82), (96, 82), (97, 82)])
    b.items("WoodLog", [(94, 84), (95, 84), (96, 84)])
    b.items("ComponentIndustrial", [(94, 86), (95, 86)])
    b.room((95, 89, 104, 94), STEEL, CONCRETE, doors=[(99, 89)])
    for x in (96, 100):
        b.put("Shelf", x, 93, stuff=STEEL)
    b.items("Steel", [(96, 91), (97, 91), (96, 90)])
    b.items("ComponentIndustrial", [(102, 91), (103, 91)])
    b.items("MedicineIndustrial", [(103, 93), (102, 93)])
    b.put("StandingLamp", 103, 90, power_on=True)
    b.sandbags([c for c in outline((86, 89, 92, 94)) if c not in ((92, 91), (92, 92))])
    b.items("Chemfuel", [(87, 90), (88, 90), (87, 92), (88, 92), (89, 92)])
    b.items("Shell_HighExplosive", [(90, 90), (91, 90), (90, 93), (91, 93)])
    fence(b, outline((85, 80, 106, 95)), gaps=[(103, 80), (104, 80), (85, 81), (85, 82)], stuff=STEEL)
    for x, z in ((102, 79), (105, 79), (84, 80), (84, 83)):   # both sides of the two gates
        b.put("StandingLamp", x, z, power_on=True)


def hospital(b):
    """The field hospital beside the pad: a ward and a theatre under one roof, a triage bay behind sandbags."""
    b.room((44, 82, 57, 90), WOOD, STERILE, doors=[(50, 82), (57, 86)])
    b.wall(line(53, 82, 53, 90), WOOD)
    b.door(53, 87, WOOD)
    for x in (45, 47, 49, 51):
        b.put("HospitalBed", x, 88, stuff=STEEL)
    b.put("VitalsMonitor", 46, 89, power_on=True)
    b.put("VitalsMonitor", 50, 89, power_on=True)
    b.put("ShelfSmall", 52, 83, stuff=STEEL)
    b.items("MedicineIndustrial", [(45, 83), (46, 83)])
    b.item("MedicineHerbal", 47, 83)
    b.put("StandingLamp", 45, 85, power_on=True)
    b.put("HospitalBed", 55, 88, stuff=STEEL)            # the operating table
    b.put("VitalsMonitor", 56, 89, power_on=True)
    b.put("ShelfSmall", 56, 83, stuff=STEEL)
    b.items("MedicineIndustrial", [(54, 83), (55, 83)])
    b.put("StandingLamp", 54, 85, power_on=True)
    b.sandbags([(46, 80), (47, 80), (48, 80), (52, 80), (53, 80), (54, 80), (46, 79), (54, 79)])


def motor_pool(b):
    """The motor pool and the fuel point on the supply road, and the generator hut that feeds the rear."""
    b.fill((86, 35, 104, 50), "Gravel")                   # the vehicle park
    b.fill((92, 33, 96, 34), "Gravel")                    # its gate off the road
    # ---- the vehicle shed: three bays, open to the park ----------------------
    b.wall(line(87, 43, 87, 50) + line(88, 50, 101, 50) + line(101, 43, 101, 49), STEEL)
    b.wall(line(92, 46, 92, 49) + line(96, 46, 96, 49), STEEL)
    b.roof(rect_iter((87, 43, 101, 50)))
    b.items("Steel", [(89, 48), (90, 48), (88, 49)])
    b.items("ComponentIndustrial", [(91, 49), (91, 48)])
    b.items("Chemfuel", [(93, 49), (94, 49), (95, 49)])
    b.barricade(rect_iter((97, 48, 98, 49)), STEEL)
    b.items("WoodLog", [(100, 49), (100, 48)])
    b.put("StandingLamp", 93, 48, power_on=True)
    # ---- crates waiting to go up to the line --------------------------------------------
    for x in (88, 91):
        b.barricade(rect_iter((x, 36, x + 1, 38)), WOOD)
    b.items("Steel", [(95, 37), (96, 37)])

    b.room((106, 36, 116, 46), STEEL, CONCRETE, doors=[(106, 41), (111, 36)], door_stuff=STEEL)
    b.put("TableMachining", 109, 45, power_on=True)
    b.put("ElectricSmithy", 113, 45, power_on=True)
    b.put("DiningChair", 109, 44, stuff=STEEL)
    for z in (38, 40):
        b.put("Shelf", 114, z, stuff=STEEL)
    b.items("Steel", [(107, 37), (108, 37), (107, 38)])
    b.items("ComponentIndustrial", [(113, 37), (113, 38)])
    b.put("StandingLamp", 111, 39, power_on=True)
    b.item("Gun_HeavySMG", 115, 43)

    # ---- the fuel point: drums behind a sandbag berm ---------------------------------
    b.sandbags([c for c in outline((91, 20, 102, 28)) if c not in ((96, 28), (97, 28))])
    b.items("Chemfuel", [(x, z) for z in (21, 23, 25) for x in range(92, 102) if x not in (96, 97)])

    # ---- the generator hut ---------------------------------------------------------------
    b.room((105, 22, 112, 28), STEEL, CONCRETE, doors=[(108, 28)], door_stuff=STEEL)
    b.generator(106, 25, "ChemfuelPoweredGenerator")
    b.generator(109, 25, "ChemfuelPoweredGenerator")
    b.put("Battery", 111, 25)
    b.items("Chemfuel", [(106, 23), (107, 23)])
    b.put("StandingLamp", 111, 27, power_on=True)


def feed(b):
    """The generator hut's one long run: over the supply road, up the track, along behind the pad to the hospital."""
    b.conduit((106, 24), (111, 24), hidden=True)          # the hut's bus
    b.conduit((108, 25), (108, 28), hidden=True)
    b.conduit((108, 29), (108, 33), (105, 33), (105, 78), (58, 78), (58, 86))
    b.conduit((57, 86), (45, 86), hidden=True)            # along the ward
    b.conduit((106, 41), (112, 41), hidden=True)          # the motor pool's workshop
    b.conduit((104, 47), (101, 47))
    b.conduit((100, 47), (95, 47), hidden=True)           # the vehicle shed's lamp
    b.conduit((106, 71), (107, 71))
    b.conduit((108, 71), (109, 71), hidden=True)          # the fire direction post
    b.conduit((104, 79), (104, 89))                       # through the dump's gate to its shed
    b.conduit((70, 79), (70, 82), (64, 82), (64, 94), (76, 94), (76, 82), (70, 82), hidden=True)   # the pad lights


def country(b, wilds):
    land = Country(b, wilds, open=[(24, 16, 90, 79), (7, 40, 27, 64)])   # the firebase and the post keep their fields of fire
    # ---- shell holes over no man's land, and a few behind the lines ----
    front = [c for rect in ((3, 3, 29, 96), (29, 3, 116, 17)) for c in land.bare(rect, 1)]
    rear = [c for rect in ((86, 19, 116, 96), (29, 75, 84, 96)) for c in land.bare(rect, 1)]
    for cx, cz in wilds.scatter(front, 0.005) + wilds.scatter(rear, 0.0012):
        r = 1.2 + 1.2 * chance(SEED + 2, cx, cz)
        hole = wilds.blob(cx, cz, r, r * (0.7 + 0.3 * chance(SEED + 3, cx, cz)), rough=0.35)
        b.ground(wilds.bare(hole, 1), "WaterShallow")
    land.woods((1, 58, 46, 98), 0.13, 0.8)                # the shattered wood west of the road
    land.woods((1, 1, 30, 40), 0.05, 0.6)
    land.woods((97, 1, 118, 24), 0.2, 0.9)                # the copse behind the fuel point
    land.woods((110, 48, 118, 98), 0.24, 0.9)             # the wood behind the ammunition bunker
    land.woods((91, 51, 109, 77), 0.1, 0.8)               # thinning out towards the battery
    land.woods((1, 1, 118, 98), 0.01, 0.0)                # loose trees everywhere else
    land.stones((1, 1, 29, 98), 0.045)                    # the broken ground in front
    land.stones((29, 1, 118, 18), 0.03)
    for rect in AROUND:
        land.stones(rect, 0.005)


def build():
    base = core()
    b = Builder("firebase_kestrel", W, H)
    b.zones(
        defender_cells=[(x + OX, z + OZ) for x, z in base.defender_cells] + [(14, 55), (13, 45)],
        attacker_edges=base.attacker_edges,
        colony_center=(base.colony_center[0] + OX, base.colony_center[1] + OZ))
    wilds = Wilds(b, SEED)
    ground(b, wilds)
    b.stamp(base, OX, OZ)
    outpost(b)
    wire(b)
    farmhouse(b)
    mortars(b)
    armory(b)
    landing(b)
    hospital(b)
    motor_pool(b)
    feed(b)
    country(b, wilds)
    wilds.landscape(("Plant_TreeCypress", "Plant_TreeOak"), "Mud", [
        ("GrasslandSoil", 16, [(3, 73), (19, 82), (48, 78), (61, 93)]),
        ("Mud", 5, [(37, 22), (44, 35), (41, 54), (49, 70), (45, 83)]),
        ("PackedDirt", 3, [(11, 23), (34, 39), (45, 51), (54, 53)]),
    ])
    return b
