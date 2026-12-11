# RimWorld Combat Simulator

Run a RimWorld 1.7 battle from either side, replay it tick by tick, or put your own AI in charge of a squad. This is the C++20 simulator behind [Smarter Combat AI](https://github.com/Pernasua/SmarterCombatAI).

![Three simulation maps drawn from their terrain and building cells. Harrow Ridge, Halcyon Ring and Blackreach Depot.](docs/diagrams/maps.svg)

## Replay a fight

[Build the simulator](docs/setup.md) with data from your own installation. Then run these commands from the repository root.

```sh
build/rwsim_fight --scenario duel_cover --seeds 6..6 \
  --team 0=bot:rush --team 1=bot:hold --replays out
python3 -m tools.replay.viewer out/duel_cover-s6.replay.json -o out/duel.html
```

Open `out/duel.html` in a browser. Watch the first exchange. Then replace `bot:rush` with `bot:range` and rerun both commands. On seed 6, the same side wins in **1,035 ticks instead of 2,220**. Look at where the winner stops moving.

## Explore

- [Compare two controllers](docs/eval.md) on the same maps with the sides reversed.
- [Write a Python policy](docs/policy.md) that responds when a pawn needs an order.
- [Build a scenario](docs/scenario.md) or browse the [map collection](data/maps/README.md).

[How the simulator works](docs/ARCHITECTURE.md) · [Data formats](docs/formats.md) · [MIT license](LICENSE) · [Credits](NOTICE.md)
