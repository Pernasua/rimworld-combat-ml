"""Retain the source archive and project the latest results from two locked journals."""

from collections import Counter
from contextlib import contextmanager
from datetime import datetime, timezone
import fcntl
import hashlib
import json
import os
from pathlib import Path
import re
import tempfile

from tools.replay_verify.archive import Archive, ReplayError, decode
from tools.replay_verify.compare import key


def _json(row):
    return json.dumps(row, sort_keys=True, separators=(",", ":"), allow_nan=False)


def _identity(row):
    return hashlib.sha256(_json(row).encode()).hexdigest()


def _timestamp():
    return datetime.now(timezone.utc).isoformat()


def write_atomic(path, content):
    path.parent.mkdir(parents=True, exist_ok=True, mode=0o700)
    with tempfile.NamedTemporaryFile(dir=path.parent, delete=False) as stream:
        staged = Path(stream.name)
        try:
            stream.write(content)
            stream.flush()
            os.fsync(stream.fileno())
            os.replace(staged, path)
        finally:
            staged.unlink(missing_ok=True)


def _append(path, row):
    with path.open("ab") as stream:
        stream.write((_json(row) + "\n").encode())
        stream.flush()
        os.fsync(stream.fileno())


def _read_journal(path):
    if not path.exists():
        return []
    entries = []
    with path.open("r+b") as stream:
        while line := stream.readline():
            try:
                entry = decode(line)
                if not isinstance(entry, dict):
                    raise ReplayError("journal row must be an object")
            except (ValueError, UnicodeError) as error:
                if line.endswith(b"\n"):
                    raise ReplayError(f"{path.name} row {len(entries) + 1}: {error}") from error
                stream.truncate(stream.tell() - len(line))
                break
            if not line.endswith(b"\n"):
                stream.write(b"\n")
            entries.append(entry)
    return entries


def pending(verdict):
    return verdict["deviations"] + verdict["unresolved_deviations"]


def _summary(verdict):
    fields = ("case", "archive_sha256", "status", "measured_values", "observed_mismatches", "diagnostic_mismatches",
              "coverage", "timestamp", "error")
    result = {field: verdict[field] for field in fields if field in verdict}
    problems = pending(verdict)
    if problems:
        result["first_divergence"] = min(problems, key=lambda row: row["tick"])
        result["pending_deviations"] = len(problems)
    return result


class Ledger:
    def __init__(self, directory):
        self.directory = directory
        self.checks = directory / "replay_checks.jsonl"
        self.amendments = directory / "replay_amendments.jsonl"
        self.deviations = directory / "replay_deviations.jsonl"
        self.status_file = directory / "replay_latest_status.json"

    @contextmanager
    def _locked(self):
        self.directory.mkdir(parents=True, exist_ok=True, mode=0o700)
        with (self.directory / "replay_status.lock").open("a+b") as lock:
            fcntl.flock(lock, fcntl.LOCK_EX)
            yield

    def _read(self):
        originals = _read_journal(self.checks)
        checks = {row["case"]: row for row in originals}
        if len(checks) != len(originals):
            raise ReplayError("replay_checks.jsonl contains duplicate cases")
        amendments = _read_journal(self.amendments)
        for amendment in amendments:
            case = amendment["case"]
            previous = checks.get(case)
            verdict = amendment["verdict"]
            if (previous is None or verdict["case"] != case
                    or verdict["archive_sha256"] != previous["archive_sha256"]
                    or amendment["previous_verdict_sha256"] != _identity(previous)
                    or amendment["verdict_sha256"] != _identity(verdict)):
                raise ReplayError(f"broken amendment history for {case}")
            checks[case] = verdict
        return originals, checks, amendments

    def _project(self, originals, checks, amendments):
        for path in (self.checks, self.amendments):
            path.touch(exist_ok=True)
        history = [*originals, *(entry["verdict"] for entry in amendments)]
        lines = []
        for verdict in history:
            if verdict["deviations"]:
                identity = {"case": verdict["case"], "archive_sha256": verdict["archive_sha256"],
                            "verdict_sha256": _identity(verdict)}
                lines.extend(_json({**identity, **difference}) + "\n" for difference in verdict["deviations"])
        write_atomic(self.deviations, "".join(lines).encode())

        counts = Counter(row["status"] for row in checks.values())
        alerts = [row["case"] for row in checks.values() if pending(row)]
        status = {
            "format": "rimworld-replay-status-1",
            "total_checks": len(checks),
            "passing": sum(row["status"] == "observed_equal" and not pending(row) for row in checks.values()),
            "pending_alerts": len(alerts),
            "pending_cases": alerts,
            "total_incomplete": counts["incomplete"],
            "total_errors": counts["error"],
            "recheck_revision": len(amendments),
            "recent": [_summary(row) for row in sorted(checks.values(), key=lambda v: v["timestamp"])[-20:]],
        }
        write_atomic(self.status_file, (json.dumps(status, indent=2, allow_nan=False) + "\n").encode())
        return status

    def status(self):
        with self._locked():
            return self._project(*self._read())

    def archive_path(self, digest):
        if not isinstance(digest, str) or not re.fullmatch(r"[0-9a-f]{64}", digest):
            raise ReplayError("invalid archived recording SHA-256")
        return self.directory / "archives" / f"{digest}.json"

    def retain(self, archive):
        with self._locked():
            originals, checks, amendments = self._read()
            current = checks.get(archive.case)
            if current is not None and current["archive_sha256"] != archive.sha256:
                raise ReplayError(f"case {archive.case!r} already refers to a different archive")
            path = self.archive_path(archive.sha256)
            if path.exists():
                if path.read_bytes() != archive.content:
                    raise ReplayError(f"retained archive SHA-256 mismatch for {archive.case!r}")
            else:
                write_atomic(path, archive.content)
            if current is not None:
                self._project(originals, checks, amendments)
            return path, current

    def publish(self, archive, result, agreements, previous=None, positions=None):
        with self._locked():
            originals, checks, amendments = self._read()
            current = checks.get(archive.case)
            if current is not None and current["archive_sha256"] != archive.sha256:
                raise ReplayError(f"case {archive.case!r} already refers to a different archive")
            if previous is None and current is not None:
                self._project(originals, checks, amendments)
                return current
            if previous != current:
                raise ReplayError(f"a newer replay result exists for {archive.case!r}")

            seen = agreements | {key(row) for row in result["deviations"]}
            unresolved = [] if previous is None else [row for row in pending(previous) if key(row) not in seen]
            verdict = {
                "case": archive.case, "archive_sha256": archive.sha256, "timestamp": _timestamp(),
                "ruleset": archive.header["ruleset"], "rimworld_version": archive.header.get("rimWorldVersion"),
                "outcome": archive.outcome, "unresolved_deviations": unresolved, **result,
            }
            if positions is not None:
                content = _json(positions).encode()
                digest = hashlib.sha256(content).hexdigest()
                write_atomic(self.directory / "samples" / f"{digest}.json", content)
                verdict["samples_sha256"] = digest
            if previous is None:
                _append(self.checks, verdict)
                originals.append(verdict)
            else:
                amendment = {
                    "case": archive.case, "previous_verdict_sha256": _identity(previous),
                    "verdict_sha256": _identity(verdict), "verdict": verdict,
                }
                _append(self.amendments, amendment)
                amendments.append(amendment)
            checks[archive.case] = verdict
            self._project(originals, checks, amendments)
            return verdict

    def recheck_cases(self, case):
        with self._locked():
            _, checks, _ = self._read()
            if case is None:
                return [row for row in checks.values() if pending(row)]
            if case not in checks:
                raise ReplayError(f"no archived replay case {case!r}")
            return [checks[case]]

    def load_retained(self, verdict):
        path = self.archive_path(verdict["archive_sha256"])
        archive = Archive.load(path)
        if archive.case != verdict["case"] or archive.sha256 != verdict["archive_sha256"]:
            raise ReplayError(f"retained archive SHA-256 or case mismatch for {verdict['case']!r}")
        return path, archive

    def load_positions(self, verdict):
        digest = verdict.get("samples_sha256")
        if digest is None:
            return {}
        if not isinstance(digest, str) or not re.fullmatch(r"[0-9a-f]{64}", digest):
            raise ReplayError("invalid native sample SHA-256")
        content = (self.directory / "samples" / f"{digest}.json").read_bytes()
        if hashlib.sha256(content).hexdigest() != digest:
            raise ReplayError(f"native sample SHA-256 mismatch for {verdict['case']!r}")
        return decode(content)
