"""What a reader makes of a blueprint, before mapping: things in spawn order at the
cells and facings the game would give them, and terrain and roofs by cell.
Coordinates are the layout's own (x east, z north) and may be negative; the
converter moves them onto the map.

The geometry is Verse.GenAdj's: OccupiedRect and AdjustForRotation.
"""

from dataclasses import dataclass, field


class BlueprintError(Exception):
    """An input the converter cannot read or turn into a valid rwsim-map-1 map."""


@dataclass
class SourceThing:
    """One thing as the input places it: the GenSpawn position and facing, before mapping."""
    def_name: str
    stuff: str | None
    cell: tuple
    rot: int
    # Thing.HitPoints the input sets, absolute; None for full.
    hp: int | None = None
    # The input's spawn chance (PrefabThingData.chance); the converter keeps every thing.
    chance: float = 1.0
    # Where the input says it, for messages: "PrefabDef Outpost things[3] (Wall)".
    origin: str = ""
    # An owner the input names ("neutral" for a KCSG symbol outside the faction); None takes the layout's.
    owner: str | None = None
    # CompRefuelable fuel as a share of capacity the input sets; None leaves the def's initial fuel.
    fuel_ratio: float | None = None
    # What the input records the thing does ("door", "wall"), for a def no table maps.
    hint: str | None = None


# How the input's spawner treats a thing: PrefabUtility.SpawnThing tests GenSpawn.CanSpawnAt
# and turns a def that cannot rotate to its defaultPlacingRot; the mod spawners call
# GenSpawn.Spawn with the facing they read.
SPAWN_PREFAB = "prefab"
SPAWN_DIRECT = "direct"


@dataclass
class SourceLayout:
    """A blueprint read from one input."""
    name: str
    format: str
    # The rect the input declares for the layout, (min_x, min_z, max_x, max_z) inclusive, or None.
    declared_rect: tuple | None
    spawn_rule: str = SPAWN_DIRECT
    things: list = field(default_factory=list)
    # (x, z) -> def name; a later entry for a cell replaces an earlier one, as TerrainGrid.SetTerrain does.
    terrain: dict = field(default_factory=dict)
    foundations: dict = field(default_factory=dict)
    roofs: dict = field(default_factory=dict)
    # Input elements read but not placed, as (origin, reason).
    notes: list = field(default_factory=list)


def rotated(rot, direction):
    """Rot4.Rotated(RotationDirection): None 0, Clockwise 1, Opposite 2, Counterclockwise 3."""
    return (rot + direction) % 4


def adjust_for_rotation(center, size, reference, rot):
    """GenAdj.AdjustForRotation(ref center, ref size, reference, rot): swaps the size for a
    horizontal rot, then moves the centre of an even side by the offset the game's table gives
    for the pair (reference, rot). Returns (center, size)."""
    x, z = center
    sx, sz = size
    if sx == 1 and sz == 1:
        return center, size
    if rot % 2 == 1:
        sx, sz = sz, sx
    dx, dz = _ADJUST_OFFSETS.get((reference, rot), (0, 0))
    if sx % 2 == 0:
        x += dx
    if sz % 2 == 0:
        z += dz
    return (x, z), (sx, sz)


# The offsets of GenAdj.AdjustForRotation by (reference.AsInt, rot.AsInt); every other pair is (0, 0).
_ADJUST_OFFSETS = {
    (0, 1): (0, -1), (0, 2): (-1, -1), (0, 3): (-1, 0),
    (1, 1): (-1, 0), (1, 2): (-1, 1), (1, 3): (0, 1),
    (2, 1): (0, 1), (2, 2): (1, 1), (2, 3): (1, 0),
    (3, 1): (1, 0), (3, 2): (1, -1), (3, 3): (0, -1),
}


def occupied_rect(center, rot, size):
    """GenAdj.OccupiedRect(center, rot, size) as (min_x, min_z, max_x, max_z) inclusive."""
    (x, z), (sx, sz) = adjust_for_rotation(center, size, 0, rot)
    min_x = x - (sx - 1) // 2
    min_z = z - (sz - 1) // 2
    return min_x, min_z, min_x + sx - 1, min_z + sz - 1


def rect_cells(rect):
    min_x, min_z, max_x, max_z = rect
    return [(x, z) for z in range(min_z, max_z + 1) for x in range(min_x, max_x + 1)]


def rotate_local(cell, rot):
    """PrefabUtility.GetAdjustedLocalPosition: a local offset turned by rot (clockwise)."""
    x, z = cell
    if rot == 1:
        return z, -x
    if rot == 2:
        return -x, -z
    if rot == 3:
        return -z, x
    return x, z
