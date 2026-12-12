# Check fights across seeds

[Simulator](../README.md) · [Throughput](bench.md) · [Paired evaluation](eval.md)

Use the [soak runner](../sim/tools/apps/rwsim_soak.cpp) to look for exceptions, broken invariants and invalid action masks across complete fights.

```sh
build/rwsim_soak --seeds 10 --only duel_cover
build/rwsim_soak --seeds 10 --only duel_cover --control policy --schema v4
```

The first run uses the built-in AI. The second samples legal actions, which exercises orders the built-in AI rarely chooses. A timeout means the fight reached its time limit. Inspect it separately from an exception or invalid mask.

Both `rwsim_soak` and `rwsim_balance` accept a comma-separated list of scenario filenames without the `.json` extension. Use `--only raid_armory_suitup,ce_raid_armory_suitup` to include both armories. Explicit names can select files outside the default suite. If a name is missing, the runner reports it and exits before playing any fights.

For a failure, keep the scenario, seed, controller, schema, pack hashes and first failing tick together. A different controller can take the same map down a different path.
