"""What the drawing needs from the defs: footprints, structure categories, turret ranges, colors, labels, flights.

The replay names defs; their size, what they are and how far a turret shoots
live in the rwsim-defs-1 pack (docs/data-pack.md), read through
tools/maps/catalog.py. A fight on overlay packs names them in its scenario
(mod_packs); the pack is then that pack set, the overlays read from the
vanilla pack's folder and layered on it as the simulator layers them
(tools/defs/pack_set.py). The replay records the source hash of the vanilla
pack it was made with; a different pack is still used (footprints and
categories rarely change) and the difference is shown on the page as a note.
A def the pack lacks stops the viewer, except a corpse's, which the game
makes at run time (ThingDefGenerator_Corpses) and the drawing does not need.

The structure flags are the env's reward tags (env/reward.hpp reward_tag and
RewardTracker::structure_tags), read from the def: a turret carries a turret
gun, a door is a Building_Door, a wall is an impassable edifice that is no
turret, cover is a passable thing that is no door with fillPercent of at least
kCoverFillPercent (0.2), power is a CompPowerTrader or a battery, explosive is
a CompExplosive, and flammable is a Flammability stat above 0 from the def's
base, its stuff's offset and its stuff's factor
(StatWorker.GetValueUnfinalized; the env reads Thing.FlammableNow).

The full suite's things get classes of their own: an ethereal thing (a
PawnFlyer, the skipshield) is not drawn as a thing (its flight or its bubble
is), a building with a projectile interceptor is a projector (the burnout
low-shield) and an impassable building with a CompLifespan is a raised rock
(Wallraise's RaisedRocks). A flight is drawn with its flyer def's
PawnFlyerProperties (progressCurve, heightFactor), abilities, hediffs and
pack apparel with their labels.
"""

import json
from pathlib import Path

from tools.defs.pack_set import PackSetError, load_pack_set
from tools.maps.catalog import DEFAULT_PACK, CatalogError, DefCatalog
from tools.maps.layout import occupied_rect

from tools.replay.model import REWARD_TAGS

COVER_FILL_PERCENT = 0.2
FLAG = {name: 1 << bit for bit, name in enumerate(REWARD_TAGS)}

# Natural terrain has textures, not colors; these stand in for them (light theme, RGB). A floor's TerrainDef.color is
# used as it is; water and anything else unlisted are told apart by their properties (terrain_color).
NATURAL_TERRAIN_COLORS = {
    "Soil": (204, 186, 150), "SoilRich": (170, 146, 112), "GrasslandSoil": (196, 186, 140),
    "GlowforestSoil": (150, 170, 150), "MossyTerrain": (162, 178, 128), "MarshyTerrain": (160, 170, 128),
    "Marsh": (128, 148, 116), "Riverbank": (188, 172, 136), "Gravel": (192, 186, 172), "Sand": (230, 214, 166),
    "SoftSand": (236, 220, 176), "Mud": (156, 134, 104), "Ice": (222, 234, 242), "ThinIce": (206, 224, 236),
    "DryLakeBed": (206, 196, 166), "VolcanicRock": (116, 110, 110), "VolcanicRock_Smooth": (130, 124, 124),
    "CooledLava": (96, 90, 90), "LavaShallow": (226, 96, 48), "LavaDeep": (204, 64, 32),
}
WATER_SHALLOW = (146, 186, 222)
WATER_DEEP = (96, 140, 198)
BARE_GROUND = (176, 170, 160)
FERTILE_GROUND = (204, 186, 150)


class DefsError(Exception):
    """The pack cannot be read or lacks a def the replay names."""


def parse_color(text):
    """GenColor.FromString: "(r,g,b)" or "(r,g,b,a)", components over 1 read as 0 to 255; as an RGB tuple."""
    parts = [float(p) for p in text.strip().lstrip("(").rstrip(")").split(",")]
    if len(parts) not in (3, 4):
        raise ValueError(f"not a color: {text!r}")
    scale = 1.0 if any(p > 1.0 for p in parts[:3]) else 255.0
    return tuple(max(0, min(255, round(p * scale))) for p in parts[:3])


class DefFacts:
    """The pack's defs, read for drawing."""

    def __init__(self, pack, where="pack"):
        try:
            self.catalog = DefCatalog(pack, where)
        except CatalogError as error:
            raise DefsError(str(error)) from None
        self.source_hash = pack.get("source_hash", "")
        self.where = where
        defs = pack.get("defs") or {}
        self.kind_labels = {raw["defName"]: raw.get("label", raw["defName"]) for raw in defs.get("PawnKindDef") or ()}
        self.abilities = {raw["defName"]: raw for raw in defs.get("AbilityDef") or ()}
        self.hediffs = {raw["defName"]: raw for raw in defs.get("HediffDef") or ()}
        self._things = {}

    @classmethod
    def load(cls, path=DEFAULT_PACK, mod_packs=()):
        """The vanilla pack at path, with the overlay packs mod_packs (the replay scenario's) layered on it."""
        path = Path(path)
        try:
            pack = load_pack_set(path, mod_packs)
        except OSError as error:
            raise DefsError(f"cannot read {error.filename}: {error.strerror}; scripts/check.sh generates the "
                            f"vanilla pack") from None
        except json.JSONDecodeError as error:
            raise DefsError(f"{path}: {error}") from None
        except PackSetError as error:
            raise DefsError(str(error)) from None
        where = str(path) + "".join(f" + {name}" for name in mod_packs)
        return cls(pack, where)

    def info(self, name):
        info = self.catalog.thing(name)
        if info is None:
            raise DefsError(f"the pack {self.where} has no ThingDef {name}")
        return info

    def label(self, name):
        info = self.catalog.thing(name)
        return info.raw.get("label", name) if info is not None else name

    def ability_label(self, name):
        raw = self.abilities.get(name)
        return raw.get("label", name) if raw is not None else name

    def hediff_label(self, name):
        raw = self.hediffs.get(name)
        return raw.get("label", name) if raw is not None else name

    def flyer(self, name):
        """A flyer def's PawnFlyerProperties as the drawing reads them: the progressCurve's points (none: progress
        is the flight's fraction) and heightFactor."""
        props = self.info(name).raw.get("pawnFlyer")
        if props is None:
            raise DefsError(f"the pack {self.where} ThingDef {name} has no pawnFlyer properties")
        points = (props.get("progressCurve") or {}).get("points") or []
        curve = [[float(v) for v in point.strip().lstrip("(").rstrip(")").split(",")] for point in points]
        return {"progress": curve, "height_factor": float(props.get("heightFactor", "0"))}

    def _stat(self, info, stuff, stat):
        """StatWorker.GetValueUnfinalized for a def and stuff: the base (statBases, else the StatDef's
        defaultBaseValue), plus the stuff's offset, times the stuff's factor."""
        default = self.catalog.stat_defaults.get(stat, {}).get("defaultBaseValue", "0")
        value = float(info.stat_bases.get(stat, default))
        if stuff is not None:
            props = stuff.raw.get("stuffProps") or {}
            value += float((props.get("statOffsets") or {}).get(stat, "0"))
            value *= float((props.get("statFactors") or {}).get(stat, "1"))
        return value

    def thing(self, def_name, stuff_name, thing_type):
        """The drawing facts of a thing of this def and stuff (cached)."""
        key = (def_name, stuff_name, thing_type)
        facts = self._things.get(key)
        if facts is None:
            facts = self._things[key] = self._thing_facts(def_name, stuff_name, thing_type)
        return facts

    def _thing_facts(self, def_name, stuff_name, thing_type):
        if thing_type == "pawn":
            return {"label": def_name, "cls": "pawn", "flags": 0, "size": [1, 1]}
        if thing_type == "corpse":
            return {"label": "corpse", "cls": "corpse", "flags": 0, "size": [1, 1]}
        info = self.info(def_name)
        stuff = self.info(stuff_name) if stuff_name else None
        building = info.building or {}
        flags = 0
        turret = info.is_turret
        if turret:
            flags |= FLAG["turret"]
        if info.is_door:
            flags |= FLAG["door"]
        if info.passability == "Impassable" and info.is_edifice and not turret:
            flags |= FLAG["wall"]
        if not info.is_door and info.passability != "Impassable" and info.fill_percent >= COVER_FILL_PERCENT:
            flags |= FLAG["cover"]
        if info.has_power_trader or info.has_comp("CompProperties_Battery"):
            flags |= FLAG["power"]
        if info.has_comp("CompProperties_Explosive"):
            flags |= FLAG["explosive"]
        if self._stat(info, stuff, "Flammability") > 0:
            flags |= FLAG["flammable"]
        label = info.raw.get("label", def_name)
        if stuff is not None:
            label += f" ({stuff.raw.get('label', stuff_name)})"
        facts = {"label": label, "cls": self._draw_class(info, flags), "flags": flags, "size": list(info.size),
                 "fill": round(info.fill_percent, 3)}
        color = None
        if stuff is not None and (stuff.raw.get("stuffProps") or {}).get("color"):
            color = parse_color(stuff.raw["stuffProps"]["color"])
        elif (info.raw.get("graphicData") or {}).get("color"):
            color = parse_color(info.raw["graphicData"]["color"])
        if color is not None:
            facts["color"] = list(color)
        if turret:
            gun = self.info(building["turretGunDef"])
            verbs = gun.raw.get("verbs") or [{}]
            facts["range"] = float(verbs[0].get("range", "0"))
            facts["min_range"] = float(verbs[0].get("minRange", "0"))
        lifespan = self._comp(info, "CompProperties_Lifespan")
        if lifespan is not None:
            facts["lifespan"] = int(lifespan.get("lifespanTicks", "0"))
        interceptor = self._comp(info, "CompProperties_ProjectileInterceptor")
        if interceptor is not None:
            # Whether the bubble stops the shots fired from inside it too (interceptOutgoingProjectiles).
            facts["outgoing"] = interceptor.get("interceptOutgoingProjectiles", "false") == "true"
        return facts

    @staticmethod
    def _comp(info, props_class):
        return next((comp for comp in info.comps if isinstance(comp, dict) and comp.get("@Class") == props_class), None)

    @staticmethod
    def _draw_class(info, flags):
        """How a thing is drawn: door, turret, ethereal, projector, rock, wall, tree, plant, item, building or
        cover, first match."""
        if flags & FLAG["door"]:
            return "door"
        if flags & FLAG["turret"]:
            return "turret"
        if info.category == "Ethereal":
            return "ethereal"
        if info.has_comp("CompProperties_ProjectileInterceptor"):
            return "projector"
        if info.passability == "Impassable" and info.category == "Building":
            return "rock" if info.has_comp("CompProperties_Lifespan") else "wall"
        if info.category == "Plant":
            return "tree" if info.fillage != "None" else "plant"
        if info.category != "Building":
            return "item"
        if flags & (FLAG["power"] | FLAG["explosive"]) or info.size != (1, 1) or not flags & FLAG["cover"]:
            return "building"
        return "cover"

    def terrain(self, name):
        raw = self.catalog.terrain.get(name)
        if raw is None:
            raise DefsError(f"the pack {self.where} has no TerrainDef {name}")
        return {"label": raw.get("label", name), "color": list(terrain_color(name, raw)),
                "water": raw.get("edgeType") == "Water",
                "impassable": raw.get("passability") == "Impassable"}


def terrain_color(name, raw):
    """A terrain's color: water by depth, a floor's own color, the natural palette, else bare to fertile
    ground by fertility."""
    if raw.get("edgeType") == "Water" or "waterDepthShader" in raw:
        return WATER_DEEP if raw.get("passability") == "Impassable" else WATER_SHALLOW
    if raw.get("color"):
        return parse_color(raw["color"])
    if name in NATURAL_TERRAIN_COLORS:
        return NATURAL_TERRAIN_COLORS[name]
    fertility = min(1.0, max(0.0, float(raw.get("fertility", "0"))))
    return tuple(round(a + (b - a) * fertility) for a, b in zip(BARE_GROUND, FERTILE_GROUND))


class Scene:
    """A timeline's things and terrain with their drawing facts: facts is a list of distinct fact
    dicts, fact_of[thing id] its index, terrain the per terrain def facts, notes what the page
    should tell the reader about its inputs."""

    def __init__(self, timeline, defs):
        replay = timeline.replay
        self.defs = defs
        self.notes = []
        # The labels of the abilities cast, the pack apparel and drugs used and the timed effects' hediffs.
        self.ability_labels = {e["ability"]: defs.ability_label(e["ability"]) for _, e in timeline.abilities}
        self.use_labels = {}
        for d in timeline.decisions:
            # A field tend without medicine, a beat and a carry use no def.
            if d.use is not None and d.use["def"]:
                self.use_labels[d.use["def"]] = (defs.ability_label(d.use["def"]) if d.use["usable"] == "ability"
                                                 else defs.label(d.use["def"]))
        self.hediff_labels = {e.def_name: defs.hediff_label(e.def_name) for e in timeline.effects}
        # The flyer defs of the flights, with what drawing their arcs needs.
        self.flyers = {}
        for flight in timeline.flights:
            name = timeline.things[flight.id].record["def"]
            if name not in self.flyers:
                self.flyers[name] = defs.flyer(name)
        if defs.source_hash != replay.pack["source_hash"]:
            self.notes.append(f"drawn with pack {defs.source_hash[:12]}, recorded with pack "
                              f"{replay.pack['source_hash'][:12]}")
        self.facts = []
        self.fact_of = {}
        index = {}
        self.kind_labels = {}
        self.weapon_labels = {}
        for thing_id, tracks in timeline.things.items():
            record = tracks.record
            facts = defs.thing(record["def"], record["stuff"], record["type"])
            key = json.dumps(facts, sort_keys=True)
            if key not in index:
                index[key] = len(self.facts)
                self.facts.append(facts)
            self.fact_of[thing_id] = index[key]
            if record["kind"]:
                self.kind_labels[record["kind"]] = defs.kind_labels.get(record["kind"], record["kind"])
            if record["weapon"]:
                self.weapon_labels[record["weapon"]] = defs.label(record["weapon"])
        self.terrain = [defs.terrain(name) for name in replay.terrain_defs]

    def facts_of(self, thing_id):
        return self.facts[self.fact_of[thing_id]]

    def footprint(self, record):
        """The cells a thing of this record occupies (GenAdj.OccupiedRect) as (min_x, min_z, max_x, max_z); a
        pawn or a corpse covers its cell."""
        facts = self.facts_of(record["id"])
        rot = record["rot"] if facts["cls"] not in ("pawn", "corpse") else 0
        return occupied_rect((record["x"], record["z"]), rot, tuple(facts["size"]))
