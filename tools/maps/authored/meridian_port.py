"""Meridian Port: a spaceport with a raider gravship at its collar and a deep port behind it.

The boarders arrive in their own ship. Its open aft bay reaches the map's east edge; a vac
barrier leads forward past the grav engine to the nose, the nose barrier opens onto the
docking collar, and the port's own barrier opens from the collar into the arrivals hall of the
old terminal. Gangways from the aft bay lead down to two piers and onto the quay, which runs
nearly the height of the map: north past the customs gate to the north pier, where a defender
freighter lies docked with a tube into the gate lounge and a belly hatch onto the pier; south
past the bonded gate of the cargo hall to the fuel pier and its tank farm, and round into the
bonded yard on open deck. Behind the terminal the port goes deep. Customs, the crew quarters
and the gate lounge stand to the north, the cargo hall to the south, and to the west a landside
concourse runs out to the control tower, an octagonal cab ringed by an open gallery with a
landing pad to either side. Off the concourse lie the garden, hydroponics under a sun lamp with
the galley, and on the other side the medbay and the power hall. The arms locker is the
terminal's old mess. Every defender generator, in the terminal, on the quay and the fuel pier,
aboard the freighter and the power hall's eight, feeds one net, its runs hidden indoors and in
the open along the quay, the piers, the yard and the gallery; the raider ship keeps its own.
"""
from tools.maps.authored.builder import DECK, Builder, line, rect_iter

STEEL = "Steel"
W, H = 100, 80
OX, OZ = 46, 20                                               # where the old port's own map sits: its aft bay on the east edge
SEED = 7331
RAIDER = "attacker"


def core():
    """The terminal, the quay, two piers and the raider ship at the collar, as a map of its own."""
    b = Builder("meridian_port", 54, 40, in_vacuum=True)

    # ---- open deck: quay, collar, two piers, gangways, the ship's aft bay ----
    b.fill((24, 8, 26, 32), DECK)
    b.fill((27, 19, 27, 21), DECK)
    b.fill((27, 10, 50, 12), DECK)
    b.fill((27, 28, 50, 30), DECK)
    b.fill((47, 13, 48, 14), DECK)
    b.fill((47, 26, 48, 27), DECK)
    b.fill((45, 15, 53, 25), DECK)

    # ---- the terminal: seven rooms off one concourse --------------------------
    for rect in ((12, 8, 15, 32),      # concourse
                 (17, 15, 22, 25),     # arrivals hall
                 (17, 27, 22, 32),     # control room
                 (17, 8, 22, 13),      # cargo shed
                 (7, 8, 10, 13),       # reactor room
                 (7, 15, 10, 25),      # crew quarters
                 (7, 27, 10, 32)):     # mess and arms locker
        b.pressurise(rect_iter(rect))
    for x, z in ((16, 20), (16, 29), (16, 10), (11, 10), (11, 20), (11, 29),   # every room onto the concourse
                 (23, 10)):                                                    # the cargo dock
        b.door(x, z, STEEL, "Autodoor", power_on=True)
    b.barrier(23, 20)                                         # arrivals, from the collar
    b.barrier(23, 29)                                         # control, from the north quay

    # ---- the raider gravship ----------------------------------------------------
    forward = set(rect_iter((31, 17, 43, 23))) | set(rect_iter((30, 18, 30, 22))) | set(rect_iter((29, 19, 29, 21)))
    b.pressurise(forward, STEEL, RAIDER)
    b.ground(forward, "TileSandstone")
    b.ground(line(29, 20, 43, 20), "FineTileSlate")
    b.ground(line(17, 20, 22, 20) + line(12, 20, 15, 20), "GoldTile")
    for x, z in ((28, 20), (44, 20)):                         # nose and aft: its own barriers, on its own power
        b.put("VacBarrier", x, z, replace=True, faction=RAIDER, power_on=True)
    b.wall([(x, z) for z in (14, 26) for x in range(45, 54) if x not in (47, 48)], STEEL, RAIDER)   # the aft bay's rails
    b.put("GravEngine", 37, 20, faction=RAIDER)
    b.put("ChemfuelPoweredGenerator", 41, 22, faction=RAIDER, power_on=True, fuel_ratio=1)
    b.each("Barricade", [(33, 17), (33, 23), (47, 18), (50, 22), (51, 17)], stuff=STEEL, faction=RAIDER)
    for x, z in ((32, 17), (42, 17), (45, 17), (45, 23)):      # its hold lights and the aft bay's
        b.put("StandingLamp", x, z, faction=RAIDER, power_on=True)

    # ---- arrivals hall ------------------------------------------------------------
    b.barricade([(20, 19), (20, 21), (19, 17), (19, 23)], STEEL)
    b.turret(18, 16)
    b.turret(18, 24)
    b.put("Table1x2c", 22, 16, stuff=STEEL)
    b.pump(17, 25)
    b.put("StandingLamp", 22, 24, power_on=True)
    b.put("StandingLamp", 17, 16, power_on=True)

    # ---- concourse ----------------------------------------------------------------
    b.put("Table2x2c", 13, 24, stuff=STEEL)
    b.put("DiningChair", 12, 24, stuff=STEEL, rot="east")
    b.put("DiningChair", 15, 25, stuff=STEEL, rot="west")
    b.put("Table2x2c", 13, 14, stuff=STEEL)
    b.put("DiningChair", 12, 15, stuff=STEEL, rot="east")
    b.put("DiningChair", 15, 14, stuff=STEEL, rot="west")
    b.pump(12, 32)
    b.put("StandingLamp", 12, 16, power_on=True)
    b.put("StandingLamp", 15, 27, power_on=True)

    # ---- control room ---------------------------------------------------------------
    b.put("CommsConsole", 19, 31)
    b.put("DiningChair", 19, 30, stuff=STEEL)
    b.barricade([(21, 28), (21, 30)], STEEL)
    b.pump(22, 32)
    b.put("StandingLamp", 17, 32, power_on=True)

    # ---- cargo shed -------------------------------------------------------------------
    for x in (17, 20):
        b.put("Shelf", x, 13, stuff=STEEL)
        b.put("Shelf", x, 8, stuff=STEEL)
    b.barricade([(19, 11), (21, 12)], STEEL)
    b.items("Steel", [(18, 12), (19, 12)])
    b.item("ComponentIndustrial", 21, 9)
    b.item("Chemfuel", 22, 13)
    b.put("StandingLamp", 17, 12, power_on=True)

    # ---- reactor room, crew quarters, mess --------------------------------------------
    b.generator(7, 8, "ChemfuelPoweredGenerator")
    b.generator(9, 8, "ChemfuelPoweredGenerator")
    b.generator(7, 12, "ChemfuelPoweredGenerator")
    b.put("Battery", 10, 12)
    b.item("Chemfuel", 9, 13)
    b.put("StandingLamp", 9, 12, power_on=True)
    for x in (7, 8):
        b.put("Bed", x, 24, stuff=STEEL)
        b.put("Bed", x, 15, stuff=STEEL)
    b.put("HospitalBed", 10, 15, stuff=STEEL)
    b.put("VitalsMonitor", 10, 17)
    b.items("MedicineIndustrial", [(9, 18), (10, 18)])
    b.put("ShelfSmall", 7, 17, stuff=STEEL)
    b.put("Dresser", 7, 22, stuff=STEEL)
    b.pump(7, 20)
    b.items("Apparel_Vacsuit", [(9, 23), (10, 23)])
    b.items("Apparel_VacsuitHelmet", [(9, 24), (10, 24)])
    b.put("StandingLamp", 7, 18, power_on=True)
    b.put("Table2x2c", 7, 31, stuff=STEEL)
    b.put("DiningChair", 9, 31, stuff=STEEL, rot="west")
    b.put("Shelf", 7, 27, stuff=STEEL)
    b.items("Gun_AssaultRifle", [(9, 27), (10, 27)])
    b.item("Gun_ChainShotgun", 10, 28)
    b.item("Gun_HeavySMG", 7, 28)
    b.item("Weapon_GrenadeFrag", 8, 28)
    b.items("Apparel_ArmorRecon", [(9, 32), (10, 32)])
    b.put("StandingLamp", 7, 30, power_on=True)

    # ---- the quay and the piers --------------------------------------------------------
    b.generator(24, 15, "ChemfuelPoweredGenerator")
    b.turret(25, 26)
    b.barricade([(25, 23), (24, 31), (26, 9), (30, 11), (35, 10), (41, 12), (45, 11), (31, 29), (38, 28), (43, 30)], STEEL)
    b.items("Steel", [(33, 12), (34, 12)])

    # ---- wiring: the ship's own net, the quay feed in the open, the rest hidden --------
    b.wire((41, 21), (43, 20), (44, 20), hidden=True)
    b.wire((41, 21), (29, 20), (28, 20), hidden=True)
    b.wire((26, 15), (26, 20), (23, 20))
    b.wire((23, 20), (13, 20), (13, 10), (8, 10), hidden=True)
    b.wire((8, 10), (8, 11), hidden=True)
    b.wire((10, 10), (10, 11), hidden=True)
    b.wire((13, 20), (13, 29), (23, 29), hidden=True)
    b.wire((13, 10), (19, 10), hidden=True)
    b.wire((13, 20), (9, 20), hidden=True)
    b.wire((13, 29), (9, 29), hidden=True)

    b.zones(defender_cells=[(19, 19), (19, 21), (18, 20), (13, 19), (14, 21), (20, 28), (20, 30)],
            attacker_edges=["east"], colony_center=(14, 20))
    return b



def tank(b, cx, cz):
    """A chemfuel tank seen from above: a round shell of hull with nothing inside it."""
    ring = [(cx + dx, cz + dz) for dx in range(-2, 3) for dz in range(-2, 3)
            if max(abs(dx), abs(dz)) == 2 and min(abs(dx), abs(dz)) < 2]
    b.ground([(cx + dx, cz + dz) for dx in (-1, 0, 1) for dz in (-1, 0, 1)], "Space")
    b.wall(ring, STEEL)


def quay(b):
    """The quay carried north and south past the terminal, the north pier, the fuel pier and its tanks."""
    b.fill((70, 53, 72, 68), DECK)                            # the quay, north
    b.fill((70, 1, 72, 27), DECK)                             # and south
    b.fill((73, 66, 95, 68), DECK)                            # the north pier
    b.barricade([(71, 56), (70, 61), (72, 66), (78, 67), (84, 66), (91, 68), (95, 67)], STEEL)
    b.turret(72, 58)
    for x, z in ((70, 33), (70, 46), (79, 30), (88, 32), (80, 48), (88, 50), (70, 65), (72, 18)):
        b.put("StandingLamp", x, z, power_on=True)
    b.wire((72, 35), (72, 31), (75, 31), (75, 30), (77, 30), (77, 31), (88, 31))   # the old piers' lights, off the quay generator
    b.wire((69, 49), (76, 49), (76, 48), (78, 48), (78, 49), (88, 49))             # and off the control room's barrier

    b.fill((73, 13, 95, 15), DECK)                            # the fuel pier
    b.fill((74, 3, 95, 12), DECK)                             # its tank farm
    for cx in (77, 83, 89):
        tank(b, cx, 8)
    b.generator(93, 9, "ChemfuelPoweredGenerator")
    b.generator(93, 5, "ChemfuelPoweredGenerator")
    b.items("Chemfuel", [(80, 4), (80, 5), (86, 4), (86, 5), (95, 3), (95, 4), (74, 3)])
    b.barricade([(75, 12), (81, 11), (88, 12), (78, 14), (86, 15), (94, 13), (71, 20), (70, 9)], STEEL)
    b.turret(74, 14)
    for x, z in ((80, 15), (90, 15), (86, 10)):
        b.put("StandingLamp", x, z, power_on=True)
    b.wire((94, 8), (94, 7), (92, 7), (92, 12), (74, 12), (74, 13), (72, 13), (72, 14), (70, 14))


def north_wing(b):
    """Customs, the crew quarters and the gate lounge north of the terminal, and the tube up to them."""
    b.pressurise(rect_iter((60, 54, 60, 59)))                 # the tube from the concourse
    b.door(60, 53, STEEL, "Autodoor", power_on=True)
    b.pressurise(rect_iter((44, 61, 68, 66)))                 # the customs hall
    b.door(60, 60, STEEL, "Autodoor", power_on=True)
    b.barrier(69, 63)                                         # the north gate, from the quay
    b.pressurise(rect_iter((44, 68, 54, 77)))                 # crew quarters
    b.pressurise(rect_iter((56, 68, 68, 77)))                 # the gate lounge
    b.door(49, 67, STEEL, "Autodoor", power_on=True)
    b.door(62, 67, STEEL, "Autodoor", power_on=True)

    # ---- customs: the line across the hall, two desks behind it, the bonded shelves ----
    b.barricade([(65, 61), (65, 62), (65, 65), (65, 66)], STEEL)
    b.put("Table1x2c", 63, 61, stuff=STEEL)
    b.put("Table1x2c", 63, 65, stuff=STEEL)
    b.put("DiningChair", 62, 61, stuff=STEEL, rot="east")
    b.put("DiningChair", 62, 65, stuff=STEEL, rot="east")
    b.turret(57, 64)
    for x in (44, 47, 50):
        b.put("Shelf", x, 66, stuff=STEEL)
    b.items("Gun_Revolver", [(44, 65), (45, 65)])
    b.item("Gun_HeavySMG", 47, 65)
    b.items("Steel", [(50, 65), (51, 65)])
    b.items("ComponentIndustrial", [(52, 66), (53, 66)])
    for x in (47, 49, 51, 53):
        b.put("DiningChair", x, 61, stuff=STEEL)
    for x, z in ((46, 66), (56, 61), (66, 66)):
        b.put("StandingLamp", x, z, power_on=True)
    b.pump(44, 61)

    # ---- crew quarters ----------------------------------------------------------
    for x in (44, 45, 47, 48, 51, 52):
        b.put("Bed", x, 76, stuff=STEEL)
    b.put("Dresser", 53, 77, stuff=STEEL)
    b.put("Dresser", 44, 68, stuff=STEEL)
    b.put("Table2x2c", 51, 70, stuff=STEEL)
    b.put("DiningChair", 50, 70, stuff=STEEL, rot="east")
    b.put("DiningChair", 53, 71, stuff=STEEL, rot="west")
    b.put("DiningChair", 52, 72, stuff=STEEL, rot="south")
    b.put("ChessTable", 45, 72, stuff=STEEL)
    b.put("DiningChair", 46, 72, stuff=STEEL, rot="west")
    b.put("ShelfSmall", 54, 68, stuff=STEEL)
    b.item("Apparel_ArmorRecon", 54, 74)
    b.pump(54, 75)
    b.put("StandingLamp", 44, 70, power_on=True)
    b.put("StandingLamp", 54, 76, power_on=True)

    # ---- the gate lounge: seats, lockers, the docking tube to the freighter ----------
    for x, z in ((58, 70), (58, 74)):
        b.put("Table2x2c", x, z, stuff=STEEL)
        b.put("DiningChair", x - 1, z, stuff=STEEL, rot="east")
        b.put("DiningChair", x + 2, z + 1, stuff=STEEL, rot="west")
    b.put("Shelf", 65, 77, stuff=STEEL)
    b.items("Apparel_Vacsuit", [(63, 77), (64, 77)])
    b.items("Apparel_VacsuitHelmet", [(63, 76), (64, 76)])
    b.put("StandingLamp", 67, 69, power_on=True)
    b.put("StandingLamp", 56, 76, power_on=True)
    b.pump(68, 77)
    b.barricade([(66, 72), (66, 74)], STEEL)

    b.wire((59, 49), (59, 52), (60, 53), (60, 63), (68, 63), (69, 63), hidden=True)
    b.wire((60, 63), (49, 63), (49, 69), (54, 73), hidden=True)
    b.wire((60, 63), (62, 66), (62, 73), (65, 73), hidden=True)


def freighter(b):
    """A defender freighter at the north pier: bridge, hold and engineering, docked to the gate lounge."""
    def half(x):
        return min(4.0, (x - 74) * 1.2 + 0.5, (98 - x) * 1.6)
    shape = {(x, z) for x in range(75, 98) for z in range(69, 79) if abs(z - 73.5) <= half(x) - 0.5}
    b.pressurise(shape)
    b.wall([(80, z) for z in range(69, 79)] + [(90, z) for z in range(69, 79)], STEEL)
    b.door(80, 73, STEEL, "Autodoor", power_on=True)
    b.door(90, 73, STEEL, "Autodoor", power_on=True)
    b.barrier(85, 69)                                         # the hold's belly hatch onto the pier
    b.pressurise(rect_iter((70, 73, 73, 73)))                 # the docking tube to the gate lounge
    b.door(69, 73, STEEL, "Autodoor", power_on=True)
    b.door(74, 73, STEEL, "Autodoor", power_on=True)

    # ---- bridge -----------------------------------------------------------------
    b.put("CommsConsole", 78, 76)
    b.put("DiningChair", 78, 74, stuff=STEEL)
    b.put("DiningChair", 77, 71, stuff=STEEL, rot="east")
    b.item("Gun_Autopistol", 79, 71)
    b.put("ShelfSmall", 79, 70, stuff=STEEL)
    b.put("StandingLamp", 77, 70, power_on=True)

    # ---- hold -------------------------------------------------------------------
    for x in (81, 87):
        b.put("Shelf", x, 77, stuff=STEEL)
    b.barricade([(84, 71), (86, 71), (83, 75), (84, 75), (87, 74), (88, 74)], STEEL)
    b.items("Steel", [(81, 70), (82, 70), (89, 70)])
    b.items("ComponentIndustrial", [(83, 76), (84, 76)])
    b.items("Gun_AssaultRifle", [(81, 76), (82, 76)])
    b.pump(89, 77)
    b.put("StandingLamp", 85, 77, power_on=True)
    b.put("StandingLamp", 83, 66, power_on=True)              # on the pier, either side of the belly hatch
    b.put("StandingLamp", 93, 66, power_on=True)

    # ---- engineering --------------------------------------------------------------
    b.put("GravEngine", 93, 74)
    b.generator(95, 71, "ChemfuelPoweredGenerator")
    b.put("Battery", 91, 71)
    b.items("Chemfuel", [(92, 70), (93, 70)])
    b.pump(96, 75)
    b.put("StandingLamp", 91, 77, power_on=True)
    b.wire((94, 72), (94, 71), (91, 73), (85, 73), (85, 69), hidden=True)
    b.wire((85, 73), (75, 73), (69, 73), (65, 73), hidden=True)          # on the port's power through the docking tube
    b.wire((91, 73), (91, 76), (95, 76), hidden=True)


def south_wing(b):
    """The bonded cargo hall south of the terminal, the tube down to it, and its yard."""
    b.pressurise(rect_iter((60, 20, 60, 26)))
    b.door(60, 27, STEEL, "Autodoor", power_on=True)
    b.pressurise(rect_iter((44, 11, 68, 18)))
    b.door(60, 19, STEEL, "Autodoor", power_on=True)
    b.barrier(69, 14)                                         # the bonded gate, from the quay
    b.barrier(52, 10)                                         # and the yard gate
    for x in (45, 48, 55, 58):
        for z in (12, 15):
            b.put("Shelf", x, z, stuff=STEEL)
    b.barricade([(64, 12), (65, 12), (64, 13), (65, 13), (66, 16), (67, 16), (66, 17)], STEEL)
    b.items("Steel", [(45, 13), (46, 13), (48, 13), (49, 13)])
    b.items("ComponentIndustrial", [(55, 13), (56, 13), (58, 16), (59, 16)])
    b.items("Chemfuel", [(45, 16), (46, 16)])
    b.item("Gun_ChainShotgun", 68, 18)
    b.put("ShelfSmall", 68, 17, stuff=STEEL)
    b.turret(62, 16)
    b.pump(44, 18)
    for x, z in ((45, 11), (56, 18), (67, 11)):
        b.put("StandingLamp", x, z, power_on=True)
    b.wire((59, 30), (59, 28), (60, 27), (60, 14), (70, 14), hidden=True)
    b.wire((60, 14), (52, 14), (52, 11), hidden=True)
    b.wire((52, 14), (45, 17), hidden=True)

    b.fill((30, 1, 69, 9), DECK)                              # the bonded yard
    for x0, z0 in ((33, 2), (33, 6), (39, 2), (39, 6), (57, 2), (57, 6), (63, 2)):
        b.barricade([(x0, z0), (x0 + 1, z0), (x0, z0 + 1), (x0 + 1, z0 + 1)], STEEL)      # crates in stacks of four
    b.items("Steel", [(45, 3), (46, 3), (47, 3), (45, 4), (46, 4)])
    b.items("ComponentIndustrial", [(50, 6), (51, 6)])
    b.items("WoodLog", [(44, 7), (45, 7)])
    for x, z in ((31, 9), (48, 9), (61, 1), (68, 1)):
        b.put("StandingLamp", x, z, power_on=True)
    b.wire((52, 10), (52, 8), (32, 8))                        # the yard's lights, off the gate in the open
    b.wire((52, 8), (66, 8), (66, 2))


def promenade(b):
    """The landside concourse west of the terminal: shops, seats, and a tube in from the crew quarters."""
    b.pressurise(rect_iter((22, 39, 45, 43)))
    b.fill((22, 39, 45, 43), "FineTileMarble")
    b.ground(line(22, 41, 45, 41), "GoldTile")
    b.pressurise(rect_iter((47, 41, 51, 41)))
    b.door(52, 41, STEEL, "Autodoor", power_on=True)          # through the terminal's crew quarters
    b.door(46, 41, STEEL, "Autodoor", power_on=True)
    for x in (23, 27, 35, 39):                                # shop counters along the north wall
        b.put("Shelf", x, 43, stuff=STEEL)
    b.items("ComponentIndustrial", [(25, 43), (26, 43)])
    b.items("MedicineHerbal", [(29, 43)])
    b.items("Chemfuel", [(37, 43)])
    b.items("Steel", [(41, 43)])
    for x0 in (23, 33, 40):                                   # waiting seats along the south wall
        for x in range(x0, x0 + 3):
            b.put("DiningChair", x, 39, stuff=STEEL)
    b.put("Table2x2c", 26, 39, stuff=STEEL)
    b.barricade([(36, 40), (37, 42)], STEEL)
    b.turret(44, 43)
    b.pump(22, 43)
    for x, z in ((22, 39), (34, 43), (44, 39)):
        b.put("StandingLamp", x, z, power_on=True)
    b.wire((55, 40), (55, 41), (46, 41), (22, 41), hidden=True)


def tower(b):
    """The control tower at the far west end: an octagonal cab on its tube, an open gallery round it."""
    cx, cz = 9, 41
    cab = {(cx + dx, cz + dz) for dx in range(-5, 6) for dz in range(-5, 6) if abs(dx) + abs(dz) <= 8}
    shell = b.pressurise(cab)
    outer = {(cx + dx, cz + dz) for dx in range(-8, 9) for dz in range(-8, 9) if abs(dx) + abs(dz) <= 12}
    b.ground(sorted(outer - cab - shell), DECK)               # the gallery, open to space
    b.pressurise(rect_iter((16, 41, 20, 41)))                 # the tube from the promenade, across the gallery
    b.door(21, 41, STEEL, "Autodoor", power_on=True)
    b.door(15, 41, STEEL, "Autodoor", power_on=True)
    b.barrier(3, 41)                                          # out onto the gallery
    for x, z in ((6, 44), (12, 44), (9, 45)):                 # the traffic desks, facing out
        b.put("CommsConsole", x, z)
    for x, z in ((6, 43), (12, 43), (9, 44)):
        b.put("DiningChair", x, z, stuff=STEEL)
    b.put("Table2x2c", 9, 37, stuff=STEEL)
    b.put("DiningChair", 8, 37, stuff=STEEL, rot="east")
    b.put("DiningChair", 11, 38, stuff=STEEL, rot="west")
    b.put("Battery", 13, 38)
    b.put("ShelfSmall", 6, 37, stuff=STEEL)
    b.items("Gun_BoltActionRifle", [(5, 38)])
    b.items("Apparel_Vacsuit", [(4, 39), (4, 43)])
    b.items("Apparel_VacsuitHelmet", [(5, 39), (5, 43)])
    b.turret(10, 39)
    b.pump(12, 37)
    b.put("StandingLamp", 4, 44, power_on=True)
    b.put("StandingLamp", 14, 39, power_on=True)
    b.wire((22, 41), (4, 41), hidden=True)
    b.wire((9, 41), (9, 43), hidden=True)
    b.wire((12, 41), (12, 39), hidden=True)
    for x, z in ((1, 45), (17, 45), (1, 37), (17, 37)):       # the gallery's corner lights, fed round its inner lane in the open
        b.put("StandingLamp", x, z, power_on=True)
    b.wire((3, 41), (2, 41), (2, 45), (2, 46), (3, 46), (3, 47), (4, 47), (4, 48),
           (14, 48), (14, 47), (15, 47), (15, 46), (16, 46), (16, 44))
    b.wire((2, 41), (2, 37), (2, 36), (3, 36), (3, 35), (4, 35), (4, 34),
           (14, 34), (14, 35), (15, 35), (15, 36), (16, 36), (16, 38))


def garden(b):
    """Hydroponics and the galley north-west of the promenade, with tubes to the promenade and to customs."""
    b.pressurise(rect_iter((22, 54, 38, 62)))
    b.pressurise(rect_iter((32, 45, 32, 52)))
    b.door(32, 44, STEEL, "Autodoor", power_on=True)
    b.door(32, 53, STEEL, "Autodoor", power_on=True)
    b.pressurise(rect_iter((40, 62, 42, 62)))
    b.door(39, 62, STEEL, "Autodoor", power_on=True)
    b.door(43, 62, STEEL, "Autodoor", power_on=True)           # into the customs hall
    for x in (23, 24, 27, 28):
        b.put("HydroponicsBasin", x, 55, power_on=True)       # z 54..57
        b.put("HydroponicsBasin", x, 60, power_on=True)       # z 59..62, the aisle on z 58
    b.put("SunLamp", 25, 58, power_on=True)
    b.put("Shelf", 30, 62, stuff=STEEL)
    b.items("MedicineHerbal", [(30, 61), (31, 61)])
    b.put("ElectricStove", 36, 62, rot="south", power_on=True)
    for x, z in ((33, 56), (36, 56)):
        b.put("Table2x2c", x, z, stuff=STEEL)
        b.put("DiningChair", x, z + 2, stuff=STEEL, rot="south")
        b.put("DiningChair", x + 1, z - 1, stuff=STEEL, rot="north")
    b.put("Shelf", 37, 54, stuff=STEEL)
    b.pump(22, 62)
    b.put("StandingLamp", 38, 59, power_on=True)
    b.wire((32, 41), (32, 44), (32, 53), (32, 58), (26, 58), hidden=True)
    b.wire((32, 58), (32, 61), (38, 61), (38, 62), (44, 62), (44, 63), (49, 63), hidden=True)


def medbay(b):
    """The port's medbay south of the promenade: a ward of four beds and a treatment bay."""
    b.pressurise(rect_iter((24, 26, 36, 33)))
    b.fill((24, 26, 36, 33), "SterileTile")
    b.pressurise(rect_iter((30, 35, 30, 37)))
    b.door(30, 38, STEEL, "Autodoor", power_on=True)
    b.door(30, 34, STEEL, "Autodoor", power_on=True)
    for x in (25, 27, 33, 35):
        b.put("HospitalBed", x, 32, stuff=STEEL)
    b.put("VitalsMonitor", 26, 33, power_on=True)
    b.put("VitalsMonitor", 34, 33, power_on=True)
    b.put("HospitalBed", 35, 26, stuff=STEEL)                 # the treatment bay
    b.put("VitalsMonitor", 36, 27, power_on=True)
    b.put("Shelf", 24, 26, stuff=STEEL)
    b.put("ShelfSmall", 24, 28, stuff=STEEL)
    b.items("MedicineIndustrial", [(26, 26), (27, 26), (25, 27)])
    b.put("Table1x2c", 33, 28, stuff=STEEL)
    b.put("DiningChair", 32, 28, stuff=STEEL, rot="east")
    b.pump(36, 31)
    b.put("StandingLamp", 24, 30, power_on=True)
    b.put("StandingLamp", 36, 30, power_on=True)
    b.wire((30, 41), (30, 38), (30, 25), hidden=True)


def power_hall(b):
    """The port's main plant: eight generators in two rows, joined to the medbay, the cargo hall and the yard."""
    b.pressurise(rect_iter((24, 13, 36, 21)))
    b.pressurise(rect_iter((30, 23, 30, 24)))
    b.door(30, 25, STEEL, "Autodoor", power_on=True)
    b.door(30, 22, STEEL, "Autodoor", power_on=True)
    b.pressurise(rect_iter((38, 15, 42, 15)))
    b.door(37, 15, STEEL, "Autodoor", power_on=True)
    b.door(43, 15, STEEL, "Autodoor", power_on=True)           # into the cargo hall
    b.fill((29, 10, 31, 11), DECK)
    b.barrier(30, 12)                                         # the service gate onto the yard
    for x in (24, 26, 33, 35):
        b.generator(x, 13, "ChemfuelPoweredGenerator")
        b.generator(x, 16, "ChemfuelPoweredGenerator")
    b.put("Battery", 24, 20)
    b.put("Battery", 25, 20)
    b.put("Shelf", 33, 21, stuff=STEEL)
    b.items("Chemfuel", [(35, 21), (36, 21), (36, 20), (33, 20), (34, 20)])
    b.pump(28, 21)
    b.put("StandingLamp", 24, 18, power_on=True)
    b.put("StandingLamp", 36, 18, power_on=True)
    b.wire((30, 25), (30, 15), hidden=True)
    b.wire((24, 15), (36, 15), (43, 15), (44, 15), (44, 17), (45, 17), hidden=True)


def pads(b):
    """Two landing pads off the tower's gallery: passengers to the north, cargo to the south by the power hall."""
    disc = [(dx, dz) for dx in range(-6, 7) for dz in range(-6, 7) if dx * dx + dz * dz <= 42]
    for cz in (61, 21):
        b.ground([(9 + dx, cz + dz) for dx, dz in disc], DECK)
        b.ground([(9 + dx, cz + dz) for dx, dz in disc if 21 <= dx * dx + dz * dz <= 34], "SilverTile")
        b.ground([(9 + dx, cz + dz) for dx, dz in disc if abs(dx) + abs(dz) == 3], "GoldTile")
    b.fill((9, 50, 9, 54), DECK)                              # catwalks from the gallery
    b.fill((9, 28, 9, 32), DECK)
    b.fill((16, 19, 22, 19), DECK)                            # and from the south pad to the power hall
    b.barrier(23, 19)

    # ---- the passenger pad: landing lights round the rim, luggage waiting
    for x, z in ((4, 58), (14, 58), (4, 64), (14, 64), (9, 67)):
        b.put("StandingLamp", x, z, power_on=True)
    b.barricade([(7, 63), (11, 59)], STEEL)
    b.items("Steel", [(12, 63), (12, 64)])
    b.wire((9, 48), (9, 61))

    # ---- the cargo pad: crates in stacks of four and drums, lit from the power hall's gate
    for x, z in ((4, 18), (14, 24), (4, 24), (9, 15)):
        b.put("StandingLamp", x, z, power_on=True)
    for x0, z0 in ((5, 20), (11, 22)):
        b.barricade([(x0, z0), (x0 + 1, z0), (x0, z0 + 1), (x0 + 1, z0 + 1)], STEEL)
    b.items("Chemfuel", [(12, 18), (13, 18), (12, 17)])
    b.items("ComponentIndustrial", [(6, 25), (7, 25)])
    b.wire((9, 34), (9, 21), (22, 19), (23, 19))


def build():
    port = core()
    b = Builder("meridian_port", W, H, in_vacuum=True)
    b.zones(
        defender_cells=[(x + OX, z + OZ) for x, z in port.defender_cells] +
                       [(61, 62), (61, 64), (83, 72), (87, 72), (61, 12), (63, 16)],
        attacker_edges=port.attacker_edges,
        colony_center=(port.colony_center[0] + OX, port.colony_center[1] + OZ))
    b.stamp(port, OX, OZ)
    quay(b)
    north_wing(b)
    freighter(b)
    south_wing(b)
    promenade(b)
    tower(b)
    garden(b)
    medbay(b)
    power_hall(b)
    pads(b)
    return b
