"""Turns a SourceLayout into an rwsim-map-1 document and its report.

The steps, each over the things in the input's spawn order:

1. Resolve each def through the Mapper (mapping.py). An unknown def stops the
   conversion, listing every unknown name at once; a table skip and a def of a
   category no map holds (filth, pawns) are counted and dropped.
2. Spawn: the facing follows the input's spawner (PrefabUtility.SpawnThing turns
   a def that cannot rotate to its defaultPlacingRot; every def that the C++
   loader holds to defaultPlacingRot gets it), and a later thing wipes the
   earlier things under its footprint that GenSpawn.SpawningWipes names. For a
   PrefabDef, GenSpawn.CanSpawnAt's tests at the position cell come first: an
   impassable thing there, or an indestructible thing the new one would wipe,
   keeps the new thing from spawning.
3. Strip every survivor without a combat role (mapping.combat_role).
4. Give each kept thing a legal stuff: the stuff its table entry forces, else
   the input's (through the tables' stuff names) when it can make the def, else
   GenStuff.DefaultStuffFor; hit points as a share of Thing.MaxHitPoints;
   the input's fuel; the owner; the high_value tag.
5. Check the kept footprints. A compatible building can cover one conduit.
6. Frame the map: the rect around the declared layout, the kept footprints,
   terrain and roofs, padded by the margin on every side.
"""

from collections import Counter

from tools.maps import mapping
from tools.maps.catalog import ROT_NAMES, shares_conduit_cell, spawning_wipes
from tools.maps.layout import SPAWN_PREFAB, BlueprintError, occupied_rect, rect_cells
from tools.maps.validate import MAP_FORMAT, OWNERS

REPORT_FORMAT = "rwsim-blueprint-report-1"
DEFAULT_MARGIN = 12
# A role fallback names the vanilla def for a thing whose def nothing maps when the input records
# what it does (Real Ruins' isDoor and actsAsWall).
ROLE_FALLBACKS = ("door", "wall")


class _Placed:
    __slots__ = ("source", "resolution", "info", "rot", "rect")

    def __init__(self, source, resolution, rot, rect):
        self.source = source
        self.resolution = resolution
        self.info = resolution.info
        self.rot = rot
        self.rect = rect


class Report:
    """What happened to each def: every input thing lands in exactly one of mapped, fallback_mapped,
    skipped, stripped, wiped and blocked."""

    def __init__(self, layout, input_path):
        self.layout = layout
        self.input_path = input_path
        self.mapped = Counter()
        self.fallback = {}
        self.skipped = {}
        self.stripped = {}
        self.wiped = Counter()
        self.blocked = Counter()
        self.stuff_defaulted = {}
        self.stuff_dropped = Counter()
        self.hp_clamped = Counter()
        self.chance_kept = 0
        self.terrain = {"mapped": Counter(), "fallback_mapped": {}, "skipped": {}}
        self.roofs = Counter()

    @staticmethod
    def bump(table, key, **fields):
        entry = table.setdefault(key, dict(fields, count=0))
        entry["count"] += 1

    def to_json(self, document, margin):
        counts = {
            "read": len(self.layout.things),
            "kept": len(document.get("things", [])),
            "mapped": sum(self.mapped.values()),
            "fallback_mapped": sum(e["count"] for e in self.fallback.values()),
            "skipped": sum(e["count"] for e in self.skipped.values()),
            "stripped": sum(e["count"] for e in self.stripped.values()),
            "wiped": sum(self.wiped.values()),
            "blocked": sum(self.blocked.values()),
        }
        return {
            "format": REPORT_FORMAT,
            "input": self.input_path,
            "input_format": self.layout.format,
            "layout": self.layout.name,
            "map": {"name": document["name"], "width": document["width"], "height": document["height"],
                    "margin": margin, "things": counts["kept"], "terrain_cells": len(document.get("terrain", [])),
                    "roof_cells": len(document.get("roofs", [])),
                    "foundation_cells": len(document.get("foundations", []))},
            "counts": counts,
            "mapped": dict(sorted(self.mapped.items())),
            "fallback_mapped": dict(sorted(self.fallback.items())),
            "skipped": dict(sorted(self.skipped.items())),
            "stripped": dict(sorted(self.stripped.items())),
            "wiped": dict(sorted(self.wiped.items())),
            "blocked": dict(sorted(self.blocked.items())),
            "stuff_defaulted": dict(sorted(self.stuff_defaulted.items())),
            "stuff_dropped": dict(sorted(self.stuff_dropped.items())),
            "hp_clamped": dict(sorted(self.hp_clamped.items())),
            "chance_kept": self.chance_kept,
            "terrain": {"mapped": dict(sorted(self.terrain["mapped"].items())),
                        "fallback_mapped": dict(sorted(self.terrain["fallback_mapped"].items())),
                        "skipped": dict(sorted(self.terrain["skipped"].items()))},
            "roofs": dict(sorted(self.roofs.items())),
            "notes": [{"where": where, "note": note} for where, note in self.layout.notes],
        }


def convert_layout(layout, catalog, mapper, input_path, owner="defender", margin=DEFAULT_MARGIN, name=None):
    """(document, report) for the layout; raises BlueprintError when it cannot make a valid map."""
    if owner not in OWNERS:
        raise BlueprintError(f"the faction is defender, attacker or neutral, not {owner!r}")
    if margin < 0:
        raise BlueprintError("the margin cannot be negative")
    report = Report(layout, input_path)
    placed = _spawn(layout, mapper, report)
    kept = []
    for thing in placed:
        role = mapping.combat_role(thing.info)
        if role is None:
            report.bump(report.stripped, thing.source.def_name, reason=mapping.strip_reason(thing.info))
        else:
            kept.append(thing)
    _check_shared_cells(kept)
    terrain = _terrain(layout.terrain, mapper, report)
    foundations = _terrain(layout.foundations, mapper, report)
    roofs = dict(layout.roofs)
    for roof in roofs.values():
        report.roofs[roof] += 1

    rects = [thing.rect for thing in kept] + [(x, z, x, z) for x, z in (terrain.keys() | foundations.keys() | roofs.keys())]
    if layout.declared_rect is not None:
        rects.append(layout.declared_rect)
    if not rects:
        raise BlueprintError(f"{input_path}: the layout places nothing")
    min_x = min(r[0] for r in rects)
    min_z = min(r[1] for r in rects)
    max_x = max(r[2] for r in rects)
    max_z = max(r[3] for r in rects)
    dx, dz = margin - min_x, margin - min_z
    width = max_x - min_x + 1 + 2 * margin
    height = max_z - min_z + 1 + 2 * margin

    document = {
        "format": MAP_FORMAT,
        "name": name or layout.name,
        "source": f"{layout.format} {input_path}" + (f" {layout.name}" if layout.name else ""),
        "width": width,
        "height": height,
        "default_terrain": "Soil",
    }
    terrain_entries = [{"x": x + dx, "z": z + dz, "def": d} for (x, z), d in terrain.items() if d != "Soil"]
    if terrain_entries:
        document["terrain"] = sorted(terrain_entries, key=lambda e: (e["z"], e["x"]))
    if foundations:
        document["foundations"] = [{"x": x + dx, "z": z + dz, "def": foundations[x, z]}
                                   for x, z in sorted(foundations, key=lambda cell: (cell[1], cell[0]))]
    roof_entries = [{"x": x + dx, "z": z + dz, "def": d} for (x, z), d in roofs.items()]
    if roof_entries:
        document["roofs"] = sorted(roof_entries, key=lambda e: (e["z"], e["x"]))
    things = [_thing_entry(thing, catalog, mapper, report, owner, dx, dz) for thing in kept]
    if things:
        document["things"] = things
    return document, report.to_json(document, margin)


def _resolve(source, mapper):
    resolution = mapper.resolve_thing(source.def_name)
    if resolution.kind == "unknown" and source.hint in ROLE_FALLBACKS:
        resolution = mapper.resolve_role(source.hint)
    return resolution


def _spawn(layout, mapper, report):
    """The things standing once every input thing has spawned in order, with wipes."""
    unknown = {}
    placed = []
    grid = {}
    for source in layout.things:
        resolution = _resolve(source, mapper)
        if resolution.kind == "unknown":
            unknown.setdefault(source.def_name, []).append(source.origin)
            continue
        if resolution.kind == "skip":
            report.bump(report.skipped, source.def_name, reason=resolution.reason, rule=resolution.rule)
            continue
        info = resolution.info
        if info.category not in mapping.MAP_CATEGORIES:
            report.bump(report.stripped, source.def_name, reason=mapping.strip_reason(info))
            continue
        rot = source.rot
        if (layout.spawn_rule == SPAWN_PREFAB and not info.rotatable) or info.keeps_placing_rot:
            rot = info.default_placing_rot
        thing = _Placed(source, resolution, rot, occupied_rect(source.cell, rot, info.size))
        if layout.spawn_rule == SPAWN_PREFAB and _blocked(thing, grid):
            report.blocked[source.def_name] += 1
            continue
        for cell in rect_cells(thing.rect):
            for old in list(grid.get(cell, ())):
                if spawning_wipes(info, old.info):
                    _remove(old, grid)
                    report.wiped[old.source.def_name] += 1
        for cell in rect_cells(thing.rect):
            grid.setdefault(cell, []).append(thing)
        placed.append(thing)
    if unknown:
        lines = [f"{name} ({len(origins)}: {origins[0]}{', ...' if len(origins) > 1 else ''})"
                 for name, origins in unknown.items()]
        raise BlueprintError("unknown defs with no mapping (add them to a --mapping table):\n  " + "\n  ".join(lines))
    standing = {id(thing) for cell in grid.values() for thing in cell}
    return [thing for thing in placed if id(thing) in standing]


def _blocked(thing, grid):
    """GenSpawn.CanSpawnAt at the position cell (the game tests that one cell for every cell of the
    footprint): no impassable thing stands there, and no thing there that the new one would wipe is
    indestructible. The terrain, affordance and interaction cell tests read the map the prefab
    lands on, which a blueprint does not have."""
    for old in grid.get(thing.source.cell, ()):
        if old.info.passability == "Impassable":
            return True
        if not old.info.destroyable and spawning_wipes(thing.info, old.info):
            return True
    return False


def _remove(thing, grid):
    for cell in rect_cells(thing.rect):
        grid[cell].remove(thing)
        if not grid[cell]:
            del grid[cell]


def _check_shared_cells(kept):
    occupants = {}
    clashes = []
    for thing in kept:
        for cell in rect_cells(thing.rect):
            here = occupants.setdefault(cell, [])
            for other in here:
                if not shares_conduit_cell(thing.info, other.info):
                    clashes.append(f"{thing.source.origin} ({thing.info.name}) overlaps {other.source.origin} "
                                   f"({other.info.name}) at {cell}")
            here.append(thing)
    if clashes:
        shown = clashes[:20]
        more = f"\n  ... and {len(clashes) - 20} more" if len(clashes) > 20 else ""
        raise BlueprintError("kept things share cells with incompatible placements (map or skip one of them with "
                             "--mapping):\n  " + "\n  ".join(shown) + more)


def _stuff(thing, catalog, mapper, report):
    info = thing.info
    given = thing.source.stuff
    if not info.made_from_stuff:
        if given is not None:
            report.stuff_dropped[info.name] += 1
        return None
    if thing.resolution.stuff is not None:
        return thing.resolution.stuff
    if given is not None:
        stuff = mapper.resolve_stuff(given)
        if stuff is not None and catalog.can_make(catalog.thing(stuff), info):
            return stuff
        why = f"{given} cannot make {info.name}" if stuff is not None else f"no stuff maps {given}"
    else:
        why = "the input gives no stuff"
    stuff = catalog.default_stuff_for(info)
    if stuff is None:
        raise BlueprintError(f"{thing.source.origin}: no stuff can make {info.name}")
    report.bump(report.stuff_defaulted, f"{info.name} <- {given or 'none'}", stuff=stuff, reason=why)
    return stuff


def _thing_entry(thing, catalog, mapper, report, owner, dx, dz):
    info = thing.info
    source = thing.source
    stuff = _stuff(thing, catalog, mapper, report)
    if thing.resolution.kind == "vanilla":
        report.mapped[info.name] += 1
    else:
        report.bump(report.fallback, f"{source.def_name} -> {info.name}", rule=thing.resolution.rule)
    if source.chance < 1:
        report.chance_kept += 1
    entry = {"def": info.name}
    if stuff is not None:
        entry["stuff"] = stuff
    entry["x"] = source.cell[0] + dx
    entry["z"] = source.cell[1] + dz
    if thing.rot != 0:
        entry["rot"] = ROT_NAMES[thing.rot]
    entry["faction"] = _owner(info, source, owner)
    if source.hp is not None and info.use_hit_points:
        max_hp = catalog.max_hit_points(info, catalog.thing(stuff) if stuff else None)
        if source.hp >= max_hp:
            if source.hp > max_hp:
                report.hp_clamped[info.name] += 1
        else:
            entry["hp_ratio"] = round(source.hp / max_hp, 6)
    if source.fuel_ratio is not None and info.is_refuelable:
        # CompRefuelable.Refuel stops at fuelCapacity, so a fuelPercent above 1 fills the tank. Its
        # difficulty multiplier (FuelMultiplierCurrentDifficulty) depends on the game's settings,
        # which a blueprint does not carry.
        entry["fuel_ratio"] = min(max(source.fuel_ratio, 0.0), 1.0)
    tag = mapping.value_tag(info)
    if tag is not None:
        entry["value_tag"] = tag
    return entry


def _owner(info, source, owner):
    """Buildings take the layout's owner (Thing.SetFaction where ThingDef.CanHaveFaction), unless
    the input leaves them out of the faction or they are natural rock; plants and items have none."""
    if info.category != "Building" or info.is_natural_rock:
        return "neutral"
    return source.owner or owner


def _terrain(cells, mapper, report):
    terrain = {}
    for cell, name in cells.items():
        resolved, how = mapper.resolve_terrain(name)
        if resolved is None:
            reason = ("temporary terrain, which the sim cannot set" if how == "unsupported"
                      else "no TerrainDef or mapping of this name; the cell keeps the default terrain")
            report.bump(report.terrain["skipped"], name, reason=reason)
            continue
        if how == "vanilla":
            report.terrain["mapped"][name] += 1
        else:
            report.bump(report.terrain["fallback_mapped"], f"{name} -> {resolved}")
        terrain[cell] = resolved
    return terrain
