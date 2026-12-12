"""Generated ground for the large layouts: irregular rock, water, woods and scatter from a seed.

A layout still places its buildings by hand. This fills the country round them: every shape
here is an authored outline roughened by noise, so a seed gives the same cells on any machine.
The noise is integer hashing and plain arithmetic, with no library call whose last digit could
differ between platforms.
"""
import math

from tools.maps.authored.checks import MapView

# What grows or lies on the ground without anyone having built it.
NATURAL = {"Granite", "Slate", "Plant_TreeOak", "Plant_Potato", "ChunkGranite", "ChunkSlate"}


def _mix(seed, x, z):
    """A 32-bit hash of a lattice point."""
    h = (seed * 0x9E3779B1 + x * 0x85EBCA6B + z * 0xC2B2AE35) & 0xFFFFFFFF
    h ^= h >> 15
    h = (h * 0x2C1B3C6D) & 0xFFFFFFFF
    h ^= h >> 12
    h = (h * 0x297A2D39) & 0xFFFFFFFF
    return h ^ (h >> 15)


def chance(seed, x, z):
    """A number in [0, 1) fixed by the seed and the cell."""
    return _mix(seed, x, z) / 4294967296.0


def noise(seed, x, z, grain):
    """Smooth value noise in [0, 1): lattice values `grain` cells apart, eased between."""
    gx, gz = x / grain, z / grain
    x0, z0 = math.floor(gx), math.floor(gz)
    fx, fz = gx - x0, gz - z0
    fx, fz = fx * fx * (3 - 2 * fx), fz * fz * (3 - 2 * fz)
    south = chance(seed, x0, z0) + (chance(seed, x0 + 1, z0) - chance(seed, x0, z0)) * fx
    north = chance(seed, x0, z0 + 1) + (chance(seed, x0 + 1, z0 + 1) - chance(seed, x0, z0 + 1)) * fx
    return south + (north - south) * fz


class Wilds:
    """Shapes for one layout. Each call draws from its own stream, so adding a feature leaves the others alone."""

    def __init__(self, builder, seed):
        self.b, self.seed, self.calls = builder, seed, 0

    def stream(self):
        self.calls += 1
        return self.seed * 1009 + self.calls

    def blob(self, cx, cz, rx, rz, rough=0.3, grain=5):
        """An ellipse with a ragged edge: an outcrop, a pond, a copse."""
        stream = self.stream()
        out = []
        reach_x, reach_z = int(rx * (1 + rough)) + 2, int(rz * (1 + rough)) + 2
        for z in range(int(cz) - reach_z, int(cz) + reach_z + 1):
            for x in range(int(cx) - reach_x, int(cx) + reach_x + 1):
                if not self.b.inside((x, z)):
                    continue
                dx, dz = (x - cx) / rx, (z - cz) / rz
                edge = 1 + rough * (2 * noise(stream, x, z, grain) - 1)
                if dx * dx + dz * dz <= edge * edge:
                    out.append((x, z))
        return out

    def band(self, points, width, wobble=0.0, grain=7):
        """The cells within half a width of a line through the points: a brook, a track, a hedge."""
        stream = self.stream()
        out = set()
        reach = int(width / 2 + wobble) + 2
        for (ax, az), (bx, bz) in zip(points, points[1:]):
            length = (bx - ax) * (bx - ax) + (bz - az) * (bz - az)
            for z in range(min(az, bz) - reach, max(az, bz) + reach + 1):
                for x in range(min(ax, bx) - reach, max(ax, bx) + reach + 1):
                    if not self.b.inside((x, z)):
                        continue
                    along = ((x - ax) * (bx - ax) + (z - az) * (bz - az)) / length if length else 0.0
                    along = min(1.0, max(0.0, along))
                    px, pz = ax + along * (bx - ax), az + along * (bz - az)
                    half = width / 2 + wobble * (2 * noise(stream, x, z, grain) - 1)
                    if (x - px) * (x - px) + (z - pz) * (z - pz) <= half * half:
                        out.add((x, z))
        return sorted(out)

    def scatter(self, cells, share, clump=0.0, grain=9):
        """About `share` of the cells. With clump above nought they gather into thick and thin patches:
        the share runs from (1 - clump) to (1 + clump) times the figure given."""
        stream = self.stream()
        out = []
        for x, z in cells:
            weight = 1 + clump * (2 * noise(stream, x, z, grain) - 1)
            if chance(stream, x, z) < share * weight:
                out.append((x, z))
        return out

    def bare(self, cells=None, margin=0):
        """The cells nothing has been done to: default ground, no roof, no thing, no conduit.

        With a margin, cells that close to a roof or to anything built are left out as well.
        """
        b = self.b
        if cells is None:
            cells = [(x, z) for z in range(b.h) for x in range(b.w)]
        built = set(b.roofs) | {c for c, thing in b.occ.items() if thing["def"] not in NATURAL}
        near = {(x + dx, z + dz) for x, z in built
                for dx in range(-margin, margin + 1) for dz in range(-margin, margin + 1)}
        return [c for c in cells if b.inside(c) and c not in b.terrain and c not in b.roofs
                and c not in b.occ and c not in b.conduits and c not in near]

    def landscape(self, trees, bank, tracts):
        """Finish the wild ground without painting over roads, rooms, fields or posts.

        A tract follows a line through the landscape. Soft ground slows a shortcut,
        leaving the built roads fast. Trees of one species grow together in groves.
        """
        b = self.b
        bare = set(self.bare()) - set(b.defender_cells)
        water = [c for c, terrain in b.terrain.items() if terrain in ("WaterShallow", "WaterDeep")]
        shore = {(x + dx, z + dz) for x, z in water for dx in range(-2, 3) for dz in range(-2, 3)
                 if dx * dx + dz * dz <= 5}
        b.ground(bare & shore, bank)
        for terrain, width, points in tracts:
            cells = self.band(points, width, wobble=width * 0.35, grain=5)
            b.ground([c for c in cells if c in bare and c not in shore], terrain)
        for thing in b.things:
            if thing["def"] == "Plant_TreeOak":
                x, z = thing["x"], thing["z"]
                thing["def"] = trees[0] if (x, z) in shore or noise(self.seed, x, z, 11) > 0.52 else trees[1]

    def fill_pockets(self, kind="Granite"):
        """Rock over every walkable cell that rock or deep water has cut off from the attacker edges.

        The layout's zones have to be set first: the edges are where the flood starts.
        """
        b = self.b
        view = MapView(b.doc())
        reach = view.flood(view.edge_cells())
        cut_off = [(x, z) for z in range(b.h) for x in range(b.w) if view.walkable((x, z)) and (x, z) not in reach]
        b.rock(cut_off, kind)
        return cut_off
