# How a fight runs

[Simulator](../README.md) · [Build](setup.md) · [Write a policy](policy.md) · [Glossary](../CONTEXT.md)

A scenario sets the starting conditions. A controller supplies orders. One simulation resolves those orders, whether they came from the built-in AI, a scripted bot or your policy.

```mermaid
flowchart TD
    accTitle: From a scenario to a replay
    accDescr: Local game data defines things. A map, squads and a seed set up one fight. Controllers provide actions to the same simulation. Events feed the replay and evaluation report.
    packs["Local data packs"] --> setup["Create the world"]
    scenario["Map, squads and seed"] --> setup
    setup --> sim["Advance the simulation"]
    sim -->|Decision due| control["Controller"]
    control -->|Order| sim
    sim -->|Events| replay["Replay"]
    sim -->|Outcome| report["Evaluation report"]
    classDef run fill:#ddf2eb,stroke:#21755c,color:#103e34
    classDef record fill:#ffedcc,stroke:#a56c21,color:#623b0a
    class sim,control run
    class replay,report record
```

[Simulation diagram as SVG](diagrams/simulation.svg)

## Where a decision comes from

Consider a pawn whose target has moved behind a wall. The pawn can still know about the target. Firing at it requires a valid shot from the current cell. Moving somewhere with a clear view is a separate choice.

1. The [scheduler](../sim/env/include/rwsim/env/decision.hpp) identifies pawns due for a decision. A pawn can keep working on a previous order between decisions.
2. The environment gathers [targets](../sim/env/include/rwsim/env/targets.hpp) and proposes [destinations](../sim/env/include/rwsim/env/candidates.hpp). An [observation](../sim/env/include/rwsim/env/observation.hpp) describes them. The [action mask](../sim/env/include/rwsim/env/mask.hpp) tells the controller which orders are legal now.
3. An external policy returns one order for each pending pawn. Continue preserves the existing intent. Idle asks the pawn to hold. The remaining choices are Move, Attack and Use ability.
4. The [simulation](../sim/game/src/simulation.cpp) advances until the environment needs another decision or the fight ends. Movement and attacks take game time. A target can leave sight during that interval.

## Why the same fight can be repeated

A [counter-based random generator](adr/0001-deterministic-numerics.md) keys draws by seed and separates draws by tick, entity, purpose and index. The simulator also fixes update order and floating-point behavior. Changing an order can still change every later interaction.

To reproduce a run, keep the same build, packs, scenario, seed and controller inputs. Record a policy's own random seed separately. Repeating a simulation checks determinism. [Comparing a live capture](live-replay.md) tests agreement with RimWorld.

## Find the implementation

| Question | Start here |
| --- | --- |
| Which definitions were loaded? | [Pack generator](data-pack.md), [C++ bindings](../sim/data), [pack design](adr/0002-game-data-pack.md) |
| Where do pawns spawn? | [Scenario format](scenario.md), [layouts](../data/maps), [scenario generation](../sim/scenario) |
| Can a pawn reach or see that cell? | [World and pathfinding](../sim/world), [sight and cover](../sim/sight) |
| What happens after a hit? | [Combat](../sim/combat), [health](../sim/health), [stats](../sim/stats), [injury records](adr/0004-hediff-records-and-health-streams.md) |
| Who controls a pawn? | [Jobs and duties](../sim/ai), [control table](../sim/env/include/rwsim/env/control_table.hpp) |
| How do I integrate a trainer? | [C ABI](../sim/env/capi/rwsim_c.h), [Python example](policy.md), [schemas](formats.md) |
| How do I inspect a run? | [Replay and evaluation](eval.md), [benchmarks](bench.md), [robustness checks](soak.md) |

The [library design](adr/0003-one-library-layered-areas.md) explains why the simulation owns the tick loop and how lower layers query higher ones without depending on their implementations.

## From a map to a replay

The [field atlas](../data/maps/README.md#field-atlas) reads the terrain, foundations, roofs, objects and starting zones from the same files as the simulator. The [catalog](../tools/maps/catalog.py) keeps a layout and its rotations in one split. [Replay records](formats.md) include turret orders from action schema 10 and apparel and outfit stands from schema 12. The viewer uses the recorded schema to label Combat Extended orders.

## Scope and limits

The unit of simulation is a fight on one map. Long-term colony management, travel between maps and arbitrary mod code are outside that scope. A supported Def type does not imply that every behavior attached to it is implemented.

- **Mood.** The simulator tracks mood thresholds. It does not reproduce the full set of mental breaks.
- **Combat.** Some ability effects, specialized turret behaviors and projectile classes remain unsupported. Check the [combat rules](../sim/combat/src) when adding new loadouts.
- **Special combatants.** Independent guns, natural attacks and entity jobs run in combat. A war queen can release fighters and an apocriton can raise fallen mechs. An enemy with automatic Death Refusal keeps the fight open until it returns or its corpse is destroyed. The corpse receives no orders. Player resurrection commands, long-term dryad bonds, containment and the fleshmass heart's life cycle are outside a fight. See the [DLC observations](formats.md#dlc-observation-schemas).
- **Combat Extended.** [The overlay](data-pack.md#the-combat-extended-pack) uses a pinned ruleset. Its tests do not establish compatibility with a particular live mod list.
- **Replays.** The viewer reconstructs recorded events. It cannot recover an unrecorded choice or prove that the live game would make the same decision.
