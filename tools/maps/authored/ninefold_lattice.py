"""Ninefold Lattice: nine round pods in a grid at the heart of a station, and a ragged ring of pods round them.

The lattice is the old station: nine pods three by three, joined by short tubes, with no tube from
the east pod to the command pod in the middle, so whoever comes in by the dock barrier goes round by
the north pods or the south ones. The north-east pod has an autodoor hatch a few cells from the
lattice's own dock, and the catwalk under the lattice reaches a second barrier in the stores pod.

The ring grew a pod at a time, each of its own shape and off the grid: a long hydroponics gallery
north of the quarters with an upright capsule for its plant, a workshop and an octagonal fuel hall
up a tube from the mess with a tank farm behind them, a hexagonal barracks off the stores pod, a
cargo pod and two lifeboats hung off the catwalk under the lattice, an observation pod at the top
with an antenna boom, and a pod still going up, its frame half plated. Tubes carry air to the pods;
the catwalks along the top and the bottom are open deck, with void between every part.

Boarders come in at the outer dock on the east edge, a quay with two finger piers and freight racks.
The straight way west is a gantry that stops four cells short of the picket, a guard pod out on the
axis, so the way in is round: north along the gantry under the picket's barrier to the inner quay and
the lattice's dock, or south along the catwalk past the gun platform and the tank boom to the barrier
under the stores pod. The greenhouse and the observation pod each have a barrier on the top catwalk.

Power: the lattice keeps its four generators, and the three in the fuel hall join that net down
hidden tube runs; a feed climbs the radiator mast in the open to the observation pod. The
greenhouse's sun lamp draws as much as three generators make, so the farm runs on a plant of its
own, five generators in a capsule off the gallery's east end. The gun platform's generator feeds
the picket, and one on the quay lights the dock. Feeds also run in the open along the catwalk
under the lattice, up from the gun platform and along the quay. Every pod has its lamp, and the
quay, the piers, the gun platform, the lattice's dock and the barrier landings are lit.

The armory is the north-east pod behind the hatch: rifles, a shotgun, an LMG, grenades and two
sets of recon armor; the picket keeps a rifle and grenades of its own.
"""
from tools.maps.authored.builder import DECK, Builder, line, rect_iter
from tools.maps.authored.wilds import chance

STEEL = "Steel"
W, H = 106, 84
OX, OZ = 16, 22                                           # where the lattice's own map sits in the large one
SEED = 5309
XS, ZS = (10, 21, 32), (8, 19, 30)
# Tubes between pods (column, row), and whether a bulkhead door closes them.
TUBES = [((0, 0), (1, 0), True), ((1, 0), (2, 0), True), ((0, 1), (1, 1), True), ((0, 2), (1, 2), True),
         ((1, 2), (2, 2), True), ((0, 0), (0, 1), False), ((0, 1), (0, 2), False), ((1, 0), (1, 1), True),
         ((1, 1), (1, 2), True), ((2, 0), (2, 1), True), ((2, 1), (2, 2), True)]


def centre(pod):
    return XS[pod[0]], ZS[pod[1]]


def core():
    """The lattice and its dock, as a map of its own."""
    b = Builder("ninefold_lattice", 50, 39, in_vacuum=True)

    # ---- nine pods and eleven tubes ------------------------------------------
    inside = set()
    for cx in XS:
        for cz in ZS:
            inside.update((cx + dx, cz + dz) for dx in range(-3, 4) for dz in range(-3, 4) if dx * dx + dz * dz <= 13.7)
    for a, c, _ in TUBES:
        (ax, az), (cx, cz) = centre(a), centre(c)
        for step in range(4, 8):
            for side in (-1, 0, 1):
                inside.add((ax + step, az + side) if az == cz else (ax + side, az + step))
    b.pressurise(inside)
    # Pick out the pods from their tubes. Command has a compass, the ward a sterile floor.
    for cx in XS:
        for cz in ZS:
            rim = [(x, z) for x, z in inside if 7 <= (x - cx)**2 + (z - cz)**2 <= 13]
            b.ground(rim, "SilverTile" if cx != XS[0] else "FineTileSlate")
    b.ground(disc(XS[1], ZS[0], 13.7), "SterileTile")
    b.ground(line(18, 19, 24, 19) + line(21, 16, 21, 22), "GoldTile")
    for a, c, door in TUBES:
        if door:
            (ax, az), (cx, cz) = centre(a), centre(c)
            across = [(ax + 5, az + s) if az == cz else (ax + s, az + 5) for s in (-1, 0, 1)]
            b.wall(across, STEEL)
            b.door(across[1][0], across[1][1], STEEL, "Autodoor", power_on=True)

    def put(pod, name, dx, dz, **kw):
        cx, cz = centre(pod)
        return b.put(name, cx + dx, cz + dz, **kw)

    def items(pod, name, offsets):
        cx, cz = centre(pod)
        b.items(name, [(cx + dx, cz + dz) for dx, dz in offsets])

    # ---- the ways in: dock barrier, hatch, the barrier under the station ------
    b.barrier(36, 19)
    b.door(36, 30, STEEL, "Autodoor", power_on=True)
    b.barrier(10, 4)
    b.fill((37, 18, 43, 20), DECK)
    b.fill((37, 29, 43, 31), DECK)
    b.fill((44, 8, 49, 31), DECK)
    b.fill((10, 1, 11, 3), DECK)
    b.fill((10, 1, 46, 2), DECK)
    b.fill((45, 3, 46, 7), DECK)

    # ---- command: the middle pod -------------------------------------------------
    put((1, 1), "CommsConsole", 2, 1)
    put((1, 1), "Table2x2c", -2, -2, stuff=STEEL)
    b.pump(XS[1] - 2, ZS[1] + 2)
    items((1, 1), "Apparel_Vacsuit", [(1, -2), (2, -2)])
    items((1, 1), "Apparel_VacsuitHelmet", [(2, -1), (3, -1)])

    # ---- arrivals: the east pod, behind the dock barrier -------------------------
    b.barricade([(XS[2] + 1, ZS[1] + 1), (XS[2] + 1, ZS[1] - 1)], STEEL)
    b.turret(XS[2] - 2, ZS[1] + 2)
    b.pump(XS[2] - 2, ZS[1] - 2)

    # ---- armory: the north-east pod, behind the hatch ----------------------------
    put((2, 2), "Shelf", -3, 2, stuff=STEEL)
    items((2, 2), "Gun_AssaultRifle", [(1, 1), (2, 1)])
    items((2, 2), "Gun_ChainShotgun", [(1, 2)])
    items((2, 2), "Gun_LMG", [(2, 2)])
    items((2, 2), "Apparel_ArmorRecon", [(-3, -2), (-2, -3)])          # against the hull, for the outfit stands
    items((2, 2), "Weapon_GrenadeFrag", [(2, -2)])

    # ---- cargo: the south-east pod, with the third generator ---------------------
    b.generator(XS[2] + 1, ZS[0] + 1, "ChemfuelPoweredGenerator")
    put((2, 0), "Shelf", -3, -2, stuff=STEEL)
    b.barricade([(XS[2] - 2, ZS[0] + 2), (XS[2] + 2, ZS[0] - 2)], STEEL)
    items((2, 0), "Steel", [(-1, -2), (1, -2)])
    items((2, 0), "Chemfuel", [(-2, 1)])

    # ---- quarters (north), medbay (south) -----------------------------------------
    for dx in (-2, -1, 1, 2):
        put((1, 2), "Bed", dx, 1, stuff=STEEL)
    put((1, 2), "Dresser", -2, -2, stuff=STEEL)
    b.pump(XS[1] + 2, ZS[2] - 2)
    for dx in (-2, 2):
        put((1, 0), "HospitalBed", dx, 1, stuff=STEEL)
    put((1, 0), "VitalsMonitor", 1, 2)
    items((1, 0), "MedicineIndustrial", [(1, -2), (2, -2), (-2, -2)])

    # ---- the west wing: mess, reactor and stores share one air --------------------
    put((0, 2), "Table2x2c", 1, 1, stuff=STEEL)
    put((0, 2), "Table2x2c", -2, -2, stuff=STEEL)
    put((0, 2), "DiningChair", -1, 2, stuff=STEEL)
    put((0, 2), "DiningChair", 1, -2, stuff=STEEL)
    b.generator(XS[0] + 1, ZS[1] + 1, "ChemfuelPoweredGenerator")
    b.generator(XS[0] - 2, ZS[1] - 2, "ChemfuelPoweredGenerator")
    put((0, 1), "Battery", -2, 1)
    put((0, 1), "Battery", -1, 1)
    items((0, 1), "Chemfuel", [(1, -2), (2, -2)])
    put((0, 0), "Shelf", -3, 2, stuff=STEEL)
    items((0, 0), "Steel", [(-2, -2), (-1, -2)])
    items((0, 0), "ComponentIndustrial", [(-2, 1)])
    b.turret(XS[0] + 2, ZS[0] - 2)
    b.pump(XS[0] + 2, ZS[0] + 2)

    # ---- the dock ---------------------------------------------------------------
    b.generator(46, 23, "ChemfuelPoweredGenerator")
    b.barricade([(39, 18), (41, 20), (45, 12), (47, 16), (45, 27), (48, 21), (40, 29), (42, 31), (24, 1), (36, 2)], STEEL)

    # ---- wiring: exposed along the dock arm, hidden down every tube -------------
    b.wire((45, 23), (37, 19), (36, 19))
    b.wire((36, 19), centre((2, 1)), hidden=True)
    for a, c, _ in TUBES:
        b.wire(centre(a), centre(c), hidden=True)

    # ---- lights: a lamp against the hull of every pod, three on the dock, one under the stores pod
    for pod, dx, dz in (((0, 0), -2, 3), ((0, 1), 3, -2), ((0, 2), -3, 2), ((1, 0), -3, 2), ((1, 1), 2, 3),
                        ((1, 2), 3, 2), ((2, 0), -2, 3), ((2, 1), 2, 3), ((2, 2), -2, 3)):
        put(pod, "StandingLamp", dx, dz, power_on=True)
    for x, z in ((37, 20), (37, 31), (44, 14), (11, 3)):
        b.put("StandingLamp", x, z, power_on=True)

    cx, cz = centre((1, 1))
    ex, ez = centre((2, 1))
    b.zones(defender_cells=[(cx + 1, cz), (cx - 1, cz), (cx, cz + 1), (cx, cz - 1), (ex, ez + 1), (ex, ez - 1), (ex - 1, ez)],
            attacker_edges=["east"], colony_center=(cx, cz))
    return b


def pod(column, row):
    """A lattice pod's centre in the large map."""
    return XS[column] + OX, ZS[row] + OZ


def disc(cx, cz, r2):
    """The cells of a round pod."""
    reach = int(r2 ** 0.5)
    return {(cx + dx, cz + dz) for dx in range(-reach, reach + 1) for dz in range(-reach, reach + 1)
            if dx * dx + dz * dz <= r2}


def stadium(x0, x1, cz, r2):
    """A long pod with round ends: the cells near the line from (x0, cz) to (x1, cz)."""
    reach = int(r2 ** 0.5)
    return {(x, z) for x in range(x0 - reach, x1 + reach + 1) for z in range(cz - reach, cz + reach + 1)
            if max(x0 - x, 0, x - x1) ** 2 + (z - cz) ** 2 <= r2}


def capsule(cx, z0, z1, r2):
    """An upright pod with round ends: the cells near the line from (cx, z0) to (cx, z1)."""
    reach = int(r2 ** 0.5)
    return {(x, z) for x in range(cx - reach, cx + reach + 1) for z in range(z0 - reach, z1 + reach + 1)
            if (x - cx) ** 2 + max(z0 - z, 0, z - z1) ** 2 <= r2}


def octagon(cx, cz, half_x, half_z, cut):
    return {(cx + dx, cz + dz) for dx in range(-half_x, half_x + 1) for dz in range(-half_z, half_z + 1)
            if abs(dx) + abs(dz) <= cut}


def hexagon(cx, cz):
    return {(cx + dx, cz + dz) for dz in range(-4, 5) for dx in range(-5 + abs(dz) // 2, 6 - abs(dz) // 2)}


def approach(b):
    """The inner quay, the north gantry, the catwalk under the lattice carried east, the broken gantry."""
    b.fill((66, 30, 69, 53), DECK)                        # the inner quay: the lattice's dock carried east
    b.fill((70, 49, 89, 50), DECK)                        # the north gantry, past the picket
    b.fill((77, 46, 77, 48), DECK)                        # the step down to the picket's barrier
    b.fill((63, 23, 89, 24), DECK)                        # the catwalk under the lattice, out to the dock
    b.fill((86, 40, 99, 42), DECK)                        # the gantry that stops short of the picket
    b.barricade([(67, 33), (68, 47), (73, 50), (81, 49), (86, 50), (68, 23), (75, 24), (84, 23), (88, 41), (90, 40)],
                STEEL)
    b.put("Shelf", 66, 37, stuff=STEEL)                   # freight left on the inner quay
    b.items("Steel", [(68, 37), (68, 38)])
    b.put("StandingLamp", 66, 44, power_on=True)


def outer_dock(b):
    """The outer dock: a quay along the east edge, two finger piers, cargo racks and crates, lights and their plant."""
    b.fill((100, 17, 105, 63), DECK)                      # the quay
    b.fill((90, 46, 99, 52), DECK)                        # the north pier, where the gantry starts
    b.fill((90, 20, 99, 26), DECK)                        # the south pier, where the catwalk starts
    for x, z in ((102, 20), (102, 24), (102, 33), (102, 37), (102, 45), (102, 54), (102, 58)):
        b.put("Shelf", x, z, stuff=STEEL)
    b.barricade([(101, 28), (101, 29), (104, 30), (104, 41), (101, 49), (104, 51), (93, 48), (94, 48), (97, 51),
                 (92, 22), (93, 25), (96, 21), (101, 61)], STEEL)
    b.items("Steel", [(103, 21), (103, 25), (102, 38)])
    b.items("Chemfuel", [(103, 46), (102, 55)])
    b.item("ComponentIndustrial", 103, 34)
    b.generator(103, 61, "ChemfuelPoweredGenerator")
    for x, z in ((96, 47), (96, 52), (96, 20), (96, 25), (104, 28), (104, 44), (104, 57)):
        b.put("StandingLamp", x, z, power_on=True)


def greenhouse(b):
    """The hydroponics gallery up a tube from the quarters pod, a barrier north, and the plant that runs its sun lamp.

    A sun lamp draws as much as three generators make, so the farm has a plant of its own in a capsule off
    the gallery's east end: if it runs dry the crops go dark, not the lattice's air.
    """
    qx, qz = pod(1, 2)
    tubes = set(rect_iter((qx - 1, qz + 5, qx + 1, 63))) | set(rect_iter((45, 66, 51, 68)))
    b.pressurise(stadium(33, 41, 67, 10.5) | capsule(55, 62, 67, 10.5) | tubes)
    b.door(qx, qz + 4, STEEL, "Autodoor", power_on=True)
    b.barrier(qx, 71)
    b.wall(line(48, 66, 48, 68), STEEL)                   # a bulkhead between the gallery and its plant
    b.door(48, 67, STEEL, "Autodoor", power_on=True)

    # ---- the gallery: eight basins round one sun lamp, the aisle up the middle ------------
    for x in (32, 33, 34, 35, 39, 40, 41, 42):
        b.put("HydroponicsBasin", x, 66, power_on=True)   # z 65..68
    b.put("SunLamp", qx, 67, power_on=True)
    b.pump(31, 69)
    b.put("Shelf", 41, 70, stuff=STEEL)
    b.put("ShelfSmall", 43, 69, stuff=STEEL)
    for x, z in ((36, 59), (30, 67), (43, 65)):          # the tube and both ends, for the nights the sun lamp is off
        b.put("StandingLamp", x, z, power_on=True)

    # ---- the plant: five generators, their fuel, a pump ------------------------------------
    for x, z in ((52, 61), (52, 63), (57, 61), (57, 63), (57, 65)):
        b.generator(x, z, "ChemfuelPoweredGenerator")
    b.items("Chemfuel", [(54, 59), (55, 59), (56, 59)])
    b.pump(58, 68)
    b.put("StandingLamp", 52, 65, power_on=True)
    b.wire((53, 60), (57, 60), hidden=True)
    b.wire((53, 65), (53, 66), (45, 66), (45, 65), (43, 64), (32, 64), hidden=True)
    b.wire((qx, 64), (qx, 66), hidden=True)


def west_wing(b):
    """The workshop down a tube from the mess pod, the fuel hall up a tube from the workshop, its tank farm."""
    mx, mz = pod(0, 2)
    workshop = set(rect_iter((5, 50, 15, 54))) | set(rect_iter((8, 47, 12, 57)))
    tubes = set(rect_iter((16, mz - 1, mx - 5, mz + 1))) | set(rect_iter((9, 58, 11, 64)))
    b.pressurise(workshop | tubes | octagon(12, 69, 5, 4, 7))
    b.door(mx - 4, mz, STEEL, "Autodoor", power_on=True)
    b.wall(line(9, 61, 11, 61), STEEL)                    # a bulkhead across the fuel hall tube
    b.door(10, 61, STEEL, "Autodoor", power_on=True)
    b.door(12, 74, STEEL, "Autodoor", power_on=True)      # out onto the tank farm

    # ---- workshop --------------------------------------------------------------
    b.put("TableMachining", 10, 47, power_on=True)
    b.put("DiningChair", 10, 48, stuff=STEEL, rot="south")
    b.put("ElectricSmithy", 5, 52, rot="east", power_on=True)
    b.put("DiningChair", 6, 52, stuff=STEEL, rot="west")
    b.put("TableStonecutter", 14, 54, stuff=STEEL)
    b.put("Shelf", 13, 50, stuff=STEEL)
    b.put("Shelf", 6, 54, stuff=STEEL)
    b.items("Steel", [(6, 50), (7, 50), (12, 56)])
    b.items("ComponentIndustrial", [(15, 50), (8, 56)])
    for x, z in ((12, 48), (12, 57), (16, 53)):
        b.put("StandingLamp", x, z, power_on=True)
    b.pump(8, 48)

    # ---- fuel hall ---------------------------------------------------------------
    for x, z in ((7, 67), (7, 70), (16, 67)):
        b.generator(x, z, "ChemfuelPoweredGenerator")
    b.put("Battery", 16, 70)
    b.put("Battery", 17, 70)
    b.pump(15, 65)
    b.put("StandingLamp", 13, 65, power_on=True)
    b.put("Shelf", 14, 72, stuff=STEEL)
    b.items("Chemfuel", [(9, 72), (10, 72), (14, 73), (15, 73)])

    # ---- the tank farm: four upright tanks along a boom behind the hall --------------
    b.fill((3, 75, 26, 76), DECK)
    b.fill((19, 74, 20, 74), DECK)
    for cx in (6, 12, 18, 24):
        b.wall(sorted(disc(cx, 79, 4.5)), STEEL)
    b.items("Chemfuel", [(9, 76), (15, 75), (21, 76)])


def barracks(b):
    """The barracks down a tube from the stores pod: eight bunks, lockers, a table."""
    sx, sz = pod(0, 0)
    b.pressurise(hexagon(10, 30) | set(rect_iter((16, sz - 1, sx - 5, sz + 1))))
    b.door(sx - 4, sz, STEEL, "Autodoor", power_on=True)
    for x in (7, 8, 12, 13):
        b.put("Bed", x, 33, stuff=STEEL)
        b.put("Bed", x, 26, stuff=STEEL)
    b.put("Dresser", 9, 34, stuff=STEEL)
    b.put("Dresser", 10, 26, stuff=STEEL)
    b.put("Table2x2c", 9, 29, stuff=STEEL)
    b.put("DiningChair", 8, 29, stuff=STEEL, rot="east")
    b.put("DiningChair", 11, 30, stuff=STEEL, rot="west")
    b.put("DiningChair", 10, 31, stuff=STEEL, rot="south")
    b.put("ShelfSmall", 5, 29, stuff=STEEL)
    b.item("Gun_Autopistol", 5, 30)
    b.item("Apparel_ArmorRecon", 5, 31)
    b.put("StandingLamp", 6, 32, power_on=True)
    b.put("StandingLamp", 14, 33, power_on=True)
    b.pump(14, 32)


def cargo_pod(b):
    """The cargo pod, hung off the catwalk under the lattice: racks, crates, an autodoor up to the catwalk."""
    b.pressurise({c for c in rect_iter((34, 9, 46, 17)) if c not in ((34, 9), (46, 9), (34, 17), (46, 17))})
    b.fill((40, 19, 41, 22), DECK)
    b.door(40, 18, STEEL, "Autodoor", power_on=True)
    for z in (10, 12, 14, 16):
        b.put("Shelf", 35, z, stuff=STEEL)
        b.put("Shelf", 44, z, stuff=STEEL)
    b.barricade([(37, 11), (38, 11), (37, 15), (43, 13), (42, 13)], STEEL)
    b.items("Steel", [(35, 11), (36, 13), (35, 15)])
    b.items("ComponentIndustrial", [(45, 11), (44, 15)])
    b.items("Chemfuel", [(46, 13), (45, 13)])
    b.pump(38, 16)
    b.put("StandingLamp", 34, 13, power_on=True)
    b.put("StandingLamp", 46, 12, power_on=True)


def north_side(b):
    """The radiator mast up from the inner quay, the catwalk along the top, the observation pod."""
    b.fill((66, 54, 67, 73), DECK)
    b.fill((19, 72, 65, 73), DECK)
    for z in range(56, 66, 3):
        b.wall([c for c in line(62, z, 65, z) + line(68, z, 71, z) if chance(SEED, *c) > 0.15], STEEL)
    b.pressurise(disc(72, 73, 10.5))
    b.barrier(68, 73)
    b.door(76, 73, STEEL, "Autodoor", power_on=True)      # out onto the antenna
    b.put("CommsConsole", 72, 74)
    b.put("DiningChair", 72, 73, stuff=STEEL)
    b.pump(74, 71)
    b.item("Gun_SniperRifle", 70, 72)
    b.item("Apparel_Vacsuit", 70, 74)
    b.put("StandingLamp", 70, 71, power_on=True)

    # ---- the antenna: a boom east from the observation pod, its elements shorter to the tip
    b.fill((77, 73, 95, 74), DECK)
    for x, reach in ((80, 4), (84, 3), (88, 3), (91, 2), (94, 1)):
        b.wall(line(x, 73 - reach, x, 72) + line(x, 75, x, 74 + reach), STEEL)


def picket(b):
    """The picket: a tenth pod out on the axis, its barrier north and an autodoor down to the gun platform."""
    b.pressurise(disc(77, 41, 13.7))
    b.barrier(77, 45)
    b.door(77, 37, STEEL, "Autodoor", power_on=True)
    b.turret(79, 39)
    b.barricade([(75, 43), (79, 43)], STEEL)
    b.pump(75, 39)
    b.put("Shelf", 79, 41, stuff=STEEL)
    b.item("Gun_AssaultRifle", 74, 41)
    b.item("Apparel_Vacsuit", 74, 40)
    b.item("Apparel_VacsuitHelmet", 74, 42)
    b.item("Weapon_GrenadeFrag", 80, 42)
    b.put("StandingLamp", 75, 44, power_on=True)
    b.fill((78, 48, 78, 48), DECK)                        # a ledge by the step, for the lamp over the barrier
    b.put("StandingLamp", 78, 48, power_on=True)


def gun_platform(b):
    """The gun platform under the picket: a sandbagged turret and the generator for both, in the open."""
    b.fill((72, 25, 83, 31), DECK)
    b.fill((77, 32, 77, 36), DECK)
    b.sandbags(line(73, 26, 73, 30) + line(82, 26, 82, 30) + line(74, 26, 76, 26) + line(79, 26, 81, 26))
    b.turret(80, 29)
    b.generator(74, 29, "ChemfuelPoweredGenerator")
    b.items("Chemfuel", [(75, 27), (76, 27)])
    b.put("StandingLamp", 82, 31, power_on=True)


def tank_boom(b):
    """Six long tanks either side of a boom hung off the catwalk."""
    b.fill((86, 6, 87, 22), DECK)
    for cz in (19, 14, 9):
        b.wall(sorted(stadium(81, 84, cz, 1.5) | stadium(89, 92, cz, 1.5)), STEEL)


def new_pod(b):
    """The next pod of the lattice, still going up: its deck laid, the north plates on, the south ones stacked by it."""
    cx, cz = 63, 11
    inside = disc(cx, cz, 13.7)
    shell = {(x + dx, z + dz) for x, z in inside for dx in (-1, 0, 1) for dz in (-1, 0, 1)} - inside
    b.ground(sorted(inside), DECK)
    b.fill((cx, cz + 4, cx + 1, 22), DECK)                # the spur down from the catwalk
    gap = {(cx, cz + 4), (cx + 1, cz + 4)}
    b.wall(sorted(c for c in shell - gap if chance(SEED, *c) < (0.85 if c[1] >= cz else 0.3)), STEEL)
    b.items("Steel", [(61, 9), (62, 9), (61, 8), (65, 8)])
    b.items("ComponentIndustrial", [(65, 12), (66, 12)])
    b.barricade([(60, 11), (64, 9)], STEEL)
    b.put("Shelf", 61, 13, stuff=STEEL)


def lifeboats(b):
    """Two lifeboats at their cradles, off the catwalk carried west under the barracks."""
    b.fill((16, 23, 25, 24), DECK)
    b.fill((18, 12, 19, 22), DECK)
    b.fill((17, 16, 17, 16), DECK)
    for x0, door, bow in ((9, (16, 16), 7), (23, (20, 16), 29)):
        b.pressurise(stadium(x0, x0 + 4, 16, 4.5))
        b.door(door[0], door[1], STEEL, "Autodoor", power_on=True)
        step = 1 if bow < door[0] else -1                 # from the bow back towards the door
        b.put("DiningChair", bow + step, 16, stuff=STEEL, rot="west" if step == 1 else "east")
        for x in (bow + 3 * step, bow + 5 * step):
            b.put("DiningChair", x, 15, stuff=STEEL, rot="west" if step == 1 else "east")
            b.put("DiningChair", x, 17, stuff=STEEL, rot="west" if step == 1 else "east")
        b.item("MedicineIndustrial", bow + 2 * step, 18)
        b.item("Apparel_Vacsuit", bow + 2 * step, 14)
        b.put("StandingLamp", door[0] - 2 * step, 17, power_on=True)


def wiring(b):
    """Hidden down every new tube; in the open up the mast, along the catwalk, from the gun platform and on the quay."""
    b.wire((63, 47), (63, 53), (66, 53), (66, 72), (68, 73))   # from the dock plant up the radiator mast
    b.wire((68, 73), (72, 72), hidden=True)               # into the observation pod
    mx, mz = pod(0, 2)
    b.wire((mx, mz), (10, 52), (10, 61), (12, 69), hidden=True)     # the workshop and the fuel hall
    b.wire((12, 69), (9, 69), (9, 67), hidden=True)
    b.wire((9, 69), (9, 70), hidden=True)
    b.wire((12, 69), (15, 69), (15, 68), hidden=True)
    b.wire((15, 69), (15, 70), hidden=True)
    sx, sz = pod(0, 0)
    b.wire((sx, sz), (sx - 4, sz), (14, 30), (14, 28), (7, 28), hidden=True)   # the barracks
    b.wire((sx, sz), (sx, sz - 4), hidden=True)          # down to the barrier under the stores pod
    b.wire((sx, sz - 4), (sx, sz - 6), (40, 24), (40, 18))   # and along the catwalk to the cargo pod
    b.wire((40, 18), (40, 10), hidden=True)
    b.wire((sx, sz - 6), (19, 23), (19, 17))              # and west to the lifeboats
    b.wire((76, 29), (77, 29), (77, 37))                  # the gun platform's generator up to the picket
    b.wire((77, 37), (77, 45), hidden=True)               # and on to its barrier
    b.wire((102, 61), (101, 60), (101, 18))               # the dock plant along the quay


def build():
    lattice = core()
    b = Builder("ninefold_lattice", W, H, in_vacuum=True)
    b.zones(
        defender_cells=[(x + OX, z + OZ) for x, z in lattice.defender_cells] + [(76, 42), (78, 42)],
        attacker_edges=lattice.attacker_edges,
        colony_center=(lattice.colony_center[0] + OX, lattice.colony_center[1] + OZ))
    b.stamp(lattice, OX, OZ)
    approach(b)
    north_side(b)
    greenhouse(b)
    west_wing(b)
    barracks(b)
    cargo_pod(b)
    new_pod(b)
    lifeboats(b)
    picket(b)
    gun_platform(b)
    tank_boom(b)
    outer_dock(b)
    wiring(b)
    return b
