"""rwsim-replay-4 read strictly and compiled into a timeline of the fight.

    replay = load_replay("fight.json")       # ReplayError on anything outside the format
    timeline = Timeline(replay)
    state = timeline.state_at(1200)         # the fight after tick 1200

The reader follows env/replay.cpp's replay_from_json (docs/formats.md,
"rwsim-replay-4"): exact member sets, the enumerations the env writes, ticks
ascending, run-length map layers covering the map, and every participant's,
turret's, shield's and timed effect's first state complete. An
rwsim-replay-3 replay reads as one without the full suite's state (no gas,
shields, flights, timed effects, invisibility or batteries), an
rwsim-replay-2 replay as one without ability uses either (its actions hold a
kind and an argument). A fight of the Combat Extended ruleset may hold its
state (each participant's suppression, hunkering, crouch, reload, magazine and
modes, the buildings' embrasure flags, the shots' kinds: pellets and
fragments): every participant's first state holds all of it or none does (a
Combat Extended replay recorded before it), and a vanilla fight holds none. A replay of the earlier rwsim-replay-1 format is
refused by name: it lacks what this one records, and its fight is recorded
again. Anything else raises ReplayError naming the path of the value.

The timeline turns the event stream into per entity tracks: a sorted list of
(tick, value) changes per pawn, turret and shield field, per thing's presence
and hit points, per door, per lord, per fire's size and per gas cell's
density, and spans for projectiles, fires, flights and timed effects. The
state at a tick is the last change at or before it on every track (a binary
search), so any tick is reached directly, backwards or forwards, without
replaying the fight. A counter (a stance's ticks left, a stun, a stagger, a
turret's warmup, cooldown and battery, a shield's charging, disarming and
burnout, an effect's ticks left) counts down one a tick from its last record
unless that record holds it. The page's player reads the same tracks
(viewer.build_view), so both draw the same state.

The state at tick t is the fight after tick t and the decisions taken on it:
every event of the frames up to and including t applied in order. Nothing is
inferred: the stance's target and timing, destinations, job targets, deaths,
blows, blast cells, fire sizes, gas densities, shields, flights, effects and
casts are the recorded ones (a falling gas density is written every
GAS_INTERVAL ticks, so it shows up to that late).
"""

import bisect
import json
from pathlib import Path

FORMAT = "rwsim-replay-4"
FORMAT_V3 = "rwsim-replay-3"
FORMAT_V2 = "rwsim-replay-2"
FORMAT_V1 = "rwsim-replay-1"
# The format versions this reader takes, by name.
VERSIONS = {FORMAT: 4, FORMAT_V3: 3, FORMAT_V2: 2}
THING_TYPES = ("pawn", "building", "item", "plant", "corpse")
STANCES = ("mobile", "warmup", "cooldown")
INTENT_COMMANDS = ("idle", "move", "attack")
BASE_INTENT_KINDS = ("native", *INTENT_COMMANDS)
INTENT_KINDS = BASE_INTENT_KINDS + ("man_turret",)
ACTION_KINDS = ("continue", "idle", "move", "attack", "use_ability")
TEAM_ROLES = ("attacker", "defender", "skirmisher")
SEATS = ("raider", "ally", "colonist")
EPISODE_STATES = ("running", "terminated", "truncated")
END_REASONS = ("none", "elimination", "colony_damage", "timeout", "truncated")
TEAM_RESULTS = ("undecided", "win", "loss")
# env/reward.hpp RewardComponent, in enum order.
REWARD_COMPONENTS = ("outcome", "teammate_downed", "teammate_died", "vip_downed", "vip_died", "damage_dealt",
                     "damage_taken", "enemy_downed", "enemy_killed", "colony_structure_damaged",
                     "colony_structure_destroyed", "fire_ignited_on_colony", "commitment_switch")
# env/reward.hpp reward_tag, bit i named at index i.
REWARD_TAGS = ("vip", "turret", "door", "wall", "cover", "power", "explosive", "flammable", "high_value")

# env/candidates.hpp generator_name, in bit order.
CANDIDATE_GENERATORS = ("current", "cover", "firing_line", "peek", "kite", "support", "crossfire", "breach", "retreat",
                        "guard", "objective", "random")
MELEE_RESULTS = ("hit", "miss", "dodge")
# env/usable.hpp effect_family_name in bit order, extended by action schema 4.
EFFECT_FAMILIES = ("damage", "stun", "debuff", "buff", "teleport_or_jump", "wallraise", "smoke", "shield_bubble",
                   "invisibility", "berserk", "spawn_turret", "firefoam")
EFFECT_FAMILIES_V4 = EFFECT_FAMILIES + ("heal_or_tend", "extinguish_fire", "carry_downed")
# Match the decision and command_error readers in sim/env/src/replay.cpp.
USABLES = ("ability", "pack", "drug", "reload", "switch_ammo")
USABLES_V4 = USABLES + ("field_tend", "beat_fire", "carry", "switch_weapon", "pickup", "pickup_inventory")
USABLES_MOUNT = USABLES_V4 + ("man_turret", "target_turret")
USABLES_GEAR = USABLES_MOUNT + ("wear_apparel", "use_outfit_stand")


def effect_families(action_schema):
    """The effect family names a replay of the action schema may record."""
    return EFFECT_FAMILIES_V4 if action_schema >= 4 else EFFECT_FAMILIES


def usables(action_schema):
    """The usable kinds a replay of the action schema may record."""
    if action_schema >= 12:
        return USABLES_GEAR
    if action_schema >= 10:
        return USABLES_MOUNT
    return USABLES_V4 if action_schema >= 4 else USABLES


# The families of a timed effect (a hediff that disappears): GiveHediff's in env/usable.hpp.
EFFECT_KINDS = ("buff", "debuff", "invisibility")
# Verse.GasType, by its C# names, in value order.
GASES = ("BlindSmoke", "ToxGas", "RotStink", "DeadlifeDust")
# env/replay.hpp kGasRecordIntervalTicks: a falling gas density is written on the ticks divisible by this.
GAS_INTERVAL = 250

PAWN_FIELDS = ("cell", "rot", "health", "downed", "dead", "stance", "stance_ticks", "burst", "aim", "stun", "stagger",
               "stagger_factor", "job", "job_target", "destination", "mental", "intent", "lord", "invisible")
# Combat Extended's pawn state (env/replay.hpp ReplayPawn), recorded in a fight of its ruleset.
CE_PAWN_FIELDS = ("suppression", "suppressed", "hunkered", "crouching", "crouch_walking", "reloading", "reload",
                  "magazine", "magazine_size", "aim_mode", "fire_mode")
# CombatExtended.AimMode and FireMode as the replay names them ("" for a gun without CompFireModes), and what a
# ProjectileCE's shot is.
AIM_MODES = ("aimed_shot", "snapshot", "suppress_fire")
FIRE_MODES = ("auto_fire", "burst_fire", "single_fire")
SHOT_KINDS = ("projectile", "pellet", "fragment")
COMBAT_EXTENDED = "combat_extended"
# The pawn fields rwsim-replay-4 added: an earlier replay's first states lack them.
PAWN_FIELDS_V4 = ("invisible",)
TURRET_FIELDS = ("active", "powered", "stunned", "warmup", "cooldown", "target")
# A turret's battery (a counter), recorded only for a turret that runs on one.
TURRET_OPTIONAL = ("battery",)
SHIELD_FIELDS = ("radius", "hit_points", "max_hit_points", "active", "charging", "disarmed")
# A shield's burnout (a counter), recorded only for a thing that destroys itself after a delay.
SHIELD_OPTIONAL = ("expires",)
# The fields whose values are counters: (value, held) records that count down one a tick unless held.
COUNTERS = ("stance_ticks", "stun", "stagger", "warmup", "cooldown", "battery", "charging", "disarmed", "expires",
            "reload")
NO_THING = -1


class ReplayError(ValueError):
    """The document is not an rwsim-replay-4 (or -3, -2) replay this reader accepts."""


# The strict reader.

def _fail(path, message):
    raise ReplayError(f"{FORMAT}: {path or '(root)'}: {message}")


def _object(value, path, required, optional=()):
    if not isinstance(value, dict):
        _fail(path, "expected an object")
    allowed = set(required) | set(optional)
    for key in value:
        if key not in allowed:
            _fail(path, f"unknown member \"{key}\"")
    for key in required:
        if key not in value:
            _fail(path, f"missing member \"{key}\"")
    return value


def _join(path, key):
    return f"{path}.{key}" if path else str(key)


def _int(obj, key, path, minimum=None, maximum=None):
    value = obj[key]
    where = _join(path, key)
    if isinstance(value, bool) or not isinstance(value, int):
        _fail(where, "expected an integer")
    if minimum is not None and value < minimum:
        _fail(where, f"expected at least {minimum}")
    if maximum is not None and value > maximum:
        _fail(where, f"expected at most {maximum}")
    return value


def _number(obj, key, path):
    value = obj[key]
    if isinstance(value, bool) or not isinstance(value, (int, float)):
        _fail(_join(path, key), "expected a number")
    return float(value)


def _bool(obj, key, path):
    value = obj[key]
    if not isinstance(value, bool):
        _fail(_join(path, key), "expected true or false")
    return value


def _string(obj, key, path, choices=None):
    value = obj[key]
    if not isinstance(value, str):
        _fail(_join(path, key), "expected a string")
    if choices is not None and value not in choices:
        _fail(_join(path, key), f"expected one of {', '.join(choices)}")
    return value


def _array(obj, key, path):
    value = obj[key]
    if not isinstance(value, list):
        _fail(_join(path, key), "expected an array")
    return value


def _runs(obj, key, path, cells, palette, allow_none):
    """A run-length layer: (count, index) pairs covering every cell in index order."""
    runs = _array(obj, key, path)
    where = _join(path, key)
    if len(runs) % 2:
        _fail(where, "expected (count, value) pairs")
    values = []
    for i in range(0, len(runs), 2):
        pair = {"count": runs[i], "value": runs[i + 1]}
        count = _int(pair, "count", f"{where}[{i}]", minimum=1)
        value = _int(pair, "value", f"{where}[{i + 1}]", minimum=-1 if allow_none else 0, maximum=palette - 1)
        values.extend([value] * count)
    if len(values) != cells:
        _fail(where, f"covers {len(values)} cells, expected {cells}")
    return values


def _strings(obj, key, path):
    items = _array(obj, key, path)
    for i, item in enumerate(items):
        if not isinstance(item, str):
            _fail(f"{_join(path, key)}[{i}]", "expected a string")
    return list(items)


def _thing(value, path, ce=False):
    _object(value, path, ("id", "type", "def", "stuff", "x", "z", "rot", "faction", "hit_points", "max_hit_points",
                          "kind", "weapon"), ("embrasure",))
    thing = {
        "id": _int(value, "id", path, minimum=0),
        "type": _string(value, "type", path, THING_TYPES),
        "def": _string(value, "def", path),
        "stuff": _string(value, "stuff", path),
        "x": _int(value, "x", path),
        "z": _int(value, "z", path),
        "rot": _int(value, "rot", path, minimum=0, maximum=3),
        "faction": _int(value, "faction", path, minimum=-1),
        "hit_points": _int(value, "hit_points", path, minimum=-1),
        "max_hit_points": _int(value, "max_hit_points", path, minimum=-1),
        "kind": _string(value, "kind", path),
        "weapon": _string(value, "weapon", path),
    }
    if "embrasure" in value:
        _require_ce(ce, _join(path, "embrasure"))
        if thing["type"] != "building":
            _fail(_join(path, "embrasure"), "only a building is an embrasure")
        thing["embrasure"] = _bool(value, "embrasure", path)
    return thing


def _intent(value, path):
    _object(value, path, ("kind",), ("x", "z", "target", "melee"))
    intent = {"kind": _string(value, "kind", path, INTENT_KINDS)}
    if ("x" in value) != ("z" in value):
        _fail(path, "give both x and z")
    if "x" in value:
        intent["x"] = _int(value, "x", path)
        intent["z"] = _int(value, "z", path)
    if "target" in value:
        intent["target"] = _int(value, "target", path)
    if intent["kind"] == "attack":
        if "melee" not in value:
            _fail(path, "missing member \"melee\"")
        intent["melee"] = _bool(value, "melee", path)
    elif "melee" in value:
        _fail(_join(path, "melee"), "only an attack has a verb")
    return intent


def _target(obj, key, path):
    """A target: a thing id, a cell [x, z] or -1 for none; as an int, an (x, z) tuple or None."""
    value = obj[key]
    where = _join(path, key)
    if isinstance(value, list):
        if len(value) != 2 or any(isinstance(v, bool) or not isinstance(v, int) for v in value):
            _fail(where, "expected a thing id, [x, z] or -1")
        return (value[0], value[1])
    if isinstance(value, bool) or not isinstance(value, int) or value < -1:
        _fail(where, "expected a thing id, [x, z] or -1")
    return None if value == -1 else value


def _counter(obj, key, path):
    """A counter record: a value counting down, or {"held": value}; as (value, held)."""
    value = obj[key]
    where = _join(path, key)
    held = isinstance(value, dict)
    if held:
        _object(value, where, ("held",))
        value = value["held"]
    if isinstance(value, bool) or not isinstance(value, int):
        _fail(where, "expected an integer or {\"held\": integer}")
    if value < 0:
        _fail(where, "a counter is at least 0")
    return (value, held)


def _candidate(value, path):
    _object(value, path, ("x", "z", "generator", "generators"))
    generators = _array(value, "generators", path)
    for i, name in enumerate(generators):
        if name not in CANDIDATE_GENERATORS:
            _fail(f"{_join(path, 'generators')}[{i}]", f"expected one of {', '.join(CANDIDATE_GENERATORS)}")
    candidate = {"cell": (_int(value, "x", path), _int(value, "z", path)),
                 "generator": _string(value, "generator", path, CANDIDATE_GENERATORS), "generators": list(generators)}
    if candidate["generator"] not in candidate["generators"]:
        _fail(_join(path, "generators"), f"lacks the row's generator \"{candidate['generator']}\"")
    return candidate


def _action(value, path, v2):
    if v2:
        _object(value, path, ("kind", "argument"))
        return {"kind": _string(value, "kind", path, ACTION_KINDS), "argument": _int(value, "argument", path)}
    _object(value, path, ("kind", "argument", "target", "destination"))
    return {"kind": _string(value, "kind", path, ACTION_KINDS), "argument": _int(value, "argument", path),
            "target": _int(value, "target", path), "destination": _int(value, "destination", path)}


def _require_v4(version, path, what):
    """The full suite's records are rwsim-replay-4's: an earlier format refuses them."""
    if version < 4:
        _fail(path, f"rwsim-replay-{version} records no {what}")


def _require_ce(ce, path):
    """Combat Extended's state belongs to a fight of its ruleset."""
    if not ce:
        _fail(path, "a fight of the vanilla ruleset records no Combat Extended state")


def _event(value, path, version=4, ce=False, action_schema=2):
    if not isinstance(value, dict) or "type" not in value:
        _fail(path, "expected an event object with a type")
    kind = _string(value, "type", path)
    if kind == "pawn":
        _object(value, path, ("type", "id"), ("x", "z", "rot", "health", "downed", "dead", "stance", "stance_ticks",
                                              "burst", "aim", "stun", "stagger", "stagger_factor", "job", "job_target",
                                              "destination", "mental", "intent", "lord", "invisible")
                + CE_PAWN_FIELDS)
        event = {"type": kind, "id": _int(value, "id", path, minimum=0)}
        if ("x" in value) != ("z" in value):
            _fail(path, "give both x and z")
        if "x" in value:
            event["cell"] = (_int(value, "x", path), _int(value, "z", path))
        if "rot" in value:
            event["rot"] = _int(value, "rot", path, minimum=0, maximum=3)
        for key in ("health", "stagger_factor"):
            if key in value:
                event[key] = _number(value, key, path)
        for key in ("downed", "dead"):
            if key in value:
                event[key] = _bool(value, key, path)
        if "stance" in value:
            event["stance"] = _string(value, "stance", path, STANCES)
        for key in ("stance_ticks", "stun", "stagger"):
            if key in value:
                event[key] = _counter(value, key, path)
        if "burst" in value:
            event["burst"] = _int(value, "burst", path, minimum=0)
        for key in ("aim", "job_target", "destination"):
            if key in value:
                event[key] = _target(value, key, path)
        for key in ("job", "mental"):
            if key in value:
                event[key] = _string(value, key, path)
        if "intent" in value:
            event["intent"] = _intent(value["intent"], _join(path, "intent"))
        if "lord" in value:
            event["lord"] = _int(value, "lord", path, minimum=-1)
        if "invisible" in value:
            _require_v4(version, _join(path, "invisible"), "invisibility")
            event["invisible"] = _bool(value, "invisible", path)
        for key in CE_PAWN_FIELDS:
            if key in value:
                _require_v4(version, _join(path, key), "Combat Extended state")
                _require_ce(ce, _join(path, key))
        if "suppression" in value:
            event["suppression"] = _number(value, "suppression", path)
            if event["suppression"] < 0:
                _fail(_join(path, "suppression"), "expected at least 0")
        for key in ("suppressed", "hunkered", "crouching", "crouch_walking", "reloading"):
            if key in value:
                event[key] = _bool(value, key, path)
        if "reload" in value:
            event["reload"] = _counter(value, "reload", path)
        if "magazine" in value:
            event["magazine"] = _int(value, "magazine", path, minimum=-1)
        if "magazine_size" in value:
            event["magazine_size"] = _int(value, "magazine_size", path, minimum=0)
        if "aim_mode" in value:
            event["aim_mode"] = _string(value, "aim_mode", path, ("",) + AIM_MODES)
        if "fire_mode" in value:
            event["fire_mode"] = _string(value, "fire_mode", path, ("",) + FIRE_MODES)
        return event
    if kind == "turret":
        _object(value, path, ("type", "id"), TURRET_FIELDS + TURRET_OPTIONAL)
        event = {"type": kind, "id": _int(value, "id", path, minimum=0)}
        for key in ("active", "powered", "stunned"):
            if key in value:
                event[key] = _bool(value, key, path)
        for key in ("warmup", "cooldown"):
            if key in value:
                event[key] = _counter(value, key, path)
        if "target" in value:
            event["target"] = _target(value, "target", path)
        if "battery" in value:
            _require_v4(version, _join(path, "battery"), "battery")
            event["battery"] = _counter(value, "battery", path)
        return event
    if kind == "shield":
        _require_v4(version, _join(path, "type"), "shield")
        _object(value, path, ("type", "id"), SHIELD_FIELDS + SHIELD_OPTIONAL)
        event = {"type": kind, "id": _int(value, "id", path, minimum=0)}
        if "radius" in value:
            event["radius"] = _number(value, "radius", path)
            if not event["radius"] > 0:
                _fail(_join(path, "radius"), "expected a positive radius")
        for key in ("hit_points", "max_hit_points"):
            if key in value:
                event[key] = _int(value, key, path, minimum=-1)
        if "active" in value:
            event["active"] = _bool(value, "active", path)
        for key in ("charging", "disarmed", "expires"):
            if key in value:
                event[key] = _counter(value, key, path)
        return event
    if kind == "gas":
        _require_v4(version, _join(path, "type"), "gas")
        _object(value, path, ("type", "gas", "cells"))
        flat = _array(value, "cells", path)
        where = _join(path, "cells")
        if not flat or len(flat) % 2:
            _fail(where, "expected index, density pairs")
        cells = []
        for i in range(0, len(flat), 2):
            pair = {"index": flat[i], "density": flat[i + 1]}
            index = _int(pair, "index", f"{where}[{i}]", minimum=0)
            if cells and index <= cells[-1][0]:
                _fail(f"{where}[{i}]", "expected ascending cell indices")
            cells.append((index, _int(pair, "density", f"{where}[{i + 1}]", minimum=0, maximum=255)))
        return {"type": kind, "gas": _string(value, "gas", path, GASES), "cells": cells}
    if kind == "flight":
        _require_v4(version, _join(path, "type"), "flight")
        _object(value, path, ("type", "id", "pawn", "origin_x", "origin_z", "x", "z", "ticks", "flying"))
        return {"type": kind, "id": _int(value, "id", path, minimum=0), "pawn": _int(value, "pawn", path, minimum=-1),
                "origin": (_number(value, "origin_x", path), _number(value, "origin_z", path)),
                "cell": (_int(value, "x", path), _int(value, "z", path)),
                "ticks": _int(value, "ticks", path, minimum=1), "flying": _int(value, "flying", path, minimum=0)}
    if kind == "effect":
        _require_v4(version, _join(path, "type"), "effect")
        _object(value, path, ("type", "pawn", "hediff", "ticks"), ("def", "family"))
        if ("def" in value) != ("family" in value):
            _fail(path, "give both def and family")
        event = {"type": kind, "pawn": _int(value, "pawn", path, minimum=0), "hediff": _int(value, "hediff", path),
                 "ticks": _counter(value, "ticks", path)}
        if "def" in value:
            event["def"] = _string(value, "def", path)
            event["family"] = _string(value, "family", path, EFFECT_KINDS)
        return event
    if kind == "effect_end":
        _require_v4(version, _join(path, "type"), "effect")
        _object(value, path, ("type", "pawn", "hediff"))
        return {"type": kind, "pawn": _int(value, "pawn", path, minimum=0), "hediff": _int(value, "hediff", path)}
    if kind == "death":
        _object(value, path, ("type", "id", "x", "z", "rot", "spawned", "instigator"))
        return {"type": kind, "id": _int(value, "id", path, minimum=0),
                "cell": (_int(value, "x", path), _int(value, "z", path)),
                "rot": _int(value, "rot", path, minimum=0, maximum=3), "spawned": _bool(value, "spawned", path),
                "instigator": _int(value, "instigator", path, minimum=-1)}
    if kind == "melee":
        _object(value, path, ("type", "attacker", "target", "result"))
        return {"type": kind, "attacker": _int(value, "attacker", path, minimum=0),
                "target": _int(value, "target", path, minimum=0),
                "result": _string(value, "result", path, MELEE_RESULTS)}
    if kind == "beam":
        _object(value, path, ("type", "caster", "target", "x", "z", "hit"))
        hit = _target(value, "hit", path)
        if isinstance(hit, int):
            _fail(_join(path, "hit"), "expected a cell [x, z] or -1")
        return {"type": kind, "caster": _int(value, "caster", path, minimum=0),
                "target": _target(value, "target", path),
                "source": (_int(value, "x", path), _int(value, "z", path)), "hit": hit}
    if kind == "blast":
        _object(value, path, ("type", "id", "cells"))
        flat = _array(value, "cells", path)
        where = _join(path, "cells")
        if not flat or len(flat) % 2:
            _fail(where, "expected x, z pairs")
        for i, v in enumerate(flat):
            if isinstance(v, bool) or not isinstance(v, int):
                _fail(f"{where}[{i}]", "expected an integer")
        cells = [(flat[i], flat[i + 1]) for i in range(0, len(flat), 2)]
        return {"type": kind, "id": _int(value, "id", path, minimum=0), "cells": cells}
    if kind == "fire_size":
        _object(value, path, ("type", "id", "size"))
        return {"type": kind, "id": _int(value, "id", path, minimum=0), "size": _number(value, "size", path)}
    if kind == "spawn":
        _object(value, path, ("type", "thing"))
        return {"type": kind, "thing": _thing(value["thing"], _join(path, "thing"), ce)}
    if kind == "despawn":
        _object(value, path, ("type", "id"))
        return {"type": kind, "id": _int(value, "id", path, minimum=0)}
    if kind == "shot":
        _object(value, path, ("type", "id", "def", "launcher", "origin_x", "origin_z", "destination_x",
                              "destination_z", "target", "ticks_to_impact"), ("kind",))
        shot = {"type": kind, "id": _int(value, "id", path, minimum=0), "def": _string(value, "def", path),
                "launcher": _int(value, "launcher", path, minimum=-1),
                "origin": (_number(value, "origin_x", path), _number(value, "origin_z", path)),
                "destination": (_number(value, "destination_x", path), _number(value, "destination_z", path)),
                "target": _int(value, "target", path, minimum=-1),
                "ticks_to_impact": _int(value, "ticks_to_impact", path)}
        if "kind" in value:
            _require_ce(ce, _join(path, "kind"))
            shot["kind"] = _string(value, "kind", path, SHOT_KINDS)
        return shot
    if kind == "impact":
        _object(value, path, ("type", "id", "x", "z"))
        return {"type": kind, "id": _int(value, "id", path, minimum=0),
                "cell": (_int(value, "x", path), _int(value, "z", path))}
    if kind == "explosion":
        _object(value, path, ("type", "id", "x", "z", "radius", "damage", "instigator"))
        return {"type": kind, "id": _int(value, "id", path, minimum=0),
                "cell": (_int(value, "x", path), _int(value, "z", path)), "radius": _number(value, "radius", path),
                "damage": _string(value, "damage", path), "instigator": _int(value, "instigator", path, minimum=-1)}
    if kind == "fire":
        _object(value, path, ("type", "id", "x", "z", "size", "attached", "instigator"))
        return {"type": kind, "id": _int(value, "id", path, minimum=0),
                "cell": (_int(value, "x", path), _int(value, "z", path)), "size": _number(value, "size", path),
                "attached": _int(value, "attached", path, minimum=-1),
                "instigator": _int(value, "instigator", path, minimum=-1)}
    if kind == "damage":
        _object(value, path, ("type", "victim", "damage", "amount", "instigator", "hit_points", "wearer"))
        return {"type": kind, "victim": _int(value, "victim", path, minimum=0),
                "damage": _string(value, "damage", path), "amount": _number(value, "amount", path),
                "instigator": _int(value, "instigator", path, minimum=-1),
                "hit_points": _int(value, "hit_points", path, minimum=-1),
                "wearer": _int(value, "wearer", path, minimum=-1)}
    if kind == "door":
        _object(value, path, ("type", "id", "open"))
        return {"type": kind, "id": _int(value, "id", path, minimum=0), "open": _bool(value, "open", path)}
    if kind == "lord":
        _object(value, path, ("type", "lord", "toil", "trigger"))
        return {"type": kind, "lord": _int(value, "lord", path), "toil": _string(value, "toil", path),
                "trigger": _string(value, "trigger", path)}
    if kind == "ability":
        if version == 2:
            _fail(_join(path, "type"), f"{FORMAT_V2} records no ability use")
        _object(value, path, ("type", "caster", "ability", "effects", "target", "destination"))
        effects = _array(value, "effects", path)
        for i, name in enumerate(effects):
            if name not in effect_families(action_schema):
                _fail(f"{_join(path, 'effects')}[{i}]", "not an effect family")
        return {"type": kind, "caster": _int(value, "caster", path, minimum=0),
                "ability": _string(value, "ability", path), "effects": list(effects),
                "target": _target(value, "target", path), "destination": _target(value, "destination", path)}
    if kind == "command_error":
        _require_v4(version, _join(path, "type"), "command error")
        _object(value, path, ("type", "pawn", "command", "exception"))
        return {"type": kind, "pawn": _int(value, "pawn", path, minimum=0),
                "command": _string(value, "command", path, INTENT_COMMANDS + usables(action_schema)),
                "exception": _string(value, "exception", path)}
    if kind == "decision":
        _object(value, path, ("type", "pawn", "policy", "action", "intent"), ("candidate", "use"))
        action = None if value["action"] is None else _action(value["action"], _join(path, "action"), version == 2)
        candidate = None
        if "candidate" in value:
            candidate = _candidate(value["candidate"], _join(path, "candidate"))
            if action is None or action["kind"] != "move":
                _fail(_join(path, "candidate"), "only a Move picks a candidate row")
        use = None
        if "use" in value:
            where = _join(path, "use")
            # A policy's use is its Use ability; a bot's decision gives no action.
            if (action is None or action["kind"] != "use_ability") if value["policy"] is True else action is not None:
                _fail(where, "only a Use ability orders a use")
            fields = _object(value["use"], where, ("usable", "def", "effects", "target", "destination"))
            effects = _array(fields, "effects", where)
            for i, name in enumerate(effects):
                if name not in effect_families(action_schema):
                    _fail(f"{_join(where, 'effects')}[{i}]", "not an effect family")
            use = {"usable": _string(fields, "usable", where, usables(action_schema)),
                   "def": _string(fields, "def", where), "effects": list(effects),
                   "target": _target(fields, "target", where), "destination": _target(fields, "destination", where)}
        intent = value["intent"]
        return {"type": kind, "pawn": _int(value, "pawn", path, minimum=0), "policy": _bool(value, "policy", path),
                "action": action, "candidate": candidate, "use": use,
                "intent": None if intent is None else _intent(intent, _join(path, "intent"))}
    _fail(_join(path, "type"), f"unknown event type \"{kind}\"")


def _reward(value, path):
    _object(value, path, ("tick", "pawn", "component", "value", "subject", "tags", "subject_value", "permanent_harm",
                          "bleed_rate"))
    return {"tick": _int(value, "tick", path), "pawn": _int(value, "pawn", path, minimum=-1),
            "component": _string(value, "component", path, REWARD_COMPONENTS),
            "value": _number(value, "value", path), "subject": _int(value, "subject", path, minimum=-1),
            "tags": _int(value, "tags", path, minimum=0, maximum=0xFFFFFFFF),
            "subject_value": _number(value, "subject_value", path),
            "permanent_harm": _number(value, "permanent_harm", path),
            "bleed_rate": _number(value, "bleed_rate", path)}


def parse_replay(document):
    """A parsed JSON document as a validated Replay."""
    if not isinstance(document, dict):
        _fail("", "expected an object")
    if document.get("format") == FORMAT_V1:
        _fail("format", f"{FORMAT_V1} is the earlier format, which lacks the state {FORMAT} records; record the "
                        "fight again")
    if document.get("format") not in VERSIONS:
        _fail("format", f"expected \"{FORMAT}\", \"{FORMAT_V3}\" or \"{FORMAT_V2}\", found "
                        f"{json.dumps(document.get('format'))}")
    version = VERSIONS[document["format"]]
    root = _object(document, "", ("format", "pack", "seed", "scenario", "update_rate_ticks", "start_tick",
                                  "timeout_ticks", "action_schema", "map", "teams", "things", "frames", "rewards",
                                  "outcome"))
    pack = _object(root["pack"], "pack", ("source_hash", "game_version", "assembly_version"))
    replay = Replay()
    replay.version = version
    replay.pack = {key: _string(pack, key, "pack") for key in ("source_hash", "game_version", "assembly_version")}
    replay.seed = _int(root, "seed", "", minimum=0)
    if not isinstance(root["scenario"], dict):
        _fail("scenario", "expected an rwsim-scenario-1 object")
    replay.scenario = root["scenario"]
    # The fight's ruleset: only a Combat Extended fight records Combat Extended's state.
    ce = root["scenario"].get("ruleset") == COMBAT_EXTENDED
    replay.update_rate_ticks = _int(root, "update_rate_ticks", "")
    replay.start_tick = _int(root, "start_tick", "")
    replay.timeout_ticks = _int(root, "timeout_ticks", "")
    replay.action_schema = _int(root, "action_schema", "", minimum=1)

    layers = _object(root["map"], "map", ("width", "height", "terrain_defs", "terrain", "roof_defs", "roofs"))
    replay.width = _int(layers, "width", "map", minimum=1)
    replay.height = _int(layers, "height", "map", minimum=1)
    cells = replay.width * replay.height
    replay.terrain_defs = _strings(layers, "terrain_defs", "map")
    replay.terrain = _runs(layers, "terrain", "map", cells, len(replay.terrain_defs), allow_none=False)
    replay.roof_defs = _strings(layers, "roof_defs", "map")
    replay.roofs = _runs(layers, "roofs", "map", cells, len(replay.roof_defs), allow_none=True)

    for t, team in enumerate(_array(root, "teams", "")):
        path = f"teams[{t}]"
        _object(team, path, ("name", "faction", "role", "seat", "participants"))
        participants = []
        for i, p in enumerate(_array(team, "participants", path)):
            where = f"{path}.participants[{i}]"
            _object(p, where, ("pawn", "controller", "vip_value"))
            participants.append({"pawn": _int(p, "pawn", where, minimum=0),
                                 "controller": _string(p, "controller", where),
                                 "vip_value": _number(p, "vip_value", where)})
        replay.teams.append({"name": _string(team, "name", path), "faction": _int(team, "faction", path, minimum=-1),
                             "role": _string(team, "role", path, TEAM_ROLES),
                             "seat": _string(team, "seat", path, SEATS), "participants": participants})

    replay.things = [_thing(t, f"things[{i}]", ce) for i, t in enumerate(_array(root, "things", ""))]
    for i in range(1, len(replay.things)):
        if replay.things[i]["id"] <= replay.things[i - 1]["id"]:
            _fail(f"things[{i}].id", "things must be in ascending id order")

    last = None
    for i, frame in enumerate(_array(root, "frames", "")):
        path = f"frames[{i}]"
        _object(frame, path, ("tick", "events"))
        tick = _int(frame, "tick", path)
        if last is not None and tick <= last:
            _fail(_join(path, "tick"), "ticks must ascend")
        last = tick
        events = [_event(e, f"{path}.events[{j}]", version, ce, replay.action_schema)
                  for j, e in enumerate(_array(frame, "events", path))]
        replay.frames.append((tick, events))

    replay.rewards = [_reward(r, f"rewards[{i}]") for i, r in enumerate(_array(root, "rewards", ""))]

    outcome = _object(root["outcome"], "outcome", ("state", "reason", "end_tick", "teams"))
    results = _array(outcome, "teams", "outcome")
    for i, result in enumerate(results):
        if result not in TEAM_RESULTS:
            _fail(f"outcome.teams[{i}]", f"expected one of {', '.join(TEAM_RESULTS)}")
    replay.outcome = {"state": _string(outcome, "state", "outcome", EPISODE_STATES),
                      "reason": _string(outcome, "reason", "outcome", END_REASONS),
                      "end_tick": _int(outcome, "end_tick", "outcome", minimum=-1), "teams": list(results)}
    if len(results) not in (0, len(replay.teams)):
        _fail("outcome.teams", f"expected one result per team ({len(replay.teams)})")
    _check_first_states(replay)
    return replay


def _check_first_states(replay):
    """Every participant's, turret's and shield's first event holds its whole state, and a timed effect's its def
    and family (the recorder's first record). In a replay that records Combat Extended's state (the first
    participant's first state holds it) every participant's first state holds all of it."""
    pawn_fields = PAWN_FIELDS if replay.version >= 4 else tuple(f for f in PAWN_FIELDS if f not in PAWN_FIELDS_V4)
    first_pawn = next((e for _, events in replay.frames for e in events if e["type"] == "pawn"), None)
    replay.combat_extended_state = first_pawn is not None and any(f in first_pawn for f in CE_PAWN_FIELDS)
    if replay.combat_extended_state:
        pawn_fields = pawn_fields + CE_PAWN_FIELDS
    required = {"pawn": pawn_fields, "turret": TURRET_FIELDS, "shield": SHIELD_FIELDS, "effect": ("def", "family")}
    seen = set()
    for f, (_, events) in enumerate(replay.frames):
        for e, event in enumerate(events):
            kind = event["type"]
            if kind not in required:
                continue
            key = (kind, event["pawn"], event["hediff"]) if kind == "effect" else (kind, event["id"])
            if key in seen:
                continue
            seen.add(key)
            missing = [field for field in required[kind] if field not in event]
            if missing:
                name = (f"effect {event['hediff']} of pawn {event['pawn']}" if kind == "effect"
                        else f"{kind} {event['id']}")
                _fail(f"frames[{f}].events[{e}]", f"the first state of {name} lacks {', '.join(missing)}")
    seen = {key[1] for key in seen if key[0] == "pawn"}
    for team in replay.teams:
        for p in team["participants"]:
            if p["pawn"] not in seen:
                _fail("frames", f"participant {p['pawn']} has no state")


def load_replay(source):
    """Reads a replay file (a path) and validates it."""
    path = Path(source)
    try:
        text = path.read_text(encoding="utf-8")
    except OSError as error:
        raise ReplayError(f"cannot read {path}: {error.strerror}") from None
    try:
        document = json.loads(text)
    except json.JSONDecodeError as error:
        raise ReplayError(f"{path}: not JSON: {error}") from None
    return parse_replay(document)


class Replay:
    """A validated replay: the header, the decoded map layers, teams, things, frames, rewards and outcome."""

    def __init__(self):
        self.version = 4
        # The replay records Combat Extended's state (a Combat Extended fight recorded with it).
        self.combat_extended_state = False
        self.pack = {}
        self.seed = 0
        self.scenario = {}
        self.update_rate_ticks = 1
        self.start_tick = 0
        self.timeout_ticks = 0
        self.action_schema = 0
        self.width = 0
        self.height = 0
        self.terrain_defs = []
        self.terrain = []
        self.roof_defs = []
        self.roofs = []
        self.teams = []
        self.things = []
        self.frames = []
        self.rewards = []
        self.outcome = {}

    @property
    def scenario_name(self):
        name = self.scenario.get("name")
        return name if isinstance(name, str) else ""


# The timeline.

class Track:
    """Changes of one value over time: ascending ticks (repeats allowed, the last wins) and their values."""

    __slots__ = ("ticks", "values")

    def __init__(self):
        self.ticks = []
        self.values = []

    def add(self, tick, value):
        self.ticks.append(tick)
        self.values.append(value)

    def index_at(self, tick):
        """The index of the last change at or before tick, -1 before the first."""
        return bisect.bisect_right(self.ticks, tick) - 1

    def at(self, tick, default=None):
        i = self.index_at(tick)
        return self.values[i] if i >= 0 else default

    def span_at(self, tick):
        """(value, since, until): the value at tick, the tick it took it and the tick of the next change
        (None when it holds to the end); None before the first change."""
        i = self.index_at(tick)
        if i < 0:
            return None
        until = None
        for j in range(i + 1, len(self.ticks)):
            if self.ticks[j] != self.ticks[i]:
                until = self.ticks[j]
                break
        return self.values[i], self.ticks[i], until

    def __len__(self):
        return len(self.ticks)


class CounterTrack(Track):
    """A counter's records, (value, held) each: a counting record drops one a tick after its own, not below 0; a
    held one stays. starts[i] is the value of the record that began the run record i belongs to (a record above
    what the one before it gives at its tick), the counter's full span for a progress ring."""

    __slots__ = ("starts",)

    def __init__(self):
        super().__init__()
        self.starts = []

    def add(self, tick, value):
        start = value[0]
        if self.ticks and value[0] <= self._value(len(self.ticks) - 1, tick):
            start = self.starts[-1]
        super().add(tick, value)
        self.starts.append(start)

    def _value(self, i, tick):
        value, held = self.values[i]
        return value if held else max(0, value - (tick - self.ticks[i]))

    def value_at(self, tick):
        """The counter after tick, None before its first record."""
        i = self.index_at(tick)
        return None if i < 0 else self._value(i, tick)

    def start_at(self, tick):
        i = self.index_at(tick)
        return None if i < 0 else self.starts[i]


class Shot:
    """A projectile from launch to where it left the map."""

    __slots__ = ("id", "def_name", "launcher", "tick", "origin", "destination", "target", "ticks_to_impact",
                 "impact_tick", "impact_cell", "kind")

    def __init__(self, tick, event):
        self.id = event["id"]
        self.def_name = event["def"]
        # Under Combat Extended: projectile, pellet or fragment; None for a vanilla projectile.
        self.kind = event.get("kind")
        self.launcher = event["launcher"]
        self.tick = tick
        self.origin = event["origin"]
        self.destination = event["destination"]
        self.target = event["target"]
        self.ticks_to_impact = event["ticks_to_impact"]
        self.impact_tick = None
        self.impact_cell = None

    def position_at(self, tick):
        """Projectile.ExactPosition on the ground plane: origin to destination by the share of the flight
        ticks gone (DistanceCoveredFraction), clamped to the flight."""
        if self.ticks_to_impact <= 0:
            return self.destination
        fraction = min(1.0, max(0.0, (tick - self.tick) / self.ticks_to_impact))
        return (self.origin[0] + (self.destination[0] - self.origin[0]) * fraction,
                self.origin[1] + (self.destination[1] - self.origin[1]) * fraction)


class Fire:
    """A fire from its start to its despawn (end None while it burns at the replay's end), with its size over
    time."""

    __slots__ = ("id", "start", "end", "cell", "size", "sizes", "attached", "instigator")

    def __init__(self, tick, event):
        self.id = event["id"]
        self.start = tick
        self.end = None
        self.cell = event["cell"]
        self.size = event["size"]
        self.sizes = Track()
        self.sizes.add(tick, event["size"])
        self.attached = event["attached"]
        self.instigator = event["instigator"]

    def size_at(self, tick):
        return self.sizes.at(tick, self.size)


class Flight:
    """A jump's flight (PawnFlyer) from its flyer's spawn to its despawn (end None while it flies at the replay's
    end): the pawn it carries and its records (origin, landing cell, flight time and ticks flown when written; a
    later record moves the landing cell)."""

    __slots__ = ("id", "pawn", "start", "end", "records")

    def __init__(self, tick, event):
        self.id = event["id"]
        self.pawn = event["pawn"]
        self.start = tick
        self.end = None
        self.records = Track()
        self.records.add(tick, event)

    def at(self, tick):
        """(record, fraction): the record in force and the share of the flight time flown after tick
        (PawnFlyer.ticksFlying over ticksFlightTime, one more tick flown each tick after the record)."""
        i = max(0, self.records.index_at(tick))
        record = self.records.values[i]
        flown = record["flying"] + tick - self.records.ticks[i]
        return record, min(1.0, max(0.0, flown / record["ticks"]))


class Effect:
    """A participant's timed effect (a hediff that disappears) from its first record to its end (None while it lasts
    at the replay's end), with its ticks left as a counter."""

    __slots__ = ("pawn", "hediff", "def_name", "family", "start", "end", "ticks")

    def __init__(self, tick, event):
        self.pawn = event["pawn"]
        self.hediff = event["hediff"]
        self.def_name = event["def"]
        self.family = event["family"]
        self.start = tick
        self.end = None
        self.ticks = CounterTrack()
        self.ticks.add(tick, event["ticks"])


class Decision:
    __slots__ = ("tick", "pawn", "policy", "action", "candidate", "use", "intent")

    def __init__(self, tick, event):
        self.tick = tick
        self.pawn = event["pawn"]
        self.policy = event["policy"]
        self.action = event["action"]
        self.candidate = event["candidate"]
        # The usable a policy's Use ability ordered (rwsim-replay-3 and later), None otherwise.
        self.use = event.get("use")
        self.intent = event["intent"]


class PawnTracks:
    def __init__(self, pawn_id):
        self.id = pawn_id
        self.fields = {name: CounterTrack() if name in COUNTERS else Track() for name in PAWN_FIELDS + CE_PAWN_FIELDS}
        self.decisions = []
        self.death = None


class TurretTracks:
    def __init__(self, turret_id):
        self.id = turret_id
        self.fields = {name: CounterTrack() if name in COUNTERS else Track()
                       for name in TURRET_FIELDS + TURRET_OPTIONAL}


class ShieldTracks:
    def __init__(self, shield_id):
        self.id = shield_id
        self.fields = {name: CounterTrack() if name in COUNTERS else Track()
                       for name in SHIELD_FIELDS + SHIELD_OPTIONAL}


class ThingTracks:
    """A thing's record per spawn (a thing spawned again, like a weapon dropped twice, may stand elsewhere), its
    presence and its hit points."""

    def __init__(self, record):
        self.record = record
        self.records = Track()
        self.present = Track()
        self.hit_points = Track()


class Timeline:
    """The replay compiled into tracks; state_at(tick) gives the fight at any tick."""

    # How long after the fact the transient marks stay in a state: impacts, explosions, blast cells, blows, beams
    # and damage flashes.
    RECENT_TICKS = 30
    # How long an ability's cast stays marked (its caster, its target, a teleport's origin and destination).
    CAST_TICKS = 60

    def __init__(self, replay):
        self.replay = replay
        if not replay.frames:
            raise ReplayError(f"{FORMAT}: frames: a replay has at least its first frame")
        self.first_tick = replay.frames[0][0]
        end_tick = replay.outcome["end_tick"]
        self.last_tick = max(replay.frames[-1][0], end_tick)
        self.team_of_pawn = {}
        self.team_of_faction = {}
        for index, team in enumerate(replay.teams):
            self.team_of_faction.setdefault(team["faction"], index)
            for p in team["participants"]:
                self.team_of_pawn[p["pawn"]] = index
        self.participants = {p["pawn"]: p for team in replay.teams for p in team["participants"]}
        self.things = {}
        self.pawns = {pawn: PawnTracks(pawn) for pawn in self.participants}
        self.turrets = {}
        self.shields = {}
        self.doors = {}
        self.lords = {}
        self.shots = []
        self.fires = []
        self.flights = []
        self.effects = []
        # Per gas, per cell index, the cell's density track.
        self.gas = {}
        self.explosions = []
        self.blasts = []
        self.melee = []
        self.beams = []
        self.abilities = []
        self.damage = []
        self.deaths = {}
        self.decisions = []
        # The commands that raised the game's NullReferenceException: (tick, event).
        self.command_errors = []
        self.markers = []
        for record in replay.things:
            self._add_thing(record, self.first_tick)
        self._compile()
        self.rewards = sorted(replay.rewards, key=lambda r: r["tick"])
        self.reward_ticks = [r["tick"] for r in self.rewards]
        self._index()

    def _add_thing(self, record, tick):
        tracks = self.things.get(record["id"])
        if tracks is None:
            tracks = self.things[record["id"]] = ThingTracks(record)
        tracks.records.add(tick, record)
        if record["hit_points"] >= 0:
            tracks.hit_points.add(tick, record["hit_points"])
        tracks.present.add(tick, True)

    def _compile(self):
        shots = {}
        fires = {}
        flights = {}
        effects = {}
        explosions = set()
        for tick, events in self.replay.frames:
            for event in events:
                kind = event["type"]
                if kind == "pawn":
                    tracks = self.pawns.get(event["id"])
                    if tracks is None:
                        raise ReplayError(f"{FORMAT}: frame {tick}: pawn {event['id']} is not a participant")
                    for name in PAWN_FIELDS + CE_PAWN_FIELDS:
                        if name in event:
                            tracks.fields[name].add(tick, event[name])
                    if event.get("dead"):
                        self.markers.append((tick, "death", event["id"]))
                    elif event.get("downed"):
                        self.markers.append((tick, "downed", event["id"]))
                    if event.get("mental") and tick > self.first_tick:
                        self.markers.append((tick, "mental", event["id"]))
                elif kind == "turret":
                    if event["id"] not in self.things:
                        raise ReplayError(f"{FORMAT}: frame {tick}: turret {event['id']} is not a thing of the replay")
                    tracks = self.turrets.setdefault(event["id"], TurretTracks(event["id"]))
                    for name in TURRET_FIELDS + TURRET_OPTIONAL:
                        if name in event:
                            tracks.fields[name].add(tick, event[name])
                elif kind == "shield":
                    if event["id"] not in self.things:
                        raise ReplayError(f"{FORMAT}: frame {tick}: shield {event['id']} is not a thing of the replay")
                    tracks = self.shields.setdefault(event["id"], ShieldTracks(event["id"]))
                    for name in SHIELD_FIELDS + SHIELD_OPTIONAL:
                        if name in event:
                            tracks.fields[name].add(tick, event[name])
                elif kind == "gas":
                    cells = self.gas.setdefault(event["gas"], {})
                    for index, density in event["cells"]:
                        if index >= self.replay.width * self.replay.height:
                            raise ReplayError(f"{FORMAT}: frame {tick}: gas cell {index} is off the map")
                        cells.setdefault(index, Track()).add(tick, density)
                elif kind == "flight":
                    if event["id"] not in self.things:
                        raise ReplayError(f"{FORMAT}: frame {tick}: flight of unknown flyer {event['id']}")
                    flight = flights.get(event["id"])
                    if flight is None:
                        flight = flights[event["id"]] = Flight(tick, event)
                        self.flights.append(flight)
                        self.markers.append((tick, "flight", event["pawn"]))
                    else:
                        flight.records.add(tick, event)
                elif kind == "effect":
                    key = (event["pawn"], event["hediff"])
                    effect = effects.get(key)
                    if effect is None:
                        effect = effects[key] = Effect(tick, event)
                        self.effects.append(effect)
                    else:
                        effect.ticks.add(tick, event["ticks"])
                elif kind == "effect_end":
                    effect = effects.pop((event["pawn"], event["hediff"]), None)
                    if effect is None:
                        raise ReplayError(f"{FORMAT}: frame {tick}: end of unknown effect {event['hediff']} of pawn "
                                          f"{event['pawn']}")
                    effect.end = tick
                elif kind == "spawn":
                    self._add_thing(event["thing"], tick)
                elif kind == "despawn":
                    if event["id"] in fires:
                        fires.pop(event["id"]).end = tick
                        continue
                    if event["id"] in flights:
                        flights.pop(event["id"]).end = tick
                    tracks = self.things.get(event["id"])
                    if tracks is None:
                        raise ReplayError(f"{FORMAT}: frame {tick}: despawn of unknown thing {event['id']}")
                    tracks.present.add(tick, False)
                    if tracks.record["type"] == "building":
                        self.markers.append((tick, "destroyed", event["id"]))
                elif kind == "shot":
                    shot = Shot(tick, event)
                    shots[shot.id] = shot
                    self.shots.append(shot)
                elif kind == "impact":
                    shot = shots.pop(event["id"], None)
                    if shot is None:
                        raise ReplayError(f"{FORMAT}: frame {tick}: impact of unknown projectile {event['id']}")
                    shot.impact_tick = tick
                    shot.impact_cell = event["cell"]
                elif kind == "explosion":
                    explosions.add(event["id"])
                    self.explosions.append((tick, event))
                    self.markers.append((tick, "explosion", event["id"]))
                elif kind == "blast":
                    if event["id"] not in explosions:
                        raise ReplayError(f"{FORMAT}: frame {tick}: blast of unknown explosion {event['id']}")
                    self.blasts.append((tick, event))
                elif kind == "fire":
                    fire = Fire(tick, event)
                    fires[fire.id] = fire
                    self.fires.append(fire)
                    self.markers.append((tick, "fire", event["id"]))
                elif kind == "fire_size":
                    fire = fires.get(event["id"])
                    if fire is None:
                        raise ReplayError(f"{FORMAT}: frame {tick}: size of unknown fire {event['id']}")
                    fire.sizes.add(tick, event["size"])
                elif kind == "damage":
                    self.damage.append((tick, event))
                    tracks = self.things.get(event["victim"])
                    if tracks is not None and event["hit_points"] >= 0:
                        tracks.hit_points.add(tick, event["hit_points"])
                elif kind == "melee":
                    self.melee.append((tick, event))
                elif kind == "beam":
                    self.beams.append((tick, event))
                elif kind == "ability":
                    self.abilities.append((tick, event))
                    self.markers.append((tick, "cast", event["caster"]))
                elif kind == "death":
                    self.deaths[event["id"]] = (tick, event)
                    if event["id"] in self.pawns:
                        self.pawns[event["id"]].death = (tick, event)
                elif kind == "door":
                    self.doors.setdefault(event["id"], Track()).add(tick, event["open"])
                elif kind == "lord":
                    self.lords.setdefault(event["lord"], Track()).add(tick, (event["toil"], event["trigger"]))
                    if tick > self.first_tick:
                        self.markers.append((tick, "toil", event["lord"]))
                elif kind == "decision":
                    decision = Decision(tick, event)
                    if decision.pawn not in self.pawns:
                        raise ReplayError(f"{FORMAT}: frame {tick}: decision of {decision.pawn}, not a participant")
                    self.decisions.append(decision)
                    self.pawns[decision.pawn].decisions.append(decision)
                elif kind == "command_error":
                    if event["pawn"] not in self.pawns:
                        raise ReplayError(f"{FORMAT}: frame {tick}: command error of {event['pawn']}, "
                                          "not a participant")
                    self.command_errors.append((tick, event))
        self.markers.sort(key=lambda m: m[0])

    def _index(self):
        self.shot_ticks = [s.tick for s in self.shots]
        flights = [(s.impact_tick if s.impact_tick is not None else self.last_tick + 1) - s.tick for s in self.shots]
        self.longest_flight = max(flights, default=0)
        self.fires.sort(key=lambda f: f.start)
        self.fire_starts = [f.start for f in self.fires]
        burns = [(f.end if f.end is not None else self.last_tick + 1) - f.start for f in self.fires]
        self.longest_fire = max(burns, default=0)
        self.explosion_ticks = [t for t, _ in self.explosions]
        self.blast_ticks = [t for t, _ in self.blasts]
        self.melee_ticks = [t for t, _ in self.melee]
        self.beam_ticks = [t for t, _ in self.beams]
        self.damage_ticks = [t for t, _ in self.damage]
        self.decision_ticks = [d.tick for d in self.decisions]
        self.ability_ticks = [t for t, _ in self.abilities]
        self.flight_starts = [f.start for f in self.flights]
        flights = [(f.end if f.end is not None else self.last_tick + 1) - f.start for f in self.flights]
        self.longest_flight_time = max(flights, default=0)
        for tracks in self.pawns.values():
            tracks.decision_ticks = [d.tick for d in tracks.decisions]
        self.impacts = sorted((s for s in self.shots if s.impact_tick is not None), key=lambda s: s.impact_tick)
        self.impact_ticks = [s.impact_tick for s in self.impacts]

    # Queries.

    def team_of_thing(self, record):
        """The team index of a thing: a participant's team, else its faction's team, else None."""
        team = self.team_of_pawn.get(record["id"])
        if team is not None:
            return team
        return self.team_of_faction.get(record["faction"])

    def next_decision_tick(self, tick, pawn=None):
        ticks = self.pawns[pawn].decision_ticks if pawn is not None else self.decision_ticks
        i = bisect.bisect_right(ticks, tick)
        return ticks[i] if i < len(ticks) else None

    def previous_decision_tick(self, tick, pawn=None):
        ticks = self.pawns[pawn].decision_ticks if pawn is not None else self.decision_ticks
        i = bisect.bisect_left(ticks, tick) - 1
        return ticks[i] if i >= 0 else None

    def state_at(self, tick):
        """The fight after tick (clamped to the replay's ticks)."""
        tick = min(max(tick, self.first_tick), self.last_tick)
        state = State(tick)
        for thing_id, tracks in self.things.items():
            record = tracks.records.at(tick, tracks.record)
            state.things[thing_id] = ThingState(record, tracks.hit_points.at(tick, record["hit_points"]),
                                                tracks.present.at(tick, False))
        for pawn_id, tracks in self.pawns.items():
            state.pawns[pawn_id] = self._pawn_state(tracks, tick, state.things.get(pawn_id))
        for turret_id, tracks in self.turrets.items():
            # A turret's state is recorded while it stands on the map.
            if state.things[turret_id].spawned:
                state.turrets[turret_id] = self._turret_state(tracks, tick)
        for shield_id, tracks in self.shields.items():
            # So is a shield's.
            if state.things[shield_id].spawned:
                state.shields[shield_id] = self._shield_state(tracks, tick)
        for gas, cells in self.gas.items():
            densities = {}
            for index, track in cells.items():
                density = track.at(tick, 0)
                if density > 0:
                    densities[index] = density
            if densities:
                state.gas[gas] = dict(sorted(densities.items()))
        lo = bisect.bisect_left(self.flight_starts, tick - self.longest_flight_time)
        hi = bisect.bisect_right(self.flight_starts, tick)
        for flight in self.flights[lo:hi]:
            if flight.end is None or tick < flight.end:
                record, fraction = flight.at(tick)
                state.flights.append((flight, record, fraction))
        for effect in self.effects:
            if effect.start <= tick and (effect.end is None or tick < effect.end):
                state.effects.setdefault(effect.pawn, []).append(
                    EffectState(effect, effect.ticks.value_at(tick), effect.ticks.start_at(tick)))
        state.casts = self._window(self.abilities, self.ability_ticks, tick - self.CAST_TICKS, tick)
        for door_id, track in self.doors.items():
            if track.index_at(tick) >= 0:
                state.doors[door_id] = track.at(tick)
        for lord_id, track in self.lords.items():
            span = track.span_at(tick)
            if span is not None:
                (toil, trigger), since, _ = span
                state.lords[lord_id] = {"toil": toil, "trigger": trigger, "since": since}
        lo = bisect.bisect_left(self.shot_ticks, tick - self.longest_flight)
        hi = bisect.bisect_right(self.shot_ticks, tick)
        for shot in self.shots[lo:hi]:
            end = shot.impact_tick if shot.impact_tick is not None else self.last_tick + 1
            if shot.tick <= tick < end:
                state.projectiles.append((shot, shot.position_at(tick)))
            if shot.tick == tick:
                state.shots_fired.append(shot)
        lo = bisect.bisect_left(self.fire_starts, tick - self.longest_fire)
        hi = bisect.bisect_right(self.fire_starts, tick)
        state.fires = [f for f in self.fires[lo:hi] if f.end is None or tick < f.end]
        recent = tick - self.RECENT_TICKS
        state.explosions = self._window(self.explosions, self.explosion_ticks, recent, tick)
        state.blasts = self._window(self.blasts, self.blast_ticks, recent, tick)
        state.melee = self._window(self.melee, self.melee_ticks, recent, tick)
        state.beams = self._window(self.beams, self.beam_ticks, recent, tick)
        state.damage = self._window(self.damage, self.damage_ticks, recent, tick)
        lo = bisect.bisect_right(self.impact_ticks, recent)
        hi = bisect.bisect_right(self.impact_ticks, tick)
        state.impacts = self.impacts[lo:hi]
        state.rewards = self.rewards[:bisect.bisect_right(self.reward_ticks, tick)]
        outcome = self.replay.outcome
        if outcome["state"] != "running" and outcome["end_tick"] >= 0 and tick >= outcome["end_tick"]:
            state.outcome = outcome
        return state

    @staticmethod
    def _window(items, ticks, after, until):
        return items[bisect.bisect_right(ticks, after):bisect.bisect_right(ticks, until)]

    def _pawn_state(self, tracks, tick, thing):
        fields = tracks.fields
        if fields["cell"].index_at(tick) < 0:
            return None
        stance, since, until = fields["stance"].span_at(tick)
        pawn = PawnState()
        pawn.id = tracks.id
        for name in PAWN_FIELDS:
            if name not in COUNTERS:
                setattr(pawn, name, fields[name].at(tick))
        pawn.stance = stance
        pawn.stance_since = since
        pawn.stance_until = until
        pawn.stance_ticks = fields["stance_ticks"].value_at(tick)
        pawn.stance_total = fields["stance_ticks"].start_at(tick)
        pawn.stun = fields["stun"].value_at(tick)
        pawn.stun_total = fields["stun"].start_at(tick)
        pawn.stagger = fields["stagger"].value_at(tick)
        # rwsim-replay-3 and -2 record no invisibility.
        pawn.invisible = fields["invisible"].at(tick, False)
        # Combat Extended's state, None where the replay records none.
        for name in CE_PAWN_FIELDS:
            if name not in COUNTERS:
                setattr(pawn, name, fields[name].at(tick))
        pawn.reload = fields["reload"].value_at(tick)
        pawn.reload_total = fields["reload"].start_at(tick)
        pawn.spawned = thing.spawned if thing is not None else False
        i = bisect.bisect_right(tracks.decision_ticks, tick) - 1
        pawn.decision = tracks.decisions[i] if i >= 0 else None
        pawn.death = tracks.death[1] if tracks.death is not None and tracks.death[0] <= tick else None
        return pawn

    @staticmethod
    def _turret_state(tracks, tick):
        fields = tracks.fields
        turret = TurretState()
        turret.id = tracks.id
        turret.active = fields["active"].at(tick)
        turret.powered = fields["powered"].at(tick)
        turret.stunned = fields["stunned"].at(tick)
        turret.warmup = fields["warmup"].value_at(tick)
        turret.warmup_total = fields["warmup"].start_at(tick)
        turret.cooldown = fields["cooldown"].value_at(tick)
        turret.cooldown_total = fields["cooldown"].start_at(tick)
        turret.target = fields["target"].at(tick)
        turret.battery = fields["battery"].value_at(tick)
        turret.battery_total = fields["battery"].start_at(tick)
        return turret

    @staticmethod
    def _shield_state(tracks, tick):
        fields = tracks.fields
        shield = ShieldState()
        shield.id = tracks.id
        for name in ("radius", "hit_points", "max_hit_points", "active"):
            setattr(shield, name, fields[name].at(tick))
        shield.charging = fields["charging"].value_at(tick)
        shield.charging_total = fields["charging"].start_at(tick)
        shield.disarmed = fields["disarmed"].value_at(tick)
        shield.expires = fields["expires"].value_at(tick)
        shield.expires_total = fields["expires"].start_at(tick)
        return shield


class ThingState:
    __slots__ = ("record", "hit_points", "spawned")

    def __init__(self, record, hit_points, spawned):
        self.record = record
        self.hit_points = hit_points
        self.spawned = spawned


class PawnState:
    """A participant after a tick: the recorded fields (PAWN_FIELDS; a target is a thing id, an (x, z) cell or
    None), the counters' values with the full span of their run (stance_total, stun_total, reload_total), the
    stance's span of ticks, whether it is spawned, its last decision and its death (the death event once it died);
    Combat Extended's fields (CE_PAWN_FIELDS) are None in a replay without its state."""

    __slots__ = ("id",) + PAWN_FIELDS + CE_PAWN_FIELDS + ("stance_since", "stance_until", "stance_total", "stun_total",
                                                          "reload_total", "spawned", "decision", "death")


class TurretState:
    """A standing turret after a tick; battery and battery_total are None for a turret without one."""

    __slots__ = ("id", "active", "powered", "stunned", "warmup", "warmup_total", "cooldown", "cooldown_total",
                 "target", "battery", "battery_total")


class ShieldState:
    """A standing shield bubble after a tick: its radius, hit points (-1 for none), whether it is active, the
    charging and disarmed counters, and its burnout (expires, with the run's start in expires_total; None without
    the comp)."""

    __slots__ = ("id", "radius", "hit_points", "max_hit_points", "active", "charging", "charging_total", "disarmed",
                 "expires", "expires_total")


class EffectState:
    """A timed effect on a pawn after a tick: the Effect, its ticks left and the count its run began with."""

    __slots__ = ("effect", "ticks", "total")

    def __init__(self, effect, ticks, total):
        self.effect = effect
        self.ticks = ticks
        self.total = total


class State:
    """The fight after one tick.

    things: every thing the replay knows by id (pawns included), with its hit points and whether it is
    spawned; pawns: each participant's state; turrets: each standing turret's state; shields: each standing
    shield's state; doors: open or closed; lords: toil, trigger and since; projectiles: (Shot, ground position) in
    flight; shots_fired: launched this tick; fires burning (Fire.size_at gives a size); gas: per gas the cells
    (index z * width + x) holding it and their densities; flights in the air: (Flight, its record in force, the
    share flown); effects: per pawn its timed effects (EffectState); impacts, explosions, blasts (cells
    affected), melee blows, beam shots and damage of the last RECENT_TICKS ticks; casts: the ability uses
    (tick, event) of the last CAST_TICKS ticks; rewards up to the tick; outcome once decided."""

    def __init__(self, tick):
        self.tick = tick
        self.things = {}
        self.pawns = {}
        self.turrets = {}
        self.shields = {}
        self.doors = {}
        self.lords = {}
        self.projectiles = []
        self.shots_fired = []
        self.fires = []
        self.gas = {}
        self.flights = []
        self.effects = {}
        self.casts = []
        self.impacts = []
        self.explosions = []
        self.blasts = []
        self.melee = []
        self.beams = []
        self.damage = []
        self.rewards = []
        self.outcome = None

    def destroyed(self):
        """The ids of the buildings no longer spawned."""
        return sorted(i for i, t in self.things.items() if t.record["type"] == "building" and not t.spawned)
