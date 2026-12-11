# 0002 Game data comes from a generated JSON pack, not from hand-written tables

Status: accepted

## Context

Combat depends on thousands of numbers spread across the game's Def XML:
weapons, projectiles, apparel armor, body parts, hediffs, capacities, stats and
their workers, pawn kinds, factions. Hand-copying them is error-prone, hides
their provenance, and drifts when the game updates. The XML itself is not
directly loadable: it goes through mod load order, patches, inheritance and
`MayRequire` filtering before it means what the game sees.

## Decision

A Python generator (`tools/defs`, standard library only) reproduces the game's
XML pipeline (`LoadedModManager`: load, combine, patch, inheritance, filter) and
writes one JSON pack, `rwsim-defs-1`, with the resolved defs in load order and
a hash of its inputs. The C++ `data` area binds the pack into structs whose
members mirror the C# fields, with the C# defaults, following
`DirectXmlToObject`'s value rules. The pack is generated, not committed; the
committed manifest pins its hash and counts, and the check script regenerates
it when stale.

## Consequences

- Every number in the simulator traces to a def in a named file of a named mod.
- A game update is a regenerate plus a manifest diff that shows exactly which
  counts and defs changed.
- The binder reports members the sim does not model, so coverage gaps are
  visible rather than silent.
- Decompiled type declarations are needed to resolve def and `Class` names; the
  reference folder must hold the matching decompile.
