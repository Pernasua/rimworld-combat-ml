# 0001 Deterministic numerics: C# float32 semantics and counter-based randomness

Status: accepted

## Context

The simulator must reproduce the game's numbers (hit chances, damage, move
costs, warmup ticks) closely enough that a policy trained in it transfers to
the game, and it must be bit-for-bit repeatable across runs, machines and
areas so that fixtures, replays and training are reproducible. The game
computes in C# `float` with Unity's `Mathf`, draws randomness through
`Verse.Rand` (a global generator whose state depends on everything that ran
before), and iterates lists in load, creation and tick order.

## Decision

1. All simulation arithmetic is IEEE float32 with C# semantics: no fused
   multiply-add (`-ffp-contract=off`), no fast-math, no `std::fma`, and the
   `mathf` functions in `core/unity_math.hpp` reproduce `UnityEngine.Mathf`
   (including its rounding, `Lerp`, `InverseLerp`, `Clamp01` and
   `RoundToInt` behaviour). Doubles appear only where C# uses them.
2. Randomness is counter-based: Philox4x32-10 keyed by the fight seed and a
   stream key `{tick, entity, purpose, sub}`, with the draw index inside the
   stream as the counter. `Rand` reproduces `Verse.Rand`'s call semantics
   (which calls draw, which skip drawing, `Range`, `Chance`, `RoundRandom`,
   `Gaussian`, `RandomElementByWeight`), not its generator.
3. No result depends on unordered containers, pointer values, wall-clock time
   or threads. Iteration follows def load order, thing creation order and tick
   list order.

## Consequences

- A draw added in one area never shifts the numbers another area sees; a
  fixture recorded for one stream stays valid.
- The game's own random sequence cannot be reproduced (it is a global
  generator), so parity tests compare distributions and deterministic
  quantities, and fixtures from the exporter record the game's draws per
  stream so the sim can replay them in order.
- Compiler and library changes that alter float results are caught by the
  numeric tests in `core`.
