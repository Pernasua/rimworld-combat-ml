"""The on-disk blueprint splits and the defs a converted map may name.

The pack (docs/data-pack.md) holds each def as its resolved XML, values as
strings. ThingInfo reads the fields the converter's rules need and computes the
derived ThingDef properties the C++ loader and the game test (Fillage,
MadeFromStuff, IsEdifice, IsDoor, StuffProperties.CanMake, ...), with the C#
field defaults where the XML leaves a field out.
"""

import argparse
import json
import re
import struct
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
DEFAULT_PACK = REPO_ROOT / "data" / "packs" / "vanilla.json"
PACK_FORMAT = "rwsim-defs-1"
MAP_SPLITS = ("train", "eval")

# Rot4.AsInt order; rwsim-map-1 spells the facings in lowercase.
ROT_NAMES = ("north", "east", "south", "west")

# ThingDef.IsDoor (Building_Door and its subclasses), the list ThingDef::is_door holds.
DOOR_CLASSES = frozenset({"Building_Door", "Building_SupportedDoor", "Building_MultiTileDoor",
                          "Building_HackableDoor", "Building_JammedDoor", "Building_VacBarrier"})
# CompPowerTrader and its subclasses, the comps world/power_trader.cpp treats as a CompPowerTrader.
POWER_TRADER_CLASSES = frozenset({"CompPowerTrader", "CompPowerPlant", "CompPowerPlantAncientReactor",
                                  "CompPowerPlantElectroharvester", "CompPowerPlantGravcore", "CompPowerPlantSolar",
                                  "CompPowerPlantSteam", "CompPowerPlantWater", "CompPowerPlantWind"})
# GenStuff.DefaultStuffFor's fixed preference for a building, before the first allowed stuff.
DEFAULT_STUFF_ORDER = ("WoodLog", "Steel", "Plasteel", "BlocksGranite", "Cloth", "Leather_Plain")


class CatalogError(Exception):
    """A pack or corpus input cannot be used."""


def map_paths(split, data_dir=REPO_ROOT / "data", include_local_odyssey=False, include_beeteedubs=False, collection=None):
    """A corpus split's .json maps in stable order, relative to data_dir. A collection is a corpus of its
    own under maps/<collection>/<split>: it replaces the ground corpus and takes no includes."""
    if split not in MAP_SPLITS:
        raise CatalogError(f"unknown map split {split!r}; choose train or eval")
    data_dir = Path(data_dir)
    if collection is not None:
        if not re.fullmatch(r"[a-z0-9_]+", collection) or collection in MAP_SPLITS:
            raise CatalogError(f"a collection name is lowercase letters, digits and underscores, not {collection!r}")
        if include_local_odyssey or include_beeteedubs:
            raise CatalogError("a collection takes no includes")
        directory = data_dir / "maps" / collection / split
        return tuple(path.relative_to(data_dir) for path in sorted(directory.glob("*.json")) if path.is_file())
    paths = [path.relative_to(data_dir) for path in sorted((data_dir / "maps" / split).glob("*.json"))
             if path.is_file()]
    for include, collection in ((include_local_odyssey, "local_odyssey"), (include_beeteedubs, "beeteedubs")):
        if include:
            directory = data_dir / "maps" / collection / split
            paths.extend(path.relative_to(data_dir) for path in sorted(directory.glob("*.json")) if path.is_file())
    return tuple(paths)


def corpus_scenarios(split, template, transforms, data_dir=REPO_ROOT / "data", include_local_odyssey=False, include_beeteedubs=False,
                     collection=None):
    """Apply a raid scenario's teams and rules to every selected map and transform."""
    if not isinstance(template, dict) or template.get("format") != "rwsim-scenario-1" or not isinstance(
            template.get("raid"), dict):
        raise CatalogError("expected an rwsim-scenario-1 raid template")
    name = template.get("name")
    if not isinstance(name, str) or not re.fullmatch(r"[A-Za-z0-9_-]+", name):
        raise CatalogError("the raid template needs a name made of letters, digits, underscores or hyphens")
    # Arrival uses the layout's attacker edges, which turn with the map.
    raid = {key: value for key, value in template["raid"].items() if key != "edges"}
    for path in map_paths(split, data_dir, include_local_odyssey, include_beeteedubs, collection):
        # The two armories share geometry. Only the CE pack makes the vests from steel.
        if collection == "gear" and ("_ce_" in path.stem) != (template.get("ruleset") == "combat_extended"):
            continue
        for transform in transforms:
            yield template | {
                "name": f"{name}_{path.stem}_t{transform}",
                "map": {"map_file": path.as_posix(), "dihedral_transform": transform},
                "raid": raid,
            }


def main(argv=None):
    parser = argparse.ArgumentParser(description="List a blueprint split or generate its raid scenarios.")
    parser.add_argument("split", choices=MAP_SPLITS)
    parser.add_argument("--data", type=Path, default=REPO_ROOT / "data")
    parser.add_argument("--include-local-odyssey", action="store_true",
                        help="also include locally imported Odyssey prefabs under data/maps/local_odyssey/<split>")
    parser.add_argument("--include-beeteedubs", action="store_true",
                        help="also include Beeteedubs maps under data/maps/beeteedubs/<split>")
    parser.add_argument("--collection", help="use a separate corpus, e.g. orbital, large or gear")
    parser.add_argument("--template", type=Path, help="rwsim-scenario-1 raid providing the teams and rules")
    parser.add_argument("--out", type=Path, help="directory for generated scenario JSON")
    parser.add_argument("--transforms", type=int, choices=range(8), nargs="+", default=list(range(8)))
    args = parser.parse_args(argv)
    if bool(args.template) != bool(args.out):
        parser.error("--template and --out must be used together")
    try:
        if args.template is None:
            for path in map_paths(args.split, args.data, include_local_odyssey=args.include_local_odyssey,
                                  include_beeteedubs=args.include_beeteedubs, collection=args.collection):
                print(path.as_posix())
            return
        template = json.loads(args.template.read_text(encoding="utf-8"))
        scenarios = list(corpus_scenarios(args.split, template, args.transforms, args.data,
                                          include_local_odyssey=args.include_local_odyssey,
                                          include_beeteedubs=args.include_beeteedubs, collection=args.collection))
        if not scenarios:
            raise CatalogError(f"no maps in {args.data / 'maps' / args.split}")
        args.out.mkdir(parents=True, exist_ok=True)
        for scenario in scenarios:
            path = args.out / f"{scenario['name']}.json"
            path.write_text(json.dumps(scenario, indent=2) + "\n", encoding="utf-8")
        print(f"wrote {len(scenarios)} scenarios from {args.split} to {args.out}")
    except (OSError, ValueError, CatalogError) as error:
        parser.exit(1, f"catalog: {error}\n")


def f32(value):
    """The value rounded to a C# float, for the stat arithmetic the game does in float32."""
    return struct.unpack("<f", struct.pack("<f", value))[0]


def parse_bool(text, default):
    """bool.Parse, which ignores case; an absent field keeps its C# default."""
    if text is None:
        return default
    lowered = text.strip().lower()
    if lowered not in ("true", "false"):
        raise CatalogError(f"not a bool: {text!r}")
    return lowered == "true"


def parse_rot(text):
    """A Rot4 from its XML name (North, East, South, West, any case) or its number."""
    key = text.strip().lower()
    if key in ROT_NAMES:
        return ROT_NAMES.index(key)
    if key.lstrip("-").isdigit():
        return int(key) % 4
    raise ValueError(f"not a rotation: {text!r}")


def parse_int_vec2(text):
    """IntVec2.FromString: "(x,z)"."""
    parts = text.strip().lstrip("(").rstrip(")").split(",")
    if len(parts) != 2:
        raise ValueError(f"not an IntVec2: {text!r}")
    return int(parts[0]), int(parts[1])


class ThingInfo:
    """One ThingDef of the pack, with the derived properties the converter reads."""

    def __init__(self, raw):
        self.raw = raw
        self.name = raw["defName"]
        self.category = raw.get("category", "None")
        self.thing_class = raw.get("thingClass", "Thing")
        self.size = parse_int_vec2(raw.get("size", "(1,1)"))
        self.rotatable = parse_bool(raw.get("rotatable"), True)
        self.default_placing_rot = parse_rot(raw.get("defaultPlacingRot", "North"))
        self.stuff_categories = tuple(raw.get("stuffCategories") or ())
        stuff_props = raw.get("stuffProps")
        # An empty element (Combat Extended gives the chunks <stuffProps />) is a StuffProperties of its
        # defaults, as DirectXmlToObject and the C++ binder make it.
        if isinstance(stuff_props, str):
            stuff_props = {}
        self.stuff_props_categories = None if stuff_props is None else tuple(stuff_props.get("categories") or ())
        self.default_stuff = raw.get("defaultStuff")
        self.passability = raw.get("passability", "Standable")
        self.fill_percent = float(raw.get("fillPercent", "0"))
        self.use_hit_points = parse_bool(raw.get("useHitPoints"), True)
        self.destroyable = parse_bool(raw.get("destroyable"), True)
        self.wipes_plants = parse_bool(raw.get("wipesPlants"), False)
        self.block_plants = parse_bool(raw.get("blockPlants"), False)
        self.surface_type = raw.get("surfaceType", "None")
        self.altitude_layer = raw.get("altitudeLayer", "Item")
        self.blocks_altitudes = tuple(raw.get("blocksAltitudes") or ())
        # ThingDef.PostLoad gives every building a BuildingProperties.
        building = raw.get("building")
        if building is None and self.category == "Building":
            building = {}
        self.building = building
        self.comps = tuple(raw.get("comps") or ())
        self.inspector_tabs = tuple(raw.get("inspectorTabs") or ())
        self.stat_bases = raw.get("statBases") or {}

    def __repr__(self):
        return f"<ThingInfo {self.name}>"

    # ThingDef and BuildableDef properties.
    @property
    def made_from_stuff(self):
        return bool(self.stuff_categories)

    @property
    def is_stuff(self):
        return self.stuff_props_categories is not None

    @property
    def is_door(self):
        return self.thing_class in DOOR_CLASSES

    @property
    def is_edifice(self):
        return self.category == "Building" and parse_bool(self.building.get("isEdifice"), True)

    @property
    def is_natural_rock(self):
        return self.building is not None and parse_bool(self.building.get("isNaturalRock"), False)

    @property
    def is_attachment(self):
        return self.building is not None and parse_bool(self.building.get("isAttachment"), False)

    @property
    def fillage(self):
        """ThingDef.Fillage: None below 0.01, Full above 0.99, Partial between."""
        if self.fill_percent < 0.01:
            return "None"
        return "Full" if self.fill_percent > 0.99 else "Partial"

    @property
    def is_turret(self):
        """A building that carries a turret gun (BuildingProperties.turretGunDef)."""
        return self.building is not None and "turretGunDef" in self.building

    @property
    def keeps_placing_rot(self):
        """Whether the C++ loader holds the def to defaultPlacingRot (Gravship.GetPlacementValues):
        it cannot rotate and is square or not a building."""
        return not self.rotatable and (self.size[0] == self.size[1] or self.category != "Building")

    def comp_classes(self):
        """The CompProperties class and the comp class of each comp, as the XML names them."""
        return [(comp.get("@Class"), comp.get("compClass")) for comp in self.comps if isinstance(comp, dict)]

    def has_comp(self, props_class):
        return any(props == props_class for props, _ in self.comp_classes())

    @property
    def has_power_trader(self):
        return any(comp in POWER_TRADER_CLASSES for _, comp in self.comp_classes())

    @property
    def is_power_conduit(self):
        return self.building is not None and parse_bool(self.building.get("isPowerConduit"), False)

    @property
    def ever_transmits_power(self):
        return any(isinstance(comp, dict)
                   and comp.get("@Class") in ("CompProperties_Power", "CompProperties_Battery")
                   and parse_bool(comp.get("transmitsPower"), False) for comp in self.comps)

    @property
    def produces_power(self):
        """A CompProperties_Power whose basePowerConsumption is negative: a generator."""
        for comp in self.comps:
            if isinstance(comp, dict) and comp.get("@Class") == "CompProperties_Power":
                if float(comp.get("basePowerConsumption", "0")) < 0:
                    return True
        return False

    @property
    def is_refuelable(self):
        return self.has_comp("CompProperties_Refuelable")

    @property
    def is_equipment_or_apparel(self):
        return "equipmentType" in self.raw or "apparel" in self.raw

    @property
    def takes_bills(self):
        """A work table: the bills tab (ITab_Bills) is what makes a building take bills."""
        return "ITab_Bills" in self.inspector_tabs

    def blocks_planting(self):
        """ThingDef.BlocksPlanting with canWipePlants false."""
        if self.building is not None and ("sowTag" in self.building or self.is_attachment):
            return False
        return self.block_plants or self.category == "Plant" or self.fillage != "None" or self.is_edifice


def spawning_wipes(new, old, ignore_destroyable=False):
    """GenSpawn.SpawningWipes for the ThingDefs represented in a map plan."""
    if new.category in ("Attachment", "Mote", "Filth", "Projectile"):
        return False
    if not ignore_destroyable and not old.destroyable:
        return False
    if new.category == "Plant":
        return False
    if new.category == "PsychicEmitter":
        return old.category == "PsychicEmitter"
    if old.category == "Filth" and new.passability != "Standable":
        return True
    if old.category == "Item" and new.passability == "Impassable" and new.surface_type == "None":
        return True
    if new.ever_transmits_power and old.is_power_conduit:
        return True
    if new.wipes_plants and new.category == "Building" and old.category == "Plant":
        return True
    if new.blocks_planting() and old.category == "Plant":
        return True
    if new.is_edifice and (old.category == "PsychicEmitter" or old.is_edifice):
        return True
    return old.altitude_layer in new.blocks_altitudes or new.altitude_layer in old.blocks_altitudes


def shares_conduit_cell(first, second):
    if first.is_power_conduit == second.is_power_conduit:
        return False
    surface = second if first.is_power_conduit else first
    return (surface.category == "Building" and not surface.ever_transmits_power
            and not spawning_wipes(first, second, ignore_destroyable=True)
            and not spawning_wipes(second, first, ignore_destroyable=True))


class DefCatalog:
    """The ThingDefs, TerrainDefs and RoofDefs of one pack."""

    def __init__(self, pack, where="pack"):
        if pack.get("format") != PACK_FORMAT:
            raise CatalogError(f"{where}: expected format {PACK_FORMAT!r}, found {pack.get('format')!r}")
        defs = pack.get("defs") or {}
        self.things = {}
        for raw in defs.get("ThingDef") or ():
            self.things.setdefault(raw["defName"], ThingInfo(raw))
        self.terrain = {raw["defName"]: raw for raw in defs.get("TerrainDef") or ()}
        self.roofs = {raw["defName"]: raw for raw in defs.get("RoofDef") or ()}
        self.stat_defaults = {raw["defName"]: raw for raw in defs.get("StatDef") or ()}
        self.pawn_kinds = {raw["defName"] for raw in defs.get("PawnKindDef") or ()}
        # GenStuff.StuffDefs: the stuffs in DefDatabase order, which the pack keeps.
        self.stuffs = [info for info in self.things.values() if info.is_stuff]

    @classmethod
    def load(cls, path=DEFAULT_PACK):
        path = Path(path)
        try:
            with open(path, "r", encoding="utf-8") as pack_file:
                pack = json.load(pack_file)
        except OSError as error:
            raise CatalogError(f"cannot read the pack {path}: {error.strerror}; scripts/check.sh generates it") \
                from None
        except json.JSONDecodeError as error:
            raise CatalogError(f"{path}: {error}") from None
        return cls(pack, str(path))

    def thing(self, name):
        return self.things.get(name)

    def turret_gun_uses_ammo(self, thing):
        """A turret whose gun has CompProperties_AmmoUser (Combat Extended's Building_TurretGunCE guns), the
        things ammo_ratio applies to (map_file.hpp turret_gun_uses_ammo)."""
        gun = self.things.get(thing.building.get("turretGunDef")) if thing.is_turret else None
        return gun is not None and gun.has_comp("CombatExtended.CompProperties_AmmoUser")

    def is_terrain(self, name):
        return name in self.terrain

    def terrain_unsupported(self, name):
        return parse_bool(self.terrain[name].get("temporary"), False)

    def is_foundation(self, name):
        return parse_bool(self.terrain[name].get("isFoundation"), False)

    @staticmethod
    def can_make(stuff, thing):
        """StuffProperties.CanMake: the def is made from stuff and accepts one of the stuff's categories."""
        if not thing.made_from_stuff or not stuff.is_stuff:
            return False
        return any(category in stuff.stuff_props_categories for category in thing.stuff_categories)

    def default_stuff_for(self, thing):
        """GenStuff.DefaultStuffFor for a building, plant or item: the def's defaultStuff, else the
        first of WoodLog, Steel, Plasteel, BlocksGranite, Cloth and Leather_Plain that can make it,
        else the first stuff in def order that can. (The melee weapon and apparel preferences
        come first in the game; no map thing is either.)"""
        if not thing.made_from_stuff:
            return None
        if thing.default_stuff is not None and thing.default_stuff in self.things:
            return thing.default_stuff
        for name in DEFAULT_STUFF_ORDER:
            stuff = self.things.get(name)
            if stuff is not None and self.can_make(stuff, thing):
                return name
        for stuff in self.stuffs:
            if self.can_make(stuff, thing):
                return stuff.name
        return None

    def max_hit_points(self, thing, stuff):
        """Thing.MaxHitPoints for a building or item made fresh (no quality): the MaxHitPoints stat,
        its base plus the stuff's offset times the stuff's factor (StatWorker.GetValueUnfinalized),
        then StatWorker.FinalizeValue's roundToFiveOver, roundValue and minValue, rounded to an int."""
        stat = self.stat_defaults.get("MaxHitPoints", {})
        value = f32(float(thing.stat_bases.get("MaxHitPoints", stat.get("defaultBaseValue", "100"))))
        if stuff is not None:
            props = stuff.raw.get("stuffProps") or {}
            value = f32(value + float((props.get("statOffsets") or {}).get("MaxHitPoints", "0")))
            value = f32(value * float((props.get("statFactors") or {}).get("MaxHitPoints", "1")))
        if abs(value) > float(stat.get("roundToFiveOver", "inf")):
            value = f32(_round_half_even(value / 5.0) * 5.0)
        value = float(_round_half_even(value))
        value = max(value, float(stat.get("minValue", "-inf")))
        return int(_round_half_even(value))


def _round_half_even(value):
    """Mathf.Round and Mathf.RoundToInt: Math.Round, to even on a tie."""
    return round(value)


if __name__ == "__main__":
    main()
