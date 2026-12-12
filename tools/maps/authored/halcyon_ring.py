"""Halcyon Ring: a wheel station grown into a larger one, with the wheel whole at its heart.

The wheel is a hub, four spokes and a ring three cells wide, cut by bulkheads into four sections with a
pump each. A vac barrier in the rim faces its east dock, and a second at the south pole is reached by a
catwalk under the station.

Boarders come in at a docking spindle on the east edge, where shuttles tie up at three fendered berths.
A transfer gantry runs west from the spindle past a turret on its gun platform to the wheel's dock,
under a guard pod that holds the gantry from a barrier of its own. The spindle has its own generator,
and its feed runs in the open down the spindle, along the gantry, out the antenna boom to the south and
up the beacon mast to the north.

Round the wheel stand pods on tubes: a crew pod and a medbay to the north, hydroponics out at the
north-west, a reactor pod to the west with six generators and its radiator fins, and a cargo pod in the
corner by the catwalk. The reactor, the medbay and the cargo pod each have a barrier onto open deck. Two
arcs of an outer ring that was never finished curve round the south-west and the north-east, plated for
a stretch and bare truss after, with a bare frame where it was to go on and a builders' yard.
"""
import math

from tools.maps.authored.builder import DECK, Builder, line, rect_iter
from tools.maps.authored.wilds import chance

STEEL = "Steel"
CX, CZ = 19, 20
W, H = 104, 80
OX, OZ = 26, 20                                           # where the wheel's own map sits in the large one
SEED = 5281


def core():
    """The wheel, its dock arm, its platform and the catwalk to the south pole, as a map of its own."""
    W, H = 48, 41                                         # the wheel's own map
    b = Builder("halcyon_ring", W, H, in_vacuum=True)

    # ---- the wheel ---------------------------------------------------------
    ring, hub, spokes = set(), set(), set()
    for x in range(W):
        for z in range(H):
            r = math.hypot(x - CX, z - CZ)
            if 11.6 <= r <= 14.4:
                ring.add((x, z))
            elif r <= 4.6:
                hub.add((x, z))
    for d in range(5, 12):
        for s in (-1, 0, 1):
            spokes.update({(CX + d, CZ + s), (CX - d, CZ + s), (CX + s, CZ + d), (CX + s, CZ - d)})
    b.pressurise(ring | hub | spokes)
    # Follow the gold band around the rim or take a silver spoke straight to command.
    b.ground([c for c in ring if 12.4 <= math.dist(c, (CX, CZ)) < 13.6], "GoldTile")
    b.ground([(x, z) for x, z in spokes if x == CX or z == CZ], "SilverTile")
    b.ground(hub, "FineTileSlate")
    b.ground([(x, z) for x, z in hub if abs(x - CX) + abs(z - CZ) == 3], "GoldTile")

    def bulkhead(cells, door):
        b.wall(cells, STEEL)
        b.door(door[0], door[1], STEEL, "Autodoor", power_on=True)

    for sx, sz in ((1, 0), (-1, 0), (0, 1), (0, -1)):         # the hub's four doors
        across = [(CX + 6 * sx + s * sz, CZ + 6 * sz + s * sx) for s in (-1, 0, 1)]
        bulkhead(across, across[1])
    for sx in (1, -1):                                        # the ring's four bulkheads
        for sz in (5, -5):
            across = [(CX + sx * d, CZ + sz) for d in (11, 12, 13)]
            bulkhead(across, across[1])

    # ---- the ways in: the dock barrier and the south pole ------------------
    b.barrier(CX + 15, CZ)
    b.barrier(CX, CZ - 15)
    b.fill((CX + 16, CZ - 1, 41, CZ + 1), DECK)               # the dock arm
    b.fill((42, 14, 47, 26), DECK)                            # the platform at the map's edge
    b.fill((42, 2, 43, 13), DECK)                             # the catwalk down and under
    b.fill((CX + 4, 2, 41, 3), DECK)
    b.fill((CX - 4, 1, CX + 4, 4), DECK)                      # the landing under the south pole

    # ---- the hub: command ----------------------------------------------------
    b.put("CommsConsole", 17, 22)
    b.put("DiningChair", 17, 21, stuff=STEEL)
    b.put("Table2x2c", 20, 17, stuff=STEEL)
    b.put("DiningChair", 19, 17, stuff=STEEL, rot="east")
    b.put("DiningChair", 22, 18, stuff=STEEL, rot="west")
    b.pump(21, 23)
    b.items("Apparel_Vacsuit", [(16, 18), (17, 17)])
    b.items("Apparel_VacsuitHelmet", [(16, 19), (18, 17)])

    # ---- arrivals: the east spoke and the rim behind the dock barrier ------
    b.barricade([(29, 19), (29, 21)], STEEL)
    b.turret(27, 19)
    b.pump(33, 23)
    b.barricade([(32, 17), (31, 23)], STEEL)

    # ---- habitat: the north arc ----------------------------------------------
    for x in (16, 17, 21, 22):
        b.put("Bed", x, 33, stuff=STEEL)
    b.put("Bed", 12, 31, stuff=STEEL)
    b.put("Bed", 26, 31, stuff=STEEL)
    b.pump(19, 34)
    b.put("HospitalBed", 28, 29, stuff=STEEL)
    b.put("VitalsMonitor", 29, 30)
    b.items("MedicineIndustrial", [(26, 30), (27, 30)])
    b.put("Shelf", 9, 30, stuff=STEEL)
    b.put("ChessTable", 14, 32, stuff=STEEL)
    b.put("DiningChair", 15, 32, stuff=STEEL, rot="west")

    # ---- engineering: the west arc -------------------------------------------
    b.generator(5, 22, "ChemfuelPoweredGenerator")
    b.generator(5, 17, "ChemfuelPoweredGenerator")
    b.put("Battery", 5, 20)
    b.pump(8, 24)
    b.items("Steel", [(9, 19), (10, 19)])
    b.item("ComponentIndustrial", 11, 21)
    b.items("Chemfuel", [(6, 16), (8, 16)])

    # ---- cargo: the south arc, behind the pole barrier -----------------------
    b.turret(19, 9)
    b.barricade([(17, 8), (21, 8)], STEEL)
    b.generator(23, 8, "ChemfuelPoweredGenerator")
    b.put("Shelf", 14, 7, stuff=STEEL)
    b.pump(22, 6)
    b.items("Gun_AssaultRifle", [(13, 8), (12, 9)])
    b.item("Gun_ChainShotgun", 11, 10)
    b.item("Weapon_GrenadeFrag", 10, 11)
    b.barricade([(27, 10), (9, 12)], STEEL)
    b.items("Steel", [(28, 11), (29, 12)])

    # ---- the dock: crates, and the generator that stands in the open ----------
    b.generator(44, 23, "ChemfuelPoweredGenerator")
    b.barricade([(44, 17), (45, 20), (43, 15), (38, 19), (40, 21)], STEEL)
    b.barricade([(30, 2), (36, 3), (43, 8), (22, 2)], STEEL)

    # ---- wiring: the exposed feed along the dock arm, the main inside the ring
    b.wire((43, 23), (36, 21), (34, 21))
    b.wire((34, 21), (32, 20), (31, 25), (19, 32), (7, 25), (6, 20), (7, 15), (19, 7), (25, 8), (31, 15), (32, 20),
           hidden=True)
    b.wire((6, 20), (19, 20), hidden=True)
    b.conduit((46, 23), (46, 15))                             # on across the platform, in the open

    # ---- lamps and the armory's stock, set after the wiring so its runs stay where they were
    for x, z in ((16, 17),                                    # the hub
                 (9, 21), (30, 16),                           # the west and east sections
                 (6, 14), (15, 9), (25, 10),                  # the south arc
                 (6, 26), (18, 34), (32, 26),                 # the north arc
                 (47, 26), (47, 14), (15, 4), (23, 4)):       # the platform and the landing under the pole
        b.put("StandingLamp", x, z, power_on=True)
    b.put("Shelf", 16, 6, stuff=STEEL)                        # the armory: the south arc behind the pole barrier
    b.item("Gun_LMG", 16, 7)
    b.item("Gun_HeavySMG", 17, 7)
    b.items("Apparel_ArmorRecon", [(10, 9), (9, 10)])

    b.zones(defender_cells=[(20, 20), (21, 21), (21, 19), (19, 18), (28, 19), (28, 21), (26, 20)],
            attacker_edges=["east"], colony_center=(CX, CZ))
    return b


def tube(b, cells, door, opening):
    """A pressurised tube along the cells: an autodoor where it leaves one hull, open where it runs into the next."""
    b.pressurise(cells)
    b.door(door[0], door[1], STEEL, "Autodoor", power_on=True)
    b.remove(opening)


def approach(b):
    """The docking spindle at the east edge, its three berths, and the transfer gantry to the wheel's platform."""
    # ---- deck: the spindle, the berths, the gantry and the pads off it --------------
    b.fill((89, 7, 92, 66), DECK)
    for z0, z1 in ((19, 23), (37, 43), (56, 60)):
        b.fill((93, z0, W - 1, z1), DECK)
        b.wall(line(94, z0 - 1, W - 1, z0 - 1) + line(94, z1 + 1, W - 1, z1 + 1), STEEL)   # the berth's fenders
    b.fill((74, 39, 88, 41), DECK)
    b.fill((78, 33, 84, 38), DECK)                        # the gun platform
    b.fill((86, 44, 88, 48), DECK)                        # the generator's pad

    # ---- the guard pod: the outpost over the gantry ----------------------------
    b.pressurise(rect_iter((78, 43, 84, 47)))
    b.barrier(81, 42)
    b.barricade([(79, 43), (83, 43)], STEEL)
    b.pump(84, 47)
    b.put("Bed", 78, 46, stuff=STEEL)
    b.put("Shelf", 80, 47, stuff=STEEL)
    b.item("Gun_ChainShotgun", 82, 47)
    b.items("Apparel_ArmorRecon", [(83, 46), (82, 46)])
    b.put("StandingLamp", 84, 43, power_on=True)

    # ---- frames along the spindle and the gantry, crates, the gun -----------------
    b.wall([(x, z) for z in range(8, 66, 3) for x in (88, 93) if (x, z) not in b.terrain], STEEL)
    b.wall([(x, z) for x in range(75, 89, 3) for z in (38, 42) if (x, z) not in b.terrain], STEEL)
    b.barricade([(95, 21), (99, 20), (97, 39), (101, 42), (95, 41), (98, 58), (101, 57), (91, 30), (89, 52)], STEEL)
    b.barricade([(76, 40), (79, 39), (84, 41), (87, 39)], STEEL)
    b.turret(81, 35)
    b.barricade([(79, 33), (80, 33), (82, 33), (83, 33), (79, 34), (83, 34), (79, 36), (83, 36)], STEEL)

    # ---- the spindle's own generator: a trunk down the spindle, feeds in the open ------
    b.generator(87, 46, "ChemfuelPoweredGenerator")
    b.wire((87, 45), (85, 45), (84, 44), hidden=True)
    b.conduit((89, 46), (90, 46), (90, 8))
    b.conduit((90, 40), (81, 40), (81, 36))
    for x, z in ((93, 23), (93, 43), (93, 60), (76, 41), (87, 41), (84, 38)):   # the berths, the gantry, the gun
        b.put("StandingLamp", x, z, power_on=True)


def antenna(b):
    """The antenna boom off the spindle's south end with its dish, and the beacon mast off its north end."""
    b.fill((62, 7, 88, 8), DECK)
    b.wall([(x, z) for x in range(64, 88, 4) for z in (6, 9)], STEEL)
    b.wall(line(58, 4, 58, 11) + [(59, 3), (59, 12), (60, 2), (60, 13)], STEEL)        # the dish
    b.fill((59, 6, 61, 9), DECK)
    for x in (62, 74, 86):
        b.put("StandingLamp", x, 8, power_on=True)
    b.barricade([(68, 8), (79, 8), (60, 8)], STEEL)
    b.conduit((90, 7), (63, 7))

    b.fill((90, 67, 91, 77), DECK)
    b.fill((87, 74, 94, 74), DECK)
    b.wall([(x, z) for z in range(68, 78, 3) for x in (89, 92) if (x, z) not in b.terrain], STEEL)
    for x, z in ((87, 74), (94, 74), (91, 77)):
        b.put("StandingLamp", x, z, power_on=True)
    b.conduit((90, 46), (90, 76))
    b.conduit((88, 74), (93, 74))


def habitat(b):
    """The crew pod north of the wheel on its tube, and the medbay beside it."""
    b.pressurise(rect_iter((38, 65, 52, 71)))
    tube(b, line(46, 59, 46, 63) + list(rect_iter((45, 56, 47, 58))), (46, 55), (46, 64))   # a suit locker at its foot
    b.pressurise(rect_iter((59, 65, 65, 71)))
    b.fill((59, 65, 65, 71), "SterileTile")
    b.fill((59, 65, 65, 71), "SterileTile")
    tube(b, line(54, 68, 57, 68), (53, 68), (58, 68))
    b.barrier(61, 64)

    # ---- crew pod: bunks east and west, the mess in the middle -----------------
    for x in (38, 39, 41, 42, 48, 49, 51, 52):
        b.put("Bed", x, 70, stuff=STEEL)
    b.put("Table2x2c", 45, 67, stuff=STEEL)
    b.put("DiningChair", 44, 67, stuff=STEEL, rot="east")
    b.put("DiningChair", 44, 68, stuff=STEEL, rot="east")
    b.put("DiningChair", 47, 67, stuff=STEEL, rot="west")
    b.put("DiningChair", 47, 68, stuff=STEEL, rot="west")
    b.put("ChessTable", 45, 70, stuff=STEEL)
    b.put("DiningChair", 44, 70, stuff=STEEL, rot="east")
    b.put("DiningChair", 46, 70, stuff=STEEL, rot="west")
    b.put("Dresser", 38, 65, stuff=STEEL)
    b.put("Dresser", 41, 65, stuff=STEEL)
    b.put("Shelf", 49, 65, stuff=STEEL)
    b.put("StandingLamp", 40, 71, power_on=True)               # between the bunks, against the north wall
    b.put("StandingLamp", 50, 71, power_on=True)
    b.pump(38, 68)
    b.items("Apparel_Vacsuit", [(45, 56), (45, 57)])
    b.items("Apparel_VacsuitHelmet", [(47, 56), (47, 57)])
    b.put("StandingLamp", 47, 58, power_on=True)

    # ---- medbay, with a barrier onto the north-east arc ----------------------------
    for x in (60, 62, 64):
        b.put("HospitalBed", x, 70, stuff=STEEL)
    b.put("VitalsMonitor", 61, 71, power_on=True)
    b.put("VitalsMonitor", 63, 71, power_on=True)
    b.put("Shelf", 63, 65, stuff=STEEL)
    b.items("MedicineIndustrial", [(65, 65), (65, 66), (59, 65)])
    b.pump(65, 68)
    b.put("StandingLamp", 59, 71, power_on=True)

    # ---- power up the tube from the wheel's north arc ------------------------------
    b.wire((45, 52), (46, 54), (46, 64), (53, 64), (53, 68), (61, 68), (61, 64), hidden=True)
    b.wire((46, 64), (37, 64), (37, 68), hidden=True)


def hydroponics(b):
    """The hydroponics pod out at the north-west, on a long tube: eight basins under a sun lamp."""
    b.pressurise(rect_iter((8, 57, 20, 63)))
    tube(b, line(32, 49, 15, 49) + line(15, 50, 15, 55) + list(rect_iter((25, 48, 27, 50))),   # a junction halfway
         (33, 49), (15, 56))
    b.wire((33, 45), (34, 49), (15, 49), (15, 56), hidden=True)
    b.conduit((8, 56), (20, 56), hidden=True)            # along under the pod's south hull
    for x in (8, 9, 10, 11, 17, 18, 19, 20):
        b.put("HydroponicsBasin", x, 59, power_on=True)   # z 58..61
    b.put("SunLamp", 14, 60, power_on=True)
    b.put("Shelf", 15, 63, stuff=STEEL)
    b.pump(13, 62)
    b.items("MedicineHerbal", [(8, 63), (9, 63)])
    for x, z in ((16, 57), (26, 50)):                     # by the pod's door and in the junction
        b.put("StandingLamp", x, z, power_on=True)


def reactor(b):
    """The reactor pod west of the wheel, with its radiators, and a barrier onto the unfinished ring."""
    b.pressurise(rect_iter((13, 34, 23, 44)))
    tube(b, line(29, 39, 25, 39), (30, 39), (24, 39))
    b.barrier(21, 33)
    b.wall(line(2, 39, 11, 39), STEEL)                    # the radiators
    for x in (3, 5, 7, 9):
        b.wall(line(x, 31, x, 47), STEEL)

    for x in (14, 17, 20):
        b.generator(x, 42, "ChemfuelPoweredGenerator")
        b.generator(x, 35, "ChemfuelPoweredGenerator")
    for x in (22, 23):
        b.put("Battery", x, 35)
    b.items("Chemfuel", [(13, 38), (13, 40), (16, 44), (17, 44)])
    b.put("Shelf", 20, 44, stuff=STEEL)
    b.pump(23, 44)
    for x, z in ((13, 36), (23, 38)):
        b.put("StandingLamp", x, z, power_on=True)
    b.wire((15, 41), (15, 39), (32, 40), hidden=True)
    b.wire((15, 39), (15, 37), (22, 37), hidden=True)
    for x in (18, 21):
        b.wire((x, 41), (x, 39), hidden=True)


def cargo(b):
    """The cargo pod in the corner between the wheel and its catwalk."""
    b.pressurise(rect_iter((61, 25, 66, 32)))
    tube(b, line(58, 31, 59, 31), (57, 31), (60, 31))
    b.barrier(67, 28)
    for z in (25, 27):
        b.put("Shelf", 61, z, stuff=STEEL)
    b.barricade([(64, 26), (65, 30), (62, 29)], STEEL)
    b.items("Steel", [(63, 25), (64, 25), (65, 25)])
    b.items("ComponentIndustrial", [(61, 29), (61, 30)])
    b.items("Chemfuel", [(66, 32), (65, 32)])
    b.pump(66, 25)
    b.wire((57, 35), (56, 31), (64, 31), (64, 28), (67, 28), hidden=True)
    b.put("StandingLamp", 61, 32, power_on=True)


def outer_ring(b):
    """Two arcs of a second ring that was never finished, the bare frame where it was to go on, and its yard."""
    polar = {(x, z): (math.hypot(x - CX - OX, z - CZ - OZ), math.degrees(math.atan2(z - CZ - OZ, x - CX - OX)) % 360)
             for x in range(W) for z in range(H)}

    def band(r0, r1, a0, a1):
        return [c for c, (r, a) in sorted(polar.items()) if r0 <= r < r1 and a0 <= a < a1 and c not in b.terrain]

    def rails(a0, a1):
        return band(23.5, 24.5, a0, a1) + band(27.5, 28.5, a0, a1)

    # ---- the two arcs: decked, plated for a stretch, bare truss after ---------------
    b.fill((44, 16, 46, 20), DECK)                        # down from the landing
    b.fill((19, 30, 23, 32), DECK)                        # up to the reactor's barrier
    b.fill((59, 61, 63, 63), DECK)                        # up to the medbay's barrier
    for x, z in ((23, 32), (59, 63)):                     # lamps by those two barriers
        b.put("StandingLamp", x, z, power_on=True)
    for (a0, a1), plated, bare in (((200, 273), (246, 273), (204, 244)), ((12, 61), (12, 32), (34, 58))):
        truss = band(24.5, 27.5, a0, a1)
        b.ground(truss, DECK)
        b.wall(rails(*plated), STEEL)
        for a in range(bare[0], bare[1], 7):
            b.wall(rails(a, a + 1.6), STEEL)              # the truss's frames
        b.ground([c for c in truss if polar[c][0] > 26.5 and bare[0] + 2 <= polar[c][1] <= bare[1]
                  and chance(SEED, *c) < 0.3], "Space")   # plates never laid

    # ---- the frame where it was to go on: rails and no deck --------------------------
    b.wall(rails(276, 296), STEEL)

    # ---- the builders' yard off the north-east arc --------------------------------------
    b.fill((67, 57, 69, 58), DECK)
    b.fill((70, 55, 78, 62), DECK)
    b.wall(line(71, 61, 74, 61) + line(76, 56, 76, 59), STEEL)                    # frame sections laid out
    b.barricade([(71, 57), (72, 57), (73, 59), (78, 62), (70, 55)], STEEL)
    b.items("Steel", [(71, 56), (72, 56), (74, 56), (78, 58), (78, 59)])
    b.items("ComponentIndustrial", [(73, 57), (77, 61)])


def build():
    wheel = core()
    b = Builder("halcyon_ring", W, H, in_vacuum=True)
    b.zones(
        defender_cells=[(x + OX, z + OZ) for x, z in wheel.defender_cells] + [(80, 44), (82, 44)],
        attacker_edges=wheel.attacker_edges,
        colony_center=(wheel.colony_center[0] + OX, wheel.colony_center[1] + OZ))
    b.stamp(wheel, OX, OZ)
    approach(b)
    antenna(b)
    habitat(b)
    hydroponics(b)
    reactor(b)
    cargo(b)
    outer_ring(b)
    return b
