"""The replay viewer renders a full fight (SIM-BUILD-PLAYBOOK Milestone 6): a fresh raid_killbox_8v5 played to its
end through librwsim_c with recording on, written as the viewer's page, and read back by the viewer's model up to
the outcome the Env reported. This holds tools/replay to the replay format the Env writes today."""

import json
import re
import sys
import tempfile
import unittest
from pathlib import Path

import rwsim
from rwsim.env import REPO
from rwsim.handoff import play

if str(REPO) not in sys.path:
    sys.path.insert(0, str(REPO))

from tools.replay.model import END_REASONS, TEAM_RESULTS  # noqa: E402
from tools.replay.viewer import write_viewer  # noqa: E402


class ReplayViewerTest(unittest.TestCase):
    def test_viewer_renders_a_full_killbox_fight(self):
        # The handoff's raid: the policy's raiders (a seeded random legal action picker) against killbox campers.
        env = rwsim.Env(rwsim.env_config("raid_killbox_8v5", control=["bot:killbox_camper", "policy"]))
        env.set_recording(True, False)
        episode = play(env, 1, rng_seed=1, fingerprint=False)
        self.assertEqual(episode.state, rwsim.TERMINATED)
        with tempfile.TemporaryDirectory() as tmp:
            replay_path = Path(tmp) / "killbox.json"
            replay_path.write_text(env.replay_json(), encoding="utf-8")
            page_path = Path(tmp) / "killbox.html"
            timeline, scene, size = write_viewer(replay_path, page_path)
            page = page_path.read_text(encoding="utf-8")

        # The model reaches the outcome the Env returned.
        self.assertEqual(timeline.last_tick, episode.end_tick)
        end = timeline.state_at(timeline.last_tick)
        self.assertEqual(end.outcome, {"state": "terminated", "reason": END_REASONS[episode.end_reason],
                                       "end_tick": episode.end_tick,
                                       "teams": [TEAM_RESULTS[r] for r in episode.team_results]})
        self.assertIsNone(timeline.state_at(episode.end_tick - 1).outcome)
        self.assertEqual(len(end.rewards), len(episode.rewards))
        # An elimination leaves the losing side without a fighting pawn: each is dead, down, gone or in a
        # mental state (a panic flight).
        self.assertEqual(episode.end_reason, rwsim.END_ELIMINATION)
        for team, result in zip(timeline.replay.teams, episode.team_results):
            if result != rwsim.LOSS:
                continue
            for participant in team["participants"]:
                pawn = end.pawns[participant["pawn"]]
                self.assertTrue(pawn.dead or pawn.downed or not pawn.spawned or pawn.mental, participant)
        # Every pawn that died has its death where it lies; the killbox's three turrets have their state.
        for pawn in end.pawns.values():
            self.assertEqual(pawn.dead, pawn.death is not None)
            if pawn.dead:
                self.assertEqual(pawn.death["cell"], pawn.cell)
        self.assertEqual(len(timeline.turrets), 3)
        # Every tick of the fight reads.
        for tick in range(timeline.first_tick, timeline.last_tick + 1, 97):
            self.assertEqual(timeline.state_at(tick).tick, tick)

        # The page holds the whole fight and nothing from the network.
        self.assertEqual(scene.notes, [])
        self.assertGreater(size, 0)
        self.assertIsNone(re.search(r"(?i)https?:", page))
        view = json.loads(re.search(r'<script type="application/json" id="rwsim-view">(.*?)</script>', page,
                                    re.S).group(1))
        self.assertEqual(view["outcome"], end.outcome)
        self.assertEqual(len(view["shots"]), len(timeline.shots))
        self.assertEqual(len(view["decisions"]), len(timeline.decisions))
        self.assertGreater(len(timeline.shots), 0)


if __name__ == "__main__":
    unittest.main()
