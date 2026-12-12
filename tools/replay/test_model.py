"""Tests for tools.replay.model: the strict reader, and the timeline's state at any tick against a plain fold of
the events, on the committed fixtures (testdata/README.md) and on a small hand-written replay. The full-suite
fixture, a scripted fight the env test records, holds every rwsim-replay-4 record: gas, shields, a flight, timed
effects and their end, invisibility, a turret's battery and ability casts."""

import copy
import json
import random
import unittest
from pathlib import Path

from tools.replay.model import (COUNTERS, PAWN_FIELDS, REWARD_TAGS, SHIELD_FIELDS, SHIELD_OPTIONAL, TURRET_FIELDS,
                                TURRET_OPTIONAL, ReplayError, Timeline, load_replay, parse_replay)

TESTDATA = Path(__file__).resolve().parent / "testdata"
DUEL = TESTDATA / "duel_cover.json"
RAID = TESTDATA / "raid_bunker_segment.json"
SUITE = TESTDATA / "full_suite.json"


def fold(replay, until):
    """The fight after tick until, by applying every event of the frames up to it in order: the reading
    docs/formats.md gives the replay, written independently of the timeline's tracks. A counter is its last
    record, less the ticks since unless held, not below 0; a pawn is visible until a record says otherwise. A
    thing that spawns later is known before it, not spawned, where its first spawn puts it."""
    pawns, turrets, shields, counters = {}, {}, {}, {}
    things = {}
    for _, events in reversed(replay.frames):
        for e in reversed(events):
            if e["type"] == "spawn":
                t = e["thing"]
                things[t["id"]] = {"spawned": False, "hp": t["hit_points"], "x": t["x"], "z": t["z"]}
    things.update({t["id"]: {"spawned": True, "hp": t["hit_points"], "x": t["x"], "z": t["z"]} for t in replay.things})
    doors, fires, lords, deaths = {}, {}, {}, {}
    gas, flights, effects = {}, {}, {}
    for tick, events in replay.frames:
        if tick > until:
            break
        for e in events:
            kind = e["type"]
            if kind in ("pawn", "turret", "shield"):
                into, fields = {"pawn": (pawns, PAWN_FIELDS), "turret": (turrets, TURRET_FIELDS + TURRET_OPTIONAL),
                                "shield": (shields, SHIELD_FIELDS + SHIELD_OPTIONAL)}[kind]
                into = into.setdefault(e["id"], {"invisible": False} if kind == "pawn" else {})
                for k in fields:
                    if k in e:
                        into[k] = e[k]
                        if k in COUNTERS:
                            counters[(kind, e["id"], k)] = tick
            elif kind == "gas":
                cells = gas.setdefault(e["gas"], {})
                for index, density in e["cells"]:
                    cells[index] = density
            elif kind == "flight":
                flights[e["id"]] = (tick, e)
            elif kind == "effect":
                effect = effects.setdefault((e["pawn"], e["hediff"]), {})
                effect.update({k: e[k] for k in ("def", "family") if k in e})
                effect["ticks"], effect["since"] = e["ticks"], tick
            elif kind == "effect_end":
                del effects[(e["pawn"], e["hediff"])]
            elif kind == "spawn":
                t = e["thing"]
                things[t["id"]] = {"spawned": True, "hp": t["hit_points"], "x": t["x"], "z": t["z"]}
            elif kind == "despawn":
                if e["id"] in fires:
                    del fires[e["id"]]
                else:
                    things[e["id"]]["spawned"] = False
                    flights.pop(e["id"], None)
            elif kind == "damage" and e["victim"] in things and e["hit_points"] >= 0:
                things[e["victim"]]["hp"] = e["hit_points"]
            elif kind == "door":
                doors[e["id"]] = e["open"]
            elif kind == "fire":
                fires[e["id"]] = e["size"]
            elif kind == "fire_size":
                fires[e["id"]] = e["size"]
            elif kind == "lord":
                lords[e["lord"]] = e["toil"]
            elif kind == "death":
                deaths[e["id"]] = e
    def count(record, since):
        value, held = record
        return value if held else max(0, value - (until - since))

    for (kind, i, k), tick in counters.items():
        into = {"pawn": pawns, "turret": turrets, "shield": shields}[kind][i]
        into[k] = count(into[k], tick)
    turrets = {i: t for i, t in turrets.items() if things[i]["spawned"]}
    shields = {i: t for i, t in shields.items() if things[i]["spawned"]}
    gas = {g: {i: d for i, d in sorted(cells.items()) if d > 0} for g, cells in gas.items()}
    in_air = {}
    for i, (tick, e) in flights.items():
        in_air[i] = (e["pawn"], e["cell"], min(1.0, max(0.0, (e["flying"] + until - tick) / e["ticks"])))
    on = {}
    for (pawn, hediff), e in effects.items():
        on.setdefault(pawn, set()).add((hediff, e["def"], e["family"], count(e["ticks"], e["since"])))
    return {"pawns": pawns, "turrets": turrets, "shields": shields, "things": things, "doors": doors, "fires": fires,
            "lords": lords, "deaths": deaths, "gas": {g: c for g, c in gas.items() if c}, "flights": in_air,
            "effects": on}


def snapshot(state):
    """The state as plain data, in the fold's terms."""
    def fields(item, names, optional):
        return {k: getattr(item, k) for k in names + optional if k in names or getattr(item, k) is not None}

    return {
        "pawns": {i: {k: getattr(p, k) for k in PAWN_FIELDS} for i, p in state.pawns.items()},
        "turrets": {i: fields(t, TURRET_FIELDS, TURRET_OPTIONAL) for i, t in state.turrets.items()},
        "shields": {i: fields(t, SHIELD_FIELDS, SHIELD_OPTIONAL) for i, t in state.shields.items()},
        "things": {i: {"spawned": t.spawned, "hp": t.hit_points, "x": t.record["x"], "z": t.record["z"]}
                   for i, t in state.things.items()},
        "doors": dict(state.doors),
        "fires": {f.id: f.size_at(state.tick) for f in state.fires},
        "lords": {i: lord["toil"] for i, lord in state.lords.items()},
        "deaths": {i: p.death for i, p in state.pawns.items() if p.death is not None},
        "gas": state.gas,
        "flights": {f.id: (f.pawn, record["cell"], fraction) for f, record, fraction in state.flights},
        "effects": {pawn: {(e.effect.hediff, e.effect.def_name, e.effect.family, e.ticks) for e in effects}
                    for pawn, effects in state.effects.items()},
    }


def full_snapshot(state):
    """Everything a state holds, for comparing two reads of one tick."""
    out = snapshot(state)
    out["projectiles"] = [(s.id, round(x, 4), round(z, 4)) for s, (x, z) in state.projectiles]
    out["shots_fired"] = [s.id for s in state.shots_fired]
    out["impacts"] = [s.id for s in state.impacts]
    out["explosions"] = [e["id"] for _, e in state.explosions]
    out["blasts"] = [(t, e["id"]) for t, e in state.blasts]
    out["melee"] = [(t, e["attacker"]) for t, e in state.melee]
    out["beams"] = [(t, e["caster"]) for t, e in state.beams]
    out["damage"] = len(state.damage)
    out["rewards"] = len(state.rewards)
    out["outcome"] = state.outcome
    out["stances"] = {i: (p.stance_since, p.stance_until, p.stance_total, p.stun_total,
                          p.decision.tick if p.decision else None) for i, p in state.pawns.items()}
    out["turret_totals"] = {i: (t.warmup_total, t.cooldown_total, t.battery_total) for i, t in state.turrets.items()}
    out["shield_totals"] = {i: (t.charging_total, t.expires_total) for i, t in state.shields.items()}
    out["casts"] = [(t, e["caster"], e["ability"]) for t, e in state.casts]
    return out


class FixtureCase(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.duel = Timeline(load_replay(DUEL))
        cls.raid = Timeline(load_replay(RAID))
        cls.suite = Timeline(load_replay(SUITE))

    def test_fixtures_stay_small(self):
        self.assertLess(DUEL.stat().st_size + RAID.stat().st_size, 200 * 1024)
        self.assertLess(SUITE.stat().st_size, 100 * 1024)

    def test_end_state_equals_the_recorded_final_state(self):
        for timeline in (self.duel, self.raid, self.suite):
            end = timeline.state_at(timeline.last_tick)
            self.assertEqual(snapshot(end), fold(timeline.replay, timeline.last_tick))
            # The full-suite fight was recorded while it ran: its replay's outcome is running, which no state shows.
            outcome = timeline.replay.outcome
            self.assertEqual(end.outcome, None if outcome["state"] == "running" else outcome)
            self.assertEqual(len(end.rewards), len(timeline.replay.rewards))

    def test_duel_end(self):
        # duel_cover seed 1, the policy's Pirate (48) against bot:rush's CannibalPirate (51): 48 dies at tick
        # 1831 on (24, 11), shot by 51, which stands on (26, 10) at the health its last pawn event recorded.
        end = self.duel.state_at(10 ** 9)
        self.assertEqual(end.tick, 1831)
        dead, winner = end.pawns[48], end.pawns[51]
        self.assertEqual((dead.cell, dead.dead, dead.spawned, dead.health), ((24, 11), True, False, 0.0))
        self.assertEqual(dead.death, {"type": "death", "id": 48, "cell": (24, 11), "rot": 1, "spawned": True,
                                      "instigator": 51})
        self.assertIsNone(self.duel.state_at(1830).pawns[48].death)
        self.assertEqual((winner.cell, winner.dead, winner.spawned), ((26, 10), False, True))
        self.assertAlmostEqual(winner.health, 0.5057374)
        self.assertEqual(winner.intent, {"kind": "attack", "target": 48, "melee": False})
        self.assertEqual(end.outcome, {"state": "terminated", "reason": "elimination", "end_tick": 1831,
                                       "teams": ["loss", "win"]})
        # A granite wall (15) took two bullets: 510 to 490.
        self.assertEqual((end.things[15].hit_points, end.things[15].record["max_hit_points"]), (490, 510))
        self.assertEqual(self.duel.markers, [(1831, "death", 48)])
        self.assertIsNone(self.duel.state_at(1830).outcome)
        # Each pawn belongs to its own lord; the dead one left it (Lord.Notify_PawnLost) as it died.
        self.assertEqual((self.duel.state_at(1830).pawns[48].lord, winner.lord), (591490, 591491))
        self.assertEqual(dead.lord, -1)

    def test_raid_end(self):
        # raid_bunker_6v4 seed 2 to tick 1500: the raiders destroy the mini-turret 203 at tick 585 (244's fourth
        # blow), a molotov's fire 271 burns from 233 to 616, the second molotov at 1305 sets fires 309 and 310 on
        # the colonists 213 and 218, which still burn at the end.
        end = self.raid.state_at(1500)
        self.assertEqual(end.destroyed(), [203])
        self.assertEqual(end.things[203].hit_points, 0)
        self.assertTrue(self.raid.state_at(584).things[203].spawned)
        self.assertFalse(self.raid.state_at(585).things[203].spawned)
        self.assertEqual([(f.id, f.start, f.end) for f in self.raid.fires],
                         [(271, 233, 616), (309, 1306, None), (310, 1306, None)])
        self.assertEqual([(f.id, f.attached) for f in end.fires], [(309, 213), (310, 218)])
        self.assertEqual([f.id for f in self.raid.state_at(615).fires], [271])
        self.assertEqual(self.raid.state_at(616).fires, [])
        self.assertEqual(end.things[48].hit_points, 477)
        self.assertEqual(end.things[54].hit_points, 156)
        self.assertEqual(len(end.doors), 9)
        self.assertTrue(all(end.doors.values()))
        self.assertEqual(end.lords, {943089: {"toil": "LordToil_AssaultColony", "trigger": "", "since": 0}})
        self.assertEqual(end.outcome["state"], "truncated")
        vip = self.raid.participants[205]
        self.assertEqual((vip["controller"], vip["vip_value"]), ("bot:door_peeker", 0.5))
        kinds = [kind for _, kind, _ in self.raid.markers]
        self.assertEqual(kinds, ["explosion", "fire", "destroyed", "explosion", "fire", "fire"])
        # The raiders belong to the raid's lord; the colonists, under the bot, to none.
        self.assertEqual({i: p.lord for i, p in end.pawns.items() if p.lord != -1},
                         {i: 943089 for i in (222, 229, 234, 239, 244, 250)})

    def test_scrubbing_backwards_and_forwards_is_consistent(self):
        for timeline in (self.duel, self.raid, self.suite):
            ticks = [tick for tick, _ in timeline.replay.frames]
            forward = {}
            for tick in ticks:
                state = timeline.state_at(tick)
                self.assertEqual(snapshot(state), fold(timeline.replay, tick), tick)
                forward[tick] = full_snapshot(state)
            for tick in reversed(ticks):
                self.assertEqual(full_snapshot(timeline.state_at(tick)), forward[tick])
            order = list(ticks)
            random.Random(7).shuffle(order)
            for tick in order:
                self.assertEqual(full_snapshot(timeline.state_at(tick)), forward[tick])
            # A tick without a frame holds the state of the frame before it, the counters counted down.
            gaps = [t for t in range(ticks[0], ticks[-1]) if t not in forward][:50]
            for tick in gaps:
                self.assertEqual(snapshot(timeline.state_at(tick)), fold(timeline.replay, tick))

    def test_projectile_flight(self):
        # The duel's first shot: 51 fires projectile 59 at 48 on tick 139, 36 ticks to impact, from its draw
        # position (28.5, 10.5) toward (11.251324, 8.421901); it leaves the map on tick 175 at (11, 8).
        shot = self.duel.shots[0]
        self.assertEqual((shot.id, shot.launcher, shot.tick, shot.ticks_to_impact, shot.target),
                         (59, 51, 139, 36, 48))
        self.assertEqual((shot.impact_tick, shot.impact_cell), (175, (11, 8)))
        launch = self.duel.state_at(139)
        self.assertEqual([s.id for s in launch.shots_fired], [59])
        self.assertEqual(dict((s.id, p) for s, p in launch.projectiles)[59], (28.5, 10.5))
        # Halfway (tick 157): the origin plus half the way to the destination.
        x, z = dict((s.id, p) for s, p in self.duel.state_at(157).projectiles)[59]
        self.assertAlmostEqual(x, 28.5 + (11.251324 - 28.5) / 2)
        self.assertAlmostEqual(z, 10.5 + (8.421901 - 10.5) / 2)
        self.assertIn(59, [s.id for s, _ in self.duel.state_at(174).projectiles])
        at_impact = self.duel.state_at(175)
        self.assertNotIn(59, [s.id for s, _ in at_impact.projectiles])
        self.assertIn(59, [s.id for s in at_impact.impacts])
        self.assertNotIn(59, [s.id for s in self.duel.state_at(175 + Timeline.RECENT_TICKS).impacts])

    def test_stance_timing_and_target_are_recorded(self):
        # 51 warms up 18 ticks from tick 121 aiming at 48 (Stance_Busy.ticksLeft and focusTarg), fires on 139 and
        # cools down 60 ticks with the same target; the counter is recorded once per stance and counts down.
        for tick, stance, left in ((121, "warmup", 18), (130, "warmup", 9), (138, "warmup", 1),
                                   (139, "cooldown", 60), (150, "cooldown", 49)):
            state = self.duel.state_at(tick).pawns[51]
            self.assertEqual((state.stance, state.stance_ticks, state.aim), (stance, left, 48), tick)
            self.assertEqual(state.stance_total, 18 if stance == "warmup" else 60)
        # 48's warmup from 319 ends at 325 without a shot: the policy's Idle cancels it.
        aiming = self.duel.state_at(320).pawns[48]
        self.assertEqual((aiming.stance, aiming.stance_ticks, aiming.stance_total, aiming.aim), ("warmup", 17, 18, 51))
        cancelled = self.duel.state_at(325).pawns[48]
        self.assertEqual((cancelled.stance, cancelled.stance_ticks, cancelled.aim, cancelled.intent),
                         ("mobile", 0, None, {"kind": "idle"}))
        self.assertEqual(cancelled.decision.action, {"kind": "idle", "argument": -1})

    def test_destinations_and_job_targets(self):
        # The rusher's Move on tick 0 starts a Goto to (6, 12), a cell, on the same tick; at 120 its attack
        # intent becomes AttackStatic on 48 and the pather stops.
        start = self.duel.state_at(0).pawns[51]
        self.assertEqual((start.job, start.job_target, start.destination), ("Goto", (6, 12), (6, 12)))
        attacking = self.duel.state_at(120).pawns[51]
        self.assertEqual((attacking.job, attacking.job_target, attacking.destination), ("AttackStatic", 48, None))
        # Vanilla raiders have no intent of their own, yet their jobs and paths are recorded: 234 walks to
        # (16, 0) at tick 400, 244 is in melee with the turret 203.
        raiders = self.raid.state_at(400).pawns
        self.assertEqual((raiders[234].intent, raiders[234].job, raiders[234].destination),
                         ({"kind": "native"}, "Goto", (16, 0)))
        self.assertEqual((raiders[244].job, raiders[244].job_target, raiders[244].stance), ("AttackMelee", 203,
                                                                                            "cooldown"))

    def test_turrets(self):
        # The mini-turret 203 takes 239 as its target on tick 3 and warms up 29 ticks; its burst ends by 40 and
        # its cooldown of 287 counts down; a new warmup of 17 starts at 333. The turret 201 waits until 1497.
        early = self.raid.state_at(10).turrets[203]
        self.assertEqual((early.active, early.powered, early.stunned, early.warmup, early.warmup_total, early.target),
                         (True, True, False, 22, 29, 239))
        cooling = self.raid.state_at(100).turrets[203]
        self.assertEqual((cooling.warmup, cooling.cooldown, cooling.cooldown_total), (0, 227, 287))
        self.assertEqual(self.raid.state_at(340).turrets[203].warmup, 10)
        idle = self.raid.state_at(400).turrets[201]
        self.assertEqual((idle.warmup, idle.cooldown, idle.target), (0, 0, None))
        self.assertEqual(self.raid.state_at(1500).turrets[201].target, 222)
        # Destroyed on 585, the turret has no state after.
        self.assertIn(203, self.raid.state_at(584).turrets)
        self.assertNotIn(203, self.raid.state_at(585).turrets)

    def test_blows_blasts_fires_and_worn_damage(self):
        # 244 breaks the turret in melee: four hits two seconds apart, the last on 585.
        blows = [(tick, e["attacker"], e["target"], e["result"]) for tick, e in self.raid.melee if e["target"] == 203]
        self.assertEqual(blows, [(225, 244, 203, "hit"), (345, 244, 203, "hit"), (465, 244, 203, "hit"),
                                 (585, 244, 203, "hit")])
        self.assertEqual([e["result"] for _, e in self.raid.state_at(1120).melee], ["hit", "miss"])
        # The molotov 270 bursts at (46, 15) on 232; on 233 it affects its centre and the four cells at 1
        # (radius 1.1), where fire 271 starts at 0.201 and grows every 150 ticks.
        self.assertEqual(self.raid.blasts[0], (233, {"type": "blast", "id": 270,
                                                     "cells": [(46, 15), (45, 15), (46, 14), (46, 16), (47, 15)]}))
        self.assertEqual([(t, e["id"]) for t, e in self.raid.state_at(240).blasts], [(233, 270)])
        fire = self.raid.fires[0]
        self.assertEqual([round(fire.size_at(tick), 4) for tick in (233, 315, 316, 466)],
                         [0.201, 0.201, 0.2241, 0.2472])
        # Damage to worn apparel names its wearer: the bullet that struck 239's apparel 240 on 57.
        worn = [(tick, e["victim"], e["wearer"]) for tick, e in self.raid.damage if e["wearer"] != -1]
        self.assertEqual(worn[0], (57, 240, 239))

    def test_decisions(self):
        # Both pawns decide on tick 0 and every 30 ticks (the decision floor) early on; the policy's Move on
        # tick 30 picked candidate row 18, the firing line generator's cell (15, 6).
        self.assertEqual(self.duel.replay.action_schema, 1)
        self.assertEqual(self.duel.decision_ticks[:6], [0, 0, 30, 30, 60, 60])
        self.assertEqual(self.duel.next_decision_tick(0), 30)
        self.assertEqual(self.duel.next_decision_tick(0, pawn=48), 30)
        self.assertEqual(self.duel.previous_decision_tick(30), 0)
        self.assertIsNone(self.duel.previous_decision_tick(0))
        decision = self.duel.state_at(45).pawns[48].decision
        self.assertEqual((decision.tick, decision.policy, decision.action, decision.intent),
                         (30, True, {"kind": "move", "argument": 18}, {"kind": "move", "x": 15, "z": 6}))
        self.assertEqual(decision.candidate, {"cell": (15, 6), "generator": "firing_line",
                                              "generators": ["firing_line"]})
        self.assertIsNone(self.duel.state_at(45).pawns[51].decision.action)
        self.assertIsNone(self.duel.state_at(45).pawns[51].decision.candidate)


def tiny_replay():
    """A 4 by 3 map, two participants, a door, a wall, a turret, a corpse, a pawn that takes no part, a
    weapon dropped and moved, every event type."""
    def thing(i, kind, def_name, x, z, faction=-1, hp=-1, max_hp=-1, pawn_kind="", weapon=""):
        return {"id": i, "type": kind, "def": def_name, "stuff": "", "x": x, "z": z, "rot": 0, "faction": faction,
                "hit_points": hp, "max_hit_points": max_hp, "kind": pawn_kind, "weapon": weapon}

    def pawn(i, x, z, **extra):
        state = {"type": "pawn", "id": i, "x": x, "z": z, "rot": 0, "health": 1.0, "downed": False, "dead": False,
                 "stance": "mobile", "stance_ticks": 0, "burst": 0, "aim": -1, "stun": 0, "stagger": 0,
                 "stagger_factor": 0.0, "job": "Wait_Combat", "job_target": -1, "destination": -1, "mental": "",
                 "intent": {"kind": "native"}, "lord": -1}
        state.update(extra)
        return state

    gun = thing(9, "item", "Gun_Revolver", 2, 1, hp=100, max_hp=100)
    return {
        "format": "rwsim-replay-2",
        "pack": {"source_hash": "0" * 64, "game_version": "1.6.4871 rev590", "assembly_version": "1.6.9676.17735"},
        "seed": 3, "scenario": {"format": "rwsim-scenario-1", "name": "tiny"},
        "update_rate_ticks": 1, "start_tick": 10, "timeout_ticks": 100, "action_schema": 1,
        "map": {"width": 4, "height": 3, "terrain_defs": ["Soil", "Gravel"], "terrain": [6, 0, 6, 1],
                "roof_defs": ["RoofConstructed"], "roofs": [11, -1, 1, 0]},
        "teams": [
            {"name": "PlayerColony", "faction": 0, "role": "defender", "seat": "colonist",
             "participants": [{"pawn": 1, "controller": "policy", "vip_value": 0.0}]},
            {"name": "Pirate", "faction": 1, "role": "attacker", "seat": "raider",
             "participants": [{"pawn": 2, "controller": "vanilla", "vip_value": 0.0}]},
        ],
        "things": [thing(1, "pawn", "Human", 0, 0, faction=0, pawn_kind="Colonist", weapon="Gun_Revolver"),
                   thing(2, "pawn", "Human", 3, 2, faction=1, pawn_kind="Pirate"),
                   thing(4, "building", "Door", 1, 1, faction=0, hp=160, max_hp=160),
                   thing(5, "building", "Wall", 1, 0, faction=0, hp=300, max_hp=300),
                   thing(6, "building", "Turret_MiniTurret", 3, 0, faction=0, hp=100, max_hp=100),
                   thing(7, "corpse", "Corpse_Human", 2, 2),
                   thing(8, "pawn", "Human", 1, 2, pawn_kind="Colonist")],
        "frames": [
            {"tick": 10, "events": [pawn(1, 0, 0), pawn(2, 3, 2, lord=77), {"type": "door", "id": 4, "open": False},
                                    {"type": "lord", "lord": 77, "toil": "LordToil_Stage", "trigger": ""},
                                    {"type": "turret", "id": 6, "active": True, "powered": True, "stunned": False,
                                     "warmup": 0, "cooldown": 0, "target": -1}]},
            {"tick": 11, "events": [
                {"type": "decision", "pawn": 1, "policy": True, "action": {"kind": "attack", "argument": 5},
                 "intent": {"kind": "attack", "target": 2, "melee": True}},
                {"type": "pawn", "id": 1, "x": 0, "z": 1, "rot": 1, "stance": "warmup", "stance_ticks": 6,
                 "aim": 2, "job": "AttackMelee", "job_target": 2, "destination": 2,
                 "intent": {"kind": "attack", "target": 2, "melee": True}},
                {"type": "turret", "id": 6, "warmup": 5, "target": 2}]},
            {"tick": 12, "events": [
                {"type": "shot", "id": 20, "def": "Bullet_MiniTurret", "launcher": 6, "origin_x": 3.5,
                 "origin_z": 0.5, "destination_x": 3.5, "destination_z": 2.5, "target": 2, "ticks_to_impact": 10},
                {"type": "door", "id": 4, "open": True},
                {"type": "lord", "lord": 77, "toil": "LordToil_AssaultColony", "trigger": "Trigger_TicksPassed"},
                {"type": "decision", "pawn": 1, "policy": True, "action": {"kind": "move", "argument": 3},
                 "candidate": {"x": 1, "z": 2, "generator": "cover", "generators": ["cover", "peek"]},
                 "intent": {"kind": "move", "x": 1, "z": 2}}]},
            {"tick": 14, "events": [
                {"type": "impact", "id": 20, "x": 3, "z": 1},
                {"type": "melee", "attacker": 1, "target": 2, "result": "dodge"},
                {"type": "damage", "victim": 5, "damage": "Bomb", "amount": 300.0, "instigator": 2,
                 "hit_points": 0, "wearer": -1},
                {"type": "despawn", "id": 5},
                {"type": "explosion", "id": 21, "x": 1, "z": 0, "radius": 1.9, "damage": "Bomb", "instigator": 2},
                {"type": "blast", "id": 21, "cells": [1, 0, 0, 0]},
                {"type": "fire", "id": 22, "x": 2, "z": 0, "size": 0.5, "attached": -1, "instigator": 2},
                {"type": "beam", "caster": 2, "target": 1, "x": 3, "z": 2, "hit": [0, 1]},
                {"type": "spawn", "thing": gun},
                {"type": "door", "id": 4, "open": False},
                {"type": "turret", "id": 6, "active": False, "powered": False, "warmup": {"held": 2}},
                {"type": "pawn", "id": 2, "health": 0.25, "downed": True, "stun": 30, "stagger": 95,
                 "stagger_factor": 0.17, "stance": "mobile", "mental": ""}]},
            {"tick": 15, "events": [{"type": "fire_size", "id": 22, "size": 0.75},
                                    {"type": "blast", "id": 21, "cells": [2, 0]}]},
            {"tick": 16, "events": [{"type": "despawn", "id": 22}, {"type": "despawn", "id": 9}]},
            {"tick": 18, "events": [{"type": "spawn", "thing": dict(gun, x=0, z=2, hit_points=90)},
                                    pawn(2, 3, 2, health=0.0, dead=True, job="", stagger={"held": 91}),
                                    {"type": "death", "id": 2, "x": 3, "z": 2, "rot": 3, "spawned": True,
                                     "instigator": 1}]},
        ],
        "rewards": [
            {"tick": 14, "pawn": 2, "component": "colony_structure_destroyed", "value": 1.0, "subject": 5,
             "tags": 8 | 128, "subject_value": 3.0, "permanent_harm": 0.0, "bleed_rate": 0.0},
            {"tick": 18, "pawn": 1, "component": "enemy_killed", "value": 1.0, "subject": 2, "tags": 0,
             "subject_value": 35.0, "permanent_harm": 0.1, "bleed_rate": 2.0},
        ],
        "outcome": {"state": "terminated", "reason": "elimination", "end_tick": 18, "teams": ["win", "loss"]},
    }


class SyntheticCase(unittest.TestCase):
    def setUp(self):
        self.document = tiny_replay()
        self.timeline = Timeline(parse_replay(copy.deepcopy(self.document)))

    def test_every_event_type(self):
        tl = self.timeline
        self.assertEqual((tl.first_tick, tl.last_tick), (10, 18))
        replay = tl.replay
        # The runs (6, Soil), (6, Gravel) over the 12 cells in index order (z * 4 + x); one roofed cell, the last.
        self.assertEqual(replay.terrain, [0] * 6 + [1] * 6)
        self.assertEqual(replay.roofs, [-1] * 11 + [0])
        self.assertEqual(tl.state_at(11).doors, {4: False})
        self.assertEqual(tl.state_at(12).doors, {4: True})
        self.assertEqual(tl.state_at(14).doors, {4: False})
        self.assertEqual(tl.state_at(11).lords[77], {"toil": "LordToil_Stage", "trigger": "", "since": 10})
        self.assertEqual(tl.state_at(13).lords[77],
                         {"toil": "LordToil_AssaultColony", "trigger": "Trigger_TicksPassed", "since": 12})
        # The turret's projectile is intercepted on tick 14, before its 10 ticks of flight.
        self.assertEqual([s.id for s, _ in tl.state_at(13).projectiles], [20])
        self.assertEqual(tl.state_at(14).projectiles, [])
        self.assertEqual([s.impact_cell for s in tl.state_at(14).impacts], [(3, 1)])
        # The wall is destroyed and leaves a destroyed marker; the explosion stays RECENT_TICKS ticks, its cells
        # come over two ticks.
        self.assertEqual(tl.state_at(13).destroyed(), [])
        self.assertEqual(tl.state_at(14).destroyed(), [5])
        self.assertEqual(tl.state_at(14).things[5].hit_points, 0)
        self.assertEqual([e["id"] for _, e in tl.state_at(18).explosions], [21])
        self.assertEqual([(t, e["cells"]) for t, e in tl.state_at(18).blasts], [(14, [(1, 0), (0, 0)]), (15, [(2, 0)])])
        # The fire burns from 14 to 16 and grows to 0.75 on 15.
        self.assertEqual([f.id for f in tl.state_at(15).fires], [22])
        self.assertEqual([tl.fires[0].size_at(t) for t in (14, 15)], [0.5, 0.75])
        self.assertEqual(tl.state_at(16).fires, [])
        # The revolver spawns on tick 14 at (2, 1), leaves on 16 and comes back on 18 at (0, 2) with 90 hp.
        self.assertFalse(tl.state_at(13).things[9].spawned)
        self.assertEqual((tl.state_at(15).things[9].record["x"], tl.state_at(15).things[9].hit_points), (2, 100))
        self.assertFalse(tl.state_at(17).things[9].spawned)
        gun = tl.state_at(18).things[9]
        self.assertEqual((gun.spawned, gun.record["x"], gun.record["z"], gun.hit_points), (True, 0, 2, 90))
        # Pawn changes hold until the next; the recorded warmup counts down from 6 and aims at 2.
        p1 = tl.state_at(12).pawns[1]
        self.assertEqual((p1.cell, p1.rot, p1.stance, p1.stance_since, p1.stance_until, p1.stance_ticks,
                          p1.stance_total, p1.aim), ((0, 1), 1, "warmup", 11, None, 5, 6, 2))
        self.assertEqual((p1.job, p1.job_target, p1.destination), ("AttackMelee", 2, 2))
        self.assertEqual(tl.state_at(18).pawns[1].stance_ticks, 0)
        self.assertEqual(p1.decision.action, {"kind": "move", "argument": 3})
        self.assertEqual(p1.decision.candidate, {"cell": (1, 2), "generator": "cover", "generators": ["cover", "peek"]})
        p2 = tl.state_at(15).pawns[2]
        self.assertEqual((p2.downed, p2.health, p2.dead, p2.stun, p2.stun_total, p2.stagger, p2.stagger_factor,
                          p2.lord), (True, 0.25, False, 29, 30, 94, 0.17, 77))
        # Dead on 18, its stagger held at 91 off the map; the death names the killer and the cell.
        p2 = tl.state_at(18).pawns[2]
        self.assertTrue(p2.dead)
        self.assertEqual((p2.stagger, p2.death["cell"], p2.death["instigator"]), (91, (3, 2), 1))
        self.assertEqual(tl.deaths[2][0], 18)
        # The turret aims at 2 from 11, its warmup counting down, then loses its power and holds the warmup.
        self.assertEqual((tl.state_at(10).turrets[6].warmup, tl.state_at(10).turrets[6].target), (0, None))
        t13 = tl.state_at(13).turrets[6]
        self.assertEqual((t13.active, t13.warmup, t13.warmup_total, t13.target), (True, 3, 5, 2))
        t17 = tl.state_at(17).turrets[6]
        self.assertEqual((t17.active, t17.powered, t17.warmup), (False, False, 2))
        # The blow on 14 was dodged; the beam from (3, 2) hit (0, 1).
        self.assertEqual([e["result"] for _, e in tl.state_at(14).melee], ["dodge"])
        self.assertEqual([(e["source"], e["hit"], e["target"]) for _, e in tl.state_at(14).beams], [((3, 2), (0, 1), 1)])
        self.assertEqual([r["component"] for r in tl.state_at(17).rewards], ["colony_structure_destroyed"])
        tags = tl.state_at(18).rewards[0]["tags"]
        self.assertEqual([name for bit, name in enumerate(REWARD_TAGS) if tags & 1 << bit], ["wall", "flammable"])
        self.assertIsNone(tl.state_at(17).outcome)
        self.assertEqual(tl.state_at(18).outcome["teams"], ["win", "loss"])
        self.assertEqual([k for _, k, _ in tl.markers], ["toil", "destroyed", "explosion", "fire", "downed", "death"])
        # Ticks outside the replay clamp to its ends.
        self.assertEqual(tl.state_at(0).tick, 10)
        self.assertEqual(tl.state_at(99).tick, 18)

    def reject(self, change, message):
        document = copy.deepcopy(self.document)
        change(document)
        with self.assertRaises(ReplayError) as caught:
            Timeline(parse_replay(document))
        self.assertIn(message, str(caught.exception))

    def test_reads_rwsim_replay_3_with_ability_uses(self):
        document = tiny_replay()
        document["format"] = "rwsim-replay-3"
        document["action_schema"] = 2
        for frame in document["frames"]:
            for event in frame["events"]:
                if event["type"] == "decision" and event["action"] is not None:
                    event["action"].update(target=-1, destination=-1)
        use = {"type": "ability", "caster": 1, "ability": "Stun", "effects": ["stun"], "target": 2,
               "destination": -1}
        document["frames"][-1]["events"].append(use)
        timeline = Timeline(parse_replay(document))
        self.assertEqual(len(timeline.abilities), 1)
        tick, event = timeline.abilities[0]
        self.assertEqual((tick, event["ability"], event["effects"], event["target"]),
                         (document["frames"][-1]["tick"], "Stun", ["stun"], 2))
        use["effects"] = ["sleep"]
        with self.assertRaises(ReplayError) as caught:
            parse_replay(document)
        self.assertIn("not an effect family", str(caught.exception))
        # An rwsim-replay-2 replay holds none (and actions of a kind and an
        # argument).
        use["effects"] = ["stun"]
        document["format"] = "rwsim-replay-2"
        for frame in document["frames"]:
            for event in frame["events"]:
                if event["type"] == "decision" and event["action"] is not None:
                    del event["action"]["target"], event["action"]["destination"]
        with self.assertRaises(ReplayError) as caught:
            parse_replay(document)
        self.assertIn("rwsim-replay-2 records no ability use", str(caught.exception))

    def test_refuses_what_is_not_rwsim_replay_4(self):
        self.reject(lambda d: d.update(format="rwsim-replay-1"),
                    "format: rwsim-replay-1 is the earlier format, which lacks the state rwsim-replay-4 records")
        self.reject(lambda d: d.update(format="rwsim-replay-5"),
                    "format: expected \"rwsim-replay-4\", \"rwsim-replay-3\" or \"rwsim-replay-2\"")
        self.reject(lambda d: d.update(format="rwsim-eval-1"), "format")
        self.reject(lambda d: d.update(extra=1), "unknown member \"extra\"")
        self.reject(lambda d: d.pop("rewards"), "missing member \"rewards\"")
        self.reject(lambda d: d.pop("action_schema"), "missing member \"action_schema\"")
        self.reject(lambda d: d["pack"].update(source_hash=7), "pack.source_hash: expected a string")
        self.reject(lambda d: d["map"].update(terrain=[5, 0, 6, 1]), "covers 11 cells, expected 12")
        self.reject(lambda d: d["map"].update(terrain=[6, 0, 6, 2]), "expected at most 1")
        self.reject(lambda d: d["frames"][1].update(tick=10), "ticks must ascend")
        self.reject(lambda d: d["frames"][1]["events"][1].update(stance="aiming"), "expected one of mobile")
        self.reject(lambda d: d["frames"][1]["events"][1].update(type="teleport"), "unknown event type")
        self.reject(lambda d: d["frames"][1]["events"][1].pop("z"), "give both x and z")
        self.reject(lambda d: d["frames"][1]["events"][0]["intent"].pop("melee"), "missing member \"melee\"")
        self.reject(lambda d: d["frames"][0]["events"][0].pop("stance"), "first state of pawn 1 lacks stance")
        self.reject(lambda d: d["frames"][0]["events"][0].pop("lord"), "first state of pawn 1 lacks lord")
        self.reject(lambda d: d["frames"][0]["events"].pop(1), "the first state of pawn 2 lacks cell, rot, dead")
        self.reject(lambda d: d["frames"][0]["events"][4].pop("warmup"), "first state of turret 6 lacks warmup")
        self.reject(lambda d: d["teams"][1]["participants"].append({"pawn": 3, "controller": "vanilla",
                                                                    "vip_value": 0.0}), "participant 3 has no state")
        self.reject(lambda d: d["frames"][3]["events"].insert(0, {"type": "impact", "id": 99, "x": 0, "z": 0}),
                    "impact of unknown projectile 99")
        self.reject(lambda d: d["rewards"][0].update(component="spite"), "expected one of outcome")
        self.reject(lambda d: d["outcome"].update(teams=["win"]), "one result per team")
        self.reject(lambda d: d["things"].reverse(), "ascending id order")
        self.reject(lambda d: d["frames"][0]["events"][0].update(health=True), "expected a number")
        # The additions.
        self.reject(lambda d: d["frames"][1]["events"][1].update(stance_ticks=-1), "a counter is at least 0")
        self.reject(lambda d: d["frames"][1]["events"][1].update(stance_ticks={"held": 2, "x": 1}),
                    "unknown member \"x\"")
        self.reject(lambda d: d["frames"][1]["events"][1].update(aim=[1]), "expected a thing id, [x, z] or -1")
        self.reject(lambda d: d["frames"][1]["events"][1].update(aim=-2), "expected a thing id, [x, z] or -1")
        self.reject(lambda d: d["frames"][3]["events"][1].update(result="parry"), "expected one of hit, miss, dodge")
        self.reject(lambda d: d["frames"][3]["events"][7].update(hit=5), "expected a cell [x, z] or -1")
        self.reject(lambda d: d["frames"][3]["events"][5].update(cells=[1, 0, 0]), "expected x, z pairs")
        self.reject(lambda d: d["frames"][3]["events"][5].update(id=99), "blast of unknown explosion 99")
        self.reject(lambda d: d["frames"][4]["events"][0].update(id=99), "size of unknown fire 99")
        self.reject(lambda d: d["frames"][3]["events"][2].pop("wearer"), "missing member \"wearer\"")
        self.reject(lambda d: d["frames"][2]["events"][3]["candidate"].update(generators=["peek"]),
                    "lacks the row's generator \"cover\"")
        self.reject(lambda d: d["frames"][2]["events"][3]["candidate"].update(generator="flank"),
                    "expected one of current")
        self.reject(lambda d: d["frames"][2]["events"][3]["action"].update(kind="idle"),
                    "only a Move picks a candidate row")
        self.reject(lambda d: d["frames"][6]["events"][2].update(spawned=1), "expected true or false")

    def test_load_reports_unreadable_files(self):
        with self.assertRaises(ReplayError):
            load_replay(TESTDATA / "missing.json")
        with self.assertRaises(ReplayError) as caught:
            load_replay(Path(__file__))
        self.assertIn("not JSON", str(caught.exception))
        self.assertEqual(json.loads(DUEL.read_text())["format"], "rwsim-replay-2")


def v3_document(document):
    """The replay as rwsim-replay-3 holds it: no gas, shield, flight or effect events, no invisibility and no
    battery."""
    out = copy.deepcopy(document)
    out["format"] = "rwsim-replay-3"
    for frame in out["frames"]:
        frame["events"] = [{k: v for k, v in e.items() if k not in ("invisible", "battery")} for e in frame["events"]
                           if e["type"] not in ("gas", "shield", "flight", "effect", "effect_end")]
    return out


class FullSuiteCase(unittest.TestCase):
    """The scripted full-suite fight (sim/env/tests/test_replay_full_suite.cpp, seed 5) on an open 40 by 40 map:
    six colonists under the policy against two mercenaries under bot:hold (25 and 33). 4 casts Invisibility on
    itself at once and Focus later, 13 pops its smokepop belt, 17 drops its low-shield, 0 skips 25 across the
    field, raises a wall and burdens 25, 9 jumps and 21 deploys its tactical turret."""

    @classmethod
    def setUpClass(cls):
        cls.document = json.loads(SUITE.read_text())
        cls.timeline = Timeline(parse_replay(copy.deepcopy(cls.document)))

    def test_every_record_kind_is_read(self):
        self.assertEqual(self.timeline.replay.version, 4)
        kinds = {e["type"] for _, events in self.timeline.replay.frames for e in events}
        self.assertTrue({"gas", "shield", "flight", "effect", "effect_end", "ability"} <= kinds)
        events = [e for _, events in self.timeline.replay.frames for e in events]
        self.assertEqual(sum(1 for e in events if e["type"] == "pawn" and "invisible" in e), 10)
        self.assertEqual([e["battery"] for e in events if e["type"] == "turret" and "battery" in e], [(12500, False)])
        self.assertEqual((self.timeline.first_tick, self.timeline.last_tick), (0, 1000))

    def test_smoke(self):
        # The smokepop's Smoke explosion grows ring by ring over ticks 1 to 6, filling the 69 cells within 4.9 of
        # the smoker on (8, 20) with 255 blind smoke each (GenRadial.NumCellsInRadius(4.9) = 69).
        gas = lambda tick: self.timeline.state_at(tick).gas.get("BlindSmoke", {})
        self.assertEqual(gas(0), {})
        self.assertEqual(len(gas(5)), 45)
        self.assertEqual((len(gas(6)), set(gas(6).values()), gas(6)[20 * 40 + 8]), (69, {255}, 255))
        # Dissipation visits every cell about every 64 ticks and takes 4 outdoors; a falling density is written on
        # the ticks divisible by 250 (GAS_INTERVAL), so it shows unchanged until 250, then after 4 visits (or 3).
        self.assertEqual(set(gas(249).values()), {255})
        self.assertEqual(sorted(gas(250).values()).count(239), 63)
        self.assertEqual(set(gas(250).values()), {239, 243})
        self.assertEqual(set(gas(1000).values()), {191, 195})

    def test_shields(self):
        # 17's burnout low-shield 45 stands on (10, 12) from tick 0, without a faction (Verb_DeployBroadshield
        # gives none): radius 4.9, no hit points, active, burning out 1800 ticks after its spawn; 33 drops one
        # (103) on 636 when bullets land near it.
        shield = self.timeline.state_at(0).shields[45]
        self.assertEqual((shield.radius, shield.hit_points, shield.max_hit_points, shield.active, shield.charging,
                          shield.disarmed, shield.expires, shield.expires_total),
                         (4.9, -1, -1, True, 0, 0, 1800, 1800))
        record = self.timeline.things[45].record
        self.assertEqual((record["def"], record["faction"], record["x"], record["z"]),
                         ("BroadshieldProjector", -1, 10, 12))
        end = self.timeline.state_at(1000).shields
        self.assertEqual({i: s.expires for i, s in end.items()}, {45: 800, 103: 1436})
        self.assertNotIn(103, self.timeline.state_at(635).shields)

    def test_jump(self):
        # 9 takes off from (6, 28) on 165 in the flyer 61 for (12, 38): 58 ticks of flight (PawnFlyer: 12 cells a
        # second over 11.66 cells), off the map in the air, back on its landing cell when the flyer leaves on 224.
        flight = self.timeline.flights[0]
        self.assertEqual((flight.id, flight.pawn, flight.start, flight.end), (61, 9, 165, 224))
        record = flight.records.values[0]
        self.assertEqual((record["origin"], record["cell"], record["ticks"], record["flying"]),
                         ((6.5, 28.5), (12, 38), 58, 0))
        self.assertTrue(self.timeline.state_at(164).pawns[9].spawned)
        self.assertEqual([(f.id, fraction) for f, _, fraction in self.timeline.state_at(165).flights], [(61, 0.0)])
        self.assertFalse(self.timeline.state_at(165).pawns[9].spawned)
        self.assertEqual([fraction for _, _, fraction in self.timeline.state_at(194).flights], [0.5])
        self.assertEqual([fraction for _, _, fraction in self.timeline.state_at(223).flights], [1.0])
        landed = self.timeline.state_at(224)
        self.assertEqual((landed.flights, landed.pawns[9].spawned, landed.pawns[9].cell), ([], True, (12, 38)))
        self.assertIn((165, "flight", 9), self.timeline.markers)

    def test_effects_and_invisibility(self):
        # Invisibility's PsychicInvisibility on 4 from 60 to 959 (15 s, 899 left after its first tick), Burden's
        # PsychicBurden on 25 from 92 (20 s) and Focus's PsychicFocus on 4 from 190 (60 s).
        self.assertEqual([(e.pawn, e.hediff, e.def_name, e.family, e.start, e.end) for e in self.timeline.effects],
                         [(4, 1, "PsychicInvisibility", "invisibility", 60, 959),
                          (25, 2, "PsychicBurden", "debuff", 92, None), (4, 3, "PsychicFocus", "buff", 190, None)])
        on = self.timeline.state_at(100).effects
        self.assertEqual({p: [(e.effect.def_name, e.ticks, e.total) for e in effects] for p, effects in on.items()},
                         {4: [("PsychicInvisibility", 859, 899)], 25: [("PsychicBurden", 1191, 1199)]})
        self.assertEqual([e.effect.def_name for e in self.timeline.state_at(959).effects[4]], ["PsychicFocus"])
        # 4 is psychologically invisible exactly while the hediff lasts.
        self.assertEqual([self.timeline.state_at(t).pawns[4].invisible for t in (59, 60, 958, 959)],
                         [False, True, True, False])

    def test_battery(self):
        # 21's tactical turret 64 stands on (15, 0) from 209 for the colonists, its CompMechPowerCell full at 12500
        # ticks and running down one a tick.
        record = self.timeline.things[64].record
        self.assertEqual((record["def"], record["faction"], record["x"], record["z"]),
                         ("Turret_TacticalTurret", self.timeline.replay.teams[0]["faction"], 15, 0))
        self.assertEqual([(self.timeline.state_at(t).turrets[64].battery,
                           self.timeline.state_at(t).turrets[64].battery_total) for t in (209, 250, 1000)],
                         [(12500, 12500), (12459, 12500), (11709, 12500)])

    def test_casts(self):
        self.assertEqual([(t, e["ability"], e["caster"], e["target"], e["destination"], e["effects"])
                          for t, e in self.timeline.abilities],
                         [(15, "Skip", 0, 25, (7, 27), ["stun", "teleport_or_jump"]),
                          (60, "Invisibility", 4, 4, None, ["invisibility"]),
                          (76, "Wallraise", 0, (20, 20), None, ["wallraise"]),
                          (92, "Burden", 0, 25, None, ["debuff"]), (190, "Focus", 4, 4, None, ["buff"])])
        # A cast shows for CAST_TICKS ticks after its own.
        self.assertEqual([e["ability"] for _, e in self.timeline.state_at(74).casts], ["Skip", "Invisibility"])
        self.assertEqual([e["ability"] for _, e in self.timeline.state_at(75).casts], ["Invisibility"])
        # Skip moves 25 from (29, 18) to its destination on the cast's tick and stuns it.
        self.assertEqual(self.timeline.state_at(14).pawns[25].cell, (29, 18))
        skipped = self.timeline.state_at(15).pawns[25]
        self.assertEqual((skipped.cell, skipped.stun), ((7, 27), 32))
        # Wallraise's five rocks rise in a cross on (20, 20) on its tick and stand to the end.
        rocks = sorted((t.record["x"], t.record["z"]) for t in self.timeline.things.values()
                       if t.record["def"] == "RaisedRocks")
        self.assertEqual(rocks, [(19, 20), (20, 19), (20, 20), (20, 21), (21, 20)])
        self.assertTrue(all(self.timeline.things[i].present.ticks == [76] for i in range(49, 54)))
        uses = [(d.tick, d.pawn, d.use["usable"], d.use["def"]) for d in self.timeline.decisions if d.use]
        self.assertEqual(uses[:4], [(0, 4, "ability", "Invisibility"), (0, 13, "pack", "Apparel_SmokepopBelt"),
                                    (0, 17, "pack", "Apparel_PackBroadshield"), (0, 0, "ability", "Skip")])

    def test_a_use_names_an_ability_a_pack_or_a_drug(self):
        document = copy.deepcopy(self.document)
        use = next(e["use"] for f in document["frames"] for e in f["events"] if e["type"] == "decision" and "use" in e)
        use.update(usable="drug", def_="GoJuice")
        use["def"] = use.pop("def_")
        decision = next(d for d in Timeline(parse_replay(copy.deepcopy(document))).decisions if d.use)
        self.assertEqual((decision.use["usable"], decision.use["def"]), ("drug", "GoJuice"))
        use["usable"] = "potion"
        with self.assertRaises(ReplayError) as caught:
            parse_replay(document)
        self.assertIn("expected one of ability, pack, drug", str(caught.exception))

    def test_a_fight_of_action_schema_4_or_5_names_the_healing_uses(self):
        # Schemas v4 and v4_ce introduce the drafted orders and their effect families.
        document = copy.deepcopy(self.document)
        use = next(e["use"] for f in document["frames"] for e in f["events"] if e["type"] == "decision" and "use" in e)
        use.update(usable="field_tend", effects=["heal_or_tend"])
        use["def"] = "MedicineIndustrial"
        self.reject(lambda d: None, "not an effect family", document=document)
        use["effects"] = []
        self.reject(lambda d: None, "expected one of ability, pack, drug, reload, switch_ammo", document=document)
        use["effects"] = ["heal_or_tend"]
        for schema in (4, 5):
            document["action_schema"] = schema
            decision = next(d for d in Timeline(parse_replay(copy.deepcopy(document))).decisions if d.use)
            self.assertEqual((decision.use["usable"], decision.use["def"], decision.use["effects"]),
                             ("field_tend", "MedicineIndustrial", ["heal_or_tend"]))
        for usable, effect in (("beat_fire", "extinguish_fire"), ("carry", "carry_downed")):
            use.update(usable=usable, effects=[effect])
            use["def"] = ""
            decision = next(d for d in Timeline(parse_replay(copy.deepcopy(document))).decisions if d.use)
            self.assertEqual((decision.use["usable"], decision.use["def"]), (usable, ""))
        # The weapon orders name the weapon and show no effect family.
        for usable in ("switch_weapon", "pickup", "pickup_inventory"):
            use.update(usable=usable, effects=[])
            use["def"] = "Gun_Autopistol"
            decision = next(d for d in Timeline(parse_replay(copy.deepcopy(document))).decisions if d.use)
            self.assertEqual((decision.use["usable"], decision.use["def"]), (usable, "Gun_Autopistol"))

    def test_mount_and_gear_orders_begin_at_their_action_schema(self):
        # The same orders can occur in a decision and in the command error following it.
        for first, order, definition in ((10, "man_turret", "man_turret"), (10, "target_turret", "target_turret"),
                                         (12, "wear_apparel", "Apparel_ArmorRecon"),
                                         (12, "use_outfit_stand", "OutfitStand")):
            with self.subTest(order=order):
                doc = copy.deepcopy(self.document)
                doc["action_schema"] = first - 1
                error = {"type": "command_error", "pawn": 4, "command": order, "exception": "NullReferenceException"}
                self.reject(lambda d: d["frames"][-1]["events"].append(error), ".command:", document=doc)
                use = next(e["use"] for e in doc["frames"][0]["events"] if "use" in e)
                use.update(usable=order, effects=[], target=[12, 15], destination=-1)
                use["def"] = definition
                self.reject(lambda d: None, "use.usable", document=doc)
                doc["frames"][-1]["events"].append(error)
                for schema in range(first, 14):
                    doc["action_schema"] = schema
                    timeline = Timeline(parse_replay(copy.deepcopy(doc)))
                    decision = next(d for d in timeline.decisions if d.use)
                    self.assertEqual((decision.use["usable"], decision.use["def"], decision.use["target"]),
                                     (order, definition, (12, 15)))
                    self.assertEqual(timeline.command_errors[-1][1], error)

    def test_a_mounted_pawns_intent_keeps_the_emplacement_id(self):
        doc = copy.deepcopy(self.document)
        doc["action_schema"] = 10
        pawn = next(e for e in doc["frames"][0]["events"] if e["type"] == "pawn")
        pawn["intent"] = {"kind": "man_turret", "target": 64}
        frame = Timeline(parse_replay(doc)).state_at(0)
        self.assertEqual(frame.pawns[pawn["id"]].intent, pawn["intent"])

    def test_reads_rwsim_replay_3_without_the_full_suite_state(self):
        timeline = Timeline(parse_replay(v3_document(self.document)))
        self.assertEqual(timeline.replay.version, 3)
        end = timeline.state_at(1000)
        self.assertEqual((end.gas, end.shields, end.flights, end.effects), ({}, {}, [], {}))
        self.assertFalse(timeline.state_at(100).pawns[4].invisible)
        self.assertIsNone(end.turrets[64].battery)
        self.assertEqual(len(timeline.abilities), 5)

    def reject(self, change, message, document=None):
        document = copy.deepcopy(document if document is not None else self.document)
        change(document)
        with self.assertRaises(ReplayError) as caught:
            Timeline(parse_replay(document))
        self.assertIn(message, str(caught.exception))

    def test_refuses_what_the_full_suite_records_do_not_hold(self):
        def first(kind, test=lambda e: True):
            def find(document):
                return next(e for f in document["frames"] for e in f["events"] if e["type"] == kind and test(e))
            return find

        gas, shield, flight, effect = first("gas"), first("shield"), first("flight"), first("effect")
        self.reject(lambda d: gas(d).update(gas="Steam"), "expected one of BlindSmoke")
        self.reject(lambda d: gas(d).update(cells=[9, 1, 3, 2]), "expected ascending cell indices")
        self.reject(lambda d: gas(d).update(cells=[9, 256]), "expected at most 255")
        self.reject(lambda d: gas(d).update(cells=[9]), "expected index, density pairs")
        self.reject(lambda d: gas(d).update(cells=[1600, 4]), "gas cell 1600 is off the map")
        self.reject(lambda d: shield(d).pop("active"), "the first state of shield 45 lacks active")
        self.reject(lambda d: shield(d).update(radius=0), "expected a positive radius")
        self.reject(lambda d: shield(d).update(id=999), "shield 999 is not a thing of the replay")
        self.reject(lambda d: flight(d).update(ticks=0), "expected at least 1")
        self.reject(lambda d: flight(d).update(id=999), "flight of unknown flyer 999")
        self.reject(lambda d: effect(d).pop("family"), "give both def and family")
        self.reject(lambda d: effect(d).update(family="stun"), "expected one of buff, debuff, invisibility")
        self.reject(lambda d: (effect(d).pop("def"), effect(d).pop("family")),
                    "the first state of effect 1 of pawn 4 lacks def, family")
        self.reject(lambda d: first("effect_end")(d).update(hediff=7), "end of unknown effect 7 of pawn 4")
        self.reject(lambda d: first("turret")(d).update(battery=-1), "a counter is at least 0")
        # rwsim-replay-3 holds none of them.
        v3 = v3_document(self.document)
        for event, what in ((json.loads(json.dumps(gas(self.document))), "gas"),
                            ({"type": "pawn", "id": 4, "invisible": True}, "invisibility"),
                            ({"type": "turret", "id": 64, "battery": 3}, "battery"),
                            ({"type": "effect_end", "pawn": 4, "hediff": 1}, "effect"),
                            ({"type": "command_error", "pawn": 4, "command": "idle", "exception": ""},
                             "command error")):
            self.reject(lambda d, e=event: d["frames"][-1]["events"].append(e), f"rwsim-replay-3 records no {what}",
                        document=v3)

    def test_reads_a_command_error(self):
        # A command the Env applied that raised the game's NullReferenceException.
        error = {"type": "command_error", "pawn": 4, "command": "reload",
                 "exception": "NullReferenceException in Pawn_JobTracker.StartJob"}
        document = copy.deepcopy(self.document)
        document["frames"][-1]["events"].append(error)
        timeline = Timeline(parse_replay(document))
        self.assertEqual(timeline.command_errors, [(document["frames"][-1]["tick"], error)])
        self.reject(lambda d: d["frames"][-1]["events"].append(dict(error, command="dance")),
                    "expected one of idle, move, attack")
        self.reject(lambda d: d["frames"][-1]["events"].append(dict(error, pawn=999)),
                    "command error of 999, not a participant")


if __name__ == "__main__":
    unittest.main()
