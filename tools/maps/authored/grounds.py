"""What the large layouts share: tilled fields and fences, and the woods and stones that fill bare country.

A large layout sets a whole base into a bigger map with Builder.stamp, places its outworks by
hand, and leaves the rest to a Country: trees and stones scattered from the layout's seed over
whatever ground nothing else has used.
"""
from tools.maps.authored.builder import rect_iter


def frame(rect, depth):
    """The cells of a rect within `depth` of its edge."""
    x0, z0, x1, z1 = rect
    return [(x, z) for x, z in rect_iter(rect) if min(x - x0, x1 - x, z - z0, z1 - z) < depth]


def field(b, rect, kind="Plant_Potato"):
    """Tilled soil with a furrow of the crop in every other row."""
    b.fill(rect, "SoilRich")
    b.crops([(x, z) for x, z in rect_iter(rect) if (z - rect[1]) % 2 == 0], kind)


def fence(b, cells, gaps=(), stuff="WoodLog"):
    """A line of low barricades, left open at the gaps and wherever something already stands."""
    b.barricade([c for c in cells if c not in gaps and c not in b.occ], stuff)


def stock_armory(b, x, z):
    """A seven by five store with its centre aisle clear. The shelves flank loose gear."""
    for dx in (0, 5):
        b.put("Shelf", x + dx, z + 4, stuff="Steel")
    for dx, name in enumerate(("Gun_BoltActionRifle", "Gun_AssaultRifle", "Gun_PumpShotgun")):
        b.items(name, [(x + 2 * dx, z + 3), (x + 2 * dx + 1, z + 3)])
    b.items("Weapon_GrenadeFrag", [(x + 2, z + 4), (x + 3, z + 4)])
    b.items("Apparel_ArmorRecon", [(x + i, z) for i in range(3)])
    b.items("Apparel_SimpleHelmet", [(x + i, z + 1) for i in range(3)], stuff="Steel")
    b.item("Apparel_ShieldBelt", x + 4, z)
    b.item("MeleeWeapon_Mace", x + 5, z, stuff="Steel")
    b.item("MeleeWeapon_LongSword", x + 6, z, stuff="Steel")


def arrival_strips(b, depth=6, spread=12):
    """The ground raiders line up on at each attacker edge, either side of the colony centre."""
    cx, cz = b.colony_center
    strips = {"west": (0, cz - spread, depth, cz + spread), "east": (b.w - 1 - depth, cz - spread, b.w - 1, cz + spread),
              "south": (cx - spread, 0, cx + spread, depth), "north": (cx - spread, b.h - 1 - depth, cx + spread, b.h - 1)}
    return {c for edge in b.attacker_edges for c in rect_iter(strips[edge]) if b.inside(c)}


class Country:
    """Trees and stones over the ground a layout has left bare. The zones have to be set first.

    Nothing grows on the arrival strips, and no tree grows in an `open` rect: a base keeps its
    field of fire clear.
    """

    def __init__(self, b, wilds, open=()):
        self.b, self.wilds = b, wilds
        self.arrivals = arrival_strips(b)
        self.open = self.arrivals | {c for rect in open for c in rect_iter(rect)}

    def bare(self, rect, margin=2):
        """The untouched cells of a rect, off the map's rim and `margin` cells clear of anything built."""
        b = self.b
        return [(x, z) for x, z in self.wilds.bare(rect_iter(rect), margin) if 0 < x < b.w - 1 and 0 < z < b.h - 1]

    def woods(self, rect, share, clump=0.8):
        self.b.trees(self.wilds.scatter([c for c in self.bare(rect) if c not in self.open], share, clump))

    def stones(self, rect, share, kind="ChunkGranite"):
        self.b.chunks(self.wilds.scatter([c for c in self.bare(rect, 1) if c not in self.arrivals], share), kind)
