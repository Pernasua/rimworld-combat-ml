"""Tests for the replay viewer's Combat Extended state (docs/formats.md, "Combat Extended's state"): the model reads
a Combat Extended fight's recorded state strictly and answers it at every tick, the page's view and its player carry
it, the SVG draws its marks, and a vanilla replay's view and SVG keep their bytes.

The fixture is the env test's raid on a wall with three embrasures (testdata/README.md): two colonists under
bot:ce_embrasure_defender against a machine gunner, a shotgunner and a frag grenadier under bot:ce_suppress_flanker.
Its expectations come from the recorded events themselves (an independent fold), so the tests hold when the fixture
is recorded again.
"""

import copy
import hashlib
import json
import shutil
import subprocess
import tempfile
import unittest
import xml.etree.ElementTree as ET
from pathlib import Path

from tools.maps.catalog import DEFAULT_PACK
from tools.replay import svg, viewer
from tools.replay.defs import DefFacts, Scene
from tools.replay.model import (AIM_MODES, CE_PAWN_FIELDS, COUNTERS, FIRE_MODES, SHOT_KINDS, ReplayError, Timeline,
                                load_replay, parse_replay)

HERE = Path(__file__).resolve().parent
CE = HERE / "testdata" / "ce_embrasure_raid.json"
VANILLA = {name: HERE / "testdata" / f"{name}.json" for name in ("duel_cover", "raid_bunker_segment", "full_suite")}
CE_PACK = DEFAULT_PACK.parent / "mods" / "combat_extended.json"
NS = {"s": "http://www.w3.org/2000/svg"}

# A vanilla fixture's embedded view and SVG at vanilla_ticks(), drawn with the 1.7 pack.
# The two 1.6 recordings include a pack mismatch note in the view. All SVGs retain their original bytes.
VANILLA_DIGESTS = {
    "duel_cover": ("d0e80f308fee7d53bc4c0da13f8d561f6cd73af064ed46a09ad3497b993f7c90",
                   "ee3c5d4e811e4cf4a930818954ae3cec974b4c16aba18c4b9c367a2b54e815f8"),
    "raid_bunker_segment": ("1e4b88ae2b7c8499d4b7f319fd41ac4f1dd9625e1f44f53fcbb8e37660da4b57",
                            "f967afcad02e794416e8a9f8025f9e25002f50808c426a5ff79da5d9791fe937"),
    "full_suite": ("79c9fd57c74780c9d91e5d850dee9ad2ce60e8f227ad08efcd5d73eb7e5c8d0d",
                   "334fb3300b2a7aa00433938a07a1bf9cd9ee114685767e71e66b96831ba7149d"),
}


def vanilla_ticks(timeline):
    """Thirteen ticks spread over the fight: every twelfth frame's and the last."""
    frames = [tick for tick, _ in timeline.replay.frames]
    return frames[::max(1, len(frames) // 12)][:12] + [timeline.last_tick]


def ce_fold(replay):
    """Each participant's Combat Extended state after every frame tick, folded from the events: {tick: {pawn:
    {field: value}}} with a counter's value counted down to the tick."""
    current, counters, out = {}, {}, {}
    for tick, events in replay.frames:
        for event in events:
            if event["type"] != "pawn":
                continue
            fields = current.setdefault(event["id"], {})
            for name in CE_PAWN_FIELDS:
                if name in event:
                    if name in COUNTERS:
                        counters[event["id"]] = (tick, event[name])
                    else:
                        fields[name] = event[name]
        snapshot = {}
        for pawn, fields in current.items():
            state = dict(fields)
            recorded, (value, held) = counters[pawn]
            state["reload"] = value if held else max(0, value - (tick - recorded))
            snapshot[pawn] = state
        out[tick] = snapshot
    return out


class ModelCase(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.document = json.loads(CE.read_text())
        cls.timeline = Timeline(parse_replay(copy.deepcopy(cls.document)))

    def test_fixture_stays_small(self):
        self.assertLess(CE.stat().st_size, 160 * 1024)

    def test_every_tick_answers_the_recorded_state(self):
        replay = self.timeline.replay
        self.assertTrue(replay.combat_extended_state)
        self.assertEqual(replay.action_schema, 3)
        for tick, expected in ce_fold(replay).items():
            state = self.timeline.state_at(tick)
            for pawn, fields in expected.items():
                got = state.pawns[pawn]
                self.assertEqual({name: getattr(got, name) for name in fields}, fields, f"pawn {pawn} at tick {tick}")
        # The fight's marks: suppression past the threshold, crouching, a reload's wait, every aim mode it used.
        events = [e for _, events in replay.frames for e in events]
        pawns = [e for e in events if e["type"] == "pawn"]
        self.assertTrue(any(e.get("suppression", 0) > 1 for e in pawns))
        self.assertTrue(any(e.get("crouching") for e in pawns))
        self.assertTrue(any(e.get("reload", (0, False))[0] > 0 for e in pawns))
        self.assertTrue({"aimed_shot", "suppress_fire"} <= {e["aim_mode"] for e in pawns if e.get("aim_mode")})
        self.assertTrue(all(e["aim_mode"] in ("",) + AIM_MODES for e in pawns if "aim_mode" in e))
        self.assertTrue(all(e["fire_mode"] in ("",) + FIRE_MODES for e in pawns if "fire_mode" in e))

    def test_shots_say_what_they_are(self):
        kinds = [shot.kind for shot in self.timeline.shots]
        self.assertTrue(set(kinds) <= set(SHOT_KINDS))
        self.assertGreater(kinds.count("pellet"), 0)
        self.assertGreater(kinds.count("fragment"), 0)
        self.assertGreater(kinds.count("projectile"), 0)
        # A fragment flies from the blast that threw it; buckshot's pellets leave together, nine to a shot.
        pellets = [shot for shot in self.timeline.shots if shot.kind == "pellet"]
        self.assertEqual(len(pellets) % 9, 0)

    def test_embrasures_are_the_flagged_buildings(self):
        things = self.timeline.replay.things
        flagged = [t for t in things if t.get("embrasure")]
        self.assertEqual(len(flagged), 3)
        self.assertEqual({t["def"] for t in flagged}, {"CE_Embrasure"})
        self.assertTrue(all("embrasure" in t for t in things if t["type"] == "building"))
        self.assertFalse(any("embrasure" in t for t in things if t["type"] != "building"))

    def test_vanilla_replays_hold_no_state(self):
        for name, path in VANILLA.items():
            timeline = Timeline(load_replay(path))
            self.assertFalse(timeline.replay.combat_extended_state, name)
            pawn = next(p for p in timeline.state_at(timeline.last_tick).pawns.values() if p is not None)
            self.assertEqual([getattr(pawn, field) for field in CE_PAWN_FIELDS], [None] * len(CE_PAWN_FIELDS))
            self.assertTrue(all(shot.kind is None for shot in timeline.shots))

    def reject(self, change, message, document=None):
        document = copy.deepcopy(document if document is not None else self.document)
        change(document)
        with self.assertRaises(ReplayError) as caught:
            Timeline(parse_replay(document))
        self.assertIn(message, str(caught.exception))

    def test_refuses_what_the_state_does_not_hold(self):
        def first_pawn(document, index=0):
            pawns = [e for e in document["frames"][0]["events"] if e["type"] == "pawn"]
            return pawns[index]

        second = first_pawn(self.document, 1)["id"]
        self.reject(lambda d: first_pawn(d, 1).pop("magazine"), f"the first state of pawn {second} lacks magazine")
        self.reject(lambda d: first_pawn(d).update(aim_mode="burst"), "expected one of , aimed_shot, snapshot")
        self.reject(lambda d: first_pawn(d).update(magazine=-2), "expected at least -1")
        self.reject(lambda d: first_pawn(d).update(reload=-1), "a counter is at least 0")
        shot = lambda d: next(e for f in d["frames"] for e in f["events"] if e["type"] == "shot")
        self.reject(lambda d: shot(d).update(kind="shell"), "expected one of projectile, pellet, fragment")
        pawn_thing = lambda d: next(t for t in d["things"] if t["type"] == "pawn")
        self.reject(lambda d: pawn_thing(d).update(embrasure=False), "only a building is an embrasure")
        # A vanilla fight holds none of it, nor does rwsim-replay-3.
        duel = json.loads(VANILLA["full_suite"].read_text())
        self.reject(lambda d: d["frames"][0]["events"][0].update(suppression=1.5),
                    "a fight of the vanilla ruleset records no Combat Extended state", duel)
        v3 = copy.deepcopy(self.document)
        v3["format"] = "rwsim-replay-3"
        for frame in v3["frames"]:
            frame["events"] = [{k: v for k, v in e.items() if k != "invisible"} for e in frame["events"]]
        self.reject(lambda d: None, "rwsim-replay-3 records no Combat Extended state", v3)

    def test_reads_a_combat_extended_replay_recorded_before_the_state(self):
        # Before the state a Combat Extended fight's replay had no CE members, no embrasure flags and no shot kinds.
        old = copy.deepcopy(self.document)
        for frame in old["frames"]:
            frame["events"] = [{k: v for k, v in e.items() if k not in CE_PAWN_FIELDS + ("kind",)}
                               for e in frame["events"]]
        for thing in old["things"]:
            thing.pop("embrasure", None)
        timeline = Timeline(parse_replay(old))
        self.assertFalse(timeline.replay.combat_extended_state)
        self.assertIsNone(timeline.state_at(timeline.last_tick).pawns[first_participant(timeline)].suppression)


def first_participant(timeline):
    return timeline.replay.teams[0]["participants"][0]["pawn"]


@unittest.skipUnless(CE_PACK.is_file(), "the Combat Extended pack is missing; scripts/check.sh generates it")
class DrawingCase(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.timeline = Timeline(load_replay(CE))
        cls.scene = Scene(cls.timeline, DefFacts.load(DEFAULT_PACK, cls.timeline.replay.scenario["mod_packs"]))
        cls.view = viewer.build_view(cls.timeline, cls.scene, "ce")
        cls.vanilla_defs = DefFacts.load()

    def test_vanilla_views_and_svgs_keep_their_bytes(self):
        for name, path in VANILLA.items():
            timeline = Timeline(load_replay(path))
            scene = Scene(timeline, self.vanilla_defs)
            view = viewer.build_view(timeline, scene, name)
            self.assertNotIn("ce", view)
            page = hashlib.sha256(viewer.embed_json(view).encode()).hexdigest()
            drawing = hashlib.sha256(svg.render_svg(timeline, scene, vanilla_ticks(timeline)).encode()).hexdigest()
            self.assertEqual((page, drawing), VANILLA_DIGESTS[name], name)

    def test_view_carries_the_state(self):
        ce = self.view["ce"]
        self.assertEqual([p["id"] for p in ce["pawns"]], [p["id"] for p in self.view["pawns"]])
        self.assertEqual(len(ce["shot_kinds"]), len(self.view["shots"]))
        self.assertEqual(ce["shot_kinds"], [SHOT_KINDS.index(s.kind) for s in self.timeline.shots])
        flagged = sorted(t["id"] for t in self.timeline.replay.things if t.get("embrasure"))
        self.assertEqual(ce["embrasures"], flagged)
        self.assertEqual(ce["enums"], {"aim_modes": AIM_MODES, "fire_modes": FIRE_MODES, "shot_kinds": SHOT_KINDS})
        self.assertEqual(set(ce["themes"]), {"light", "dark"})
        # The page embeds it, and its script reads it.
        page = viewer.render_html(self.view)
        self.assertIn('"ce":{', page)
        self.assertIn("drawCeState", page)

    @unittest.skipUnless(shutil.which("node"), "node is not installed")
    def test_player_answers_the_state_as_the_timeline_does(self):
        frames = [tick for tick, _ in self.timeline.replay.frames]
        ticks = sorted(set(frames + [self.timeline.last_tick + 3]))
        with tempfile.TemporaryDirectory() as tmp:
            view_path = Path(tmp) / "view.json"
            view_path.write_text(json.dumps(json.loads(viewer.embed_json(self.view))), encoding="utf-8")
            result = subprocess.run(["node", "-e", NODE_CE, str(HERE / "viewer.js"), str(view_path), json.dumps(ticks)],
                                    capture_output=True, text=True, check=True)
        player = json.loads(result.stdout)
        for tick in ticks:
            state = self.timeline.state_at(tick)
            expected = {str(i): None if p is None else [
                round(p.suppression, 3), p.suppressed, p.hunkered, p.crouching, p.crouch_walking, p.reloading, p.reload,
                p.reload_total, p.magazine, p.magazine_size, p.aim_mode, p.fire_mode] for i, p in state.pawns.items()}
            got = player[str(tick)]
            self.assertEqual(got["pawns"], expected, f"tick {tick}")
            self.assertEqual(got["kinds"], [s.kind for s, _ in state.projectiles])

    def draw(self, tick):
        return ET.fromstring(svg.render_svg(self.timeline, self.scene, [tick]))

    def first_tick(self, test):
        return next(tick for tick, _ in self.timeline.replay.frames if test(self.timeline.state_at(tick)))

    def test_svg_draws_the_marks(self):
        root = self.draw(self.timeline.first_tick)
        self.assertEqual(len(root.findall(".//s:line[@class='embrasure-slit']", NS)), 3)
        # Hunkering: the badge and the suppression bar in its color.
        tick = self.first_tick(lambda st: any(p is not None and p.hunkered and not p.downed for p in st.pawns.values()))
        root = self.draw(tick)
        self.assertGreater(len(root.findall(".//s:rect[@data-badge='hunker']", NS)), 0)
        self.assertGreater(len(root.findall(".//s:rect[@class='ce-suppression hunkered']", NS)), 0)
        # A reload's ring through its wait, and every magazine's bar.
        tick = self.first_tick(lambda st: any(p is not None and p.reload and not p.downed for p in st.pawns.values()))
        root = self.draw(tick)
        rings = root.findall(".//s:circle[@class='reload']", NS)
        self.assertGreater(len(rings), 0)
        standing = [p for p in self.timeline.state_at(tick).pawns.values()
                    if p is not None and p.spawned and not p.dead and not p.downed and p.magazine_size]
        self.assertEqual(len(root.findall(".//s:rect[@data-magazine]", NS)), len(standing))
        # Pellets and fragments as streaks, one per projectile of their kind in flight.
        for kind in ("pellet", "fragment"):
            tick = self.first_tick(lambda st: any(s.kind == kind for s, _ in st.projectiles))
            flying = sum(1 for s, _ in self.timeline.state_at(tick).projectiles if s.kind == kind)
            root = self.draw(tick)
            self.assertEqual(len(root.findall(f".//s:line[@class='{kind}']", NS)), flying, kind)
        # The aim mode's tag beside a pawn that aims or fires.
        tick = self.first_tick(lambda st: any(p is not None and p.stance != "mobile" and p.aim_mode
                                              for p in st.pawns.values()))
        tags = {t.get("data-mode") for t in self.draw(tick).findall(".//s:text[@class]", NS)
                if t.get("class").startswith("mode-tag")}
        self.assertTrue(tags and tags <= set(AIM_MODES))


# The player's Combat Extended state per tick (argv: viewer.js, the view, the ticks).
NODE_CE = r"""
const fs = require('fs');
const [viewer, viewPath, ticksJson] = process.argv.slice(1);
const { createModel } = require(viewer);
const m = createModel(JSON.parse(fs.readFileSync(viewPath, 'utf8')));
const out = {};
for (const t of JSON.parse(ticksJson)) {
  const st = m.stateAt(t);
  out[t] = {
    pawns: Object.fromEntries([...st.pawns].map(([id, p]) => [id, p === null ? null : [p.ce.suppression,
      p.ce.suppressed, p.ce.hunkered, p.ce.crouching, p.ce.crouchWalking, p.ce.reloading, p.ce.reload,
      p.ce.reloadTotal, p.ce.magazine, p.ce.magazineSize, p.ce.aimMode, p.ce.fireMode]])),
    kinds: st.projectiles.map((s) => s.kind),
  };
}
process.stdout.write(JSON.stringify(out));
"""


if __name__ == "__main__":
    unittest.main()
