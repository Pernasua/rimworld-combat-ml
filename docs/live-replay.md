# Live combat replay verification

In [Smarter Combat AI](https://github.com/Pernasua/SmarterCombatAI), enable **Record combat replays locally**. After a fight ends, look for `fight-*.json` in the `sca-replays` folder under your home directory. Copy the completed JSON files to the verification machine. The optional
**Include decision observation checksums** setting includes a checksum of each live
policy observation and its masks.

Build the simulator with `scripts/check.sh` on its build host. From the same
checkout, verify a capture and inspect its status.

```sh
python3 -m tools.replay_verify.rimworld_live_replay verify \
  --data-dir ~/sca-replay-ledger ~/sca-replays/fight-example.json \
  --html ~/sca-replay-ledger/fight-example.html
python3 -m tools.replay_verify.rimworld_live_replay status --data-dir ~/sca-replay-ledger
```

The verifier uses `build/rw_live_replay` and `data/packs/vanilla.json` by default.
For a Combat Extended capture it also loads `data/packs/mods/combat_extended.json`.
Use `--native`, `--pack`, and repeatable `--overlay` to point to a different build
or compatible pack set. The driver checks that the recorded game version
and ruleset agree with the loaded packs. A missing or unavailable policy schema
limits checksum comparison while the physical replay runs. `--html` writes an
offline page with live and simulated positions on identical axes. It opens at
the first measured deviation and can jump between deviation ticks. Time uses
the recorded absolute game ticks. The visible structures are from the initial map.

After changing the simulator, rebuild it and recheck the original capture using
its reported case ID, or recheck all cases with pending alerts.

```sh
python3 -m tools.replay_verify.rimworld_live_replay recheck \
  --data-dir ~/sca-replay-ledger fight-example
python3 -m tools.replay_verify.rimworld_live_replay recheck \
  --data-dir ~/sca-replay-ledger --all-alerts
python3 -m tools.replay_verify.rimworld_live_replay status --data-dir ~/sca-replay-ledger --json
```

`verify` is idempotent for the same capture. `recheck` measures it again with the
current native build. It uses the current checkout's generated packs when the
original run used defaults. Explicit `--pack` and `--overlay` selections follow
their recorded paths until overridden. For older receipts that only stored the
resolved paths, the verifier recognizes the standard generated pack and CE
locations as defaults. To keep using a custom pack installed in that layout,
pass it explicitly when rechecking.
`verify` and `recheck` return `0` for observed agreement with no pending alert,
`1` for a deviation, a retained alert, or an incomplete comparison, and `2` when
an input or verification stage fails. `status` shows the current verdicts and
returns `0` on success.

## What a result means

The driver reconstructs from the initial snapshot and applies replayable
commands at their recorded phase. Changes in sky glow and weather modifiers
take effect before the recorded tick. The driver applies each recorded building
power change before the first tick in which the building can act on it. Turret
lock events are game evidence. Native turrets choose their own targets and
warmup timers. The driver keeps each pawn's captured
`tickDelta` and camera-dependent update rate, including rate changes effective
on the recorded tick. The native scheduler uses those inputs to advance
health, jobs and other interval work on the pawn's game hash phase. Legacy
captures without a pawn rate use the archive's global rate or the usual
simulator default. When a recorded combat wait matches a
completed simulated path, it starts at arrival before the pawn's stance ticks.
The first reading is before same-tick commands. Later readings use the
recorded post-tick sample times. Replay updates path and aiming facing after each
tick's sample. The game updates these at the end of a rendered frame, which
can include multiple ticks. The report compares the initial facing and shows
later differences in projected facing as visual diagnostics. The comparator
pairs game and native samples by absolute tick and pawn Thing ID. It tests
physical values such as cells, movement, health, and map effects alongside
strict values such as jobs, verb and stance state, Combat Extended state, and
observation checksums. Casts independently observed by both sides are keyed by the
event tick and caster. Checksum comparisons use the recorded decision sequence,
schema, and the schema fingerprints when both sides supply them. The checksum
covers little-endian float32 features followed by the token and action masks.

The driver preserves recorded Thing IDs, then assigns independent IDs to new
simulated objects. It starts jobs through their native drivers and predicts
later movement, damage, and effects from its reconstructed state. A captured
pawn already in motion can require restarting its path from the captured cell.
Live burst progress, a pawn already in flight, and unsupported map, job, or
mod state can limit matching. An injury recorded without its permanence can
only support a partial health and motion comparison for that pawn.

`observed_equal` means the measured values agreed. The coverage summary exposes
partial scope where the native driver could not independently observe an optional
value. Missing samples or pawns, unsupported reconstruction or command execution,
and initial-only agreement result in `incomplete` when no measured difference
exists. An unreadable archive or failed native process is an error. Neither class
raises a new alert.

The simulator uses its own seeded draws. After the first evidenced stochastic
combat event, injuries and random downstream effects are diagnostic. When a
pawn's health or suppression state diverges, its later combat actions and
movement are also diagnostic, as are actions and movement for pawns targeting it.
The comparator keeps eligible measurements for independent pawns and invariant
fields. An alert remains pending until a recheck
measures the alerted field at the same tick and resolves its difference.
