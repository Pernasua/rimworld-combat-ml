"""Schemas v4 and v4_ce through the package: an Env whose config names
observation_schema reads its own schema and sizes (rwsim_env_schema_json,
rwsim_env_sizes), the healing fields and usables show, and each healing use
goes through step: a policy pawn tends its own cut with carried medicine and
without, tends a downed ally, stabilizes one under Combat Extended,
coagulates an ally, beats the fire on a downed ally and carries a downed ally
to a cell, where it drops it. The drills set their cases up with the
scenario's starting conditions (injuries, a fire) and a stranger in black, a
pawn that joins the player with five industrial medicine and Caring
(PawnKindDef StrangerInBlack); the replay and the pawns' own observations show
what happened.
"""

import json
import unittest

import numpy as np

import rwsim

CUT = [{"def": "Cut", "part": "Torso", "severity": 8}]
DOWNED = [{"def": "Cut", "part": "Torso", "severity": 30}, {"def": "Cut", "part": "left leg", "severity": 20},
          {"def": "Cut", "part": "right leg", "severity": 20}]
SANGUOPHAGE = ["Hemogenic", "Coagulate"]
# The effect families of schema v4's effects_v4 field.
HEAL, EXTINGUISH, CARRY = "heal_or_tend", "extinguish_fire", "carry_downed"
FIRST_TEAMMATE_SLOT = 1


def colonist(kind="Colonist", **members):
    pawn = {"kind": kind, "weapon": "Gun_Revolver"}
    pawn.update(members)
    return pawn


def stranger(**members):
    """A stranger in black: five industrial medicine in its inventory."""
    return colonist("StrangerInBlack", **members)


def drill(colonists, combat_extended=False):
    """The colonists under the policy on the west of an open 40 x 40 arena, a mercenary the hold bot keeps idle on
    the east (sim/env/tests/test_capi_heal.cpp's drill)."""
    scenario = {
        "format": "rwsim-scenario-1", "name": "heal_drill", "map": {"generator": "open", "size": 40},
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


def env_for(colonists, combat_extended=False, schema="v4", record=True):
    return rwsim.Env(rwsim.env_config(drill(colonists, combat_extended), control=["policy", "bot:hold"],
                                      tier="unshackled", observation_schema=schema, record_replay=record))


def field(s, rows, family, row, name, column=0):
    return float(rows[family][row][s.families[family].fields[name].offset + column])


def use_of(s, features, token_mask, action_mask, family):
    """The first legal Use ability of a row showing the effects_v4 family: (row, first target, destination), the
    destination -1 for a row without one; None when there is none."""
    rows = s.rows(features)
    present = s.row_masks(token_mask)["ability"]
    column = s.families["ability"].fields["effects_v4"].labels.index(family)
    legal, targets, destinations = s.ability_parts(action_mask)
    for row in np.flatnonzero(present):
        if not legal[row] or not field(s, rows, "ability", row, "effects_v4", column):
            continue
        target = int(np.flatnonzero(targets[row])[0])
        ends = np.flatnonzero(destinations[row])
        return int(row), target, int(ends[0]) if ends.size else -1
    return None


class HealDrill:
    """Plays a drill: the first colonist's first decision offering the family's use takes it (Continue
    otherwise), then the fight runs a tick at a time until done(env, pawns) holds or the ticks run out."""

    def __init__(self, test, colonists, family, ticks, done, combat_extended=False):
        self.env = env_for(colonists, combat_extended, schema="v4_ce" if combat_extended else "v4")
        s = self.env.schema
        result = self.env.reset(3)
        self.result = result
        self.pawns = [p["pawn"] for p in self.env.participants() if p["team"] == 0]
        self.taken = None
        for _ in range(ticks):
            if result.done:
                break
            actions = []
            for decision in result.decisions:
                slot = int(decision["slot"])
                pick = None
                if self.taken is None and int(decision["pawn"]) == self.pawns[0]:
                    pick = use_of(s, result.features[slot], result.token_mask[slot], result.action_mask[slot], family)
                if pick is not None:
                    action = (rwsim.USE_ABILITY, *pick)
                    test.assertIn(action, rwsim.legal_actions(result.action_mask[slot], s))
                    self.taken = action
                    actions.append(action)
                else:
                    actions.append((rwsim.CONTINUE, -1, -1, -1))
            result = self.env.step(actions, max_ticks=1)
            self.result = result
            if self.taken is not None and done(self):
                break
        test.assertIsNotNone(self.taken)

    def own(self, pawn, family, name, column=0):
        """A field of the pawn's own observation: its self row, or row 0 of the family."""
        s = self.env.schema
        features, _, _ = self.env.observe(pawn)
        return field(s, s.rows(features), family, 0, name, column)

    def bleeding(self, pawn):
        return self.own(pawn, "self", "bleed_rate") > 0.0

    def events(self):
        replay = json.loads(self.env.replay_json())
        return [(frame["tick"], e) for frame in replay["frames"] for e in frame["events"]]

    def use(self):
        uses = [e["use"] for _, e in self.events() if e["type"] == "decision" and e.get("use")]
        return uses[-1]

    def jobs(self, pawn):
        return [e["job"] for _, e in self.events() if e["type"] == "pawn" and e["id"] == pawn and "job" in e]


class HealSchemaTest(unittest.TestCase):
    def test_an_env_naming_a_v4_layout_reads_that_schema(self):
        for combat_extended, name, fmt, sizes in ((False, "v4", "rwsim-obs-schema-4", (4, 6556, 139, 893)),
                                                  (True, "v4_ce", "rwsim-obs-schema-5", (5, 7158, 141, 973)),
                                                  (False, "v4_power", "rwsim-obs-schema-6", (6, 6620, 139, 893)),
                                                  (True, "v4_ce_power", "rwsim-obs-schema-7", (7, 7222, 141, 973))):
            env = env_for([colonist(injuries=CUT)], combat_extended, schema=name, record=False)
            s = env.schema
            self.assertEqual((s.json["format"], s.name), (fmt, name))
            self.assertEqual((s.version, s.feature_size, s.token_mask_size, s.action_mask_size), sizes)
            self.assertEqual(env.features.shape, (env.max_decisions, sizes[1]))
            base = env_for([colonist(injuries=CUT)], combat_extended, schema=None, record=False).schema
            self.assertEqual(base.name, "v3_ce" if combat_extended else "v2")
            # Every field of the base at its column, the weight surgery's contract.
            for family_name, family in s.families.items():
                for f in base.families[family_name].fields.values():
                    self.assertEqual(family.fields[f.name].offset, f.offset)
            self.assertEqual(s.families["ability"].fields["effects_v4"].labels, (HEAL, EXTINGUISH, CARRY))
        self.assertEqual(rwsim.schema().name, "v2")
        with self.assertRaises(rwsim.RwsimError):
            env_for([colonist()], False, schema="v4_ce", record=False)

    def test_a_policy_pawn_tends_its_own_cut_with_carried_medicine_and_without(self):
        for doctor, left in ((stranger(injuries=CUT), 0.8), (colonist(injuries=CUT), 0.0)):
            medicine = doctor["kind"] == "StrangerInBlack"
            drill_ = HealDrill(self, [doctor], HEAL, 2500, lambda d: not d.bleeding(d.pawns[0]))
            me = drill_.pawns[0]
            self.assertEqual(drill_.taken[2], 0)
            self.assertFalse(drill_.bleeding(me))
            # One dose of five used: 4 x 0.2 left.
            self.assertAlmostEqual(drill_.own(me, "self", "medicine_count"), left, places=6)
            use = drill_.use()
            self.assertEqual((use["usable"], use["def"], use["effects"]),
                             ("field_tend", "MedicineIndustrial" if medicine else "", [HEAL]))
            self.assertIn("TendPatient", drill_.jobs(me))

    def test_a_policy_pawn_tends_a_downed_ally(self):
        drill_ = HealDrill(self, [stranger(), colonist(injuries=DOWNED)], HEAL, 6000,
                           lambda d: not d.bleeding(d.pawns[1]))
        self.assertEqual(drill_.taken[2], FIRST_TEAMMATE_SLOT)
        self.assertFalse(drill_.bleeding(drill_.pawns[1]))
        self.assertEqual(drill_.use()["target"], drill_.pawns[1])

    def test_a_policy_pawn_stabilizes_a_downed_ally_under_combat_extended(self):
        def stabilizing(d):
            # The replay, read every 30 ticks.
            return d.result.tick % 30 == 0 and "Stabilize" in d.jobs(d.pawns[0])

        drill_ = HealDrill(self, [stranger(), colonist(injuries=DOWNED)], HEAL, 600, stabilizing,
                           combat_extended=True)
        self.assertEqual(drill_.env.schema.name, "v4_ce")
        self.assertIn("Stabilize", drill_.jobs(drill_.pawns[0]))

    def test_a_sanguophage_coagulates_an_ally(self):
        drill_ = HealDrill(self, [colonist(genes=SANGUOPHAGE), colonist(injuries=CUT)], HEAL, 900,
                           lambda d: not d.bleeding(d.pawns[1]))
        me, ally = drill_.pawns
        self.assertFalse(drill_.bleeding(ally))
        casts = [e for _, e in drill_.events() if e["type"] == "ability" and e["caster"] == me]
        self.assertEqual([c["ability"] for c in casts], ["Coagulate"])
        self.assertEqual(casts[0]["target"], ally)
        self.assertEqual(casts[0]["effects"], [HEAL])
        use = drill_.use()
        self.assertEqual((use["usable"], use["def"]), ("ability", "Coagulate"))
        # The hemogen the cast cost: full (1) less 0.2, and Gene_Hemogen's drain of 0.02 a day (60000 ticks), which
        # the gene tracker's interval ticks apply up to 250 ticks ahead.
        hemogen = drill_.own(me, "self", "hemogen")
        self.assertLessEqual(hemogen, 0.8)
        self.assertGreaterEqual(hemogen, 0.8 - 0.02 * (drill_.result.tick + 250) / 60000.0)

    def test_a_policy_pawn_beats_the_fire_on_a_downed_ally(self):
        drill_ = HealDrill(self, [colonist(), colonist(injuries=DOWNED, fire_size=0.4)], EXTINGUISH, 900,
                           lambda d: d.own(d.pawns[1], "self", "is_on_fire") == 0.0)
        me, ally = drill_.pawns
        self.assertEqual(drill_.own(ally, "self", "is_on_fire"), 0.0)
        self.assertEqual(drill_.use()["usable"], "beat_fire")
        self.assertIn("BeatFire", drill_.jobs(me))

    def test_a_policy_pawn_carries_a_downed_ally_to_a_cell_and_drops_it(self):
        carried = []

        def dropped(d):
            # A carried pawn is off the map, which observe refuses; dropped, it is back.
            try:
                d.env.observe(d.pawns[1])
            except rwsim.RwsimError:
                carried.append(d.result.tick)
                return False
            return bool(carried)

        drill_ = HealDrill(self, [colonist(), colonist(injuries=DOWNED)], CARRY, 1500, dropped)
        me, ally = drill_.pawns
        self.assertTrue(carried)
        self.assertGreaterEqual(drill_.taken[3], 0)
        use = drill_.use()
        self.assertEqual((use["usable"], use["effects"], use["target"]), ("carry", [CARRY], ally))
        events = drill_.events()
        despawned = [t for t, e in events if e["type"] == "despawn" and e["id"] == ally]
        spawned = [(t, e["thing"]) for t, e in events if e["type"] == "spawn" and e["thing"]["id"] == ally]
        self.assertTrue(despawned and spawned)
        # Dropped beside the carrier where its move ended.
        carrier = [e for _, e in events if e["type"] == "pawn" and e["id"] == me and "x" in e][-1]
        drop = spawned[-1][1]
        self.assertLessEqual(max(abs(drop["x"] - carrier["x"]), abs(drop["z"] - carrier["z"])), 1)

    def test_random_legal_play_with_the_healing_usables_repeats_with_finite_values(self):
        from rwsim.handoff import play, same
        colonists = [stranger(), colonist(genes=SANGUOPHAGE), colonist(injuries=DOWNED),
                     colonist(injuries=CUT, fire_size=0.4)]
        first = play(env_for(colonists, record=False), 3, rng_seed=3, max_steps=200)
        second = play(env_for(colonists, record=False), 3, rng_seed=3, max_steps=200)
        self.assertTrue(first.finite)
        self.assertTrue(same(first, second))
        self.assertGreater(first.decisions, 20)


if __name__ == "__main__":
    unittest.main()
