"""Schema v3_ce through the package: an Env on the Combat Extended pack set
(data/packs/vanilla.json with mods/combat_extended.json, which scripts/check.sh
builds) reads its own schema and sizes (rwsim_env_schema_json,
rwsim_env_sizes), its Attack options name the aim modes and melee (an
AimedShot, a Snapshot, a SuppressFire and a melee blow each go through
step, and a grenade launcher's SuppressFire at a cell), the Reload and
SwitchAmmo rows of Use ability reload and switch the rounds, and random legal
play repeats exactly with finite values.
"""

import json
import unittest

import numpy as np

import rwsim
from rwsim.handoff import play, same

AIM_MODES = ("aimed_shot", "snapshot", "suppress_fire", "melee")


def ce_rifles():
    """Two drafted colonists with ball-loaded assault rifles, carrying ball and armor-piercing rounds, against two
    mercenary gunners (sim/env/tests/ce_env_fixture.hpp's ce_rifles)."""
    def colonist():
        return {"kind": "Colonist", "weapon": "Gun_AssaultRifle", "loaded_ammo": "Ammo_556x45mmNATO_FMJ",
                "ammo": [{"def": "Ammo_556x45mmNATO_FMJ", "count": 60}, {"def": "Ammo_556x45mmNATO_AP", "count": 30}]}
    return {
        "format": "rwsim-scenario-1", "name": "ce_rifles", "map": {"generator": "open", "size": 40},
        "teams": [
            {"faction": "PlayerColony", "side": "west",
             "squads": [{"pawns": [colonist(), colonist()], "lord": "none", "drafted": True}]},
            {"faction": "Pirate", "side": "east", "squads": [{"pawns": [
                {"kind": "Mercenary_Gunner", "weapon": "Gun_AssaultRifle", "loaded_ammo": "Ammo_556x45mmNATO_FMJ",
                 "ammo": [{"def": "Ammo_556x45mmNATO_FMJ", "count": 90}]},
                {"kind": "Mercenary_Gunner", "weapon": "Gun_PumpShotgun", "loaded_ammo": "Ammo_12Gauge_Buck",
                 "ammo": [{"def": "Ammo_12Gauge_Buck", "count": 40}]}], "lord": "assault_colony"}]},
        ],
        "ruleset": "combat_extended",
        "mod_packs": ["mods/combat_extended.json"],
    }


def ce_grenadiers():
    """A colonist with frag grenades and one with a loaded 40x46mm grenade launcher against two mercenary slashers
    with steel knives (sim/env/tests/ce_env_fixture.hpp's ce_grenadiers)."""
    slasher = {"kind": "Mercenary_Slasher", "weapon": "MeleeWeapon_Knife", "weapon_stuff": "Steel"}
    return {
        "format": "rwsim-scenario-1", "name": "ce_grenadiers", "map": {"generator": "open", "size": 40},
        "teams": [
            {"faction": "PlayerColony", "side": "west", "squads": [{"pawns": [
                {"kind": "Colonist", "weapon": "Weapon_GrenadeFrag"},
                {"kind": "Colonist", "weapon": "CE_GrenadeLauncher", "loaded_ammo": "Ammo_40x46mmGrenade_HE",
                 "ammo": [{"def": "Ammo_40x46mmGrenade_HE", "count": 6}]}], "lord": "none", "drafted": True}]},
            {"faction": "Pirate", "side": "east",
             "squads": [{"pawns": [dict(slasher), dict(slasher)], "lord": "assault_colony"}]},
        ],
        "ruleset": "combat_extended",
        "mod_packs": ["mods/combat_extended.json"],
    }


class CombatExtendedSchemaTest(unittest.TestCase):
    def env(self, control=("policy", "policy")):
        return rwsim.Env(rwsim.env_config(ce_rifles(), control=list(control), tier="unshackled"))

    def test_an_env_of_the_combat_extended_ruleset_reads_schema_v3_ce(self):
        env = self.env()
        s = env.schema
        self.assertEqual(s.json["format"], "rwsim-obs-schema-3")
        self.assertEqual((s.version, s.feature_size, s.token_mask_size, s.action_mask_size), (3, 6858, 141, 973))
        self.assertEqual(env.features.shape, (env.max_decisions, 6858))
        self.assertEqual(env.action_mask.shape, (env.max_decisions, 973))
        self.assertEqual(s.verb_slots, AIM_MODES)
        self.assertEqual((s.attack_offset, s.attack_size, s.ability_offset), (37, 160, 197))
        self.assertEqual(s.attack_option(2, "melee"), 11)
        self.assertEqual(s.families["verb"].max_rows, 4)
        # The library's schema stays v2.
        self.assertEqual(rwsim.schema().version, 2)
        self.assertEqual(rwsim.schema().verb_slots, ("primary", "melee"))
        # Every v2 field at its v2 column, the weight surgery's contract.
        for name, family in s.families.items():
            v2 = rwsim.schema().families[name]
            for field in v2.fields.values():
                self.assertEqual(family.fields[field.name].offset, field.offset)

    def test_an_attack_in_each_verb_slot_goes_through_step(self):
        env = self.env()
        s = env.schema
        result = env.reset(8)
        done = set()
        for _ in range(200):
            if result.done or len(done) == len(AIM_MODES):
                break
            actions = []
            for decision in result.decisions:
                mask = result.action_mask[int(decision["slot"])]
                _, _, attacks = s.action_parts(mask)
                action = (rwsim.CONTINUE, -1)
                if int(decision["team"]) == 0:
                    for verb in AIM_MODES:
                        if verb in done:
                            continue
                        legal = [t for t in range(attacks.size // len(AIM_MODES)) if attacks[s.attack_option(t, verb)]]
                        if legal:
                            action = (rwsim.ATTACK, s.attack_option(legal[0], verb))
                            done.add(verb)
                            break
                actions.append(action)
            result = env.step(actions, max_ticks=1)
        self.assertEqual(done, set(AIM_MODES))

    def test_suppressive_fire_at_a_cell_goes_through_step(self):
        env = rwsim.Env(rwsim.env_config(ce_grenadiers(), control=["policy", "vanilla"], tier="unshackled"))
        s = env.schema
        env.set_recording(True, False)
        result = env.reset(3)
        cell_rows = range(s.attack_size // len(AIM_MODES) - 8, s.attack_size // len(AIM_MODES))
        fired = None
        for _ in range(100):
            if result.done or fired is not None:
                break
            actions = []
            for decision in result.decisions:
                _, _, attacks = s.action_parts(result.action_mask[int(decision["slot"])])
                legal = [t for t in cell_rows if attacks[s.attack_option(t, "suppress_fire")]]
                if legal and fired is None:
                    actions.append((rwsim.ATTACK, s.attack_option(legal[0], "suppress_fire")))
                    fired = int(decision["pawn"])
                else:
                    actions.append((rwsim.CONTINUE, -1))
            result = env.step(actions, max_ticks=1)
        self.assertIsNotNone(fired)
        # The replay's decision: an Attack at a cell (x and z, no thing), not melee.
        decisions = [event for frame in json.loads(env.replay_json())["frames"] for event in frame.get("events", [])
                     if event.get("type") == "decision" and event.get("pawn") == fired and event.get("policy")]
        intent = decisions[-1]["intent"]
        self.assertEqual(intent["kind"], "attack")
        self.assertNotIn("target", intent)
        self.assertIn("x", intent)
        self.assertFalse(intent["melee"])

    def test_reload_and_switch_ammo_are_use_ability_rows(self):
        env = self.env()
        s = env.schema
        result = env.reset(5)
        decision = result.decisions[0]
        slot = int(decision["slot"])
        ability = s.families["ability"]
        rows = s.rows(result.features[slot])["ability"]
        reload = [r for r in range(ability.max_rows) if rows[r, ability.fields["is_reload"].offset] == 1.0]
        switch = [r for r in range(ability.max_rows) if rows[r, ability.fields["is_ammo_switch"].offset] == 1.0]
        self.assertEqual(len(reload), 1)
        self.assertEqual(len(switch), 1)
        _, targets, _ = s.ability_parts(result.action_mask[slot])
        self.assertEqual(int(targets[switch[0]][0]), 1)
        actions = [(rwsim.USE_ABILITY, switch[0], 0, -1) if d["pawn"] == decision["pawn"] else (rwsim.CONTINUE, -1)
                   for d in result.decisions]
        env.step(actions, max_ticks=1)
        features, _, _ = env.observe(int(decision["pawn"]))
        own = s.rows(features)["self"][0]
        self.assertEqual(own[s.families["self"].fields["is_reloading"].offset], 1.0)
        self.assertGreater(own[s.families["self"].fields["reload_ticks_left"].offset], 0.0)

    def test_random_legal_play_repeats_with_finite_values(self):
        first = play(self.env(), 3, rng_seed=3, max_steps=200)
        second = play(self.env(), 3, rng_seed=3, max_steps=200)
        self.assertTrue(first.finite)
        self.assertTrue(same(first, second))
        self.assertGreater(first.decisions, 20)
        self.assertTrue(np.isfinite(first.rewards["value"]).all())


if __name__ == "__main__":
    unittest.main()
