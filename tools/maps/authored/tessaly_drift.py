"""Tessaly Drift: a freighter at its berth on a transfer station, boarded from the outer dock.

The ship lies bow-west along a pier: bridge, crew deck, cargo hold, engineering. Three ways
aboard. The boarding tube from the pier ends at a vac barrier in the hold's belly. The stern
hatch is five cells from the old dock platform but it is an autodoor. The dorsal hatch over the
crew deck is reached along the north catwalk.

The station is square-built round the berth. Under the pier runs the south arm, flat-sided
modules in a row joined by short tubes: a collar lock with a tug moored below it, the customs
hall, whose barrier faces the boarding tube across the pier, and the plant at the arm's end, with
the fuel boom and its four tanks hanging below it. North of the ship a gangway climbs from the
catwalk to the habitat, one long block cut by bulkheads: the mess, the dock master's lobby with
the habitat's plant, and the crew quarters with their sick bay. East of the berth platform, across
a slot of void bridged on the lines of the pier, the stern and the catwalk, lies the cargo yard:
blocks of container stacks in lanes on open deck, with the tally office in it. Beyond the yard
the outer dock runs along the east edge, a lighter moored at its south end.

Boarders land on the outer dock and cross to the yard by three gangways. The main aisle runs
straight at the ship's stern past the tally office, a guard post 25 cells in with two posts, a
barrier and a sandbagged turret; along the arm, a truss runs west from the dock under the yard to
the plant's barrier. The habitat gangway and the customs barrier are the other ways into the
station.

Power: the ship keeps its own three generators. The arm's plant feeds the customs hall, the lock
and the tug through hidden runs; the habitat has three generators in its lobby; the tally office
has one of its own. A generator on the quay lights the dock, the yard, the truss, the platform and
the lighter through feeds in the open.

The armory is the ship's cargo hold: rifles, a shotgun, an LMG, grenades and two sets of recon
armor on the floor by its shelves. Every room has its lamp.
"""
from tools.maps.authored.builder import DECK, Builder, line, rect_iter
from tools.maps.authored.wilds import chance

STEEL = "Steel"
W, H = 104, 80
OX, OZ = 6, 30                                            # where the berth's own map sits in the large one
SEED = 7213


def core():
    """The freighter at its berth, as a map of its own."""
    b = Builder("tessaly_drift", 50, 34, in_vacuum=True)

    # ---- the berth: platform, pier, catwalks, boarding tube ----------------
    b.fill((44, 6, 49, 27), DECK)
    b.fill((6, 8, 43, 10), DECK)
    b.fill((10, 25, 43, 26), DECK)
    b.fill((25, 11, 27, 12), DECK)
    b.fill((40, 17, 43, 19), DECK)
    b.fill((15, 24, 17, 24), DECK)

    # ---- the ship, bow to stern ----------------------------------------------
    b.pressurise(rect_iter((6, 16, 11, 20)))                  # bridge
    b.pressurise(rect_iter((13, 14, 19, 22)))                 # crew deck
    b.pressurise(rect_iter((21, 14, 31, 22)))                 # cargo hold
    b.pressurise(rect_iter((33, 15, 38, 21)))                 # engineering
    b.fill((6, 16, 11, 20), "SilverTile")
    b.fill((13, 14, 19, 22), "TileSandstone")
    b.fill((21, 14, 31, 22), "FineTileSlate")
    b.ground(line(26, 14, 26, 22), "GoldTile")
    for x in (12, 20, 32):
        b.door(x, 18, STEEL, "Autodoor", power_on=True)
    b.barrier(26, 13)                                         # the boarding tube
    b.door(39, 18, STEEL, "Autodoor", power_on=True)          # stern hatch
    b.door(16, 23, STEEL, "Autodoor", power_on=True)          # dorsal hatch

    # ---- bridge --------------------------------------------------------------
    b.put("CommsConsole", 7, 19)
    b.put("DiningChair", 8, 18, stuff=STEEL, rot="west")
    b.put("Table1x2c", 6, 16, stuff=STEEL)
    b.pump(11, 16)
    b.item("Gun_Autopistol", 7, 16)

    # ---- crew deck -----------------------------------------------------------
    for x in (13, 14, 18, 19):
        b.put("Bed", x, 21, stuff=STEEL)
    b.put("Table2x2c", 15, 15, stuff=STEEL)
    b.put("DiningChair", 14, 15, stuff=STEEL, rot="east")
    b.put("DiningChair", 17, 16, stuff=STEEL, rot="west")
    b.put("HospitalBed", 13, 14, stuff=STEEL)
    b.items("MedicineIndustrial", [(14, 14), (13, 16)])
    b.pump(19, 14)
    b.items("Apparel_Vacsuit", [(18, 14)])
    b.items("Apparel_VacsuitHelmet", [(18, 15)])

    # ---- cargo hold, the ship's armory ----------------------------------------
    for x in (22, 29):
        b.put("Shelf", x, 22, stuff=STEEL)
        b.put("Shelf", x, 14, stuff=STEEL)
    b.barricade([(24, 16), (25, 16), (28, 16), (24, 20), (27, 20), (28, 20), (23, 18), (29, 18)], STEEL)
    b.turret(26, 19)
    b.pump(31, 22)
    b.items("Steel", [(22, 20), (22, 21), (23, 21)])
    b.items("ComponentIndustrial", [(30, 20), (30, 21)])
    b.items("Chemfuel", [(30, 15), (31, 15)])
    b.items("Gun_AssaultRifle", [(22, 16), (23, 16)])
    b.item("Gun_LMG", 22, 15)
    b.item("Weapon_GrenadeFrag", 23, 15)
    b.item("Gun_PumpShotgun", 21, 15)
    b.items("Apparel_ArmorRecon", [(21, 20), (21, 21)])     # against the hull, for the outfit stands

    # ---- engineering ---------------------------------------------------------
    b.generator(34, 15, "ChemfuelPoweredGenerator")
    b.generator(34, 20, "ChemfuelPoweredGenerator")
    b.put("Battery", 37, 15)
    b.put("Battery", 38, 15)
    b.pump(38, 21)
    b.items("Chemfuel", [(37, 20), (37, 21)])

    # ---- the pier and the platform -------------------------------------------
    b.generator(31, 8, "ChemfuelPoweredGenerator")
    b.turret(22, 10)
    b.barricade([(9, 9), (14, 8), (15, 10), (19, 9), (34, 10), (37, 8), (38, 9), (41, 10)], STEEL)
    b.barricade([(45, 9), (46, 13), (45, 17), (47, 21), (46, 24), (42, 18)], STEEL)
    b.barricade([(20, 25), (28, 26), (35, 25), (12, 26)], STEEL)
    b.items("Steel", [(11, 8), (12, 8)])

    # ---- wiring: hidden through the ship, exposed up the tube -----------------
    b.wire((30, 9), (26, 10), (26, 14))
    b.wire((26, 14), (26, 18), (10, 18), hidden=True)
    b.wire((26, 18), (36, 18), (36, 16), hidden=True)
    b.wire((36, 18), (36, 20), hidden=True)
    b.wire((16, 18), (16, 22), hidden=True)

    # ---- lights: one in each room, two in the hold, one on the pier by the tube --
    for x, z in ((11, 20), (19, 16), (21, 14), (31, 21), (33, 21), (28, 10)):
        b.put("StandingLamp", x, z, power_on=True)

    b.zones(defender_cells=[(9, 18), (10, 17), (10, 19), (16, 18), (17, 19), (23, 19), (29, 19)],
            attacker_edges=["east"], colony_center=(26, 18))
    return b


def disc(cx, cz, r2):
    """The cells within a radius of a centre."""
    reach = int(r2 ** 0.5)
    return {(cx + dx, cz + dz) for dx in range(-reach, reach + 1) for dz in range(-reach, reach + 1)
            if dx * dx + dz * dz <= r2}


def lamps(b, cells):
    for x, z in cells:
        b.put("StandingLamp", x, z, power_on=True)


def stack(b, x, z, cols, rows):
    """A container stack: shelves side by side, a few deep, a shelf missing here and there."""
    for dz in range(rows):
        for dx in range(0, 2 * cols, 2):
            if chance(SEED, x + dx, z + dz) > 0.12:
                b.put("Shelf", x + dx, z + dz, stuff=STEEL)


def arm(b):
    """The south arm under the pier: the collar lock, the customs hall and the plant, joined by short tubes."""
    b.pressurise(rect_iter((13, 30, 19, 34)))             # the collar lock
    b.pressurise(rect_iter((24, 28, 38, 36)))             # the customs hall
    b.pressurise(rect_iter((43, 28, 47, 36)))             # the plant
    for x0, x1 in ((21, 22), (40, 41)):                   # the tubes between them, a door at each end
        b.pressurise(rect_iter((x0, 31, x1, 33)))
        b.door(x0 - 1, 32, STEEL, "Autodoor", power_on=True)
        b.door(x1 + 1, 32, STEEL, "Autodoor", power_on=True)
    b.barrier(32, 37)                                     # across the pier from the boarding tube
    b.barrier(48, 30)                                     # out onto the truss
    b.door(45, 27, STEEL, "Autodoor", power_on=True)      # down to the fuel boom

    # ---- the collar lock: suits for the tug's crew ---------------------------
    b.pump(13, 30)
    b.put("ShelfSmall", 13, 34, stuff=STEEL)
    b.items("Apparel_Vacsuit", [(14, 34), (15, 34)])
    b.items("Apparel_VacsuitHelmet", [(17, 34), (18, 34)])
    b.put("DiningChair", 19, 30, stuff=STEEL, rot="west")

    # ---- the customs hall: benches by the barrier, the counter, the office behind it ----
    b.barricade([(x, 33) for x in range(24, 39) if x != 32], STEEL)   # the counter, its gate on the barrier's line
    for x in (25, 26, 27, 35, 36, 37):
        b.put("DiningChair", x, 36, stuff=STEEL, rot="south")
    b.put("CommsConsole", 27, 28)
    b.put("DiningChair", 27, 30, stuff=STEEL, rot="south")
    b.turret(30, 30)
    b.put("Shelf", 34, 28, stuff=STEEL)                   # the bonded store
    b.put("Shelf", 36, 28, stuff=STEEL)
    b.items("Steel", [(34, 29), (35, 29)])
    b.item("ComponentIndustrial", 36, 29)
    b.item("Chemfuel", 37, 29)
    b.pump(38, 28)

    # ---- the plant: four generators either side of an aisle -----------------------
    for x, z in ((43, 33), (46, 33), (43, 35), (46, 35)):
        b.generator(x, z, "ChemfuelPoweredGenerator")
    b.put("Battery", 47, 28)
    b.pump(43, 28)
    b.items("Chemfuel", [(45, 36), (44, 28)])


def tug(b):
    """A tug moored under the collar lock: helm, seats for a boarding crew, its engine in the stern."""
    b.pressurise({*rect_iter((3, 22, 4, 22)), *rect_iter((5, 21, 6, 23)), *rect_iter((7, 20, 20, 24)),
                  *rect_iter((21, 19, 24, 25))})
    b.pressurise(rect_iter((15, 26, 17, 28)))             # the collar
    b.door(16, 29, STEEL, "Autodoor", power_on=True)
    b.door(16, 25, STEEL, "Autodoor", power_on=True)
    b.put("CommsConsole", 8, 23)                          # the helm
    b.put("DiningChair", 8, 22, stuff=STEEL)
    for x in (11, 14):
        for z in (20, 21, 23, 24):
            b.put("DiningChair", x, z, stuff=STEEL, rot="west")
    b.put("Shelf", 18, 20, stuff=STEEL)
    b.item("MedicineIndustrial", 17, 20)
    b.item("Apparel_Vacsuit", 19, 24)
    b.item("Apparel_VacsuitHelmet", 20, 24)
    b.put("GravEngine", 23, 22)
    b.items("Chemfuel", [(22, 19), (23, 19)])
    b.pump(24, 25)


def fuel_boom(b):
    """The fuel boom below the plant: four round tanks either side of it, the manifold at its foot."""
    b.fill((44, 10, 45, 26), DECK)
    b.fill((42, 8, 47, 9), DECK)
    b.wall(sorted(disc(40, 22, 10.5) | disc(49, 22, 10.5) | disc(40, 13, 10.5) | disc(49, 13, 10.5)), STEEL)
    b.barricade([(42, 8), (47, 8)], STEEL)
    b.items("Chemfuel", [(43, 8), (46, 9)])


def habitat(b):
    """North of the ship, up a gangway from the catwalk: one long block, mess, lobby and quarters behind bulkheads."""
    b.fill((29, 57, 31, 62), DECK)                        # the gangway up from the catwalk
    b.pressurise({*rect_iter((13, 64, 47, 71)), *rect_iter((37, 63, 47, 72))})
    for x in (24, 36):                                    # the bulkheads, a door in each
        b.wall(line(x, 64, x, 71), STEEL)
        b.door(x, 67, STEEL, "Autodoor", power_on=True)
    b.barrier(30, 63)

    # ---- the mess -------------------------------------------------------------
    for x, z in ((15, 65), (15, 69), (20, 69)):
        b.put("Table2x2c", x, z, stuff=STEEL)
        for dz in (0, 1):
            b.put("DiningChair", x - 1, z + dz, stuff=STEEL, rot="east")
            b.put("DiningChair", x + 2, z + dz, stuff=STEEL, rot="west")
    b.put("ElectricStove", 21, 64, power_on=True)
    b.put("Shelf", 22, 71, stuff=STEEL)
    b.pump(13, 64)

    # ---- the lobby: the suit locker by the barrier, the habitat's plant along the back wall ----
    for x in (26, 28, 30):
        b.generator(x, 70, "ChemfuelPoweredGenerator")
    b.items("Chemfuel", [(32, 71), (33, 71)])
    b.put("ShelfSmall", 25, 64, stuff=STEEL)
    b.item("Apparel_Vacsuit", 26, 64)
    b.item("Apparel_VacsuitHelmet", 27, 64)
    b.put("Table1x2c", 34, 64, stuff=STEEL)               # the dock master's desk
    b.put("DiningChair", 33, 65, stuff=STEEL, rot="east")
    b.pump(35, 71)

    # ---- the quarters and their sick bay -------------------------------------------
    for x in (38, 39, 41, 42, 44, 45):
        b.put("Bed", x, 71, stuff=STEEL)
    for x in (37, 38):
        b.put("Bed", x, 63, stuff=STEEL)
    b.put("Dresser", 40, 63, stuff=STEEL)
    b.put("Dresser", 46, 72, stuff=STEEL)
    b.put("HospitalBed", 47, 63, stuff=STEEL)
    b.put("VitalsMonitor", 47, 65)
    b.items("MedicineIndustrial", [(46, 63), (45, 63)])
    b.pump(47, 71)


def yard(b):
    """The cargo yard east of the platform: blocks of container stacks either side of a main aisle at the stern."""
    b.fill((58, 34, 92, 60), DECK)
    # Three loading lanes through the container stacks. Leave gaps at the intersections.
    for z in (39, 46, 55):
        b.ground(line(58, z, 92, z), "FineTileSlate")
        b.ground([(x, z + 1) for x in range(58, 93) if x % 6 < 3], "GoldTile")
    b.ground(line(81, 34, 81, 60), "SilverTile")
    for z0, z1 in ((38, 40), (44, 48), (55, 56)):         # bridges on the lines of the pier, the stern and the catwalk
        b.fill((56, z0, 57, z1), DECK)
    b.fill((74, 32, 74, 33), DECK)                        # the step down to the truss
    for x, z, cols, rows in ((59, 34, 2, 3), (64, 34, 1, 3), (59, 41, 3, 2), (85, 34, 2, 2), (90, 34, 1, 3),
                             (59, 50, 2, 3), (64, 50, 3, 3), (72, 50, 1, 3), (76, 50, 2, 3), (82, 50, 3, 3),
                             (90, 50, 1, 2), (60, 57, 3, 3), (68, 57, 2, 3), (74, 57, 3, 2), (83, 57, 2, 3),
                             (89, 58, 1, 2)):
        stack(b, x, z, cols, rows)
    b.barricade([(66, 37), (67, 37), (67, 38), (64, 44), (70, 48), (77, 44), (88, 44), (88, 48),
                 (70, 55), (71, 55), (71, 54), (85, 54), (85, 55)], STEEL)   # loose crates
    b.items("Steel", [(61, 39), (85, 38), (69, 55)])
    b.items("ComponentIndustrial", [(80, 55), (58, 59)])


def tally_office(b):
    """The tally office: the guard post on the yard, two posts behind a barrier, a sandbagged turret outside."""
    b.pressurise(rect_iter((71, 37, 77, 41)))
    b.barrier(78, 39)
    b.door(74, 36, STEEL, "Autodoor", power_on=True)      # the back door, down to the truss
    b.generator(71, 40, "ChemfuelPoweredGenerator")
    b.pump(71, 37)
    b.put("Shelf", 75, 41, stuff=STEEL)
    b.item("Gun_AssaultRifle", 74, 41)
    b.item("Weapon_GrenadeFrag", 77, 41)
    b.item("Apparel_Vacsuit", 72, 37)
    b.item("Apparel_VacsuitHelmet", 73, 37)
    b.put("StandingLamp", 77, 37, power_on=True)
    b.wire((73, 40), (73, 39), (78, 39), hidden=True)
    b.turret(81, 41)
    b.sandbags(line(80, 43, 82, 43) + line(83, 40, 83, 43))


def truss(b):
    """The arm's truss: from the outer dock west under the yard to the plant's barrier."""
    b.fill((49, 29, 95, 31), DECK)
    b.fill((60, 28, 60, 28), DECK)                        # ledges for the lamps
    b.fill((84, 28, 84, 28), DECK)
    b.barricade([(55, 30), (61, 29), (67, 31), (80, 31), (86, 29), (91, 31)], STEEL)


def outer_dock(b):
    """The outer dock along the east edge: gangways to the yard, bollards, crates, its plant, a lighter at its foot."""
    b.fill((96, 20, 103, 66), DECK)
    for z in (36, 45, 54):
        b.fill((93, z, 95, z + 2), DECK)
    b.generator(99, 22, "ChemfuelPoweredGenerator")
    b.barricade([(102, 27), (102, 35), (102, 43), (102, 51), (102, 59), (97, 33), (97, 57)], STEEL)
    for z in (30, 48, 62):
        b.put("Shelf", 100, z, stuff=STEEL)
    b.items("Steel", [(101, 31), (100, 49)])
    b.item("Chemfuel", 101, 63)

    # ---- the lighter: an open barge alongside, bow to the west, its bulwarks round a deck of stacks ----
    rects = ((80, 16, 94, 26), (78, 18, 79, 24), (76, 20, 77, 22))
    barge = {c for rect in rects for c in rect_iter(rect)}
    for rect in rects:
        b.fill(rect, DECK)
    b.wall([(x, z) for x, z in sorted(barge) if (x, z) != (94, 21)
            and any(n not in barge for n in ((x + 1, z), (x - 1, z), (x, z + 1), (x, z - 1)))], STEEL)
    b.fill((95, 21, 95, 21), DECK)
    for x in (82, 88):
        stack(b, x, 18, 2, 2)
        stack(b, x, 23, 2, 2)
    b.barricade([(92, 18), (92, 19), (86, 21)], STEEL)


def lights_and_feeds(b):
    """The station's lamps and wiring: hidden through the modules, in the open across the dock, yard and truss."""
    # the arm: hidden along its spine from the plant, down through the collar into the tug
    b.wire((44, 32), (14, 32), hidden=True)
    b.wire((46, 29), (46, 32), (44, 32), hidden=True)     # the plant's battery onto the spine
    b.wire((16, 32), (16, 22), (10, 22), hidden=True)
    b.wire((16, 22), (21, 22), hidden=True)
    lamps(b, [(19, 34), (24, 36), (38, 36), (31, 28), (43, 30), (7, 20), (17, 24), (24, 19)])
    # the habitat: hidden along its spine from the lobby's plant, and out to the barrier
    b.wire((29, 69), (29, 68), (13, 68), hidden=True)
    b.wire((29, 68), (47, 68), hidden=True)
    b.wire((30, 68), (30, 63), hidden=True)
    lamps(b, [(13, 71), (23, 64), (25, 69), (35, 65), (40, 72), (43, 63), (29, 61)])
    # the dock plant: up the quay, along the main aisle to the platform and a lane between the stacks,
    # along the truss, and out to the lighter
    b.wire((98, 23), (98, 64))
    b.wire((98, 46), (56, 46))
    b.wire((92, 46), (92, 53), (60, 53))
    b.wire((98, 30), (58, 30))
    b.wire((98, 23), (98, 21), (93, 21))
    lamps(b, [(97, 28), (97, 40), (97, 52), (97, 64), (55, 42), (55, 50), (62, 43), (73, 49), (86, 43), (90, 49),
              (66, 57), (72, 57), (81, 57), (87, 57), (63, 35), (89, 36), (60, 28), (84, 28), (93, 24)])


def build():
    berth = core()
    b = Builder("tessaly_drift", W, H, in_vacuum=True)
    b.zones(
        defender_cells=[(x + OX, z + OZ) for x, z in berth.defender_cells] + [(76, 38), (76, 40)],
        attacker_edges=berth.attacker_edges,
        colony_center=(berth.colony_center[0] + OX, berth.colony_center[1] + OZ))
    b.stamp(berth, OX, OZ)
    arm(b)
    tug(b)
    fuel_boom(b)
    habitat(b)
    yard(b)
    tally_office(b)
    truss(b)
    outer_dock(b)
    lights_and_feeds(b)
    return b
