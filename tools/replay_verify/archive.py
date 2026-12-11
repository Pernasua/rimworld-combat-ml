"""Read finalized SCA captures and the native verifier's sampled JSONL."""

from dataclasses import dataclass
import hashlib
import json
import math
from pathlib import Path


FORMAT = "sca-live-combat"
RULESETS = {"vanilla", "combat_extended"}
EVIDENCE_KINDS = {"projectile", "projectileImpact", "damage", "buildingDamage", "heal", "explosion", "abilityCast", "verbCast", "turretLock"}


class ReplayError(ValueError):
    """A capture or verifier output cannot be compared."""


def _unique_members(pairs):
    result = {}
    for key, value in pairs:
        if key in result:
            raise ReplayError(f"duplicate JSON member {key!r}")
        result[key] = value
    return result


def _invalid_constant(value):
    raise ReplayError(f"invalid JSON number {value}")


def _finite(value):
    number = float(value)
    if not math.isfinite(number):
        _invalid_constant(value)
    return number


def decode(data):
    return json.loads(data, object_pairs_hook=_unique_members, parse_constant=_invalid_constant, parse_float=_finite)


def _object(value, where):
    if not isinstance(value, dict):
        raise ReplayError(f"{where} must be an object")
    return value


def _array(value, where):
    if not isinstance(value, list):
        raise ReplayError(f"{where} must be a list")
    return value


def integer(value, where):
    if type(value) is not int or value < 0:
        raise ReplayError(f"{where} must be a nonnegative integer")
    return value


def _identified(rows, key, where):
    identified = set()
    for item in _array(rows, where):
        item = _object(item, where)
        identity = integer(item.get(key), f"{where}.{key}")
        if identity in identified:
            raise ReplayError(f"{where} contains a duplicate {where.rsplit('.', 1)[-1].rstrip('s')} ({identity})")
        identified.add(identity)
    return rows


def _sample(row, where):
    row = _object(row, where)
    tick = integer(row.get("tick"), f"{where}.tick")
    _identified(row.get("pawns"), "id", f"{where}.pawns")
    return tick


@dataclass(frozen=True)
class Archive:
    content: bytes
    sha256: str
    case: str
    header: dict
    initial: dict
    commands: list
    samples: dict
    outcome: dict

    @classmethod
    def load(cls, path: Path):
        content = path.read_bytes()
        try:
            root = _object(decode(content), "archive")
            header = _object(root.get("header"), "header")
            if header.get("format") != FORMAT or type(header.get("version")) is not int or header["version"] != 1:
                raise ReplayError(f"expected {FORMAT} version 1")
            if not isinstance(header.get("ruleset"), str) or header["ruleset"] not in RULESETS:
                raise ReplayError("header.ruleset must be vanilla or combat_extended")
            sha256 = hashlib.sha256(content).hexdigest()
            case = header.get("case", sha256[:20])
            if not isinstance(case, str) or not case.strip() or not case.isprintable():
                raise ReplayError("header.case must be a nonempty printable identifier")

            initial = _object(root.get("initial"), "initial")
            first_tick = _sample(initial, "initial")
            geom = _object(initial.get("map"), "initial.map")
            for dimension in ("width", "height"):
                if integer(geom.get(dimension), f"initial.map.{dimension}") == 0:
                    raise ReplayError(f"initial.map.{dimension} must be positive")
            if "buildings" in geom:
                _identified(geom["buildings"], "id", "initial.map.buildings")
            if "effects" in initial:
                _object(initial["effects"], "initial.effects")
            outcome = _object(root.get("outcome"), "outcome")
            end_tick = integer(outcome.get("tick"), "outcome.tick")
            if end_tick < first_tick or not isinstance(outcome.get("reason"), str) or not outcome["reason"]:
                raise ReplayError("archive has no valid finalized outcome")

            commands = _identified(root.get("commands"), "sequence", "commands")
            previous = (first_tick, -1)
            for command in commands:
                tick = integer(command.get("tick"), "command.tick")
                command_key = (tick, command["sequence"])
                if command_key <= previous or tick > end_tick + 1:
                    raise ReplayError(f"command out of sequence or outside the capture at tick {tick}")
                kind = command.get("kind")
                if not isinstance(kind, str):
                    raise ReplayError("command.kind must be a string")
                if kind in {"mapConditions", "buildingPower"}:
                    if command.get("timing") != "between_ticks" or command.get("pawnId") is not None:
                        raise ReplayError(f"{kind} must be a map input between ticks")
                    if kind == "buildingPower":
                        integer(command.get("actorId"), "buildingPower.actorId")
                        if type(command.get("powerOn")) is not bool:
                            raise ReplayError("buildingPower.powerOn must be a boolean")
                elif command.get("pawnId") is not None or kind not in EVIDENCE_KINDS - {"abilityCast", "damage"}:
                    integer(command.get("pawnId"), "command.pawnId")
                previous = command_key

            samples = {first_tick: initial}
            previous = first_tick - 1
            for row in _array(root.get("observations"), "observations"):
                tick = _sample(row, "observation")
                if tick <= previous or not first_tick <= tick <= end_tick:
                    raise ReplayError(f"duplicate, out-of-order, or out-of-range observation at tick {tick}")
                # The initial snapshot is before commands. A periodic row at the same tick may be after them.
                samples.setdefault(tick, row)
                previous = tick
            return cls(content, sha256, case, header, initial, commands, samples, outcome)
        except (ValueError, TypeError) as error:
            raise ReplayError(f"{path}: {error}") from error


@dataclass
class NativeReplay:
    samples: dict
    coverage: list
    stochastic_from: int | None
    observation_fingerprint: str | None
    stochastic_locked: bool = False

    @classmethod
    def parse(cls, stream):
        samples, issues, stochastic, fingerprint, locked = {}, [], None, None, False
        for line_no, line in enumerate(stream, 1):
            try:
                row = _object(decode(line), "native row")
                if row.get("type") == "sample":
                    tick = _sample(row, "native sample")
                    if samples and tick <= next(reversed(samples)):
                        raise ReplayError(f"duplicate or out-of-order native sample at tick {tick}")
                    for decision in _identified(row.get("decisions", []), "sequence", "native decisions"):
                        integer(decision.get("pawnId"), "native decision.pawnId")
                    if "buildings" in row:
                        _identified(row["buildings"], "id", "native buildings")
                    if "abilityCasts" in row:
                        for cast in _array(row["abilityCasts"], "native ability casts"):
                            cast = _object(cast, "native ability cast")
                            integer(cast.get("tick"), "native ability cast.tick")
                            integer(cast.get("pawnId"), "native ability cast.pawnId")
                    samples[tick] = row
                elif row.get("type") == "coverage":
                    for issue in _array(row.get("issues", []), "coverage.issues"):
                        issue = _object(issue, "coverage issue")
                        if "fromTick" in issue:
                            integer(issue["fromTick"], "coverage issue.fromTick")
                        if "pawnId" in issue:
                            integer(issue["pawnId"], "coverage issue.pawnId")
                        issues.append(issue)
                    if row.get("stochasticLocked") is True:
                        locked = True
                    if "stochasticFromTick" in row:
                        tick = integer(row["stochasticFromTick"], "coverage.stochasticFromTick")
                        stochastic = tick if stochastic is None else min(stochastic, tick)
                    if row.get("observationFingerprint"):
                        fingerprint = row["observationFingerprint"]
                else:
                    raise ReplayError(f"unknown native record type {row.get('type')!r}")
            except ValueError as error:
                raise ReplayError(f"native JSONL line {line_no}: {error}") from error
        return cls(samples, issues, stochastic, fingerprint, locked)
