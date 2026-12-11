"""Returns discounted by game time (ML-ALGORITHM-SPEC 5.1; DESIGN.md "Reward").

A decision at tick t earns every later reward event of its pawn, each
discounted by gamma_per_tick ** (tick - t), and, when the rollout was
truncated, the bootstrap value at the end tick discounted by
gamma_per_tick ** (end_tick - t):

    G_t = sum over events e after t of w[c_e] * v_e * gamma ** (t_e - t)
          + [truncated] bootstrap * gamma ** (t_end - t)

"After t" is the simulator's order: an event stamped with tick t happened
during tick t, before the decision taken after it, so it belongs to earlier
decisions only; the one exception is CommitmentSwitch, which the decision at
its own tick causes (the env applies the decision's intent at that tick) and
which counts for that decision. A fallen pawn keeps its ledger: the team's
Outcome reaches it at the end tick like every other participant, so its
decisions before it fell earn the discounted result. Extra decisions never add
reward: the return of a decision does not depend on the decisions after it.

No reward weight is built in: the caller passes the per-component weights
(the trainer's outcome, lives, spite and shaping terms) or weights the values
itself.
"""

from __future__ import annotations

from typing import Mapping, Sequence

import numpy as np

from .env import COMMITMENT_SWITCH, REWARD_COMPONENTS

# ML-ALGORITHM-SPEC 5.1's default: about 0.991 per second of game time.
DEFAULT_GAMMA_PER_TICK = 0.99985


def _weights_array(weights: Mapping[int | str, float] | Sequence[float]) -> np.ndarray:
    out = np.zeros(len(REWARD_COMPONENTS), dtype=np.float64)
    if isinstance(weights, Mapping):
        for key, value in weights.items():
            index = REWARD_COMPONENTS.index(key) if isinstance(key, str) else int(key)
            out[index] = value
    else:
        if len(weights) != len(REWARD_COMPONENTS):
            raise ValueError(f"expected {len(REWARD_COMPONENTS)} weights, one per component")
        out[:] = weights
    return out


def discounted_returns(events: np.ndarray | Sequence[Sequence[float]], decision_ticks: Sequence[int] | np.ndarray,
                       end_tick: int, gamma_per_tick: float, bootstrap: float | None = None,
                       weights: Mapping[int | str, float] | Sequence[float] | None = None,
                       pawn: int | None = None) -> np.ndarray:
    """The game-time discounted return of each decision of one pawn.

    events: the pawn's reward events, a structured array with tick and value
    (and component, pawn) fields such as StepResult.rewards concatenated over
    the episode, or (tick, value) pairs. With a component field a
    CommitmentSwitch at a decision's own tick counts for that decision;
    without one every event counts strictly after its tick.
    decision_ticks: the ticks the pawn decided at.
    end_tick: the episode's end tick (StepResult.end_tick).
    gamma_per_tick: the discount per game tick.
    bootstrap: the value estimate at end_tick of a truncated rollout; None
    when the episode terminated.
    weights: per component weight (a mapping from component code or name, or
    one weight per component); None takes the values as they are.
    pawn: keep only this pawn's events (needs a pawn field).
    Returns one float64 return per decision, in decision_ticks' order.
    """
    t = np.asarray(decision_ticks, dtype=np.int64).reshape(-1)
    data = np.asarray(events)
    if data.dtype.names is not None:
        if pawn is not None:
            data = data[data["pawn"] == pawn]
        ticks = data["tick"].astype(np.int64)
        values = data["value"].astype(np.float64)
        component = data["component"].astype(np.int64) if "component" in data.dtype.names else None
    else:
        if pawn is not None:
            raise ValueError("pawn needs events with a pawn field")
        pairs = data.astype(np.float64).reshape(-1, 2)
        ticks = pairs[:, 0].astype(np.int64)
        values = pairs[:, 1]
        component = None
    if weights is not None:
        if component is None:
            raise ValueError("weights need events with a component field")
        values = values * _weights_array(weights)[component]
    if np.any(ticks > end_tick):
        raise ValueError("an event comes after the end tick")
    delta = ticks[None, :] - t[:, None]
    counts = delta > 0
    if component is not None:
        counts |= (delta == 0) & (component == COMMITMENT_SWITCH)[None, :]
    discount = np.where(counts, np.power(gamma_per_tick, np.maximum(delta, 0).astype(np.float64)), 0.0)
    returns = discount @ values
    if bootstrap is not None:
        returns = returns + bootstrap * np.power(gamma_per_tick, (end_tick - t).astype(np.float64))
    return returns
