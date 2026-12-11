"""Env.step throughput through Python (ML Handoff Checklist item 4).

    PYTHONPATH=python python3 -m rwsim.bench [--fights 1v1,5v5,killbox,full_suite,raids,ce] [--modes env,policy]
                                             [--episode-scale N] [--warmup N] [--repeats N]
                                             [--observation-cache on|off]

The fights of the C++ speed bench (build/rwsim_bench, docs/bench.md): a 1v1
duel (duel_pistols), a 5v5 rifle fight on an open 60 by 60 map
(bench_5v5_open), the killbox raid (raid_killbox_8v5), the full suite
(squad_4v4_full_suite, raid_killbox_full_suite), the realistic raids
(raid_walls_outlanders, raid_killbox_tribals, raid_bunker_imperials) and the
Combat Extended library (ce_duel_cover, ce_squad_4v4_fireteam,
ce_raid_embrasure_bunker, ce_raid_full_suite, each env on its pack set),
through librwsim_c in two modes: env, scripted bots on both sides (the full
suite, the realistic raids and the Combat Extended library: the vanilla AI), one
Env.step running the episode to its outcome; policy, Env.step decision by
decision with the policy side answered by the seeded random legal-action
picker, Use ability included (one observation per decision), each rollout
truncated after 3000 ticks. Each case runs warm-up
repetitions, then measured ones over the same seeds (the work repeats
exactly, which the bench checks), and prints a Markdown table of the median
ticks/s with the spread (maximum minus minimum over the median), episodes/s
(Env.reset counted with the run) and policy steps/s. --observation-cache off
plays the same fights without the Env's observation cache.
"""

from __future__ import annotations

import argparse
import platform
import statistics
import sys
import time
from dataclasses import dataclass, field

import numpy as np

from .env import RUNNING, Env, env_config, library_path, sample_legal_action

POLICY_TICKS = 3000

# (fight, scenario, mode, controls, episodes per repetition): the C++
# bench's env and policy cases (sim/tools/src/bench.cpp).
CASES = (
    ("1v1", "duel_pistols", "env", ["bot:rush", "bot:range"], 32),
    ("1v1", "duel_pistols", "policy", ["policy", "bot:range"], 8),
    ("5v5", "bench_5v5_open", "env", ["bot:focus", "bot:rush"], 16),
    ("5v5", "bench_5v5_open", "policy", ["policy", "bot:rush"], 4),
    ("killbox", "raid_killbox_8v5", "env", ["bot:killbox_camper", "bot:deathball_focus"], 4),
    ("killbox", "raid_killbox_8v5", "policy", ["bot:killbox_camper", "policy"], 2),
    ("full_suite", "squad_4v4_full_suite", "env", ["vanilla", "vanilla"], 8),
    ("full_suite", "squad_4v4_full_suite", "policy", ["policy", "vanilla"], 4),
    ("full_suite", "raid_killbox_full_suite", "env", ["vanilla", "vanilla"], 4),
    ("full_suite", "raid_killbox_full_suite", "policy", ["vanilla", "policy"], 2),
    ("raids", "raid_walls_outlanders", "env", ["vanilla", "vanilla"], 4),
    ("raids", "raid_walls_outlanders", "policy", ["policy", "vanilla"], 2),
    ("raids", "raid_killbox_tribals", "env", ["vanilla", "vanilla"], 4),
    ("raids", "raid_killbox_tribals", "policy", ["policy", "vanilla"], 2),
    ("raids", "raid_bunker_imperials", "env", ["vanilla", "vanilla"], 4),
    ("raids", "raid_bunker_imperials", "policy", ["policy", "vanilla"], 2),
    ("ce", "ce_duel_cover", "env", ["vanilla", "vanilla"], 16),
    ("ce", "ce_duel_cover", "policy", ["policy", "vanilla"], 8),
    ("ce", "ce_squad_4v4_fireteam", "env", ["vanilla", "vanilla"], 8),
    ("ce", "ce_squad_4v4_fireteam", "policy", ["policy", "vanilla"], 4),
    ("ce", "ce_raid_embrasure_bunker", "env", ["vanilla", "vanilla"], 4),
    ("ce", "ce_raid_embrasure_bunker", "policy", ["policy", "vanilla"], 2),
    ("ce", "ce_raid_full_suite", "env", ["vanilla", "vanilla"], 4),
    ("ce", "ce_raid_full_suite", "policy", ["vanilla", "policy"], 2),
)


@dataclass
class Sample:
    """One repetition: the work it ran and its build (reset) and run times."""

    episodes: int = 0
    ticks: int = 0
    steps: int = 0
    decisions: int = 0
    build_seconds: float = 0.0
    run_seconds: float = 0.0


@dataclass
class Result:
    fight: str
    scenario: str
    mode: str
    controls: list[str]
    episodes: int
    observation_cache: bool = True
    samples: list[Sample] = field(default_factory=list)


def repetition(scenario: str, mode: str, controls: list[str], episodes: int, observation_cache: bool = True) -> Sample:
    policy = mode == "policy"
    options: dict[str, object] = {"truncate_after_ticks": POLICY_TICKS} if policy else {}
    if not observation_cache:
        options["observation_cache"] = False
    env = Env(env_config(scenario, control=controls, **options))
    s = env.schema
    sample = Sample()
    for seed in range(1, episodes + 1):
        rng = np.random.default_rng(seed)
        begin = time.perf_counter()
        result = env.reset(seed)
        reset_at = time.perf_counter()
        sample.ticks += result.ticks_run
        while result.state == RUNNING:
            actions = [sample_legal_action(rng, result.action_mask[int(d["slot"])], s) for d in result.decisions]
            sample.decisions += len(actions)
            result = env.step(actions)
            sample.ticks += result.ticks_run
            sample.steps += 1 if policy else 0
        end = time.perf_counter()
        sample.build_seconds += reset_at - begin
        sample.run_seconds += end - reset_at
        sample.episodes += 1
    env.close()
    return sample


def run_case(fight: str, scenario: str, mode: str, controls: list[str], episodes: int, warmup: int,
             repeats: int, observation_cache: bool = True) -> Result:
    result = Result(fight, scenario, mode, controls, episodes, observation_cache)
    first: Sample | None = None
    for r in range(warmup + repeats):
        sample = repetition(scenario, mode, controls, episodes, observation_cache)
        first = first or sample
        if (sample.ticks, sample.steps, sample.decisions) != (first.ticks, first.steps, first.decisions):
            raise RuntimeError(f"{fight} {mode}: a repetition ran other work than the first "
                               f"({sample.ticks} ticks against {first.ticks}): the fights are not deterministic")
        if r >= warmup:
            result.samples.append(sample)
    return result


def grouped(value: float) -> str:
    return f"{round(value):,}"


def table(results: list[Result]) -> str:
    lines = ["| Fight | Mode | Controls | Episodes | Ticks | Ticks/s (median) | Spread | Episodes/s | Policy steps/s |",
             "| --- | --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |"]
    for r in results:
        ticks = [s.ticks / s.run_seconds for s in r.samples]
        median = statistics.median(ticks)
        spread = 100.0 * (max(ticks) - min(ticks)) / median if median > 0 else 0.0
        episodes = statistics.median(s.episodes / (s.build_seconds + s.run_seconds) for s in r.samples)
        controls = " vs ".join(r.controls) + (f", truncated at {POLICY_TICKS}" if r.mode == "policy" else "")
        controls += "" if r.observation_cache else ", observation cache off"
        steps = grouped(statistics.median(s.steps / s.run_seconds for s in r.samples)) if r.mode == "policy" else "-"
        lines.append(f"| {r.fight} {r.scenario} | python {r.mode} | {controls} | {r.episodes} | "
                     f"{grouped(r.samples[0].ticks)} | {grouped(median)} | {spread:.1f}% | {episodes:.1f} | {steps} |")
    return "\n".join(lines)


def main(argv: list[str] | None = None) -> None:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--fights", default="1v1,5v5,killbox,full_suite,raids,ce",
                        help="of 1v1, 5v5, killbox, full_suite, raids, ce")
    parser.add_argument("--modes", default="env,policy", help="of env, policy")
    parser.add_argument("--episode-scale", type=int, default=1, help="multiply each case's episodes by N")
    parser.add_argument("--warmup", type=int, default=1, help="unmeasured repetitions per case")
    parser.add_argument("--repeats", type=int, default=5, help="measured repetitions per case")
    parser.add_argument("--observation-cache", choices=("on", "off"), default="on",
                        help="the Env's observation cache (off plays the same fights)")
    args = parser.parse_args(argv)
    fights = args.fights.split(",")
    modes = args.modes.split(",")
    unknown = [f for f in fights if f not in {c[0] for c in CASES}] + [m for m in modes if m not in ("env", "policy")]
    if unknown or args.episode_scale < 1 or args.warmup < 0 or args.repeats < 1:
        parser.error(f"unknown fights or modes {unknown}" if unknown else "the counts must be positive")
    print(f"rwsim.bench {time.strftime('%Y-%m-%dT%H:%M:%SZ', time.gmtime())}")
    print(f"python {platform.python_version()}, numpy {np.__version__}, {library_path()}, one thread")
    print(f"machine {platform.machine()}, {platform.platform()}")
    print(f"warm-up {args.warmup}, repeats {args.repeats} (median and spread over the repeats)\n")
    results = []
    for fight, scenario, mode, controls, episodes in CASES:
        if fight not in fights or mode not in modes:
            continue
        begin = time.perf_counter()
        results.append(run_case(fight, scenario, mode, controls, episodes * args.episode_scale, args.warmup,
                                args.repeats, args.observation_cache == "on"))
        print(f"rwsim.bench: {fight} {scenario} {mode} done in {time.perf_counter() - begin:.1f} s", file=sys.stderr)
    print(table(results))


if __name__ == "__main__":
    main()
