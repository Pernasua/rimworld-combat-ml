"""Waystation: a large orbital station grown from a seed, on a map of 100 by 80.

Boarders land on the dock at the east edge and cross 22 to 32 cells of open deck to the vac
barrier of the arrivals hall: one gantry with side bays, twin gantries with bridges, a broad
apron or a dog-legged walkway, with barricades on it for cover and an outer guard pod beside it,
which has its own barrier, two defender posts and a gun on the deck outside.

The main body grows west from the arrivals hall: the command module first, then rooms of many
shapes (square rooms, long halls, round pods, octagons, ells) on free walls, each behind an
autodoor in the shared hull, a few at the end of a short tube. It grows round a hub, along a
spine of halls, in a chain or at random. Two or three satellite clusters stand out in the void,
each joined to the station by a pressurised tube or an open catwalk and each with a theme:
engineering, habitat, farm, depot or science. Catwalks run from the dock round to a second
barrier and to one or two hatches on other sides.

Every room is furnished by its role. The armory is the roomy module of the main body fewest
doors from the arrivals hall and the command module: shelves, four to six guns of three or four
kinds, grenades and recon armour, the stock beside the shelves and the armour against the hull.
Every room of 12 cells or more has standing lamps, enough that each of its cells lies within 9
cells of one. More lamps light the dock, the approach, the deck outside each side door and any
catwalk between clusters that boarders can walk onto.

The station is one grid, hidden through every door and tube. Generators stand in the reactor
rooms, on the dock and in power yards out on open deck, enough for the load with a quarter to
spare, and their feeds are exposed wherever they cross open deck. A tank farm, trusses,
radiators, masts, a gun platform and a hulk berthed at the dock fill the void between. Every
seed gives a different station; one seed always gives the same station on any machine.
"""
import collections
import heapq
import math

from tools.maps.authored import checks
from tools.maps.authored.builder import CONDUIT_OK, DECK, NORTH_ONLY, TRANSMITTERS, Builder, rect_iter
from tools.maps.authored.checks import POWER_DRAW, POWER_SUPPLY

STEEL = "Steel"
W, H = 100, 80
DOCK = 7                                    # the dock's width at the east edge
VOID = 4                                    # the least space between two clusters
NORTH, SOUTH, EAST, WEST = (0, 1), (0, -1), (1, 0), (-1, 0)
DIRS = (NORTH, SOUTH, EAST, WEST)
# Module interiors stay in here, so a catwalk can always pass round the station.
BOUNDS = (4, 4, W - DOCK - 4, H - 5)
SHAPES = ("rect", "rect", "rect", "rect", "hall", "pod", "pod", "octagon", "octagon", "ell", "ell")
MASK = (1 << 64) - 1
# What each kind of room holds: (def, how many, stuff). Lamps come later, by the size and shape of each room.
FITTINGS = {
    "command": [("CommsConsole", 1, None), ("Table2x2c", 1, STEEL), ("DiningChair", 3, STEEL), ("Turret_MiniTurret", 1, STEEL),
                ("Apparel_Vacsuit", 2, None), ("Apparel_VacsuitHelmet", 2, None)],
    "arrivals": [("Barricade", 4, STEEL), ("Turret_MiniTurret", 1, STEEL)],
    "reactor": [("ChemfuelPoweredGenerator", 3, None), ("Battery", 3, None), ("Chemfuel", 3, None)],
    "quarters": [("Bed", 4, STEEL), ("Dresser", 2, STEEL), ("ChessTable", 1, STEEL), ("DiningChair", 1, STEEL)],
    "barracks": [("Bed", 6, STEEL), ("Shelf", 1, STEEL), ("Gun_AssaultRifle", 2, None), ("Apparel_ArmorRecon", 2, None),
                 ("Apparel_SimpleHelmet", 1, STEEL)],
    "medbay": [("HospitalBed", 3, STEEL), ("VitalsMonitor", 1, None), ("ShelfSmall", 2, STEEL), ("MedicineIndustrial", 3, None),
               ("MedicineHerbal", 1, None)],
    "cargo": [("Shelf", 3, STEEL), ("Barricade", 3, STEEL), ("Steel", 4, None), ("ComponentIndustrial", 2, None),
              ("Chemfuel", 1, None)],
    "mess": [("Table2x2c", 2, STEEL), ("DiningChair", 6, STEEL), ("ElectricStove", 1, None)],
    "galley": [("ElectricStove", 1, None), ("TableButcher", 1, "WoodLog"), ("Shelf", 2, STEEL), ("ShelfSmall", 1, STEEL)],
    "workshop": [("TableMachining", 1, None), ("ElectricSmithy", 1, None), ("Shelf", 1, STEEL), ("Steel", 3, None),
                 ("ComponentIndustrial", 2, None)],
    "hydroponics": [("HydroponicsBasin", 6, None), ("SunLamp", 1, None)],
    "lab": [("SimpleResearchBench", 2, "WoodLog"), ("DiningChair", 2, STEEL), ("ShelfSmall", 1, STEEL),
            ("ComponentIndustrial", 2, None)],
    "lounge": [("ChessTable", 2, STEEL), ("DiningChair", 4, STEEL), ("Table1x2c", 1, STEEL)],
    "airlock": [("Apparel_Vacsuit", 3, None), ("Apparel_VacsuitHelmet", 3, None), ("ShelfSmall", 1, STEEL),
                ("Barricade", 2, STEEL)],
    "fuel": [("Chemfuel", 6, None), ("Shelf", 2, STEEL), ("Barricade", 2, STEEL)],
    "engine": [("GravEngine", 1, None), ("Battery", 2, None), ("ComponentIndustrial", 2, None)],
    "guard": [("ShelfSmall", 1, STEEL), ("Gun_LMG", 1, None), ("MedicineIndustrial", 1, None)],
}
# The armory's guns, three or four kinds of them a station; see armory_stock.
ARMS = ("Gun_AssaultRifle", "Gun_ChainShotgun", "Gun_LMG", "Gun_SniperRifle", "Gun_HeavySMG", "Gun_PumpShotgun")
ARMORY_CELLS = 24                           # the least floor an armory needs for its stock and a lane through it
# The rooms a cluster's modules become, in order; the main body's list is shuffled. The armory is chosen apart.
THEMES = {
    "main": ["quarters", "mess", "medbay", "workshop", "reactor", "cargo", "lab", "hydroponics", "lounge",
             "galley", "barracks", "quarters", "cargo", "reactor"],
    "engineering": ["reactor", "workshop", "reactor", "fuel", "engine", "cargo"],
    "habitat": ["quarters", "mess", "quarters", "medbay", "lounge", "barracks"],
    "farm": ["hydroponics", "galley", "hydroponics", "cargo", "quarters"],
    "depot": ["cargo", "fuel", "cargo", "airlock", "workshop"],
    "science": ["lab", "medbay", "lab", "hydroponics", "quarters"],
}
ROOMY = {"reactor": 30, "engine": 36, "hydroponics": 28, "mess": 26, "barracks": 34, "workshop": 22, "lab": 20}
LIVED = {"quarters", "barracks", "medbay", "mess", "lounge", "lab", "hydroponics", "galley"}
LOOSE = ("Apparel_", "Gun_", "Weapon_", "MeleeWeapon_", "Medicine", "Steel", "ComponentIndustrial", "Chemfuel")
# What the mod moves onto a shelf of the same room within 6 cells, three stacks to a shelf cell.
SHELVED = ("Gun_", "Weapon_", "MeleeWeapon_", "Medicine")
SHELVES = {"Shelf", "ShelfSmall"}
SHELF_REACH = 36                            # 6 cells, squared
# Defs that keep north, the ones a room cannot do without, and the ones that stand against a wall.
FIXED = NORTH_ONLY | {"GravEngine", "SunLamp"}
VITAL = {"ChemfuelPoweredGenerator", "OxygenPump", "GravEngine"}
WALLED = {"Bed", "HospitalBed", "Shelf", "ShelfSmall", "Dresser", "TableMachining", "ElectricSmithy", "ElectricStove",
          "TableButcher", "SimpleResearchBench", "CommsConsole", "Battery", "ChemfuelPoweredGenerator", "HydroponicsBasin",
          "VitalsMonitor"}
SOLID = {"GravshipHull", "ChemfuelPoweredGenerator", "GravEngine"}
# What closes a room, as the fit-out standard counts rooms: hull, machines no one can walk through, doors.
CLOSED = checks.SOLID | checks.IMPASSABLE | checks.DOORS
LIT_ROOM = 12                               # a room this big or bigger has lamps
LAMP_REACH = 81                             # every cell of it within 9 cells of one, squared
FEED_REACH = 36                             # a consumer within 6 cells of the grid has power, squared


class Dice:
    """The station's own draws: splitmix64 on integers, so a seed gives the same station on any machine."""

    def __init__(self, seed):
        self.state = seed & MASK

    def bits(self):
        self.state = (self.state + 0x9E3779B97F4A7C15) & MASK
        z = self.state
        z = ((z ^ (z >> 30)) * 0xBF58476D1CE4E5B9) & MASK
        z = ((z ^ (z >> 27)) * 0x94D049BB133111EB) & MASK
        return z ^ (z >> 31)

    def below(self, n):
        return self.bits() % n

    def randint(self, lo, hi):
        return lo + self.below(hi - lo + 1)

    def choice(self, seq):
        return seq[self.below(len(seq))]

    def shuffle(self, seq):
        for i in range(len(seq) - 1, 0, -1):
            j = self.below(i + 1)
            seq[i], seq[j] = seq[j], seq[i]
        return seq

    def sample(self, seq, k):
        return self.shuffle(list(seq))[:k]


def box(x0, z0, x1, z1):
    return set(rect_iter((x0, z0, x1, z1)))


def step(cell, d, n=1):
    return (cell[0] + d[0] * n, cell[1] + d[1] * n)


def side(d):
    """The direction a quarter turn from d."""
    return (d[1], d[0])


def dilate(cells, r):
    return {(x + dx, z + dz) for x, z in cells for dx in range(-r, r + 1) for dz in range(-r, r + 1)}


def shape(dice, kind):
    """The interior cells of a module of the kind."""
    if kind in ("hall", "spine"):
        length, beam = dice.randint(9, 13), dice.randint(3, 4)
        w, h = (length, beam) if kind == "spine" or dice.below(2) else (beam, length)
        return box(0, 0, w - 1, h - 1)
    if kind == "pod":
        r2 = dice.choice((10, 13, 17, 20, 26))
        r = math.isqrt(r2)
        return {(x, z) for x in range(-r, r + 1) for z in range(-r, r + 1) if x * x + z * z <= r2}
    if kind == "octagon":
        w, h = dice.randint(6, 10), dice.randint(6, 9)
        cut = 2 if min(w, h) < 8 else 3
        return {(x, z) for x in range(w) for z in range(h) if min(x, w - 1 - x) + min(z, h - 1 - z) >= cut}
    if kind == "ell":
        w, h = dice.randint(7, 11), dice.randint(6, 9)
        nw, nh = dice.randint(3, w - 4), dice.randint(3, h - 3)
        nx, nz = (0 if dice.below(2) else w - nw), (0 if dice.below(2) else h - nh)
        return {(x, z) for x in range(w) for z in range(h) if not (nx <= x < nx + nw and nz <= z < nz + nh)}
    w, h = dice.randint(4, 9), dice.randint(4, 8)
    return box(0, 0, w - 1, h - 1)


def door_slots(cells):
    """Hull cells round the interior where a door fits, as (cell, outward direction): flat hull either side of it."""
    out = []
    for x, z in sorted(cells):
        for dx, dz in DIRS:
            door = (x + dx, z + dz)
            if door in cells or (x + 2 * dx, z + 2 * dz) in cells:
                continue
            if (door[0] + dz, door[1] + dx) in cells or (door[0] - dz, door[1] - dx) in cells:
                continue
            out.append((door, (dx, dz)))
    return out


class Module:
    """A module's interior cells, its cluster and kind, and later its role."""

    def __init__(self, cells, cluster, kind):
        self.cells, self.cluster, self.kind = frozenset(cells), cluster, kind
        self.slots = door_slots(self.cells)
        xs, zs = [x for x, _ in self.cells], [z for _, z in self.cells]
        self.rect = (min(xs), min(zs), max(xs), max(zs))
        self.role, self.pumped = None, False


class Plan:
    """Where everything goes, in cells, before anything is built: the dock, the approach and the guard pod, the
    modules and how they join, the hulk, and the catwalks to the other ways in."""

    def __init__(self, dice):
        self.dice = dice
        self.modules, self.links, self.entrances, self.catwalks = [], [], [], []
        self.close = collections.defaultdict(set)     # cluster -> cells within one of its interiors
        self.near = collections.defaultdict(set)      # cluster -> cells within VOID + 2 of them
        self.boxes, self.blocked, self.doors, self.themes = {}, set(), set(), {}
        self.lay_approach()
        self.grow_station()
        self.lay_catwalks()
        self.assign_roles()

    # ---- the dock, the approach, the guard pod and the hulk -------------------
    def lay_approach(self):
        dice = self.dice
        za = self.za = H // 2 + dice.randint(-6, 6)
        self.length = dice.randint(22, 32)
        bx = self.bx = W - DOCK - 1 - self.length                 # the arrivals barrier
        x0, x1 = bx + 1, W - DOCK - 1
        self.style = dice.choice(("gantry", "twin", "apron", "dogleg"))
        if self.style == "gantry":
            deck = box(x0, za - 1, x1, za + 1)
            for _ in range(dice.randint(1, 2)):
                bay, s = dice.randint(x0 + 5, x1 - 6), dice.choice((-1, 1))
                deck |= box(bay, za + 2 * s, bay + 3, za + 4 * s)
        elif self.style == "twin":
            k = dice.randint(3, 4)
            deck = box(x0, za - k, x0 + 2, za + k) | box(x0, za + k - 1, x1, za + k) | box(x0, za - k, x1, za - k + 1)
            for _ in range(dice.randint(1, 2)):
                x = dice.randint(x0 + 6, x1 - 4)
                deck |= box(x, za - k, x + 1, za + k)
        elif self.style == "apron":
            a, neck = dice.randint(3, 5), dice.randint(2, 4)
            deck = box(x0, za - 1, x0 + neck, za + 1) | box(x0 + neck, za - a, x1, za + a)
        else:
            s, xm = dice.choice((-1, 1)) * dice.randint(4, 7), dice.randint(x0 + 7, x1 - 8)
            deck = box(x0, za - 1, xm + 1, za + 1) | box(xm - 1, za, xm + 1, za + s) | box(xm - 1, za + s - 1, x1, za + s + 1)
        self.approach = deck
        self.mouth = sorted(z for x, z in deck if x == x1)        # where the approach meets the dock
        self.dh = dh = max(dice.randint(7, 10), max(abs(z - za) for z in self.mouth) + 3)
        self.dock = box(W - DOCK, za - dh, W - 1, za + dh)

        # The guard pod: a small room against the approach, its barrier opening onto the deck.
        for attempt in range(500):
            s, w, h = dice.choice((-1, 1)), dice.randint(3, 5), dice.randint(3, 4)
            x = dice.randint(x0 + 4, x1 - w - 3)
            edge = max((z - za) * s for cx, z in deck if x - 1 <= cx <= x + w)
            doors = [cx for cx in range(x, x + w) if (cx, za + edge * s) in deck]
            if not doors:
                continue
            door = (dice.choice(doors), za + (edge + 1) * s)
            cells = box(x, za + (edge + 2) * s, x + w - 1, za + (edge + 1 + h) * s)
            if not dilate(cells, 1) & (deck | self.dock):
                self.pod = {"cells": cells, "door": door, "dir": (0, -s)}
                break
        else:
            raise ValueError("no room for the guard pod")

        # The hulk: an old hull berthed at one end of the dock, open to space, a hatch onto the dock.
        self.hulk = None
        if dice.below(100) < 60:
            s, length, beam = dice.choice((-1, 1)), dice.randint(10, 14), dice.randint(5, 7)
            cells = set()
            for i in range(length):
                taper = max(0, i - (length - 3))
                cells |= {(W - 3 - i, za + (dh + 2 + j) * s) for j in range(taper, beam - taper)}
            hull = dilate(cells, 1) - cells
            hx = dice.randint(W - DOCK + 1, W - 5)
            gaps = {(hx, za + (dh + 1) * s), (hx + 1, za + (dh + 1) * s)}
            foot = cells | hull
            if not dilate(foot, 1) & (deck | dilate(self.pod["cells"], 1)):
                self.hulk = {"cells": cells, "hull": hull, "gaps": gaps, "foot": foot}
        pod = dilate(self.pod["cells"], 1)
        self.reserved = dilate(deck | pod, 4) | dilate(self.dock | (self.hulk["foot"] if self.hulk else set()), 3)

    # ---- modules ------------------------------------------------------------
    def fits(self, cells, cluster):
        """Whether a new interior can go here: in its box, off the approach and the links, one hull clear of its own
        cluster and VOID clear of every other."""
        x0, z0, x1, z1 = self.boxes.get(cluster, BOUNDS)
        if any(not (x0 <= x <= x1 and z0 <= z <= z1) for x, z in cells):
            return False
        if cells & self.blocked or cells & self.close[cluster]:
            return False
        return not any(cells & near for k, near in self.near.items() if k != cluster)

    def clear(self, cells, own):
        """Whether a tube or catwalk can take the cells: no hull on them, nothing of another cluster near."""
        if any(not (1 <= x < W - 1 and 1 <= z < H - 1) for x, z in cells) or cells & self.blocked:
            return False
        if any(cells & close for close in self.close.values()):
            return False
        return not any(cells & near for k, near in self.near.items() if k not in own)

    def door_ok(self, cell):
        return not dilate([cell], 1) & self.doors

    def add(self, cells, cluster, kind):
        self.modules.append(Module(cells, cluster, kind))
        self.close[cluster] |= dilate(cells, 1)
        self.near[cluster] |= dilate(cells, VOID + 2)
        return len(self.modules) - 1

    def attach(self, parent, kind, cluster=None, gap=0, dirs=DIRS, link="hull", width=1):
        """A module of the kind on a free wall of the parent, joined across `gap` cells of tube or catwalk (none: the
        two share the hull and an autodoor). Returns its index, or None where it does not fit."""
        dice, host = self.dice, self.modules[parent]
        cluster = host.cluster if cluster is None else cluster
        slots = [s for s in host.slots if s[1] in dirs and self.door_ok(s[0])]
        if not slots:
            return None
        door, d = dice.choice(slots)
        cells = shape(dice, kind)
        far, _ = dice.choice([s for s in door_slots(cells) if s[1] == (-d[0], -d[1])])
        end = step(door, d, gap + 1) if gap else door
        cells = {(x + end[0] - far[0], z + end[1] - far[1]) for x, z in cells}
        run = [step(door, d, i) for i in range(1, gap + 1)]
        deck = {step(c, side(d), j) for c in run for j in range(-(width // 2), width - width // 2)}
        if not self.fits(cells, cluster) or not self.clear(deck, {host.cluster, cluster}):
            return None
        if gap and not self.door_ok(end):
            return None
        child = self.add(cells, cluster, kind)
        self.doors.update((door, end))
        self.links.append({"kind": link, "ends": (parent, child), "doors": (door, end), "dir": d, "run": run, "deck": deck})
        self.blocked |= dilate(deck, 2)
        return child

    def grow(self, cluster, count, pick=None, tubes=12):
        """Up to count more modules on free walls of the cluster's own; returns how many did not fit."""
        dice = self.dice
        members = [i for i, m in enumerate(self.modules) if m.cluster == cluster]
        for attempt in range(80 * count):
            if count <= 0:
                break
            parent = pick(members) if pick else dice.choice(members)
            gap = dice.randint(2, 3) if dice.below(100) < tubes else 0
            child = self.attach(parent, dice.choice(SHAPES), gap=gap, link="tube" if gap else "hull")
            if child is not None:
                members.append(child)
                count -= 1
        return count

    def grow_station(self):
        dice = self.dice
        total = dice.randint(14, 22)
        sizes = [dice.randint(2, 5) for _ in range(3 if total >= 17 and dice.below(2) else 2)]
        while total - sum(sizes) < 8:
            sizes[sizes.index(max(sizes))] -= 1
        main = total - sum(sizes)
        width = dice.randint(30, 46)
        half = max(10, min(17, main * 120 // width // 2))
        self.boxes[0] = (max(BOUNDS[0], self.bx - width), max(BOUNDS[1], self.za - half), self.bx - 1,
                         min(BOUNDS[3], self.za + half))
        self.place_arrivals()
        self.blocked |= self.reserved
        style = dice.choice(("hub", "spine", "sprawl", "chain"))
        command = {"hub": ("pod", "octagon"), "spine": ("rect", "octagon")}.get(style, ("rect", "octagon", "pod"))
        for attempt in range(400):
            if self.attach(0, dice.choice(command), dirs=(WEST,) if attempt < 300 else (NORTH, SOUTH)) is not None:
                break
        else:
            raise ValueError("no room for the command module")
        count = main - 2
        pick = None
        if style == "spine":
            prev = 1
            for _ in range(dice.randint(2, 3)):
                prev = self.attach(prev, "spine", dirs=(WEST,))
                if prev is None:
                    break
                count -= 1
            spine = [i for i, m in enumerate(self.modules) if m.kind == "spine"]
            pick = (lambda members: dice.choice(spine) if spine and dice.below(100) < 60 else dice.choice(members))
        elif style == "hub":
            pick = (lambda members: 1 if dice.below(100) < 55 else dice.choice(members))
        elif style == "chain":
            pick = (lambda members: dice.choice(members[-3:]) if dice.below(100) < 65 else dice.choice(members))
        self.grow(0, count, pick)
        themes = dice.sample(["engineering", "habitat", "farm", "depot", "science"], len(sizes))
        for k, size in enumerate(sizes):
            self.add_satellite(k + 1, size, themes[k])
        clusters = sorted({m.cluster for m in self.modules})
        for attempt in range(40):
            if len(self.modules) >= total:
                break
            self.grow(dice.choice(clusters), 1)

    def place_arrivals(self):
        dice = self.dice
        for attempt in range(400):
            cells = shape(dice, dice.choice(("rect", "rect", "octagon", "pod")))
            if len(cells) < 30:
                continue
            far, _ = dice.choice([s for s in door_slots(cells) if s[1] == EAST])
            cells = {(x + self.bx - far[0], z + self.za - far[1]) for x, z in cells}
            if self.fits(cells, 0):
                self.add(cells, 0, "arrivals")
                self.doors.add((self.bx, self.za))
                return
        raise ValueError("no room for the arrivals hall")

    def add_satellite(self, cluster, size, theme):
        """A cluster of its own out in the void, on a tube or an open catwalk from the station."""
        dice = self.dice
        for attempt in range(600):
            main = [i for i, m in enumerate(self.modules) if m.cluster == 0]
            moons = [i for i, m in enumerate(self.modules) if m.cluster != 0]
            parent = dice.choice(moons) if moons and dice.below(100) < 30 else dice.choice(main)
            link = "tube" if dice.below(100) < 55 else "catwalk"
            root = self.attach(parent, dice.choice(SHAPES), cluster=cluster, gap=dice.randint(VOID, VOID + 6), link=link,
                               width=1 if link == "tube" else dice.randint(2, 3))
            if root is not None:
                self.themes[cluster] = theme
                self.grow(cluster, size - 1, tubes=8)
                return True
        return False

    # ---- the other ways in -------------------------------------------------------
    def lay_catwalks(self):
        """A second barrier and one or two hatches on the station's other sides, each with a catwalk to the dock."""
        dice = self.dice
        foot = set()
        for m in self.modules:
            foot |= dilate(m.cells, 1)
        for link in self.links:
            if link["kind"] == "tube":
                foot |= dilate(set(link["run"]), 1)
        foot |= dilate(self.pod["cells"], 1)
        if self.hulk:
            foot |= self.hulk["foot"]
        avoid = dilate(foot, 1)
        network = set(self.approach) | self.dock
        sides = dice.shuffle([NORTH, SOUTH, WEST])
        hatches = 2 if dice.below(100) < 60 else 1
        for d in sides:
            kind = "barrier" if not self.entrances else "hatch"
            if kind == "hatch" and len(self.entrances) > hatches:
                break
            options = []
            for i, m in enumerate(self.modules):
                for door, sd in m.slots:
                    if sd != d or not self.door_ok(door):
                        continue
                    lead = [step(door, d, n) for n in (1, 2, 3)]
                    if any(c in foot or c in network or not (1 <= c[0] < W - 1 and 1 <= c[1] < H - 1) for c in lead):
                        continue
                    options.append((-(door[0] * d[0] + door[1] * d[1]), door, i))
            options.sort()
            for _, door, i in dice.shuffle(options[:8]):
                walk = self.route(door, d, network, avoid, foot)
                if walk:
                    self.entrances.append({"kind": kind, "module": i, "door": door, "dir": d})
                    self.doors.add(door)
                    self.catwalks.append(walk)
                    network |= walk
                    break

    def route(self, door, d, network, avoid, foot):
        """A catwalk two cells wide from outside the door to deck the boarders can reach, with as few turns as it
        can manage; None if there is no way through."""
        first, origin = step(door, d), step(door, d, 2)
        best, came = {(origin, d): 0}, {(origin, d): None}
        queue, goal = [(0, origin, d)], None
        while queue:
            cost, cell, h = heapq.heappop(queue)
            if cost > best[(cell, h)]:
                continue
            if cell in network:
                goal = (cell, h)
                break
            for nh in DIRS:
                nxt = step(cell, nh)
                if nh == (-h[0], -h[1]) or not (1 <= nxt[0] < W - 1 and 1 <= nxt[1] < H - 1):
                    continue
                if nxt in avoid and nxt not in network:
                    continue
                more = cost + 1 + (6 if nh != h else 0)
                if more < best.get((nxt, nh), 1 << 30):
                    best[(nxt, nh)] = more
                    came[(nxt, nh)] = (cell, h)
                    heapq.heappush(queue, (more, nxt, nh))
        if goal is None:
            return None
        path = []
        while goal is not None:
            path.append(goal[0])
            goal = came[goal]
        path = [first] + path[::-1]
        walk = set(path)
        for a, c in zip(path, path[1:]):
            wide = side((c[0] - a[0], c[1] - a[1]))
            for cell in (step(a, wide), step(c, wide)):
                if cell not in foot and 1 <= cell[0] < W - 1 and 1 <= cell[1] < H - 1:
                    walk.add(cell)
        return walk

    # ---- what each module is -----------------------------------------------------
    def assign_roles(self):
        dice = self.dice
        self.modules[0].role, self.modules[1].role = "arrivals", "command"
        for cluster in sorted({m.cluster for m in self.modules}):
            theme = self.themes.get(cluster, "main")
            pending = []
            for m in self.modules:
                if m.cluster != cluster or m.role:
                    continue
                if not pending:
                    pending = list(THEMES[theme])
                    if theme == "main":
                        dice.shuffle(pending)
                role = next((r for r in pending if ROOMY.get(r, 0) <= len(m.cells)), "cargo")
                if role in pending:
                    pending.remove(role)
                m.role = role
        # One armory, in the main body as few doors from the arrivals hall and the command module as it can be.
        hops, frontier = {0: 0, 1: 0}, [0, 1]
        while frontier:
            here = frontier.pop(0)
            for link in self.links:
                for a, c in (link["ends"], link["ends"][::-1]):
                    if a == here and c not in hops:
                        hops[c] = hops[here] + 1
                        frontier.append(c)
        body = [i for i, m in enumerate(self.modules) if m.cluster == 0 and i > 1]
        roomy = [i for i in body if len(self.modules[i].cells) >= ARMORY_CELLS]
        if roomy:
            nearest = min(hops[i] for i in roomy)
            self.modules[dice.choice([i for i in roomy if hops[i] == nearest])].role = "armory"
        else:
            self.modules[max(body, key=lambda i: (len(self.modules[i].cells), i))].role = "armory"
        if not any(m.role == "reactor" for m in self.modules):
            big = max((m for m in self.modules if m.role not in ("arrivals", "command", "armory")), key=lambda m: len(m.cells))
            big.role = "reactor"
        for m in self.modules:
            m.pumped = m.role in ("arrivals", "command") or dice.below(100) < (70 if m.role in LIVED else 30)
        for e in self.entrances:
            if e["kind"] == "barrier":
                self.modules[e["module"]].pumped = True


# ---- building -------------------------------------------------------------------
def construct(b, plan):
    """Hull, deck and roof for the modules, tubes and guard pod, the open deck, the hulk, every door and barrier.
    Returns the cells in front of each door and barrier, which stay clear."""
    for m in plan.modules:
        b.pressurise(m.cells)
        if m.role in ("medbay", "lab"):
            b.ground(m.cells, "SterileTile")
        elif m.role in ("reactor", "engine", "armory"):
            b.ground(m.cells, "FineTileSlate")
        elif m.role in ("quarters", "mess", "lounge"):
            b.ground(m.cells, "TileSandstone")
    for link in plan.links:
        if link["kind"] == "tube":
            b.pressurise(link["run"])
    b.pressurise(plan.pod["cells"])
    deck = plan.approach | plan.dock
    for link in plan.links:
        if link["kind"] == "catwalk":
            deck |= link["deck"]
    for walk in plan.catwalks:
        deck |= walk
    b.ground(sorted(deck), DECK)
    # A dashed line from the dock marks the way to the arrivals barrier.
    b.ground([(x, z) for x, z in deck if z == plan.za and x > plan.bx and x % 4 < 2], "GoldTile")
    if plan.hulk:
        b.ground(sorted(plan.hulk["cells"] | plan.hulk["gaps"]), DECK)
        b.wall(sorted(plan.hulk["hull"] - plan.hulk["gaps"]), STEEL)
    keep = set()
    for link in plan.links:
        for door in sorted(set(link["doors"])):
            b.door(door[0], door[1], STEEL, "Autodoor", power_on=True)
            keep.update({step(door, link["dir"]), step(door, link["dir"], -1)})
    openings = [((plan.bx, plan.za), EAST, "barrier"), (plan.pod["door"], plan.pod["dir"], "barrier")]
    openings += [(e["door"], e["dir"], e["kind"]) for e in plan.entrances]
    for door, d, kind in openings:
        if kind == "barrier":
            b.barrier(*door)
        else:
            b.door(door[0], door[1], STEEL, "Autodoor", power_on=True)
        keep.update({step(door, d), step(door, d, -1)})
    return keep


def free_near(b, cells, keep=()):
    """Free cells of the module, nearest its middle first."""
    xs, zs = [x for x, _ in cells], [z for _, z in cells]
    cx, cz = (min(xs) + max(xs)) / 2, (min(zs) + max(zs)) / 2
    free = [c for c in cells if b.at(c) is None and c not in keep]
    return sorted(free, key=lambda c: ((c[0] - cx) ** 2 + (c[1] - cz) ** 2, c))


def against(b, cell):
    """Whether the cell lies against the hull."""
    return any(b.at(step(cell, d)) == b.wall_def for d in DIRS)


def by_door(b, cell):
    return any(b.at(step(cell, d)) in checks.DOORS for d in DIRS)


def joined(cells):
    """Whether the cells are all joined edge to edge."""
    cells = set(cells)
    if not cells:
        return True
    seen, queue = {min(cells)}, [min(cells)]
    while queue:
        cell = queue.pop()
        for nxt in (step(cell, d) for d in DIRS):
            if nxt in cells and nxt not in seen:
                seen.add(nxt)
                queue.append(nxt)
    return seen == cells


def fit(b, dice, cells, keep, name, count, stuff=None, where=None):
    """Up to count of a def on free cells of the module; returns how many fitted.

    Door fronts stay clear, the free floor stays in one piece (so a conduit can always be run
    across it), a machine no one can walk through never shuts any of the floor off, and,
    generators and pumps aside, furniture never takes more than half the floor. Shelves stand
    along the hull; beds, benches and machines go against it where they can. Weapons, grenades
    and medicine lie within reach of the room's shelves, against the hull where they can and no
    more than its shelves hold, and apparel lies against the hull away from the doors, where an
    outfit stand will take its cell.
    """
    inside = set(cells)
    spots = dice.shuffle([(x, z, rot) for x, z in sorted(inside) for rot in ("north", "east")])
    if name in WALLED:
        spots.sort(key=lambda s: all(n in inside for x, z in b.footprint(name, *s)
                                     for n in ((x + 1, z), (x - 1, z), (x, z + 1), (x, z - 1))))
    if name.startswith(SHELVED):
        racks = [c for c in sorted(inside) if b.at(c) in SHELVES]
        stacks = sum(1 for c in inside if (b.at(c) or "").startswith(SHELVED))
        count = min(count, 3 * len(racks) - stacks)
        reach = {s: min(((s[0] - r[0]) ** 2 + (s[1] - r[1]) ** 2 for r in racks), default=99) for s in spots}
        spots = sorted((s for s in spots if reach[s] <= SHELF_REACH), key=lambda s: (not against(b, s[:2]), reach[s]))
    if name.startswith("Apparel_"):
        spots = [s for s in spots if against(b, s[:2]) and not by_door(b, s[:2])]
    if name in SHELVES:                                       # along the hull or not at all
        spots = [s for s in spots if all(against(b, c) for c in b.footprint(name, *s))]
    if name == "SunLamp":                                     # over the basins, as near all of them as it can be
        basins = [c for c in sorted(inside) if b.at(c) == "HydroponicsBasin"]
        spots.sort(key=lambda s: max(((s[0] - x) ** 2 + (s[1] - z) ** 2 for x, z in basins), default=0))
    loose = name.startswith(LOOSE)
    turns = not loose and name not in FIXED
    fitted = 0
    for x, z, rot in spots:
        if fitted >= count:
            break
        if (rot != "north" and not turns) or (where is not None and not where((x, z))):
            continue
        cells = b.footprint(name, x, z, rot)
        if any(c not in inside or c in keep or c in b.conduits or b.at(c) is not None for c in cells):
            continue
        floor = {c for c in inside if b.at(c) is None} - set(cells)
        if name not in VITAL and 2 * len(floor) < len(inside):
            continue
        if not joined(floor):
            continue
        if name in CLOSED and not joined({c for c in inside if b.at(c) not in CLOSED} - set(cells)):
            continue
        if name == "ChemfuelPoweredGenerator":
            b.generator(x, z, name)
        elif name == "Turret_MiniTurret":
            b.turret(x, z)
        elif name == "OxygenPump":
            b.pump(x, z)
        elif loose:
            b.item(name, x, z, stuff)
        else:
            b.put(name, x, z, stuff=stuff, rot=rot)
        fitted += 1
    return fitted


def armory_stock(dice):
    """The armory's fittings, the least it holds first: a shelf, two recon armours on the wall, four guns of three
    or four kinds and a grenade stack; then a second shelf and more guns and grenades where the room has the floor."""
    kinds = dice.sample(ARMS, dice.randint(3, 4))
    guns = kinds + kinds[:4 - len(kinds)]
    more = dice.sample(ARMS, dice.randint(1, 2))
    return ([("Shelf", 1, STEEL), ("Apparel_ArmorRecon", 2, None)] + [(gun, 1, None) for gun in guns]
            + [("Weapon_GrenadeFrag", 1, None), ("Shelf", 1, STEEL)]
            + [(gun, 1, None) for gun in more] + [("Weapon_GrenadeFrag", 1, None)])


def furnish(b, plan, dice, keep):
    """Every module's pump, lamps and fittings, and the guard pod's; returns each module's wiring anchor and the
    pod's. The lamps go in on the bare floor, before anything can take the spots that light the room best."""
    anchors = []
    for m in plan.modules:
        anchors.append(free_near(b, m.cells, keep)[0])
        keep.add(anchors[-1])
    for index, m in enumerate(plan.modules):
        if m.pumped:
            fit(b, dice, m.cells, keep, "OxygenPump", 1)
        light_room(b, sorted(m.cells), keep)
        front = m.rect[2] - 3                                 # the arrivals hall's cover faces the barrier
        for name, count, stuff in armory_stock(dice) if m.role == "armory" else FITTINGS[m.role]:
            where = None
            if m.role == "arrivals":
                where = (lambda c: c[0] >= front) if name == "Barricade" else (lambda c: c[0] < front)
            got = fit(b, dice, m.cells, keep, name, count, stuff, where)
            if name == "Shelf" and got < count:               # no straight run of free hull: small shelves instead
                fit(b, dice, m.cells, keep, "ShelfSmall", 2 * (count - got), stuff, where)
            if name in TRANSMITTERS:                          # wired while the floor round them is still bare
                for cell in sorted(c for c in m.cells if b.at(c) == name):
                    b.wire(anchors[index], cell, hidden=True)
    pod = plan.pod["cells"]
    anchors.append(free_near(b, pod, keep)[0])
    keep.add(anchors[-1])
    fit(b, dice, pod, keep, "OxygenPump", 1)
    light_room(b, sorted(pod), keep)
    for name, count, stuff in FITTINGS["guard"]:
        fit(b, dice, pod, keep, name, count, stuff)
    return anchors


def scatter(b, dice, cells, keep, count, spacing=2):
    """Barricades on up to count of the cells, none in a door's way and none closer than `spacing` to another."""
    placed = []
    for cell in dice.shuffle(sorted(cells)):
        if len(placed) == count:
            break
        if cell in keep or b.at(cell) is not None or cell in b.conduits:
            continue
        if any(max(abs(cell[0] - p[0]), abs(cell[1] - p[1])) < spacing for p in placed):
            continue
        b.barricade([cell], STEEL)
        placed.append(cell)
    return placed


def cover(b, plan, dice, keep):
    """The exposed feed down the approach and over to the guard pod, laid before anything can stand in its way;
    then crates along the approach and on the dock, the gun beside the guard pod, and the hulk's cargo."""
    feed = lay(b, [(plan.bx, plan.za)], {(W - DOCK, z) for z in plan.mouth})
    lay(b, [plan.pod["door"]], set(feed))
    lane = {c for c in plan.approach if c[0] > plan.bx + 2}
    scatter(b, dice, lane, dilate(keep, 1), plan.length // 3 + 1, 3)
    out = step(plan.pod["door"], plan.pod["dir"])
    guns = [c for c in sorted(plan.approach) if 1 <= max(abs(c[0] - out[0]), abs(c[1] - out[1])) <= 2
            and abs(c[0] - out[0]) == 2 and c not in keep and b.at(c) is None and c not in b.conduits]
    if guns:
        gun = dice.choice(guns)
        b.turret(*gun)
        scatter(b, dice, [c for c in plan.approach if max(abs(c[0] - gun[0]), abs(c[1] - gun[1])) == 1], keep, 2, 2)
    yard = {c for c in plan.dock if W - DOCK + 3 <= c[0] <= W - 2}
    for x, z in scatter(b, dice, yard, keep, dice.randint(4, 7), 3)[:3]:
        for crate in ((x, z + 1), (x, z - 1)):
            if crate in plan.dock and b.at(crate) is None:
                b.item(dice.choice(("Steel", "Steel", "ComponentIndustrial", "Chemfuel")), *crate)
                break
    if plan.hulk:
        hold = plan.hulk["cells"] - dilate(plan.hulk["gaps"], 1)
        scatter(b, dice, hold, keep, dice.randint(3, 5), 2)
        for name in ("Steel", "Steel", "ComponentIndustrial", "Chemfuel"):
            spots = [c for c in sorted(hold) if b.at(c) is None]
            if spots:
                b.item(name, *dice.choice(spots))


def site(b, dice, along, out, col=None, ok=None):
    """A rect of void `along` cells wide and `out` deep against open deck and clear of everything else, as a
    function from (depth, across) to cells; None if no such place turns up. With `col`, that column of the
    rect stands on the open deck cell it grows from; with `ok`, only a place it accepts will do."""
    edges = []
    for cell in sorted(b.terrain):
        if cell in b.roofs or b.at(cell) is not None:
            continue
        edges += [(cell, d) for d in DIRS if step(cell, d) not in b.terrain]
    for cell, d in dice.shuffle(edges)[:500]:
        s = side(d)
        shift = dice.randint(1 - along, 0) if col is None else -col
        origin = step(step(cell, d), s, shift)

        def at(i, j, origin=origin, d=d, s=s):
            return step(step(origin, d, i), s, j)

        cells = {at(i, j) for i in range(out) for j in range(along)}
        if any(not (2 <= x < W - 2 and 2 <= z < H - 2) for x, z in cells) or any(c in b.terrain for c in cells):
            continue
        base = {at(-1, j) for j in range(-1, along + 1)}
        ring = dilate(cells, 1) - cells
        if any(c in b.terrain and (c not in base or c in b.roofs or b.at(c) in SOLID) for c in ring):
            continue
        if ok is not None and not ok(at):
            continue
        return at
    return None


def outworks(b, plan, dice):
    """Structure in the void, each on a site off open deck: a tank farm, trusses, radiators and masts, a gun platform."""
    if dice.below(100) < 65:
        along, out = dice.randint(7, 10), dice.randint(5, 6)
        at = site(b, dice, along, out)
        if at:
            b.ground(sorted(at(i, j) for i in range(out) for j in range(along)), DECK)
            tanks = [(i, j) for i in (1, 4) if i + 1 < out for j in range(1, along - 1, 3)]
            for i, j in tanks:
                b.wall(sorted({at(i, j), at(i + 1, j), at(i, j + 1), at(i + 1, j + 1)}), STEEL)
            aisle = [at(i, j) for i in range(out) for j in range(along) if b.at(at(i, j)) is None]
            for cell in dice.sample(aisle, 4):
                b.item("Chemfuel", *cell)
            scatter(b, dice, [c for c in aisle if b.at(c) is None], set(), 2, 3)
    for _ in range(dice.randint(1, 3)):
        kind = dice.choice(("truss", "radiator", "mast"))
        along, out = {"truss": 3, "radiator": 4, "mast": 1}[kind], dice.randint(7, 12)
        spine = {"truss": (1,), "radiator": (1, 2), "mast": (0,)}[kind]
        at = site(b, dice, along, out, col=spine[0])
        if not at:
            continue
        b.ground(sorted(at(i, j) for i in range(out) for j in spine), DECK)
        if kind == "truss":
            b.wall(sorted(at(i, j) for i in range(2, out, 3) for j in (0, 2)), STEEL)
        elif kind == "radiator":
            b.wall(sorted(at(i, j) for i in range(1, out, 2) for j in (0, 3)), STEEL)
        b.put("StandingLamp", *at(out - 1, spine[0]))
    if dice.below(100) < 55:
        at = site(b, dice, 3, 3)
        if at:
            b.ground(sorted(at(i, j) for i in range(3) for j in range(3)), DECK)
            b.turret(*at(1, 1))
            b.barricade([at(2, 0), at(2, 2)], STEEL)


def draw_of(b):
    return sum(POWER_DRAW.get(t["def"], 0) for t in b.things)


def supply_of(b):
    return sum(POWER_SUPPLY.get(t["def"], 0) for t in b.things)


def grid(b, start):
    """The conduits, batteries and generators joined to the start cell."""
    cables = set(b.conduits)
    for t in b.things:
        if t["def"] in TRANSMITTERS:
            cables.update(b.footprint(t["def"], t["x"], t["z"], t.get("rot", "north")))
    seen, queue = {start}, [start]
    while queue:
        cell = queue.pop()
        for nxt in (step(cell, d) for d in DIRS):
            if nxt in cables and nxt not in seen:
                seen.add(nxt)
                queue.append(nxt)
    return seen


def corners(path):
    """The ends of a path and the cells where it turns, as waypoints for Builder.conduit."""
    out = [path[0]]
    for a, here, c in zip(path, path[1:], path[2:]):
        if (here[0] - a[0], here[1] - a[1]) != (c[0] - here[0], c[1] - here[1]):
            out.append(here)
    return out + [path[-1]]


def runs_over(b, cell):
    """Whether an exposed conduit can take the cell: open deck with nothing on it but a machine of the grid, or a
    door or barrier."""
    under = b.at(cell)
    if cell not in b.terrain or (cell in b.roofs and under not in ("Autodoor", "VacBarrier")):
        return False
    return under is None or under in CONDUIT_OK | TRANSMITTERS


def route(b, starts, goals):
    """The shortest run for a conduit from any start to a goal cell over cells it can take, goal first; None if
    there is no way through."""
    came = {s: None for s in starts}
    queue = collections.deque(sorted(starts))
    while queue:
        cell = queue.popleft()
        if cell in goals:
            path = []
            while cell is not None:
                path.append(cell)
                cell = came[cell]
            return path
        for d in DIRS:
            nxt = step(cell, d)
            if nxt not in came and (nxt in goals or runs_over(b, nxt)):
                came[nxt] = cell
                queue.append(nxt)
    return None


def lay(b, starts, goals):
    """An exposed conduit from the nearest start to the nearest goal cell; returns its cells."""
    path = route(b, starts, goals)
    if path is None:
        raise ValueError(f"{b.name}: no open run for a feed from {sorted(starts)[0]}")
    b.conduit(*corners(path))
    return path


def wiring(b, plan, anchors):
    """The grid: hidden through every door and tube, exposed along the open catwalks between clusters."""
    for link in plan.links:
        (a, c), (da, dc) = link["ends"], link["doors"]
        if link["kind"] == "hull":
            b.wire(anchors[a], da, anchors[c], hidden=True)
        elif link["kind"] == "tube":
            b.wire(anchors[a], da, dc, anchors[c], hidden=True)
        else:
            b.wire(anchors[a], da, hidden=True)
            b.conduit(da, dc)
            b.wire(dc, anchors[c], hidden=True)
    b.wire((plan.bx, plan.za), anchors[0], hidden=True)
    for e in plan.entrances:
        b.wire(anchors[e["module"]], e["door"], hidden=True)
    b.wire(plan.pod["door"], anchors[-1], hidden=True)


def plant(b, plan, dice, keep):
    """Generators on the dock, two where they fit and more while the load wants them, then power yards. Each is fed
    into the grid as soon as it stands, so nothing set down later can cut it off."""
    gate = (plan.bx, plan.za)
    blocked = {z + dz for z in plan.mouth for dz in (-1, 0, 1)}
    placed = 0
    for z in range(plan.za - plan.dh + 1, plan.za + plan.dh - 1, 3):
        if placed >= 2 and 4 * supply_of(b) >= 5 * draw_of(b):
            break
        cells = sorted(box(W - DOCK + 1, z, W - DOCK + 2, z + 1))
        if {z, z + 1} & blocked or any(b.at(c) is not None or c in keep or c in b.conduits for c in cells):
            continue
        reach = grid(b, gate)
        if route(b, cells, reach) is None:
            continue
        b.generator(W - DOCK + 1, z, "ChemfuelPoweredGenerator")
        lay(b, cells, reach)
        placed += 1
    yards(b, plan, dice)


def yards(b, plan, dice):
    """Power yards on open deck until the supply beats the load by a quarter: up to four generators in a row on a
    deck of their own, a bus along its inner edge and fuel at its end, each yard only where its feed gets through."""
    gate = (plan.bx, plan.za)
    while 4 * supply_of(b) < 5 * draw_of(b):
        n = min(4, -(-(5 * draw_of(b) - 4 * supply_of(b)) // 4000))
        reach = grid(b, gate)

        def fed(at, n=n, reach=reach):
            return route(b, [c for c in (at(-1, j) for j in range(3 * n + 1)) if runs_over(b, c)], reach) is not None

        at = site(b, dice, 3 * n + 1, 3, ok=fed)
        if at is None:
            break
        b.ground(sorted(at(i, j) for i in range(3) for j in range(3 * n + 1)), DECK)
        for k in range(n):
            corner = min(at(i, j) for i in (1, 2) for j in (3 * k + 1, 3 * k + 2))
            b.generator(corner[0], corner[1], "ChemfuelPoweredGenerator")
        bus = [at(0, j) for j in range(3 * n + 1)]
        b.conduit(bus[0], bus[-1])                           # the yard's bus, in the open
        b.items("Chemfuel", [at(i, 3 * n) for i in (1, 2)])
        lay(b, bus, reach)


def connect(b, plan):
    """A run to anything powered that the grid does not reach within 6 cells: hidden indoors, exposed on open deck."""
    gate = (plan.bx, plan.za)
    reach = grid(b, gate)
    for thing in list(b.things):
        name, x, z = thing["def"], thing["x"], thing["z"]
        if name not in POWER_DRAW or any((x - cx) ** 2 + (z - cz) ** 2 <= FEED_REACH for cx, cz in reach):
            continue
        cells = b.footprint(name, x, z, thing.get("rot", "north"))
        beside = sorted({n for c in cells for n in (step(c, d) for d in DIRS)
                         if n in b.terrain and n not in cells and (b.at(n) is None or b.at(n) in CONDUIT_OK)})
        if (x, z) in b.roofs:
            goal = min(reach, key=lambda c: ((c[0] - x) ** 2 + (c[1] - z) ** 2, c))
            b.wire(beside[0], goal, hidden=True)
        else:
            lay(b, beside, reach)
        reach = grid(b, gate)


# ---- lights ---------------------------------------------------------------------
def disc(r2):
    """The offsets within a squared distance."""
    r = math.isqrt(r2)
    return [(dx, dz) for dx in range(-r, r + 1) for dz in range(-r, r + 1) if dx * dx + dz * dz <= r2]


def rooms(b):
    """Roofed cells joined edge to edge and closed by hull, machines and doors: the rooms the fit-out standard lights."""
    seen, out = set(), []
    for start in sorted(b.roofs):
        if start in seen or b.at(start) in CLOSED:
            continue
        seen.add(start)
        cells, queue = [start], [start]
        while queue:
            cell = queue.pop()
            for nxt in (step(cell, d) for d in DIRS):
                if nxt in b.roofs and nxt not in seen and b.at(nxt) not in CLOSED:
                    seen.add(nxt)
                    cells.append(nxt)
                    queue.append(nxt)
        out.append(sorted(cells))
    return out


def lamps(b, dark, spots, prefer, accept=None):
    """Standing lamps on the spots until every dark cell lies within 9 cells of one, or no spot lights any more.
    Each goes where it lights the most, then where `prefer` likes it best, then nearest the middle of what is still
    dark; `accept` may turn a lamp down once it stands, and it is taken away again. Returns what stays dark."""
    dark = set(dark)
    disk = disc(LAMP_REACH)
    covers = {c: {(c[0] + dx, c[1] + dz) for dx, dz in disk} & dark for c in spots}
    while dark and covers:
        mx, mz = sum(x for x, _ in dark) / len(dark), sum(z for _, z in dark) / len(dark)
        best = max(covers, key=lambda c: (len(covers[c] & dark), prefer(c), -((c[0] - mx) ** 2 + (c[1] - mz) ** 2), c))
        lit = covers.pop(best) & dark
        if not lit:
            break
        if b.at(best) is not None or best in b.conduits:    # a run laid for an earlier lamp took the cell
            continue
        b.put("StandingLamp", *best)
        if accept is not None and not accept(best):
            b.remove(best)
            continue
        dark -= lit
    return dark


def wired(b, cells):
    """Whether every piece of the free floor among the cells still touches the hull, a door or a machine of the
    grid, so a hidden conduit can reach it: pawns walk through a lamp, conduits do not."""
    free, seen = {c for c in cells if b.at(c) is None}, set()
    for start in sorted(free):
        if start in seen:
            continue
        piece, queue = {start}, [start]
        while queue:
            cell = queue.pop()
            for nxt in (step(cell, d) for d in DIRS):
                if nxt in free and nxt not in piece:
                    piece.add(nxt)
                    queue.append(nxt)
        if not any(b.at(step(c, d)) in CONDUIT_OK | TRANSMITTERS for c in piece for d in DIRS):
            return False
        seen |= piece
    return True


def light_room(b, cells, keep):
    """Lamps in a room of 12 cells or more until each of its cells lies within 9 of one: on free cells off the door
    fronts and the conduits, against the hull where that lights as much, and never where one would shut a piece of
    floor off from the wiring."""
    if len(cells) < LIT_ROOM:
        return
    have = [c for c in cells if b.at(c) == "StandingLamp"]
    dark = [c for c in cells if all((c[0] - x) ** 2 + (c[1] - z) ** 2 > LAMP_REACH for x, z in have)]
    spots = [c for c in cells if b.at(c) is None and c not in keep and c not in b.conduits and not by_door(b, c)]
    lamps(b, dark, spots, lambda c: against(b, c), lambda c: wired(b, cells))


def light(b, keep):
    """Every room as the fit-out standard counts rooms, once the modules are furnished: a module is lit as it is
    furnished, so this lights only what that left dark."""
    for cells in rooms(b):
        light_room(b, cells, keep)


def floodlights(b, plan, keep):
    """Lamps over the deck the boarders cross: the dock, the approach, the first cells of each catwalk off a side
    door, and any catwalk between clusters that they can walk onto. Each stands at the rail where that lights as
    much, in reach of the grid or on a run of its own."""
    target = set(plan.approach) | plan.dock
    for e, walk in zip(plan.entrances, plan.catwalks):
        target |= {c for c in walk if max(abs(c[0] - e["door"][0]), abs(c[1] - e["door"][1])) <= 6}
    boarded, queue = set(plan.dock), sorted(plan.dock)
    while queue:
        cell = queue.pop()
        for nxt in (step(cell, d) for d in DIRS):
            if nxt in b.terrain and nxt not in b.roofs and nxt not in boarded:
                boarded.add(nxt)
                queue.append(nxt)
    for link in plan.links:
        if link["kind"] == "catwalk" and link["deck"] & boarded:
            target |= link["deck"]
    reach = grid(b, (plan.bx, plan.za))
    near = disc(FEED_REACH)
    powered = {(x + dx, z + dz) for x, z in reach for dx, dz in near}

    def accept(cell):
        if cell in powered:
            return True
        path = route(b, [n for n in (step(cell, d) for d in DIRS) if runs_over(b, n)], reach)
        if path is None:
            return False
        b.conduit(*corners(path))
        reach.update(path)
        powered.update((x + dx, z + dz) for x, z in path for dx, dz in near)
        return True

    spots = [c for c in sorted(target) if b.at(c) is None and c not in b.roofs and c not in keep
             and c not in b.conduits and not by_door(b, c) and c[0] < W - 1]
    lamps(b, target, spots, lambda c: (c in powered, any(step(c, d) not in b.terrain for d in DIRS)), accept)


def build(seed):
    dice = Dice(seed)
    plan = Plan(dice)
    b = Builder(f"waystation_{seed}", W, H, in_vacuum=True)
    keep = construct(b, plan)
    anchors = furnish(b, plan, dice, keep)
    light(b, keep)                      # before the wiring, which can run round a lamp but not under it
    wiring(b, plan, anchors)
    cover(b, plan, dice, keep)
    outworks(b, plan, dice)
    plant(b, plan, dice, keep)
    connect(b, plan)
    floodlights(b, plan, keep)
    yards(b, plan, dice)

    posts = free_near(b, plan.modules[0].cells, keep)[:3] + free_near(b, plan.modules[1].cells, keep)[:3]
    posts += free_near(b, plan.pod["cells"], keep)[:2]
    for e in plan.entrances:
        if e["kind"] == "barrier" and e["module"] > 1:
            posts += free_near(b, plan.modules[e["module"]].cells, keep)[:2]
    b.zones(defender_cells=posts, attacker_edges=["east"], colony_center=anchors[1])
    return b
