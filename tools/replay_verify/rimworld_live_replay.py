"""Verify local RimWorld combat archives against the native simulator."""

import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys

# Support both the file path and the package entry point from any directory.
ROOT = Path(__file__).resolve().parents[2]
if not __package__:
    sys.path.insert(0, str(ROOT))

from tools.replay_verify.archive import Archive, NativeReplay, ReplayError
from tools.replay_verify.compare import compare
from tools.replay_verify.ledger import Ledger, pending, write_atomic


PACK_LOCATION = "data/packs/vanilla.json"
OVERLAY_LOCATION = "data/packs/mods/combat_extended.json"
DEFAULT_PACK = ROOT / PACK_LOCATION
DEFAULT_OVERLAY = ROOT / OVERLAY_LOCATION
DEFAULT_BINARY = Path(os.environ.get("RWSIM_BUILD_DIR", ROOT / "build")) / "rw_live_replay"


def _settings(args, archive, previous):
    saved = {} if previous is None else previous["inputs"]
    pack, overlays = args.pack, args.overlay
    default_overlays = [DEFAULT_OVERLAY] if archive.header["ruleset"] == "combat_extended" else []
    # Legacy receipts saved resolved paths but did not identify the default selections.
    if pack is None and "pack" in saved:
        original_pack = Path(saved["pack"])
        if not saved.get("pack_is_default", original_pack.match(PACK_LOCATION)):
            pack = original_pack
    if overlays is None and "overlays" in saved:
        original_overlays = [Path(path) for path in saved["overlays"]]
        legacy_defaults = len(original_overlays) == len(default_overlays) and all(
            path.match(OVERLAY_LOCATION) for path in original_overlays)
        if not saved.get("overlays_are_default", legacy_defaults):
            overlays = original_overlays
    binary = args.native or DEFAULT_BINARY
    lock_stochastic = getattr(args, "lock_stochastic", False)
    if not lock_stochastic and saved.get("lock_stochastic") is True:
        lock_stochastic = True
    return {"native": str(binary.resolve()), "pack": str((pack or DEFAULT_PACK).resolve()),
            "pack_is_default": pack is None,
            "overlays": [str(path.resolve()) for path in (default_overlays if overlays is None else overlays)],
            "overlays_are_default": overlays is None,
            "lock_stochastic": lock_stochastic}


def _run(inputs, archive_path, archive, dump_decisions=None):
    binary, pack, overlays = inputs["native"], inputs["pack"], inputs["overlays"]
    command = [binary, str(archive_path), "--pack", pack]
    for overlay in overlays:
        command.extend(("--overlay", overlay))
    if inputs.get("lock_stochastic"):
        command.append("--lock-stochastic")
    if dump_decisions is not None:
        command.extend(("--dump-decisions", str(dump_decisions)))
    process = subprocess.run(command, capture_output=True, text=True, encoding="utf-8", check=False)
    if process.returncode:
        detail = process.stderr.strip() or process.stdout.strip()
        raise ReplayError(f"native verifier exited {process.returncode}: {detail[-4000:]}")
    with archive_path.open("rb") as stream:
        if hashlib.file_digest(stream, "sha256").hexdigest() != archive.sha256:
            raise ReplayError("retained archive changed during verification")
    return NativeReplay.parse(process.stdout.splitlines())


def _verify(args, path, archive, ledger, previous=None):
    inputs = _settings(args, archive, previous)
    agreements = set()
    positions = None
    result = {"inputs": inputs, "observed_mismatches": 0, "diagnostic_mismatches": 0,
              "measured_values": 0, "deviations": []}
    try:
        native = _run(inputs, path, archive, getattr(args, "dump_decisions", None))
        comparison = compare(archive, native, () if previous is None else pending(previous))
        result.update(
            status=comparison.status,
            observed_mismatches=len(comparison.deviations),
            diagnostic_mismatches=len(comparison.diagnostics),
            live_samples=len(archive.samples),
            matched_samples=comparison.matched_samples,
            measured_values=sum(comparison.compared.values()),
            measured_after_initial=comparison.measured_after_initial,
            measured_fields=dict(comparison.compared),
            coverage="partial" if any(comparison.gaps.values()) or comparison.coverage else "sampled",
            coverage_gaps={key: value for key, value in comparison.gaps.items() if value},
            native_coverage=comparison.coverage,
            stochastic_from_tick=comparison.stochastic_from_tick,
            deviations=comparison.deviations,
            diagnostics=comparison.diagnostics,
        )
        agreements = comparison.agreements
        fields = ("id", "x", "z", "spawned", "dead", "downed")
        positions = {str(tick): [{name: pawn[name] for name in fields if name in pawn} for pawn in row["pawns"]]
                     for tick, row in native.samples.items()}
    except (ValueError, OSError) as error:
        result.update(status="error", error=str(error))
    return ledger.publish(archive, result, agreements, previous, positions)


def _print_verdict(verdict):
    status = verdict["status"]
    problems = pending(verdict)
    coverage = "  partial coverage" if verdict.get("coverage") == "partial" else ""
    print(f"{verdict['case']}  {status}  {verdict['measured_values']:,} measured values  "
          f"{len(problems)} pending differences{coverage}")
    if problems:
        row = min(problems, key=lambda problem: problem["tick"])
        pawn = f" pawn {row['pawn_id']}" if row["pawn_id"] is not None else ""
        print(f"  Tick {row['tick']}{pawn} {row['field']}  live {row['live']!r}  sim {row['sim']!r}")
    if status == "error":
        print(verdict["error"], file=sys.stderr)
        return 2
    return int(status != "observed_equal" or bool(problems))


def _sim_options(parser):
    parser.add_argument("--native", type=Path, help="path to the built rw_live_replay executable")
    parser.add_argument("--pack", type=Path, help="override the vanilla definition pack")
    parser.add_argument("--overlay", type=Path, action="append",
                        help="override the default mod overlays, in load order")
    parser.add_argument("--lock-stochastic", action="store_true",
                        help="verify shot formulas and lock recorded stochastic combat outcomes across the full fight")
    parser.add_argument("--dump-decisions", type=Path,
                        help="write reconstructed observation tensors and recorded live actions to JSONL")


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    verify = commands.add_parser("verify", help="retain an archive and compare a native run with it")
    verify.add_argument("archive", type=Path)
    verify.add_argument("--html", type=Path, help="write a self-contained live/sim diff page")
    _sim_options(verify)
    recheck = commands.add_parser("recheck", help="rerun archived cases and update the active alerts")
    choices = recheck.add_mutually_exclusive_group(required=True)
    choices.add_argument("case", nargs="?")
    choices.add_argument("--all-alerts", action="store_true")
    _sim_options(recheck)
    status = commands.add_parser("status", help="show agreement and pending alerts")
    status.add_argument("--json", action="store_true", help="print the status projection as JSON")
    for subcommand in (verify, recheck, status):
        subcommand.add_argument("--data-dir", type=Path, required=True)

    args = parser.parse_args(argv)
    ledger = Ledger(args.data_dir.resolve())
    try:
        if args.command == "verify":
            archive = Archive.load(args.archive)
            path, current = ledger.retain(archive)
            verdict = current if current is not None else _verify(args, path, archive, ledger)
            if args.html is not None:
                from tools.replay.viewer import render_live_diff
                target = args.html.resolve()
                evidence = {args.archive.resolve(), ledger.checks, ledger.amendments, ledger.deviations,
                            ledger.status_file, ledger.directory / "replay_status.lock"}
                if target in evidence or any(target.is_relative_to(ledger.directory / name)
                                             for name in ("archives", "samples")):
                    raise ReplayError(f"HTML report would overwrite replay evidence at {target}")
                page = render_live_diff(archive, ledger.load_positions(verdict), pending(verdict), verdict["status"])
                write_atomic(target, page.encode("utf-8"))
            return _print_verdict(verdict)
        if args.command == "recheck":
            exit_status = 0
            for previous in ledger.recheck_cases(args.case):
                try:
                    path, archive = ledger.load_retained(previous)
                    verdict = _verify(args, path, archive, ledger, previous)
                    exit_status = max(exit_status, _print_verdict(verdict))
                except (ValueError, OSError) as error:
                    print(f"{previous['case']}  {error}", file=sys.stderr)
                    exit_status = 2
            return exit_status
        snapshot = ledger.status()
        if args.json:
            print(json.dumps(snapshot, indent=2))
        else:
            print(f"{snapshot['total_checks']} checked  {snapshot['passing']} passing  "
                  f"{snapshot['pending_alerts']} pending alerts  {snapshot['total_incomplete']} incomplete  "
                  f"{snapshot['total_errors']} errors")
            for row in snapshot["recent"]:
                coverage = "  partial coverage" if row.get("coverage") == "partial" else ""
                print(f"{row['case']}  {row['status']}  "
                      f"{row.get('pending_deviations', 0)} pending differences{coverage}")
        return 0
    except (ValueError, OSError, KeyError) as error:
        print(f"Replay verification failed: {error}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    raise SystemExit(main())
