# 0003 One library with layered areas and low-declared upward interfaces

Status: accepted

## Context

The game's combat code is a web of mutual calls between pawns, health, stats,
verbs, jobs and lords. Mirroring that web directly would make every area
depend on every other, which blocks parallel work, makes tests heavy and hides
ownership. Splitting into separately built libraries would add build plumbing
without changing the dependency problem.

## Decision

The simulator is one static library, `rwsim`, built from `sim/<area>/src` for
a fixed list of areas in layering order (core, data, world, health, stats,
sight, combat, ai, game, scenario, env, tools). An area includes only its own
headers and lower ones. Two exceptions make the layering workable:

1. `world/pawn.hpp` composes the plain-data state structs of health, combat
   and ai so a pawn is one object. Those headers include nothing above world,
   and only the owning area changes the state.
2. Calls the game makes upward go through interfaces declared in `world`
   (`StatSource`, `WorldListener`) and installed by `game`; tests install
   fakes.

Each area has its own test executable; `game` owns the Simulation and the tick
loop, so until it exists each area tests its own ticking directly.

## Consequences

- Areas can be built and reviewed by different people in parallel against the
  contracts in docs/ARCHITECTURE.md.
- An area's tests run without the areas above it.
- A new upward call means a new listener event or stat query, which keeps the
  cross-area surface explicit and reviewable.
- The game's exact call order across areas (for example the order of
  notifications in `Pawn_HealthTracker.PreApplyDamage`) is preserved by the
  owning area calling listener events at the same points.
