"""rwsim: the RimWorld combat simulator's training environment for Python.

A ctypes binding over librwsim_c (sim/env/capi/rwsim_c.h) with NumPy views
over the observation buffers, and game-time discounted returns. See
docs/ARCHITECTURE.md ("Build", "Env") and docs/formats.md.

    import numpy
    import rwsim

    env = rwsim.Env(rwsim.env_config("duel_cover", control=["policy", "bot:rush"]))
    rng = numpy.random.default_rng(0)
    result = env.reset(seed=1)
    while not result.done:
        actions = [rwsim.sample_legal_action(rng, result.action_mask[d["slot"]]) for d in result.decisions]
        result = env.step(actions)
"""

from .env import (
    ABI_VERSION, ATTACK, COLONY_STRUCTURE_DAMAGED, COLONY_STRUCTURE_DESTROYED, COMMITMENT_SWITCH, CONTINUE,
    DAMAGE_DEALT, DAMAGE_TAKEN, DECISION_DTYPE, DECISION_EVENTS, DECISION_EVENT_DTYPE, END_COLONY_DAMAGE,
    END_ELIMINATION, END_NONE, END_TIMEOUT, END_TRUNCATED, ENEMY_DOWNED, ENEMY_KILLED, ERROR_ARGUMENT, ERROR_BUFFER,
    ERROR_INTERNAL, ERROR_IO, ERROR_STATE, FIRE_IGNITED_ON_COLONY, IDLE, LOSS, MOVE, OK, OUTCOME, REWARD_COMPONENTS,
    REWARD_EVENT_DTYPE, RUNNING, TEAMMATE_DIED, TEAMMATE_DOWNED, TERMINATED, TRUNCATED, UNDECIDED, USE_ABILITY,
    VIP_DIED, VIP_DOWNED, WIN, Env, Family, Field, RwsimError, Schema, StepResult, data_dir, env_config,
    legal_actions, library, library_path, sample_legal_action, schema, step_batch,
)
from .handoff import OPEN_5V5, handoff_check
from .returns import DEFAULT_GAMMA_PER_TICK, discounted_returns
