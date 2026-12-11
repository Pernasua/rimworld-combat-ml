"""The ML handoff check (SIM-BUILD-PLAYBOOK, ML Handoff Checklist item 3, and
the Combat Extended playbook's Handoff Checklist item 3).

    PYTHONPATH=python python3 -c "import rwsim; print(rwsim.handoff_check())"

loads librwsim_c, reads the schema, and plays the vanilla playbook's five
scenarios (duel_cover, team_8v8_chokepoint, raid_killbox_8v5, and the
full-suite squad_4v4_full_suite and raid_killbox_full_suite with the policy
on both sides; schema v2), then the Combat Extended library's four
(ce_duel_cover against CE's vanilla AI, ce_squad_4v4_fireteam against
bot:ce_suppress_flanker, ce_raid_embrasure_bunker's raid against
bot:ce_embrasure_defender, ce_raid_full_suite with the policy on both
sides; schema v3_ce), each to its end twice per seed. Each policy decision
is answered by a seeded random legal-action picker that also draws Use
ability (the full-suite fights' psycasts, gene abilities, packs and drugs,
the packs pawn generation gives the library raiders, Combat Extended's
Reload and SwitchAmmo), and the check counts the actions it took: each
Attack by its verb slot (aimed shots, snapshots and suppressive fire under
Combat Extended), the Use abilities, and among them the reloads and ammo
switches. It checks that every observation, mask and reward array is finite,
that both runs give the same state hashes, observations, rewards and
outcome, and that the Combat Extended fights together took aimed shots,
snapshots, suppressive fire, reloads and Use abilities.
"""

from __future__ import annotations

import hashlib
import time
from dataclasses import dataclass, field
from typing import Any

import numpy as np

from .env import (ATTACK, CONTINUE, RUNNING, USE_ABILITY, Env, RwsimError, Schema, StepResult, env_config,
                  legal_actions, sample_legal_action, schema)

# Per scenario, the control of each team: the policy against an anchor bot.
HANDOFF_SCENARIOS: dict[str, list[str]] = {
    "duel_cover": ["policy", "bot:rush"],
    "team_8v8_chokepoint": ["policy", "bot:deathball_focus"],
    # The raiders (team 1) under the policy against the killbox's campers.
    "raid_killbox_8v5": ["bot:killbox_camper", "policy"],
    # The full suite, every squad under the policy.
    "squad_4v4_full_suite": ["policy", "policy"],
    "raid_killbox_full_suite": ["policy", "policy"],
}

# The Combat Extended library (schema v3_ce), the same way: the policy
# against CE's vanilla AI in the duel, which suits neither anchor, against
# each anchor where it suits (docs/eval.md), and on both sides of the full
# suite.
CE_HANDOFF_SCENARIOS: dict[str, list[str]] = {
    "ce_duel_cover": ["policy", "vanilla"],
    "ce_squad_4v4_fireteam": ["policy", "bot:ce_suppress_flanker"],
    # The raiders (team 1) under the policy against the embrasure defenders.
    "ce_raid_embrasure_bunker": ["bot:ce_embrasure_defender", "policy"],
    "ce_raid_full_suite": ["policy", "policy"],
}

# The counts the Combat Extended fights must take between them: Attacks by
# their v3_ce verb slot, the reloads and the Use abilities.
CE_REQUIRED = ("aimed_shot", "snapshot", "suppress_fire", "reloads", "ability_uses")


# A 5 versus 5 rifle fight on an open 60 by 60 map (the env's speed test's).
OPEN_5V5 = {
    "format": "rwsim-scenario-1",
    "name": "team_5v5_open",
    "map": {"generator": "open", "size": 60},
    "teams": [
        {"faction": "PlayerColony", "side": "west", "squads": [
            {"pawns": [{"kind": "Colonist", "weapon": "Gun_AssaultRifle"}] * 5, "lord": "none", "drafted": True}]},
        {"faction": "Pirate", "side": "east", "squads": [
            {"pawns": [{"kind": "Mercenary_Gunner", "weapon": "Gun_AssaultRifle"}] * 5, "lord": "assault_colony"}]},
    ],
}


@dataclass
class Episode:
    """What one episode gave: the state hash after every call, a digest of
    every observation the policy saw, the rewards and the end."""

    hashes: list[int] = field(default_factory=list)
    observation_digest: str = ""
    rewards: np.ndarray | None = None
    steps: int = 0
    decisions: int = 0
    ability_uses: int = 0
    # The Attacks by the schema's verb slot name, and among the Use abilities
    # Combat Extended's Reload and SwitchAmmo rows (schema v3_ce's is_reload
    # and is_ammo_switch).
    attacks: dict[str, int] = field(default_factory=dict)
    reloads: int = 0
    ammo_switches: int = 0
    mounts: int = 0
    turret_targets: int = 0
    ticks: int = 0
    state: int = RUNNING
    end_reason: int = 0
    end_tick: int = -1
    team_results: list[int] = field(default_factory=list)
    finite: bool = True
    seconds: float = 0.0


def _mount_handoff_action(result: StepResult, slot: int, schema: Schema) -> tuple[int, int, int, int] | None:
    rows = schema.rows(result.features[slot])
    self_fields = schema.families["self"].fields
    crewing = rows["self"][0, self_fields["manning_turret_max_range_norm"].offset] > 0.0
    forced_target = rows["self"][0, self_fields["manning_turret_has_forced_target"].offset] > 0.0
    if not forced_target:
        flag = "is_target_turret" if crewing else "is_man_turret"
        column = schema.families["ability"].fields[flag].offset
        for action in legal_actions(result.action_mask[slot], schema):
            if action[0] == USE_ABILITY and rows["ability"][action[1], column] > 0.0:
                return action
    return (CONTINUE, -1, -1, -1) if crewing else None


def play(env: Env, seed: int, rng_seed: int, max_steps: int = 1_000_000, fingerprint: bool = True,
         prefer_mounts: bool = False) -> Episode:
    """Plays one episode, answering each decision with a seeded random legal
    action; fingerprint records the state hashes and the observation digest
    (off when timing). The mount handoff holds legal emplacement orders through arrival and reloading."""
    rng = np.random.default_rng(rng_seed)
    s = env.schema
    ability = s.families.get("ability")
    use_flags = [ability.fields[name].offset if ability is not None and name in ability.fields else -1
                 for name in ("is_reload", "is_ammo_switch", "is_man_turret", "is_target_turret")]
    digest = hashlib.sha256()
    out = Episode()
    rewards: list[np.ndarray] = []
    begin = time.perf_counter()
    result: StepResult = env.reset(seed)
    while True:
        if fingerprint:
            out.hashes.append(env.state_hash())
        rewards.append(result.rewards)
        out.finite &= bool(np.isfinite(result.rewards["value"]).all())
        actions = []
        for decision in result.decisions:
            slot = int(decision["slot"])
            if fingerprint:
                features = result.features[slot]
                out.finite &= bool(np.isfinite(features).all())
                digest.update(features.tobytes())
                digest.update(result.token_mask[slot].tobytes())
                digest.update(result.action_mask[slot].tobytes())
            action = _mount_handoff_action(result, slot, s) if prefer_mounts else None
            if action is None:
                action = sample_legal_action(rng, result.action_mask[slot], s)
            if action[0] == ATTACK:
                verb = s.verb_slots[action[1] % len(s.verb_slots)]
                out.attacks[verb] = out.attacks.get(verb, 0) + 1
            elif action[0] == USE_ABILITY:
                out.ability_uses += 1
                if ability is not None:
                    row = result.features[slot][ability.feature_offset + action[1] * ability.width:]
                    out.reloads += int(use_flags[0] >= 0 and row[use_flags[0]] == 1.0)
                    out.ammo_switches += int(use_flags[1] >= 0 and row[use_flags[1]] == 1.0)
                    out.mounts += int(use_flags[2] >= 0 and row[use_flags[2]] == 1.0)
                    out.turret_targets += int(use_flags[3] >= 0 and row[use_flags[3]] == 1.0)
            actions.append(action)
        out.decisions += len(actions)
        if result.state != RUNNING or out.steps >= max_steps:
            break
        result = env.step(actions)
        out.steps += 1
    out.seconds = time.perf_counter() - begin
    out.observation_digest = digest.hexdigest()
    out.rewards = np.concatenate(rewards)
    out.ticks = result.tick
    out.state = result.state
    out.end_reason = result.end_reason
    out.end_tick = result.end_tick
    out.team_results = [int(r) for r in result.team_results]
    return out


def same(a: Episode, b: Episode) -> bool:
    return (a.hashes == b.hashes and a.observation_digest == b.observation_digest and
            a.rewards is not None and b.rewards is not None and a.rewards.tobytes() == b.rewards.tobytes() and
            (a.state, a.end_reason, a.end_tick, a.team_results) == (b.state, b.end_reason, b.end_tick, b.team_results))


def schema_summary(s: Schema) -> dict[str, int]:
    return {"version": s.version, "feature_size": s.feature_size, "token_mask_size": s.token_mask_size,
            "action_mask_size": s.action_mask_size}


MOUNT_HANDOFF_SCHEMAS = {"raid_firebase_mortars": "v4_mount", "ce_raid_manned_battery": "v4_ce_mount"}


def handoff_check(seeds: tuple[int, ...] = (1,), scenarios: dict[str, list[str]] | None = None,
                  mounts: bool = False) -> dict[str, Any]:
    """Runs the handoff scenarios (the vanilla ones, then the Combat Extended
    ones; the given ones instead) twice per seed; raises RwsimError when a run
    does not end, repeats differently or holds a value that is not finite, or
    when the Combat Extended fights among them took no aimed shot, snapshot,
    suppressive fire, reload or Use ability, else returns a summary: the v2
    schema ("schema"), the v3_ce schema when a Combat Extended fight ran
    ("schema_v3_ce"), per scenario and seed its run, and over the Combat
    Extended fights the actions they took ("combat_extended"). When mounts is true, include
    both emplacement raids and report their mount schema sizes and order counts."""
    summary: dict[str, Any] = {"schema": schema_summary(schema())}
    ce_total: dict[str, int] = {}
    cases = dict(scenarios or {**HANDOFF_SCENARIOS, **CE_HANDOFF_SCENARIOS})
    if mounts:
        cases.update({name: ["policy", "vanilla"] for name in MOUNT_HANDOFF_SCHEMAS})
    for name, control in cases.items():
        for seed in seeds:
            mount_schema = MOUNT_HANDOFF_SCHEMAS.get(name) if mounts else None
            options = {"observation_schema": mount_schema} if mount_schema else {}
            config = env_config(name, control=control, **options)
            with Env(config) as env:
                first = play(env, seed, rng_seed=seed, prefer_mounts=bool(mount_schema))
            with Env(config) as again:
                second = play(again, seed, rng_seed=seed, prefer_mounts=bool(mount_schema))
            if first.state == RUNNING:
                raise RwsimError(0, f"{name} seed {seed} did not end")
            if not (first.finite and second.finite):
                raise RwsimError(0, f"{name} seed {seed} gave a value that is not finite")
            if not same(first, second):
                raise RwsimError(0, f"{name} seed {seed} repeated differently")
            entry = {
                "control": control, "schema_version": env.schema.version, "steps": first.steps,
                "decisions": first.decisions,
                "ability_uses": first.ability_uses, "ticks": first.ticks,
                "state": first.state, "end_reason": first.end_reason, "team_results": first.team_results,
                "reward_events": int(first.rewards.size) if first.rewards is not None else 0,
                "steps_per_second": round(first.steps / first.seconds, 1) if first.seconds > 0 else 0.0,
                "ticks_per_second": round(first.ticks / first.seconds, 1) if first.seconds > 0 else 0.0,
                "attacks": dict(sorted(first.attacks.items())),
            }
            if mount_schema:
                summary[f"schema_{mount_schema}"] = schema_summary(env.schema)
                entry["mounts"] = first.mounts
                entry["turret_targets"] = first.turret_targets
            if env.schema.name == "v3_ce":
                summary["schema_v3_ce"] = schema_summary(env.schema)
                entry["reloads"] = first.reloads
                entry["ammo_switches"] = first.ammo_switches
                for verb, count in first.attacks.items():
                    ce_total[verb] = ce_total.get(verb, 0) + count
                for key in ("reloads", "ammo_switches", "ability_uses"):
                    ce_total[key] = ce_total.get(key, 0) + getattr(first, key)
            summary[f"{name}/{seed}"] = entry
    if "schema_v3_ce" in summary:
        missing = [key for key in CE_REQUIRED if ce_total.get(key, 0) == 0]
        if missing:
            raise RwsimError(0, f"the Combat Extended fights took no {', '.join(missing)}")
        summary["combat_extended"] = dict(sorted(ce_total.items()))
    return summary
