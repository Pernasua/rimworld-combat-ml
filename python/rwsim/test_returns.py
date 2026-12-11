"""discounted_returns against values computed by hand: unequal decision
intervals, an early death followed by a team win, a truncated rollout with a
bootstrap value, an extra Continue decision, and the commitment cost of a
decision at its own tick."""

import unittest

import numpy as np

import rwsim
from rwsim import REWARD_EVENT_DTYPE, discounted_returns


def events(*rows):
    """Reward events of pawn 7: (tick, component, value) rows."""
    out = np.zeros(len(rows), dtype=REWARD_EVENT_DTYPE)
    for i, (tick, component, value) in enumerate(rows):
        out[i]["tick"] = tick
        out[i]["pawn"] = 7
        out[i]["component"] = component
        out[i]["value"] = value
        out[i]["subject"] = -1
    return out


class DiscountedReturnsTest(unittest.TestCase):
    def test_unequal_decision_intervals(self):
        # Decisions at 0, 10 and 40; events +1 at 5, -0.5 at 30, +2 at 60;
        # gamma 0.9 per tick:
        #   G(0)  = 0.9^5 - 0.5 * 0.9^30 + 2 * 0.9^60 = 0.5728884414622207
        #   G(10) = -0.5 * 0.9^20 + 2 * 0.9^50         = -0.05048077688064444
        #   G(40) = 2 * 0.9^20                          = 0.2431533091811387
        returns = discounted_returns([(5, 1.0), (30, -0.5), (60, 2.0)], [0, 10, 40], end_tick=60, gamma_per_tick=0.9)
        np.testing.assert_allclose(returns, [0.5728884414622207, -0.05048077688064444, 0.2431533091811387],
                                   rtol=1e-12)

    def test_early_death_then_team_win(self):
        # The pawn decides at 0, 15 and 30, takes 0.25 damage at 40, goes down
        # at 45 and dies at 75; its team wins at 300, and the Outcome reaches
        # it there like every participant. Weights: outcome 1, damage taken
        # -1, teammate downed -0.5, teammate died -1; gamma 0.99:
        #   G(30) = -0.25 * 0.99^10 - 0.5 * 0.99^15 - 0.99^45 + 0.99^270 = -1.226011859416331
        #   G(15) = -0.25 * 0.99^25 - 0.5 * 0.99^30 - 0.99^60 + 0.99^285 = -1.0544417425803163
        #   G(0)  = -0.25 * 0.99^40 - 0.5 * 0.99^45 - 0.99^75 + 0.99^300 = -0.9068814301887197
        # (The event values are float32, so they are chosen exact in it.)
        ledger = events((40, rwsim.DAMAGE_TAKEN, 0.25), (45, rwsim.TEAMMATE_DOWNED, 1.0),
                        (75, rwsim.TEAMMATE_DIED, 1.0), (300, rwsim.OUTCOME, 1.0))
        weights = {"outcome": 1.0, "damage_taken": -1.0, "teammate_downed": -0.5, rwsim.TEAMMATE_DIED: -1.0}
        returns = discounted_returns(ledger, [0, 15, 30], end_tick=300, gamma_per_tick=0.99, weights=weights)
        np.testing.assert_allclose(returns, [-0.9068814301887197, -1.0544417425803163, -1.226011859416331],
                                   rtol=1e-12)
        # The win alone, 0.99^(300 - t): falling early does not shrink it.
        win = discounted_returns(ledger, [0, 15, 30], end_tick=300, gamma_per_tick=0.99, weights={"outcome": 1.0})
        np.testing.assert_allclose(win, [0.04904089407128572, 0.057020426354371746, 0.06629832272038531], rtol=1e-12)

    def test_truncated_rollout_with_bootstrap(self):
        # Decisions at 0 and 20, +0.5 at 10, truncated at 50 with a value of
        # 0.8 there; gamma 0.95:
        #   G(0)  = 0.5 * 0.95^10 + 0.8 * 0.95^50 = 0.3609244498405599
        #   G(20) = 0.8 * 0.95^30                  = 0.17171101115434984
        returns = discounted_returns([(10, 0.5)], [0, 20], end_tick=50, gamma_per_tick=0.95, bootstrap=0.8)
        np.testing.assert_allclose(returns, [0.3609244498405599, 0.17171101115434984], rtol=1e-12)
        # Terminated, the same rollout has no bootstrap term.
        terminated = discounted_returns([(10, 0.5)], [0, 20], end_tick=50, gamma_per_tick=0.95)
        np.testing.assert_allclose(terminated, [0.5 * 0.95**10, 0.0], rtol=1e-12)

    def test_an_extra_continue_decision_leaves_earlier_returns_unchanged(self):
        ledger = [(12, 1.0), (33, -0.25), (70, 1.0)]
        sparse = discounted_returns(ledger, [0, 40], end_tick=70, gamma_per_tick=0.98)
        dense = discounted_returns(ledger, [0, 20, 40], end_tick=70, gamma_per_tick=0.98)
        self.assertEqual(sparse[0], dense[0])
        self.assertEqual(sparse[1], dense[2])

    def test_commitment_cost_belongs_to_the_decision_that_switched(self):
        # Decisions at 0 and 30. At tick 30 the pawn took 0.25 damage during
        # the tick, then switched intent at its decision (CommitmentSwitch at
        # 30). Weights: damage taken -1, commitment -0.01; gamma 0.9:
        #   G(30) = -0.01 (the damage came before it)
        #   G(0)  = -0.25 * 0.9^30 - 0.01 * 0.9^30 = -0.01102170115155622
        ledger = events((30, rwsim.DAMAGE_TAKEN, 0.25), (30, rwsim.COMMITMENT_SWITCH, 1.0))
        weights = {"damage_taken": -1.0, "commitment_switch": -0.01}
        returns = discounted_returns(ledger, [0, 30], end_tick=30, gamma_per_tick=0.9, weights=weights)
        np.testing.assert_allclose(returns, [-0.01102170115155622, -0.01], rtol=1e-12)

    def test_events_of_other_pawns_and_bad_input(self):
        mixed = events((10, rwsim.OUTCOME, 1.0))
        other = mixed.copy()
        other["pawn"] = 8
        both = np.concatenate([mixed, other])
        returns = discounted_returns(both, [0], end_tick=10, gamma_per_tick=0.5, pawn=7)
        np.testing.assert_allclose(returns, [0.5**10], rtol=1e-12)
        self.assertEqual(discounted_returns(both, [], end_tick=10, gamma_per_tick=0.5, pawn=7).shape, (0,))
        with self.assertRaises(ValueError):
            discounted_returns([(20, 1.0)], [0], end_tick=10, gamma_per_tick=0.5)
        with self.assertRaises(ValueError):
            discounted_returns([(5, 1.0)], [0], end_tick=10, gamma_per_tick=0.5, weights={"outcome": 1.0})
        with self.assertRaises(ValueError):
            discounted_returns(mixed, [0], end_tick=10, gamma_per_tick=0.5, weights=[1.0, 2.0])


if __name__ == "__main__":
    unittest.main()
