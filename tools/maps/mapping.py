"""Which defs a converted map keeps, and as what.

A def name from a blueprint resolves, in this order, to:

1. an exact entry of a mapping table (the user's --mapping table first, then the
   committed fallback_mapping.json): a vanilla def (with an optional forced stuff)
   or a skip with its reason;
2. the vanilla def of that name in the pack;
3. the first matching pattern of a mapping table (user's first), a
   case-insensitive glob over the def name;
4. the table's def for what the input records the thing does (a "roles" entry,
   for Real Ruins' isDoor and actsAsWall);
5. nothing: an unknown def, which stops the conversion.

A vanilla def found either way is then kept or stripped by its combat role
(combat_role), read from its properties rather than from a list of names.
"""

import fnmatch
import json
from pathlib import Path

from tools.maps.catalog import parse_bool
from tools.maps.layout import BlueprintError

TABLE_FORMAT = "rwsim-blueprint-mapping-1"
COMMITTED_TABLE = Path(__file__).resolve().parent / "fallback_mapping.json"
# The categories validate_map_plan accepts on a map; pawns come from the scenario's teams.
MAP_CATEGORIES = ("Building", "Plant", "Item")
HIGH_VALUE_TAG = "high_value"


class Resolution:
    """What a def name resolves to: kind is "vanilla", "fallback", "skip" or "unknown"."""

    __slots__ = ("kind", "info", "stuff", "reason", "rule")

    def __init__(self, kind, info=None, stuff=None, reason=None, rule=None):
        self.kind = kind
        self.info = info
        # A stuff the mapping entry forces, or None.
        self.stuff = stuff
        # Why a skip skips.
        self.reason = reason
        # The table rule that matched, for the report: "fallback_mapping.json: things.ModWall".
        self.rule = rule


class MappingTable:
    """One rwsim-blueprint-mapping-1 table.

    {"format": "rwsim-blueprint-mapping-1",
     "things": {"ModWall": {"def": "Wall", "stuff": "Steel"}, "ModLamp": {"skip": "why"}},
     "thing_patterns": [{"match": "*wall", "def": "Wall"}],
     "roles": {"door": {"def": "Door"}, "wall": {"def": "Wall"}},
     "stuff": {"ModSteel": "Steel"}, "stuff_patterns": [{"match": "blocks*", "stuff": "BlocksGranite"}],
     "terrain": {"ModFloor": "Concrete"}, "terrain_patterns": [{"match": "*tile*", "terrain": "MetalTile"}]}

    Every member except "format" is optional; "_comment" members are ignored anywhere.
    """

    def __init__(self, data, where, catalog):
        self.where = where
        if not isinstance(data, dict) or data.get("format") != TABLE_FORMAT:
            raise BlueprintError(f"{where}: expected a JSON object with \"format\": \"{TABLE_FORMAT}\"")
        known = {"format", "things", "thing_patterns", "roles", "stuff", "stuff_patterns", "terrain",
                 "terrain_patterns"}
        for key in data:
            if key not in known and not key.startswith("_"):
                raise BlueprintError(f"{where}: unknown member {key!r}")
        self.things = {name: self._thing_entry(entry, f"things.{name}", catalog)
                       for name, entry in _members(data.get("things", {}), f"{where}: things")}
        self.thing_patterns = [(_pattern(entry, f"thing_patterns[{i}]", where),
                                self._thing_entry(entry, f"thing_patterns[{i}]", catalog, pattern=True))
                               for i, entry in enumerate(_list(data.get("thing_patterns", []), where))]
        self.roles = {name: self._thing_entry(entry, f"roles.{name}", catalog)
                      for name, entry in _members(data.get("roles", {}), f"{where}: roles")}
        self.stuff = {name: self._named(value, f"stuff.{name}", catalog.things, "stuff", catalog)
                      for name, value in _members(data.get("stuff", {}), f"{where}: stuff")}
        self.stuff_patterns = [(_pattern(entry, f"stuff_patterns[{i}]", where),
                                self._named(_field(entry, "stuff", f"stuff_patterns[{i}]", where),
                                            f"stuff_patterns[{i}]", catalog.things, "stuff", catalog))
                               for i, entry in enumerate(_list(data.get("stuff_patterns", []), where))]
        self.terrain = {name: self._named(value, f"terrain.{name}", catalog.terrain, "terrain", catalog)
                        for name, value in _members(data.get("terrain", {}), f"{where}: terrain")}
        self.terrain_patterns = [(_pattern(entry, f"terrain_patterns[{i}]", where),
                                  self._named(_field(entry, "terrain", f"terrain_patterns[{i}]", where),
                                              f"terrain_patterns[{i}]", catalog.terrain, "terrain", catalog))
                                 for i, entry in enumerate(_list(data.get("terrain_patterns", []), where))]

    @classmethod
    def load(cls, path, catalog):
        try:
            with open(path, "r", encoding="utf-8") as table_file:
                data = json.load(table_file)
        except OSError as error:
            raise BlueprintError(f"cannot read the mapping table {path}: {error.strerror}") from None
        except json.JSONDecodeError as error:
            raise BlueprintError(f"{path}: {error}") from None
        return cls(data, Path(path).name, catalog)

    def _thing_entry(self, entry, key, catalog, pattern=False):
        where = f"{self.where}: {key}"
        if not isinstance(entry, dict):
            raise BlueprintError(f"{where}: expected an object with \"def\" or \"skip\"")
        allowed = {"def", "stuff", "skip"} | ({"match"} if pattern else set())
        for member in entry:
            if member not in allowed and not member.startswith("_"):
                raise BlueprintError(f"{where}: unknown member {member!r}")
        if ("def" in entry) == ("skip" in entry):
            raise BlueprintError(f"{where}: give exactly one of \"def\" and \"skip\"")
        rule = f"{self.where}: {key}"
        if "skip" in entry:
            if not isinstance(entry["skip"], str) or not entry["skip"]:
                raise BlueprintError(f"{where}: \"skip\" is the reason, a non-empty string")
            if "stuff" in entry:
                raise BlueprintError(f"{where}: a skip takes no stuff")
            return Resolution("skip", reason=entry["skip"], rule=rule)
        info = catalog.thing(entry["def"]) if isinstance(entry["def"], str) else None
        if info is None:
            raise BlueprintError(f"{where}: {entry['def']!r} is not a ThingDef of the pack")
        if info.category not in MAP_CATEGORIES:
            raise BlueprintError(f"{where}: {info.name} is a {info.category}, not a building, plant or item")
        stuff = entry.get("stuff")
        if stuff is not None:
            stuff_info = catalog.thing(stuff) if isinstance(stuff, str) else None
            if stuff_info is None or not catalog.can_make(stuff_info, info):
                raise BlueprintError(f"{where}: {stuff!r} is not a stuff that can make {info.name}")
        return Resolution("fallback", info=info, stuff=stuff, rule=rule)

    def _named(self, value, key, names, kind, catalog):
        where = f"{self.where}: {key}"
        if not isinstance(value, str) or value not in names:
            raise BlueprintError(f"{where}: {value!r} is not a {kind} def of the pack")
        if kind == "stuff" and not catalog.things[value].is_stuff:
            raise BlueprintError(f"{where}: {value} is not a stuff")
        if kind == "terrain" and catalog.terrain_unsupported(value):
            raise BlueprintError(f"{where}: {value} is temporary, which the sim cannot set")
        return value


def _members(value, where):
    if not isinstance(value, dict):
        raise BlueprintError(f"{where}: expected an object")
    return [(key, item) for key, item in value.items() if not key.startswith("_")]


def _list(value, where):
    if not isinstance(value, list):
        raise BlueprintError(f"{where}: the patterns are a list")
    return value


def _field(entry, name, key, where):
    if not isinstance(entry, dict) or name not in entry:
        raise BlueprintError(f"{where}: {key}: expected an object with \"match\" and \"{name}\"")
    return entry[name]


def _pattern(entry, key, where):
    match = entry.get("match") if isinstance(entry, dict) else None
    if not isinstance(match, str) or not match:
        raise BlueprintError(f"{where}: {key}: \"match\" is a non-empty glob")
    return match.lower()


def _matches(pattern, name):
    return fnmatch.fnmatchcase(name.lower(), pattern)


class Mapper:
    """Resolves def names through the mapping tables (in precedence order) and the pack."""

    def __init__(self, catalog, tables):
        self.catalog = catalog
        self.tables = list(tables)

    def resolve_thing(self, name, patterns=True):
        for table in self.tables:
            if name in table.things:
                return table.things[name]
        info = self.catalog.thing(name)
        if info is not None:
            return Resolution("vanilla", info=info)
        if not patterns:
            return Resolution("unknown")
        for table in self.tables:
            for pattern, resolution in table.thing_patterns:
                if _matches(pattern, name):
                    return Resolution(resolution.kind, resolution.info, resolution.stuff, resolution.reason,
                                      f"{resolution.rule} ({pattern})")
        return Resolution("unknown")

    def resolve_role(self, role):
        """The def for a thing nothing maps whose input records what it does ("door", "wall")."""
        for table in self.tables:
            if role in table.roles:
                return table.roles[role]
        return Resolution("unknown")

    def thing_known(self, name, patterns):
        return self.resolve_thing(name, patterns).kind != "unknown"

    def stuff_known(self, name):
        return self.resolve_stuff(name) is not None

    def pawn_kind(self, name):
        return name in self.catalog.pawn_kinds

    def resolve_stuff(self, name):
        """A vanilla stuff for the name, or None when nothing maps it."""
        for table in self.tables:
            if name in table.stuff:
                return table.stuff[name]
        info = self.catalog.thing(name)
        if info is not None:
            return name if info.is_stuff else None
        for table in self.tables:
            for pattern, stuff in table.stuff_patterns:
                if _matches(pattern, name):
                    return stuff
        return None

    def resolve_terrain(self, name):
        """(terrain def or None, how): how is "vanilla", "fallback", "unsupported" or "unknown"."""
        for table in self.tables:
            if name in table.terrain:
                return table.terrain[name], "fallback"
        if self.catalog.is_terrain(name):
            if self.catalog.terrain_unsupported(name):
                return None, "unsupported"
            return name, "vanilla"
        for table in self.tables:
            for pattern, terrain in table.terrain_patterns:
                if _matches(pattern, name):
                    return terrain, "fallback"
        return None, "unknown"


def combat_role(info):
    """Why the fight needs a thing of this def, or None when it is decoration.

    A building is kept when it is a door, a turret or a trap, explodes
    (CompExplosive), makes, stores or transmits power, blocks movement (Impassable or
    PassThroughOnly), or gives cover (ThingDef.Fillage above None, which is what
    CoverGrid registers), unless it is a wall attachment
    (BuildingProperties.isAttachment: a light or sign hung on a wall, standable
    and sharing its cell with whatever stands there). A plant is kept when it
    gives cover (trees, bushes, cacti, stumps). An item is kept when it explodes
    and is not equipment or apparel (chemfuel, mortar shells). Everything
    else (floors, rugs, spots,
    filth, grass, loose items) is decoration: it changes no path,
    cover, line of sight or blast.
    """
    if info.category == "Building":
        if info.is_door:
            return "door"
        if info.is_turret:
            return "turret"
        if parse_bool(info.building.get("isTrap"), False):
            return "trap"
        if info.has_comp("CompProperties_Explosive"):
            return "explosive"
        if info.produces_power or info.has_comp("CompProperties_Battery") or info.ever_transmits_power:
            return "power"
        if info.is_attachment:
            return None
        if info.passability == "Impassable":
            return "wall"
        if info.fillage != "None":
            return "cover"
        if info.passability == "PassThroughOnly":
            return "obstacle"
        return None
    if info.category == "Plant":
        return "cover" if info.fillage != "None" else None
    if info.category == "Item":
        if info.has_comp("CompProperties_Explosive") and not info.is_equipment_or_apparel:
            return "explosive"
        return None
    return None


def strip_reason(info):
    """Why a def without a combat role is left out."""
    if info.category not in MAP_CATEGORIES:
        return f"a {info.category} thing does not belong to a map"
    if info.category == "Plant":
        return "a plant that gives no cover"
    if info.category == "Item":
        return "an item that does not explode"
    if info.is_attachment:
        return "a wall attachment: it hangs on a wall and blocks nothing"
    return "decoration: standable, no cover and no combat comp"


def value_tag(info):
    """The env's high_value tag for power (generators and batteries) and for work tables, as the
    raid arenas tag their generator and battery."""
    if info.produces_power or info.has_comp("CompProperties_Battery") or info.takes_bills:
        return HIGH_VALUE_TAG
    return None
