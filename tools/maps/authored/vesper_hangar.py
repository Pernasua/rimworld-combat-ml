"""Vesper Hangar: a hangar complex, with the old square station and its open bay at its heart.

The square station is built round a hangar bay open to space. Command to the west, the habitat to
the north and engineering to the south each face the bay with a vac barrier, two gatehouses beside
the mouth open onto it through autodoors, and a catwalk under the station leads to a hatch in the
far corner.

Boarders now come down on the landing deck at the east edge, three pads long with a shuttle parked
on two of them, or at the tanker berth below it. A taxiway crosses to the apron before the hangar
mouth, where another shuttle waits for the bay. The control tower stands over the apron's north
side at the end of a long tube from the north gatehouse and holds the apron from a barrier of its
own; a gun platform covers it from the south. The tower, the gun platform and the landing deck each
have a generator out on the deck, and their feeds run in the open.

Round the station stand its wings: the barracks to the north, the workshop behind the hangar with a
grav engine down for repair and the medbay beyond it, and the fuel hall in the south-west, where the
station's plant runs beside a tank room. From the fuel hall a barrier opens onto the tank farm, tanks
on their own pads off a spine under the catwalk, and the fuel pier runs on from the farm to the
tanker berth.
"""
from tools.maps.authored.builder import DECK, Builder, line, outline, rect_iter
from tools.maps.authored.wilds import chance

STEEL = "Steel"
W, H = 100, 76
OX, OZ = 16, 22                                           # where the square station's own map sits in the large one
SEED = 4127


def core():
    """The square station round its open bay, with its dock and catwalk, as a map of its own."""
    W, H = 50, 39                                         # the station's own map
    b = Builder("vesper_hangar", W, H, in_vacuum=True)

    # ---- open deck: the bay, its mouth, the dock and the catwalk -----------
    b.fill((13, 11, 29, 27), DECK)
    b.fill((30, 16, 41, 22), DECK)
    b.fill((42, 10, 49, 28), DECK)
    b.fill((8, 1, 45, 2), DECK)
    b.fill((44, 3, 45, 9), DECK)
    b.fill((9, 3, 10, 3), DECK)
    # A recessed landing square. Threshold marks line up with the three barriers.
    b.fill((15, 13, 27, 25), "FineTileSlate")
    b.ground(outline((16, 14, 26, 24)), "SilverTile")
    b.ground([(x, z) for x in (18, 24) for z in range(16, 23)] + line(18, 19, 24, 19), "GoldTile")
    b.ground(line(13, 19, 15, 19) + line(21, 11, 21, 13) + line(21, 25, 21, 27), "GoldTile")

    # ---- seven compartments round the bay ----------------------------------
    for rect in ((7, 11, 11, 27),      # command
                 (7, 29, 11, 33),      # armory
                 (7, 5, 11, 9),        # stores
                 (13, 29, 29, 33),     # habitat
                 (13, 5, 29, 9),       # engineering
                 (31, 24, 35, 33),     # north gatehouse
                 (31, 5, 35, 14)):     # south gatehouse
        b.pressurise(rect_iter(rect))
    for x, z in ((9, 28), (12, 31), (30, 31), (9, 10), (12, 7), (30, 7),   # between compartments
                 (33, 23), (33, 15),                                       # the gatehouses onto the mouth
                 (9, 4)):                                                  # the hatch over the catwalk
        b.door(x, z, STEEL, "Autodoor", power_on=True)
    for x, z in ((12, 19), (21, 28), (21, 10)):                            # the three barriers onto the bay
        b.barrier(x, z)

    # ---- command (west range) ----------------------------------------------
    b.put("CommsConsole", 8, 25)
    b.put("DiningChair", 8, 24, stuff=STEEL)
    b.put("Table2x2c", 7, 13, stuff=STEEL)
    b.put("DiningChair", 9, 14, stuff=STEEL, rot="west")
    b.barricade([(11, 18), (11, 20)], STEEL)
    b.pump(7, 27)
    b.items("Apparel_Vacsuit", [(7, 21), (7, 22)])
    b.items("Apparel_VacsuitHelmet", [(7, 16), (7, 17)])

    # ---- armory and stores (the west corners) ------------------------------
    b.put("Shelf", 7, 33, stuff=STEEL)
    b.put("Shelf", 10, 33, stuff=STEEL)
    b.items("Gun_AssaultRifle", [(7, 31), (8, 31)])
    b.item("Gun_LMG", 7, 30)
    b.item("Gun_ChainShotgun", 8, 30)
    b.items("Apparel_ArmorRecon", [(7, 29), (11, 32)])
    b.item("Weapon_GrenadeFrag", 11, 30)
    b.put("Shelf", 7, 8, stuff=STEEL)
    b.put("Shelf", 7, 6, stuff=STEEL)
    b.items("Steel", [(10, 5), (11, 5)])
    b.items("Chemfuel", [(10, 9), (11, 9)])
    b.item("ComponentIndustrial", 11, 8)

    # ---- habitat (north range) ----------------------------------------------
    for x in (14, 15, 17, 18):
        b.put("Bed", x, 32, stuff=STEEL)
    b.put("Table2x2c", 15, 29, stuff=STEEL)
    b.put("DiningChair", 14, 29, stuff=STEEL, rot="east")
    b.put("DiningChair", 17, 30, stuff=STEEL, rot="west")
    b.put("HospitalBed", 26, 32, stuff=STEEL)
    b.put("HospitalBed", 28, 32, stuff=STEEL)
    b.put("VitalsMonitor", 27, 33)
    b.items("MedicineIndustrial", [(24, 33), (25, 33)])
    b.pump(23, 33)

    # ---- engineering (south range) -------------------------------------------
    b.generator(15, 5, "ChemfuelPoweredGenerator")
    b.generator(18, 5, "ChemfuelPoweredGenerator")
    b.put("Battery", 24, 5)
    b.put("Battery", 25, 5)
    b.pump(27, 5)
    b.put("Shelf", 26, 9, stuff=STEEL)
    b.items("Chemfuel", [(14, 9), (15, 9)])
    b.items("Steel", [(17, 9), (18, 9)])

    # ---- the gatehouses ---------------------------------------------------------
    b.put("Shelf", 31, 33, stuff=STEEL)
    b.put("Shelf", 34, 33, stuff=STEEL)
    b.barricade([(32, 28), (34, 27), (32, 26)], STEEL)
    b.items("Steel", [(35, 29), (35, 30)])
    b.item("ComponentIndustrial", 31, 28)
    b.generator(33, 9, "ChemfuelPoweredGenerator")
    b.put("Battery", 31, 11)
    b.items("Chemfuel", [(34, 5), (35, 5)])
    b.barricade([(35, 12)], STEEL)

    # ---- the bay: a parked shuttle, crates, two guns, one generator -----------
    b.wall([c for c in outline((18, 17, 24, 21)) if c not in ((21, 17), (21, 21))], STEEL)
    b.turret(14, 16)
    b.turret(14, 22)
    b.generator(24, 12, "ChemfuelPoweredGenerator")
    b.barricade([(15, 13), (16, 24), (27, 14), (27, 23), (24, 25), (22, 14), (28, 18), (28, 20), (19, 14), (19, 24)], STEEL)
    b.items("Steel", [(20, 19), (22, 19)])

    # ---- the mouth, the dock and the catwalk -----------------------------------
    b.barricade([(36, 17), (38, 21), (40, 18), (44, 13), (46, 17), (45, 22), (47, 25), (43, 26), (20, 1), (32, 2)], STEEL)

    # ---- wiring: hidden round the ranges, exposed across the bay ---------------
    b.wire((9, 19), (9, 31), (21, 31), (33, 29), (33, 25), hidden=True)
    b.wire((9, 19), (9, 7), (21, 7), (33, 7), (33, 13), hidden=True)
    b.wire((21, 7), (17, 6), hidden=True)                     # between the two generators
    b.wire((21, 7), (24, 7), hidden=True)                     # the batteries
    b.wire((33, 11), (32, 11), hidden=True)
    b.wire((23, 12), (21, 11), (21, 9))                       # the bay generator to the south barrier

    # ---- lamps and the armory's last stock, set after the wiring so its runs stay where they were
    for x, z in ((7, 5),                                      # stores
                 (7, 11), (11, 27),                           # command
                 (11, 29),                                    # armory
                 (13, 33), (29, 33),                          # habitat
                 (13, 5), (29, 9),                            # engineering
                 (35, 31), (35, 14), (31, 5),                 # the gatehouses
                 (13, 27), (29, 27), (13, 11), (29, 11)):     # the bay's four corners
        b.put("StandingLamp", x, z, power_on=True)
    b.item("Gun_HeavySMG", 8, 32)
    b.item("Weapon_GrenadeFrag", 10, 32)

    b.zones(defender_cells=[(10, 18), (10, 20), (9, 19), (20, 30), (22, 30), (20, 8), (22, 8)],
            attacker_edges=["east"], colony_center=(21, 19))
    return b


def tube(b, cells, door, opening):
    """A pressurised tube along the cells: an autodoor where it leaves one hull, open where it runs into the next."""
    b.pressurise(cells)
    b.door(door[0], door[1], STEEL, "Autodoor", power_on=True)
    b.remove(opening)


def lamps(b, cells):
    for x, z in cells:
        b.put("StandingLamp", x, z, power_on=True)


def shuttle(b, x, z):
    """A parked shuttle's hull with its nose to the west at (x, z), open at its hatch, a thruster at its tail.

    The thruster's footprint is not known here, only that the committed ship map leaves room for one cell wide
    and up to three long, so the cells north and south of it stay empty.
    """
    b.wall(line(x + 2, z + 2, x + 7, z + 2) + line(x + 2, z - 2, x + 3, z - 2) + line(x + 6, z - 2, x + 7, z - 2)
           + [(x, z), (x + 1, z + 1), (x + 1, z - 1), (x + 8, z + 1), (x + 8, z), (x + 8, z - 1)], STEEL)
    b.put("SmallThruster", x + 9, z)


def landing(b):
    """The landing deck at the east edge: three pads, a shuttle parked on two of them, the taxiway in to the apron."""
    b.fill((86, 18, W - 1, 64), DECK)
    for z0 in (21, 37, 53):
        b.ground(outline((89, z0, 97, z0 + 8)), "Concrete")       # the pads' markings
    shuttle(b, 89, 25)
    shuttle(b, 89, 57)
    b.barricade([(92, 25), (94, 57), (93, 40), (95, 42), (91, 44), (87, 30), (98, 34), (87, 52), (98, 48)], STEEL)
    b.items("Chemfuel", [(96, 31), (97, 31)])
    b.fill((80, 38, 85, 44), DECK)                                # the taxiway
    b.fill((90, 38, 96, 44), "FineTileSlate")
    b.ground(line(91, 39, 91, 43) + line(95, 39, 95, 43) + line(92, 41, 94, 41), "GoldTile")

    # ---- the deck's own generator, and lamps on its feeds -------------------------
    b.generator(88, 45, "ChemfuelPoweredGenerator")
    b.conduit((80, 44), (88, 44))
    b.conduit((90, 45), (90, 50))
    b.conduit((87, 43), (87, 33))
    lamps(b, [(80, 38), (85, 38), (91, 50), (86, 33), (86, 47)])


def apron(b):
    """The apron before the hangar mouth and the gun platform off its south side; its feed lights the old dock too."""
    b.fill((66, 28, 79, 50), DECK)
    b.fill((70, 18, 80, 25), DECK)                                # the gun platform
    b.fill((77, 26, 79, 27), DECK)                                # its steps
    shuttle(b, 67, 35)                                            # waiting for the bay
    b.wall(list(rect_iter((69, 45, 70, 47))) + list(rect_iter((73, 30, 75, 31))), STEEL)   # cargo boxes set down
    b.barricade([(68, 41), (72, 42), (77, 40), (70, 31), (67, 46), (76, 44), (78, 33)], STEEL)
    b.items("Steel", [(71, 30), (71, 31)])

    b.turret(75, 22)
    b.barricade([(73, 24), (74, 24), (76, 24), (77, 24), (73, 23), (77, 23), (73, 21), (77, 21)], STEEL)
    b.generator(79, 19, "ChemfuelPoweredGenerator")

    # ---- the tower's generator at its foot; the feeds run in the open ---------------
    b.generator(75, 48, "ChemfuelPoweredGenerator")
    b.conduit((74, 49), (72, 49), (72, 51))
    b.conduit((77, 48), (79, 48), (79, 21))
    b.conduit((78, 29), (66, 29), (66, 33))
    b.conduit((66, 34), (66, 41), (58, 41))                       # on across the old dock to the mouth
    lamps(b, [(66, 50), (78, 50), (67, 28), (78, 37), (71, 25), (80, 24),
              (58, 47), (58, 35), (53, 44), (53, 38)])          # the old dock and the hangar mouth


def tower(b):
    """The control tower: its cab over the apron's north side, at the end of a long tube from the north gatehouse."""
    cab = [(x, z) for x in range(68, 77) for z in range(52, 61) if abs(x - 72) + abs(z - 56) <= 6]
    b.pressurise(line(53, 54, 67, 54) + [(56, 55)] + cab)          # the tube, with a lamp's niche
    b.door(52, 54, STEEL, "Autodoor", power_on=True)              # out of the north gatehouse
    b.barrier(72, 51)

    b.put("CommsConsole", 72, 58)
    b.put("DiningChair", 72, 57, stuff=STEEL)
    b.barricade([(71, 52), (73, 52)], STEEL)
    b.pump(76, 56)
    b.put("Shelf", 69, 59, stuff=STEEL)
    b.item("Gun_AssaultRifle", 69, 58)
    b.item("Gun_PumpShotgun", 70, 58)
    b.items("Apparel_Vacsuit", [(73, 60), (74, 60)])
    b.wire((72, 51), (72, 56), (75, 56), hidden=True)
    b.wire((72, 54), (61, 54), hidden=True)
    lamps(b, [(68, 56), (76, 58), (56, 55)])


def barracks(b):
    """The barracks north of the habitat: bunks along the north wall, the mess below them."""
    b.pressurise(rect_iter((26, 61, 46, 70)))
    tube(b, line(37, 57, 37, 59), (37, 56), (37, 60))
    b.wire((37, 53), (37, 62), (26, 62), hidden=True)             # up the tube from the habitat's main
    b.wire((37, 62), (45, 62), hidden=True)
    b.conduit((25, 62), (25, 71), (47, 71), hidden=True)          # under the west and north hull

    for x in (27, 28, 30, 31, 33, 34, 38, 39, 41, 42, 44, 45):
        b.put("Bed", x, 69, stuff=STEEL)
    b.put("Dresser", 35, 70, stuff=STEEL)
    for tx in (31, 41):
        b.put("Table2x2c", tx, 65, stuff=STEEL)
        for dz in (0, 1):
            b.put("DiningChair", tx - 1, 65 + dz, stuff=STEEL, rot="east")
            b.put("DiningChair", tx + 2, 65 + dz, stuff=STEEL, rot="west")
    b.put("ChessTable", 36, 66, stuff=STEEL)
    b.put("DiningChair", 35, 66, stuff=STEEL, rot="east")
    b.put("DiningChair", 37, 66, stuff=STEEL, rot="west")
    b.put("ElectricStove", 44, 61, power_on=True)
    b.pump(26, 66)
    b.items("Apparel_Vacsuit", [(26, 63), (26, 64)])
    b.items("Apparel_VacsuitHelmet", [(46, 64), (46, 65)])
    lamps(b, [(26, 70), (46, 70), (36, 61)])


def workshop(b):
    """The workshop behind the hangar, with a grav engine down for repair, and the medbay beyond it."""
    b.pressurise(rect_iter((7, 36, 17, 46)))
    tube(b, line(19, 41, 21, 41), (22, 41), (18, 41))
    b.pressurise(rect_iter((7, 52, 15, 60)))
    b.fill((7, 52, 15, 60), "SterileTile")
    b.fill((7, 52, 15, 60), "SterileTile")
    tube(b, line(12, 48, 12, 50), (12, 47), (12, 51))
    b.wire((26, 41), (18, 41), hidden=True)                       # in from the command range's main
    b.conduit((18, 40), (18, 35), (6, 35), (6, 47), (12, 47), hidden=True)   # under the workshop's hull
    b.wire((12, 47), (12, 51), hidden=True)
    b.conduit((11, 51), (6, 51), (6, 61), (16, 61), hidden=True)  # and the medbay's

    b.put("TableMachining", 9, 46, power_on=True)
    b.put("ElectricSmithy", 14, 46, power_on=True)
    b.put("GravEngine", 12, 39)
    b.put("Shelf", 8, 36, stuff=STEEL)
    b.put("Shelf", 14, 36, stuff=STEEL)
    b.items("Steel", [(8, 37), (9, 37)])
    b.items("ComponentIndustrial", [(14, 37), (15, 37)])
    b.pump(7, 42)
    lamps(b, [(7, 46), (17, 46), (7, 36), (17, 36)])

    for x in (8, 10, 12, 14):
        b.put("HospitalBed", x, 59, stuff=STEEL)
    b.put("VitalsMonitor", 9, 60, power_on=True)
    b.put("VitalsMonitor", 13, 60, power_on=True)
    b.put("Shelf", 14, 52, stuff=STEEL)
    b.items("MedicineIndustrial", [(15, 53), (14, 53), (15, 54)])
    b.pump(7, 55)
    lamps(b, [(7, 60), (15, 56)])


def fuel_hall(b):
    """The fuel hall in the south-west: the station's plant beside its tank room, a barrier onto the tank farm."""
    b.pressurise(rect_iter((5, 6, 20, 19)))
    b.wall(line(13, 6, 13, 19), STEEL)                            # the plant room and the tank room
    b.door(13, 12, STEEL, "Autodoor", power_on=True)
    b.pressurise(line(21, 29, 20, 29) + line(20, 28, 20, 21) + [(21, 28)])   # the tube up to the stores
    b.door(22, 29, STEEL, "Autodoor", power_on=True)
    b.door(20, 20, STEEL, "Autodoor", power_on=True)
    b.barrier(21, 12)

    # ---- the plant: six generators either side of one bus ------------------------------
    for x in (6, 9):
        for z in (7, 11, 15):
            b.generator(x, z, "ChemfuelPoweredGenerator")
    for x in (7, 8):
        b.put("Battery", x, 17)
    b.pump(12, 6)
    b.items("Chemfuel", [(5, 10), (5, 14), (11, 19), (12, 19)])
    b.wire((8, 7), (8, 16), hidden=True)
    b.wire((8, 13), (13, 12), (21, 12), hidden=True)
    b.conduit((21, 13), (21, 20), (20, 20), hidden=True)          # under the tank room's east hull
    b.wire((20, 21), (20, 29), (25, 29), hidden=True)             # and up the tube to the station's main
    b.pump(21, 28)                                                # in a niche at the tube's bend
    lamps(b, [(5, 13), (12, 10)])

    # ---- the tank room ------------------------------------------------------------------
    for z in (8, 15):
        b.put("LargeChemfuelTank", 16, z, fuel_ratio=1)           # each kept clear of x-1..x+1, z-1..z+2
    b.items("Chemfuel", [(14, 6), (14, 7), (19, 6), (19, 7)])
    b.put("Shelf", 18, 19, stuff=STEEL)
    b.pump(14, 19)
    lamps(b, [(14, 10), (20, 17)])


def tank_farm(b):
    """The tank farm on open deck under the catwalk: tanks on their own pads off a spine, a berth or two empty."""
    b.fill((22, 11, 58, 13), DECK)                                # the spine, out of the fuel hall's barrier
    for x in (30, 51):
        b.fill((x, 14, x + 1, 22), DECK)                          # catwalks up to the station's catwalk
    for x in (27, 34, 41, 48, 55):
        for z in (7, 16):
            b.fill((x - 2, z - 2, x + 2, z + 3), DECK)            # the tank's pad
            b.fill((x - 1, z - 1, x + 1, z + 2), "Concrete")      # and its footing, clear of the tank
            if chance(SEED, x, z) >= 0.2:
                b.put("LargeChemfuelTank", x, z, fuel_ratio=1)
    b.barricade([(29, 5), (32, 18), (46, 19), (53, 6), (43, 5), (36, 14)], STEEL)
    lamps(b, [(25, 10), (36, 10), (50, 14), (57, 10), (25, 14)])


def pier(b):
    """The fuel pier from the tank farm out to the tanker berth at the east edge, a tanker tied up at it."""
    b.fill((59, 11, 89, 12), DECK)
    b.wall([(x, z) for x in range(62, 89, 4) for z in (10, 13)], STEEL)        # the pier's frames
    b.fill((90, 4, W - 1, 16), DECK)
    shuttle(b, 90, 8)
    b.barricade([(93, 13), (97, 15), (91, 4), (76, 11)], STEEL)
    b.items("Chemfuel", [(96, 13), (97, 13)])
    b.conduit((21, 12), (95, 12))                                  # the fuel hall's feed, out along the farm and the pier
    lamps(b, [(90, 13), (98, 11), (74, 11)])


def build():
    station = core()
    b = Builder("vesper_hangar", W, H, in_vacuum=True)
    b.zones(
        defender_cells=[(x + OX, z + OZ) for x, z in station.defender_cells] + [(71, 53), (73, 53)],
        attacker_edges=station.attacker_edges,
        colony_center=(station.colony_center[0] + OX, station.colony_center[1] + OZ))
    b.stamp(station, OX, OZ)
    landing(b)
    apron(b)
    tower(b)
    barracks(b)
    workshop(b)
    fuel_hall(b)
    tank_farm(b)
    pier(b)
    b.ground([(x, 41) for x in range(45, 89) if x % 4 < 2], "SilverTile")
    return b
