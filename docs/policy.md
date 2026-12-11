# Give a squad a policy

[Simulator](../README.md) · [Build](setup.md) · [Observation layouts](formats.md) · [C API](../sim/env/capi/rwsim_c.h)

A policy is a function that chooses an order for each pawn that needs one. Pawns finish jobs at different times. The simulator advances to the next batch of decisions, so one call to `step` can cover many game ticks.

```mermaid
flowchart TD
    accTitle: One policy episode
    accDescr: Reset starts the fight. Each pending decision gets an order. Step advances to the next decision or the end of the fight.
    reset["Reset with a seed"] --> state{"Fight over?"}
    state -->|No| observe["Read each pending pawn's row"]
    observe --> choose["Pick one legal order per pawn"]
    choose --> step["Step until the next decision or end"]
    step --> state
    state -->|Yes| finish["Read team results"]
    classDef policy fill:#ddf2eb,stroke:#21755c,color:#103e34
    classDef done fill:#ffedcc,stroke:#a56c21,color:#623b0a
    class observe,choose policy
    class finish done
```

[Decision loop as SVG](diagrams/policy.svg)

## Run one episode

After the [full build](setup.md#2-choose-a-build), run this from the repository root. Team 0 samples legal actions. Team 1 uses the scripted rush controller.

```sh
PYTHONPATH=python python3 - <<'PY'
import numpy as np
import rwsim

rng = np.random.default_rng(42)
config = rwsim.env_config("duel_cover", control=["policy", "bot:rush"])
with rwsim.Env(config) as env:
    result = env.reset(seed=7)
    while not result.done:
        orders = []
        for decision in result.decisions:
            row = decision["slot"]
            mask = result.action_mask[row]
            orders.append(rwsim.sample_legal_action(rng, mask, env.schema))
        result = env.step(orders)
    print(result.tick, result.team_results.tolist())
PY
```

The two seeds control different sources of randomness. The environment seed fixes the starting fight. The NumPy seed makes the example policy repeat its choices when it sees the same options.

## Replace the sampler

- Read `result.features[row]` and `result.token_mask[row]` together. A slot indexes a row for this batch. It can belong to another pawn on the next step.
- Use `rwsim.legal_actions(mask, env.schema)` to inspect complete orders. Each has a kind and three argument slots. Moving selects a cell. Attacking selects a target and an attack mode. Using an ability can also require a destination.
- Return one order per decision, in the order received. Copy any features and masks you want to keep before stepping. The next call reuses those buffers.

A trainer can replace the sampler without changing how the simulation advances. The [Python binding](../python/rwsim/env.py) exposes the same environment as the [native interface](../sim/env/capi/rwsim_c.h). The trained models run in [Smarter Combat AI](https://github.com/Pernasua/SmarterCombatAI/tree/main/docs).
