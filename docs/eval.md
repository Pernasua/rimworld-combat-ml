# Compare two controllers

[Simulator](../README.md) · [Scenarios](scenario.md) · [Report format](formats.md#rwsim-eval-1) · [Live captures](live-replay.md)

A defender can win because it starts behind cover. To measure how much the controller matters, give both controllers a turn defending **the same map**.

## Run a paired comparison

```sh
mkdir -p out
build/rwsim_eval --scenario raid_killbox_8v5 --seeds 1..10 \
  --a vanilla --b bot:killbox_camper --report out/comparison.json
```

Ten seeds produce twenty fights. Each pair starts with the same scenario and seed. The controllers swap seats, and each team's difficulty settings stay attached to that team.

| Fight for a given seed | Defenders | Attackers |
| --- | --- | --- |
| First | Built-in AI | Scripted bot |
| Second | Scripted bot | Built-in AI |

### What the totals hide

In this run both controllers won **10 of 20** fights. Both won just **2 of 10** defenses and **8 of 10** attacks. The aggregate is a tie, but the split shows how much the starting side matters on these seeds. Check timeouts and confidence intervals before drawing conclusions from a small sample.

## Inspect one fight

Use `rwsim_fight` when you want a particular assignment. The [viewer](../tools/replay/viewer.py) packages the replay as a single offline HTML file.

```sh
build/rwsim_fight --scenario raid_killbox_8v5 --seeds 1..1 \
  --team 0=bot:killbox_camper --team 1=vanilla --replays out
python3 -m tools.replay.viewer out/raid_killbox_8v5-s1.replay.json -o out/raid.html
```

Open `out/raid.html`. Pause at the first casualty, scrub backward and inspect which pawns had sight of the same target. For a textual event log, use `build/rwsim_replay_dump --help`. For still frames, use `python3 -m tools.replay.svg --help`.

## Choose a controller

`vanilla` runs the simulator's implementation of the game's AI. Scripted controllers include `bot:rush`, `bot:hold`, `bot:range` and `bot:focus`. See the [bot definitions](../sim/env/include/rwsim/env/bots.hpp) for the full list.

To evaluate a learned policy, run it through the [environment API](policy.md). The command-line fight runner has no model loader.
