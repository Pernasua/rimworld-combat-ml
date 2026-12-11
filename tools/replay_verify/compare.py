"""Compare values with a shared tick, pawn ID, and measurement basis."""

from bisect import bisect_left
from collections import Counter, defaultdict
from dataclasses import dataclass, field
import json
import math
import re


STATIC_PAWN = ("def", "kind")
PHYSICAL_PAWN = ("x", "z", "facing", "moving", "hp", "pain", "downed", "dead", "hediffs", "burning", "spawned")
STRICT_PAWN = ("drafted", "fireAtWill", "job", "jobTargetId", "jobTargetX", "jobTargetZ", "jobDestinationId",
               "jobDestinationX", "jobDestinationZ", "verb", "verbState", "stance", "stanceTicks", "stanceTargetId",
               "stanceTargetX", "stanceTargetZ", "ce", "suppression", "suppressed", "hunkered", "reloading", "ammo",
               "magazine")
TARGET = ("targetId", "targetX", "targetZ")
COLLECTION_FIELDS = {
    "hediffs": ("def", "partIndex", "severity", "ageTicks"),
    "projectiles": ("def", "x", "z", "launcherId", *TARGET),
    "explosions": ("x", "z", "radius", "damage", "damAmount"),
    "fires": ("x", "z", "size"),
    "smoke": ("x", "z", "density"),
    "shields": ("def", "x", "z", "active"),
    "abilityCasts": ("ability", *TARGET, "destinationId", "destinationX", "destinationZ"),
}
EFFECTS = ("explosions", "projectiles", "fires", "smoke", "shields")
CE_FIELDS = {"ce", "suppression", "suppressed", "hunkered", "reloading", "ammo", "magazine"}
FLOAT_FIELDS = {"hp", "pain", "health", "severity", "suppression", "suppressionThreshold", "energy", "size", "radius",
                "shotAimChance", "shotPassCoverChance"}
NULL_UNMEASURED = {"hp", "pain", "x", "z", "facing", "ce", "fireAtWill", "magazine", "ageTicks", "aimMode",
                   "suppression", "suppressionThreshold"}
DAMAGE_FIELDS = ("hp", "pain", "hediffs", "downed", "dead")
STOCHASTIC_PAWN = {*DAMAGE_FIELDS, "burning", "suppression", "suppressed", "hunkered", "crouching", "crouchWalking"}
STOCHASTIC_EFFECTS = {"projectiles", "explosions", "fires", "smoke", "shields"}
INCOMPLETE_GAPS = ("sample", "pawn", "unreconstructed", "unqualified")
SHA256 = re.compile(r"[0-9a-fA-F]{64}\Z")


def key(change):
    return change["tick"], change["pawn_id"], change["field"], change.get("sequence")


def _values_equal(live, sim, field):
    if type(live) is bool or type(sim) is bool:
        return type(live) is type(sim) and live == sim
    if isinstance(live, (int, float)) and isinstance(sim, (int, float)):
        if field.rsplit(".", 1)[-1] in FLOAT_FIELDS or field in ("projectiles.x", "projectiles.z"):
            return math.isclose(live, sim, abs_tol=1e-4, rel_tol=1e-6)
        return live == sim
    if isinstance(live, list) and isinstance(sim, list):
        return len(live) == len(sim) and all(_values_equal(a, b, field) for a, b in zip(live, sim))
    if isinstance(live, dict) and isinstance(sim, dict):
        return live.keys() == sim.keys() and all(_values_equal(live[k], sim[k], f"{field}.{k}") for k in live)
    return type(live) is type(sim) and live == sim


def _normalize_collection(rows, fields):
    # Runtime Thing IDs and lister insertion order differ between the game and the replay.
    normalized = [{name: row.get(name) for name in fields} for row in rows]
    return sorted(normalized, key=lambda row: json.dumps(row, sort_keys=True, allow_nan=False))


def _live_stochastic_tick(archive):
    first_event = next((event["tick"] for event in archive.commands if event["kind"] in {"projectile", "explosion"}
                        or (event["kind"] == "damage" and event.get("damageDealt"))), None)
    previous = {}
    for tick, sample in archive.samples.items():
        if first_event is not None and tick >= first_event:
            return first_event
        effects = sample.get("effects", sample)
        if effects.get("projectiles") or effects.get("explosions"):
            return tick
        for pawn in sample["pawns"]:
            before = previous.get(pawn["id"])
            if pawn.get("stance") == "Stance_Bursting":
                return tick
            if before is not None:
                hp, previous_hp = pawn.get("hp"), before.get("hp")
                if type(hp) in (int, float) and type(previous_hp) in (int, float) and hp < previous_hp - 1e-4:
                    return tick
                if any(pawn.get(f) is True and before.get(f) is False for f in ("dead", "downed")):
                    return tick
            previous[pawn["id"]] = pawn
    return first_event


@dataclass
class Comparison:
    initial_tick: int
    stochastic_from_tick: int | None
    coverage: list
    compared: Counter = field(default_factory=Counter)
    gaps: Counter = field(default_factory=Counter)
    agreements: set = field(default_factory=set)
    deviations: list = field(default_factory=list)
    diagnostics: list = field(default_factory=list)
    matched_samples: int = 0
    measured_after_initial: int = 0
    affected_pawns: dict = field(default_factory=dict)
    exclusions: dict = field(default_factory=dict, init=False)

    def __post_init__(self):
        for issue in self.coverage:
            if "fromTick" in issue and isinstance(issue.get("field"), str):
                name = issue["field"]
                entity = issue.get("pawnId")
                tick = issue["fromTick"]
                self.exclusions[entity, name] = min(self.exclusions.get((entity, name), tick), tick)

    def after_stochastic(self, tick):
        return (self.stochastic_from_tick is not None and tick > self.initial_tick
                and tick >= self.stochastic_from_tick)

    def _excluded(self, tick, pawn_id, field_name):
        root = field_name.split(".", 1)[0]
        names = {"*", field_name, root}
        if root not in STATIC_PAWN:
            names.add("commands")
        if root in {"x", "z", "moving"}:
            names.add("position")
        return any(self.exclusions.get((entity, name), math.inf) <= tick
                   for entity in {pawn_id, None} for name in names)

    def _stochastic_field(self, tick, pawn_id, name):
        if pawn_id is None:
            return name in STOCHASTIC_EFFECTS
        last = name.rsplit(".", 1)[-1]
        affected = tick >= self.affected_pawns.get(pawn_id, math.inf)
        return last in STOCHASTIC_PAWN or (affected and name not in STATIC_PAWN)

    def note_stochastic_inputs(self, tick, pawns):
        if not self.after_stochastic(tick):
            return
        for live, sim in pawns:
            if _damage_differed(live, sim):
                self.affected_pawns.setdefault(live["id"], tick)
        # A job or stance aimed at a pawn with a divergent combat state can now receive different inputs.
        affected = set(self.affected_pawns)
        for live, sim in pawns:
            targets = (row.get(field) for row in (live, sim) for field in ("jobTargetId", "stanceTargetId"))
            if affected.intersection(targets):
                self.affected_pawns.setdefault(live["id"], tick)

    def compare_value(self, tick, pawn_id, field_name, classifier, live, sim, sequence=None):
        if self._excluded(tick, pawn_id, field_name):
            self.gaps["unqualified"] += 1
            return
        if (live is None or sim is None) and field_name.rsplit(".", 1)[-1] in NULL_UNMEASURED:
            if live is not None or sim is not None:
                self.gaps[field_name] += 1
            return
        if isinstance(live, list) and isinstance(sim, list) and field_name in COLLECTION_FIELDS:
            fields = COLLECTION_FIELDS[field_name]
            if not all(isinstance(row, dict) for row in (*live, *sim)):
                self.gaps[field_name] += 1
                return
            live, sim = _normalize_collection(live, fields), _normalize_collection(sim, fields)
        if isinstance(live, dict) and isinstance(sim, dict):
            for member, value in live.items():
                child = f"{field_name}.{member}"
                if member in sim:
                    self.compare_value(tick, pawn_id, child, classifier, value, sim[member], sequence)
                else:
                    self.gaps[child] += 1
            return
        difference = {
            "tick": tick, "pawn_id": pawn_id, "field": field_name,
            "comparator": classifier, "live": live, "sim": sim,
        }
        if sequence is not None:
            difference["sequence"] = sequence
        equal = _values_equal(live, sim, field_name)
        if classifier == "visual":
            self.gaps["visual_frame_cadence"] += 1
            if not equal:
                self.diagnostics.append({**difference, "reason": "render frame cadence not recorded"})
            return
        if self.after_stochastic(tick) and self._stochastic_field(tick, pawn_id, field_name):
            if not equal:
                self.diagnostics.append({**difference, "reason": "after stochastic combat"})
            self.gaps["after_stochastic_combat"] += 1
            return
        self.compared[field_name] += 1
        self.measured_after_initial += int(tick > self.initial_tick)
        if equal:
            self.agreements.add(key(difference))
        else:
            self.deviations.append(difference)

    def compare_fields(self, tick, pawn_id, names, classifier, live, sim, *, projected_facing=False):
        for name in names:
            if name in live and name in sim:
                basis = "visual" if name == "facing" and projected_facing else classifier
                self.compare_value(tick, pawn_id, name, basis, live[name], sim[name])
            elif name in live:
                self.gaps[name] += 1

    @property
    def status(self):
        if self.deviations:
            return "mismatch"
        if not self.measured_after_initial or any(self.gaps[name] for name in INCOMPLETE_GAPS):
            return "incomplete"
        return "observed_equal"


def _decisions(archive):
    decisions = defaultdict(list)
    for command in archive.commands:
        if (command["kind"] == "observation" and command.get("observationChecksum")
                and command["tick"] <= archive.outcome["tick"]):
            decisions[command["tick"]].append(command)
    return decisions


def _compare_decisions(comparison, tick, header, live, simulated, native_fingerprint):
    sim_by_source = {(d["pawnId"], d["sequence"]): d for d in simulated}
    for decision in live:
        pawn_id, sequence = decision["pawnId"], decision["sequence"]
        sim = sim_by_source.get((pawn_id, sequence), {})
        checksum = decision["observationChecksum"]
        sim_checksum = sim.get("observationChecksum", "")
        schema = decision.get("observationSchema", header.get("observationSchema"))
        fingerprint = decision.get("observationFingerprint", header.get("observationFingerprint"))
        if (not schema or sim.get("observationSchema") != schema
                or (fingerprint and (sim_fingerprint := sim.get("observationFingerprint", native_fingerprint))
                    and sim_fingerprint != fingerprint)
                or not isinstance(checksum, str) or not SHA256.fullmatch(checksum)
                or not isinstance(sim_checksum, str) or not SHA256.fullmatch(sim_checksum)):
            comparison.gaps["observationChecksum"] += 1
            continue
        # When live captured lossless sparse float features alongside exact mask digests,
        # verify token_mask and action_mask bit-for-bit and all float32 features within 1e-5
        # (properly separating real feature bugs from 1-ULP cross-platform libm powf/atan2f).
        live_fam = decision.get("familyChecksums")
        sim_fam = sim.get("familyChecksums")
        if ("observationMaxAbsDiff" in sim and isinstance(live_fam, dict) and isinstance(sim_fam, dict)
                and "token_mask" in live_fam and "action_mask" in live_fam
                and "token_mask" in sim_fam and "action_mask" in sim_fam):
            comparison.compare_value(tick, pawn_id, "observationTokenMask", "strict",
                                     str(live_fam["token_mask"]).lower(), str(sim_fam["token_mask"]).lower(), sequence)
            comparison.compare_value(tick, pawn_id, "observationActionMask", "strict",
                                     str(live_fam["action_mask"]).lower(), str(sim_fam["action_mask"]).lower(), sequence)
            max_diff = sim["observationMaxAbsDiff"]
            over_tol = sim.get("observationOverTolCount", 0)
            before = len(comparison.deviations)
            comparison.compare_value(tick, pawn_id, "observationFeatures", "strict",
                                     0, int(over_tol), sequence)
            if len(comparison.deviations) > before:
                comparison.deviations[-1]["maxAbsDiff"] = max_diff
                if "observationWorstDiff" in sim:
                    comparison.deviations[-1]["worstDiff"] = sim["observationWorstDiff"]
                diff_fams = [k for k in sorted(set(live_fam) | set(sim_fam))
                             if str(live_fam.get(k, "")).lower() != str(sim_fam.get(k, "")).lower()]
                comparison.deviations[-1]["divergingFamilies"] = diff_fams
            continue
        before = len(comparison.deviations)
        comparison.compare_value(tick, pawn_id, "observationChecksum", "strict", checksum.lower(),
                                 sim_checksum.lower(), sequence)
        if len(comparison.deviations) > before:
            if isinstance(live_fam, dict) and isinstance(sim_fam, dict):
                diff_fams = [k for k in sorted(set(live_fam) | set(sim_fam))
                             if str(live_fam.get(k, "")).lower() != str(sim_fam.get(k, "")).lower()]
                comparison.deviations[-1]["divergingFamilies"] = diff_fams


def _damage_differed(live, sim):
    if any(live.get(f) is not None and sim.get(f) is not None and not _values_equal(live[f], sim[f], f)
           for f in DAMAGE_FIELDS if f != "hediffs"):
        return True
    live_ce, sim_ce = live.get("ce") or {}, sim.get("ce") or {}
    return any(live_ce.get(f) != sim_ce.get(f) for f in ("suppressed", "hunkered") if f in live_ce and f in sim_ce)


def _compare_buildings(comparison, tick, live, sim):
    by_id = {building["id"]: building for building in sim}
    for building in live:
        identity = building["id"]
        if identity not in by_id:
            comparison.gaps["building"] += 1
            continue
        for name in ("def", "x", "z", "hp", "rotation", "open", "powerOn"):
            value = building.get(name)
            if value is not None and name in by_id[identity]:
                comparison.compare_value(tick, None, f"building[{identity}].{name}", "physical", value,
                                         by_id[identity][name])


def _compare_casts(comparison, archive, native, prior_deviations):
    observed = defaultdict(list)
    simulated = defaultdict(list)
    native_ticks = list(native.samples)
    for sample in native.samples.values():
        if "abilityCasts" not in sample:
            continue
        for cast in sample["abilityCasts"]:
            simulated[cast["tick"], cast["pawnId"]].append(cast)
    for cast in archive.commands:
        if cast["kind"] == "abilityCast":
            observed[cast["tick"], cast["pawnId"]].append(cast)
    previous = {(row["tick"], row["pawn_id"]) for row in prior_deviations if row["field"] == "abilityCasts"}
    for tick, pawn_id in sorted(observed.keys() | simulated.keys() | previous):
        index = bisect_left(native_ticks, tick)
        if (tick <= comparison.initial_tick or index == len(native_ticks)
                or "abilityCasts" not in native.samples[native_ticks[index]]):
            comparison.gaps["abilityCasts"] += len(observed[tick, pawn_id])
            continue
        comparison.compare_value(tick, pawn_id, "abilityCasts", "strict", observed[tick, pawn_id],
                                 simulated[tick, pawn_id])


def _compare_shot_checks(comparison, native):
    for sample in native.samples.values():
        for check in sample.get("shotChecks", ()):
            tick = check["tick"]
            pawn_id = check.get("pawnId")
            sequence = check.get("sequence")
            if "liveAimChance" in check and "simAimChance" in check:
                comparison.compare_value(tick, pawn_id, "shotAimChance", "strict",
                                         check["liveAimChance"], check["simAimChance"], sequence)
            if "livePassCoverChance" in check and "simPassCoverChance" in check:
                comparison.compare_value(tick, pawn_id, "shotPassCoverChance", "strict",
                                         check["livePassCoverChance"], check["simPassCoverChance"], sequence)


def compare(archive, native, prior_deviations=()):
    first_tick = archive.initial["tick"]
    if native.stochastic_locked:
        stochastic_boundary = None
    else:
        boundaries = [tick for tick in (_live_stochastic_tick(archive), native.stochastic_from) if tick is not None]
        stochastic_boundary = min(boundaries, default=None)
    comparison = Comparison(first_tick, stochastic_boundary, native.coverage)
    comparison.gaps["unreconstructed"] = sum(
        issue.get("field") in ("*", "commands", "position") and issue.get("fromTick", 0) <= archive.outcome["tick"]
        for issue in native.coverage)
    strict = STRICT_PAWN if archive.header["ruleset"] == "combat_extended" else tuple(
        name for name in STRICT_PAWN if name not in CE_FIELDS)
    decisions = _decisions(archive)
    for tick in sorted(archive.samples.keys() | decisions.keys()):
        live = archive.samples.get(tick)
        simulated = native.samples.get(tick)
        if simulated is None:
            comparison.gaps["sample"] += int(live is not None)
            comparison.gaps["observationChecksum"] += len(decisions[tick])
            continue
        if live is not None:
            comparison.matched_samples += 1
            sim_pawns = {pawn["id"]: pawn for pawn in simulated["pawns"]}
            paired_pawns = [(pawn, sim_pawns[pawn["id"]]) for pawn in live["pawns"] if pawn["id"] in sim_pawns]
            comparison.gaps["pawn"] += len(live["pawns"]) - len(paired_pawns)
            comparison.note_stochastic_inputs(tick, paired_pawns)
            for pawn, sim_pawn in paired_pawns:
                pawn_id = pawn["id"]
                comparison.compare_fields(tick, pawn_id, STATIC_PAWN, "strict", pawn, sim_pawn)
                comparison.compare_fields(tick, pawn_id, PHYSICAL_PAWN, "physical", pawn, sim_pawn,
                                          projected_facing=simulated.get("facingProjected") is True)
                comparison.compare_fields(tick, pawn_id, strict, "strict", pawn, sim_pawn)
            if tick == first_tick:
                initial_effects = live.get("effects", {})
                comparison.compare_fields(tick, None, EFFECTS, "physical", initial_effects, simulated)
                _compare_buildings(comparison, tick, live["map"].get("buildings", []), simulated.get("buildings", []))
            else:
                comparison.compare_fields(tick, None, EFFECTS, "physical", live, simulated)
        _compare_decisions(comparison, tick, archive.header, decisions[tick], simulated.get("decisions", []),
                           native.observation_fingerprint)
    _compare_casts(comparison, archive, native, prior_deviations)
    if native.stochastic_locked:
        _compare_shot_checks(comparison, native)
    comparison.deviations.sort(key=lambda row: row["tick"])
    return comparison
