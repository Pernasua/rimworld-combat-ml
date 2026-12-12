# RimWorld Combat Simulator

Run a RimWorld 1.7 battle from either side, replay it tick by tick, or put your own AI in charge of a squad. This is the C++20 simulator behind [Smarter Combat AI](https://github.com/Pernasua/SmarterCombatAI).

![Three simulation maps drawn from their terrain and building cells. Sunwheel Gardens, Halcyon Ring and Lantern Quay.](docs/diagrams/maps.svg)

## Explore the maps

The [map collection](data/maps/README.md) has **31 distinct layouts** for training and evaluation. Cross the canals at Sunwheel Gardens, board the hub at Halcyon Ring or take the southern sandbar at Lantern Quay.

Run this command from the repository root to build an interactive atlas from the map files. It works offline before you build the simulator.

```sh
python3 -m tools.maps.atlas
```

Open `out/atlas.html` to zoom in, inspect a cell and toggle roofs, power lines or starting positions.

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
- [Build a scenario](docs/scenario.md) or [import a blueprint](data/maps/README.md#blueprint-sources).

[How the simulator works](docs/ARCHITECTURE.md) · [Data formats](docs/formats.md) · [MIT license](LICENSE) · [Credits](NOTICE.md)
