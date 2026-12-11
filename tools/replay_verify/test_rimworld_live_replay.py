import contextlib
import io
import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

from tools.replay_verify.rimworld_live_replay import main


def pawn(x, **fields):
    return {"id": 42, "x": x, "z": 2, **fields}


def sample(tick, x, **fields):
    return {"type": "sample", "tick": tick, "pawns": [pawn(x, **fields)]}


class LiveReplayTest(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)
        self.data = self.root / "ledger"
        self.archive = self.root / "duel.json"
        self.pack = self.root / "pack.json"
        self.pack.write_text('{"game_version":"1.7.5028 rev893"}', encoding="utf-8")
        self.native = self.root / "rw_live_replay"
        self.samples = self.root / "native.jsonl"
        self.native.write_text(
            "#!/usr/bin/env python3\n"
            "from pathlib import Path\n"
            "from sys import argv, stdout\n"
            "assert argv[2] == '--pack' and Path(argv[3]).is_file()\n"
            "assert all(argv[i] == '--overlay' and Path(argv[i + 1]).is_file() for i in range(4, len(argv), 2))\n"
            "assert Path(argv[1]).is_file()\n"
            "stdout.write(Path(__file__).with_name('native.jsonl').read_text())\n",
            encoding="utf-8",
        )
        self.native.chmod(0o700)
        self.document = {
            "header": {
                "format": "sca-live-combat", "version": 1, "case": "duel", "ruleset": "vanilla",
                "rimWorldVersion": "1.7.5028 rev893",
            },
            "initial": {"tick": 100, "pawns": [pawn(1)], "map": {"width": 9, "height": 6}},
            "commands": [],
            "observations": [{"tick": 101, "pawns": [pawn(3)]}],
            "outcome": {"tick": 101, "reason": "map_unload"},
        }
        self.write_archive()
        self.write_sim(sample(100, 1), sample(101, 3))

    def write_archive(self):
        self.archive.write_text(json.dumps(self.document), encoding="utf-8")

    def write_sim(self, *records):
        self.samples.write_text("".join(json.dumps(row) + "\n" for row in records), encoding="utf-8")

    def run_cli(self, command, *args):
        output = io.StringIO()
        diagnostics = io.StringIO()
        with contextlib.redirect_stdout(output), contextlib.redirect_stderr(diagnostics):
            code = main([command, "--data-dir", str(self.data), *args])
        return code, output.getvalue(), diagnostics.getvalue()

    def verify(self, *args):
        return self.run_cli("verify", str(self.archive), "--pack", str(self.pack), "--native", str(self.native), *args)

    def recheck(self, *args):
        return self.run_cli("recheck", "--native", str(self.native), *args)

    def status(self):
        code, output, error = self.run_cli("status", "--json")
        self.assertEqual(code, 0, error)
        return json.loads(output)

    def journal(self, kind):
        return [json.loads(line) for line in (self.data / f"replay_{kind}.jsonl").read_text().splitlines()]

    def test_measured_alert_is_resolved_with_fresh_matching_evidence(self):
        self.write_sim(sample(100, 1), sample(101, 2))
        code, output, error = self.verify()
        self.assertEqual(code, 1, error)
        original = self.journal("checks")
        self.assertEqual(original[0]["status"], "mismatch")
        diff = self.journal("deviations")[0]
        self.assertEqual((diff["tick"], diff["pawn_id"], diff["field"], diff["live"], diff["sim"]),
                         (101, 42, "x", 3, 2))
        self.assertEqual(self.status()["pending_alerts"], 1)

        self.archive.unlink()
        self.write_sim(sample(100, 1), sample(101, 3))
        code, output, error = self.recheck("--all-alerts")
        self.assertEqual(code, 0, error)
        status = self.status()
        self.assertEqual((status["total_checks"], status["passing"], status["pending_alerts"]), (1, 1, 0))
        self.assertEqual(self.journal("checks"), original)
        self.assertEqual(len(self.journal("deviations")), 1)
        self.assertEqual(self.journal("amendments")[0]["verdict"]["status"], "observed_equal")

    def default_packs(self, checkout):
        pack = self.root / checkout / "data/packs/vanilla.json"
        overlay = pack.parent / "mods/combat_extended.json"
        overlay.parent.mkdir(parents=True)
        for path in (pack, overlay):
            path.write_text("{}", encoding="utf-8")
        return pack, overlay

    def test_recheck_uses_current_defaults_when_original_checkout_is_gone(self):
        self.document["header"]["ruleset"] = "combat_extended"
        self.write_archive()
        for legacy in (False, True):
            with self.subTest(legacy=legacy):
                self.data = self.root / f"ledger-{legacy}"
                old_pack, old_overlay = self.default_packs(f"old-checkout-{legacy}")
                new_pack, new_overlay = self.default_packs(f"new-checkout-{legacy}")
                with patch.multiple("tools.replay_verify.rimworld_live_replay", DEFAULT_PACK=old_pack,
                                    DEFAULT_OVERLAY=old_overlay):
                    code, _, error = self.run_cli("verify", str(self.archive), "--native", str(self.native))
                self.assertEqual(code, 0, error)
                if legacy:
                    [original] = self.journal("checks")
                    original["inputs"].pop("pack_is_default", None)
                    original["inputs"].pop("overlays_are_default", None)
                    (self.data / "replay_checks.jsonl").write_text(json.dumps(original) + "\n", encoding="utf-8")
                old_pack.unlink()
                old_overlay.unlink()
                with patch.multiple("tools.replay_verify.rimworld_live_replay", DEFAULT_PACK=new_pack,
                                    DEFAULT_OVERLAY=new_overlay):
                    code, _, error = self.recheck("duel")
                self.assertEqual(code, 0, error)
                inputs = self.journal("amendments")[0]["verdict"]["inputs"]
                self.assertEqual((inputs["pack"], inputs["overlays"]), (str(new_pack.resolve()), [str(new_overlay.resolve())]))

    def test_explicit_packs_keep_their_paths_even_with_standard_filenames(self):
        self.document["header"]["ruleset"] = "combat_extended"
        self.write_archive()
        chosen_pack, chosen_overlay = self.default_packs("custom-checkout")
        current_pack, current_overlay = self.default_packs("current-checkout")
        code, _, error = self.run_cli("verify", str(self.archive), "--native", str(self.native),
                                      "--pack", str(chosen_pack), "--overlay", str(chosen_overlay))
        self.assertEqual(code, 0, error)
        with patch.multiple("tools.replay_verify.rimworld_live_replay", DEFAULT_PACK=current_pack,
                            DEFAULT_OVERLAY=current_overlay):
            code, _, error = self.recheck("duel")
        self.assertEqual(code, 0, error)
        inputs = self.journal("amendments")[0]["verdict"]["inputs"]
        self.assertEqual((inputs["pack"], inputs["overlays"]), (str(chosen_pack.resolve()), [str(chosen_overlay.resolve())]))

    def test_environment_transition_is_a_map_input_without_a_pawn(self):
        self.document["commands"] = [
            {"tick": 101, "sequence": 0, "kind": "mapConditions", "source": "game",
             "timing": "between_ticks", "skyGlow": 1.0},
            {"tick": 101, "sequence": 1, "kind": "buildingPower", "source": "game",
             "timing": "between_ticks", "actorId": 800, "powerOn": True},
            {"tick": 101, "sequence": 2, "kind": "turretLock", "source": "game",
             "actorId": 800, "targetId": 42, "warmupTicks": 15},
        ]
        self.write_archive()
        code, _, error = self.verify()
        self.assertEqual(code, 0, error)
        self.assertEqual(self.journal("checks")[0]["status"], "observed_equal")

    def test_missing_recheck_sample_cannot_resolve_alert(self):
        self.write_sim(sample(100, 1), sample(101, 2))
        self.assertEqual(self.verify()[0], 1)
        self.write_sim(sample(100, 1))
        self.assertEqual(self.recheck("duel")[0], 1)
        self.assertEqual(self.status()["pending_alerts"], 1)
        self.assertEqual(self.journal("amendments")[0]["verdict"]["status"], "incomplete")

    def test_projected_facing_difference_is_diagnostic_while_position_stays_measured(self):
        self.document["initial"]["pawns"] = [pawn(1, facing=1)]
        self.document["observations"] = [{"tick": 101, "pawns": [pawn(3, facing=0)]},
                                         {"tick": 102, "pawns": [pawn(4, facing=0)]}]
        self.document["outcome"]["tick"] = 102
        self.write_archive()
        self.write_sim(sample(100, 1, facing=1), {**sample(101, 2, facing=1), "facingProjected": True},
                       {**sample(102, 4, facing=0), "facingProjected": True})

        self.assertEqual(self.verify()[0], 1)
        self.assertEqual([row["field"] for row in self.journal("deviations")], ["x"])
        verdict = self.journal("checks")[0]
        self.assertEqual(verdict["diagnostic_mismatches"], 1)
        self.assertEqual(verdict["coverage_gaps"]["visual_frame_cadence"], 2)
        self.assertEqual(verdict["measured_fields"]["facing"], 1)

    def test_unmatched_samples_and_stochastic_differences_do_not_raise_alerts(self):
        self.document["observations"] += [{"tick": 102, "pawns": [pawn(4, pain=0.75)]}]
        self.document["outcome"]["tick"] = 102
        self.write_archive()
        self.write_sim(sample(100, 1), sample(102, 5, pain=0.1), {"type": "coverage", "stochasticFromTick": 102})
        self.assertEqual(self.verify()[0], 1)
        verdict = self.journal("checks")[0]
        self.assertEqual(verdict["status"], "incomplete")
        self.assertGreater(verdict["diagnostic_mismatches"], 0)
        self.assertEqual(self.journal("deviations"), [])
        self.assertEqual(self.status()["pending_alerts"], 0)

    def test_stochastic_damage_preserves_another_pawns_measured_movement(self):
        self.document["initial"]["pawns"][0]["hp"] = 100
        self.document["initial"]["pawns"].append({"id": 99, "x": 5, "z": 0})
        self.document["observations"] = [
            {"tick": 101, "pawns": [pawn(2, hp=90), {"id": 99, "x": 6, "z": 0}]},
        ]
        self.write_archive()
        initial = sample(100, 1, hp=100)
        initial["pawns"].append({"id": 99, "x": 5, "z": 0})
        late = sample(101, 1, hp=100)
        late["pawns"].append({"id": 99, "x": 5, "z": 0})
        self.write_sim(initial, late, {"type": "coverage", "stochasticFromTick": 101})

        self.assertEqual(self.verify()[0], 1)
        self.assertEqual([(row["pawn_id"], row["field"]) for row in self.journal("deviations")], [(99, "x")])
        self.assertEqual(self.journal("checks")[0]["diagnostic_mismatches"], 2)

    def test_chasing_an_injured_target_does_not_hide_an_independent_pawns_movement(self):
        self.document["initial"]["pawns"][0]["hp"] = 100
        self.document["initial"]["pawns"].extend([{"id": 66, "x": 5, "z": 0}, {"id": 99, "x": 5, "z": 0}])
        self.document["observations"] = [{"tick": 101, "pawns": [
            {"id": 66, "x": 6, "z": 0, "jobTargetId": 42}, pawn(2, hp=90), {"id": 99, "x": 6, "z": 0},
        ]}]
        self.write_archive()
        initial = sample(100, 1, hp=100)
        initial["pawns"].extend([{"id": 66, "x": 5, "z": 0}, {"id": 99, "x": 5, "z": 0}])
        late = sample(101, 1, hp=100)
        late["pawns"].extend([{"id": 66, "x": 5, "z": 0, "jobTargetId": 42}, {"id": 99, "x": 5, "z": 0}])
        self.write_sim(initial, late, {"type": "coverage", "stochasticFromTick": 101})

        self.assertEqual(self.verify()[0], 1)
        self.assertEqual([(row["pawn_id"], row["field"]) for row in self.journal("deviations")], [(99, "x")])

    def test_unsupported_command_with_matching_coordinates_is_incomplete(self):
        coverage = {"type": "coverage", "issues": [
            {"fromTick": 101, "pawnId": 42, "field": "commands", "reason": "unsupported job"},
        ]}
        self.write_sim(sample(100, 1), sample(101, 3), coverage)
        self.assertEqual(self.verify()[0], 1)
        self.assertEqual(self.journal("checks")[0]["status"], "incomplete")
        self.assertEqual(self.status()["pending_alerts"], 0)

    def test_missing_sample_makes_agreeing_checks_incomplete(self):
        self.document["observations"].append({"tick": 102, "pawns": [pawn(4)]})
        self.document["outcome"]["tick"] = 102
        self.write_archive()
        self.assertEqual(self.verify()[0], 1)
        self.assertEqual(self.journal("checks")[0]["status"], "incomplete")
        self.assertEqual(self.status()["pending_alerts"], 0)

    def test_same_initial_effect_survives_runtime_ids_and_nonnumeric_actor(self):
        self.document["initial"]["effects"] = {"fires": [{"id": 912, "x": 5, "z": 2, "size": 0.2}]}
        self.document["commands"] = [
            {"tick": 101, "sequence": 0, "source": "game", "kind": "projectile", "pawnId": None},
            {"tick": 102, "sequence": 1, "source": "player", "kind": "job", "pawnId": 42},
        ]
        self.write_archive()
        initial = sample(100, 1)
        initial["fires"] = [{"x": 5, "z": 2, "size": 0.2}]
        self.write_sim(initial, sample(101, 3))
        code, _, error = self.verify()
        self.assertEqual(code, 0, error)
        self.assertEqual(self.journal("checks")[0]["measured_fields"]["fires"], 1)

    def test_ability_cast_disagreement_uses_the_event_tick_not_the_sample_tick(self):
        self.document["outcome"]["tick"] = 110
        self.document["observations"][0]["tick"] = 110
        self.document["commands"] = [
            {"tick": 104, "sequence": 0, "source": "game", "kind": "abilityCast", "pawnId": 42,
             "ability": "VertigoPulse", "targetX": 3, "targetZ": 2},
        ]
        self.write_archive()
        late = sample(110, 3)
        late["abilityCasts"] = []
        self.write_sim(sample(100, 1), late)
        self.assertEqual(self.verify()[0], 1)
        [change] = self.journal("deviations")
        self.assertEqual((change["tick"], change["pawn_id"], change["field"]), (104, 42, "abilityCasts"))

    def test_ce_and_decision_checksum_differences_keep_strict_identity(self):
        self.document["header"].update(ruleset="combat_extended", observationSchema="v4_ce")
        self.document["observations"][0]["pawns"][0]["ce"] = {"magazine": 5}
        self.document["commands"] = [
            {"tick": 101, "sequence": 0, "source": "brain", "kind": "observation", "pawnId": 42,
             "observationChecksum": "a" * 64},
        ]
        self.write_archive()
        late = sample(101, 3, ce={"magazine": 4})
        late["decisions"] = [{"pawnId": 42, "sequence": 0, "observationSchema": "v4_ce",
                              "observationChecksum": "b" * 64}]
        self.write_sim(sample(100, 1), late)
        code, _, error = self.verify("--overlay", str(self.pack))
        self.assertEqual(code, 1, error)
        self.assertEqual([(d["comparator"], d["field"]) for d in self.journal("deviations")],
                         [("strict", "ce.magazine"), ("strict", "observationChecksum")])

    def test_invalid_native_output_does_not_raise_alert(self):
        self.write_sim(sample(100, 1), sample(101, 3), sample(101, 2))
        self.assertEqual(self.verify()[0], 2)
        self.assertEqual(self.journal("checks")[0]["status"], "error")
        self.assertEqual(self.status()["pending_alerts"], 0)

    def test_verify_retry_recovers_projections_and_uses_original_capture(self):
        self.assertEqual(self.verify()[0], 0)
        with (self.data / "replay_checks.jsonl").open("ab") as stream:
            stream.write(b'{"case":')
        (self.data / "replay_latest_status.json").unlink()
        self.assertEqual(self.verify()[0], 0)
        self.assertEqual(len(self.journal("checks")), 1)
        self.assertEqual(self.status()["passing"], 1)
        self.document["observations"][0]["pawns"][0]["x"] = 4
        self.write_archive()
        code, _, error = self.verify()
        self.assertEqual(code, 2)
        self.assertIn("different archive", error)

    def test_offline_html_preserves_live_sim_positions_and_measured_highlight(self):
        page = self.root / "duel.html"
        self.document["header"]["case"] = "duel </script><script>unsafe()"
        self.write_archive()
        self.write_sim(sample(100, 1), sample(101, 2))
        code, _, error = self.verify("--html", str(page))
        self.assertEqual(code, 1, error)
        content = page.read_text(encoding="utf-8")
        start = content.index('<script type="application/json" id="replay-data">')
        payload = content[content.index(">", start) + 1:content.index("</script>", start)]
        viewer = json.loads(payload)
        frame = viewer["frames"]["101"]
        self.assertEqual((frame["live"][0]["x"], frame["sim"][0]["x"]), (3, 2))
        self.assertEqual(frame["deviations"][0]["pawn_id"], 42)
        self.assertNotIn("</script><script>unsafe()", content)

        page.unlink()
        self.native.unlink()
        self.assertEqual(self.verify("--html", str(page))[0], 1)
        self.assertEqual(page.read_text(encoding="utf-8"), content)

    def test_invalid_archive_is_rejected_before_native_execution(self):
        self.document["observations"][0]["pawns"].append(pawn(7))
        self.write_archive()
        code, _, error = self.verify()
        self.assertEqual(code, 2)
        self.assertIn("duplicate pawn", error)
        self.assertEqual(self.status()["total_checks"], 0)

    def test_lock_stochastic_forwards_flag_and_checks_shot_formulas(self):
        args_log = self.root / "native_args.json"
        self.native.write_text(
            "#!/usr/bin/env python3\n"
            "import json\n"
            "from pathlib import Path\n"
            "from sys import argv, stdout\n"
            f"Path({str(args_log)!r}).write_text(json.dumps(argv[1:]))\n"
            "stdout.write(Path(__file__).with_name('native.jsonl').read_text())\n",
            encoding="utf-8",
        )
        self.native.chmod(0o700)
        self.document["commands"] = [
            {"tick": 101, "sequence": 0, "source": "game", "kind": "heal", "pawnId": 42, "amount": 0.08},
            {"tick": 101, "sequence": 1, "source": "game", "kind": "skillLevel", "pawnId": 42, "skill": "Shooting", "level": 1},
        ]
        self.write_archive()

        matching = {
            **sample(101, 3),
            "shotChecks": [{
                "tick": 101, "actorId": 42, "targetId": 99,
                "liveAimChance": 0.61234, "simAimChance": 0.61235,
                "livePassCoverChance": 0.75, "simPassCoverChance": 0.75,
            }],
        }
        self.write_sim(sample(100, 1), matching, {"type": "coverage", "stochasticLocked": True})
        code, _, error = self.verify("--lock-stochastic")
        self.assertEqual(code, 0, error)
        self.assertIn("--lock-stochastic", json.loads(args_log.read_text(encoding="utf-8")))
        self.assertEqual(self.journal("checks")[0]["status"], "observed_equal")

        # Recheck remembers lock_stochastic=True and catches a shot formula drift > 1e-4.
        drifted = {
            **sample(101, 3),
            "shotChecks": [{
                "tick": 101, "actorId": 42, "targetId": 99,
                "liveAimChance": 0.6123, "simAimChance": 0.6250,
                "livePassCoverChance": 0.75, "simPassCoverChance": 0.75,
            }],
        }
        self.write_sim(sample(100, 1), drifted, {"type": "coverage", "stochasticLocked": True})
        code, _, error = self.recheck("duel")
        self.assertEqual(code, 1, error)
        self.assertIn("--lock-stochastic", json.loads(args_log.read_text(encoding="utf-8")))
        self.assertEqual(self.journal("deviations")[0]["field"], "shotAimChance")

    def test_sparse_feature_comparison_uses_mask_digests_and_float_tolerance(self):
        self.document["header"]["observationSchema"] = "v4_power"
        fam = {"token_mask": "a" * 64, "action_mask": "b" * 64, "self": "c" * 64}
        self.document["commands"] = [
            {"tick": 101, "sequence": 0, "source": "brain", "kind": "observation", "pawnId": 42,
             "observationChecksum": "1" * 64, "familyChecksums": fam},
        ]
        self.write_archive()

        # Tiny float noise within tolerance passes observed_equal.
        late_ok = sample(101, 3)
        late_ok["decisions"] = [{
            "pawnId": 42, "sequence": 0, "observationSchema": "v4_power",
            "observationChecksum": "2" * 64,
            "familyChecksums": {"token_mask": "a" * 64, "action_mask": "b" * 64, "self": "d" * 64},
            "observationMaxAbsDiff": 1e-7,
            "observationOverTolCount": 0,
        }]
        self.write_sim(sample(100, 1), late_ok)
        code, _, error = self.verify()
        self.assertEqual(code, 0, error)

        # Feature diff over tolerance flags observationFeatures with worstDiff metadata.
        late_bad = sample(101, 3)
        late_bad["decisions"] = [{
            "pawnId": 42, "sequence": 0, "observationSchema": "v4_power",
            "observationChecksum": "2" * 64,
            "familyChecksums": {"token_mask": "a" * 64, "action_mask": "b" * 64, "self": "d" * 64},
            "observationMaxAbsDiff": 0.25,
            "observationOverTolCount": 1,
            "observationWorstDiff": {"family": "self", "row": 0, "field": "hp", "live": 1.0, "sim": 0.75},
        }]
        self.write_sim(sample(100, 1), late_bad)
        code, _, error = self.recheck("duel")
        self.assertEqual(code, 1, error)
        diff = self.journal("deviations")[0]
        self.assertEqual(diff["field"], "observationFeatures")
        self.assertEqual(diff["divergingFamilies"], ["self"])
        self.assertAlmostEqual(diff["maxAbsDiff"], 0.25)
