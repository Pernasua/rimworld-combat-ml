"""End-to-end episodes through librwsim_c into NumPy: 1v1, 5v5, 8v8 and the
killbox raid played to their end by a seeded random legal-action picker and
by scripted bots, identical when repeated; zero-copy observation buffers;
batched stepping; recording; a truncated rollout's bootstrap observation and
returns; the error paths."""

import json
import unittest

import numpy as np

import rwsim
from rwsim.handoff import HANDOFF_SCENARIOS, OPEN_5V5, play, same

def make(scenario, control, **options):
    return rwsim.Env(rwsim.env_config(scenario, control=control, **options))


class SchemaTest(unittest.TestCase):
    def test_schema_describes_the_buffers(self):
        schema = rwsim.schema()
        self.assertEqual(schema.version, 2)
        self.assertEqual((schema.feature_size, schema.token_mask_size, schema.action_mask_size), (6256, 139, 893))
        self.assertEqual(schema.json["v1"], {"feature_size": 4430, "token_mask_size": 99, "action_mask_size": 117})
        self.assertEqual((schema.ability_offset, schema.ability_target1_offset, schema.ability_target2_offset),
                         (117, 125, 637))
        self.assertEqual(schema.families["ability"].max_rows, 8)
        self.assertEqual(schema.families["ability_cell"].max_rows, 32)
        rows, targets, destinations = schema.ability_parts(np.zeros(schema.action_mask_size, dtype=np.uint8))
        self.assertEqual((rows.shape, targets.shape, destinations.shape), ((8,), (8, 64), (8, 32)))
        # A v1 field keeps its v1 column; a v2 field has none.
        fields = {f["name"]: f for f in next(f for f in schema.json["families"] if f["name"] == "self")["fields"]}
        self.assertEqual(fields["body_size"]["v1_offset"], fields["body_size"]["offset"])
        self.assertEqual((fields["psyfocus"]["since_version"], fields["psyfocus"]["v1_offset"]), (2, -1))
        self.assertEqual(list(schema.families)[:3], ["self", "context", "verb"])
        self.assertEqual(schema.families["candidate"].max_rows, 32)
        self.assertEqual((schema.kind_offset, schema.move_offset, schema.attack_offset), (0, 5, 37))
        self.assertEqual(len(schema.candidate_generators), 12)
        rows = schema.rows(np.zeros(schema.feature_size, dtype=np.float32))
        self.assertEqual(rows["enemy"].shape, (16, schema.families["enemy"].width))
        self.assertEqual(sum(f.max_rows * f.width for f in schema.families.values()), schema.feature_size)
        self.assertEqual(rwsim.library().rwsim_abi_version(), rwsim.ABI_VERSION)


class EpisodeTest(unittest.TestCase):
    def test_scalar_tier_reaches_all_teams_with_implicit_controls(self):
        for scenario in ("duel_cover", OPEN_5V5):
            with self.subTest(scenario=scenario if isinstance(scenario, str) else scenario["name"]):
                config = rwsim.env_config(scenario, tier="low")
                with rwsim.Env(config) as env:
                    self.assertEqual([team["tier"] for team in env.config()["teams"]], ["low", "low"])

    def test_partial_tier_list_leaves_other_teams_at_the_default(self):
        config = rwsim.env_config("duel_cover", control=["policy", "vanilla"], tier=["low"])
        with rwsim.Env(config) as env:
            teams = env.config()["teams"]
            self.assertEqual(teams[0]["tier"], "low")
            self.assertEqual(teams[1], {"control": "vanilla"})

    def check_repeats(self, scenario, control, seed, **options):
        first = play(make(scenario, control, **options), seed, rng_seed=seed)
        second = play(make(scenario, control, **options), seed, rng_seed=seed)
        self.assertNotEqual(first.state, rwsim.RUNNING)
        self.assertTrue(first.finite)
        self.assertTrue(same(first, second))
        return first

    def test_handoff_scenarios_end_deterministically(self):
        # The vanilla scenarios; the Combat Extended ones are test_ce_library's.
        summary = rwsim.handoff_check(scenarios=HANDOFF_SCENARIOS)
        for name in ("duel_cover/1", "team_8v8_chokepoint/1", "raid_killbox_8v5/1", "squad_4v4_full_suite/1",
                     "raid_killbox_full_suite/1"):
            self.assertEqual(summary[name]["state"], rwsim.TERMINATED)
            self.assertGreater(summary[name]["decisions"], 10)
        # The full-suite fights use their abilities, packs and drugs.
        for name in ("squad_4v4_full_suite/1", "raid_killbox_full_suite/1"):
            self.assertGreater(summary[name]["ability_uses"], 20)

    def test_1v1_two_policies_and_5v5_against_a_bot(self):
        duel = self.check_repeats("duel_pistols", ["policy", "policy"], 4)
        self.assertGreater(duel.decisions, duel.steps)
        team = self.check_repeats(OPEN_5V5, ["policy", "bot:focus"], 2)
        self.assertEqual(team.state, rwsim.TERMINATED)
        # Another seed plays another fight.
        other = play(make(OPEN_5V5, ["policy", "bot:focus"]), 3, rng_seed=3)
        self.assertNotEqual(other.hashes, team.hashes)

    def test_scripted_bots_end_in_one_step_and_repeat(self):
        for scenario, control in (("duel_cover", ["bot:rush", "bot:hold"]), (OPEN_5V5, ["bot:focus", "bot:rush"]),
                                  ("raid_killbox_8v5", ["bot:killbox_camper", "bot:deathball_focus"])):
            runs = []
            for _ in range(2):
                env = make(scenario, control)
                first = env.reset(5)
                self.assertEqual(len(first.decisions), 0)
                end = env.step()
                self.assertEqual(end.state, rwsim.TERMINATED)
                self.assertTrue(np.isfinite(end.rewards["value"]).all())
                runs.append((env.state_hash(), end.end_tick, end.rewards.tobytes(), end.team_results.tolist()))
            self.assertEqual(runs[0], runs[1])


class BufferTest(unittest.TestCase):
    def test_observations_are_views_of_the_env_buffers(self):
        env = make("duel_pistols", ["policy", "policy"])
        self.assertEqual(env.max_decisions, 2)
        result = env.reset(1)
        self.assertIs(result.features, env.features)
        self.assertEqual(result.features.shape, (2, 6256))
        self.assertEqual(result.action_mask.dtype, np.uint8)
        before = env.features.copy()
        self.assertEqual(len(result.decisions), 2)
        slots = sorted(int(d["slot"]) for d in result.decisions)
        self.assertEqual(slots, [0, 1])
        for slot in slots:
            masks = env.schema.row_masks(result.token_mask[slot])
            self.assertEqual(masks["self"][0], 1)
            self.assertEqual(masks["enemy"].sum(), 1)
            kinds, moves, attacks = env.schema.action_parts(result.action_mask[slot])
            self.assertEqual(kinds[rwsim.CONTINUE], 1)
            self.assertEqual(moves[0], 1)
        result = env.step([(rwsim.CONTINUE, -1), (rwsim.IDLE, -1)], max_ticks=1)
        self.assertIs(result.features, env.features)
        self.assertLessEqual(result.ticks_run, 1)
        while not result.decisions.size and not result.done:
            result = env.step(max_ticks=1)
        self.assertFalse(np.array_equal(before, env.features))

    def test_batched_stepping_equals_stepping_each_env(self):
        config = rwsim.env_config(OPEN_5V5, control=["policy", "policy"], tier="high")
        batch = [rwsim.Env(config), rwsim.Env(config)]
        alone = [rwsim.Env(config), rwsim.Env(config)]
        results = [env.reset(20 + i) for i, env in enumerate(batch)]
        singles = [env.reset(20 + i) for i, env in enumerate(alone)]
        rngs = [np.random.default_rng(i) for i in range(2)]
        for _ in range(60):
            if any(r.done for r in results):
                break
            actions = []
            for r, rng in zip(results, rngs):
                actions.append([rwsim.sample_legal_action(rng, r.action_mask[d["slot"]]) for d in r.decisions])
            results = rwsim.step_batch(batch, actions)
            singles = [env.step(a) for env, a in zip(alone, actions)]
            for b, a, r, s in zip(batch, alone, results, singles):
                self.assertEqual(b.state_hash(), a.state_hash())
                self.assertEqual(r.tick, s.tick)
                self.assertEqual(r.rewards.tobytes(), s.rewards.tobytes())
                self.assertTrue(np.array_equal(b.features, a.features))
        self.assertNotEqual(batch[0].state_hash(), batch[1].state_hash())


class RolloutTest(unittest.TestCase):
    def test_truncated_rollout_bootstraps_from_observe(self):
        env = make("duel_cover", ["policy", "bot:rush"], tier="unshackled", truncate_after_ticks=150)
        result = env.reset(8)
        pawn = env.participants()[0]["pawn"]
        rewards, ticks = [], []
        rng = np.random.default_rng(0)
        while not result.done:
            rewards.append(result.rewards)
            ticks.extend([result.tick] * len(result.decisions))
            result = env.step([rwsim.sample_legal_action(rng, result.action_mask[d["slot"]])
                               for d in result.decisions])
        rewards.append(result.rewards)
        self.assertTrue(result.truncated)
        self.assertEqual(result.end_reason, rwsim.END_TRUNCATED)
        self.assertEqual(result.end_tick, 150)
        ledger = np.concatenate(rewards)
        self.assertFalse(np.any(ledger["component"] == rwsim.OUTCOME))
        features, token_mask, action_mask = env.observe(pawn)
        self.assertTrue(np.isfinite(features).all())
        self.assertEqual(token_mask[0], 1)
        value = float(features[:8].sum())
        returns = rwsim.discounted_returns(ledger, ticks, result.end_tick, rwsim.DEFAULT_GAMMA_PER_TICK,
                                           bootstrap=value, weights={"damage_dealt": 1.0, "damage_taken": -1.0},
                                           pawn=pawn)
        self.assertEqual(returns.shape, (len(ticks),))
        self.assertTrue(np.isfinite(returns).all())
        stats = env.stats()
        self.assertEqual(stats["teams"][0]["decisions"], len(ticks))

    def test_recording(self):
        env = make("duel_cover", ["policy", "bot:rush"], record_replay=True, record_observations=True)
        result = env.reset(3)
        decisions = 0
        while not result.done:
            decisions += len(result.decisions)
            result = env.step([(rwsim.CONTINUE, -1)] * len(result.decisions))
        replay = json.loads(env.replay_json())
        self.assertEqual(replay["format"], "rwsim-replay-4")
        self.assertEqual(replay["outcome"]["end_tick"], result.end_tick)
        lines = env.observation_log().splitlines()
        self.assertEqual(json.loads(lines[0])["format"], "rwsim-obs-2")
        self.assertEqual(len(lines) - 1, decisions)
        env.set_recording(False, False)
        env.reset(3)
        with self.assertRaises(rwsim.RwsimError) as caught:
            env.replay_json()
        self.assertEqual(caught.exception.status, rwsim.ERROR_STATE)


class UseAbilityTest(unittest.TestCase):
    def use_on_self(self, scenario, control, seed, wanted):
        """Plays the scenario answering Continue until a policy pawn has a
        legal row the predicate wants (given the row's features), then uses
        it on the pawn itself (target slot 0); returns the pawn, the env and
        the replay's events."""
        env = make(scenario, control, record_replay=True)
        schema = env.schema
        family = schema.families["ability"]
        result = env.reset(seed)
        used = None
        for _ in range(300):
            actions = []
            for decision in result.decisions:
                slot = int(decision["slot"])
                rows = schema.rows(result.features[slot])["ability"]
                present = schema.row_masks(result.token_mask[slot])["ability"]
                legal_rows, targets, destinations = schema.ability_parts(result.action_mask[slot])
                action = (rwsim.CONTINUE, -1, -1, -1)
                for row in np.flatnonzero(present):
                    if used is None and wanted(family, rows[row]) and legal_rows[row] and targets[row][0]:
                        self.assertFalse(destinations[row].any())
                        action = (rwsim.USE_ABILITY, int(row), 0, -1)
                        self.assertIn(action, rwsim.legal_actions(result.action_mask[slot]))
                        used = int(decision["pawn"])
                actions.append(action)
            result = env.step(actions)
            if used is not None or result.done:
                break
        self.assertIsNotNone(used)
        for _ in range(150):
            if result.done:
                break
            result = env.step([(rwsim.CONTINUE, -1)] * len(result.decisions), max_ticks=1)
        replay = json.loads(env.replay_json())
        return used, [e for frame in replay["frames"] for e in frame["events"]]

    def test_a_raider_pops_its_smokepop_belt_on_itself(self):
        # Pawn generation gives a raider of raid_killbox_8v5's seed 2 a
        # smokepop belt: a Use ability on the pawn itself (target slot 0).
        smoke = lambda family, row: row[family.fields["effects"].offset +
                                        family.fields["effects"].labels.index("smoke")] > 0
        used, events = self.use_on_self("raid_killbox_8v5", ["bot:killbox_camper", "policy"], 2, smoke)
        uses = [e["use"] for e in events if e["type"] == "decision" and e.get("use")]
        self.assertEqual(uses[0]["usable"], "pack")
        self.assertEqual(uses[0]["def"], "Apparel_SmokepopBelt")
        self.assertEqual(uses[0]["target"], used)
        self.assertTrue(any(e["type"] == "explosion" and e["damage"] == "Smoke" for e in events))

    def test_a_raider_takes_its_combat_drug(self):
        # Pawn generation gives raiders of raid_killbox_8v5's seed 2 combat
        # drugs, which a policy pawn keeps from the start (its duty's drug
        # step is the vanilla AI's): a self buff row with is_drug, one Use
        # ability on the pawn itself; the pawn then runs the Ingest job.
        drug = lambda family, row: row[family.fields["is_drug"].offset] > 0
        used, events = self.use_on_self("raid_killbox_8v5", ["bot:killbox_camper", "policy"], 2, drug)
        uses = [e["use"] for e in events if e["type"] == "decision" and e.get("use")]
        self.assertEqual(uses[0]["usable"], "drug")
        self.assertEqual(uses[0]["def"], "GoJuice")
        self.assertEqual(uses[0]["effects"], ["buff"])
        jobs = [e.get("job") for e in events if e["type"] == "pawn" and e["id"] == used]
        self.assertIn("Ingest", jobs)


class ErrorTest(unittest.TestCase):
    def test_errors_raise_with_their_status(self):
        with self.assertRaises(rwsim.RwsimError) as caught:
            make("duel_cover", ["policy", "bot:nobody"])
        self.assertEqual(caught.exception.status, rwsim.ERROR_ARGUMENT)
        # A JSON error thrown inside the library is caught there as the caller's.
        with self.assertRaises(rwsim.RwsimError) as caught:
            rwsim.Env("{not json")
        self.assertEqual(caught.exception.status, rwsim.ERROR_ARGUMENT)
        with self.assertRaises(rwsim.RwsimError) as caught:
            make("no_such_scenario", ["policy"])
        self.assertEqual(caught.exception.status, rwsim.ERROR_IO)
        env = make("duel_cover", ["policy", "bot:rush"])
        with self.assertRaises(rwsim.RwsimError) as caught:
            env.step()
        self.assertEqual(caught.exception.status, rwsim.ERROR_STATE)
        result = env.reset(1)
        with self.assertRaises(rwsim.RwsimError) as caught:
            env.step()
        self.assertEqual(caught.exception.status, rwsim.ERROR_ARGUMENT)
        self.assertIn("0 actions for 1 decisions", str(caught.exception))
        with self.assertRaises(rwsim.RwsimError):
            env.step([(rwsim.MOVE, 99)])
        # Only a Use ability takes arg2 and arg3.
        with self.assertRaises(rwsim.RwsimError) as caught:
            env.step([(rwsim.CONTINUE, -1, 0, -1)])
        self.assertEqual(caught.exception.status, rwsim.ERROR_ARGUMENT)
        with self.assertRaises(ValueError):
            env.step([(rwsim.CONTINUE, -1, -1)])
        with self.assertRaises(rwsim.RwsimError):
            env.observe(123456)
        with self.assertRaises(ValueError):
            env.reset(-1)
        # The refused calls left the decision pending.
        result = env.step([(rwsim.CONTINUE, -1)] * len(result.decisions))
        self.assertGreater(result.tick, 0)
        config = env.config()
        self.assertEqual(config["format"], "rwsim-env-config-1")
        self.assertEqual(config["teams"][1]["control"], "bot:rush")


if __name__ == "__main__":
    unittest.main()
