# Measure throughput

[Simulator](../README.md) · [Robustness checks](soak.md)

Start with the same fight and seed range for each run. Compare the native simulation, the environment and the cost of building observations separately.

```sh
build/rwsim_bench --fights 5v5 --modes sim,env,policy
PYTHONPATH=python python3 -m rwsim.bench --fights 5v5 --modes env,policy
```

| Mode | Included work |
| --- | --- |
| `sim` | Advance the simulation under built-in controllers. |
| `env` | Drive fights through the environment interface. |
| `policy` | Build observations and sample legal actions for pending decisions. |

Ticks per second measure simulation speed. Decisions per second matter when collecting training examples. The policy benchmark samples actions without running a neural network. C++ and Python use different random samplers, so their policy fights can diverge.

Keep the compiler, build type, scenario and host load consistent. Use `--observation-cache off` to isolate the effect of observation caching. See the [native runner](../sim/tools/apps/rwsim_bench.cpp) and [Python benchmark](../python/rwsim/bench.py).
