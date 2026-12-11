"""Action legibility (SIM-FULL-SUITE-PLAYBOOK Milestone D): each of the full
suite's signature uses is one Use ability action that the mask allows and
the sim executes, through librwsim_c into NumPy: Skip(enemy sniper -> cell
next to my melee pawn), Wallraise(killbox choke), JumpPack(behind the
killbox's walls and barricades), TurretPack(flank cell), Smokepop(self) and
GoJuice(self). Each test plays a scenario with per-pawn loadouts (the
library's full-suite fights, or a small spec), answering the policy's other
decisions with Continue or a Move toward the enemy, finds the use by its
mechanics in the observation (effect family, target mode, the ability cell's
generator; never a def name), checks the action is in the mask's legal
actions, takes it, and reads what happened from the recorded replay."""

import json
import unittest

import numpy as np

import rwsim

FIRST_ENEMY_ROW_SLOT = 16
FIRST_ABILITY_CELL_SLOT = 32


def value(schema, rows, family, row, field, column=0):
    return float(rows[family][row][schema.families[family].fields[field].offset + column])


def column(schema, family, field, label):
    return schema.families[family].fields[field].labels.index(label)


def toward_enemy(schema, features, action_mask):
    """The legal Move to the candidate nearest an enemy, else Continue."""
    rows = schema.rows(features)
    kinds, moves, _ = schema.action_parts(action_mask)
    best, nearest = None, None
    if kinds[rwsim.MOVE]:
        for row in np.flatnonzero(moves):
            if value(schema, rows, "candidate", row, "has_enemy") == 0:
                continue
            distance = value(schema, rows, "candidate", row, "nearest_enemy_distance")
            if best is None or distance < nearest:
                best, nearest = int(row), distance
    return (rwsim.CONTINUE, -1, -1, -1) if best is None else (rwsim.MOVE, best, -1, -1)


def use_by_mechanics(effect, mode=None, generator=None, charges=None, beside_melee=False, pawn=None):
    """A chooser: the first legal ability row of the effect family (and
    target mode, charges), at the first legal target its conditions name:
    the pawn itself for a self mode, an ability cell of the generator, or
    the first enemy row moved to a cell next to a melee teammate."""

    def choose(schema, decider, features, token_mask, action_mask):
        if pawn is not None and decider != pawn:
            return None
        rows = schema.rows(features)
        present = schema.row_masks(token_mask)["ability"]
        legal, targets, destinations = schema.ability_parts(action_mask)
        for row in np.flatnonzero(present):
            if not legal[row] or not value(schema, rows, "ability", row, "effects",
                                           column(schema, "ability", "effects", effect)):
                continue
            if mode and not value(schema, rows, "ability", row, "target_mode",
                                  column(schema, "ability", "target_mode", mode)):
                continue
            if charges is not None and (value(schema, rows, "ability", row, "uses_charges") > 0) != charges:
                continue
            if mode == "self":
                return (rwsim.USE_ABILITY, int(row), 0, -1) if targets[row][0] else None
            if beside_melee:
                if not targets[row][FIRST_ENEMY_ROW_SLOT]:
                    continue
                for cell in np.flatnonzero(destinations[row]):
                    cx = value(schema, rows, "ability_cell", cell, "pos", 0) * 40
                    cz = value(schema, rows, "ability_cell", cell, "pos", 1) * 40
                    for mate in np.flatnonzero(schema.row_masks(token_mask)["teammate"]):
                        if value(schema, rows, "teammate", mate, "weapon_ranged"):
                            continue
                        tx = value(schema, rows, "teammate", mate, "pos", 0) * 40
                        tz = value(schema, rows, "teammate", mate, "pos", 1) * 40
                        if max(abs(round(cx - tx)), abs(round(cz - tz))) == 1:
                            return (rwsim.USE_ABILITY, int(row), FIRST_ENEMY_ROW_SLOT, int(cell))
                continue
            for cell in np.flatnonzero(targets[row][FIRST_ABILITY_CELL_SLOT:]):
                if generator is None or value(schema, rows, "ability_cell", cell, "generators",
                                              column(schema, "ability_cell", "generators", generator)):
                    return (rwsim.USE_ABILITY, int(row), FIRST_ABILITY_CELL_SLOT + int(cell), -1)
        return None

    return choose


class LegibilityTest(unittest.TestCase):
    def play(self, scenario, control, seed, choose, advance, settle=120):
        """Plays until the chooser picks a use for a policy decision, takes it
        (it must be one of the mask's legal actions), runs on to settle ticks
        after it and returns the env, the use taken (pawn, action, tick), the
        replay's events and the policy's recorded use."""
        env = rwsim.Env(rwsim.env_config(scenario, control=control, record_replay=True))
        schema = env.schema
        result = env.reset(seed)
        taken = None
        for _ in range(600):
            actions = []
            for decision in result.decisions:
                slot = int(decision["slot"])
                pick = None if taken else choose(schema, int(decision["pawn"]), result.features[slot],
                                                 result.token_mask[slot], result.action_mask[slot])
                if pick is not None:
                    self.assertIn(pick, rwsim.legal_actions(result.action_mask[slot]))
                    taken = (int(decision["pawn"]), pick, result.tick)
                    actions.append(pick)
                elif advance:
                    actions.append(toward_enemy(schema, result.features[slot], result.action_mask[slot]))
                else:
                    actions.append((rwsim.CONTINUE, -1, -1, -1))
            result = env.step(actions)
            if taken or result.done:
                break
        self.assertIsNotNone(taken)
        while not result.done and result.tick < taken[2] + settle:
            result = env.step([(rwsim.CONTINUE, -1, -1, -1)] * len(result.decisions), max_ticks=1)
        replay = json.loads(env.replay_json())
        events = [(frame["tick"], e) for frame in replay["frames"] for e in frame["events"]]
        uses = [e["use"] for _, e in events if e["type"] == "decision" and e.get("use")]
        self.assertEqual(len(uses), 1)
        return env, taken, events, uses[0]

    @staticmethod
    def position(events, pawn, tick=None):
        """A pawn's last recorded cell, at or before the tick."""
        cell = None
        for at, e in events:
            if tick is not None and at > tick:
                break
            if e["type"] == "pawn" and e["id"] == pawn and "x" in e:
                cell = (e["x"], e["z"])
        return cell

    def test_skip_carries_an_enemy_sniper_next_to_my_melee_pawn(self):
        spec = {
            "format": "rwsim-scenario-1", "name": "skip_sniper", "map": {"generator": "open", "size": 40},
            "teams": [
                {"faction": "PlayerColony", "side": "west", "squads": [{"pawns": [
                    {"kind": "Colonist", "weapon": "Gun_AssaultRifle",
                     "psycasts": {"psylink_level": 4, "abilities": ["Skip"]}},
                    {"kind": "Colonist", "weapon": "MeleeWeapon_LongSword", "weapon_stuff": "Steel"}],
                    "lord": "none", "drafted": True}]},
                {"faction": "Pirate", "side": "east", "squads": [{"pawns": [
                    {"kind": "Mercenary_Gunner", "weapon": "Gun_SniperRifle"}], "lord": "assault_colony"}]},
            ],
        }
        env, (caster, action, tick), events, use = self.play(
            spec, ["policy", "vanilla"], 3,
            use_by_mechanics("teleport_or_jump", mode="dual_pawn_to_cell", beside_melee=True), advance=True,
            settle=40)
        self.assertEqual(action[2], FIRST_ENEMY_ROW_SLOT)
        self.assertEqual((use["usable"], use["def"]), ("ability", "Skip"))
        sniper = use["target"]
        melee = [p["pawn"] for p in env.participants() if p["team"] == 0 and p["pawn"] != caster][0]
        before = self.position(events, sniper, tick)
        after = self.position(events, sniper)
        self.assertEqual(after, tuple(use["destination"]))
        # From the far side of the map to the melee pawn's side.
        self.assertGreater(max(abs(after[0] - before[0]), abs(after[1] - before[1])), 10)
        mx, mz = self.position(events, melee, tick)
        self.assertEqual(max(abs(after[0] - mx), abs(after[1] - mz)), 1)

    def test_wallraise_closes_the_killbox_choke(self):
        # raid_killbox_full_suite's defending psycaster holds Wallraise; the
        # vanilla raiders walk the killbox in.
        _, (_, action, tick), events, use = self.play(
            "raid_killbox_full_suite", ["policy", "vanilla"], 3,
            use_by_mechanics("wallraise", generator="choke"), advance=False, settle=90)
        self.assertGreaterEqual(action[2], FIRST_ABILITY_CELL_SLOT)
        self.assertEqual(use["def"], "Wallraise")
        rocks = [e for at, e in events if at > tick and e["type"] == "spawn" and e["thing"]["def"] == "RaisedRocks"]
        self.assertEqual(len(rocks), 5)
        x, z = use["target"]
        self.assertIn((x, z), [(r["thing"]["x"], r["thing"]["z"]) for r in rocks])

    def test_a_jump_pack_leaps_behind_the_killbox_walls(self):
        # A raider's jump pack (charges, unlike the Longjump gene) to a cell
        # beyond the base's walls and barricades: in sight, which walking
        # reaches late or never.
        _, (raider, _, tick), events, use = self.play(
            "raid_killbox_full_suite", ["vanilla", "policy"], 1,
            use_by_mechanics("teleport_or_jump", mode="cell", generator="beyond_wall", charges=True), advance=True)
        self.assertEqual((use["usable"], use["def"]), ("pack", "Apparel_PackJump"))
        flyers = [e["thing"]["id"] for at, e in events
                  if at > tick and e["type"] == "spawn" and e["thing"]["def"] == "PawnFlyer"]
        self.assertEqual(len(flyers), 1)
        # Where the pawn stands when the flyer that held it goes (the
        # landing, JumpUtility's best ordered destination near the target).
        landing = [at for at, e in events if e["type"] == "despawn" and e["id"] == flyers[0]]
        self.assertTrue(landing)
        landed = self.position(events, raider, landing[0])
        x, z = use["target"]
        self.assertLessEqual(max(abs(landed[0] - x), abs(landed[1] - z)), 1)

    def test_a_turret_pack_deploys_on_a_flank_cell(self):
        _, (raider, _, tick), events, use = self.play(
            "raid_killbox_full_suite", ["vanilla", "policy"], 1,
            use_by_mechanics("spawn_turret", generator="flank"), advance=True)
        self.assertEqual((use["usable"], use["def"]), ("pack", "Apparel_PackTurret"))
        turrets = [e["thing"] for at, e in events
                   if at > tick and e["type"] == "spawn" and e["thing"]["def"] == "Turret_TacticalTurret"]
        self.assertEqual(len(turrets), 1)
        x, z = use["target"]
        self.assertLessEqual(max(abs(turrets[0]["x"] - x), abs(turrets[0]["z"] - z)), 2)

    def test_a_smokepop_belt_pops_on_its_wearer(self):
        _, (wearer, action, tick), events, use = self.play(
            "squad_4v4_full_suite", ["policy", "policy"], 1, use_by_mechanics("smoke", mode="self"), advance=False,
            settle=5)
        self.assertEqual(action[2:], (0, -1))
        self.assertEqual((use["usable"], use["def"], use["target"]), ("pack", "Apparel_SmokepopBelt", wearer))
        self.assertTrue(any(at >= tick and e["type"] == "explosion" and e["damage"] == "Smoke" for at, e in events))

    def test_go_juice_is_taken_by_its_carrier(self):
        # squad_4v4_full_suite's first pawn carries one go-juice.
        env = rwsim.Env(rwsim.env_config("squad_4v4_full_suite", control=["policy", "policy"]))
        env.reset(1)
        carrier = env.participants()[0]["pawn"]
        _, (pawn, action, tick), events, use = self.play(
            "squad_4v4_full_suite", ["policy", "policy"], 1, use_by_mechanics("buff", mode="self", pawn=carrier),
            advance=False)
        self.assertEqual(action[2:], (0, -1))
        self.assertEqual((use["usable"], use["def"], use["target"]), ("drug", "GoJuice", carrier))
        self.assertIn("Ingest", [e.get("job") for at, e in events if at >= tick and e["type"] == "pawn" and e["id"] == pawn])


if __name__ == "__main__":
    unittest.main()
