"""Schema v4 and v4_ce's weapon orders through the package: a policy pawn
carrying a sidearm (the scenario's sidearms field) switches to it through
step, under the vanilla ruleset by the gear tab's drop and the Equip order
(its gun left on the ground) and under Combat Extended by
CompInventory.TrySwitchToWeapon (its gun put away); the gun a downed ally
dropped lies on an ability cell the pick-up row targets, and the Equip order
takes it. A masked use, the switch aimed at a teammate or the pick-up at a
cell without a weapon, is refused with the decision still pending. The
replay names each use and its weapon.
"""

import json
import unittest

import numpy as np

import rwsim

DOWNED = [{"def": "Cut", "part": "Torso", "severity": 30}, {"def": "Cut", "part": "left leg", "severity": 20},
          {"def": "Cut", "part": "right leg", "severity": 20}]
SELF_SLOT, FIRST_TEAMMATE_SLOT = 0, 1
# env/limits.hpp kAbilityTargetCellBase: the first target slot of the ability cell rows.
FIRST_CELL_SLOT = 1 + 15 + 16


def drill(colonists, combat_extended=False):
    """The colonists under the policy on the west of an open 40 x 40 arena, a mercenary the hold bot keeps idle on
    the east (test_heal.py's drill)."""
    scenario = {
        "format": "rwsim-scenario-1", "name": "weapon_drill", "map": {"generator": "open", "size": 40},
        "teams": [
            {"faction": "PlayerColony", "side": "west",
             "squads": [{"pawns": colonists, "lord": "none", "drafted": True}]},
            {"faction": "Pirate", "side": "east", "squads": [
                {"pawns": [{"kind": "Mercenary_Gunner", "weapon": "Gun_Revolver"}], "lord": "assault_colony"}]},
        ],
    }
    if combat_extended:
        scenario["ruleset"] = "combat_extended"
        scenario["mod_packs"] = ["mods/combat_extended.json"]
    return scenario


ARMED = {"kind": "Colonist", "weapon": "Gun_Revolver", "sidearms": ["Gun_Autopistol"]}
DOWNED_RIFLEMAN = {"kind": "Colonist", "weapon": "Gun_AssaultRifle", "injuries": DOWNED}


def env_for(colonists, combat_extended=False):
    return rwsim.Env(rwsim.env_config(drill(colonists, combat_extended), control=["policy", "bot:hold"],
                                      tier="unshackled", observation_schema="v4_ce" if combat_extended else "v4",
                                      record_replay=True))


def field(s, rows, family, row, name, column=0):
    return float(rows[family][row][s.families[family].fields[name].offset + column])


def flagged_row(s, features, token_mask, flag):
    """The first ability row whose flag field is set, or None."""
    rows = s.rows(features)
    for row in np.flatnonzero(s.row_masks(token_mask)["ability"]):
        if field(s, rows, "ability", row, flag):
            return int(row)
    return None


def first_decision(env, result, pawn):
    for decision in result.decisions:
        if int(decision["pawn"]) == pawn:
            return int(decision["slot"])
    return None


def answer(result, slot, action):
    """The action for the decision in the slot, Continue for the rest."""
    return [action if int(d["slot"]) == slot else (rwsim.CONTINUE, -1, -1, -1) for d in result.decisions]


def uses(env):
    replay = json.loads(env.replay_json())
    return [(e["use"]["usable"], e["use"]["def"]) for frame in replay["frames"] for e in frame["events"]
            if e["type"] == "decision" and e.get("use")]


class WeaponOrderTest(unittest.TestCase):
    def test_a_policy_pawn_switches_to_its_sidearm_and_a_masked_switch_is_refused(self):
        for combat_extended in (False, True):
            env = env_for([ARMED], combat_extended)
            s = env.schema
            result = env.reset(3)
            me = next(p["pawn"] for p in env.participants() if p["team"] == 0)
            slot = first_decision(env, result, me)
            self.assertIsNotNone(slot)
            row = flagged_row(s, result.features[slot], result.token_mask[slot], "is_weapon_switch")
            self.assertIsNotNone(row)
            rows = s.rows(result.features[slot])
            self.assertEqual(field(s, rows, "ability", row, "weapon_ranged"), 1.0)
            legal = rwsim.legal_actions(result.action_mask[slot], s)
            self.assertIn((rwsim.USE_ABILITY, row, SELF_SLOT, -1), legal)
            # The switch takes the pawn itself: aimed elsewhere it is masked and refused, the decision pending.
            wrong = (rwsim.USE_ABILITY, row, FIRST_TEAMMATE_SLOT, -1)
            self.assertNotIn(wrong, legal)
            with self.assertRaises(rwsim.RwsimError):
                env.step(answer(result, slot, wrong), max_ticks=1)
            result = env.step(answer(result, slot, (rwsim.USE_ABILITY, row, SELF_SLOT, -1)), max_ticks=1)
            self.assertEqual(uses(env), [("switch_weapon", "Gun_Autopistol")])
            # The revolver is now the carried weapon (Combat Extended put it away) or lies at the colonist's feet,
            # where the pick-up row offers it back (the vanilla drop).
            features, token_mask, _ = env.observe(me)
            if combat_extended:
                back = flagged_row(s, features, token_mask, "is_weapon_switch")
                self.assertIsNotNone(back)
                self.assertIsNone(flagged_row(s, features, token_mask, "is_weapon_pickup"))
            else:
                self.assertIsNone(flagged_row(s, features, token_mask, "is_weapon_switch"))
                self.assertIsNotNone(flagged_row(s, features, token_mask, "is_weapon_pickup"))

    def test_the_gun_a_downed_ally_dropped_is_picked_up_from_its_ability_cell(self):
        env = env_for([{"kind": "Colonist", "weapon": "Gun_Revolver"}, DOWNED_RIFLEMAN])
        s = env.schema
        result = env.reset(3)
        me = next(p["pawn"] for p in env.participants() if p["team"] == 0)
        slot = first_decision(env, result, me)
        row = flagged_row(s, result.features[slot], result.token_mask[slot], "is_weapon_pickup")
        self.assertIsNotNone(row)
        self.assertIsNone(flagged_row(s, result.features[slot], result.token_mask[slot], "is_pickup_to_inventory"))
        legal = rwsim.legal_actions(result.action_mask[slot], s)
        picks = [a for a in legal if a[0] == rwsim.USE_ABILITY and a[1] == row]
        self.assertTrue(picks)
        rows = s.rows(result.features[slot])
        cells = s.row_masks(result.token_mask[slot])["ability_cell"]
        for action in picks:
            cell = action[2] - FIRST_CELL_SLOT
            self.assertGreaterEqual(cell, 0)
            self.assertTrue(cells[cell])
            self.assertEqual(field(s, rows, "ability_cell", cell, "has_weapon"), 1.0)
        # A cell row without a weapon is masked for the pick-up and refused.
        empty = next(c for c in np.flatnonzero(cells) if not field(s, rows, "ability_cell", c, "has_weapon"))
        with self.assertRaises(rwsim.RwsimError):
            env.step(answer(result, slot, (rwsim.USE_ABILITY, row, FIRST_CELL_SLOT + int(empty), -1)), max_ticks=1)
        env.step(answer(result, slot, picks[0]), max_ticks=1)
        self.assertEqual(uses(env), [("pickup", "Gun_AssaultRifle")])


if __name__ == "__main__":
    unittest.main()
