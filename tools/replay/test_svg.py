"""Tests for tools.replay.svg: known ticks of the fixtures drawn where the replay puts them."""

import io
import tempfile
import unittest
import xml.etree.ElementTree as ET
from contextlib import redirect_stdout
from pathlib import Path

from tools.maps.catalog import DEFAULT_PACK
from tools.replay import svg
from tools.replay.defs import DefFacts, Scene
from tools.replay.model import Timeline, load_replay, parse_replay
from tools.replay.test_model import tiny_replay

HERE = Path(__file__).resolve().parent
DUEL = HERE / "testdata" / "duel_cover.json"
RAID = HERE / "testdata" / "raid_bunker_segment.json"
SUITE = HERE / "testdata" / "full_suite.json"
NS = {"s": "http://www.w3.org/2000/svg"}


@unittest.skipUnless(DEFAULT_PACK.is_file(), "the vanilla pack is missing; scripts/check.sh generates it")
class SvgCase(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        defs = DefFacts.load()
        cls.duel = Timeline(load_replay(DUEL))
        cls.raid = Timeline(load_replay(RAID))
        cls.suite = Timeline(load_replay(SUITE))
        cls.duel_scene = Scene(cls.duel, defs)
        cls.raid_scene = Scene(cls.raid, defs)
        cls.suite_scene = Scene(cls.suite, defs)

    def draw(self, timeline, scene, ticks, cell=10, columns=None):
        return ET.fromstring(svg.render_svg(timeline, scene, ticks, cell=cell, columns=columns))

    @staticmethod
    def find(root, query):
        found = root.findall(query, NS)
        if len(found) != 1:
            raise AssertionError(f"{query}: expected one element, found {len(found)}")
        return found[0]

    def test_duel_end(self):
        # Tick 1831 of the 40 by 40 duel, 10 pixels per cell under an 18 pixel label: a cell (x, z) has its
        # center at (10 x + 5, 18 + 10 (40 - z) - 5).
        root = self.draw(self.duel, self.duel_scene, [1831])
        self.assertEqual((root.get("width"), root.get("height")), ("400", "418"))
        panel = self.find(root, ".//s:g[@class='tick']")
        self.assertEqual(panel.get("data-tick"), "1831")
        self.assertEqual(self.find(panel, "s:text").text, "tick 1831: terminated, elimination")
        dead = self.find(panel, ".//s:g[@data-pawn='48']")
        self.assertEqual((dead.get("class"), dead.get("data-x"), dead.get("data-z")), ("pawn dead", "24", "11"))
        winner = self.find(panel, ".//s:g[@data-pawn='51']")
        self.assertEqual(winner.get("class"), "pawn standing")
        body = self.find(winner, "s:circle[@class='body team1']")
        self.assertEqual((body.get("cx"), body.get("cy"), body.get("r")), ("265", "313", "3.6"))
        # 51 is in its cooldown (since tick 1815) and below full health: a cooldown ring and a health bar.
        self.find(winner, "s:circle[@class='cooldown']")
        self.find(winner, "s:rect[@class='hp-good']")
        # The granite wall 15 at 490 of 510 hit points carries a bar 0.9 cells wide times 490 / 510.
        bar = self.find(panel, ".//s:rect[@data-hp='15']")
        self.assertAlmostEqual(float(bar.get("width")), 9 * 490 / 510, places=2)
        self.assertEqual(len(panel.findall(".//s:rect[@data-thing]", NS)), 48)

    def test_raid_strip(self):
        root = self.draw(self.raid, self.raid_scene, [240, 600, 1310], cell=6, columns=2)
        # Two columns of 60 cells at 6 pixels with an 8 pixel gap; two rows of 360 + 18 pixels.
        self.assertEqual((root.get("width"), root.get("height")), (str(2 * 360 + 8), str(2 * 378 + 8)))
        panels = root.findall("s:g[@class='tick']", NS)
        self.assertEqual([p.get("data-tick") for p in panels], ["240", "600", "1310"])
        early, middle, late = panels
        # Tick 240: the first molotov's explosion (radius 1.1 at (46, 15)) and its fire 271 on (46, 14), three
        # projectiles in flight from 222, and 229 and 239 aiming at the turret 203 they shoot at the warmup's end.
        explosion = self.find(early, "s:circle[@data-explosion='270']")
        self.assertEqual((explosion.get("cx"), explosion.get("cy"), explosion.get("r")), ("279", "285", "6.6"))
        fire = self.find(early, "s:circle[@data-fire='271']")
        self.assertEqual((fire.get("cx"), fire.get("cy")), ("279", "291"))
        self.assertEqual(sorted(e.get("data-shot") for e in early.findall("s:line[@class='projectile']", NS)),
                         ["268", "269", "272"])
        self.assertEqual(sorted(e.get("data-aim") for e in early.findall("s:line[@class='aim']", NS)), ["229", "239"])
        self.assertEqual(early.findall(".//s:rect[@class='destroyed']", NS), [])
        turret = self.find(early, "s:rect[@data-thing='203']")
        self.assertIn("turret", turret.get("class"))
        # Tick 600: the turret was destroyed on 585 and shows dashed; the fire still burns until 616.
        self.assertEqual(self.find(middle, "s:rect[@data-thing='203']").get("class"), "destroyed")
        self.find(middle, "s:circle[@data-fire='271']")
        # Tick 1310: the second molotov's fires burn on the colonists 213 and 218; the doors stand open.
        self.assertEqual(sorted(e.get("data-fire") for e in late.findall("s:circle[@class='fire']", NS)),
                         ["309", "310"])
        doors = late.findall("s:rect[@data-thing]", NS)
        self.assertEqual(sum("door open" in d.get("class") for d in doors), 9)
        # Colonists move with intents: dashed arrows to their Move cells.
        self.find(early, "s:line[@data-intent='205']")

    def test_every_kind_of_thing(self):
        # The hand-written 4 by 3 replay (test_model.tiny_replay) at 10 pixels per cell: a cell (x, z) spans
        # x 10 x to 10 x + 10 and y 18 + 10 (2 - z) to 18 + 10 (3 - z).
        timeline = Timeline(parse_replay(tiny_replay()))
        scene = Scene(timeline, DefFacts.load())
        early, late = (self.find(self.draw(timeline, scene, [tick]), "s:g[@class='tick']") for tick in (12, 18))
        self.assertIn("door open team0", self.find(early, "s:rect[@data-thing='4']").get("class"))
        self.assertIn("door closed team0", self.find(late, "s:rect[@data-thing='4']").get("class"))
        self.assertIn("wall", self.find(early, "s:rect[@data-thing='5']").get("class"))
        self.assertEqual(self.find(late, "s:rect[@data-thing='5']").get("class"), "destroyed")
        self.assertIn("turret", self.find(late, "s:rect[@data-thing='6']").get("class"))
        self.assertEqual(self.find(late, "s:path[@data-thing='7']").get("class"), "dead")
        bystander = self.find(late, "s:circle[@data-thing='8']")
        self.assertEqual((bystander.get("class"), bystander.get("cx"), bystander.get("cy")),
                         ("neutral outline", "15", "23"))
        # The revolver is not on the map on tick 12 and lies on (0, 2) on tick 18, inset 0.18 of a cell.
        self.assertEqual(early.findall("s:rect[@data-thing='9']", NS), [])
        gun = self.find(late, "s:rect[@data-thing='9']")
        self.assertEqual((gun.get("x"), gun.get("y"), gun.get("width")), ("1.8", "19.8", "6.4"))
        # Pawn 1 warms up with a melee attack intent on pawn 2 and no shot to name a target: the aim line and the
        # intent arrow both end on pawn 2's cell center (35, 23).
        aim = self.find(early, "s:line[@data-aim='1']")
        intent = self.find(early, "s:line[@data-intent='1']")
        for line in (aim, intent):
            self.assertEqual((line.get("x1"), line.get("y1"), line.get("x2"), line.get("y2")),
                             ("5", "33", "35", "23"))
        self.assertEqual(self.find(late, "s:g[@data-pawn='2']").get("class"), "pawn dead")
        self.assertEqual(self.find(early, "s:g[@data-pawn='2']").get("class"), "pawn standing")
        # Tick 14: the dodged blow, the beam to (0, 1), the blast's two cells; tick 15: the downed 2 stunned and
        # staggered; tick 17: the turret, out of power, crossed out.
        blows, stunned, unpowered = (self.find(self.draw(timeline, scene, [tick]), "s:g[@class='tick']")
                                     for tick in (14, 15, 17))
        self.assertEqual(self.find(blows, "s:line[@data-melee='1']").get("data-result"), "dodge")
        self.find(blows, "s:path[@class='melee dodge']")
        beam = self.find(blows, "s:line[@data-beam='2']")
        self.assertEqual((beam.get("x1"), beam.get("y1"), beam.get("x2"), beam.get("y2")), ("35", "23", "5", "33"))
        self.assertEqual(len(blows.findall("s:rect[@data-blast='21']", NS)), 2)
        self.find(stunned, ".//s:path[@data-stun='2']")
        self.find(stunned, ".//s:path[@data-stagger='2']")
        self.find(unpowered, "s:line[@data-inactive='6']")

    def test_recorded_stance_candidates_and_deaths(self):
        # Duel tick 130: 51 warms up with 9 of its 18 ticks left (a ring half and a ninth full) aiming at 48.
        panel = self.find(self.draw(self.duel, self.duel_scene, [130]), "s:g[@class='tick']")
        ring = self.find(panel, ".//s:g[@data-pawn='51']/s:circle[@class='warmup']")
        self.assertEqual(ring.get("data-left"), "9")
        length = float(ring.get("stroke-dasharray").split()[1])
        self.assertAlmostEqual(float(ring.get("stroke-dasharray").split()[0]), length * 9 / 18, places=1)
        aim = self.find(panel, "s:line[@data-aim='51']")
        target = self.find(panel, ".//s:g[@data-pawn='48']")
        self.assertEqual((aim.get("x2"), aim.get("y2")),
                         (str(10 * int(target.get("data-x")) + 5), str(18 + 10 * (40 - int(target.get("data-z"))) - 5)))
        # Tick 45: the policy's Move on 30 picked row 18, the firing line generator's cell (15, 6).
        panel = self.find(self.draw(self.duel, self.duel_scene, [45]), "s:g[@class='tick']")
        self.find(panel, "s:rect[@data-candidate='48']")
        self.assertEqual(self.find(panel, "s:text[@data-candidate-label='48']").text, "#18 firing_line")
        # The dead 48 lies crossed out on its death cell.
        dead = self.find(self.draw(self.duel, self.duel_scene, [1831]), ".//s:g[@data-pawn='48']")
        self.assertEqual((dead.get("class"), dead.get("data-x"), dead.get("data-z")), ("pawn dead", "24", "11"))

    def test_recorded_turrets_blasts_blows_and_paths(self):
        early, blast, paths, stagger = (self.find(self.draw(self.raid, self.raid_scene, [tick], cell=6),
                                                  "s:g[@class='tick']") for tick in (10, 240, 400, 1118))
        # Tick 10: the turret 203 warms up toward 239, its target.
        self.find(early, "s:circle[@data-turret-ring='203']")
        self.assertEqual(self.find(early, "s:circle[@data-turret-ring='203']").get("class"), "warmup")
        self.find(early, "s:line[@data-turret-target='203']")
        self.assertEqual(early.findall("s:line[@data-turret-target='201']", NS), [])
        # Tick 240: the molotov 270's five cells and its ring; 244's hit on the turret at 225 still shows.
        self.assertEqual(len(blast.findall("s:rect[@data-blast='270']", NS)), 5)
        self.find(blast, "s:circle[@data-explosion='270']")
        self.assertEqual(self.find(blast, "s:line[@data-melee='244']").get("data-result"), "hit")
        # Tick 400: the vanilla raider 234 walks to (16, 0); 244, cooling down in melee, has its job's target, the
        # turret.
        self.find(paths, "s:line[@data-destination='234']")
        self.find(paths, "s:line[@data-job-target='244']")
        # Tick 1118: 218 is staggered.
        self.find(stagger, ".//s:path[@data-stagger='218']")

    def test_full_suite_layers(self):
        # The scripted full-suite fight (testdata/README.md) on its 40 by 40 map at 10 pixels per cell under an
        # 18 pixel label: a cell (x, z) spans x 10 x to 10 x + 10 and y 18 + 10 (39 - z) to 18 + 10 (40 - z).
        smoke, skip, invisible, flight, battery, late = (
            self.find(self.draw(self.suite, self.suite_scene, [tick]), "s:g[@class='tick']")
            for tick in (6, 15, 100, 194, 250, 1000))
        # Tick 6: the smokepop's 69 cells of blind smoke at 255, the cell (8, 20) among them; the low-shield 45, an
        # active bubble of radius 4.9 on (10, 12), its burnout at 1794 of 1800 ticks.
        cells = smoke.findall("s:rect[@data-gas='BlindSmoke']", NS)
        self.assertEqual((len(cells), {c.get("data-density") for c in cells}), (69, {"255"}))
        center = self.find(smoke, "s:rect[@data-cell='808']")
        self.assertEqual((center.get("x"), center.get("y")), ("80", "208"))
        bubble = self.find(smoke, "s:circle[@data-shield='45']")
        self.assertEqual((bubble.get("class"), bubble.get("cx"), bubble.get("cy"), bubble.get("r")),
                         ("shield active neutral", "105", "293", "49"))
        self.assertEqual(self.find(smoke, "s:circle[@data-burnout='45']").get("data-left"), "1794")
        self.assertEqual(self.find(late, "s:circle[@data-burnout='45']").get("data-left"), "800")
        # Tick 15: Skip's cast by 0 carries 25 from (29, 18) to (7, 27): the origin and destination ringed, the
        # caster bursting under the ability's label; 25 is stunned.
        self.assertEqual(self.find(skip, "s:path[@data-cast='0']").get("data-ability"), "Skip")
        self.assertEqual(self.find(skip, "s:text[@data-cast-label='0']").text, "skip")
        origin = self.find(skip, "s:circle[@data-skip-origin='25']")
        landing = self.find(skip, "s:circle[@data-skip-destination='25']")
        self.assertEqual([(c.get("cx"), c.get("cy")) for c in (origin, landing)], [("295", "233"), ("75", "143")])
        self.find(skip, "s:line[@data-skip='25']")
        self.assertEqual(self.find(skip, ".//s:rect[@data-badge='stun']").get("data-left"), "32")
        # Tick 100: Wallraise's five rocks, falling 10000 ticks after they rose on 76 (their CompLifespan; the
        # replay ends first); 4 invisible, its shimmer and badge with 859 ticks left; 25 burdened.
        rocks = invisible.findall("s:rect[@data-falls]", NS)
        self.assertEqual([(r.get("data-thing"), r.get("data-falls")) for r in rocks],
                         [(str(i), "10076") for i in range(49, 54)])
        self.assertTrue(all("rock" in r.get("class") for r in rocks))
        self.find(invisible, ".//s:circle[@data-invisible='4']")
        ghost = self.find(invisible, ".//s:g[@data-pawn='4']")
        self.assertEqual(self.find(ghost, "s:rect[@data-badge='invisible']").get("data-left"), "859")
        burdened = self.find(invisible, ".//s:g[@data-pawn='25']")
        self.assertEqual(self.find(burdened, "s:rect[@data-badge='debuff']").get("data-left"), "1191")
        # Tick 194: 9 halfway through its 58 tick jump to (12, 38). PawnFlyer's progress curve gives 0.15 +
        # 0.4 / 0.9 * 0.85 = 0.52778 of the way from (6.5, 28.5): (9.6667, 33.7778) on the ground, lifted north by
        # heightFactor 2 times 4 p (1 - p) = 0.99691 to z 35.7716, so it flies at (96.67, 60.28).
        self.find(flight, "s:polyline[@data-flight='61']")
        ring = self.find(flight, "s:circle[@data-landing='61']")
        self.assertEqual((ring.get("cx"), ring.get("cy")), ("125", "33"))
        flying = self.find(flight, "s:circle[@data-flying='9']")
        self.assertEqual((flying.get("data-fraction"), flying.get("cx"), flying.get("cy")), ("0.5", "96.67", "60.28"))
        self.assertEqual(flight.findall(".//s:g[@data-pawn='9']", NS), [])
        # Tick 250: the tactical turret 64's battery at 12459 of 12500 ticks, a bar 8 pixels at full.
        bar = self.find(battery, "s:rect[@data-battery='64']")
        self.assertEqual((bar.get("data-left"), bar.get("width")), ("12459", "7.97"))
        # Tick 1000: 4 visible again, Focus's buff still on; 33's low-shield 103 up as well.
        self.assertEqual(late.findall(".//s:circle[@data-invisible]", NS), [])
        self.assertEqual([b.get("data-badge") for b in self.find(late, ".//s:g[@data-pawn='4']").findall(
            "s:rect[@data-badge]", NS)], ["buff"])
        self.find(late, "s:circle[@data-shield='103']")

    def test_command_line(self):
        with tempfile.TemporaryDirectory() as tmp:
            out = Path(tmp) / "duel.svg"
            with redirect_stdout(io.StringIO()) as stdout:
                self.assertEqual(svg.main([str(DUEL), "-o", str(out), "--tick", "600", "--every", "900",
                                           "--cell", "4"]), 0)
            # --tick 600 and every 900 ticks from the first: 0, 600, 900 and 1800.
            self.assertIn("4 ticks", stdout.getvalue())
            root = ET.parse(out).getroot()
            self.assertEqual([p.get("data-tick") for p in root.findall("s:g[@class='tick']", NS)],
                             ["0", "600", "900", "1800"])

if __name__ == "__main__":
    unittest.main()
