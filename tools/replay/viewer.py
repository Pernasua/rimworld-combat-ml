"""Writes one self-contained HTML page that plays an rwsim-replay-4 fight on a canvas (with its Combat Extended state
when the fight records it).

    python3 -m tools.replay.viewer REPLAY.json -o fight.html [--title TITLE] [--pack data/packs/vanilla.json]

The page has no network reference: the styles, the player (viewer.js) and the
fight are inline, so it works opened from disk. The fight is embedded as the
timeline's tracks (build_view), the same tracks model.Timeline answers from,
in a script element of type application/json. docs/ARCHITECTURE.md ("Replay
viewer") lists what the page draws and its keys.
"""

import argparse
import html
import json
import sys
from pathlib import Path
from string import Template

from tools.maps.catalog import DEFAULT_PACK
from tools.replay.defs import DefFacts, DefsError, Scene
from tools.replay.model import (ACTION_KINDS, AIM_MODES, BASE_INTENT_KINDS, CANDIDATE_GENERATORS, EFFECT_KINDS,
                                FIRE_MODES, GAS_INTERVAL, GASES, MELEE_RESULTS, REWARD_COMPONENTS, REWARD_TAGS,
                                SHOT_KINDS, STANCES, ReplayError, Timeline, effect_families, load_replay, usables)
from tools.replay.style import CE_THEMES, TEAM_COLORS, THEMES

VIEW_VERSION = 3
STATIC = Path(__file__).resolve().parent


class Strings:
    """A string table: each distinct string once, referenced by index."""

    def __init__(self):
        self.items = []
        self.index_of = {}

    def __call__(self, text):
        index = self.index_of.get(text)
        if index is None:
            index = self.index_of[text] = len(self.items)
            self.items.append(text)
        return index


def _flat(track, convert=lambda v: v):
    """A track as [tick, value, tick, value, ...]."""
    out = []
    for tick, value in zip(track.ticks, track.values):
        out.append(tick)
        out.append(convert(value))
    return out


def _round(value, digits):
    rounded = round(value, digits)
    return int(rounded) if rounded == int(rounded) else rounded


def _target(value):
    """A model target (a thing id, an (x, z) cell or None) as the page reads it: the id, [x, z] or -1."""
    if value is None:
        return -1
    return list(value) if isinstance(value, tuple) else value


def _counter(track):
    """A counter track as [tick, value, held, start, ...] (model.CounterTrack)."""
    out = []
    for tick, (value, held), start in zip(track.ticks, track.values, track.starts):
        out.extend((tick, value, int(held), start))
    return out


def _mode_index(modes):
    """A mode's index in its list, -1 for none (a gun without CompFireModes)."""
    return lambda value: modes.index(value) if value else -1


def combat_extended_view(timeline):
    """Combat Extended's state for the page: per participant (in the view's pawn order) its suppression,
    suppressed, hunkering, crouch, crouch walk, reloading, reload wait (a counter), magazine and modes; each shot's
    kind (an index of SHOT_KINDS, -1 for a vanilla projectile); the embrasures' thing ids; the enumerations and the
    colors. None for a replay without that state, whose view stays as it was."""
    replay = timeline.replay
    if not replay.combat_extended_state:
        return None
    pawns = []
    for team in replay.teams:
        for participant in team["participants"]:
            f = timeline.pawns[participant["pawn"]].fields
            pawns.append({
                "id": participant["pawn"], "suppression": _flat(f["suppression"], lambda v: _round(v, 3)),
                "suppressed": _flat(f["suppressed"], int), "hunkered": _flat(f["hunkered"], int),
                "crouching": _flat(f["crouching"], int), "crouch_walking": _flat(f["crouch_walking"], int),
                "reloading": _flat(f["reloading"], int), "reload": _counter(f["reload"]),
                "magazine": _flat(f["magazine"]), "magazine_size": _flat(f["magazine_size"]),
                "aim_mode": _flat(f["aim_mode"], _mode_index(AIM_MODES)),
                "fire_mode": _flat(f["fire_mode"], _mode_index(FIRE_MODES)),
            })
    embrasures = sorted(thing_id for thing_id, tracks in timeline.things.items()
                        if any(record.get("embrasure") for record in tracks.records.values))
    return {"pawns": pawns, "shot_kinds": [-1 if s.kind is None else SHOT_KINDS.index(s.kind) for s in timeline.shots],
            "embrasures": embrasures,
            "enums": {"aim_modes": AIM_MODES, "fire_modes": FIRE_MODES, "shot_kinds": SHOT_KINDS},
            "themes": CE_THEMES}


def build_view(timeline, scene, title):
    """The page's data: the replay's header, map and teams, the drawing facts, and the timeline's tracks
    with strings, intents and enumerations by index."""
    replay = timeline.replay
    strings = Strings()
    intents = []
    intent_index = {}
    # Preserve the original view's indices and bytes unless a pawn actually uses a newer intent.
    intent_kinds = list(BASE_INTENT_KINDS)

    def intent(value):
        if value is None:
            return -1
        if value["kind"] not in intent_kinds:
            intent_kinds.append(value["kind"])
        row = [intent_kinds.index(value["kind"]), value.get("x"), value.get("z"), value.get("target", -1),
               int(value["melee"]) if "melee" in value else None]
        key = json.dumps(row)
        if key not in intent_index:
            intent_index[key] = len(intents)
            intents.append(row)
        return intent_index[key]

    things, present, hit_points, moves = [], [], [], {}
    for thing_id in sorted(timeline.things):
        tracks = timeline.things[thing_id]
        r = tracks.record
        team = timeline.team_of_thing(r)
        things.append([thing_id, strings(r["type"]), strings(r["def"]), strings(r["stuff"]), scene.fact_of[thing_id],
                       r["x"], r["z"], r["rot"], r["faction"], r["max_hit_points"], strings(r["kind"]),
                       strings(r["weapon"]), -1 if team is None else team, *scene.footprint(r)])
        present.append(_flat(tracks.present, int))
        hit_points.append(_flat(tracks.hit_points))
        if any(record is not r for record in tracks.records.values):
            moves[thing_id] = [[tick, record["x"], record["z"], record["rot"], *scene.footprint(record)]
                               for tick, record in zip(tracks.records.ticks, tracks.records.values)]

    decision_index = {id(d): i for i, d in enumerate(timeline.decisions)}
    pawns = []
    for team in replay.teams:
        for participant in team["participants"]:
            tracks = timeline.pawns[participant["pawn"]]
            f = tracks.fields
            positions = []
            for tick, cell in zip(f["cell"].ticks, f["cell"].values):
                positions.extend((tick, cell[0], cell[1]))
            death = None
            if tracks.death is not None:
                tick, event = tracks.death
                death = [tick, event["cell"][0], event["cell"][1], event["rot"], int(event["spawned"]),
                         event["instigator"]]
            pawns.append({
                "id": tracks.id, "pos": positions, "rot": _flat(f["rot"]),
                "health": _flat(f["health"], lambda v: _round(v, 4)),
                "downed": _flat(f["downed"], int), "dead": _flat(f["dead"], int),
                "stance": _flat(f["stance"], STANCES.index), "stance_ticks": _counter(f["stance_ticks"]),
                "burst": _flat(f["burst"]), "aim": _flat(f["aim"], _target), "stun": _counter(f["stun"]),
                "stagger": _counter(f["stagger"]), "stagger_factor": _flat(f["stagger_factor"], lambda v: _round(v, 4)),
                "job": _flat(f["job"], strings), "job_target": _flat(f["job_target"], _target),
                "destination": _flat(f["destination"], _target), "mental": _flat(f["mental"], strings),
                "intent": _flat(f["intent"], intent), "lord": _flat(f["lord"]), "death": death,
                "invisible": _flat(f["invisible"], int),
                "decisions": [decision_index[id(d)] for d in tracks.decisions],
            })
    turrets = []
    for turret_id in sorted(timeline.turrets):
        f = timeline.turrets[turret_id].fields
        turrets.append({"id": turret_id, "active": _flat(f["active"], int), "powered": _flat(f["powered"], int),
                        "stunned": _flat(f["stunned"], int), "warmup": _counter(f["warmup"]),
                        "cooldown": _counter(f["cooldown"]), "target": _flat(f["target"], _target),
                        "battery": _counter(f["battery"])})
    shields = []
    for shield_id in sorted(timeline.shields):
        f = timeline.shields[shield_id].fields
        shields.append({"id": shield_id, "radius": _flat(f["radius"], lambda v: _round(v, 3)),
                        "hit_points": _flat(f["hit_points"]), "max_hit_points": _flat(f["max_hit_points"]),
                        "active": _flat(f["active"], int), "charging": _counter(f["charging"]),
                        "disarmed": _counter(f["disarmed"]), "expires": _counter(f["expires"])})
    # Per gas, each cell's densities as [index, tick, density, tick, density, ...].
    gas = [[GASES.index(name), [[index, *_flat(track)] for index, track in sorted(timeline.gas[name].items())]]
           for name in GASES if name in timeline.gas]
    flights = [[f.start, -1 if f.end is None else f.end, f.id, f.pawn, strings(timeline.things[f.id].record["def"]),
                [x for tick, r in zip(f.records.ticks, f.records.values)
                 for x in (tick, _round(r["origin"][0], 3), _round(r["origin"][1], 3), r["cell"][0], r["cell"][1],
                           r["ticks"], r["flying"])]]
               for f in timeline.flights]
    effects = [[e.pawn, e.hediff, strings(e.def_name), EFFECT_KINDS.index(e.family), e.start,
                -1 if e.end is None else e.end, _counter(e.ticks)] for e in timeline.effects]
    # Use the same schema-specific enumerations as the replay reader.
    families = effect_families(replay.action_schema)
    kinds = usables(replay.action_schema)
    abilities = [[t, e["caster"], strings(e["ability"]), [families.index(x) for x in e["effects"]],
                  _target(e["target"]), _target(e["destination"])] for t, e in timeline.abilities]

    def candidate(value):
        if value is None:
            return None
        return [value["cell"][0], value["cell"][1], CANDIDATE_GENERATORS.index(value["generator"]),
                [CANDIDATE_GENERATORS.index(g) for g in value["generators"]]]

    def use(value):
        if value is None:
            return None
        return [kinds.index(value["usable"]), strings(value["def"]),
                [families.index(x) for x in value["effects"]], _target(value["target"]),
                _target(value["destination"])]

    decisions = [[d.tick, d.pawn, int(d.policy), -1 if d.action is None else ACTION_KINDS.index(d.action["kind"]),
                  -1 if d.action is None else d.action["argument"], intent(d.intent), candidate(d.candidate),
                  use(d.use)]
                 for d in timeline.decisions]
    shots = [[s.tick, s.id, s.launcher, strings(s.def_name), _round(s.origin[0], 3), _round(s.origin[1], 3),
              _round(s.destination[0], 3), _round(s.destination[1], 3), s.target, s.ticks_to_impact,
              -1 if s.impact_tick is None else s.impact_tick,
              None if s.impact_cell is None else s.impact_cell[0],
              None if s.impact_cell is None else s.impact_cell[1]] for s in timeline.shots]
    explosions = [[t, e["id"], e["cell"][0], e["cell"][1], _round(e["radius"], 3), strings(e["damage"]),
                   e["instigator"]] for t, e in timeline.explosions]
    fires = [[f.start, -1 if f.end is None else f.end, f.id, f.cell[0], f.cell[1], _round(f.size, 3), f.attached,
              f.instigator, _flat(f.sizes, lambda v: _round(v, 4))] for f in timeline.fires]
    blasts = [[t, e["id"], [c for cell in e["cells"] for c in cell]] for t, e in timeline.blasts]
    melee = [[t, e["attacker"], e["target"], MELEE_RESULTS.index(e["result"])] for t, e in timeline.melee]
    beams = [[t, e["caster"], _target(e["target"]), e["source"][0], e["source"][1], _target(e["hit"])]
             for t, e in timeline.beams]
    damage = [[t, e["victim"], strings(e["damage"]), _round(e["amount"], 3), e["instigator"], e["hit_points"],
               e["wearer"]] for t, e in timeline.damage]
    doors = [[door, _flat(track, int)] for door, track in sorted(timeline.doors.items())]
    lords = [[lord, [x for tick, (toil, trigger) in zip(track.ticks, track.values)
                     for x in (tick, strings(toil), strings(trigger))]]
             for lord, track in sorted(timeline.lords.items())]
    rewards = [[r["tick"], r["pawn"], REWARD_COMPONENTS.index(r["component"]), _round(r["value"], 6), r["subject"],
                r["tags"], _round(r["subject_value"], 4), _round(r["permanent_harm"], 4), _round(r["bleed_rate"], 4)]
               for r in timeline.rewards]
    markers = [[t, strings(kind), thing] for t, kind, thing in timeline.markers]

    view = {
        "version": VIEW_VERSION,
        "title": title,
        "meta": {"scenario": replay.scenario_name, "seed": replay.seed, "pack": replay.pack,
                 "start_tick": replay.start_tick, "timeout_ticks": replay.timeout_ticks,
                 "update_rate_ticks": replay.update_rate_ticks, "action_schema": replay.action_schema,
                 "first_tick": timeline.first_tick, "last_tick": timeline.last_tick,
                 "recent_ticks": Timeline.RECENT_TICKS, "cast_ticks": Timeline.CAST_TICKS, "gas_interval": GAS_INTERVAL,
                 "notes": scene.notes},
        "map": {"width": replay.width, "height": replay.height,
                "terrain": _runs(replay.terrain), "roofs": _runs(replay.roofs),
                "terrain_defs": replay.terrain_defs, "terrain_facts": scene.terrain, "roof_defs": replay.roof_defs},
        "teams": replay.teams,
        "kind_labels": scene.kind_labels, "weapon_labels": scene.weapon_labels,
        "facts": scene.facts,
        "things": things, "present": present, "hit_points": hit_points, "moves": moves,
        "pawns": pawns, "turrets": turrets, "intents": intents, "decisions": decisions,
        "shots": shots, "explosions": explosions, "blasts": blasts, "fires": fires, "melee": melee, "beams": beams,
        "damage": damage, "shields": shields, "gas": gas, "flights": flights, "effects": effects,
        "abilities": abilities,
        "labels": {"abilities": scene.ability_labels, "uses": scene.use_labels, "hediffs": scene.hediff_labels},
        "flyers": scene.flyers,
        "doors": doors, "lords": lords, "rewards": rewards, "markers": markers,
        "outcome": replay.outcome,
        "enums": {"stances": STANCES, "intent_kinds": intent_kinds, "action_kinds": ACTION_KINDS,
                  "reward_components": REWARD_COMPONENTS, "reward_tags": REWARD_TAGS,
                  "melee_results": MELEE_RESULTS, "candidate_generators": CANDIDATE_GENERATORS, "gases": GASES,
                  "effect_families": families, "effect_kinds": EFFECT_KINDS, "usables": kinds},
        "strings": strings.items,
        "theme": {"themes": THEMES, "teams": TEAM_COLORS},
    }
    combat_extended = combat_extended_view(timeline)
    if combat_extended is not None:
        view["ce"] = combat_extended
    return view


def _runs(values):
    """Run-length pairs (count, value), as the replay writes its map layers."""
    runs = []
    i = 0
    while i < len(values):
        j = i
        while j < len(values) and values[j] == values[i]:
            j += 1
        runs.extend((j - i, values[i]))
        i = j
    return runs


def _theme_css():
    def block(theme):
        return "".join(f"--{key.replace('_', '-')}:{value};" for key, value in THEMES[theme].items()
                       if isinstance(value, str))
    return (f":root{{color-scheme:light dark;{block('light')}}}\n"
            f"@media (prefers-color-scheme: dark){{:root{{{block('dark')}}}}}")


def embed_json(document, *, sort_keys=False):
    """JSON safe inside a script element: no "<", ">" or "&" that could end it or open a comment."""
    text = json.dumps(document, separators=(",", ":"), ensure_ascii=True, sort_keys=sort_keys)
    return text.replace("<", "\\u003c").replace(">", "\\u003e").replace("&", "\\u0026")


def render_html(view):
    template = (STATIC / "viewer.html").read_text(encoding="utf-8")
    css = (STATIC / "viewer.css").read_text(encoding="utf-8")
    script = (STATIC / "viewer.js").read_text(encoding="utf-8")
    page = template.replace("{{TITLE}}", html.escape(view["title"]))
    page = page.replace("{{THEME_CSS}}", _theme_css()).replace("{{CSS}}", css)
    page = page.replace("{{DATA}}", embed_json(view))
    return page.replace("{{SCRIPT}}", script)


def render_live_diff(archive, sim_positions, deviations, status):
    """Render the archived live observations and native positions at the same sampled ticks."""
    frames = {str(tick): {"live": None, "sim": pawns, "deviations": []} for tick, pawns in sim_positions.items()}
    fields = ("id", "x", "z", "spawned", "dead", "downed")
    for tick, row in archive.samples.items():
        frame = frames.setdefault(str(tick), {"sim": None, "deviations": []})
        frame["live"] = [{name: pawn[name] for name in fields if name in pawn} for pawn in row["pawns"]]
    for row in deviations:
        frame = frames.setdefault(str(row["tick"]), {"live": None, "sim": None, "deviations": []})
        frame["deviations"].append(row)
    geom = archive.initial["map"]
    data = {
        "ticks": sorted(map(int, frames)), "frames": frames,
        "map": {"width": geom["width"], "height": geom["height"],
                "buildings": [[b["x"], b["z"]] for b in geom.get("buildings", []) if "x" in b and "z" in b]},
    }
    template = Template((STATIC / "diff_viewer.html").read_text(encoding="utf-8"))
    return template.substitute(
        TITLE=html.escape(archive.case), STATUS=html.escape(status.replace("_", " ")),
        THEME_CSS=_theme_css(), DATA=embed_json(data, sort_keys=True), SCRIPT=(STATIC / "diff_viewer.js").read_text(encoding="utf-8"),
    )


def default_title(replay):
    name = replay.scenario_name or "fight"
    return f"{name}, seed {replay.seed}"


def write_viewer(replay_path, out_path, title=None, pack=DEFAULT_PACK):
    """Reads the replay and the pack and writes the page; returns (timeline, scene, bytes written)."""
    replay = load_replay(replay_path)
    timeline = Timeline(replay)
    scene = Scene(timeline, DefFacts.load(pack, replay.scenario.get("mod_packs", [])))
    page = render_html(build_view(timeline, scene, title or default_title(replay)))
    data = page.encode("utf-8")
    Path(out_path).write_bytes(data)
    return timeline, scene, len(data)


def main(argv=None):
    parser = argparse.ArgumentParser(prog="python3 -m tools.replay.viewer",
                                     description="Write a self-contained HTML player for an rwsim-replay-4 replay "
                                                 "(or an rwsim-replay-3 or -2 one).")
    parser.add_argument("replay", help="the rwsim-replay-4 JSON file")
    parser.add_argument("-o", "--out", required=True, help="the HTML file to write")
    parser.add_argument("--title", help="the page title (default: the scenario and seed)")
    parser.add_argument("--pack", default=str(DEFAULT_PACK),
                        help="the vanilla rwsim-defs-1 pack (default: data/packs/vanilla.json); the mod packs a "
                             "fight's scenario names are read from its folder")
    args = parser.parse_args(argv)
    try:
        timeline, scene, size = write_viewer(args.replay, args.out, args.title, args.pack)
    except (ReplayError, DefsError) as error:
        print(f"error: {error}", file=sys.stderr)
        return 1
    for note in scene.notes:
        print(f"note: {note}", file=sys.stderr)
    print(f"wrote {args.out} ({size} bytes): ticks {timeline.first_tick} to {timeline.last_tick}, "
          f"{len(timeline.pawns)} pawns, {len(timeline.shots)} shots, {len(timeline.decisions)} decisions")
    return 0


if __name__ == "__main__":
    sys.exit(main())
