# Replay viewer fixtures

Two `rwsim-replay-2` replays recorded through `python/rwsim` and two
`rwsim-replay-4` replays recorded by env tests, for the tests in
`tools/replay/` (`test_model.py` keeps the first two under 200 KiB together and
the third under 100 KiB, `test_combat_extended.py` the fourth under 160 KiB):

| File | Scenario | Control (team 0, team 1) | Seed | Ticks | What it shows |
| --- | --- | --- | --- | --- | --- |
| `duel_cover.json` | `duel_cover` | `policy`, `bot:rush` | 1 | 0 to 1831, terminated by elimination | policy decisions with candidate rows (and their generators) and attack options, warmup and cooldown with their ticks and targets, destinations and job targets, 32 shots, a death, the outcome |
| `raid_bunker_segment.json` | `raid_bunker_6v4` | `bot:door_peeker`, `vanilla` | 2 | 0 to 1500, truncated | two turrets with their warmups, cooldowns and targets, a turret destroyed by melee blows (hits and misses), two molotovs with their blast cells and fires growing on the ground and on pawns, staggers, damage to worn apparel, structure damage, open doors, a VIP, lords, raw reward events |
| `full_suite.json` | `full_suite_replay` (inline: six colonists against two mercenaries on an open 40 by 40 map) | `policy` (scripted), `bot:hold` | 5 | 0 to 1000, still running | the full suite: Invisibility (the effect, the pawn invisible and visible again), a smokepop's gas over its blast and thinning on the ticks divisible by 250, two burnout low-shields (one a mercenary's reaction), Skip carrying a mercenary with its stun, Wallraise's rocks, Burden's debuff, Focus's buff, a jump pack's flight, a tactical turret with its battery, the policy's uses |
| `ce_embrasure_raid.json` | `ce_embrasure_raid` (inline, Combat Extended: two colonists behind a wall with three embrasures, `sim/env/tests/data/ce_embrasure_line.json`, against a machine gunner, a shotgunner and a frag grenadier) | `bot:ce_embrasure_defender`, `bot:ce_suppress_flanker` | 5 | 0 to 1100, still running | Combat Extended's state: suppression past the threshold and hunkering, crouching behind the embrasures, reloads with their waits, magazines, aimed and suppressive fire, buckshot pellets, grenade fragments, the embrasure flags, the bots' reloads as decision uses |

In the first two the policy side is answered by `rwsim.handoff.play`'s
seeded random legal action picker (`rng_seed` equal to the seed). The tests'
expected values come from these exact files, so regenerate them only when the
replay format or the fights change on purpose, then update the tests'
numbers. From the repository root, after `scripts/check.sh` has built
`build/librwsim_c`:

```sh
PYTHONPATH=python python3 - <<'EOF'
import rwsim
from rwsim.handoff import play
for name, scenario, control, seed, truncate in [
        ("duel_cover", "duel_cover", ["policy", "bot:rush"], 1, 0),
        ("raid_bunker_segment", "raid_bunker_6v4", ["bot:door_peeker", "vanilla"], 2, 1500)]:
    env = rwsim.Env(rwsim.env_config(scenario, control=control, truncate_after_ticks=truncate))
    env.set_recording(True, False)
    play(env, seed, rng_seed=seed, fingerprint=False)
    with open(f"tools/replay/testdata/{name}.json", "w") as out:
        out.write(env.replay_json())
EOF
```

`full_suite.json` is the fight of the env test `replay: a scripted full-suite
fight ...` (`sim/env/tests/test_replay_full_suite.cpp`), and
`ce_embrasure_raid.json` the fight of `replay ce: a Combat Extended raid ...`
(`sim/env/tests/test_replay_ce.cpp`); each test writes its file when
`RWSIM_REPLAY_FIXTURES` names a directory:

```sh
RWSIM_REPLAY_FIXTURES=tools/replay/testdata build/rwsim_env_tests "full-suite"
RWSIM_REPLAY_FIXTURES=tools/replay/testdata build/rwsim_env_tests "replay ce: a Combat"
```

`test_combat_extended.py` takes its expectations from the recorded events,
so it holds when `ce_embrasure_raid.json` is recorded again; its vanilla
digests pin the views and SVGs of the other three, which change only when
those fixtures or the viewer's vanilla drawing do.
