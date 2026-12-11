"""Draws ticks of an rwsim-replay-4 fight as one static SVG (for tests and docs).

    python3 -m tools.replay.svg REPLAY.json -o tick.svg --tick 1200 [--tick 1500 ...] [--every N]
        [--cell 12] [--columns 4] [--pack data/packs/vanilla.json]

Each tick is a panel with its tick number: terrain and roofs, structures with
their hit point bars (destroyed ones dashed), doors open or closed in their
owner's color, turrets with their recorded state (an inactive one crossed
out, the warmup or cooldown ring, a line to the current target), fires sized
by their recorded size, the cells the explosions of the last ticks affected
with their radius ring, projectiles with their tracers, beam shots, melee
blows (a hit slashed, a miss ringed, a dodge arced), and pawns colored by
team with facing, health, downed marks, dead pawns crossed out where they
died, the stance ring from the recorded ticks left, stun spikes and a
stagger arc, the intent arrow, the pather's destination and the job's
target, the warmup's aim line to the stance's target and the candidate cell
a policy's Move picked with its row and generator. The full suite's state
is drawn as the page draws it: gas cells shaded by density, shield bubbles
(active or down, hit points, burnout), jump flights on their arc with the
pawn in the air, ability casts (a burst at the caster with the ability's
label, a line to the target, a teleport's origin and destination), raised
rocks with their fall, a tactical turret's battery, invisible pawns
translucent with a shimmer, and effect badges (stunned, berserk, buffed,
debuffed, invisible). A fight that records Combat Extended's state adds its
marks: each pawn's suppression bar (to ten times its threshold, colored when
suppressed or hunkering), magazine bar, reload ring and aim mode tag (AIM,
SNAP, SUPP), hunker and crouch badges, pellet and fragment streaks, and a
slit across each embrasure. The colors are style.py's, light by default and
dark under prefers-color-scheme. Elements carry their ids (data-thing, data-pawn,
data-turret-target, data-shield, data-flight, data-cast, ...) and classes,
so a test can find them.
"""

import argparse
import math
import sys
from xml.sax.saxutils import escape

from tools.maps.catalog import DEFAULT_PACK
from tools.replay.defs import FLAG, DefFacts, DefsError, Scene
from tools.replay.model import GASES, ReplayError, Timeline, load_replay
from tools.replay.style import CE_THEMES, TEAM_COLORS, THEMES, hex_color, shade

LABEL_HEIGHT = 18
GAP = 8
# How long a pellet's or a fragment's streak stays after it stopped.
SPRAY_TICKS = 10


def _f(value):
    """A coordinate with at most two decimals and no trailing zeros."""
    text = f"{value:.2f}".rstrip("0").rstrip(".")
    return "0" if text == "-0" else text


class _Panel:
    def __init__(self, height, cell, left, top):
        self.height = height
        self.cell = cell
        self.left = left
        self.top = top

    def x(self, world_x):
        return self.left + world_x * self.cell

    def y(self, world_z):
        return self.top + (self.height - world_z) * self.cell

    def rect(self, min_x, min_z, max_x, max_z, inset=0.0):
        c = self.cell
        return (f'x="{_f(self.x(min_x + inset))}" y="{_f(self.y(max_z + 1 - inset))}" '
                f'width="{_f((max_x - min_x + 1 - 2 * inset) * c)}" height="{_f((max_z - min_z + 1 - 2 * inset) * c)}"')


def _ce_rules(theme):
    """The style of Combat Extended's marks (style.CE_THEMES), for a fight that records its state."""
    t, base = CE_THEMES[theme], THEMES[theme]
    return "".join([f".ce-bar{{fill:rgba(0,0,0,0.5)}}", f".ce-suppression{{fill:{t['suppression']}}}",
                    f".ce-suppression.suppressed{{fill:{t['suppressed']}}}",
                    f".ce-suppression.hunkered{{fill:{t['hunker']}}}", f".magazine{{fill:{t['magazine']}}}",
                    f".magazine.empty{{fill:{base['hp_bad']}}}", f".reload{{stroke:{t['reload']};fill:none}}",
                    ".mode-tag{font:8px system-ui,sans-serif}",
                    f".mode-aimed_shot{{fill:{t['mode_aimed_shot']}}}", f".mode-snapshot{{fill:{t['mode_snapshot']}}}",
                    f".mode-suppress_fire{{fill:{t['mode_suppress_fire']}}}", f".pellet{{stroke:{t['pellet']}}}",
                    f".fragment{{stroke:{t['fragment']}}}", f".embrasure-slit{{stroke:{t['embrasure']}}}",
                    f".badge.hunker{{fill:{t['hunker']}}}", f".badge.crouch{{fill:{t['crouch']}}}"])


def _style(scene, combat_extended=False):
    def rules(theme):
        t = THEMES[theme]
        out = [f".bg{{fill:{t['bg']}}}", f".label{{fill:{t['text']};font:12px system-ui,sans-serif}}",
               f".roof{{fill:{t['roof']}}}", f".wall{{fill:{t['wall']}}}", f".cover,.turret{{fill:{t['wall']}}}",
               f".item{{fill:{t['neutral']}}}", f".outline{{stroke:{t['outline']}}}",
               f".destroyed{{fill:none;stroke:{t['destroyed']};stroke-dasharray:3 2}}",
               f".fire{{fill:{t['fire']};opacity:0.85}}", f".explosion{{fill:{t['explosion']};opacity:0.4}}",
               f".tracer{{stroke:{t['tracer']}}}", f".projectile{{stroke:{t['bullet']}}}",
               f".dead{{stroke:{t['dead']};fill:none}}", f".aim{{stroke:{t['aim']};stroke-dasharray:3 2}}",
               f".warmup{{stroke:{t['aim']};fill:none}}", f".cooldown{{stroke:{t['cooldown']};fill:none}}",
               f".hp-good{{fill:{t['hp_good']}}}", f".hp-bad{{fill:{t['hp_bad']}}}", f".facing{{stroke:{t['panel']}}}",
               f".neutral{{fill:{t['neutral']};stroke:{t['neutral']}}}", f".mental{{stroke:{t['mental']};fill:none}}",
               f".vip{{stroke:{t['vip']};fill:none;stroke-dasharray:2 2}}", f".power{{fill:{t['power']}}}",
               f".stun{{stroke:{t['stun']};fill:none}}", f".stagger{{stroke:{t['stagger']};fill:none}}",
               f".inactive{{stroke:{t['destroyed']}}}", f".blast{{fill:{t['explosion']};opacity:0.5}}",
               f".blast-ring{{stroke:{t['explosion']};fill:none}}", f".beam{{stroke:{t['beam']}}}",
               f".melee.hit{{stroke:{t['hp_bad']}}}", f".melee.miss{{stroke:{t['muted']};fill:none}}",
               f".melee.dodge{{stroke:{t['dodge']};fill:none}}", f".pick{{stroke:{t['pick']};fill:none}}",
               f".pick-label{{fill:{t['pick']};font:10px system-ui,sans-serif}}",
               f".gas-BlindSmoke{{fill:{t['smoke']}}}", f".gas-ToxGas{{fill:{t['tox_gas']}}}",
               f".gas-RotStink{{fill:{t['rot_stink']}}}", f".gas-DeadlifeDust{{fill:{t['deadlife']}}}",
               f".shield.down{{stroke:{t['muted']};fill:none;stroke-dasharray:4 3}}",
               f".burnout{{stroke:{t['shield']};fill:none}}", f".rock{{stroke:{t['outline']}}}",
               f".rock-life{{stroke:{t['rock']};fill:none}}", f".battery{{fill:{t['battery']}}}",
               f".flight{{fill:none;stroke-dasharray:4 3}}", f".flight-shadow{{fill:rgba(0,0,0,0.3)}}",
               f".shield-hp.good{{stroke:{t['hp_good']};fill:none}}",
               f".shield-hp.bad{{stroke:{t['hp_bad']};fill:none}}",
               f".cast{{stroke:{t['cast']};fill:none}}",
               f".cast-label{{fill:{t['cast']};font:10px system-ui,sans-serif}}",
               f".shimmer{{stroke:{t['shimmer']};fill:none;stroke-dasharray:2 2}}",
               f".badge.stun{{fill:{t['stun']}}}", f".badge.berserk{{fill:{t['mental']}}}",
               f".badge.buff{{fill:{t['buff']}}}", f".badge.debuff{{fill:{t['debuff']}}}",
               f".badge.invisible{{fill:{t['shimmer']}}}",
               f".badge-label{{fill:{t['panel']};font:8px system-ui,sans-serif}}"]
        for i, color in enumerate(TEAM_COLORS[theme]):
            out.append(f".team{i}{{fill:{color};stroke:{color}}}")
        out.append(f".pawn .body{{stroke:{t['outline']}}}")
        for i, terrain in enumerate(scene.terrain):
            out.append(f".t{i}{{fill:{hex_color(shade(tuple(terrain['color']), t['terrain_shade']))}}}")
        for i, facts in enumerate(scene.facts):
            if "color" in facts:
                out.append(f".f{i}{{fill:{hex_color(shade(tuple(facts['color']), t['stuff_shade']))}}}")
        if combat_extended:
            out.append(_ce_rules(theme))
        return "".join(out)
    return (f"<style>{rules('light')}@media (prefers-color-scheme: dark){{{rules('dark')}}}"
            ".intent,.aim,.tracer,.projectile,.facing,.path,.job-target,.turret-target,.beam,.melee,.flight,.cast,"
            ".shimmer,.rock-life,.burnout,.shield-hp,.shield.inner{fill:none}"
            + (".pellet,.fragment,.embrasure-slit{fill:none}" if combat_extended else "")
            + "</style>")


def _team_class(team):
    return "neutral" if team is None else f"team{team % len(TEAM_COLORS['light'])}"


def _terrain(out, panel, replay):
    w = replay.width
    for z in range(replay.height):
        x = 0
        while x < w:
            value = replay.terrain[z * w + x]
            end = x
            while end + 1 < w and replay.terrain[z * w + end + 1] == value:
                end += 1
            out.append(f'<rect class="t{value}" {panel.rect(x, z, end, z)}/>')
            x = end + 1
    for z in range(replay.height):
        x = 0
        while x < w:
            if replay.roofs[z * w + x] < 0:
                x += 1
                continue
            end = x
            while end + 1 < w and replay.roofs[z * w + end + 1] >= 0:
                end += 1
            out.append(f'<rect class="roof" {panel.rect(x, z, end, z)}/>')
            x = end + 1


# Participants are drawn from their tracks (_pawns); any other pawn and a corpse where its record puts it. An
# ethereal thing (a flyer, the skipshield) is drawn as its flight or its bubble.
DRAW_ORDER = {"ethereal": 0, "plant": 0, "item": 1, "corpse": 1, "tree": 2, "cover": 3, "projector": 3, "building": 4,
              "wall": 5, "rock": 5, "door": 6, "turret": 7, "pawn": 8}


def _things(out, panel, timeline, scene, state):
    c = panel.cell
    order = sorted((t for t in timeline.things if t not in timeline.participants),
                   key=lambda t: (DRAW_ORDER[scene.facts_of(t)["cls"]], t))
    for thing_id in order:
        thing = state.things[thing_id]
        record, facts = thing.record, scene.facts_of(thing_id)
        rect = scene.footprint(record)
        team = timeline.team_of_thing(record)
        attrs = f'data-thing="{thing_id}"'
        cls = facts["cls"]
        color = f" f{scene.fact_of[thing_id]}" if "color" in facts else ""
        if cls == "ethereal" or (cls == "rock" and not thing.spawned):
            continue
        if not thing.spawned:
            if record["type"] == "building" and timeline.things[thing_id].present.index_at(state.tick) > 0:
                out.append(f'<rect class="destroyed" {attrs} {panel.rect(*rect, inset=0.1)}/>')
            continue
        if cls == "wall":
            out.append(f'<rect class="wall{color}" {attrs} {panel.rect(*rect)}/>')
            if record.get("embrasure"):
                # A Combat Extended embrasure: a slit along the wall's run, which a crouching pawn fires over.
                cx, cz = (rect[0] + rect[2] + 1) / 2, (rect[1] + rect[3] + 1) / 2
                north_south = any(_wall_at(timeline, scene, state, record["x"], record["z"] + dz) for dz in (-1, 1))
                dx, dz = (0.0, 0.36) if north_south else (0.36, 0.0)
                _line(out, panel, "embrasure-slit", f'data-embrasure="{thing_id}"', (cx - dx, cz - dz),
                      (cx + dx, cz + dz), max(1.5, c * 0.2))
        elif cls == "rock":
            # Raised rocks, with an arc through the life left until they fall.
            life = rock_life(timeline, thing_id, facts, state.tick)
            out.append(f'<rect class="rock{color}" {attrs} data-falls="{life[2]}" {panel.rect(*rect, inset=0.03)} '
                       f'stroke-width="{_f(max(1.0, c * 0.06))}"/>')
            cx, cz = (rect[0] + rect[2] + 1) / 2, (rect[1] + rect[3] + 1) / 2
            out.append(_arc(panel.x(cx), panel.y(cz), 0.32 * c, life[0] / life[1], "rock-life",
                            f'data-rock-life="{thing_id}"', max(1.2, c * 0.08)))
        elif cls == "projector":
            cx, cz = (rect[0] + rect[2] + 1) / 2, (rect[1] + rect[3] + 1) / 2
            points = " ".join(f"{_f(panel.x(cx + dx))},{_f(panel.y(cz + dz))}"
                              for dx, dz in ((0, 0.3), (0.3, 0), (0, -0.3), (-0.3, 0)))
            out.append(f'<polygon class="projector {_team_class(team)} outline" {attrs} points="{points}"/>')
        elif cls == "door":
            is_open = state.doors.get(thing_id, False)
            style = f"stroke-width:{_f(c * 0.12)}" + (";fill-opacity:0.25;stroke-dasharray:3 2" if is_open else "")
            out.append(f'<rect class="door {"open" if is_open else "closed"} {_team_class(team)}{color}" {attrs} '
                       f'{panel.rect(*rect, inset=0.04)} style="{style}"/>')
        elif cls == "cover":
            inset = max(0.08, (1 - facts.get("fill", 0.5)) * 0.35)
            out.append(f'<rect class="cover outline{color}" {attrs} {panel.rect(*rect, inset=inset)}/>')
        elif cls == "item":
            out.append(f'<rect class="item outline{color}" {attrs} {panel.rect(*rect, inset=0.18)}/>')
        elif cls == "pawn":
            out.append(f'<circle class="{_team_class(team)} outline" {attrs} cx="{_f(panel.x(record["x"] + 0.5))}" '
                       f'cy="{_f(panel.y(record["z"] + 0.5))}" r="{_f(0.3 * c)}"/>')
        elif cls == "corpse":
            x, z = record["x"], record["z"]
            out.append(f'<path class="dead" {attrs} d="M{_f(panel.x(x + 0.25))} {_f(panel.y(z + 0.25))}'
                       f'L{_f(panel.x(x + 0.75))} {_f(panel.y(z + 0.75))}M{_f(panel.x(x + 0.25))} '
                       f'{_f(panel.y(z + 0.75))}L{_f(panel.x(x + 0.75))} {_f(panel.y(z + 0.25))}"/>')
        elif cls in ("tree", "plant"):
            r = 0.38 if cls == "tree" else 0.18
            out.append(f'<circle class="{cls}" {attrs} cx="{_f(panel.x(record["x"] + 0.5))}" '
                       f'cy="{_f(panel.y(record["z"] + 0.5))}" r="{_f(r * c)}" style="fill:#3f7d3a"/>')
        elif cls == "turret":
            cx = (rect[0] + rect[2] + 1) / 2
            cz = (rect[1] + rect[3] + 1) / 2
            r = (rect[2] - rect[0] + 1) * 0.3 * c
            turret = state.turrets.get(thing_id)
            active = turret is None or turret.active
            out.append(f'<rect class="turret outline{color}" {attrs} {panel.rect(*rect, inset=0.12)}/>')
            out.append(f'<circle class="{_team_class(team) if active else "neutral"}" cx="{_f(panel.x(cx))}" '
                       f'cy="{_f(panel.y(cz))}" r="{_f(r)}"/>')
            if turret is not None:
                if turret.warmup > 0:
                    out.append(_ring(panel.x(cx), panel.y(cz), r + max(2.0, c * 0.12), "warmup", turret.warmup,
                                     turret.warmup_total, c, f'data-turret-ring="{thing_id}"'))
                elif turret.cooldown > 0:
                    out.append(_ring(panel.x(cx), panel.y(cz), r + max(2.0, c * 0.12), "cooldown", turret.cooldown,
                                     turret.cooldown_total, c, f'data-turret-ring="{thing_id}"'))
                if not active:
                    out.append(f'<line class="inactive" data-inactive="{thing_id}" '
                               f'x1="{_f(panel.x(rect[0] + 0.15))}" y1="{_f(panel.y(rect[1] + 0.15))}" '
                               f'x2="{_f(panel.x(rect[2] + 0.85))}" y2="{_f(panel.y(rect[3] + 0.85))}" '
                               f'stroke-width="{_f(max(1.5, c * 0.08))}"/>')
                if turret.stunned:
                    out.append(_stun(panel.x(cx), panel.y(cz), r, c, f'data-stun="{thing_id}"'))
                if turret.battery is not None and turret.battery_total:
                    frac = max(0.0, turret.battery / turret.battery_total)
                    width = (rect[2] - rect[0] + 1) * 0.8 * c
                    out.append(f'<rect class="{"battery" if frac > 0 else "hp-bad"}" data-battery="{thing_id}" '
                               f'data-left="{turret.battery}" x="{_f(panel.x(rect[0] + 0.1))}" '
                               f'y="{_f(panel.y(rect[1] + 0.02))}" width="{_f(width * frac)}" '
                               f'height="{_f(max(2, c * 0.1))}"/>')
                target = _target_position(timeline, state, turret.target)
                if target is not None:
                    out.append(f'<line class="turret-target {_team_class(team)}" data-turret-target="{thing_id}" '
                               f'x1="{_f(panel.x(cx))}" y1="{_f(panel.y(cz))}" x2="{_f(panel.x(target[0]))}" '
                               f'y2="{_f(panel.y(target[1]))}" stroke-width="{_f(max(1.0, c * 0.05))}" '
                               f'stroke-dasharray="2 2"/>')
        else:
            out.append(f'<rect class="building outline {_team_class(team)}" {attrs} {panel.rect(*rect, inset=0.06)} '
                       f'style="fill-opacity:0.55"/>')
            if facts["flags"] & FLAG["power"]:
                # A lightning bolt in the top right corner, as the page draws it.
                x, z = rect[2] + 0.8, rect[3] + 0.8
                bolt = ((0.06, 0.2), (-0.1, -0.02), (0.0, -0.02), (-0.06, -0.2), (0.1, 0.04), (0.0, 0.04))
                points = " ".join(f"{_f(panel.x(x + dx))},{_f(panel.y(z + dz))}" for dx, dz in bolt)
                out.append(f'<polygon class="power" points="{points}"/>')
        if thing.hit_points >= 0 and 0 < record["max_hit_points"] and thing.hit_points < record["max_hit_points"]:
            frac = max(0.0, thing.hit_points / record["max_hit_points"])
            width = (rect[2] - rect[0] + 1) * 0.9 * c
            bar = "hp-good" if frac > 0.5 else "hp-bad"
            out.append(f'<rect class="{bar}" data-hp="{thing_id}" x="{_f(panel.x(rect[0] + 0.05))}" '
                       f'y="{_f(panel.y(rect[1] + 0.16))}" width="{_f(width * frac)}" '
                       f'height="{_f(max(2, c * 0.11))}"/>')


def _wall_at(timeline, scene, state, x, z):
    """A standing wall (or embrasure) stands on the cell."""
    return any(t.spawned and t.record["x"] == x and t.record["z"] == z and scene.facts_of(i)["cls"] == "wall"
               for i, t in state.things.items() if t.record["type"] == "building")


def rock_life(timeline, thing_id, facts, tick):
    """(left, total, fall): a raised rock's ticks until it falls and its whole life, from its spawn to its
    recorded despawn, else its CompLifespan from its spawn."""
    present = timeline.things[thing_id].present
    i = present.index_at(tick)
    spawn = present.ticks[i]
    fall = present.ticks[i + 1] if i + 1 < len(present) else spawn + facts["lifespan"]
    return max(0, fall - tick), max(1, fall - spawn), fall


def _arc(cx, cy, radius, frac, cls, attrs, width):
    """A clockwise arc from twelve o'clock through the share frac of the circle."""
    length = 2 * math.pi * radius
    return (f'<circle class="{cls}" {attrs} cx="{_f(cx)}" cy="{_f(cy)}" r="{_f(radius)}" '
            f'stroke-width="{_f(width)}" stroke-dasharray="{_f(length * min(1.0, max(0.0, frac)))} {_f(length)}" '
            f'transform="rotate(-90 {_f(cx)} {_f(cy)})"/>')


def _ring(cx, cy, radius, kind, left, total, cell, attrs):
    """A warmup ring filling (or a cooldown ring emptying) as the recorded ticks left run out of their run's
    total."""
    done = min(1.0, max(0.0, 1 - left / total)) if total else 0.5
    frac = done if kind == "warmup" else 1 - done
    length = 2 * math.pi * radius
    return (f'<circle class="{kind}" {attrs} cx="{_f(cx)}" cy="{_f(cy)}" r="{_f(radius)}" '
            f'stroke-width="{_f(max(1.5, cell * 0.1))}" stroke-dasharray="{_f(length * frac)} {_f(length)}" '
            f'transform="rotate(-90 {_f(cx)} {_f(cy)})"/>')


def _stun(cx, cy, radius, cell, attrs):
    """Eight short spikes around a stunned pawn or turret."""
    spikes = "".join(f"M{_f(cx + math.cos(a) * radius * 1.15)} {_f(cy + math.sin(a) * radius * 1.15)}"
                     f"L{_f(cx + math.cos(a) * radius * 1.55)} {_f(cy + math.sin(a) * radius * 1.55)}"
                     for a in (i * math.pi / 4 for i in range(8)))
    return f'<path class="stun" {attrs} d="{spikes}" stroke-width="{_f(max(1.2, cell * 0.06))}"/>'


def _line(out, panel, cls, attrs, start, end, width, dash=""):
    out.append(f'<line class="{cls}" {attrs} x1="{_f(panel.x(start[0]))}" y1="{_f(panel.y(start[1]))}" '
               f'x2="{_f(panel.x(end[0]))}" y2="{_f(panel.y(end[1]))}" stroke-width="{_f(width)}"'
               + (f' stroke-dasharray="{dash}"' if dash else "") + "/>")


def _pawns(out, panel, timeline, state):
    c = panel.cell
    for pawn_id, pawn in sorted(state.pawns.items(), key=lambda kv: (not kv[1].dead, not kv[1].downed, kv[0])):
        if pawn is None or not (pawn.spawned or pawn.dead):
            continue
        team = timeline.team_of_pawn[pawn_id]
        # A dead pawn lies where its death event puts it.
        cell = pawn.death["cell"] if pawn.death is not None else pawn.cell
        x, z = cell[0] + 0.5, cell[1] + 0.5
        cx, cy, r = panel.x(x), panel.y(z), 0.36 * c
        team_cls = _team_class(team)
        intent = pawn.intent
        if not pawn.dead and pawn.spawned:
            move_cell = (intent["x"], intent["z"]) if intent is not None and intent["kind"] == "move" else None
            target = None
            if move_cell is not None and move_cell != tuple(pawn.cell):
                target = (move_cell[0] + 0.5, move_cell[1] + 0.5)
            elif intent is not None and intent["kind"] == "attack":
                target = _position(timeline, state, intent["target"]) if intent.get("target", -1) >= 0 \
                    else (intent["x"] + 0.5, intent["z"] + 0.5)
            if target is not None:
                dash = ' stroke-dasharray="4 3"' if intent["kind"] == "move" else ""
                out.append(f'<line class="intent {team_cls}" data-intent="{pawn_id}" x1="{_f(cx)}" y1="{_f(cy)}" '
                           f'x2="{_f(panel.x(target[0]))}" y2="{_f(panel.y(target[1]))}" '
                           f'stroke-width="{_f(max(1.0, c * 0.07))}"{dash} marker-end="url(#arrow)"/>')
            # Where the pather goes (unless that is the Move intent's cell) and the job's target thing, for every
            # pawn.
            if pawn.destination is not None and pawn.destination != move_cell:
                destination = _target_position(timeline, state, pawn.destination)
                if destination is not None:
                    _line(out, panel, f"path {team_cls}", f'data-destination="{pawn_id}"', (x, z), destination,
                          max(1.0, c * 0.05), "3 3")
            job = pawn.job_target
            attacking = intent is not None and intent["kind"] == "attack" and intent.get("target") == job
            aimed = pawn.stance == "warmup" and pawn.aim == job
            if isinstance(job, int) and job != pawn_id and job != pawn.destination and not attacking and not aimed:
                job_target = _position(timeline, state, job)
                if job_target is not None:
                    _line(out, panel, f"job-target {team_cls}", f'data-job-target="{pawn_id}"', (x, z), job_target,
                          max(1.0, c * 0.05), "1 3")
            _candidate(out, panel, pawn)
        if pawn.stance == "warmup" and not pawn.dead and pawn.spawned:
            target = _target_position(timeline, state, pawn.aim)
            if target is not None:
                out.append(f'<line class="aim" data-aim="{pawn_id}" x1="{_f(cx)}" y1="{_f(cy)}" '
                           f'x2="{_f(panel.x(target[0]))}" y2="{_f(panel.y(target[1]))}"/>')
        if pawn.dead:
            k = r * 0.7
            out.append(f'<g class="pawn dead" data-pawn="{pawn_id}" data-x="{cell[0]}" data-z="{cell[1]}">'
                       f'<path class="dead" d="M{_f(cx - k)} {_f(cy - k)}L{_f(cx + k)} {_f(cy + k)}'
                       f'M{_f(cx - k)} {_f(cy + k)}L{_f(cx + k)} {_f(cy - k)}" stroke-width="{_f(max(1.5, c * 0.1))}"/>'
                       f'<circle class="{team_cls}" cx="{_f(cx)}" cy="{_f(cy)}" r="{_f(r * 0.8)}" '
                       f'style="fill:none"/></g>')
            continue
        state_cls = "downed" if pawn.downed else "standing"
        out.append(f'<g class="pawn {state_cls}" data-pawn="{pawn_id}" data-x="{pawn.cell[0]}" '
                   f'data-z="{pawn.cell[1]}">')
        if pawn.downed:
            out.append(f'<ellipse class="{team_cls}" cx="{_f(cx)}" cy="{_f(cy + r * 0.25)}" rx="{_f(r)}" '
                       f'ry="{_f(r * 0.5)}" style="opacity:0.6"/>')
        else:
            angle = (math.pi / 2, 0.0, -math.pi / 2, math.pi)[pawn.rot]
            # A psychologically invisible pawn is translucent, in a shimmering ring.
            fade = ' style="opacity:0.35"' if pawn.invisible else ""
            out.append(f'<circle class="body {team_cls}" cx="{_f(cx)}" cy="{_f(cy)}" r="{_f(r)}"{fade}/>')
            if pawn.invisible:
                out.append(f'<circle class="shimmer" data-invisible="{pawn_id}" cx="{_f(cx)}" cy="{_f(cy)}" '
                           f'r="{_f(r + max(2.0, c * 0.12))}" stroke-width="{_f(max(1.5, c * 0.08))}"/>')
            out.append(f'<line class="facing" x1="{_f(cx)}" y1="{_f(cy)}" x2="{_f(cx + math.cos(angle) * r)}" '
                       f'y2="{_f(cy - math.sin(angle) * r)}" stroke-width="{_f(max(1.5, c * 0.09))}"/>')
        if pawn.stance != "mobile":
            out.append(_ring(cx, cy, r + max(2.0, c * 0.1), pawn.stance, pawn.stance_ticks, pawn.stance_total, c,
                             f'data-left="{pawn.stance_ticks}"'))
        if pawn.stun > 0:
            out.append(_stun(cx, cy, r, c, f'data-stun="{pawn_id}"'))
        if pawn.stagger > 0:
            ring = r + max(4.0, c * 0.2)
            out.append(f'<path class="stagger" data-stagger="{pawn_id}" '
                       f'd="M{_f(cx + math.cos(0.15 * math.pi) * ring)} {_f(cy + math.sin(0.15 * math.pi) * ring)}'
                       f'A{_f(ring)} {_f(ring)} 0 0 1 {_f(cx + math.cos(0.85 * math.pi) * ring)} '
                       f'{_f(cy + math.sin(0.85 * math.pi) * ring)}" stroke-width="{_f(max(1.5, c * 0.1))}" '
                       f'stroke-dasharray="2 1.5"/>')
        if pawn.health < 1:
            bar = "hp-good" if pawn.health > 0.5 else "hp-bad"
            out.append(f'<rect class="{bar}" x="{_f(cx - r)}" y="{_f(cy + r + 2)}" '
                       f'width="{_f(2 * r * max(0.0, pawn.health))}" height="{_f(max(2, c * 0.1))}"/>')
        if timeline.participants[pawn_id]["vip_value"] > 0:
            out.append(f'<circle class="vip" cx="{_f(cx)}" cy="{_f(cy)}" r="{_f(r + max(4, c * 0.25))}"/>')
        if pawn.mental:
            out.append(f'<circle class="mental" cx="{_f(cx)}" cy="{_f(cy)}" r="{_f(r * 0.55)}" '
                       f'stroke-width="{_f(max(2, c * 0.1))}"/>')
        if pawn.suppression is not None and not pawn.downed:
            _ce_marks(out, pawn, cx, cy, r, c)
        if not pawn.downed:
            _badges(out, panel, timeline, state, pawn, cx, cy - r - 4)
        out.append("</g>")


# The aim modes' tags (CombatExtended.AimMode).
MODE_TAGS = {"aimed_shot": "AIM", "snapshot": "SNAP", "suppress_fire": "SUPP"}


def _ce_marks(out, pawn, cx, cy, r, c):
    """A standing pawn's Combat Extended state: the suppression bar above it (filled to ten times the threshold,
    where CompSuppressable.IsHunkering begins), the magazine bar below it, the reload ring through the reload's wait
    and the aim mode's tag."""
    h = max(2.0, c * 0.09)
    if pawn.suppression > 0 or pawn.suppressed:
        top = cy - r - max(4.0, c * 0.16) - h
        state = " hunkered" if pawn.hunkered else " suppressed" if pawn.suppressed else ""
        out.append(f'<rect class="ce-bar" x="{_f(cx - r)}" y="{_f(top)}" width="{_f(2 * r)}" height="{_f(h)}"/>')
        out.append(f'<rect class="ce-suppression{state}" data-suppression="{_f(pawn.suppression)}" x="{_f(cx - r)}" '
                   f'y="{_f(top)}" width="{_f(2 * r * min(1.0, pawn.suppression / 10))}" height="{_f(h)}"/>')
    if pawn.magazine_size > 0:
        top = cy + r + 3 + (max(2, c * 0.1) + 1 if pawn.health < 1 else 0)
        empty = " empty" if pawn.magazine <= 0 else ""
        out.append(f'<rect class="magazine{empty}" data-magazine="{pawn.magazine}/{pawn.magazine_size}" '
                   f'x="{_f(cx - r)}" y="{_f(top)}" width="{_f(2 * r * max(0, pawn.magazine) / pawn.magazine_size)}" '
                   f'height="{_f(h)}"/>')
    if pawn.reloading:
        done = 1 - pawn.reload / pawn.reload_total if pawn.reload_total else 1.0
        out.append(_arc(cx, cy, r + max(5.0, c * 0.26), max(0.02, done), "reload", f'data-reload="{pawn.reload}"',
                        max(1.5, c * 0.08)))
    tag = MODE_TAGS.get(pawn.aim_mode)
    if tag is not None and pawn.stance != "mobile":
        out.append(f'<text class="mode-tag mode-{pawn.aim_mode}" data-mode="{pawn.aim_mode}" '
                   f'x="{_f(cx + 0.72 * c)}" y="{_f(cy + 0.42 * c)}">{tag}</text>')


def badges(timeline, state, pawn):
    """A pawn's badges as (name, ticks left or None): under Combat Extended hunkering, else crouching (a crouch job
    or a crouch walk); stunned, berserk (until its recorded end), buffed and debuffed (the longest effect of the
    family) and invisible."""
    out = []
    if pawn.hunkered:
        out.append(("hunker", None))
    elif pawn.crouching or pawn.crouch_walking:
        out.append(("crouch", None))
    if pawn.stun > 0:
        out.append(("stun", pawn.stun))
    if pawn.mental and "Berserk" in pawn.mental:
        _, _, until = timeline.pawns[pawn.id].fields["mental"].span_at(state.tick)
        out.append(("berserk", None if until is None else until - state.tick))
    longest = {}
    for effect in state.effects.get(pawn.id, ()):
        family = effect.effect.family
        longest[family] = max(longest.get(family, 0), effect.ticks)
    for family in ("buff", "debuff"):
        if family in longest:
            out.append((family, longest[family]))
    if pawn.invisible:
        out.append(("invisible", longest.get("invisibility")))
    return out


def _badges(out, panel, timeline, state, pawn, cx, bottom):
    found = badges(timeline, state, pawn)
    if not found:
        return
    width, height = 7.0, 7.0
    x = cx - (len(found) * (width + 1) - 1) / 2
    for name, left in found:
        out.append(f'<rect class="badge {name}" data-badge="{name}" data-left="{"" if left is None else left}" '
                   f'x="{_f(x)}" y="{_f(bottom - height)}" width="{_f(width)}" height="{_f(height)}" rx="2"/>')
        out.append(f'<text class="badge-label" x="{_f(x + width / 2)}" y="{_f(bottom - 1.2)}" '
                   f'text-anchor="middle">{name[0].upper()}</text>')
        x += width + 1


def _candidate(out, panel, pawn):
    """The candidate cell the pawn's last decision, a policy Move it still follows, picked: boxed and labelled with
    its row and generator."""
    d = pawn.decision
    if d is None or d.candidate is None or d.intent != pawn.intent:
        return
    x, z = d.candidate["cell"]
    out.append(f'<rect class="pick" data-candidate="{pawn.id}" {panel.rect(x, z, x, z, inset=0.08)} '
               f'stroke-width="{_f(max(1.2, panel.cell * 0.07))}"/>')
    out.append(f'<text class="pick-label" data-candidate-label="{pawn.id}" x="{_f(panel.x(x + 0.5))}" '
               f'y="{_f(panel.y(z + 1.1))}" text-anchor="middle">'
               f'#{d.action["argument"]} {escape(d.candidate["generator"])}</text>')


def _target_position(timeline, state, target):
    """Where a recorded target is drawn: a cell's center, a thing's position; None for none."""
    if target is None:
        return None
    if isinstance(target, tuple):
        return target[0] + 0.5, target[1] + 0.5
    return _position(timeline, state, target)


def _position(timeline, state, thing_id):
    pawn = state.pawns.get(thing_id)
    if pawn is not None:
        return pawn.cell[0] + 0.5, pawn.cell[1] + 0.5
    thing = state.things.get(thing_id)
    if thing is None:
        return None
    return thing.record["x"] + 0.5, thing.record["z"] + 0.5


def _fire_radius(fire, tick, cell):
    return (0.18 + 0.3 * min(1.0, fire.size_at(tick))) * cell


def _gas(out, panel, replay, state):
    """Gas cells shaded by their density."""
    for gas in GASES:
        for index, density in state.gas.get(gas, {}).items():
            x, z = index % replay.width, index // replay.width
            out.append(f'<rect class="gas gas-{gas}" data-gas="{gas}" data-cell="{index}" data-density="{density}" '
                       f'{panel.rect(x, z, x, z)} style="opacity:{_f(0.12 + 0.58 * density / 255)}"/>')


def _shields(out, panel, timeline, scene, state):
    """Shield bubbles: the radius as a disc in the owner's color while active (an inner dashed ring when it stops
    shots from inside too), a dashed ring while down; the hit points as an arc and the burnout as an outer arc."""
    c = panel.cell
    for shield_id, shield in sorted(state.shields.items()):
        thing = state.things[shield_id]
        record, facts = thing.record, scene.facts_of(shield_id)
        rect = scene.footprint(record)
        cx, cy = panel.x((rect[0] + rect[2] + 1) / 2), panel.y((rect[1] + rect[3] + 1) / 2)
        team = timeline.team_of_thing(record)
        radius = shield.radius * c
        attrs = f'data-shield="{shield_id}" data-active="{int(shield.active)}"'
        if shield.active:
            out.append(f'<circle class="shield active {_team_class(team)}" {attrs} cx="{_f(cx)}" cy="{_f(cy)}" '
                       f'r="{_f(radius)}" style="fill-opacity:0.12" stroke-width="{_f(max(1.5, c * 0.08))}"/>')
            if facts.get("outgoing"):
                out.append(f'<circle class="shield inner {_team_class(team)}" cx="{_f(cx)}" cy="{_f(cy)}" '
                           f'r="{_f(radius - 0.25 * c)}" style="fill:none" stroke-dasharray="3 2"/>')
        else:
            out.append(f'<circle class="shield down" {attrs} cx="{_f(cx)}" cy="{_f(cy)}" r="{_f(radius)}" '
                       f'stroke-width="{_f(max(1.5, c * 0.08))}"/>')
        if shield.max_hit_points > 0:
            frac = shield.hit_points / shield.max_hit_points
            out.append(_arc(cx, cy, radius, frac, f"shield-hp {'good' if frac > 0.5 else 'bad'}",
                            f'data-shield-hp="{shield_id}"', max(2.0, c * 0.14)))
        if shield.expires is not None and shield.expires_total:
            out.append(_arc(cx, cy, radius + max(3.0, c * 0.2), shield.expires / shield.expires_total, "burnout",
                            f'data-burnout="{shield_id}" data-left="{shield.expires}"', max(1.0, c * 0.05)))


def _curve(points, x):
    """SimpleCurve.Evaluate over [x, y] points: straight segments, clamped at the ends; the identity without
    points."""
    if not points:
        return x
    if x <= points[0][0]:
        return points[0][1]
    for (x0, y0), (x1, y1) in zip(points, points[1:]):
        if x <= x1:
            return y1 if x1 == x0 else y0 + (y1 - y0) * (x - x0) / (x1 - x0)
    return points[-1][1]


def flight_pose(flyer, record, fraction):
    """PawnFlyer.RecomputePosition on the map plane: the ground point between the start and the landing cell's
    centre by the flyer's progress curve, and the drawn point lifted north by heightFactor times
    GenMath.InverseParabola(progress)."""
    progress = min(1.0, max(0.0, _curve(flyer["progress"], fraction)))
    height = -4 * progress * (progress - 1)
    ox, oz = record["origin"]
    dx, dz = record["cell"][0] + 0.5, record["cell"][1] + 0.5
    ground = (ox + (dx - ox) * progress, oz + (dz - oz) * progress)
    return ground, (ground[0], ground[1] + flyer["height_factor"] * height)


def _flights(out, panel, timeline, scene, state):
    """Jumps in flight: the arc to the landing ring, the pawn's shadow and the pawn in the air."""
    c = panel.cell
    for flight, record, fraction in state.flights:
        flyer = scene.flyers[timeline.things[flight.id].record["def"]]
        team = _team_class(timeline.team_of_pawn.get(flight.pawn))
        points = " ".join(f"{_f(panel.x(x))},{_f(panel.y(z))}"
                          for x, z in (flight_pose(flyer, record, k / 24)[1] for k in range(25)))
        out.append(f'<polyline class="flight {team}" data-flight="{flight.id}" points="{points}" '
                   f'stroke-width="{_f(max(1.0, c * 0.05))}"/>')
        out.append(f'<circle class="flight {team}" data-landing="{flight.id}" '
                   f'cx="{_f(panel.x(record["cell"][0] + 0.5))}" cy="{_f(panel.y(record["cell"][1] + 0.5))}" '
                   f'r="{_f(0.4 * c)}"/>')
        ground, drawn = flight_pose(flyer, record, fraction)
        out.append(f'<ellipse class="flight-shadow" cx="{_f(panel.x(ground[0]))}" cy="{_f(panel.y(ground[1]))}" '
                   f'rx="{_f(0.29 * c)}" ry="{_f(0.14 * c)}"/>')
        out.append(f'<circle class="body {team} outline" data-flying="{flight.pawn}" data-fraction="{_f(fraction)}" '
                   f'cx="{_f(panel.x(drawn[0]))}" cy="{_f(panel.y(drawn[1]))}" r="{_f(0.36 * c)}"/>')


def cast_origin(timeline, cast_tick, target):
    """Where a cast's target stood before the cast: a participant's cell on the tick before, else its thing's."""
    if target is None or isinstance(target, tuple):
        return None
    tracks = timeline.pawns.get(target)
    if tracks is not None:
        cell = tracks.fields["cell"].at(cast_tick - 1)
        return None if cell is None else (cell[0] + 0.5, cell[1] + 0.5)
    thing = timeline.state_at(cast_tick - 1).things.get(target)
    return None if thing is None else (thing.record["x"] + 0.5, thing.record["z"] + 0.5)


def _casts(out, panel, timeline, scene, state):
    """Ability casts of the last CAST_TICKS ticks: a burst at the caster with the ability's label, a line to the
    target, and for a teleport the target's origin and where it landed."""
    c = panel.cell
    for tick, cast in state.casts:
        start = _position(timeline, state, cast["caster"])
        if start is None:
            continue
        x, y = panel.x(start[0]), panel.y(start[1])
        burst = "".join(f"M{_f(x + math.cos(a) * 0.45 * c)} {_f(y + math.sin(a) * 0.45 * c)}"
                        f"L{_f(x + math.cos(a) * 0.7 * c)} {_f(y + math.sin(a) * 0.7 * c)}"
                        for a in (k * math.pi / 4 for k in range(8)))
        attrs = f'data-cast="{cast["caster"]}" data-ability="{escape(cast["ability"])}" data-tick="{tick}"'
        out.append(f'<path class="cast" {attrs} d="{burst}" stroke-width="{_f(max(1.5, c * 0.08))}"/>')
        out.append(f'<text class="cast-label" data-cast-label="{cast["caster"]}" x="{_f(x)}" '
                   f'y="{_f(y - 0.95 * c)}" text-anchor="middle">'
                   f'{escape(scene.ability_labels.get(cast["ability"], cast["ability"]))}</text>')
        target = cast["target"]
        end = _target_position(timeline, state, target)
        origin = cast_origin(timeline, tick, target) if "teleport_or_jump" in cast["effects"] else None
        if end is not None and target != cast["caster"]:
            _line(out, panel, "cast", f'data-cast-target="{cast["caster"]}"', start, origin or end,
                  max(1.0, c * 0.05), "1 2")
        if origin is not None and end is not None:
            out.append(f'<circle class="cast" data-skip-origin="{target}" cx="{_f(panel.x(origin[0]))}" '
                       f'cy="{_f(panel.y(origin[1]))}" r="{_f(0.55 * c)}" stroke-dasharray="3 2"/>')
            out.append(f'<circle class="cast" data-skip-destination="{target}" cx="{_f(panel.x(end[0]))}" '
                       f'cy="{_f(panel.y(end[1]))}" r="{_f(0.6 * c)}"/>')
            _line(out, panel, "cast", f'data-skip="{target}"', origin, end, max(1.0, c * 0.06), "4 3")


def _effects(out, panel, timeline, state, under_pawns):
    c = panel.cell
    if under_pawns:
        for fire in state.fires:
            if fire.attached >= 0:
                continue
            out.append(f'<circle class="fire" data-fire="{fire.id}" cx="{_f(panel.x(fire.cell[0] + 0.5))}" '
                       f'cy="{_f(panel.y(fire.cell[1] + 0.5))}" r="{_f(_fire_radius(fire, state.tick, c))}"/>')
        # The cells the explosions affected, then each explosion's radius as a ring.
        for tick, blast in state.blasts:
            for x, z in blast["cells"]:
                out.append(f'<rect class="blast" data-blast="{blast["id"]}" {panel.rect(x, z, x, z, inset=0.04)}/>')
        for tick, explosion in state.explosions:
            out.append(f'<circle class="blast-ring" data-explosion="{explosion["id"]}" '
                       f'cx="{_f(panel.x(explosion["cell"][0] + 0.5))}" cy="{_f(panel.y(explosion["cell"][1] + 0.5))}" '
                       f'r="{_f(explosion["radius"] * c)}" stroke-width="{_f(max(1.0, c * 0.08))}"/>')
        for tick, beam in state.beams:
            end = _target_position(timeline, state, beam["hit"] if beam["hit"] is not None else beam["target"])
            if end is not None:
                source = (beam["source"][0] + 0.5, beam["source"][1] + 0.5)
                _line(out, panel, "beam", f'data-beam="{beam["caster"]}"', source, end, max(1.5, c * 0.12))
        for shot, (px, pz) in state.projectiles:
            ox, oz = shot.origin
            if shot.kind in ("pellet", "fragment"):
                # A pellet of a multi-pellet round or a fragment a blast threw: a thin streak from where it started.
                _line(out, panel, shot.kind, f'data-shot="{shot.id}"', (ox, oz), (px, pz), max(1.0, c * 0.05))
                continue
            out.append(f'<line class="tracer" x1="{_f(panel.x(ox))}" y1="{_f(panel.y(oz))}" x2="{_f(panel.x(px))}" '
                       f'y2="{_f(panel.y(pz))}" stroke-width="{_f(max(1.0, c * 0.05))}"/>')
            bx, bz = shot.position_at(state.tick - 1.5)
            out.append(f'<line class="projectile" data-shot="{shot.id}" x1="{_f(panel.x(bx))}" y1="{_f(panel.y(bz))}" '
                       f'x2="{_f(panel.x(px))}" y2="{_f(panel.y(pz))}" stroke-width="{_f(max(2.0, c * 0.12))}"/>')
        # The pellets and fragments that stopped in the last few ticks stay as streaks to where they stopped.
        for shot in state.impacts:
            if shot.kind in ("pellet", "fragment") and state.tick - shot.impact_tick <= SPRAY_TICKS:
                end = (shot.impact_cell[0] + 0.5, shot.impact_cell[1] + 0.5)
                _line(out, panel, f"{shot.kind} spent", f'data-shot="{shot.id}"', shot.origin, end, max(1.0, c * 0.04))
        return
    for fire in state.fires:
        if fire.attached < 0:
            continue
        pos = _position(timeline, state, fire.attached)
        if pos is not None:
            out.append(f'<circle class="fire" data-fire="{fire.id}" cx="{_f(panel.x(pos[0]))}" '
                       f'cy="{_f(panel.y(pos[1] + 0.25))}" r="{_f(_fire_radius(fire, state.tick, c))}"/>')
    # Melee blows of the last 20 ticks: a hit slashes its target, a miss rings it, a dodge arcs past it.
    for tick, blow in state.melee:
        if state.tick - tick > 20:
            continue
        start = _position(timeline, state, blow["attacker"])
        end = _position(timeline, state, blow["target"])
        if start is None or end is None:
            continue
        result = blow["result"]
        attrs = f'data-melee="{blow["attacker"]}" data-result="{result}"'
        _line(out, panel, f"melee {result}", attrs, start, end, max(1.0, c * 0.08), "" if result == "hit" else "2 2")
        x, y = panel.x(end[0]), panel.y(end[1])
        k = 0.3 * c
        width = _f(max(1.5, c * 0.12))
        if result == "hit":
            out.append(f'<line class="melee hit" x1="{_f(x - k)}" y1="{_f(y - k)}" x2="{_f(x + k)}" y2="{_f(y + k)}" '
                       f'stroke-width="{width}"/>')
        elif result == "miss":
            out.append(f'<circle class="melee miss" cx="{_f(x)}" cy="{_f(y)}" r="{_f(0.42 * c)}" '
                       f'stroke-width="{width}"/>')
        else:
            out.append(f'<path class="melee dodge" d="M{_f(x - 0.5 * c)} {_f(y)}A{_f(0.5 * c)} {_f(0.5 * c)} 0 0 1 '
                       f'{_f(x + 0.5 * c)} {_f(y)}" stroke-width="{width}"/>')


def render_svg(timeline, scene, ticks, cell=12, columns=None):
    """The SVG text: one panel per tick, left to right in rows of columns panels (all in one row by default)."""
    replay = timeline.replay
    ticks = list(ticks)
    if not ticks:
        raise ValueError("no tick to draw")
    columns = columns or len(ticks)
    rows = (len(ticks) + columns - 1) // columns
    panel_w = replay.width * cell
    panel_h = replay.height * cell + LABEL_HEIGHT
    width = columns * panel_w + (columns - 1) * GAP
    height = rows * panel_h + (rows - 1) * GAP
    out = [f'<svg xmlns="http://www.w3.org/2000/svg" width="{width}" height="{height}" '
           f'viewBox="0 0 {width} {height}">',
           f"<title>{escape(replay.scenario_name or 'fight')}, seed {replay.seed}</title>",
           _style(scene, replay.combat_extended_state),
           '<defs><marker id="arrow" viewBox="0 0 10 10" refX="9" refY="5" markerWidth="5" markerHeight="5" '
           'orient="auto-start-reverse"><path d="M0 0L10 5L0 10z" fill="context-stroke"/></marker></defs>',
           f'<rect class="bg" width="{width}" height="{height}"/>']
    for i, tick in enumerate(ticks):
        state = timeline.state_at(tick)
        left = (i % columns) * (panel_w + GAP)
        top = (i // columns) * (panel_h + GAP)
        panel = _Panel(replay.height, cell, left, top + LABEL_HEIGHT)
        out.append(f'<g class="tick" data-tick="{state.tick}">')
        label = f"tick {state.tick}"
        if state.outcome is not None:
            label += f": {state.outcome['state']}, {state.outcome['reason']}"
        out.append(f'<text class="label" x="{left + 2}" y="{top + 13}">{escape(label)}</text>')
        _terrain(out, panel, replay)
        _things(out, panel, timeline, scene, state)
        _gas(out, panel, replay, state)
        _shields(out, panel, timeline, scene, state)
        _effects(out, panel, timeline, state, under_pawns=True)
        _pawns(out, panel, timeline, state)
        _flights(out, panel, timeline, scene, state)
        _effects(out, panel, timeline, state, under_pawns=False)
        _casts(out, panel, timeline, scene, state)
        out.append("</g>")
    out.append("</svg>")
    return "\n".join(out) + "\n"


def main(argv=None):
    parser = argparse.ArgumentParser(prog="python3 -m tools.replay.svg",
                                     description="Draw ticks of an rwsim-replay-4 replay (or an rwsim-replay-3 or -2 "
                                                 "one) as a static SVG.")
    parser.add_argument("replay", help="the rwsim-replay-4 JSON file")
    parser.add_argument("-o", "--out", required=True, help="the SVG file to write")
    parser.add_argument("--tick", type=int, action="append", default=[], help="a tick to draw (repeatable)")
    parser.add_argument("--every", type=int, help="also draw every N ticks from the first to the last")
    parser.add_argument("--cell", type=int, default=12, help="pixels per cell (default 12)")
    parser.add_argument("--columns", type=int, help="panels per row (default: all in one row)")
    parser.add_argument("--pack", default=str(DEFAULT_PACK),
                        help="the vanilla rwsim-defs-1 pack (default: data/packs/vanilla.json); the mod packs a "
                             "fight's scenario names are read from its folder")
    args = parser.parse_args(argv)
    try:
        timeline = Timeline(load_replay(args.replay))
        scene = Scene(timeline, DefFacts.load(args.pack, timeline.replay.scenario.get("mod_packs", [])))
    except (ReplayError, DefsError) as error:
        print(f"error: {error}", file=sys.stderr)
        return 1
    ticks = list(args.tick)
    if args.every:
        ticks.extend(range(timeline.first_tick, timeline.last_tick + 1, args.every))
    if not ticks:
        ticks = [timeline.last_tick]
    text = render_svg(timeline, scene, sorted(set(ticks)), cell=args.cell, columns=args.columns)
    with open(args.out, "w", encoding="utf-8") as svg_file:
        svg_file.write(text)
    for note in scene.notes:
        print(f"note: {note}", file=sys.stderr)
    print(f"wrote {args.out}: {len(set(ticks))} ticks")
    return 0


if __name__ == "__main__":
    sys.exit(main())
