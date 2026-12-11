# 0004 Hediffs as value records and one random stream per health call

Status: accepted

## Context

The game keeps each hediff as a heap object that HediffSet.hediffs, damage
results, comps and AddHediff's callers all point at, and code keeps using that
object after the hediff has left the set: a destroyed part's MissingBodyPart
removes the injury that destroyed it while DamageWorker_AddInjury goes on
reading the injury's severity and part. The game also draws from one global
Rand, so the numbers a health call sees depend on every draw made before it.

rwsim keeps pawn state as plain data that world/pawn.hpp composes
(docs/adr/0003), lets no result depend on pointer values, and makes every draw
a pure function of the fight seed and a stream key (docs/adr/0001).

## Decision

1. A hediff is a value, `HediffRecord`, held in `HealthState::hediffs` in the
   game's list order and named by a load id counted per pawn. Code outside the
   list keeps load ids, not pointers, across any call that takes a `World&`,
   and looks the record up again with `find_hediff`; `DamageResult` lists load
   ids. HediffMaker's result is a free record the caller owns until
   `add_hediff`. A member that the game keeps running on a hediff its own calls
   removed runs on a private copy of the record (`Self` in hediffs.cpp),
   refreshed before each call that can change the list. The would-predicates
   append the record and the missing parts it would cause, ask ShouldBeDead
   or ShouldBeDowned, and truncate the list back.
2. Each public health entry point that can draw opens one stream,
   `{tick, pawn id, kHealth + purpose, sub}`, and passes it by reference to
   everything the call causes, so the game's draw order holds inside the call.
   `sub` is a per-pawn counter (`HealthState::rng_sequence`) that restarts on
   each new tick.

## Consequences

- A pointer or reference into the list breaks when the list grows or shrinks.
  This is the main hazard for callers, combat's damage worker first; the API
  returns the in-set record only for immediate reads and documents when it is
  null.
- The copy reproduces the game's behaviour where it reads a removed hediff and
  nowhere else, and a whole `HealthState` can be copied and compared in tests
  and replays.
- A parity fixture that records the draws of one AddHediff or one
  HealthTickInterval lines up with rwsim's draw for draw; across calls the
  numbers differ from the game's, as docs/adr/0001 already accepts.
- The numbers of a health call depend on how many health streams the same pawn
  opened earlier in the same tick. A drawing call added early in a tick moves
  the later calls' numbers in that tick only. A key taken from the causing
  event (a projectile's id) would avoid this but would make every caller pass
  an event id the game's signatures do not have. A test that predicts a draw
  reads `rng_tick` and `rng_sequence` to find the next `sub`.
