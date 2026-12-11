"""rwsim.bench: a small case of each mode runs, repeats its work exactly and
renders its table row. No assertion on speed."""

import unittest

from rwsim import bench


class BenchTest(unittest.TestCase):
    def test_small_cases_run_repeat_and_render(self):
        scripted = bench.run_case("1v1", "duel_pistols", "env", ["bot:rush", "bot:range"], 1, warmup=1, repeats=2)
        policy = bench.run_case("1v1", "duel_pistols", "policy", ["policy", "bot:range"], 1, warmup=0, repeats=2)
        for result in (scripted, policy):
            self.assertEqual(len(result.samples), 2)
            self.assertGreater(result.samples[0].ticks, 0)
            self.assertEqual(result.samples[0].ticks, result.samples[1].ticks)
        self.assertEqual(scripted.samples[0].steps, 0)
        self.assertGreater(policy.samples[0].steps, 0)
        self.assertLessEqual(policy.samples[0].ticks, bench.POLICY_TICKS)
        table = bench.table([scripted, policy]).splitlines()
        self.assertEqual(len(table), 4)
        self.assertTrue(table[2].startswith("| 1v1 duel_pistols | python env | bot:rush vs bot:range | 1 | "))
        self.assertTrue(table[3].endswith(" |") and table[3].split("|")[-2].strip() != "-")

    def test_policy_case_without_the_observation_cache_plays_the_same_rollouts(self):
        on = bench.run_case("1v1", "duel_pistols", "policy", ["policy", "bot:range"], 1, warmup=0, repeats=1)
        off = bench.run_case("1v1", "duel_pistols", "policy", ["policy", "bot:range"], 1, warmup=0, repeats=1,
                             observation_cache=False)
        self.assertEqual((on.samples[0].ticks, on.samples[0].steps, on.samples[0].decisions),
                         (off.samples[0].ticks, off.samples[0].steps, off.samples[0].decisions))
        self.assertIn("observation cache off", bench.table([off]).splitlines()[2])


if __name__ == "__main__":
    unittest.main()
