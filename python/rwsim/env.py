"""The training environment through librwsim_c (sim/env/capi/rwsim_c.h).

The library is found through RWSIM_LIB (a path to the file), else in
RWSIM_BUILD_DIR, else in the repository's build/ directory; the data
directory (the packs and the scenarios) through RWSIM_DATA_DIR, else the
repository's data/. An Env runs on the pack set its config names (its
ruleset and mod_packs, docs/formats.md): the vanilla pack with those overlay
packs, loaded once per data directory and overlay list.

An Env owns its observation buffers as NumPy arrays; reset and step write
into them and return them as they are (no copy), so they hold the latest
decisions until the next call. Reward events, decisions and the other
per-step records are copied into NumPy arrays of their own.
"""

from __future__ import annotations

import ctypes
import json
import os
from dataclasses import dataclass
from pathlib import Path
from typing import Any, Iterable, Sequence

import numpy as np

REPO = Path(__file__).resolve().parents[2]

ABI_VERSION = 3

# Status codes (rwsim_status).
OK = 0
ERROR_ARGUMENT = 1
ERROR_STATE = 2
ERROR_BUFFER = 3
ERROR_IO = 4
ERROR_INTERNAL = 5
STATUS_NAMES = {OK: "ok", ERROR_ARGUMENT: "argument", ERROR_STATE: "state", ERROR_BUFFER: "buffer",
                ERROR_IO: "io", ERROR_INTERNAL: "internal"}

# Episode states, end reasons and team results (env/outcome.hpp).
RUNNING, TERMINATED, TRUNCATED = 0, 1, 2
END_NONE, END_ELIMINATION, END_COLONY_DAMAGE, END_TIMEOUT, END_TRUNCATED = 0, 1, 2, 3, 4
UNDECIDED, WIN, LOSS = 0, 1, 2

# Action kinds (env/mask.hpp).
CONTINUE, IDLE, MOVE, ATTACK, USE_ABILITY = 0, 1, 2, 3, 4

# Reward components (env/reward.hpp), in code order.
REWARD_COMPONENTS = (
    "outcome", "teammate_downed", "teammate_died", "vip_downed", "vip_died", "damage_dealt", "damage_taken",
    "enemy_downed", "enemy_killed", "colony_structure_damaged", "colony_structure_destroyed",
    "fire_ignited_on_colony", "commitment_switch",
)
OUTCOME, TEAMMATE_DOWNED, TEAMMATE_DIED, VIP_DOWNED, VIP_DIED, DAMAGE_DEALT, DAMAGE_TAKEN = range(7)
ENEMY_DOWNED, ENEMY_KILLED, COLONY_STRUCTURE_DAMAGED, COLONY_STRUCTURE_DESTROYED = range(7, 11)
FIRE_IGNITED_ON_COLONY, COMMITMENT_SWITCH = 11, 12

# Decision events (env/decision.hpp), in code order.
DECISION_EVENTS = (
    "arrived", "path_failed", "intent_failed", "burst_ended", "hit", "target_down", "enemy_entered", "enemy_left",
    "plan_changed", "effect_changed", "melee_threat", "hazard", "got_up", "ability_ready",
    "turret_fired", "turret_reloading", "turret_threat", "turret_damaged", "turret_lost", "gear_done",
)

# rwsim_reward_event, 36 bytes.
REWARD_EVENT_DTYPE = np.dtype([
    ("tick", "<i4"), ("pawn", "<i4"), ("component", "<i4"), ("value", "<f4"), ("subject", "<i4"),
    ("tags", "<u4"), ("subject_value", "<f4"), ("permanent_harm", "<f4"), ("bleed_rate", "<f4"),
])
DECISION_DTYPE = np.dtype([("pawn", "<i4"), ("team", "<i4"), ("slot", "<i4")])
DECISION_EVENT_DTYPE = np.dtype([("tick", "<i4"), ("pawn", "<i4"), ("event", "<i4")])


class RwsimError(RuntimeError):
    """A librwsim_c call failed; status is its rwsim_status."""

    def __init__(self, status: int, message: str):
        super().__init__(f"{STATUS_NAMES.get(status, status)}: {message}")
        self.status = status


class _Action(ctypes.Structure):
    _fields_ = [("kind", ctypes.c_int32), ("arg1", ctypes.c_int32), ("arg2", ctypes.c_int32), ("arg3", ctypes.c_int32)]


class _Buffers(ctypes.Structure):
    _fields_ = [
        ("features", ctypes.POINTER(ctypes.c_float)), ("features_count", ctypes.c_size_t),
        ("token_mask", ctypes.POINTER(ctypes.c_uint8)), ("token_mask_count", ctypes.c_size_t),
        ("action_mask", ctypes.POINTER(ctypes.c_uint8)), ("action_mask_count", ctypes.c_size_t),
    ]


class _Sizes(ctypes.Structure):
    _fields_ = [(name, ctypes.c_int32) for name in (
        "feature_size", "token_mask_size", "action_mask_size", "max_decisions", "team_count", "participant_count")]


class _StepResult(ctypes.Structure):
    _fields_ = [
        ("tick", ctypes.c_int32), ("ticks_run", ctypes.c_int32), ("state", ctypes.c_int32),
        ("end_reason", ctypes.c_int32), ("end_tick", ctypes.c_int32),
        ("team_count", ctypes.c_int32), ("team_results", ctypes.c_void_p),
        ("decision_count", ctypes.c_int32), ("decisions", ctypes.c_void_p),
        ("reward_count", ctypes.c_int32), ("rewards", ctypes.c_void_p),
        ("inactive_count", ctypes.c_int32), ("became_inactive", ctypes.c_void_p),
        ("active_count", ctypes.c_int32), ("became_active", ctypes.c_void_p),
        ("decision_event_count", ctypes.c_int32), ("decision_events", ctypes.c_void_p),
    ]


def library_path() -> Path:
    """Where librwsim_c is: RWSIM_LIB, else RWSIM_BUILD_DIR, else the repository's build/."""
    explicit = os.environ.get("RWSIM_LIB")
    if explicit:
        return Path(explicit)
    directories = [Path(os.environ["RWSIM_BUILD_DIR"])] if os.environ.get("RWSIM_BUILD_DIR") else []
    directories.append(REPO / "build")
    names = ("librwsim_c.dylib", "librwsim_c.so", "rwsim_c.dll")
    for directory in directories:
        for name in names:
            if (directory / name).is_file():
                return directory / name
    raise RwsimError(ERROR_IO, "librwsim_c not found in " + ", ".join(str(d) for d in directories) +
                     ": build it (scripts/check.sh) or set RWSIM_LIB")


def data_dir() -> Path:
    """The data directory: RWSIM_DATA_DIR, else the repository's data/."""
    return Path(os.environ.get("RWSIM_DATA_DIR") or REPO / "data")


_LIB: ctypes.CDLL | None = None


def _declare(lib: ctypes.CDLL) -> None:
    c_int32, c_size_t, c_char_p, c_void_p = ctypes.c_int32, ctypes.c_size_t, ctypes.c_char_p, ctypes.c_void_p
    out_str = ctypes.POINTER(ctypes.c_char_p)
    out_len = ctypes.POINTER(c_size_t)
    signatures = {
        "rwsim_abi_version": (ctypes.c_uint32, []),
        "rwsim_schema_json": (c_int32, [out_str, out_len]),
        "rwsim_pack_load": (c_int32, [c_char_p, ctypes.POINTER(c_void_p), c_char_p, c_size_t]),
        "rwsim_pack_load_with_mods": (c_int32, [c_char_p, ctypes.POINTER(c_char_p), c_int32, ctypes.POINTER(c_void_p),
                                                c_char_p, c_size_t]),
        "rwsim_pack_free": (None, [c_void_p]),
        "rwsim_env_create": (c_int32, [c_void_p, c_char_p, ctypes.POINTER(c_void_p), c_char_p, c_size_t]),
        "rwsim_env_destroy": (None, [c_void_p]),
        "rwsim_env_last_error": (c_char_p, [c_void_p]),
        "rwsim_env_schema_json": (c_int32, [c_void_p, out_str, out_len]),
        "rwsim_env_sizes": (c_int32, [c_void_p, ctypes.POINTER(_Sizes)]),
        "rwsim_env_config_json": (c_int32, [c_void_p, out_str, out_len]),
        "rwsim_env_episode_json": (c_int32, [c_void_p, out_str, out_len]),
        "rwsim_env_reset": (c_int32, [c_void_p, c_int32, ctypes.c_uint64, ctypes.POINTER(_Buffers),
                                      ctypes.POINTER(_StepResult)]),
        "rwsim_env_step": (c_int32, [c_void_p, ctypes.POINTER(_Action), c_int32, c_int32, ctypes.POINTER(_Buffers),
                                     ctypes.POINTER(_StepResult)]),
        "rwsim_env_observe": (c_int32, [c_void_p, c_int32, ctypes.POINTER(_Buffers)]),
        "rwsim_step_batch": (c_int32, [ctypes.POINTER(c_void_p), c_int32, ctypes.POINTER(_Action),
                                       ctypes.POINTER(c_int32), c_int32, ctypes.POINTER(_Buffers),
                                       ctypes.POINTER(_StepResult), ctypes.POINTER(c_int32)]),
        "rwsim_env_state_hash": (c_int32, [c_void_p, ctypes.POINTER(ctypes.c_uint64)]),
        "rwsim_env_stats_json": (c_int32, [c_void_p, out_str, out_len]),
        "rwsim_env_set_recording": (c_int32, [c_void_p, c_int32, c_int32]),
        "rwsim_env_replay_json": (c_int32, [c_void_p, out_str, out_len]),
        "rwsim_env_observation_log": (c_int32, [c_void_p, out_str, out_len]),
    }
    for name, (restype, argtypes) in signatures.items():
        function = getattr(lib, name)
        function.restype = restype
        function.argtypes = argtypes


def library() -> ctypes.CDLL:
    """librwsim_c, loaded once and checked against ABI_VERSION."""
    global _LIB
    if _LIB is None:
        lib = ctypes.CDLL(str(library_path()))
        _declare(lib)
        version = lib.rwsim_abi_version()
        if version != ABI_VERSION:
            raise RwsimError(ERROR_STATE, f"librwsim_c has ABI version {version}, this package wants {ABI_VERSION}")
        _LIB = lib
    return _LIB


@dataclass(frozen=True)
class Field:
    name: str
    offset: int
    width: int
    transform: str
    scale: float
    labels: tuple[str, ...]


@dataclass(frozen=True)
class Family:
    name: str
    since_version: int
    max_rows: int
    width: int
    feature_offset: int
    mask_offset: int
    fields: dict[str, Field]


class Schema:
    """The field and action layout returned by an environment or saved with a recording."""

    FORMATS = {"rwsim-obs-schema-15": "v4_ce_dlc", "rwsim-obs-schema-14": "v4_dlc",
               "rwsim-obs-schema-13": "v4_ce_gear", "rwsim-obs-schema-12": "v4_gear",
               "rwsim-obs-schema-11": "v4_ce_mount", "rwsim-obs-schema-10": "v4_mount",
               "rwsim-obs-schema-9": "v4_ce_space", "rwsim-obs-schema-8": "v4_space",
               "rwsim-obs-schema-7": "v4_ce_power", "rwsim-obs-schema-6": "v4_power",
               "rwsim-obs-schema-5": "v4_ce", "rwsim-obs-schema-4": "v4", "rwsim-obs-schema-3": "v3_ce",
               "rwsim-obs-schema-2": "v2", "rwsim-obs-schema-1": "v1"}

    def __init__(self, document: dict[str, Any]):
        if document.get("format") not in self.FORMATS:
            raise ValueError("not a supported rwsim observation schema document")
        self.json = document
        self.name: str = self.FORMATS[document["format"]]
        self.version: int = document["version"]
        self.feature_size: int = document["feature_size"]
        self.token_mask_size: int = document["token_mask_size"]
        self.action_mask_size: int = document["action_mask_size"]
        self.families: dict[str, Family] = {}
        for f in document["families"]:
            fields = {x["name"]: Field(x["name"], x["offset"], x["width"], x["transform"], x["scale"],
                                       tuple(x.get("labels", ()))) for x in f["fields"]}
            self.families[f["name"]] = Family(f["name"], f["since_version"], f["max_rows"], f["width"],
                                              f["feature_offset"], f["mask_offset"], fields)
        actions = document["actions"]
        self.action_kinds: tuple[str, ...] = tuple(actions["kinds"])
        self.kind_offset: int = actions["kind_offset"]
        self.move_offset: int = actions["move_offset"]
        self.move_size: int = actions["move_size"]
        self.attack_offset: int = actions["attack_offset"]
        self.attack_size: int = actions["attack_size"]
        # The Attack's verb slots: (primary, melee) in v2, the aim modes and
        # melee in v3_ce (aimed_shot, snapshot, suppress_fire, melee); an
        # attack option is target_slot * len(verb_slots) + verb_slot.
        self.verb_slots: tuple[str, ...] = tuple(actions["verb_slots"])
        self.candidate_generators: tuple[str, ...] = tuple(document["candidate_generators"])
        # The Use ability parts (schema v2): per ability row its legality, its
        # first targets and its destinations; -1 and 0 in v1.
        self.ability_offset: int = actions.get("ability_offset", -1)
        self.ability_size: int = actions.get("ability_size", 0)
        self.ability_target1_offset: int = actions.get("ability_target1_offset", -1)
        self.ability_target1_size: int = actions.get("ability_target1_size", 0)
        self.ability_target2_offset: int = actions.get("ability_target2_offset", -1)
        self.ability_target2_size: int = actions.get("ability_target2_size", 0)

    def attack_option(self, target_slot: int, verb_slot: int | str) -> int:
        """The Attack option of a target slot and a verb slot (its index or name)."""
        verb = self.verb_slots.index(verb_slot) if isinstance(verb_slot, str) else verb_slot
        return target_slot * len(self.verb_slots) + verb

    def rows(self, features: np.ndarray) -> dict[str, np.ndarray]:
        """Each family's rows of one slot's features, as (max_rows, width) views."""
        return {name: features[f.feature_offset:f.feature_offset + f.max_rows * f.width].reshape(f.max_rows, f.width)
                for name, f in self.families.items()}

    def row_masks(self, token_mask: np.ndarray) -> dict[str, np.ndarray]:
        """Each family's row flags of one slot's token mask, as (max_rows,) views."""
        return {name: token_mask[f.mask_offset:f.mask_offset + f.max_rows] for name, f in self.families.items()}

    def action_parts(self, action_mask: np.ndarray) -> tuple[np.ndarray, np.ndarray, np.ndarray]:
        """The kind, Move and Attack parts of one slot's action mask, as views."""
        return (action_mask[self.kind_offset:self.kind_offset + len(self.action_kinds)],
                action_mask[self.move_offset:self.move_offset + self.move_size],
                action_mask[self.attack_offset:self.attack_offset + self.attack_size])

    def ability_parts(self, action_mask: np.ndarray) -> tuple[np.ndarray, np.ndarray, np.ndarray]:
        """The Use ability parts of one slot's action mask, as views: the rows
        (ability_size,), their first targets (ability_size, ability_target1_size)
        and their destinations (ability_size, ability_target2_size)."""
        if self.ability_offset < 0:
            raise ValueError("this schema has no Use ability parts")
        rows = self.ability_size
        return (action_mask[self.ability_offset:self.ability_offset + rows],
                action_mask[self.ability_target1_offset:self.ability_target1_offset +
                            rows * self.ability_target1_size].reshape(rows, self.ability_target1_size),
                action_mask[self.ability_target2_offset:self.ability_target2_offset +
                            rows * self.ability_target2_size].reshape(rows, self.ability_target2_size))


# The parsed schemas by their text, so envs that observe one schema share it.
_SCHEMAS: dict[bytes, Schema] = {}
_SCHEMA: Schema | None = None


def _schema_of(text: ctypes.c_char_p, length: ctypes.c_size_t) -> Schema:
    raw = ctypes.string_at(text, length.value)
    if raw not in _SCHEMAS:
        _SCHEMAS[raw] = Schema(json.loads(raw))
    return _SCHEMAS[raw]


def schema() -> Schema:
    """The v2 schema (rwsim_schema_json); Env.schema is an env's own (rwsim_env_schema_json), v3_ce for an
    env of the Combat Extended ruleset."""
    global _SCHEMA
    if _SCHEMA is None:
        text = ctypes.c_char_p()
        length = ctypes.c_size_t()
        status = library().rwsim_schema_json(ctypes.byref(text), ctypes.byref(length))
        if status != OK:
            raise RwsimError(status, "rwsim_schema_json failed")
        _SCHEMA = _schema_of(text, length)
    return _SCHEMA


class _Pack:
    def __init__(self, directory: Path, mod_packs: tuple[str, ...]):
        self.handle = ctypes.c_void_p()
        error = ctypes.create_string_buffer(2048)
        names = (ctypes.c_char_p * len(mod_packs))(*[name.encode() for name in mod_packs])
        status = library().rwsim_pack_load_with_mods(str(directory).encode(), names, len(mod_packs),
                                                     ctypes.byref(self.handle), error, len(error))
        if status != OK:
            raise RwsimError(status, error.value.decode())

    def __del__(self) -> None:
        if self.handle and _LIB is not None:
            _LIB.rwsim_pack_free(self.handle)
            self.handle = ctypes.c_void_p()


_PACKS: dict[tuple[str, tuple[str, ...]], _Pack] = {}


def _pack(directory: Path, mod_packs: Sequence[str] = ()) -> _Pack:
    """The pack set of the data directory's vanilla pack and these overlay packs, loaded once."""
    key = (str(directory.resolve()), tuple(mod_packs))
    if key not in _PACKS:
        _PACKS[key] = _Pack(directory, key[1])
    return _PACKS[key]


def _declared_mod_packs(config: dict[str, Any] | str) -> tuple[str, ...]:
    """The mod_packs a config names. A config the library would refuse (not JSON, mod_packs not a list of names)
    names none here, so the library's reader gives its message."""
    document = config
    if isinstance(config, str):
        try:
            document = json.loads(config)
        except ValueError:
            return ()
    names = document.get("mod_packs", []) if isinstance(document, dict) else []
    if not isinstance(names, list) or not all(isinstance(name, str) for name in names):
        return ()
    return tuple(names)


def _scenario_document(path: Path) -> Any:
    """A scenario file's document; {} for a file that is missing or not JSON, which names no pack set and which the
    library then reports when an Env reads it."""
    try:
        return json.loads(path.read_text(encoding="utf-8"))
    except (OSError, ValueError):
        return {}


def env_config(scenario: str | dict[str, Any], control: Sequence[str] | None = None,
               tier: str | dict[str, Any] | Sequence[str | dict[str, Any]] | None = None,
               **options: Any) -> dict[str, Any]:
    """An rwsim-env-config-1 document.

    scenario: a library scenario ("duel_cover" or "duel_cover.json" under
    data/scenarios), a path relative to the data directory, or an inline
    rwsim-scenario-1 document. The config names the pack set the scenario
    names (its ruleset and mod_packs). control: per team "vanilla", "policy"
    or "bot:<name>". tier: one tier (a preset name or knobs) for every team,
    or a sequence of tiers in team order (omitted teams keep the default).
    options: the config's other members (seed, truncate_after_ticks, commitment_ticks, record_replay,
    record_observations, observation_cache, observation_schema, data_dir,
    ruleset, mod_packs) and, as team_options, extra members per team
    (value_of_lives, spite_weight, ...).
    """
    config: dict[str, Any] = {"format": "rwsim-env-config-1"}
    if isinstance(scenario, dict):
        document = scenario
        config["scenario"] = scenario
    else:
        name = scenario if scenario.endswith(".json") else scenario + ".json"
        config["scenario_file"] = name if "/" in name else "scenarios/" + name
        document = _scenario_document(Path(options.get("data_dir") or data_dir()) / config["scenario_file"])
    for key in ("ruleset", "mod_packs"):
        if isinstance(document, dict) and key in document:
            config[key] = document[key]
    team_options = options.pop("team_options", None) or []
    teams = max(len(control or ()), len(team_options))
    if isinstance(tier, Sequence) and not isinstance(tier, str):
        tiers = tier
    elif tier is not None:
        scenario_teams = document.get("teams") if isinstance(document, dict) else None
        tiers = [tier] * max(teams, len(scenario_teams) if isinstance(scenario_teams, list) else 0)
    else:
        tiers = ()
    teams = max(teams, len(tiers))
    if teams:
        config["teams"] = []
        for t in range(teams):
            team: dict[str, Any] = {}
            if control and t < len(control):
                team["control"] = control[t]
            if t < len(tiers) and tiers[t] is not None:
                team["tier"] = tiers[t]
            if t < len(team_options):
                team.update(team_options[t])
            config["teams"].append(team)
    config.update({k: v for k, v in options.items() if v is not None})
    return config


def _from_pointer(address: int | None, count: int, dtype: np.dtype) -> np.ndarray:
    if count == 0 or not address:
        return np.empty(0, dtype=dtype)
    raw = (ctypes.c_char * (count * dtype.itemsize)).from_address(address)
    return np.frombuffer(raw, dtype=dtype, count=count).copy()


@dataclass
class StepResult:
    """What reset or step returned. features, token_mask and action_mask are
    the env's buffers, (max_decisions, size) each, slot k holding the
    decision whose slot is k; the rest are copies."""

    tick: int
    ticks_run: int
    state: int
    end_reason: int
    end_tick: int
    team_results: np.ndarray
    decisions: np.ndarray
    rewards: np.ndarray
    became_inactive: np.ndarray
    became_active: np.ndarray
    decision_events: np.ndarray
    features: np.ndarray
    token_mask: np.ndarray
    action_mask: np.ndarray

    @property
    def done(self) -> bool:
        return self.state != RUNNING

    @property
    def terminated(self) -> bool:
        return self.state == TERMINATED

    @property
    def truncated(self) -> bool:
        return self.state == TRUNCATED


class Env:
    """One fight at a time through librwsim_c.

    config: an rwsim-env-config-1 document (a dict or its JSON text); its
    data_dir defaults to data_dir(). The env runs on the pack set the config
    names: data's packs/vanilla.json with the config's mod_packs. Decisions
    are answered in the order the last reset or step returned them, one
    (kind, arg1, arg2, arg3) action each (a (kind, arg1) pair stands for
    (kind, arg1, -1, -1)).
    """

    def __init__(self, config: dict[str, Any] | str, data: str | os.PathLike[str] | None = None):
        lib = library()
        self._pack = _pack(Path(data) if data is not None else data_dir(), _declared_mod_packs(config))
        text = config if isinstance(config, str) else json.dumps(config)
        self._handle = ctypes.c_void_p()
        error = ctypes.create_string_buffer(2048)
        status = lib.rwsim_env_create(self._pack.handle, text.encode(), ctypes.byref(self._handle), error, len(error))
        if status != OK:
            raise RwsimError(status, error.value.decode())
        sizes = _Sizes()
        self._check(lib.rwsim_env_sizes(self._handle, ctypes.byref(sizes)))
        text_out = ctypes.c_char_p()
        length = ctypes.c_size_t()
        self._check(lib.rwsim_env_schema_json(self._handle, ctypes.byref(text_out), ctypes.byref(length)))
        self.schema = _schema_of(text_out, length)
        self.max_decisions: int = sizes.max_decisions
        self.team_count: int = sizes.team_count
        self.features = np.zeros((self.max_decisions, sizes.feature_size), dtype=np.float32)
        self.token_mask = np.zeros((self.max_decisions, sizes.token_mask_size), dtype=np.uint8)
        self.action_mask = np.zeros((self.max_decisions, sizes.action_mask_size), dtype=np.uint8)
        self._buffers = _buffers_of(self.features, self.token_mask, self.action_mask)
        self._observed = (np.zeros(sizes.feature_size, dtype=np.float32), np.zeros(sizes.token_mask_size, dtype=np.uint8),
                          np.zeros(sizes.action_mask_size, dtype=np.uint8))
        self._observed_buffers = _buffers_of(*self._observed)
        self._result = _StepResult()
        self.episode: dict[str, Any] | None = None

    def _check(self, status: int) -> None:
        if status != OK:
            message = library().rwsim_env_last_error(self._handle)
            raise RwsimError(status, message.decode() if message else "")

    def _result_of(self, result: _StepResult) -> StepResult:
        return StepResult(
            tick=result.tick, ticks_run=result.ticks_run, state=result.state, end_reason=result.end_reason,
            end_tick=result.end_tick,
            team_results=_from_pointer(result.team_results, result.team_count, np.dtype("<i4")),
            decisions=_from_pointer(result.decisions, result.decision_count, DECISION_DTYPE),
            rewards=_from_pointer(result.rewards, result.reward_count, REWARD_EVENT_DTYPE),
            became_inactive=_from_pointer(result.became_inactive, result.inactive_count, np.dtype("<i4")),
            became_active=_from_pointer(result.became_active, result.active_count, np.dtype("<i4")),
            decision_events=_from_pointer(result.decision_events, result.decision_event_count, DECISION_EVENT_DTYPE),
            features=self.features, token_mask=self.token_mask, action_mask=self.action_mask)

    def reset(self, seed: int | None = None) -> StepResult:
        """A new fight with the seed (the config's, else the scenario's, when None)."""
        if seed is not None and not 0 <= seed < 2**63:
            raise ValueError("a seed is in [0, 2**63)")
        self._check(library().rwsim_env_reset(self._handle, 0 if seed is None else 1, 0 if seed is None else seed,
                                              ctypes.byref(self._buffers), ctypes.byref(self._result)))
        self.episode = json.loads(self._string(library().rwsim_env_episode_json))
        return self._result_of(self._result)

    def step(self, actions: Iterable[Sequence[int]] | np.ndarray = (), max_ticks: int = 0) -> StepResult:
        """Answers the pending decisions and runs until a policy pawn must
        decide or the episode ends (max_ticks 0), or for at most max_ticks."""
        array = _actions_of(actions)
        pointer = array.ctypes.data_as(ctypes.POINTER(_Action)) if array.shape[0] else None
        self._check(library().rwsim_env_step(self._handle, pointer, array.shape[0], max_ticks,
                                             ctypes.byref(self._buffers), ctypes.byref(self._result)))
        return self._result_of(self._result)

    def observe(self, pawn: int) -> tuple[np.ndarray, np.ndarray, np.ndarray]:
        """A participant's observation now (the bootstrap observation of a
        truncated rollout): features, token mask and action mask, views of
        one buffer the next observe overwrites."""
        self._check(library().rwsim_env_observe(self._handle, pawn, ctypes.byref(self._observed_buffers)))
        return self._observed

    def state_hash(self) -> int:
        value = ctypes.c_uint64()
        self._check(library().rwsim_env_state_hash(self._handle, ctypes.byref(value)))
        return value.value

    def set_recording(self, replay: bool, observations: bool) -> None:
        """Records the replay and the observation log from the next reset."""
        self._check(library().rwsim_env_set_recording(self._handle, int(replay), int(observations)))

    def _string(self, function: Any) -> str:
        text = ctypes.c_char_p()
        length = ctypes.c_size_t()
        self._check(function(self._handle, ctypes.byref(text), ctypes.byref(length)))
        return ctypes.string_at(text, length.value).decode()

    def config(self) -> dict[str, Any]:
        """The config in canonical rwsim-env-config-1 form."""
        return json.loads(self._string(library().rwsim_env_config_json))

    def stats(self) -> dict[str, Any]:
        """The episode's measures so far (env/stats.hpp), per team."""
        return json.loads(self._string(library().rwsim_env_stats_json))

    def replay_json(self) -> str:
        """The recorded episode as rwsim-replay-4 JSON."""
        return self._string(library().rwsim_env_replay_json)

    def observation_log(self) -> str:
        """The recorded policy decisions as rwsim-obs-2 JSON Lines."""
        return self._string(library().rwsim_env_observation_log)

    def participants(self) -> list[dict[str, Any]]:
        """The episode's participants (pawn, team, controller, vip_value)."""
        if self.episode is None:
            raise RwsimError(ERROR_STATE, "the env has not been reset")
        return [dict(p, team=t) for t, team in enumerate(self.episode["teams"]) for p in team["participants"]]

    def close(self) -> None:
        if getattr(self, "_handle", None) and _LIB is not None:
            _LIB.rwsim_env_destroy(self._handle)
            self._handle = ctypes.c_void_p()

    def __enter__(self) -> "Env":
        return self

    def __exit__(self, *exc: Any) -> None:
        self.close()

    def __del__(self) -> None:
        self.close()


def _buffers_of(features: np.ndarray, token_mask: np.ndarray, action_mask: np.ndarray) -> _Buffers:
    for array in (features, token_mask, action_mask):
        if not array.flags.c_contiguous:
            raise ValueError("buffers must be C-contiguous")
    return _Buffers(features.ctypes.data_as(ctypes.POINTER(ctypes.c_float)), features.size,
                    token_mask.ctypes.data_as(ctypes.POINTER(ctypes.c_uint8)), token_mask.size,
                    action_mask.ctypes.data_as(ctypes.POINTER(ctypes.c_uint8)), action_mask.size)


def _actions_of(actions: Iterable[Sequence[int]] | np.ndarray) -> np.ndarray:
    """The actions as an (n, 4) int32 array, the layout of n rwsim_action; a
    (kind, arg1) pair gets arg2 and arg3 -1."""
    if isinstance(actions, np.ndarray) and actions.ndim == 2 and actions.shape[1] == 4:
        return np.ascontiguousarray(actions, dtype=np.int32)
    rows = [tuple(int(v) for v in a) for a in actions]
    for row in rows:
        if len(row) not in (2, 4):
            raise ValueError("an action is (kind, arg1) or (kind, arg1, arg2, arg3)")
    full = [row if len(row) == 4 else (row[0], row[1], -1, -1) for row in rows]
    return np.ascontiguousarray(np.asarray(full, dtype=np.int32).reshape(-1, 4))


def step_batch(envs: Sequence[Env], actions: Sequence[Iterable[Sequence[int]] | np.ndarray],
               max_ticks: int = 0) -> list[StepResult]:
    """Steps the envs in one call, one after another on this thread, each
    answering its own pending decisions; raises RwsimError for the first env
    that failed (the others stepped)."""
    if len(actions) != len(envs):
        raise ValueError("one action list per env")
    count = len(envs)
    handles = (ctypes.c_void_p * count)(*[env._handle for env in envs])
    parts = [_actions_of(a) for a in actions]
    counts = (ctypes.c_int32 * count)(*[p.shape[0] for p in parts])
    joined = np.ascontiguousarray(np.concatenate(parts)) if parts else np.empty((0, 4), np.int32)
    action_array = joined.ctypes.data_as(ctypes.POINTER(_Action)) if joined.shape[0] else None
    buffers = (_Buffers * count)(*[env._buffers for env in envs])
    results = (_StepResult * count)()
    statuses = (ctypes.c_int32 * count)()
    library().rwsim_step_batch(handles, count, action_array, counts, max_ticks, buffers, results, statuses)
    for env, status in zip(envs, statuses):
        env._check(status)
    out = []
    for env, result in zip(envs, results):
        env._result = result
        out.append(env._result_of(result))
    return out


Action = tuple[int, int, int, int]


def legal_actions(action_mask: np.ndarray, schema_: Schema | None = None) -> list[Action]:
    """Every legal (kind, arg1, arg2, arg3) of one slot's action mask of the schema (the env's, Env.schema;
    v2 when None):
    Continue, Idle, each Move row and each Attack option in the order the
    env's execution noise draws them, then each Use ability (row, first
    target, destination; destination -1 for a row without destinations)."""
    s = schema_ or schema()
    kinds, moves, attacks = s.action_parts(action_mask)
    out: list[Action] = []
    if kinds[CONTINUE]:
        out.append((CONTINUE, -1, -1, -1))
    if kinds[IDLE]:
        out.append((IDLE, -1, -1, -1))
    if kinds[MOVE]:
        out.extend((MOVE, int(i), -1, -1) for i in np.flatnonzero(moves))
    if kinds[ATTACK]:
        out.extend((ATTACK, int(i), -1, -1) for i in np.flatnonzero(attacks))
    if s.ability_offset >= 0 and kinds[USE_ABILITY]:
        rows, targets, destinations = s.ability_parts(action_mask)
        for row in np.flatnonzero(rows):
            ends = [int(d) for d in np.flatnonzero(destinations[row])] or [-1]
            for target in np.flatnonzero(targets[row]):
                out.extend((USE_ABILITY, int(row), int(target), end) for end in ends)
    return out


def sample_legal_action(rng: np.random.Generator, action_mask: np.ndarray,
                        schema_: Schema | None = None) -> Action:
    """A seeded random legal action of one slot's action mask of the schema
    (the env's, Env.schema; v2 when None): a legal kind uniformly, then a legal
    argument of it uniformly (for Use ability a legal row, then a legal first
    target, then a legal destination for a row that takes one)."""
    s = schema_ or schema()
    kinds, moves, attacks = s.action_parts(action_mask)
    legal = [k for k in (CONTINUE, IDLE, MOVE, ATTACK, USE_ABILITY) if kinds[k]]
    kind = legal[int(rng.integers(len(legal)))]
    if kind == MOVE:
        return MOVE, int(rng.choice(np.flatnonzero(moves))), -1, -1
    if kind == ATTACK:
        return ATTACK, int(rng.choice(np.flatnonzero(attacks))), -1, -1
    if kind == USE_ABILITY:
        rows, targets, destinations = s.ability_parts(action_mask)
        row = int(rng.choice(np.flatnonzero(rows)))
        target = int(rng.choice(np.flatnonzero(targets[row])))
        ends = np.flatnonzero(destinations[row])
        return USE_ABILITY, row, target, int(rng.choice(ends)) if ends.size else -1
    return kind, -1, -1, -1
