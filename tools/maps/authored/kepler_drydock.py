"""Kepler Drydock: an orbital shipyard with two slips, fought mostly in the open.

Boarders come in at the outer dock on the east edge and cross nearly thirty cells of open arm
to the first slip, past a gun platform and the guard pod that holds the arm behind a vac
barrier. The first slip is the old yard: two gantries and three bridges round a half-plated
hull, the control pod at its west end, the crew pod and the workshop pod on its gantries.
North of it the second slip carries a bare hull frame, keel and ribs with space between them,
under two crane jibs, with the plate shop and the yard hands' bunkhouse on its far gantry.
The yard office behind the control pod keeps the arms locker and runs a radiator boom north
to the second slip and the antenna mast. The parts store sits under the workshop, the plate
stockyard south of the first slip, the fuel point and its four tanks beside the dock, the tug
at its pier, and an old freighter half stripped by the breakers in the north-east corner.
Every generator stands on open deck and most feeds run along the gantries in the open; the
tug carries its own.
"""
import random

from tools.maps.authored.builder import DECK, Builder, line, rect_iter
from tools.maps.authored.wilds import chance

STEEL = "Steel"
W, H = 100, 80
OX, OZ = 14, 10                                               # where the first slip's own map sits in the large one
SEED = 5209


def skeleton(b):
    """The ship on the slip: a tapered hull with plates missing, decked in patches, open to space."""
    rng = random.Random(4117)
    shape = set()
    for x in range(13, 40):
        half = min(4.5, (x - 11) * 0.9, (41 - x) * 2.0)
        shape.update((x, z) for z in range(14, 24) if abs(z - 18.5) <= half)
    rim = sorted(c for c in shape
                 if any((c[0] + dx, c[1] + dz) not in shape for dx, dz in ((1, 0), (-1, 0), (0, 1), (0, -1))))
    b.ground([c for c in sorted(shape) if rng.random() < 0.8 or 23 <= c[0] <= 27], DECK)
    for cell in rim:
        if not 23 <= cell[0] <= 27 and rng.random() < 0.75:
            b.wall([cell], STEEL)                             # a hull plate, and the deck it stands on
    for x in (18, 31, 35):                                    # frames across the hull
        for z in range(15, 23):
            if (x, z) in shape and rng.random() < 0.5:
                b.wall([(x, z)], STEEL)
    # Deck that nobody could walk to from the bridge goes back to space; the plates round it stay.
    reached, queue = {(25, 18)}, [(25, 18)]
    while queue:
        x, z = queue.pop()
        for nxt in ((x + 1, z), (x - 1, z), (x, z + 1), (x, z - 1)):
            if nxt in shape and nxt not in reached and nxt in b.terrain and b.at(nxt) is None:
                reached.add(nxt)
                queue.append(nxt)
    b.ground([c for c in sorted(shape) if c in b.terrain and b.at(c) is None and c not in reached], "Space")
    loose = [c for c in sorted(reached) if not 24 <= c[0] <= 26]
    for name, cell in zip(["Steel"] * 6 + ["ComponentIndustrial"] * 2, rng.sample(loose, 8)):
        b.item(name, cell[0], cell[1])                        # plate and parts left where the work stopped


def core():
    """The first slip and its three pods, as a map of its own."""
    b = Builder("kepler_drydock", 50, 38, in_vacuum=True)

    # ---- open deck: the platform, two gantries, three bridges --------------
    b.fill((44, 11, 49, 26), DECK)
    b.fill((8, 7, 43, 10), DECK)
    b.fill((8, 27, 43, 30), DECK)
    b.fill((8, 7, 11, 30), DECK)
    b.fill((24, 11, 26, 26), DECK)
    b.fill((41, 7, 43, 30), DECK)
    skeleton(b)

    # ---- control pod: west end, behind a barrier on the bridge -------------
    b.pressurise(rect_iter((3, 15, 6, 22)))
    b.barrier(7, 19)
    b.put("CommsConsole", 4, 21)
    b.put("DiningChair", 4, 20, stuff=STEEL)
    b.put("Battery", 3, 15)
    b.put("Battery", 4, 15)
    b.pump(6, 15)
    b.items("Apparel_Vacsuit", [(3, 18)])
    b.items("Apparel_VacsuitHelmet", [(3, 19)])
    b.put("StandingLamp", 6, 22, power_on=True)

    # ---- crew pod: above the north gantry, behind an autodoor --------------
    b.pressurise(rect_iter((15, 32, 22, 34)))
    b.door(18, 31, STEEL, "Autodoor", power_on=True)
    for x in (15, 16, 21, 22):
        b.put("Bed", x, 33, stuff=STEEL)
    b.pump(20, 34)
    b.items("MedicineIndustrial", [(17, 34), (19, 34)])
    b.put("ShelfSmall", 18, 34, stuff=STEEL)
    b.put("StandingLamp", 15, 32, power_on=True)

    # ---- workshop pod: under the south gantry, behind a barrier ------------
    b.pressurise(rect_iter((30, 3, 36, 5)))
    b.barrier(33, 6)
    b.put("TableMachining", 31, 3)
    b.put("Shelf", 35, 3, stuff=STEEL)
    b.pump(36, 5)
    b.items("ComponentIndustrial", [(30, 5), (31, 5)])
    b.item("Gun_ChainShotgun", 35, 4)
    b.put("StandingLamp", 36, 4, power_on=True)

    # ---- on the gantries: generators in the open, guns, crates -------------
    b.generator(16, 8, "ChemfuelPoweredGenerator")
    b.generator(19, 8, "ChemfuelPoweredGenerator")
    b.generator(34, 27, "ChemfuelPoweredGenerator")
    b.turret(12, 8)
    b.turret(12, 28)
    b.turret(29, 8)
    b.barricade([(14, 7), (15, 9), (22, 8), (23, 7), (27, 9), (36, 8), (38, 7), (39, 9), (10, 13), (11, 24)], STEEL)
    b.barricade([(13, 27), (22, 28), (23, 30), (28, 27), (30, 28), (37, 30), (39, 27), (41, 16), (43, 21)], STEEL)
    b.barricade([(45, 14), (46, 18), (45, 22), (47, 20), (25, 13), (24, 24)], STEEL)
    b.items("Chemfuel", [(21, 7), (22, 7)])
    for x, z in ((26, 7), (36, 30), (47, 13), (47, 26)):      # lamps over the gantries and the platform
        b.put("StandingLamp", x, z, power_on=True)

    # ---- wiring: all of it in the open ---------------------------------------
    b.wire((18, 10), (9, 10), (9, 19), (5, 19), (5, 16))      # generators to the control pod and its batteries
    b.wire((9, 19), (9, 29), (18, 29), (18, 32))              # up the west bridge to the crew pod
    b.wire((18, 10), (33, 10), (33, 5))                       # along the south gantry to the workshop
    b.wire((33, 10), (42, 10), (42, 29), (36, 29), (36, 28))  # and round the east bridge to the third generator

    b.zones(defender_cells=[(5, 18), (5, 19), (4, 18), (5, 17), (18, 33), (19, 33), (32, 4), (34, 4)],
            attacker_edges=["east"], colony_center=(25, 18))
    return b




def tank(b, cx, cz):
    """A chemfuel tank seen from above: a round shell of hull with nothing inside it."""
    ring = [(cx + dx, cz + dz) for dx in range(-2, 3) for dz in range(-2, 3)
            if max(abs(dx), abs(dz)) == 2 and min(abs(dx), abs(dz)) < 2]
    b.ground([(cx + dx, cz + dz) for dx in (-1, 0, 1) for dz in (-1, 0, 1)], "Space")
    b.wall(ring, STEEL)


def frame(b, x0, x1, zc, half):
    """The ship on the second slip: a keel and a rib every fourth cell, plated only at the stern."""
    def width(x):
        return min(half, (x - x0) * 0.4, (x1 - x) * 1.4)
    ribs = list(range(x0 + 3, x1 - 1, 4))
    for x in ribs:
        w = int(width(x) + 0.5)
        b.wall([(x, z) for z in range(zc - w, zc + w + 1)], STEEL)
    b.wall([(x, zc) for x in range(x0 + 1, x1)], STEEL)
    for x in range(ribs[-3], x1):                             # the stern bays have their side plates on
        w = int(width(x) + 0.5)
        b.wall([(x, zc - w), (x, zc + w)], STEEL)


def second_slip(b):
    """The north slip: two gantries, three bridges and a bare frame laid down on it."""
    b.fill((8, 50, 82, 52), DECK)                             # south gantry
    b.fill((22, 67, 82, 69), DECK)                            # north gantry
    b.fill((22, 41, 25, 69), DECK)                            # the west bridge, up from the first slip
    b.fill((55, 41, 57, 52), DECK)                            # the east bridge of the first slip, carried on
    b.fill((80, 30, 82, 69), DECK)                            # the east bridge, down to the arm
    frame(b, 28, 78, 59, 4)
    b.clear([(x, z) for x in (49, 50) for z in range(53, 67)])
    b.fill((49, 53, 50, 66), DECK)                            # the catwalk through the frame
    # Alternating safety marks along the inner lip of each open gantry.
    for z in (52, 67):
        b.ground([(x, z) for x in range(26, 80) if x % 4 < 2], "GoldTile")
    for z in (51, 68):
        b.ground(line(23, z, 81, z), "FineTileSlate")
    b.ground(line(81, 30, 81, 68), "SilverTile")
    b.fill((37, 53, 37, 56), DECK)                            # crane jibs out over the frame, a load on each hook
    b.fill((65, 62, 65, 66), DECK)
    b.items("Steel", [(37, 56), (37, 55), (65, 62)])
    b.item("ComponentIndustrial", 65, 63)

    b.generator(44, 67, "ChemfuelPoweredGenerator")
    b.turret(58, 51)
    b.turret(81, 47)
    b.barricade([(27, 51), (33, 52), (41, 50), (52, 52), (63, 50), (70, 51), (76, 52), (12, 51), (17, 50)], STEEL)
    b.barricade([(28, 69), (39, 67), (54, 68), (60, 67), (71, 69), (77, 68), (23, 60), (24, 45), (81, 58), (80, 38)], STEEL)
    b.items("Steel", [(30, 67), (31, 67), (30, 68), (68, 67), (69, 67), (45, 50), (46, 50)])
    b.items("Chemfuel", [(43, 67), (43, 68)])
    b.put("StandingLamp", 70, 52, power_on=True)
    b.put("StandingLamp", 59, 67, power_on=True)

    b.wire((46, 68), (46, 69), (82, 69), (82, 50))            # the north generator, round by the east bridge
    b.wire((82, 50), (56, 50), (56, 39))                      # and back along the south gantry to the first slip's feed
    b.fill((61, 70, 66, 72), DECK)                            # the generator pad off the north gantry
    b.generator(61, 71, "ChemfuelPoweredGenerator")
    b.generator(64, 71, "ChemfuelPoweredGenerator")
    b.items("Chemfuel", [(66, 72), (66, 71)])
    b.wire((63, 72), (63, 69))


def plate_shop(b):
    """The plate shop on the north gantry: presses and smithies, and plate stacked to the roof."""
    b.pressurise(rect_iter((28, 71, 40, 76)))
    b.barrier(34, 70)
    b.put("TableMachining", 29, 76, rot="south", power_on=True)
    b.put("TableMachining", 33, 76, rot="south", power_on=True)
    b.put("ElectricSmithy", 39, 71, rot="north", power_on=True)
    b.put("Shelf", 28, 71, stuff=STEEL)
    b.put("Shelf", 28, 73, stuff=STEEL)
    b.put("Shelf", 37, 76, stuff=STEEL)
    b.items("Steel", [(30, 71), (31, 71), (30, 72), (36, 72), (37, 72)])
    b.items("ComponentIndustrial", [(39, 74), (40, 74)])
    b.put("StandingLamp", 35, 74, power_on=True)
    b.pump(40, 76)
    b.item("Gun_ChainShotgun", 40, 75)
    b.item("Apparel_ArmorRecon", 39, 75)
    b.wire((46, 68), (34, 68), (34, 70))                      # along the north gantry from its generator
    b.wire((34, 71), (34, 73), (37, 74), hidden=True)


def approach(b):
    """The outer dock, the arm in to the first slip, the guard pod and the gun platform on it."""
    b.fill((93, 16, 99, 41), DECK)                            # the outer dock on the map's edge
    b.fill((64, 26, 92, 29), DECK)                            # the arm
    b.ground([(x, z) for x in range(64, 93) for z in (26, 29) if x % 4 < 2], "GoldTile")
    b.ground(line(96, 16, 96, 41), "SilverTile")
    b.fill((69, 19, 74, 22), DECK)                            # the gun platform
    b.fill((71, 23, 72, 25), DECK)
    b.pressurise(rect_iter((68, 31, 73, 35)))                 # the guard pod
    b.barrier(70, 30)
    b.put("Bed", 68, 34, stuff=STEEL)
    b.put("Bed", 69, 34, stuff=STEEL)
    b.put("Shelf", 71, 35, stuff=STEEL)
    b.pump(73, 35)
    b.item("Gun_AssaultRifle", 71, 34)
    b.item("Gun_LMG", 72, 34)
    b.items("Apparel_Vacsuit", [(73, 31)])
    b.items("Apparel_VacsuitHelmet", [(73, 32)])
    b.barricade([(69, 31), (71, 31)], STEEL)
    b.put("StandingLamp", 68, 31, power_on=True)
    b.turret(71, 20)
    b.barricade([(69, 21), (73, 22), (74, 19), (70, 19)], STEEL)
    b.barricade([(66, 26), (75, 28), (78, 26), (84, 29), (87, 27), (90, 28), (67, 29)], STEEL)
    b.barricade([(94, 20), (97, 24), (95, 30), (98, 34), (94, 38), (96, 17), (97, 40)], STEEL)
    b.items("Steel", [(85, 26), (86, 26)])
    b.generator(94, 33, "ChemfuelPoweredGenerator")
    b.fill((95, 42, 96, 56), DECK)                            # the catwalk up to the tug pier
    b.wall([(92, 18), (92, 24), (92, 32), (92, 38)], STEEL)   # docking clamps along the dock's inner side
    for x, z in ((98, 17), (98, 38), (74, 22), (77, 29), (88, 26)):   # the dock, the gun platform, the arm
        b.put("StandingLamp", x, z, power_on=True)
    b.barricade([(96, 46), (95, 52)], STEEL)
    b.wire((94, 32), (94, 28), (70, 28), (70, 30), (71, 33))  # the dock generator along the arm to the guard pod
    b.wire((72, 28), (72, 21))                                # and down to the gun platform


def office(b):
    """The yard office behind the control pod, the tube between them and the boom out of its roof."""
    b.pressurise(rect_iter((3, 22, 11, 32)))
    b.pressurise(rect_iter((13, 27, 15, 27)))
    b.door(16, 27, STEEL, "Autodoor", power_on=True)
    b.door(12, 27, STEEL, "Autodoor", power_on=True)
    b.barrier(6, 33)
    b.put("CommsConsole", 9, 31)
    b.put("DiningChair", 9, 30, stuff=STEEL, rot="north")
    b.put("Bed", 3, 22, stuff=STEEL)
    b.put("Bed", 4, 22, stuff=STEEL)
    b.put("Dresser", 6, 22, stuff=STEEL)
    b.put("Table1x2c", 10, 22, stuff=STEEL)
    b.put("DiningChair", 9, 22, stuff=STEEL, rot="east")
    b.put("Table2x2c", 6, 24, stuff=STEEL)
    b.put("DiningChair", 5, 24, stuff=STEEL, rot="east")
    b.put("DiningChair", 8, 25, stuff=STEEL, rot="west")
    b.pump(11, 25)
    b.put("ShelfSmall", 11, 32, stuff=STEEL)
    b.items("MedicineIndustrial", [(11, 31), (11, 30)])
    b.put("StandingLamp", 11, 29, power_on=True)
    b.put("StandingLamp", 5, 22, power_on=True)

    # ---- the yard's arms locker in the north-west corner, suits and armor along the west wall ----
    b.put("Shelf", 3, 32, stuff=STEEL)
    b.put("Shelf", 3, 30, stuff=STEEL)
    b.item("Gun_SniperRifle", 5, 32)
    b.items("Gun_AssaultRifle", [(3, 31), (4, 31)])
    b.item("Gun_PumpShotgun", 5, 30)
    b.item("Weapon_GrenadeFrag", 5, 31)
    b.items("Apparel_VacsuitHelmet", [(3, 24), (3, 27)])
    b.items("Apparel_Vacsuit", [(3, 25), (3, 26)])
    b.items("Apparel_ArmorRecon", [(3, 28), (3, 29)])
    b.wire((19, 27), (17, 27), (11, 27), (8, 27), (8, 29), hidden=True)
    b.wire((8, 29), (6, 31), (6, 33), hidden=True)

    b.fill((5, 34, 7, 52), DECK)                              # the boom up to the second slip
    for z in range(36, 49, 3):                                # radiator fins along it
        b.wall([(4, z), (8, z)], STEEL)
    b.wire((6, 33), (6, 49), (9, 51), (9, 52))                # out through the barrier and up the boom


def antenna(b):
    """The yard's antenna: a mast up from the end of the south gantry, a dish and a beacon at the top."""
    b.fill((9, 53, 10, 70), DECK)
    b.fill((6, 71, 13, 74), DECK)
    for z in range(55, 70, 3):
        b.wall([(8, z), (11, z)], STEEL)
    b.wall([(5, 76), (6, 77), (7, 77), (8, 78), (9, 78), (10, 78), (11, 78), (12, 77), (13, 77), (14, 76)], STEEL)
    b.wall([(9, 75), (10, 75), (9, 76), (10, 76)], STEEL)
    b.put("StandingLamp", 6, 74, power_on=True)
    b.put("StandingLamp", 13, 74, power_on=True)
    b.barricade([(7, 72), (12, 71)], STEEL)
    b.wire((9, 52), (9, 73), (7, 73))
    b.wire((9, 73), (12, 73))


def stores(b):
    """The parts store under the workshop, and the tube between them."""
    b.pressurise(rect_iter((41, 2, 53, 8)))
    b.pressurise(rect_iter((47, 10, 47, 11)))
    b.door(47, 12, STEEL, "Autodoor", power_on=True)
    b.door(47, 9, STEEL, "Autodoor", power_on=True)
    for x in (41, 44, 50):
        b.put("Shelf", x, 2, stuff=STEEL)
        b.put("Shelf", x, 5, stuff=STEEL)
    b.put("Shelf", 52, 8, stuff=STEEL)
    b.put("Shelf", 41, 8, stuff=STEEL)
    b.items("ComponentIndustrial", [(43, 3), (44, 3), (45, 3), (50, 3), (51, 3)])
    b.items("Steel", [(41, 6), (42, 6), (44, 6), (45, 6), (51, 6)])
    b.items("Chemfuel", [(53, 4), (53, 5)])
    b.barricade([(49, 7), (44, 8)], STEEL)
    b.pump(53, 2)
    b.put("StandingLamp", 47, 2, power_on=True)
    b.wire((47, 15), (47, 13), (47, 9), (47, 4), (52, 4), hidden=True)


def fuel_point(b):
    """The fuel point by the outer dock: four tanks, the pump generators and drums, the feed along its top."""
    b.fill((64, 2, 92, 13), DECK)
    b.fill((93, 13, 95, 15), DECK)
    b.fill((61, 12, 63, 20), DECK)                            # the stair down from the first slip's platform
    for cx in (67, 73, 79):
        tank(b, cx, 9)
    tank(b, 86, 5)
    b.generator(84, 10, "ChemfuelPoweredGenerator")
    b.generator(88, 10, "ChemfuelPoweredGenerator")
    b.items("Chemfuel", [(65, 3), (66, 3), (67, 3), (72, 3), (73, 3), (91, 4), (91, 5), (90, 4)])
    b.barricade([(76, 4), (70, 5), (81, 3), (90, 7), (64, 6), (92, 10)], STEEL)
    b.turret(76, 12)
    b.put("StandingLamp", 70, 12, power_on=True)
    b.wire((87, 11), (86, 11), (86, 13), (94, 13), (94, 32))  # the generators onto the dock's feed
    b.wire((86, 13), (62, 13), (62, 20), (57, 20))            # and along the top, up the stair onto the first slip's feed


def tug_dock(b):
    """The tug pier off the second slip, and the yard tug at it with its own generator aboard."""
    b.fill((83, 57, 96, 58), DECK)                            # the pier
    b.fill((85, 59, 86, 61), DECK)                            # the gangway to the tug's after deck
    b.fill((84, 62, 89, 67), DECK)                            # the after deck, open to space
    rail = [(83, z) for z in range(62, 68)] + [(x, z) for x in range(83, 90) for z in (61, 68)]
    b.wall([c for c in rail if c not in ((85, 61), (86, 61))], STEEL)
    cabin = set(rect_iter((91, 62, 95, 67))) | set(rect_iter((96, 63, 96, 66))) | {(97, 64), (97, 65)}
    b.pressurise(cabin)                                       # the cabin, with the bow on it
    b.door(90, 64, STEEL, "Autodoor", power_on=True)
    b.put("DiningChair", 96, 65, stuff=STEEL, rot="east")
    b.put("DiningChair", 96, 64, stuff=STEEL, rot="east")
    b.put("Bed", 91, 66, stuff=STEEL)
    b.put("ShelfSmall", 95, 67, stuff=STEEL)
    b.pump(95, 62)
    b.put("StandingLamp", 91, 62, power_on=True)
    b.items("Apparel_Vacsuit", [(92, 62)])
    b.items("Apparel_VacsuitHelmet", [(93, 62)])
    b.item("Gun_HeavySMG", 94, 67)
    b.generator(84, 63, "ChemfuelPoweredGenerator")
    b.barricade([(88, 66), (88, 63), (84, 66)], STEEL)        # towing bitts
    b.items("Chemfuel", [(86, 62), (87, 62)])
    b.item("Steel", 86, 67)
    b.wire((86, 64), (90, 64), (93, 64), (93, 63))
    b.barricade([(88, 57), (94, 58), (91, 57)], STEEL)
    b.put("StandingLamp", 87, 57, power_on=True)


def stockyard(b):
    """The plate stockyard south of the first slip: plate in stacks, a crane over the laydown bay."""
    b.fill((22, 10, 25, 16), DECK)                            # the west bridge, down from the first slip
    b.fill((3, 7, 38, 9), DECK)                               # the yard's gantry
    b.fill((3, 1, 38, 5), DECK)                               # the stacks
    b.fill((5, 6, 6, 6), DECK)
    b.fill((19, 6, 20, 6), DECK)
    b.fill((30, 6, 31, 6), DECK)
    for x0 in (4, 10, 26, 32):
        b.items("Steel", [(x, z) for x in (x0, x0 + 1, x0 + 2) for z in (2, 3)])
    b.items("ComponentIndustrial", [(17, 2), (18, 2), (22, 2)])
    b.barricade([(16, 4), (21, 4), (23, 3), (37, 2), (8, 8), (14, 7), (29, 8), (36, 9)], STEEL)
    b.fill((12, 10, 13, 16), DECK)                            # the crane, out over the laydown bay
    b.items("Steel", [(12, 16), (13, 16)])
    hull = [(x, z) for x in range(4, 11) for z in (11, 16)] + [(4, z) for z in range(12, 16)]
    b.wall([c for c in hull if c not in ((7, 16), (8, 16))], STEEL)        # a stern section cut from an old hull
    b.wall([(14, 12), (15, 13), (16, 14), (14, 15)], STEEL)
    b.generator(30, 4, "ChemfuelPoweredGenerator")
    b.turret(9, 8)
    b.put("StandingLamp", 3, 1, power_on=True)
    b.put("StandingLamp", 38, 1, power_on=True)
    b.wire((30, 6), (30, 8), (24, 8), (24, 19))               # up the bridge onto the first slip's feed
    b.wire((30, 8), (9, 7), (3, 7), (3, 2))
    b.wire((32, 4), (38, 4), (38, 2))



def bunkhouse(b):
    """The yard hands' bunkhouse beside the plate shop, with a tube between them."""
    b.pressurise(rect_iter((47, 71, 57, 76)))
    b.pressurise(rect_iter((42, 73, 45, 73)))
    b.door(41, 73, STEEL, "Autodoor", power_on=True)
    b.door(46, 73, STEEL, "Autodoor", power_on=True)
    b.door(52, 70, STEEL, "Autodoor", power_on=True)
    for x in (47, 48, 50, 51, 55, 56):
        b.put("Bed", x, 75, stuff=STEEL)
    b.put("Dresser", 53, 76, stuff=STEEL)
    b.put("Table2x2c", 54, 72, stuff=STEEL)
    b.put("DiningChair", 53, 72, stuff=STEEL, rot="east")
    b.put("DiningChair", 56, 73, stuff=STEEL, rot="west")
    b.put("DiningChair", 55, 71, stuff=STEEL, rot="north")
    b.put("ElectricStove", 48, 71, rot="north", power_on=True)
    b.put("ShelfSmall", 57, 71, stuff=STEEL)
    b.items("MedicineIndustrial", [(57, 72), (57, 74)])
    b.put("StandingLamp", 50, 73, power_on=True)
    b.pump(57, 76)
    b.item("Gun_PumpShotgun", 57, 73)
    b.wire((52, 69), (52, 74), (56, 74), hidden=True)


def hulk(b):
    """An old freighter moored for the breakers, its plates half stripped and its deck holed."""
    shape = set()
    for x in range(85, 99):
        half = min(3.5, (98.5 - x) * 0.9, (x - 84) * 1.8)
        shape.update((x, z) for z in range(70, 80) if abs(z - 74.5) <= half)
    rim = {c for c in shape if any((c[0] + dx, c[1] + dz) not in shape for dx, dz in ((1, 0), (-1, 0), (0, 1), (0, -1)))}
    b.ground(sorted(c for c in shape - rim if chance(SEED, *c) < 0.85), DECK)
    b.fill((81, 70, 82, 73), DECK)                            # the gangway up from the north gantry
    b.fill((83, 73, 85, 74), DECK)
    b.wall(sorted(c for c in rim if chance(SEED + 1, *c) < 0.7 and c not in ((85, 73), (85, 74))), STEEL)
    b.wall([(90, z) for z in range(72, 78) if z not in (74, 75)], STEEL)        # the old hold bulkhead
    reached, queue = {(83, 73)}, [(83, 73)]
    while queue:
        x, z = queue.pop()
        for nxt in ((x + 1, z), (x - 1, z), (x, z + 1), (x, z - 1)):
            if nxt in b.terrain and b.at(nxt) is None and nxt not in reached and (nxt in shape or nxt[0] >= 83):
                reached.add(nxt)
                queue.append(nxt)
    b.ground(sorted(c for c in shape if c in b.terrain and b.at(c) is None and c not in reached), "Space")
    free = sorted(c for c in reached if c in shape and c[0] >= 86)
    for name, cell in zip(["Steel", "Steel", "ComponentIndustrial", "Steel", "ComponentIndustrial"], free[::5]):
        b.item(name, *cell)                                   # what the breakers have not carried off yet


def build():
    yard = core()
    b = Builder("kepler_drydock", W, H, in_vacuum=True)
    b.zones(
        defender_cells=[(x + OX, z + OZ) for x, z in yard.defender_cells] +
                       [(70, 33), (72, 32), (7, 28), (10, 26), (32, 73), (37, 74)],
        attacker_edges=yard.attacker_edges,
        colony_center=(yard.colony_center[0] + OX, yard.colony_center[1] + OZ))
    b.stamp(yard, OX, OZ)
    second_slip(b)
    plate_shop(b)
    approach(b)
    office(b)
    stores(b)
    fuel_point(b)
    antenna(b)
    tug_dock(b)
    stockyard(b)
    bunkhouse(b)
    hulk(b)
    return b
