"""Tests for tools.replay.viewer: the page is one self-contained file whose embedded view is valid JSON holding the
timeline, the command line writes it, and (when node is installed) the player's model gives the same state as
model.Timeline at every frame tick of the fixtures."""

import io
import json
import re
import shutil
import subprocess
import tempfile
import unittest
from contextlib import redirect_stderr, redirect_stdout
from pathlib import Path

from tools.maps.catalog import DEFAULT_PACK
from tools.replay import viewer
from tools.replay.defs import DefFacts, Scene
from tools.replay.model import Timeline, load_replay, parse_replay

HERE = Path(__file__).resolve().parent
DUEL = HERE / "testdata" / "duel_cover.json"
RAID = HERE / "testdata" / "raid_bunker_segment.json"
SUITE = HERE / "testdata" / "full_suite.json"
VIEW = re.compile(r'<script type="application/json" id="rwsim-view">(.*?)</script>', re.S)


def embedded_view(page):
    found = VIEW.findall(page)
    if len(found) != 1:
        raise AssertionError(f"expected one embedded view, found {len(found)}")
    return json.loads(found[0])


@unittest.skipUnless(DEFAULT_PACK.is_file(), "the vanilla pack is missing; scripts/check.sh generates it")
class ViewerCase(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.defs = DefFacts.load()
        cls.timelines = {path.stem: Timeline(load_replay(path)) for path in (DUEL, RAID, SUITE)}

    def page(self, name, title="fight"):
        timeline = self.timelines[name]
        return viewer.render_html(viewer.build_view(timeline, Scene(timeline, self.defs), title))

    def test_page_is_self_contained(self):
        page = self.page("raid_bunker_segment", title='raid <b>"&</b>')
        self.assertTrue(page.startswith("<!DOCTYPE html>"))
        self.assertNotRegex(page, r"(?i)https?:")
        self.assertNotRegex(page, r"(?i)<link\b|<img\b|<iframe\b|@import|url\(|\bsrc\s*=|fetch\(|XMLHttpRequest")
        self.assertEqual(page.count("<script"), 2)
        self.assertNotIn("{{", page)
        self.assertIn("<title>raid &lt;b&gt;&quot;&amp;&lt;/b&gt;</title>", page)
        view = embedded_view(page)
        self.assertEqual(view["title"], 'raid <b>"&</b>')
        # The view never closes its script element early: "<", ">" and "&" are escaped.
        raw = VIEW.findall(page)[0]
        self.assertNotIn("<", raw)
        self.assertIn("\\u003c", raw)

    def test_view_holds_the_timeline(self):
        timeline = self.timelines["raid_bunker_segment"]
        view = embedded_view(self.page("raid_bunker_segment"))
        self.assertEqual(view["version"], viewer.VIEW_VERSION)
        self.assertEqual((view["meta"]["first_tick"], view["meta"]["last_tick"]), (0, 1500))
        self.assertEqual((view["map"]["width"], view["map"]["height"]), (60, 60))
        self.assertEqual(sum(view["map"]["terrain"][0::2]), 3600)
        self.assertEqual([row[0] for row in view["things"]], sorted(timeline.things))
        self.assertEqual([p["id"] for p in view["pawns"]], [205, 209, 213, 218, 222, 229, 234, 239, 244, 250])
        self.assertEqual(len(view["shots"]), len(timeline.shots))
        self.assertEqual(len(view["decisions"]), len(timeline.decisions))
        self.assertEqual(len(view["rewards"]), len(timeline.replay.rewards))
        self.assertEqual(view["outcome"], timeline.replay.outcome)
        strings = view["strings"]
        turret = next(row for row in view["things"] if row[0] == 203)
        facts = view["facts"][turret[4]]
        self.assertEqual((strings[turret[2]], facts["cls"], facts["range"]), ("Turret_MiniTurret", "turret", 28.9))
        # The turret's presence: spawned at the start, destroyed on tick 585.
        self.assertEqual(view["present"][[row[0] for row in view["things"]].index(203)], [0, 1, 585, 0])
        self.assertEqual(view["moves"], {})
        self.assertEqual(view["meta"]["notes"],
                         [f"drawn with pack {self.defs.source_hash[:12]}, recorded with pack debedabb5022"])
        # The recorded additions: the two turrets' tracks (203 aims at 239 from tick 3), the molotovs' blast cells,
        # the blows, the counters as [tick, value, held, start] and the fires' sizes.
        self.assertEqual([t["id"] for t in view["turrets"]], [201, 203])
        turret = view["turrets"][1]
        self.assertEqual((turret["target"][:4], turret["warmup"][:8]), ([0, -1, 3, 239], [0, 0, 0, 0, 3, 29, 0, 29]))
        self.assertEqual([b[:2] for b in view["blasts"]], [[233, 270], [1306, 307]])
        self.assertEqual(view["blasts"][0][2], [46, 15, 45, 15, 46, 14, 46, 16, 47, 15])
        self.assertEqual(len(view["melee"]), len(timeline.melee))
        self.assertEqual(view["fires"][0][8][:4], [233, 0.201, 316, 0.2241])
        self.assertEqual(view["enums"]["melee_results"], ["hit", "miss", "dodge"])

    def test_view_holds_the_full_suite(self):
        # The scripted full-suite fight (testdata/README.md): its gas, shields, flight, effects, casts, battery,
        # invisibility and uses, with the labels and the flyer's drawing facts from the pack.
        view = embedded_view(self.page("full_suite"))
        self.assertEqual(view["meta"]["notes"], [])
        strings, enums = view["strings"], view["enums"]
        self.assertEqual(enums["gases"], ["BlindSmoke", "ToxGas", "RotStink", "DeadlifeDust"])
        [(gas, cells)] = view["gas"]
        self.assertEqual((enums["gases"][gas], len(cells)), ("BlindSmoke", 69))
        center = next(c for c in cells if c[0] == 20 * 40 + 8)
        self.assertEqual(center[1:5], [1, 255, 250, 239])
        self.assertEqual([s["id"] for s in view["shields"]], [45, 103])
        self.assertEqual((view["shields"][0]["radius"], view["shields"][0]["expires"]), ([0, 4.9], [0, 1800, 0, 1800]))
        [flight] = view["flights"]
        self.assertEqual(flight[:4] + [strings[flight[4]], flight[5]], [165, 224, 61, 9, "PawnFlyer",
                                                                         [165, 6.5, 28.5, 12, 38, 58, 0]])
        self.assertEqual(view["flyers"], {"PawnFlyer": {"progress": [[0.0, 0.0], [0.1, 0.15], [1.0, 1.0]],
                                                        "height_factor": 2.0}})
        self.assertEqual([[e[0], strings[e[2]], enums["effect_kinds"][e[3]], e[4], e[5]] for e in view["effects"]],
                         [[4, "PsychicInvisibility", "invisibility", 60, 959], [25, "PsychicBurden", "debuff", 92, -1],
                          [4, "PsychicFocus", "buff", 190, -1]])
        self.assertEqual([strings[a[2]] for a in view["abilities"]],
                         ["Skip", "Invisibility", "Wallraise", "Burden", "Focus"])
        self.assertEqual(view["abilities"][0][4:], [25, [7, 27]])
        self.assertEqual(view["labels"]["abilities"]["Wallraise"], "wallraise")
        self.assertEqual(view["labels"]["uses"]["Apparel_PackBroadshield"], "low-shield pack")
        self.assertEqual(view["labels"]["hediffs"]["PsychicBurden"], "psychic burden")
        ghost = next(p for p in view["pawns"] if p["id"] == 4)
        self.assertEqual(ghost["invisible"], [0, 0, 60, 1, 959, 0])
        turret = next(t for t in view["turrets"] if t["id"] == 64)
        self.assertEqual(turret["battery"], [209, 12500, 0, 12500])
        use = next(d for d in view["decisions"] if d[7] is not None)
        self.assertEqual([enums["usables"][use[7][0]], strings[use[7][1]], use[7][3]], ["ability", "Invisibility", 4])
        facts = {strings[row[2]]: view["facts"][row[4]]["cls"] for row in view["things"]}
        self.assertEqual((facts["RaisedRocks"], facts["BroadshieldProjector"], facts["PawnFlyer"]),
                         ("rock", "projector", "ethereal"))

    def test_view_holds_decisions_and_deaths(self):
        view = embedded_view(self.page("duel_cover"))
        self.assertEqual(view["meta"]["action_schema"], 1)
        generators = view["enums"]["candidate_generators"]
        move = next(d for d in view["decisions"] if d[0] == 30 and d[1] == 48)
        self.assertEqual(move[6], [15, 6, generators.index("firing_line"), [generators.index("firing_line")]])
        dead = next(p for p in view["pawns"] if p["id"] == 48)
        self.assertEqual(dead["death"], [1831, 24, 11, 1, 1, 51])

    def test_a_different_pack_is_noted(self):
        timeline = self.timelines["duel_cover"]
        other = DefFacts.load()
        other.source_hash = "f" * 64
        scene = Scene(timeline, other)
        self.assertEqual(scene.notes, [f"drawn with pack {'f' * 12}, recorded with pack "
                                       f"{timeline.replay.pack['source_hash'][:12]}"])
        view = embedded_view(viewer.render_html(viewer.build_view(timeline, scene, "duel")))
        self.assertEqual(view["meta"]["notes"], scene.notes)

    def test_command_line(self):
        with tempfile.TemporaryDirectory() as tmp:
            out = Path(tmp) / "duel.html"
            stdout, stderr = io.StringIO(), io.StringIO()
            with redirect_stdout(stdout), redirect_stderr(stderr):
                self.assertEqual(viewer.main([str(DUEL), "-o", str(out), "--title", "the duel"]), 0)
            self.assertIn("ticks 0 to 1831, 2 pawns, 32 shots, 144 decisions", stdout.getvalue())
            self.assertEqual(embedded_view(out.read_text(encoding="utf-8"))["title"], "the duel")
            bad = Path(tmp) / "eval.json"
            bad.write_text(json.dumps({"format": "rwsim-eval-1"}), encoding="utf-8")
            with redirect_stdout(io.StringIO()), redirect_stderr(stderr):
                self.assertEqual(viewer.main([str(bad), "-o", str(Path(tmp) / "bad.html")]), 1)
            self.assertIn('error: rwsim-replay-4: format: expected "rwsim-replay-4", "rwsim-replay-3" or '
                          '"rwsim-replay-2", found "rwsim-eval-1"', stderr.getvalue())
            self.assertFalse((Path(tmp) / "bad.html").exists())

    @unittest.skipUnless(shutil.which("node"), "node is not installed")
    def test_player_names_attack_options(self):
        # rwsim-obs-schema-1 v1: option = target slot * 2 + verb slot; enemy rows 0 to 15, structure rows 16 to
        # 31, cell target rows 32 to 39.
        script = ("const { describeAttackOption } = require(process.argv[1]);"
                  "process.stdout.write(JSON.stringify([5, 33, 64, 80].map(describeAttackOption)));")
        result = subprocess.run(["node", "-e", script, str(HERE / "viewer.js")], capture_output=True, text=True,
                                check=True)
        self.assertEqual(json.loads(result.stdout),
                         ["enemy row 2, melee", "structure row 0, melee", "cell target row 0, primary", "option 80"])

    @unittest.skipUnless(shutil.which("node"), "node is not installed")
    def test_player_names_combat_extended_attack_options(self):
        # A Combat Extended fight's action schema 3 (rwsim-obs-schema-3): option = target slot * 4 + verb slot,
        # the verb slots aimed shot, snapshot, suppressive fire and melee.
        script = ("const { describeAttackOptionOf } = require(process.argv[1]);"
                  "process.stdout.write(JSON.stringify([11, 130, 157, 160].map((a) => describeAttackOptionOf(3, a))));")
        result = subprocess.run(["node", "-e", script, str(HERE / "viewer.js")], capture_output=True, text=True,
                                check=True)
        self.assertEqual(json.loads(result.stdout),
                         ["enemy row 2, melee", "cell target row 0, suppressive fire", "cell target row 7, snapshot",
                          "option 160"])

    @unittest.skipUnless(shutil.which("node"), "node is not installed")
    def test_player_names_the_attack_options_of_v4_and_later_schemas(self):
        # Power, space, mount and gear retain the layout of their respective base schemas.
        script = ("const { describeAttackOptionOf } = require(process.argv[1]);"
                  "process.stdout.write(JSON.stringify([[4, 5], [6, 64], [5, 11], [7, 130],"
                  "[8, 11], [10, 11], [12, 11], [9, 11], [11, 11], [13, 11]].map("
                  "([schema, a]) => describeAttackOptionOf(schema, a))));")
        result = subprocess.run(["node", "-e", script, str(HERE / "viewer.js")], capture_output=True, text=True,
                                check=True)
        self.assertEqual(json.loads(result.stdout),
                         ["enemy row 2, melee", "cell target row 0, primary", "enemy row 2, melee",
                          "cell target row 0, suppressive fire"]
                         + ["enemy row 5, melee"] * 3 + ["enemy row 2, melee"] * 3)

    def test_gear_view_preserves_turret_intents_and_apparel_orders(self):
        document = json.loads(SUITE.read_text(encoding="utf-8"))
        document["action_schema"] = 12
        events = document["frames"][0]["events"]
        pawn = next(e for e in events if e["type"] == "pawn")
        pawn["intent"] = {"kind": "man_turret", "target": 64}
        use = next(e["use"] for e in events if "use" in e)
        use.update(usable="wear_apparel", effects=[], target=[12, 15], destination=-1)
        use["def"] = "Apparel_ArmorRecon"
        timeline = Timeline(parse_replay(document))
        view = embedded_view(viewer.render_html(viewer.build_view(timeline, Scene(timeline, self.defs), "gear")))
        kinds = view["enums"]["intent_kinds"]
        self.assertIn(("man_turret", 64), [(kinds[row[0]], row[3]) for row in view["intents"]])
        order = next(d[7] for d in view["decisions"] if d[7] is not None)
        self.assertEqual((view["enums"]["usables"][order[0]], view["strings"][order[1]], order[3]),
                         ("wear_apparel", "Apparel_ArmorRecon", [12, 15]))

    def test_view_of_a_v4_fight_names_the_healing_uses(self):
        # The full-suite fight as if recorded in schema v4, a policy use a field tend with medicine: the view's
        # enumerations name the drafted orders and v4's effect families, which earlier views leave out.
        document = json.loads(SUITE.read_text(encoding="utf-8"))
        document["action_schema"] = 4
        use = next(e["use"] for f in document["frames"] for e in f["events"] if e["type"] == "decision" and "use" in e)
        use.update(usable="field_tend", effects=["heal_or_tend"])
        use["def"] = "MedicineIndustrial"
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "v4.json"
            path.write_text(json.dumps(document), encoding="utf-8")
            timeline = Timeline(load_replay(path))
        view = embedded_view(viewer.render_html(viewer.build_view(timeline, Scene(timeline, self.defs), "v4")))
        enums, strings = view["enums"], view["strings"]
        self.assertEqual(enums["usables"][5:],
                         ["field_tend", "beat_fire", "carry", "switch_weapon", "pickup", "pickup_inventory"])
        self.assertEqual(enums["effect_families"][12:], ["heal_or_tend", "extinguish_fire", "carry_downed"])
        decision = next(d for d in view["decisions"] if d[7] is not None)
        self.assertEqual([enums["usables"][decision[7][0]], strings[decision[7][1]],
                          [enums["effect_families"][k] for k in decision[7][2]]],
                         ["field_tend", "MedicineIndustrial", ["heal_or_tend"]])
        # The game labels industrial medicine "medicine".
        self.assertEqual(view["labels"]["uses"]["MedicineIndustrial"], "medicine")
        suite = embedded_view(self.page("full_suite"))["enums"]
        self.assertEqual((len(suite["usables"]), len(suite["effect_families"])), (5, 12))

    @unittest.skipUnless(shutil.which("node"), "node is not installed")
    def test_player_model_agrees_with_the_timeline(self):
        for name, timeline in self.timelines.items():
            frames = [tick for tick, _ in timeline.replay.frames]
            ticks = sorted(set(frames + [tick + 1 for tick in frames[::7]] + [timeline.last_tick + 5]))
            with tempfile.TemporaryDirectory() as tmp:
                view_path = Path(tmp) / "view.json"
                view_path.write_text(json.dumps(embedded_view(self.page(name))), encoding="utf-8")
                result = subprocess.run(["node", "-e", NODE_SUMMARY, str(HERE / "viewer.js"), str(view_path),
                                         json.dumps(ticks)], capture_output=True, text=True, check=True)
            player = json.loads(result.stdout)
            for tick in ticks:
                expected = json.loads(json.dumps(python_summary(timeline, tick)))
                got = player[str(tick)]
                for shot_got, shot_expected in zip(got.pop("projectiles"), expected.pop("projectiles")):
                    self.assertEqual(shot_got[0], shot_expected[0])
                    self.assertAlmostEqual(shot_got[1], shot_expected[1], delta=0.01)
                    self.assertAlmostEqual(shot_got[2], shot_expected[2], delta=0.01)
                self.assertEqual(got, expected, f"{name} tick {tick}")


def view_target(target):
    """A model target as the page encodes it (viewer._target)."""
    return viewer._target(target)


def python_summary(timeline, tick):
    state = timeline.state_at(tick)
    return {
        "tick": state.tick,
        "pawns": {i: [p.cell, p.rot, round(p.health, 4), p.downed, p.dead, p.stance, p.stance_since, p.stance_until,
                      p.stance_ticks, p.stance_total, p.burst, view_target(p.aim), p.stun, p.stun_total, p.stagger,
                      round(p.stagger_factor, 4), p.job, view_target(p.job_target), view_target(p.destination),
                      p.mental, p.intent["kind"], p.intent.get("target", -1), p.lord, p.spawned,
                      p.decision.tick if p.decision else None,
                      p.decision.candidate["generator"] if p.decision and p.decision.candidate else None,
                      p.death["cell"] if p.death else None, p.invisible,
                      p.decision.use["def"] if p.decision and p.decision.use else None]
                  for i, p in state.pawns.items()},
        "turrets": {i: [t.active, t.powered, t.stunned, t.warmup, t.warmup_total, t.cooldown, t.cooldown_total,
                        view_target(t.target), t.battery, t.battery_total] for i, t in state.turrets.items()},
        "shields": {i: [t.radius, t.hit_points, t.max_hit_points, t.active, t.charging, t.charging_total, t.disarmed,
                        t.expires, t.expires_total] for i, t in state.shields.items()},
        "gas": {gas: {str(i): d for i, d in cells.items()} for gas, cells in state.gas.items()},
        "flights": [[f.id, f.pawn, list(r["cell"]), round(fraction, 6)] for f, r, fraction in state.flights],
        "effects": {i: [[e.effect.hediff, e.effect.def_name, e.effect.family, e.ticks, e.total] for e in effects]
                    for i, effects in state.effects.items()},
        "casts": [[t, e["caster"], e["ability"], view_target(e["target"]), view_target(e["destination"])]
                  for t, e in state.casts],
        "things": {i: [t.spawned, t.hit_points, t.record["x"], t.record["z"]] for i, t in state.things.items()},
        "doors": state.doors,
        "lords": [[i, lord["toil"], lord["trigger"], lord["since"]] for i, lord in state.lords.items()],
        "projectiles": [[s.id, x, z] for s, (x, z) in state.projectiles],
        "fires": [[f.id, round(f.size_at(state.tick), 4)] for f in state.fires],
        "impacts": [s.id for s in state.impacts],
        "explosions": [e["id"] for _, e in state.explosions],
        "blasts": [[t, e["id"], [list(c) for c in e["cells"]]] for t, e in state.blasts],
        "melee": [[t, e["attacker"], e["target"], e["result"]] for t, e in state.melee],
        "beams": [[t, e["caster"], view_target(e["target"]), list(e["source"]), view_target(e["hit"])]
                  for t, e in state.beams],
        "damage": [[t, e["victim"], e["wearer"]] for t, e in state.damage],
        "rewards": len(state.rewards),
        "outcome": state.outcome["state"] if state.outcome else None,
    }


# The same summary from viewer.js's createModel (argv: viewer.js, the view, the ticks).
NODE_SUMMARY = r"""
const fs = require('fs');
const [viewer, viewPath, ticksJson] = process.argv.slice(1);
const { createModel } = require(viewer);
const m = createModel(JSON.parse(fs.readFileSync(viewPath, 'utf8')));
const out = {};
for (const t of JSON.parse(ticksJson)) {
  const st = m.stateAt(t);
  out[t] = {
    tick: st.tick,
    pawns: Object.fromEntries([...st.pawns].map(([id, p]) => [id, [p.cell, p.rot, p.health, p.downed, p.dead,
      p.stance, p.since, p.until, p.stanceTicks, p.stanceTotal, p.burst, p.aim, p.stun, p.stunTotal, p.stagger,
      p.staggerFactor, p.job, p.jobTarget, p.destination, p.mental, p.intent.kind, p.intent.target, p.lord,
      p.spawned, p.decision ? p.decision.tick : null,
      p.decision && p.decision.candidate ? p.decision.candidate.generator : null,
      p.death ? p.death.cell : null, p.invisible, p.decision && p.decision.use ? p.decision.use.def : null]])),
    turrets: Object.fromEntries([...st.turrets].map(([id, x]) => [id, [x.active, x.powered, x.stunned, x.warmup,
      x.warmupTotal, x.cooldown, x.cooldownTotal, x.target, x.battery, x.batteryTotal]])),
    shields: Object.fromEntries([...st.shields].map(([id, x]) => [id, [x.radius, x.hp, x.maxHp, x.active,
      x.charging, x.chargingTotal, x.disarmed, x.expires, x.expiresTotal]])),
    gas: Object.fromEntries([...st.gas].map(([g, cells]) => [g, Object.fromEntries(cells)])),
    flights: st.flights.map((f) => [f.flight.id, f.flight.pawn, f.record.cell, Math.round(f.fraction * 1e6) / 1e6]),
    effects: Object.fromEntries([...st.effects].map(([id, es]) => [id, es.map((e) => [e.effect.hediff, e.effect.def,
      e.effect.family, e.ticks, e.total])])),
    casts: st.casts.map((c) => [c.tick, c.caster, c.ability, c.target, c.destination]),
    things: Object.fromEntries([...st.things].map(([id, x]) => [id, [x.spawned, x.hp, x.x, x.z]])),
    doors: Object.fromEntries(st.doors),
    lords: st.lords.map(l => [l.id, l.toil, l.trigger, l.since]),
    projectiles: st.projectiles.map(s => [s.id, ...m.projectileAt(s, st.tick)]),
    fires: st.fires.map(f => [f.id, m.fireSizeAt(f, st.tick)]),
    impacts: st.impacts.map(s => s.id),
    explosions: st.explosions.map(e => e.id),
    blasts: st.blasts.map(b => [b.tick, b.id, b.cells]),
    melee: st.melee.map(b => [b.tick, b.attacker, b.target, b.result]),
    beams: st.beams.map(b => [b.tick, b.caster, b.target, b.source, b.hit]),
    damage: st.damage.map(d => [d.tick, d.victim, d.wearer]),
    rewards: st.rewardCount,
    outcome: st.outcome ? st.outcome.state : null,
  };
}
process.stdout.write(JSON.stringify(out));
"""


if __name__ == "__main__":
    unittest.main()
