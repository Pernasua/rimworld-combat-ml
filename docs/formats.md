# Environment formats and APIs

[Policy example](policy.md) · [Environment config](#rwsim-env-config-1) · [Replay](#rwsim-replay-4) · [C ABI](#the-c-abi-librwsim_c) · [Python](#the-python-package-pythonrwsim) · [Gear](#gear-observation-schemas)

Read the schema returned by the environment before decoding a row. Changing the ruleset or observation version can change both the number of features and the offsets in the action mask.

| Format | What | Code |
| --- | --- | --- |
| `rwsim-env-config-1` | an Env's configuration | `env/env_config.hpp` |
| `rwsim-obs-schema-2` | the observation layout the trainer builds its encoder from (with its v1 projection) | `env/observation.hpp` (`schema_json`) |
| `rwsim-obs-schema-3` | schema v3_ce, the layout of an env of the Combat Extended ruleset (with its v2 projection) | `env/observation.hpp` (`schema_json`) |
| `rwsim-obs-schema-4`, `rwsim-obs-schema-5` | schemas v4 and v4_ce, the opt-in layouts with the healing fields and usables (with their v2 and v3_ce projections) | `env/observation.hpp` (`schema_json`) |
| `rwsim-obs-schema-6`, `rwsim-obs-schema-7` | schemas v4_power and v4_ce_power, with power structure fields and projections to v4 and v4_ce | `env/observation.hpp` (`schema_json`) |
| `rwsim-obs-schema-8`, `rwsim-obs-schema-9` | [Orbital layouts](#orbital-observation-schemas) for pressure and life support | `v4_space`, `v4_ce_space` |
| `rwsim-obs-schema-10`, `rwsim-obs-schema-11` | [Turret layouts](#mannable-turret-observation-schemas) for crews and emplacements | `v4_mount`, `v4_ce_mount` |
| `rwsim-obs-schema-12`, `rwsim-obs-schema-13` | [Gear layouts](#gear-observation-schemas) for apparel and outfit stands | `v4_gear`, `v4_ce_gear` |
| `rwsim-obs-schema-14`, `rwsim-obs-schema-15` | [DLC layouts](#dlc-observation-schemas) for special attacks, entity states and mech support | `v4_dlc`, `v4_ce_dlc` |
| `rwsim-replay-4` | one fight for the 2D viewer (`tools/replay`), the replay dump and debugging | `env/replay.hpp` |
| `rwsim-obs-2` | the policy's decisions as it saw them, for replay through a migrated encoder | `env/observation_log.hpp` |
| `rwsim-eval-1` | an evaluation of controllers on a scenario | `env/eval_report.hpp` |

All six are JSON written with the core writer (`rwsim/core/json.hpp`):
members in a fixed order, floats as the shortest decimal that reads back to
the same float32, so the same input always gives the same bytes. Every reader
is strict: an unknown key, a value of the wrong type or out of range, or an
unknown name throws `std::invalid_argument` naming the format and the path of
the value (`rwsim-env-config-1: teams[0].tier.max_candidates: expected 1 to
32`). Writing then reading gives the same value back (`==`). Ids are
`ThingId` (`Thing.thingIDNumber`), `FactionId` and `LordId` (`loadID`); -1
stands for none.

The scenario documents the config names or embeds, and the replays and
evaluation reports record, are `rwsim-scenario-1` (docs/scenario.md),
including the listed pawns' optional loadout overrides (xenotype, genes,
psycasts, apparel, `allow_blocked_shots`, medicine, drugs, rounds), their
starting conditions, a team's `hostile` flag and the optional pack set a
scenario names (`ruleset`, `mod_packs`). The format kept its name when those were added:
every document without them reads and writes back as before, and a reader
from before them refuses one that has them by naming the field.

## rwsim-env-config-1

```json
{
  "format": "rwsim-env-config-1",
  "scenario_file": "scenarios/raid_killbox_8v5.json",
  "seed": 7,
  "teams": [
    {"control": "bot:killbox_camper"},
    {"tier": "unshackled", "control": "policy", "value_of_lives": 0.1, "spite_weight": 0.3}
  ],
  "truncate_after_ticks": 2400,
  "record_replay": true
}
```

| Member | Value | Default |
| --- | --- | --- |
| `format` | `"rwsim-env-config-1"` | required |
| `ruleset` | `vanilla` or `combat_extended`: the ruleset of the pack set the env runs on (docs/data-pack.md, "Overlay packs") | `vanilla` |
| `mod_packs` | the overlay packs of that pack set in load order, each a path relative to `data/packs/` (`mods/combat_extended.json`), never empty or absolute | `[]`, the vanilla pack alone |
| `scenario` | an inline `rwsim-scenario-1` document (docs/scenario.md) | exactly one of `scenario` and `scenario_file` |
| `scenario_file` | a scenario file, relative to `data_dir` unless absolute | |
| `data_dir` | the repository's data directory (map and scenario files) | the C ABI and Python fill in the pack's |
| `seed` | integer of at least 0: the seed a reset without one uses | the scenario's `options.seed` |
| `teams` | per team in the scenario's order, at most one per team | every team default |
| `truncate_after_ticks` | integer of at least 0: end the rollout truncated after this many ticks | 0, never |
| `commitment_ticks` | integer of at least 0: the CommitmentSwitch window | 30 |
| `record_replay` | boolean: record an `rwsim-replay-4` replay from the next reset | false |
| `record_observations` | boolean: record an `rwsim-obs-2` log from the next reset | false |
| `observation_cache` | boolean: share work between the observations and bot senses of one world state (docs/ARCHITECTURE.md, "The observation cache"); false gives the same bytes, only slower | true |
| `observation_schema` | `v2` or `v4` for vanilla, `v3_ce` or `v4_ce` for Combat Extended. Either v4 layout also accepts the suffix `_power`, `_space`, `_mount`, `_gear` or `_dlc`. A schema for the other ruleset is an argument error. | `v2` or `v3_ce` by ruleset |
| `scale_human_skill_with_stats` | in v4 and v4_ce, adjust each humanlike's decision floor, reaction and execution noise from the higher of Shooting or Melee and active combat traits | true |

A team:

| Member | Value | Default |
| --- | --- | --- |
| `tier` | a preset name (`high`, `unshackled`, `medium`, `low`) or an object of knobs | `high` |
| `control` | `vanilla`, `policy` or `bot:<name>` (env/bots.hpp `bot_names`) for every squad `squad_control` does not name | the scenario's squad control |
| `squad_control` | per squad, a control as above; `""` keeps `control` for that squad | |
| `value_of_lives`, `base_protection_weight`, `spite_weight` | numbers of at least 0: the reward dials the observation's context family shows | 0 |
| `leash_radius` | number of at least 0: the leash of the team's lordless player pawns around their reset cells | 0, none |

A tier object starts from its `preset` (`high` when absent) and overrides the
knobs it names: `reaction_ticks` (at least 0), `max_enemies` (0 to 16),
`max_candidates` (1 to 32), `see_intents`, `see_plans` (booleans),
`execution_noise` (0 to 1), `min_switch_ticks` (at least 0), and
`decision_floor_ticks` (at least 1); env/tier.hpp
explains each.

`EnvConfig::to_json` writes the canonical form: members in the tables'
order, every member equal to its default left out (`teams` entries are kept,
so an all-default team writes `{}`), a tier equal to a preset written as its
name, any other tier as an object with all seven knobs. A canonical document
reads and writes back member for member; a config of the vanilla pack set
writes neither `ruleset` nor `mod_packs`, and a config without
`observation_schema` writes none (one that names its ruleset's own schema
keeps the name it wrote), so every config from before them writes the same
bytes.

The pack set is the config's to name and the caller's to load: an `Env` is
given a loaded pack set (`DataPack::load_set`, `rwsim_pack_load_with_mods`)
and refuses, with `std::invalid_argument` (`RWSIM_ERROR_ARGUMENT` through
the C ABI), a config whose `ruleset` or `mod_packs` differ from it and a
scenario whose own `ruleset` and `mod_packs` differ from the config's
(`rwsim-env-config-1: the config runs on the pack set ruleset vanilla, mod
packs [mods/overlay_fixture.json], not the env's ruleset vanilla, mod packs
[]`). Nothing reloads a pack. The tools (docs/eval.md) read the pack set a
scenario or config names before they load one.

## rwsim-obs-schema-2

`schema_json(ObservationSchema::v2())`, the golden copy at
`sim/env/tests/data/schema_v2.json`: the schema of an env of the vanilla
ruleset (with overlay packs or without), which writes it byte for byte as it
always did; an env of the Combat Extended ruleset writes schema v3_ce
(`rwsim-obs-schema-3`, below). Top level:
`format`, `version` (2), `feature_size` (6256 floats), `token_mask_size`
(139 bytes), `action_mask_size` (893 bytes), `v1` (the v1 sizes: 4430, 99,
117), `families`, `actions`, `candidate_generators` (the twelve generator
names in bit order), `ability_cell_generators`, `ability_target_modes` and
`ability_effect_families` (their names in column order).

Each family: `name`, `since_version` (the schema version that added it),
`max_rows`, `width` (floats per row), `feature_offset` (its first float in
the feature buffer), `mask_offset` (its first row flag in the token mask),
`v1` (the family's v1 `max_rows`, `width`, `feature_offset` and
`mask_offset`; null for a family v1 lacks) and `fields`, each with `name`,
`offset` and `width` within the row, `transform` (`linear`, `log1p`, `flag`,
`one_hot`, `multi_hot`, `ticks`, `rel_pos`; env/observation.hpp defines
each), `scale`, `labels` for the one-hot and multi-hot columns,
`since_version` and `v1_offset` (its column in the v1 row, -1 for a field v1
lacks). Rows fill from row 0 (a verb row sits at its slot); the token mask
is 1 for each present row, and a family with no rows is absent, never zeros.

| Family | Rows | Width (v1) | v2 fields |
| --- | ---: | ---: | --- |
| self | 1 | 70 (53) | 14 |
| context | 1 | 36 (36) | none |
| verb | 2 | 23 (23) | none |
| teammate | 15 | 88 (73) | 12 |
| enemy | 16 | 86 (71) | 12 |
| structure | 16 | 34 (34) | none |
| hazard | 8 | 27 (17) | 7 |
| cell_target | 8 | 9 (9) | none |
| candidate | 32 | 41 (41) | none |
| ability | 8 | 34 (v1: 0 rows) | 15, the family is v2's |
| ability_cell | 32 | 31 (none) | 17, the family is v2's |

### Schema v2 and v1

Every v1 family keeps its v1 fields first, in v1 order and at their v1
columns; v2 appends its fields after them and its family `ability_cell`
after v1's families. `ObservationSchema::v1()` is v2 without the v2 fields
and families (the `ability` family reserved with no rows, as v1 had it), and
its `schema_json` is the published `rwsim-obs-schema-1` document
(`sim/env/tests/data/schema_v1.json`, byte for byte). `project_observation`
maps an observation of one schema onto another by family and field name, so
a frozen v1 policy is fed the v2 observation projected onto v1: for fights
without a v2 mechanic it is the v1 build's observation byte for byte (the
golden digests of `rwsim_env_tests golden` pin it), Use ability stays masked
in it, and a v2 area hazard (a smoke cloud, a shield bubble, a raised wall)
projects as a hazard row with only its position. A trainer's weight surgery
reads the v1 columns from `v1_offset` and each family's `v1` layout: the v2
columns start at zero weight.

### The v2 fields

Every field is 0 where its subject is absent (no psylink, no shield, no
smoke), which is also what an rwsim-obs-1 log migrated onto v2 holds.

`self` (after v1's `body_size`):

| Field | Transform | Value |
| --- | --- | --- |
| `psylink_level` | linear / 6 | PawnUtility.GetPsylinkLevel (0 to 6) |
| `psyfocus` | linear | Pawn_PsychicEntropyTracker.CurrentPsyfocus with a psylink |
| `entropy_fraction` | linear | EntropyRelativeValue: neural heat over PsychicEntropyMax, above 1 over the limit |
| `max_entropy` | linear / 100 | the PsychicEntropyMax stat with a psylink |
| `psychic_sensitivity` | linear | the PsychicSensitivity stat (a pawn with a psychic entropy tracker, flesh) |
| `is_invisible` | flag | InvisibilityUtility.IsPsychologicallyInvisible (world's `is_psychologically_invisible`) |
| `drug_buff_ticks_left` | ticks | health's `drug_buff_ticks_left`: over the pawn's drug highs (Hediff_High with a HediffComp_SeverityPerDay, go-juice's and yayo's), the ticks to the 200-tick hash interval update that brings the severity to 0, the most |
| `buff_ticks_left`, `debuff_ticks_left` | ticks | the longest HediffComp_Disappears ticksToDisappear of the pawn's hediffs the game does not mark bad (Painblock, Focus, Invisibility) and marks bad (Burden, blinding, vertigo) |
| `in_smoke` | flag | blind smoke in the pawn's cell (GasGrid) |
| `inside_friendly_shield` | flag | an active ground-shot interceptor holds the pawn's cell centre in its radius and stops the shots its enemies fire into it: factionless (the low-shield's projector, the skipshield) or of a faction the pawn is not hostile to |
| `inside_hostile_shield` | flag | such an interceptor also stops the pawn's own shots leaving it (interceptOutgoingProjectiles, the skipshield's), factionless or of a faction the pawn is hostile to |
| `incoming_fire_dx`, `incoming_fire_dz` | linear | the unit vector from the pawn toward the launch cell of the last projectile a hostile launcher fired at it (its intended target, Projectile.Launch), within the last 300 ticks; 0 otherwise |

`teammate` and `enemy` (after v1's last fields, the stance fields of a
teammate row and `teammates_targeting` of an enemy row; the same twelve
fields, "them" the row's pawn and "me" the deciding pawn):

| Field | Transform | Value |
| --- | --- | --- |
| `is_invisible` | flag | as self's; an enemy it hides is no row at all (below) |
| `drug_buff_ticks_left`, `buff_ticks_left`, `debuff_ticks_left` | ticks | as self's |
| `berserk` | flag | a mental state of class MentalState_Berserk or a subclass (the psycasts', a mood break's, the warcall's) |
| `in_smoke` | flag | as self's |
| `inside_shield` | flag | an active ground-shot interceptor holds the pawn's cell centre in its radius |
| `psyfocus`, `entropy_fraction` | linear | as self's |
| `ready_abilities_count` | linear / 4 | the pawn's usable things (usable.hpp) whose user-side checks pass now |
| `shots_to_down_them`, `shots_to_down_me` | log1p | the env's down model: hits of my main attack to down them, and of theirs to down me, capped at 100 |

The down model (`shots_to_down`): the hits of the attacker's main attack
(its primary ranged verb's projectile, VerbUtility.GetProjectile's: under
Combat Extended a gun's loaded round's, else the melee verb of the Attack's
melee slot) that bring the victim to pain shock (Pawn_HealthTracker.InPainShock:
PainTotal at least PainShockThreshold). A hit's damage after the victim's
overall armor of its category (the expected share of ArmorUtility.ApplyArmor,
as the DPS after armor) adds, as an injury of the damage def's hediff, its
InjuryProps.painPerSeverity over the victim's HealthScale times the product
of the pain factors HediffSet.CalculatePain applies (hediffs, active genes,
traits); a shield belt that takes the damage (ranged or explosive, not
resetting) absorbs whole hits first: floor(energy / (damage *
energyLossPerDamage)) + 1. 0 for a pawn already in pain shock, 100 for an
attack that cannot get there. Example: an assault rifle's 11 against a naked
30-year-old (PainShockThreshold 0.8, Gunshot 0.0125 pain a point) is
ceil(64 / 11) = 6 hits.

`hazard` (after v1's `fire_size`): the v2 areas are rows of their own,
sorted with the v1 hazards nearest first; v1's `kind` and `damage` columns
are empty for them, and the v2 columns empty for a v1 hazard.

| Field | Transform | Value |
| --- | --- | --- |
| `area_kind` | one_hot (`shield`, `smoke`, `wall`) | a projectile interceptor that stops ground shots; a smoke cloud (an 8-way connected group of blind smoke cells, at its rounded centroid); a raised wall (an 8-way connected group of impassable buildings with a CompLifespan, Wallraise's rocks) |
| `area_radius` | linear / 10 | the interceptor's radius; the radius of a disc of the cloud's or wall's cell count |
| `remaining_ticks` | ticks | a deployed bubble's CompDestroyAfterDelay ticks left, an activated one's active duration left; the cloud's densest cell's clearing time at GasGrid's dissipation (RoundToInt(4 * f) a visit, f 0.5 under a roof, a visit every area / ceil(area / 64) ticks); the longest-lived rock's lifespan_ticks_left |
| `inside_area` | flag | the pawn's cell centre in the bubble's radius; the pawn's cell in the cloud |
| `area_active` | flag | CompProjectileInterceptor.Active for a bubble; 1 for a cloud or a wall |
| `blocks_outgoing` | flag | the bubble's interceptOutgoingProjectiles |
| `shield_hp_fraction` | linear | the bubble's hit points over its maximum, 1 without hit points |

`ability` (v2's family, 8 rows: the usable things, env/usable.hpp; no def
ids, mechanics only):

| Field | Transform | Value |
| --- | --- | --- |
| `available_now` | flag | every check of the use path that does not read a target passes (cooldown, charges, psyfocus, neural heat, not already queued) |
| `has_legal_use` | flag | some target (and destination) is legal now: the row's `ability_mask` entry |
| `cooldown_ticks_left` | ticks | Ability.CooldownTicksRemaining while it cools down (a pack has no cooldown) |
| `uses_charges`, `charges_left` | flag, linear | charges over the maximum; 1 for a usable without charges, and for a carried drug (its charges are the doses carried; the row goes with the last) |
| `warmup_ticks` | ticks | the warmup if the use started now (the verb's warmup times AimingDelayFactor; a drug's ingest ticks for a dose) |
| `range` | linear / 40 | Verb.EffectiveRange (0 for a self pop) |
| `effect_radius` | linear / 10 | AbilityDef.EffectRadius; a pack's PackRadius, projector radius, ExplosiveRadius or capsule radius |
| `needs_los` | flag | the verb's requireLineOfSight |
| `psyfocus_cost` | linear | Ability.FinalPsyfocusCost |
| `entropy_gain` | linear / 100 | AbilityDef.EntropyGain (before PsychicEntropyGain) |
| `effect_duration` | ticks | AbilityDef.EffectDuration for the user (Ability_Duration seconds), 0 for a pack or a drug |
| `is_drug` | flag | a carried combat drug (ai's usable_drugs: go-juice, yayo) |
| `target_mode` | one_hot | `self` (no target: AbilityDef.targetRequired false, a self pop), `pawn_enemy`, `pawn_ally`, `pawn_any` (a pawn target whose effects all harm, all help, or neither), `cell` (targetParams.canTargetLocations), `dual_pawn_to_cell` (a WithDest comp with destination Selected: Skip) |
| `effects` | multi_hot | `damage`, `stun`, `debuff`, `buff`, `teleport_or_jump`, `wallraise`, `smoke`, `shield_bubble`, `invisibility`, `berserk`, `spawn_turret`, `firefoam` (env/usable.hpp maps each effect comp; a skip also stuns; a jump ability's verb is teleport_or_jump; a drug is a buff) |

The rows: of the pawn's usable things (its covered abilities in
Pawn_AbilityTracker.AllAbilitiesForReading order, its own then its
primary's CompEquippableAbility, then its pack verbs in worn order, then its
combat drugs in inventory order), those with a legal use first, then those available, then the
rest, each group in that order, the first eight. An ability whose cast is
not wholly ported, or that has no effect of the list (the solar pinhole), is
hidden.

`ability_cell` (v2's family, 32 rows: the cells a Use ability may target,
env/ability_cells.hpp; only the generators the pawn's usables need run):

| Field | Transform | Value |
| --- | --- | --- |
| `pos` | rel_pos | the cell |
| `generators` | multi_hot | `self`, `enemy`, `beside_enemy`, `cluster`, `fire_line`, `beside_ally`, `choke`, `flank`, `beyond_wall`, `candidate` (ability_cells.hpp describes each) |
| `reachable`, `travel_ticks` | flag, ticks | the travel flood's cost from the pawn, as a candidate's; unreached is 0 and 0 |
| `standable`, `occupied` | flag | GenGrid.Standable; a standing pawn other than the deciding one on it |
| `cover`, `enemy_los` | linear, log1p | as a candidate's |
| `enemies_near`, `allies_near` | linear / 4 | standing enemies, and standing teammates with the pawn, within the largest effect radius of the pawn's area usables |
| `has_enemy`, `nearest_enemy_distance`, `has_teammate`, `nearest_teammate_distance` | flag, log1p | as a candidate's |
| `in_smoke`, `in_friendly_turret_arc`, `in_hostile_turret_arc` | flag | blind smoke on it; a turret of that relation that shoots now can hit it |

Invisibility: an enemy whose psychological invisibility hides it from the
deciding pawn (world's `hidden_by_invisibility`: invisible and the observer
hostile to it) is in no row, no pair feature, no candidate's score, no
target space and no count; a teammate's invisibility shows in its row.

`actions`: `kinds` (`continue`, `idle`, `move`, `attack`, `use_ability`) at
`kind_offset` 0, the Move entries per candidate row at `move_offset` 5
(`move_size` 32, `move_family` `candidate`), the Attack options at
`attack_offset` 37 (`attack_size` 80): option = target slot * 2 + verb slot,
with `verb_slots` (`primary`, `melee`) and `attack_target_slots` naming the
families of the target slots (enemy rows 0 to 15, structure rows 16 to 31,
cell target rows 32 to 39). Then Use ability: `ability_offset` 117
(`ability_size` 8, one per ability row: some use is legal),
`ability_target1_offset` 125 (8 rows of `ability_target1_size` 64 first
targets: `ability_target1_slots` name them, 0 the pawn itself, 1 to 15 the
teammate rows, 16 to 31 the enemy rows, 32 to 63 the ability cell rows;
index row * 64 + slot) and `ability_target2_offset` 637 (8 rows of
`ability_target2_size` 32 destinations, the ability cell rows, for a
dual-target row and all 0 for any other; index row * 32 + cell). Kind 4 is
legal when any row is.

Every first target and destination is the usable's own legality query
(`combat::cast_refusal`, `combat::pack_use_refusal`, ai's `drug_use_refusal`),
the check its use entry point runs. A dual-target row's destinations depend on its first target
(Skip measures its range and line of sight from the thing it moves), and the
mask holds one destination set per row: for each first target t the query
accepts, D(t) is the destinations it accepts with t; the row allows the D(t)
held whole by the most first targets times its size (the earlier slot on
ties) and every first target whose D holds it, so every pair the mask allows
is legal, and a legal pair outside the sets is masked.

## rwsim-obs-schema-3 (schema v3_ce)

`schema_json(ObservationSchema::v3_ce())`, the golden copy at
`sim/env/tests/data/schema_v3_ce.json`: the schema of an env of the Combat
Extended ruleset (`ObservationSchema::of`: the loaded pack set's ruleset
decides). Top level as v2's: `format` (`rwsim-obs-schema-3`), `version` (3),
`feature_size` (6858 floats), `token_mask_size` (141 bytes),
`action_mask_size` (973 bytes), `v2` (v2's sizes: 6256, 139, 893),
`families`, `actions`, `candidate_generators`, `ability_cell_generators`,
`ability_target_modes` and `ability_effect_families`. Each family has v2's
members with `v2` (its v2 `max_rows`, `width`, `feature_offset` and
`mask_offset`) in place of `v1`, and each field `since_version` (1, 2 or 3)
and `v2_offset` (its column in the v2 row, -1 for a Combat Extended field)
in place of `v1_offset`.

| Family | Rows (v2) | Width (v2) | Combat Extended fields |
| --- | ---: | ---: | --- |
| self | 1 | 81 (70) | 11 |
| context | 1 | 36 (36) | none |
| verb | 4 (2) | 37 (23) | 14 columns, aim_mode's four and 10 |
| teammate | 15 | 95 (88) | 7 |
| enemy | 16 | 97 (86) | 11 |
| structure | 16 | 37 (34) | 3 |
| hazard | 8 | 27 (27) | none |
| cell_target | 8 | 9 (9) | none |
| candidate | 32 | 45 (41) | 4 |
| ability | 8 | 38 (34) | 4 |
| ability_cell | 32 | 31 (31) | none |

### Schema v3_ce and v2

Every v2 field comes first in its family, in v2 order, at its v2 column with
its v2 width, transform, scale and labels; Combat Extended's fields follow
(`since_version` 3). A trainer's weight surgery (the CE brain warm-started
from the vanilla one) reads the v2 columns from `v2_offset` and each family's
`v2` layout; the Combat Extended columns start at zero weight.
`project_observation(v3_ce, v2, ...)` maps an observation onto v2: every
field of v2 as v3_ce wrote it, the verb rows by the verb they use (v2's
primary row is the first present of v3_ce's three ranged rows, the aimed
shot's when the gun offers it, its melee row v3_ce's melee row), an Attack
option of v2's
primary verb legal when one of v3_ce's three ranged options at that target
is, the melee option and the other parts as they are.

Ranged weapons include beams, flames and sprays. For a beam or a Scorcher's
flame attack, the summary uses the damage definition's base damage and
penetration. Fixed total beam damage depends on the actual path and has no
per-cell value before targeting. Firefoam's extinguishing power contributes
zero hit damage. Held and spare weapons both use their own range multiplier.

### The v2 fields under Combat Extended

Each v2 field keeps its definition; where it reads a rule Combat Extended
replaces, it reads Combat Extended's:

- `armor_sharp`, `armor_blunt`, `armor_heat` (self, enemy): the gear tab's
  overall armor, which under CE is CombatExtended.ITab_Inventory's: the
  average over the body parts of its armor cache (the outside parts covering
  at least 0.1, the breathing and sight parts) by their coverage of each
  part's ArmorUtilityCE.PartialStat of the pawn and of its worn apparel (a
  worn CE shield's rating where its ShieldDefExtension covers the part), in
  mm RHA, MPa and the heat share.
- The verb rows (`burst_shots`, `armor_penetration`, `dps`) and the weapon
  summary of the teammate and enemy rows (`weapon_burst_shots`,
  `weapon_ranged_dps`, `weapon_armor_penetration`, `melee_armor_penetration`):
  the burst is Verb_ShootCE.ShotsPerBurst of the gun's fire mode (and the DPS
  with it); a ranged penetration is the loaded round's CE penetration of its
  damage's category (sharp in mm RHA, else blunt in MPa, times the gun's
  RangedWeapon_ArmorPenetrationMultiplier: ProjectileCE.PenetrationAmount at
  full speed); a melee penetration is the melee slot verb's
  Verb_MeleeAttackCE penetration of its damage's category (CE's
  MeleeArmorPenetration stat only displays its tools').
- The ranged verb rows' `warmup`, `dps` and `accuracy_touch` to
  `accuracy_long`, each in its row's aim mode, and the weapon summary's
  `weapon_warmup`, `weapon_ranged_dps` and `weapon_accuracy_touch` to
  `weapon_accuracy_long`, in the aim mode the gun holds (CompFireModes'
  CurrentAimMode; snapshots for a gun without the comp), for a Combat
  Extended launch verb (combat/ce_shooting.hpp, "What CE expects of a
  shot"):
  - the warmup is a new attack's ticks to its first shot: the verb's warmup
    plus, for a shot that aims (Verb_ShootCE.ShouldAimFor: a hunting
    shooter aims, a moving or suppressed one does not, else the aimed shot
    does), WarmupComplete's aim at a target half the effective range away,
    (int)Lerp(30, 240, distance / 100) ticks;
  - the DPS is the damage times ShotsPerBurst per second of sustained fire
    at one still target: each repeated cast keeps RecalculateWarmupTicks'
    share of its warmup and of its aim (the larger of the mode's least,
    SuppressFire 0.1, else 0.25, and the last burst's expected recoil over
    45 degrees; all of it for a gun with CompAmmoUser but no magazine), then
    the cooldown and the burst's intervals;
  - the accuracies are the burst's hit chance (below) at 3, 12, 25 and 40
    cells (the vanilla stats' distances, which CE's guns do not have)
    against a standing humanlike square to the line in the open, aimed at
    the middle of GetTargetHeight's lower band, without light, weather,
    smoke, cover, lead or range error: the shooter's own accuracy with the
    gun in the mode.
- The hit chances (`my_hit_chance`, `their_hit_chance` of the enemy and
  candidate rows) of a Combat Extended launch verb: the share of a burst in
  the gun's aim mode expected to hit, from the laws CE draws a shot's errors
  from, with no draw (combat's `burst_hit_chance`; docs/ARCHITECTURE.md,
  "Combat Extended as the env observes it", has the derivation): sideways
  the sway's sine (SwayAmplitudeFor the mode) under the spread, the aim
  point's circle and a moving target's lead, within the target's box width
  across the line; up the quarter sway, the spread and the range error's
  rise along the arc, from the aim height (GetTargetHeight) within the
  target's span above the highest cover on the line
  (GetHighestCoverAndSmokeForTarget); each later shot's recoil at its mean
  and variance, averaged over ShotsPerBurst. An enemy row's needs CE's line
  (Verb_LaunchProjectileCE.CanHitTargetFrom) from where each stands; a
  candidate's the game's shot line (Verb.TryFindShootLineFromTo, as v2's),
  from the cell for mine and to the cell for theirs, with the deciding pawn
  crouched on the cell as it would hold or shoot there (Wait_Combat and
  AttackStatic are CE's crouch jobs: a humanlike rises only to the cover
  around it, CollisionVertical's crouch height). CE's own estimate
  (ShiftVecReport.HitChance, the shot tooltip's) overstates the shots CE
  fires two to five times and is not used. A launch verb that is not CE's
  keeps ShotReport.HitReportFor's chance, which CE leaves in the game (its
  target finder, NonSnapAttackTargetFinder, reads it).
- `my_dps`, `their_dps` and the down model (`shots_to_down_them`,
  `shots_to_down_me`): the **penetration share** (below) in place of
  ArmorUtility.ApplyArmor's expected share.
- `hazard`: Combat Extended's explosive rounds (a ProjectileCE with an
  explosionRadius), in flight (the flight left plus explosionDelay) or landed
  (ProjectileCE_Explosive's ticksToDetonation).
- `incoming_fire_dx`, `incoming_fire_dz`: Combat Extended's rounds count (a
  ProjectileCE's intended target, launcher and OriginIV3).
- `ready_abilities_count` counts the Reload and SwitchAmmo rows' usables.

### The Combat Extended fields

Every field is 0 where its subject is absent (no CompSuppressable, no gun
with CompAmmoUser).

`self` (after v2's `incoming_fire_dz`):

| Field | Transform | Value |
| --- | --- | --- |
| `suppression_frac` | linear / 10 | CompSuppressable.currentSuppression over SuppressionThreshold: 1 suppressed, 10 hunkering (at most 20, for a pawn whose threshold is 0) |
| `is_crouching` | flag | CE_Utility.IsCrouching: a crouch job (JobDefExtensionCE.isCrouchJob) lowers the body behind cover |
| `is_hunkered` | flag | CompSuppressable.IsHunkering |
| `mag_frac` | linear | the primary gun's CompAmmoUser CurMagCount over MagSize (0 without a magazine) |
| `reserve_ammo_frac` | log1p | the rounds of the gun's ammo set the pawn carries (CompAmmoUser.MagsLeft's count, a count of rounds) over MagSize: the magazines carried, a round counting as one for a gun without a magazine |
| `is_reloading` | flag | the current job is Combat Extended's ReloadWeapon |
| `reload_ticks_left` | log1p / 60 | the ticks the reload's wait toil has left (JobDriver_Reload's first toil), 0 outside it |
| `carry_bulk_frac` | linear | CompInventory's bulk over the CarryBulk stat |
| `aim_sway` | linear / 10 | Verb_ShootCE.SwayAmplitude of the primary gun now, in degrees (its aim mode and the pawn's suppression move it) |
| `armor_sharp_rha` | linear / 20 | the overall sharp armor above, in mm RHA |
| `armor_blunt_mpa` | linear / 100 | the overall blunt armor above, in MPa |

`teammate` and `enemy` (after v2's fields): `suppression_frac`,
`is_crouching`, `is_hunkered`, `mag_frac`, `is_reloading`,
`armor_sharp_rha` and `armor_blunt_mpa` as self's, of the row's pawn. An
enemy row adds, "me" the deciding pawn and "them" the row's:

| Field | Transform | Value |
| --- | --- | --- |
| `can_penetrate_them_sharp`, `can_penetrate_them_blunt` | linear | the penetration share of my main hit's sharp (blunt) penetration against their sharp (blunt) armor; 0 without a main hit |
| `they_can_penetrate_me_sharp`, `they_can_penetrate_me_blunt` | linear | theirs against mine |

The **penetration share** (`ce_damage_share`): over the parts of the
victim's armor cache, weighted by their coverage, the share of a hit's damage
ArmorUtilityCE lets through the part's summed rating: a sharp hit none where
the rating exceeds its penetration (TryPenetrateArmor deflects it; the
blunt hit a deflection makes is left out), else TryPenetrateArmor's damage
multiplier, clamp01((penetration - rating) / penetration), 1 for a
penetration of 0; an ambient hit (heat, electric:
DamageDefExtensionCE.isAmbientDamage) GetAmbientPostArmorDamage's 1 plus the
penetration less the rating, clamped to [0, 1]. A main hit is the down
model's: the primary gun's loaded round (combat's `round_penetration`), else
the melee slot's blow (`melee_penetration`).

`verb` (four rows, after v2's `accuracy_long`): the rows are the Attack's
verb slots, `aimed_shot`, `snapshot`, `suppress_fire` and `melee`. A CE
gun offers the modes in CompFireModes.AvailableAimModes. Without the comp,
only `snapshot` is available. RimWorld ranged attacks that CE leaves intact,
including the Tesseron's beam, also use `snapshot` and require no aim change.

Each ranged row holds the primary verb's v2 columns with `warmup`, `dps`
and accuracies for that aim mode. The held mode supplies the same values in
the weapon summary. Fire mode determines `burst_shots` across all aim modes.
The melee row holds the melee verb's values when the pawn has one.

| Field | Transform | Value |
| --- | --- | --- |
| `aim_mode` | one_hot (`aimed_shot`, `snapshot`, `suppress_fire`, `melee`) | the row's verb slot |
| `penetration_rha`, `penetration_mpa` | linear / 20, linear / 100 | the loaded round's armorPenetrationSharp and armorPenetrationBlunt times the gun's RangedWeapon_ArmorPenetrationMultiplier; the melee row's Verb_MeleeAttackCE.ArmorPenetrationSharp and ArmorPenetrationBlunt |
| `suppression_power` | log1p / 100 | the suppression one burst adds to a pawn it flies past before the pawn's armor and Suppressability: ProjectileCE.ApplySuppression's damageAmountBase times suppressionFactor and airborneSuppressionFactor (a blast without explosionRadius: its CompExplosiveCE's damageAmountBase), times AddSuppression's SuppressionMultiplier 2, for each pellet of each shot |
| `ammo_cost_per_burst` | log1p | the rounds one burst spends: ShotsPerBurst times the set's ammoConsumedPerShot times the verb's ammoConsumedPerShotCount, a round a shot without a magazine |
| `recoil_per_shot` | linear / 4 | Verb_LaunchProjectileCE.RecoilAmount |
| `pellet_count_log` | log1p | pelletCount less one: ln(pelletCount) |
| `shrapnel_flag` | flag | the round has CompProperties_Fragments |
| `emp_flag` | flag | the round's damage or a secondary damage is DamageDefOf.EMP |
| `incendiary_flag` | flag | the round's damage or a secondary damage has Combat Extended's Heat armor category |
| `has_ammo_for_burst` | flag | the magazine holds a burst's rounds (the carried rounds of the set, for a gun without one); 1 for melee and for a gun without CompAmmoUser or the ammunition system |

`structure` (after v2's `can_melee_now`):

| Field | Transform | Value |
| --- | --- | --- |
| `cover_height` | linear / 2 | CollisionVertical's top: WallCollisionHeight 2 for a full building, the fillPercent of partial cover, nothing for an open door |
| `is_embrasure` | flag | the building stops movement but not the shots over its top: impassable with partial fillage (CE_Embrasure, 0.7 high; also the ancient barriers and containers) |
| `blocks_standing_only` | flag | partial cover (not a plant) lower than the deciding pawn's standing shot height (its body's height times BodyRegionMiddleHeight 0.85): a pawn standing beside it fires over it, and it covers a standing pawn's lower body only |

`candidate` (after v2's `avoid_weight`):

| Field | Transform | Value |
| --- | --- | --- |
| `crouch_cover_height` | linear / 2 | the highest partial cover (not a plant) among the cell's eight neighbours, which a crouch on the cell rises to (CollisionVertical.CalculateHeightRange); 0 without one |
| `embrasure_fire_flag` | flag | an embrasure (`is_embrasure`) stands among the cell's eight neighbours |
| `suppression_exposure` | linear | the DangerTracker's danger at the cell (DangerAt: the ticks of danger left over 300), what CE's run for cover avoids |
| `safe_reload_cell_flag` | flag | no enemy row sees the cell (`enemy_los` 0) and no danger lies on it |

`ability` (after v2's `effects`):

| Field | Transform | Value |
| --- | --- | --- |
| `is_reload`, `is_ammo_switch` | flag | the row is the Reload or a SwitchAmmo |
| `alt_penetration_rha`, `alt_penetration_mpa` | linear / 20, linear / 100 | the penetration of the round the use loads, from the gun: the selected round for Reload, the round switched to for SwitchAmmo |

The **Reload and SwitchAmmo rows** are Combat Extended's ammunition through
Use ability (env/usable.hpp), Command_Reload's options for the primary gun,
both on the pawn itself (first target 0, no destination; `target_mode`
self, no effect family, no charges). Reload, for a gun with a magazine, is
legal when CompAmmoUser.TryStartReload starts the ReloadWeapon job now: the
pawn is the gun's wielder, it has a round to load once the magazine is
unloaded (one it carries of the set, or the magazine's own going back), a gun
loading a round at a time does not hold a full magazine of the selected
round, and no reload job runs or started this tick; it reloads a full
magazine as the game's Reload does. Its use is TryStartReload, its
`warmup_ticks` the reload's first wait (JobDriver_Reload). A SwitchAmmo row
stands for each round of the gun's set the pawn carries but the selected one
(Command_Reload's menu, `ammo_options`), legal while the pawn wields the gun;
its use selects the round, then with autoReloadOnChangeAmmo reloads (a gun
without a magazine loads the round at once). Under Combat Extended the turret
pack (Verb_ShootCEOneUseStatic) is the spawn_turret pack it is in v2, and the
marine grenadier and phoenix armors' launchers (Verb_LaunchProjectileStaticCE)
are pack rows of effect damage aiming at a cell or a pawn; Anomaly's flare and
deadlife packs launch rounds whose cast is not ported and are no row.

### The v3_ce action mask

`kind` (offset 0, 5), `move` (5, 32), `attack` (37, 160: target slot * 4 +
verb slot, `verb_slots` `aimed_shot` 0, `snapshot` 1, `suppress_fire` 2,
`melee` 3, over v2's target slots), `ability` (197, 8), `ability_target1`
(205, 8 * 64) and `ability_target2` (717, 8 * 32): 973 bytes. An Attack
option is the env's target rules (v2's: no downed pawn or disabled threat,
no friendly or indestructible structure, a melee target inside the allowed
area) and the legality query of its way to attack for the pawn and the target
now (combat's Combat Extended query: the aim mode offered, Verb.Available, a
gun that can fire now, a cell target only for a verb that takes cells, a shot
line; melee a usable melee verb and reach; never a hunkering pawn). A ranged
option sets its aim mode on the gun (AI_Utility.TrySetAimMode, as the
CompFireModes gizmo does) when its intent stands (applied, or equal to the
current one) and attacks with the primary verb; a new mode on the same
target keeps the job, which reads the mode at its next shot. Use ability is
v2's.

## rwsim-obs-schema-4 and rwsim-obs-schema-5 (schemas v4 and v4_ce)

Combat mechanoids use Unshackled, including a 30-tick decision floor and
zero execution noise. The simulator presents legal actions to the policy
caller, which owns its action sampling. Humanlike scaling adjusts the seat's
execution parameters while the model reads actual combat capabilities from
the existing observation fields.

`schema_json(ObservationSchema::v4())` and `schema_json(ObservationSchema::v4_ce())`,
the golden copies at `sim/env/tests/data/schema_v4.json` and
`schema_v4_ce.json`: the opt-in schemas an env observes when its config
names them (`observation_schema`). v4 is v2 with the healing and weapon
order fields appended to its families, for the vanilla ruleset; v4_ce is
v3_ce with the same fields appended after Combat Extended's, for that
ruleset. An env without the member observes v2 or v3_ce byte for byte as
before.

The names and numbers follow v3_ce's: a schema is named for the newest
fields it holds (`v4`), with `_ce` for the Combat Extended one, and each
`rwsim-obs-schema-N` document names one layout, its `version` the same N.
v4 is `rwsim-obs-schema-4` (version 4); v4_ce, the second layout of the
generation, `rwsim-obs-schema-5` (version 5), so a reader that knows a
layout by its version (the replay's `action_schema`, the viewer's attack
options, a checkpoint's schema) still needs nothing else. The appended
fields carry `since_version` 4 in both: the version that added them.
Python's `Schema.name` gives the name.

Top level as v3_ce's, the base's sizes under the base's name: v4's `v2`
(6256, 139, 893), v4_ce's `v3_ce` (6858, 141, 973). Each family has the
base's layout under the same key (`v2`, `v3_ce`), each field `since_version`
and its column in the base row, `v2_offset` in v4 and `v3_ce_offset` in v4_ce
(-1 for a v4 field). Every base field comes first in its family, at its
base column with its width, transform, scale and labels; the v4 fields
follow. The action layout is the base's: v4's 893 bytes, v4_ce's 973, the
healing and weapon usables being Use ability rows.

| Family | v4 width (v2) | v4_ce width (v3_ce) | v4 fields |
| --- | ---: | ---: | --- |
| self | 75 (70) | 86 (81) | 5 |
| teammate | 89 (88) | 96 (95) | 1 |
| ability | 45 (34) | 49 (38) | 9, 11 columns |
| ability_cell | 37 (31) | 37 (31) | 6 |
| every other family | as v2 | as v3_ce | none |

v4 holds 6556 floats, v4_ce 7158.

### Power infrastructure

All policy layouts can use the existing structure slots to attack exposed
hostile generators, batteries and conduits connected to active hostile
turrets. The power targets use the existing `power_or_explosive` bit. They
rank after turrets and path blockers, then before doors and other structures.
Distance squared from the observer and Thing ID break ties. A grenade may
target the cell of a displayed power structure after its ordinary enemy
cells. The same masks check each attack's range, sight and reachability.

`v4_power` (version 6) and `v4_ce_power` (version 7) append four columns
to each structure row. Both use `since_version` 6. Their base layouts
are `v4` and `v4_ce` respectively. Token and action mask sizes stay the same
and the feature sizes are 6620 and 7222.

| Field | Transform | Value |
| --- | --- | --- |
| `power_role` | one_hot | producer, battery or transmitter for an eligible hostile power target |
| `powered_defenses` | log1p | number of powered hostile turrets capable of engaging on that target's net |

Other structure rows have zero in all four columns. The shared target rows,
fields and masks project back to the base layout.

### The healing fields

Every field is 0 where its subject is absent (no medicine, no hemogen gene,
no fire), and every value is finite.

`self` (after the base's last field):

| Field | Transform | Value |
| --- | --- | --- |
| `medicine_count` | linear / 5 | the medicine in the pawn's inventory (ThingDef.IsMedicine), the stacks' counts summed: what HealthAIUtility.FindBestMedicine searches for a field tend |
| `medicine_potency` | linear | the highest MedicalPotency among it (herbal 0.6, industrial 1, glitterworld 1.6) |
| `medical_tend_skill` | linear / 20 | the Medicine skill's level (SkillRecord.GetLevel with aptitudes, 0 when totally disabled), which MedicalTendQuality and MedicalTendSpeed read |
| `is_on_fire` | flag | a Fire attached to the pawn (AttachmentUtility.GetAttachment) |
| `hemogen` | linear | Gene_Resource.Value of its Gene_Hemogen (0 to its maximum, 1 for a sanguophage): Coagulate's resource |

`teammate` (after the base's last field): `is_on_fire`, as self's, of the
row's pawn.

`ability` (after the base's last field):

| Field | Transform | Value |
| --- | --- | --- |
| `effects_v4` | multi_hot | `heal_or_tend` (Coagulate, the field tend), `extinguish_fire` (beating a fire), `carry_downed` (carrying a downed teammate): the effect families v4 adds, in a field of their own after v2's `effects`, whose columns stay |
| `hemogen_cost` | linear | CompProperties_AbilityHemogenCost.hemogenCost (Coagulate and the piercing spine 0.2, the longjump 0.05), 0 for a usable that spends none |

`ability` then shows the weapon orders (below), and `ability_cell` the
weapons on the ground:

| Field | Family | Transform | Value |
| --- | --- | --- | --- |
| `is_weapon_switch` | ability | flag | the row switches to a weapon the pawn carries |
| `is_weapon_pickup` | ability | flag | the row is the Equip order on a weapon on the ground |
| `is_pickup_to_inventory` | ability | flag | the row picks up a spare through Combat Extended or Simple Sidearms |
| `generators_v4` | ability_cell | multi_hot | `weapon`: the generators v4 adds, after v2's `generators`, whose ten columns stay; the `weapon` generator proposes the cells weapons lie on that walking reaches, nearest first |
| `has_weapon` | ability_cell | flag | a weapon (an item with CompEquippable) lies on the cell |
| `weapon_ranged` | both | flag | the weapon is ranged (ThingDef.IsRangedWeapon): the switch's carried weapon on an ability row, the cell's weapon on an ability cell row |
| `weapon_range` | both | linear / 40 | its primary verb's range (VerbProperties.range), 0 for a melee weapon |
| `weapon_dps` | both | log1p | its damage per second by its own stats: a gun's projectile damage for the weapon (ProjectileProperties.GetDamageAmount; under Combat Extended the loaded round's, else the selected one's) times its burst, over the verb's warmup, its RangedWeapon_Cooldown and the burst's intervals; a melee weapon's StatWorker_MeleeAverageDPS formula with no wielder (vanilla's under both rulesets) |
| `weapon_armor_penetration` | both | log1p | the same weapon's armor penetration: a gun's projectile's (ProjectileProperties.GetArmorPenetration; under Combat Extended the round's sharp penetration in mm RHA for a sharp damage type, else its blunt one in MPa); a melee weapon's StatWorker_MeleeAverageArmorPenetration formula with no wielder |

Each weapon field is 0 on a row that is no weapon order, and on a cell
without a weapon.

`hemogen` and `hemogen_cost` go beyond the specification's list: Coagulate,
the one new ability row, spends hemogen, and with the pool on the self row
and the cost on the ability row the row reads as a psycast's does
(`psyfocus`, `psyfocus_cost`) instead of only through `available_now`.
`carry_downed` is the third new effect bit: a carry row has no effect of v2's
list, and without its bit its row would show only its target mode. The other
fields are the specification's (SIM-COMBAT-HEALING-AND-MICRO 2.3 item 4).
Each base field keeps its base definition: `ready_abilities_count` counts the
base schema's usables, so a v4 observation's base columns are the base
schema's values (`rwsim_env_tests "golden v4"` checks that the projection
equals the base observation at every checkpoint).

### The healing usables

The ability rows of a v4 or v4_ce decision add four healing usables (env/usable.hpp),
each a Use ability row whose mask is its own legality query and whose use is
its own entry point, as the drug, pack and Reload rows are built:

| Row | `target_mode`, `effects_v4` | First targets (destinations) | Query; use |
| --- | --- | --- | --- |
| field tend | `pawn_ally`, `heal_or_tend` | the pawn itself (slot 0) and the teammate rows | ai's `field_tend_refusal`; `order_field_tend` |
| Coagulate | `pawn_ally`, `heal_or_tend` | every slot its cast accepts: the teammate rows (it cannot target its caster) | combat's `cast_refusal`; `queue_casting_job` |
| beat fire | `pawn_ally`, `extinguish_fire` | the teammate rows | ai's `beat_fire_refusal`; `order_beat_fire` |
| carry | `dual_pawn_to_cell`, `carry_downed` | the teammate rows (the ability cell rows) | ai's `carry_to_cell_refusal`; `carry_to_cell` |

- **Field tend** (FloatMenuOptionProvider_DraftedTend's order): listed when
  the pawn or a teammate row has a hediff needing tending. Its charges are
  the medicine the pawn carries (`uses_charges` 1, `charges_left` 1 while it
  carries any, 0 when it tends without), and its `warmup_ticks` one treatment
  of its first allowed patient's plan (`field_tend_plan`: (int)(600 /
  MedicalTendSpeed) for a tend, (int)(60 / MedicalTendSpeed) for Combat
  Extended's stabilize; a tend's when no patient is allowed). Its
  `available_now` is the doctor's own checks: able, in no mental state,
  capable of Manipulation, the Doctor work type enabled (Caring). The query
  is the game's: any tendable hediff qualifies, a downed patient of any
  faction, a standing one of the colony; a self tend needs selfTend (below).
  Under Combat Extended the same row stabilizes where CE's order does
  (another pawn's bleeding wound, with medicine found).
- **Coagulate** (CompAbilityEffect_Coagulate): v2 and v3_ce hide it, since no
  effect family of theirs names its tend. Its query is the game's
  Verb_CastAbilityTouch: no range and no reach test, so an ally out of reach
  is a legal target (its job, CastAbilityOnThingMelee, walks to touch it);
  the HemogenCost comp refuses a caster without the hemogen.
- **Beat fire** (FloatMenuOptionProvider_PutOutFireOnPawn's order): listed
  when a teammate row burns. The pawn's own fire offers no order in the game
  (the option cannot target its pawn; its BurningResponse subtree puts it
  out, whoever controls it), so the self slot is no target and the row is not
  listed for the pawn's own fire alone. Any reachable burning ally is a
  target, adjacent or not, as in the game.
- **Carry** (the drafted carry: FloatMenuOptionProvider_CarryPawn, a
  shift-queued Go here, the Drop command): listed when a teammate row is
  downed. Its destinations are the ability cells of the `candidate`
  generator (the Move candidates: cover, retreat, a teammate's side), and the
  mask follows the dual-target rule of the action mask; the destination
  checks do not read the takee (a standable cell within 2.9 of the cell, not
  the carrier's own, reachable), so every allowed pair is legal. The use
  picks the teammate up, walks it to the cell and drops it there (the first
  free cell around the carrier).

The drafted orders are offered on the pawn's own team: a player may also
tend or carry off a downed enemy, which the enemy rows leave out. Each order
is playerForced, so the pawn runs it outside the env's insert and decides
again once it ends.

### The weapon usables

A v4 or v4_ce decision lists the player's weapon orders after the drafted
orders (ai/equip.hpp), each a Use ability row its own query masks:

| Row | `target_mode` | First targets | Query; use |
| --- | --- | --- | --- |
| switch, one per carried weapon (`is_weapon_switch`) | `self` | the pawn itself | ai's `switch_weapon_refusal`; `order_switch_weapon` |
| pick-up (`is_weapon_pickup`) | `cell` | the ability cell rows a weapon lies on | ai's `equip_refusal`; `order_equip` |
| inventory pickup (`is_pickup_to_inventory`), CE or Simple Sidearms | `cell` | the same | ai's `pick_up_refusal` and `order_pick_up` |

- **Switch**: a row for each weapon the pawn's inventory holds, in its
  order, showing that weapon. Under the vanilla ruleset the gear tab has no
  equip button, so the switch is the player's two inputs: the gear tab's
  drop of the carried weapon (ITab_Pawn_Gear.InterfaceDrop: at once, near
  the pawn, not forbidden) and the Equip order on it, which the query checks
  where the drop will put it; the drop lands on the pawn's own cell when it
  is free, so the Equip job arrives at once and the switch completes inside
  the order, the held gun left on the ground (MakeRoomFor). Under Combat
  Extended it is the gear tab's Equip, CompInventory.TrySwitchToWeapon: the
  pawn's jobs stop, the held gun goes into the inventory when it fits, else
  to the ground, and the carried weapon is equipped at once.
  With [Simple Sidearms](scenario.md#simple-sidearms-and-run-and-gun)
  enabled, either ruleset uses the immediate inventory swap and preserves
  the ongoing job when drawing another gun. CE and Simple Sidearms mask
  a switch to an interchangeable item from the same stack, such as another
  frag grenade. Two guns of the same type remain separate choices. CE also
  masks a switch if it would immediately stow the chosen gun for lack of
  compatible ammunition.
- **Pick-up** (FloatMenuOptionProvider_Equip): listed when a weapon lies on
  the map; its targets are the cells of the `weapon` ability cell generator.
  The order unforbids the weapon (forbidden is no refusal: the option sets
  it allowed) and the Equip job walks to it and equips it, dropping the held
  weapon where the pawn stands. Refused for a weapon biocoded for another
  pawn, a burning one, one the pawn cannot reach, or a pawn incapable of
  violence, of shooting (a gun) or of manipulation.
- **Inventory pickup** walks to the weapon and takes one without replacing
  the primary. CE uses its own weight and bulk limits. With Simple Sidearms
  on the vanilla ruleset, the Basic preset checks available slots, single
  weapon weight and free carrying capacity. Vanilla alone offers no such
  pickup on the home map.

v2 and v3_ce list none of them, and their bytes do not move: the weapon
generator runs only for a pick-up row.

Where the specification (SIM-COMBAT-HEALING-AND-MICRO 2.1 to 2.3) and the
game differ, the rows follow the game: the field tend takes any hediff
needing tending, not only a bleeding injury, and hits do not interrupt it (a
new order or a downing does); Coagulate cannot target its caster, has no
range (its job walks to touch the target), warms up 1 s and tends every
tendable wound at a quality drawn from 0.4 to 0.8, not 0.65 to 1.0; the
pawn's own fire is its BurningResponse's, so the beat targets a burning
teammate, adjacent or not, never the pawn itself; and the carry drops its
teammate on the first free cell around the carrier once it reaches the
chosen cell, a Move candidate (cover or retreat), not only an adjacent
cover cell.

A pawn the policy or a bot controls is a player's drafted pawn with
Pawn_PlayerSettings.selfTend on: the env turns it on for those pawns in every
env, which moves no byte of v2 or v3_ce (only the field tend reads it;
`rwsim_env_tests "healing: a controller's pawns"` plays a fight with it on and
off). The vanilla AI is unchanged.

### Projections

`project_observation(v4, v2, ...)` and `project_observation(v4_ce, v3_ce,
...)` copy every base field by name to its base column, row by row, and the
action mask's parts: a policy of the base schema reads a v4 env through the
projection. The projected observation equals the base schema's observation
of the same state except for the ability rows and cells (v4 lists its
usables among them, and the Use ability kind with them) and, where v4 lists
none of its own usables for the pawn, is the base observation byte for
byte.

## rwsim-replay-4

One fight. The Env records it when `record_replay` is on; `replay_to_json`
writes it and `replay_from_json` reads it. Recording only reads the fight:
the same seed and actions give the same state hashes with and without it.

| Member | Value |
| --- | --- |
| `format` | `"rwsim-replay-4"` |
| `pack` | `source_hash` (the vanilla pack's, docs/data-pack.md; a fight on overlay packs names them in its `scenario`), `game_version`, `assembly_version` |
| `seed` | the fight's seed |
| `scenario` | the `rwsim-scenario-1` document |
| `update_rate_ticks`, `start_tick`, `timeout_ticks` | the run options as the fight used them |
| `action_schema` | Version of the observation layout used for policy action arguments. Vanilla uses 1 and the even schemas from 2 through 12. Combat Extended uses the odd schemas from 3 through 13. |
| `map` | `width`, `height`, `terrain_defs` and `terrain`, `roof_defs` and `roofs` |
| `teams` | per team `name` (its FactionDef), `faction`, `role` (`attacker`, `defender`, `skirmisher`), `seat` (`raider`, `ally`, `colonist`) and `participants` (`pawn`, `controller`, `vip_value`) |
| `things` | every thing on the map at the start but fires, projectiles and explosions, in id order |
| `frames` | per tick that has events, ascending: `tick` and `events` |
| `rewards` | every reward event of the fight, in the order the Env returned them |
| `outcome` | `state` (`running`, `terminated`, `truncated`), `reason` (`none`, `elimination`, `colony_damage`, `timeout`, `truncated`), `end_tick`, `teams` (per team `undecided`, `win` or `loss`) |

The map's `terrain` and `roofs` are run-length pairs `[count, index, count,
index, ...]` over the cells in index order (`z * width + x`), the index into
`terrain_defs` or `roof_defs` (-1 for no roof).

A thing: `id`, `type` (`pawn`, `building`, `item`, `plant`, `corpse`), `def`,
`stuff` (`""` for none), `x`, `z`, `rot` (0 north, 1 east, 2 south, 3 west),
`faction`, `hit_points` and `max_hit_points` (-1 for a pawn), `kind` and
`weapon` (a pawn's PawnKindDef and primary weapon, `""` otherwise).

Two value shapes recur. A target (Verse.LocalTargetInfo) is a thing id, a
cell `[x, z]`, or -1 for none. A counter is a value the game lowers by one
each tick it runs (a stance's ticks left, a stun, a stagger, a turret's
warmup and cooldown); a record holds its value after the record's tick,
either counting (an integer: one less each later tick, not below 0) or held
(`{"held": value}`: it stays, as a stance does while its pawn is stunned or
any counter of a pawn off the map). The recorder writes a counter whenever
its live value leaves what its last record gives, so the value at any tick
is exact: the last record at or before it, less the ticks since unless held.

Events, each with its `type`:

| Type | Members | When |
| --- | --- | --- |
| `pawn` | `id` and, on the first frame all, later only the changed: `x` and `z`, `rot`, `health` (SummaryHealthPercent), `downed`, `dead`, `stance` (`mobile`, `warmup`, `cooldown`), `stance_ticks` (counter: Stance_Busy.ticksLeft, 0 while mobile), `burst` (Verb.burstShotsLeft of the stance's verb while it bursts, else 0), `aim` (target: Stance_Busy.focusTarg, -1 while mobile), `stun` (counter: StunHandler.stunTicksLeft), `stagger` (counter: StaggerHandler.staggerTicksLeft), `stagger_factor` (staggerMoveSpeedFactor of the last stagger), `job` (JobDef, `""` for none), `job_target` (target: the job's targetA), `destination` (target: Pawn_PathFollower.Destination while the pather moves, else -1), `mental` (MentalStateDef, `""` for none), `intent`, `lord` (the Lord owning the pawn, -1 for none), `invisible` (InvisibilityUtility.IsPsychologicallyInvisible); in a fight of the Combat Extended ruleset also its state ("Combat Extended's state", below) | a participant's state, read after each tick and again after each round of decisions the Env applies on it |
| `turret` | `id` and, on its first record all, later only the changed: `active` (Building_TurretGun.Active), `powered` (CompPowerTrader.PowerOn, true without the comp), `stunned` (Building_Turret.IsStunned), `warmup` and `cooldown` (counters: burstWarmupTicksLeft, burstCooldownTicksLeft), `target` (target: CurrentTarget), `battery` (counter: CompMechPowerCell.powerTicksLeft; only for a turret with the comp, the tactical turret) | every turret on the first frame (or at its spawn), then its changes after each tick while it stands |
| `shield` | `id` (the thing carrying the CompProjectileInterceptor) and, on its first record all, later only the changed: `radius` (the comp's radius), `hit_points` and `max_hit_points` (currentHitPoints and HitPointsMax, -1 for a shield without hit points), `active` (CompProjectileInterceptor.Active), `charging` (counter: ChargingTicksLeft, 0 while not charging), `disarmed` (counter: the comp's StunHandler.stunTicksLeft, an EMP's), `expires` (counter: CompDestroyAfterDelay's ticks left, the burnout; only for a thing with the comp) | every shield on the first frame (or at its spawn), then its changes after each tick while it stands; its faction is its thing's |
| `gas` | `gas` (Verse.GasType: `BlindSmoke`, `ToxGas`, `RotStink`, `DeadlifeDust`), `cells` (`[index, density, index, density, ...]`, the cell index `z * width + x` ascending, the density 0 to 255) | the first frame holds every cell with gas; after each tick and each round of decisions, the cells whose density rose or reached 0 since their last record; on each tick divisible by 250 (kGasRecordIntervalTicks, GenTicks.TickRareInterval) every other changed cell |
| `flight` | `id` (the PawnFlyer), `pawn` (the pawn it carries), `origin_x`, `origin_z` (PawnFlyer.startVec on the ground plane), `x`, `z` (destCell, the landing cell), `ticks` (ticksFlightTime), `flying` (ticksFlying when written) | the flyer's spawn (after its `spawn`), and again whenever CheckDestination moves its landing cell; the flyer's `despawn` ends the flight as the pawn lands |
| `effect` | `pawn`, `hediff` (Hediff.loadID), on its first record `def` (HediffDef) and `family` (`buff`, `debuff` or `invisibility`: invisibility for a hediff with HediffComp_Invisibility, debuff for one the game marks bad, buff otherwise, as env/usable.hpp names GiveHediff's), and `ticks` (counter: HediffComp_Disappears.ticksToDisappear) | a participant's timed effect (a hediff with HediffComp_Disappears: the psycasts' PsychicBurden, PsychicInvisibility, PsychicFocus and the like) when it appears, then whenever its count leaves its last record |
| `effect_end` | `pawn`, `hediff` | the timed effect's hediff was removed |
| `spawn` | `thing` (as in `things`) | a thing spawned during the fight (a dropped weapon, a raid arriving later) |
| `despawn` | `id` | a thing left the map: destroyed, dead or gone |
| `death` | `id`, `x`, `z`, `rot`, `spawned` (it died on the map, where the game lays its corpse; rwsim makes no corpse thing), `instigator` (of the killing damage, -1 for none) | Pawn.Kill |
| `shot` | `id`, `def`, `launcher`, `origin_x`, `origin_z`, `destination_x`, `destination_z`, `target` (the intended target, -1 for a cell), `ticks_to_impact`; for a Combat Extended projectile also `kind` (below) | Projectile.Launch, ProjectileCE.Launch |
| `impact` | `id`, `x`, `z` | the projectile left the map where it ended |
| `melee` | `attacker`, `target`, `result` (`hit`, `miss`, `dodge`) | Verb_MeleeAttack.TryCastShot, after its rolls (a hit's damage follows) |
| `beam` | `caster`, `target` (target: the verb's), `x`, `z` (the shot line's source), `hit` (the cell hit as `[x, z]`, -1 when TryGetHitCell found none) | Verb_ShootBeam.TryCastShot, each shot of a beam burst (it launches no projectile) |
| `explosion` | `id`, `x`, `z`, `radius`, `damage` (DamageDef), `instigator` | GenExplosion.DoExplosion |
| `blast` | `id` (the explosion), `cells` (`[x, z, x, z, ...]` in the order affected) | the cells an explosion affected on the tick (Explosion.AffectCell), one event per explosion and tick |
| `fire` | `id`, `x`, `z`, `size`, `attached` (the burning pawn, -1 on the ground), `instigator` | a fire started; it ends with a `despawn` |
| `fire_size` | `id`, `size` | a fire's size changed (its growth every 150 ticks, damage that puts it out), read after each tick |
| `damage` | `victim`, `damage` (DamageDef), `amount` (DamageResult.totalDamageDealt), `instigator`, `hit_points` (the victim's after it, -1 for a pawn), `wearer` (the pawn wearing the damaged apparel, -1 otherwise) | Thing.TakeDamage after the worker; the victim can be worn apparel (ArmorUtility's armor damage carries no instigator) |
| `door` | `id`, `open` | every door on the first frame, then when it opens or closes |
| `lord` | `lord`, `toil` (the LordToil class), `trigger` (the transition's trigger, `""` on the first frame) | every lord on the first frame, then each toil change |
| `ability` | `caster`, `ability` (the AbilityDef), `effects` (its effect families, env/usable.hpp's names), `target` and `destination` (targets) | Ability.Activate once the activation holds, before its effects: every ability use, the policy's, a bot's or the vanilla AI's |
| `decision` | `pawn`, `policy`, `action` (the policy's `kind`, `argument`, `target` and `destination`, the C ABI's arg1 to arg3; null for a bot), `candidate` (only for a policy Move: the picked row's `x`, `z`, `generator` (the one whose proposal made the row) and `generators` (every generator that proposed the cell), env/candidates.hpp's names), `use` (for an executed policy Use ability or a bot's Use ability, described below), `intent` (null for Continue and Use ability) | each policy or bot decision, as the Env applies it |
| `command_error` | `pawn`, `command` (what the decision ordered: the intent's `idle`, `move` or `attack`, or the use's usable kind as `use` names it), `exception` (the message of the game's NullReferenceException) | a policy's or bot's command that raised the game's NullReferenceException as the Env applied it, after its `decision`: the Env logs it and goes on, as the game's UI does with one that escapes a player's command, and what the command did before it stays (rwsim-replay-4 only) |

A decision's `use` records `usable`, `def`, `effects`, `target` and
`destination`. Later action schemas retain all the earlier orders.

| First schema | Orders added | What `def` records |
| --- | --- | --- |
| Base | `ability` (including Coagulate), `pack`, `drug` | AbilityDef, pack apparel or carried drug |
| Combat Extended | `reload`, `switch_ammo` | Gun or new round |
| 4 | `field_tend`, `beat_fire`, `carry` | Medicine or `""` without medicine, for a beat or for a carry |
| 4 | `switch_weapon`, `pickup`, and under Combat Extended `pickup_inventory` | Weapon drawn or picked up |
| 10 | `man_turret`, `target_turret` | The order name |
| 12 | `wear_apparel`, `use_outfit_stand` | Apparel or outfit stand at the target |

An intent has a `kind` (`native`, `idle`, `move`, `attack`, `man_turret`),
`x` and `z` for a Move's cell or an Attack's cell target, `target` for an
Attack's thing or the turret being manned, and `melee` for an Attack
(whether the verb is the melee verb). Rebuilding the
pawns' and turrets' states event by event, the things' hit points from
`damage`, the doors from `door`, the fires from `fire`, `fire_size` and
`despawn` and the map's things from `spawn` and `despawn` gives the fight's
state after any tick and the decisions on it; the replay test checks it
against the live world after every tick of three fights. The shields,
flights, effects and batteries rebuild the same way, and the gas grid from
the `gas` records: exact while a density rises and at 0, at most 249 ticks
late while it falls (GasGrid's dissipation lowers a cell's blind smoke by 4,
2 under a roof, about every 64 ticks), and exact on every tick divisible by
250. A 1v1 duel of about 2,000 ticks writes about 65 KiB; the 5,455 tick
raid_killbox_8v5 fight of docs/eval.md about 610 KiB; a smokepop's cloud of
69 cells adds about 1 KiB per 250 ticks while it lasts.

**Combat Extended's state.** A fight of the Combat Extended ruleset (its
`scenario` names `ruleset` `combat_extended`) adds what its viewer draws; a
vanilla fight writes none of it, so its replay keeps its bytes:

| Where | Members | Value |
| --- | --- | --- |
| `pawn` | `suppression` | CompSuppressable.currentSuppression over SuppressionThreshold (1 suppressed, 10 hunkering; at most 20), 0 without the comp |
| `pawn` | `suppressed`, `hunkered` | CompSuppressable.isSuppressed and IsHunkering (a hunkering pawn cannot attack) |
| `pawn` | `crouching`, `crouch_walking` | CE_Utility.IsCrouching (a crouch job, JobDefExtensionCE.isCrouchJob, lowers the pawn behind its cover: waiting, attacking, reloading) and CompSuppressable.isCrouchWalking |
| `pawn` | `reloading`, `reload` | the current job is CE's ReloadWeapon; counter: the ticks JobDriver_Reload's wait has left, 0 outside it |
| `pawn` | `magazine`, `magazine_size` | the primary gun's CompAmmoUser CurMagCount and MagSize, -1 and 0 without a magazine |
| `pawn` | `aim_mode`, `fire_mode` | the primary gun's CompFireModes: `aimed_shot`, `snapshot` or `suppress_fire`, and `auto_fire`, `burst_fire` or `single_fire`; `""` without the comp |
| `shot` | `kind` | a ProjectileCE (a ThingWithComps, not a Verse.Projectile, so before this state its launches were item spawns): `pellet` for one of a round's pellets (ProjectilePropertiesCE.pelletCount above 1), `fragment` for one a blast threw (CompFragments.FragRoutine, which launches each fragment as its own equipment), `projectile` otherwise; its end is an `impact` |
| a thing (`things`, `spawn`) | `embrasure` | for a building: it stops movement but not the shots over its top (impassable with partial fillage: CE_Embrasure; the observation's `is_embrasure`) |

The CE members of a pawn's first state come all together, and every
participant's first state holds them or none does: a Combat Extended
replay recorded before them reads as one without that state, its
projectiles as spawned and despawned items. The readers refuse them in an
rwsim-replay-3 or -2 replay and in a vanilla fight. A bot's Use ability
(the Combat Extended anchors' reloads, round switches and smoke pops) shows
as the decision's `use`, with no `action`.

The reader refuses an `rwsim-replay-1` replay by name: that format lacked the
counters, targets, destinations, lords, turrets, deaths, blows, beams, blast
cells, fire sizes, candidate rows and the wearer, which cannot be rebuilt
from what it holds, so its fight is recorded again. An `rwsim-replay-3`
replay, the format before the full suite's state, reads as one without it:
no `gas`, `shield`, `flight`, `effect` or `effect_end` event, no pawn's
`invisible` (a pawn reads as visible) and no turret's `battery`. An
`rwsim-replay-2` replay, the format before ability uses, reads as one
without those and without ability uses: it has no `ability` event and no
`use`, and its actions hold a `kind` and an `argument` only. The format
moved to `rwsim-replay-4` rather than growing `-3` because the readers are
strict: a pawn's first state must hold every field of its format, so a
reader tells a replay that lacks `invisible` because of its age from one
that lacks it because of a defect. A pack's use shows as its own events (the
smoke's explosion and gas, the projector's spawn and shield, the jump's
flyer spawn, flight and despawn, the turret capsule's shot and the turret's
spawn with its battery) and, for a policy's use, in the decision's `use`;
the `ability` event is an ability's.

`tools/replay` reads a replay as strictly and draws it: `python3 -m
tools.replay.viewer REPLAY.json -o fight.html` writes a self-contained HTML
player, `python3 -m tools.replay.svg` draws ticks as SVG (docs/ARCHITECTURE.md,
"Replay viewer").

## rwsim-obs-2

JSON Lines. The first line is the header, `{"format": "rwsim-obs-2",
"schema": <rwsim-obs-schema-2>}`; each following line is one policy decision,
in the order the Env asked for them:

| Member | Value |
| --- | --- |
| `tick`, `pawn`, `team` | the decision |
| `families` | per family with rows: `rows` (up to its last present row), `features` (those rows' floats, rows * width, little-endian float32, base64) and `absent` (the rows among them the token mask leaves out, ascending: a verb row sits at its slot, so a pawn without a primary verb, or under Combat Extended without an aim mode, leaves rows before its melee row out; left out when none) |
| `action_mask` | the action mask's bytes, base64 |
| `action` | the policy's answer, `kind`, `argument`, `target` and `destination`; null when it never answered |
| `executed` | the action after the tier's execution noise; null as above |

`fill_observation` writes a record back into a slot's flat buffers exactly
as the policy saw them (zeros past each family's rows, the token mask from
the row counts less the absent rows). `read_observation_log(text, target)` reads `rwsim-obs-2`
and `rwsim-obs-1` (the format before Use ability: its actions hold a `kind`
and an `argument`, its schema is `rwsim-obs-schema-1`) and maps the log onto
the target schema by name: a family the log lacks is absent in every
decision; a recorded family keeps its rows, each recorded field in the
target's columns of the field of its name (so a v1 log reads onto v2 with
every v1 field in its v2 columns and the v2 fields zero); the action mask's
kinds, Move and Attack parts go to the target's offsets and ability parts
the log lacks stay masked. A recorded family or field the target lacks or
holds with another width, more rows than the target holds, or kinds, Move
or Attack parts that differ throw; such changes need a migration of their
own. A log of an env of the Combat Extended ruleset holds schema v3_ce and
reads onto v3_ce; onto v2 its verb rows and Attack parts differ and the
reader throws (project_observation maps an observation instead). A log of an
env observing v4 or v4_ce holds that schema and reads onto it.

## rwsim-eval-1

An evaluation of controllers on one scenario (`EvalReport`); the tools'
fight runner and paired evaluation fill it from `eval_report_for(env)` and
`eval_episode(env, seed, mirrored, controllers)`.

| Member | Value |
| --- | --- |
| `format` | `"rwsim-eval-1"` |
| `scenario` | the `rwsim-scenario-1` document |
| `team_roles` | per team `attacker`, `defender` or `skirmisher` |
| `assault_only` | true for a raid: its kidnap, theft and sapper branches are deferred, so every raid is an assault |
| `seeds` | the seeds evaluated |
| `episodes` | per episode `seed`, `mirrored` (the controllers swapped sides: the second ordering of a paired evaluation), `controllers` (per team: `vanilla`, `bot:<name>`, or a policy's name such as `policy:<checkpoint>`), `outcome` (as in the replay), `start_tick` and `stats` |
| `summary` | derived from the episodes (below) |

`stats` holds per team (env/stats.hpp, counted by the Env from the game's
tap): `pawns`; `shots` (the casts that went off, Verb.TryCastNextBurstShot
after a TryCastShot that held: shots, and melee blows that hit) and
`first_shot_tick` (-1 for none); `damage_dealt` and `damage_taken`
(DamageResult.totalDamageDealt between pawns of hostile teams);
`active_pawn_ticks` (active participants summed over the ticks, 3600 to a
pawn minute); `decisions`, `continues` and `intent_changes` of its policy and
bot pawns; `reactions` and `reaction_ticks` (the decisions an event caused
and the ticks from the event to them).

`summary`: `episodes`, `timeout_rate`, `mean_length_ticks`,
`mean_ticks_to_first_shot` (over the episodes with a shot) and per controller
in order of first appearance: `overall` and `by_team` (per team index the
controller played) win rates as `episodes`, `wins`, `win_rate`, `wilson_low`
and `wilson_high` (the Wilson score interval at 95 percent), then
`shots_per_pawn_minute`, `damage_per_pawn_minute`, `decisions_per_pawn`,
`continue_rate`, `intent_changes_per_pawn` and `mean_reaction_ticks`. The
win-rate denominators count teams with a win or loss. Truncated fights
contribute their observed ticks and play statistics to the other measures.
The reader checks the stored summary against the episodes. It also accepts
older reports that counted undecided teams as losses and recomputes their
rates using decided outcomes when they are displayed or written again.

## The C ABI: librwsim_c

`sim/env/capi/rwsim_c.h` (C, `extern "C"`) and `rwsim_c.cpp`, built by CMake
as the shared library `build/librwsim_c.dylib` (`.so` on Linux) linking the
static `rwsim` (built position independent); the linker exports only the 21
`rwsim_` functions. `RWSIM_ABI_VERSION` (3, also
`rwsim_abi_version()`) changes with any function, struct layout or code;
version 2 widened `rwsim_action` to four fields for Use ability and added
decision event 13; version 3 added `rwsim_pack_load_with_mods` (pack sets)
and `rwsim_env_schema_json`, and changed no function or struct of version
2; schemas v3_ce, v4 and v4_ce came without a change of the ABI (an env
reports its own schema and sizes through them).

Conventions: every call that can fail returns an `rwsim_status` and never
lets an exception out: `RWSIM_OK` 0, `RWSIM_ERROR_ARGUMENT` 1 (a null pointer,
a malformed config, an unknown pawn, a wrong action count or a forbidden
action; the env is unchanged), `RWSIM_ERROR_STATE` 2 (before reset, after the
episode ended, after an internal error), `RWSIM_ERROR_BUFFER` 3 (a caller
buffer too small), `RWSIM_ERROR_IO` 4 (a pack or scenario file missing),
`RWSIM_ERROR_INTERNAL` 5 (the simulator threw; the env needs a reset).
`rwsim_env_last_error(env)` gives the message; the calls that make a handle
write it into the caller's buffer. Handles are opaque; a pack is immutable
and may back any number of envs. One env is used from one thread at a time.
The arrays a result points to and the strings the `*_json` calls return
belong to the env until its next call returning the same kind of data.

| Function | Does |
| --- | --- |
| `uint32_t rwsim_abi_version(void)` | the ABI version |
| `rwsim_schema_json(const char** json, size_t* length)` | the `rwsim-obs-schema-2` schema (static), whatever the env |
| `rwsim_pack_load(const char* data_dir, rwsim_pack**, char* error, size_t)` | loads `<data_dir>/packs/vanilla.json`, remembers `data_dir` |
| `rwsim_pack_load_with_mods(const char* data_dir, const char* const* mod_packs, int32_t count, rwsim_pack**, char* error, size_t)` | loads the pack set of `<data_dir>/packs/vanilla.json` with the `count` overlay packs `mod_packs`, each a path relative to `<data_dir>/packs` (docs/data-pack.md, "Overlay packs"), and remembers `data_dir`; `count` 0 loads what `rwsim_pack_load` loads. `RWSIM_ERROR_IO` for a missing file; `RWSIM_ERROR_ARGUMENT` for a null, empty or absolute name and an overlay that is not an `rwsim-mod-pack-1` document or cannot layer (made against another vanilla pack, removing a def the lists lack, a repeated mod id) |
| `rwsim_pack_free(rwsim_pack*)` | |
| `rwsim_env_create(const rwsim_pack*, const char* config_json, rwsim_env**, char* error, size_t)` | an env from an `rwsim-env-config-1` document; `RWSIM_ERROR_ARGUMENT` for a config or scenario that names another pack set than the pack's |
| `rwsim_env_destroy(rwsim_env*)`, `rwsim_env_last_error(const rwsim_env*)` | |
| `rwsim_env_schema_json(const rwsim_env*, const char**, size_t*)` | static schema document for the env's configured observation layout. Returns `RWSIM_ERROR_ARGUMENT` for a null env or output pointer. |
| `rwsim_env_sizes(rwsim_env*, rwsim_sizes*)` | feature, token mask and action mask sizes per slot from the env's observation schema, plus `max_decisions`, `team_count` and `participant_count` |
| `rwsim_env_config_json`, `rwsim_env_episode_json`, `rwsim_env_stats_json` (`rwsim_env*, const char**, size_t*`) | the canonical config; the teams with their participants, start tick, timeout and seed; the stats per team |
| `rwsim_env_reset(rwsim_env*, int32_t has_seed, uint64_t seed, const rwsim_buffers*, rwsim_step_result*)` | a new episode (the config's seed when `has_seed` is 0; seeds below 2^63) |
| `rwsim_env_step(rwsim_env*, const rwsim_action*, int32_t count, int32_t max_ticks, const rwsim_buffers*, rwsim_step_result*)` | answers the pending decisions in order and runs to the next policy decision or the end (`max_ticks` 0, `RWSIM_UNTIL_DECISION`, the fast mode), or for at most `max_ticks`; a command that raises the game's NullReferenceException is logged (the replay's `command_error`) and the step goes on, so it returns `RWSIM_OK` |
| `rwsim_env_observe(rwsim_env*, int32_t pawn, const rwsim_buffers*)` | one slot: a participant's observation now (the bootstrap of a truncated rollout) |
| `rwsim_step_batch(rwsim_env* const*, int32_t n, const rwsim_action*, const int32_t* counts, int32_t max_ticks, const rwsim_buffers*, rwsim_step_result*, int32_t* statuses)` | steps n envs one after another on the caller's thread; env i takes the next `counts[i]` actions and writes `buffers[i]`, `results[i]`, `statuses[i]` |
| `rwsim_env_state_hash(rwsim_env*, uint64_t*)` | the Simulation's state hash |
| `rwsim_env_set_recording(rwsim_env*, int32_t replay, int32_t observations)` | recording from the next reset |
| `rwsim_env_replay_json`, `rwsim_env_observation_log` (`rwsim_env*, const char**, size_t*`) | the recorded `rwsim-replay-4` and `rwsim-obs-2` text |

Structs (all fields 4 bytes but the pointers and `size_t`; offsets on a 64
bit host):

| Struct | Layout |
| --- | --- |
| `rwsim_action` (16 bytes) | `int32 kind` (0 Continue, 1 Idle, 2 Move, 3 Attack, 4 Use ability), `int32 arg1` (Move: candidate row; Attack: attack option 0 to 79, 0 to 159 under schemas v3_ce and v4_ce; Use ability: ability row 0 to 7; else -1), `int32 arg2` (Use ability: the first target slot 0 to 63; else -1), `int32 arg3` (Use ability: the destination's ability cell row 0 to 31 for a dual-target row, Skip's or a carry's, else -1; -1 for the other kinds). A target or destination other than -1 on another kind, or a destination on a row without one, is RWSIM_ERROR_ARGUMENT |
| `rwsim_buffers` (48) | `float* features`, `size_t features_count`, `uint8* token_mask`, `size_t token_mask_count`, `uint8* action_mask`, `size_t action_mask_count`: element counts, `max_decisions` slots of the schema's sizes, slot k at k * size |
| `rwsim_sizes` (24) | `int32 feature_size, token_mask_size, action_mask_size, max_decisions, team_count, participant_count` |
| `rwsim_decision` (12) | `int32 pawn, team, slot` |
| `rwsim_reward_event` (36) | `int32 tick, pawn, component; float value; int32 subject; uint32 tags; float subject_value, permanent_harm, bleed_rate` (env/reward.hpp; components 0 Outcome to 12 CommitmentSwitch) |
| `rwsim_decision_event` (12) | `int32 tick, pawn, event` (env/decision.hpp, 0 arrived to 12 got up, 13 ability ready) |
| `rwsim_step_result` (112) | `int32 tick, ticks_run, state, end_reason, end_tick`; then count and pointer pairs: `team_count`/`team_results` (0 undecided, 1 win, 2 loss), `decision_count`/`decisions`, `reward_count`/`rewards`, `inactive_count`/`became_inactive`, `active_count`/`became_active`, `decision_event_count`/`decision_events` |

The C ABI's results equal the C++ Env's byte for byte (`rwsim_env_tests "c
api"`, which compiles the same sources).

## The Python package: python/rwsim

A ctypes binding (no compiled extension) with NumPy 2. `rwsim.library()`
loads `librwsim_c` from `RWSIM_LIB` (a file), else `RWSIM_BUILD_DIR`, else the
repository's `build/`, and checks its ABI version (`rwsim.ABI_VERSION`, 3);
the data directory is `RWSIM_DATA_DIR`, else the repository's `data/`. An
`Env` runs on the pack set its config names: the data directory's
`packs/vanilla.json` with the config's `mod_packs`, loaded through
`rwsim_pack_load_with_mods` once per data directory and overlay list. From
the repository root:

```sh
PYTHONPATH=python python3 -c "import rwsim; print(rwsim.handoff_check())"
PYTHONPATH=python python3 -m rwsim.bench
```

The first command plays five vanilla scenarios in schema v2: duel_cover,
team_8v8_chokepoint and raid_killbox_8v5 with the policy side against an
anchor bot, and the full-suite squad_4v4_full_suite and
raid_killbox_full_suite with the policy on both sides; then the Combat
Extended library's four in schema v3_ce: ce_duel_cover with the policy
against CE's vanilla AI, ce_squad_4v4_fireteam against
`bot:ce_suppress_flanker`, ce_raid_embrasure_bunker's raid against
`bot:ce_embrasure_defender`, and ce_raid_full_suite with the policy on both
sides (`HANDOFF_SCENARIOS`, `CE_HANDOFF_SCENARIOS`). Each fight runs to its
end twice per seed, each policy decision answered by a seeded random legal
action picker, Use ability included (Combat Extended's Reload and
SwitchAmmo among the rows). It checks that every array is finite and both
runs repeat exactly, and that the Combat Extended fights together took
aimed shots, snapshots, suppressive fire, reloads and Use abilities, and
raises `RwsimError` otherwise. `handoff_check(seeds=(1,), scenarios=None)`
returns a summary: `schema` (v2's sizes), `schema_v3_ce` (once a Combat
Extended fight ran), per `"<scenario>/<seed>"` the run (controls, schema
version, steps, decisions, `ability_uses`, ticks, state, end reason, team
results, reward events, steps and ticks per second, `attacks` by verb slot
name, and under Combat Extended `reloads` and `ammo_switches`, the Use
abilities of a row whose `is_reload` or `is_ammo_switch` is set), and
`combat_extended`, those counts over the Combat Extended fights. A
`scenarios` mapping (a name to its teams' controls) replaces both lists.
The second command prints `Env.step` throughput for the fights of the C++ speed bench
(docs/bench.md).

`python/rwsim/test_legibility.py` plays the full suite's signature uses
through the library, each one Use ability the mask allows and the sim
carries out, found by its mechanics in the observation (effect family,
target mode, the ability cell's generator) and checked in the replay: Skip
carrying an enemy sniper to a cell beside the caster's melee teammate (a
small inline spec), Wallraise on the killbox's choke, a jump pack to a cell
beyond the killbox's walls, a turret pack on a flank cell, a smokepop belt
on its wearer and go-juice taken by its carrier. `python/rwsim/test_heal.py`
does the same for schemas v4 and v4_ce's healing usables, on drills the
scenario's starting conditions set up (injuries, a fire; a stranger in black
carries its five industrial medicine): a field
tend of the pawn's own cut with carried medicine and without, of a downed
ally, Combat Extended's stabilize, Coagulate, a beat on a burning downed
ally and a carry of a downed ally to a cell with its drop.

| Name | Does |
| --- | --- |
| `schema()` | the v2 `Schema`. `Env.schema` gives the env's configured layout. A `Schema` has a name, sizes, families and fields, action offsets, verb slots and `attack_option(target_slot, verb_slot)`. Use `rows(features)`, `row_masks(token_mask)`, `action_parts(action_mask)` and `ability_parts(action_mask)` to view the corresponding buffers. |
| `env_config(scenario, control=None, tier=None, **options)` | an `rwsim-env-config-1` dict from a library name, a path or an inline scenario, naming the pack set the scenario names (its `ruleset` and `mod_packs`; options may set both, and `observation_schema`) |
| `Env(config, data=None)` | `reset(seed)`, `step(actions, max_ticks=0)` (each action `(kind, arg1, arg2, arg3)`, or `(kind, arg1)` for `(kind, arg1, -1, -1)`), `observe(pawn)`, `state_hash()`, `set_recording`, `replay_json()`, `observation_log()`, `stats()`, `config()`, `participants()`, `episode`, `schema` (the env's, `rwsim_env_schema_json`), `close()`; `data` is the data directory whose packs it loads (default `data_dir()`) |
| `StepResult` | `tick`, `ticks_run`, `state`, `end_reason`, `end_tick`, `done`, `terminated`, `truncated`, `team_results`, `decisions` (pawn, team, slot), `rewards` (`REWARD_EVENT_DTYPE`, the C struct's layout), `became_inactive`, `became_active`, `decision_events`, and `features`, `token_mask`, `action_mask`: the env's own `(max_decisions, size)` arrays, which the library writes in place (no copy) and the next call overwrites |
| `step_batch(envs, actions, max_ticks=0)` | `rwsim_step_batch` |
| `legal_actions(mask, schema)`, `sample_legal_action(rng, mask, schema)` | for the schema (pass `Env.schema`; v2 when left out) the legal `(kind, arg1, arg2, arg3)` actions of one slot's mask (Continue, Idle, Move, Attack in the execution noise's order, then each Use ability row, first target and destination); a seeded random one (a legal kind, then a legal row, first target and destination) |
| `discounted_returns(events, decision_ticks, end_tick, gamma_per_tick, bootstrap=None, weights=None, pawn=None)` | game-time discounted returns (below) |

`discounted_returns` gives each decision at tick t of one pawn the sum of
`weight * value * gamma_per_tick ** (tick - t)` over its events after t, plus
`bootstrap * gamma_per_tick ** (end_tick - t)` for a truncated rollout. An
event stamped t happened during tick t, before the decision taken after it,
so it counts for earlier decisions only; a CommitmentSwitch, which the
decision at its own tick causes, counts for that decision. A fallen pawn
receives the team's Outcome at the end tick like every participant. The
weights are the caller's (none built in); `DEFAULT_GAMMA_PER_TICK` is the ML
spec's 0.99985.

## Orbital observation schemas

The opt-in `v4_space` and `v4_ce_space` layouts (versions 8 and 9) extend
`v4_power` and `v4_ce_power`. Token masks, action masks and all existing
field offsets within a family are preserved.

| Family | Added fields |
| --- | --- |
| context | `in_vacuum` |
| self, teammate, enemy | `vacuum`, `vacuum_resistance`, `vacuum_exposure` |
| structure | `oxygen_pump`, `vacuum_barrier`, `life_support_powered` |
| candidate | `vacuum` at the destination |

Vacuum is a fraction from zero (breathable) to one (full vacuum). The pawn's
resistance includes gear and other stat modifiers. Exposure is the current
`VacuumExposure` hediff severity. The new fields are zero on ground maps.
Each layout projects to its parent power schema for existing policies.

## Mannable turret observation schemas

Select `v4_mount` (version 10) or `v4_ce_mount` (version 11) via
`observation_schema` in `rwsim-env-config-1` or the C ABI. Their parents are
`v4_space` and `v4_ce_space`, respectively. Vanilla has 7,014 features, a
139-byte token mask and an 893-byte action mask. CE has 7,616 features, a
141-byte token mask and a 973-byte action mask. Each parent's field remains at
the same column within its family. Family row limits, token masks, action
mask dimensions, target slot numbering and C ABI signatures are unchanged.

| Family | Appended fields, in order |
| --- | --- |
| self | `is_manning_turret`, `manning_turret_is_mortar`, `manning_turret_ready`, `manning_turret_reloading`, `manning_turret_ammo_frac`, `manning_turret_min_range_norm`, `manning_turret_max_range_norm`, `manning_turret_has_forced_target`, `manning_turret_supply_available` |
| ability | `is_man_turret`, `is_target_turret` |
| ability_cell | `generator_mannable`, `cell_has_friendly_mannable`, `cell_mannable_is_mortar`, `cell_mannable_is_manned_by_other`, `cell_mannable_has_supply`, `cell_mannable_in_range_of_enemy` |

The two range columns scale cell distances by 1/40. Vanilla ammunition is
binary, and CE uses the magazine fraction. The self columns describe the
turret in the pawn's current ManTurret or ReloadTurret job.
`is_manning_turret` requires the pawn to be actively manning the turret.
`manning_turret_reloading` includes fetching ammunition or a replacement
barrel. The existing intent one-hot encodes a mounted pawn as Idle. Replay
intent records name it `man_turret`.

The `mannable` generator addresses a turret by its origin cell and measures
access to its interaction cell. It ranks the current turret first, then
available supplied turrets by distance to the seat. A masked ManTurret
ability takes the turret's ability-cell slot. TargetTurret takes an enemy
slot or an ability-cell slot for a hostile building, or for an overhead
projectile, a ground position. TargetTurret is legal only while at the
controls. Legal turret orders get priority when the eight ability rows fill.
The wider layout can therefore change which usables and cells are selected
even though the parent columns and action encoding are preserved.

Continue and Idle keep the current manning intent, including during a CE
reload. Move, a personal Attack, and legal non-turret usables release it.
TargetTurret changes the forced target without interrupting the crew job.
A lost turret or exhausted supply releases the intent and schedules an
immediate decision. Turret fire, reload start, damage and nearby threats
wake the crew on the usual reaction clock.

`rwsim_env_schema_json` exports the selected layout. Python's
`rwsim.handoff_check(mounts=True)` also exercises both emplacement raids.

## Gear observation schemas

Select `v4_gear` (version 12) or `v4_ce_gear` (version 13) via
`observation_schema` in `rwsim-env-config-1` or the C ABI. Their parents are
`v4_mount` and `v4_ce_mount`. Vanilla has 7,417 features, a 139-byte token
mask and an 893-byte action mask. CE has 8,019 features, a 141-byte token mask
and a 973-byte action mask. Every parent field keeps its column within its
family. Row limits (8 ability rows, 32 ability cells), the five action kinds,
mask dimensions, target slot numbering and C ABI signatures are unchanged.
The exported layouts are `sim/env/tests/data/schema_v4_gear.json` and
`schema_v4_ce_gear.json`.

| Family | Appended fields, in order |
| --- | --- |
| self | `is_suiting_up`, `suit_up_ticks_left` (ticks, 2 columns) |
| ability | `is_wear_apparel`, `is_use_outfit_stand` |
| ability_cell | `generator_gear`, `cell_has_apparel`, `cell_has_outfit_stand`, `gear_sharp_armor_delta`, `gear_blunt_armor_delta`, `gear_heat_armor_delta`, `gear_gives_shield_belt`, `gear_gives_utility_pack`, `gear_gives_vacsuit`, `gear_equip_delay_norm`, `gear_stand_weapon_dps_delta`, `gear_stand_weapon_emp` |

Two Use ability orders target an ability cell, like Pickup and ManTurret.
WearApparel is the Wear option on the first apparel lying on the cell
(`FloatMenuOptionProvider_Wear`): unforbid, then an ordered Wear job.
UseOutfitStand is an outfit stand's swap (`JobDriver_UseOutfitStand`) on the
stand at the cell. Both rows appear when apparel lies on the map or a stand
holds something, and legal rows get priority when the eight ability rows fill.
A v12 observation without gear on the map projects onto v10 byte for byte.
With gear, the gear rows can displace other ability rows and cells.

The `gear` generator proposes the cells of loose apparel and of stocked
stands the pawn can walk to (a stand by its interaction cell). Upgrades come
first, then nearer cells, ties in ListerThings order with apparel before
stands. A cell is an upgrade when an armor delta is positive or it gives a
shield belt, a utility pack, vacuum resistance or a stronger stand weapon.

The cell fields describe what the order would change now. An armor delta is
the overall armor after the wear or swap less the armor before, on the self
family's scale: half the rating under Vanilla, mm RHA times 0.05 (sharp) and
MPa times 0.01 (blunt) under CE, half the heat share on both. The gives flags
compare the resulting worn list with the current one (`CompShield`, a pack
verb, `VacuumResistance` offsets). `gear_equip_delay_norm` is
`log1p(ticks / 60)` of the job's wait: the apparel's EquipDelay plus the
delays of what it replaces, or the swap's total. The stand weapon fields give
its damage per second less the primary's (times 0.1) and whether it deals EMP
damage.

A gear job is a player's order. The pawn still decides during it, on events
alone: no decision floor, and its arrival at the gear is no event. A hit, a
melee threat or another event wakes it. Continue keeps the job, and any new
Idle, Move or Attack ends it. When the job ends, done or failed, the
`gear_done` decision event (index 19) wakes the pawn at once. Replay commands
and uses name the orders `wear_apparel` and `use_outfit_stand`.
`rwsim_soak --schema gear` soaks either ruleset in the layout.

## DLC observation schemas

Choose `v4_dlc` (version 14) for vanilla or `v4_ce_dlc` (version 15) for
Combat Extended. Each extends the corresponding [Gear](#gear-observation-schemas)
layout. The 16 enemy rows each gain 42 columns. The four cooldowns use two
columns apiece. Orders, targets, row limits and masks stay the same.

| Layout | Features | Enemy width | Token mask | Action mask |
| --- | ---: | ---: | ---: | ---: |
| [v4_dlc](../sim/env/tests/data/schema_v4_dlc.json) | 8,089 | 131 | 139 | 893 |
| [v4_ce_dlc](../sim/env/tests/data/schema_v4_ce_dlc.json) | 8,691 | 142 | 141 | 973 |

Use the schema's field offsets and transforms. Families after the enemy rows
have new buffer offsets. A Gear model can keep using its original layout
or the Gear projection. A model needs training on the DLC rows to distinguish
these additional inputs.

| Enemy fields, in order | What they describe |
| --- | --- |
| `mounted_gun`, `mounted_range`, `mounted_damage`, `mounted_armor_penetration`, `mounted_dps`, `mounted_hit_chance` | The independent turret, including its chance to hit the observer. |
| `innate_shot`, `innate_cooldown`, `innate_range`, `innate_damage`, `innate_armor_penetration`, `innate_radius`, `innate_overhead` | The projectile attack with the shortest remaining cooldown. |
| `consume_range`, `consume_cooldown`, `consume_body_eligible`, `digesting`, `digesting_ally` | Whether a devourer can swallow a pawn of the observer's size and whether it already holds a victim. |
| `shambler`, `ghoul`, `can_attack_crawling`, `crawling`, `airborne`, `hypnotizing`, `hypnotizing_ally` | Mutant type, mobility and an active revenant attack. |
| `spray_range`, `spray_cooldown`, `entity_skip_range`, `roar_range`, `pulse_range` | Special attack reach. The skip input uses the nociosphere's actual jump limit. |
| `carrier_reserve`, `carrier_ready` | Total war urchins affordable and number ready for immediate release, scaled by 1/24 and 1/3. |
| `resurrect_charges`, `resurrect_cooldown`, `resurrect_range`, `resurrect_radius`, `resurrecting` | Remaining apocriton charges scaled by 1/30, timing, reach, area and casting state. |
| `death_refusal_uses` | Remaining Death Refusal uses scaled by 1/4. |

A cast with several effects is classified by its first recognized combat
effect. For example, the hive queen's EggSpew reports its spray range and
cooldown. The same cast launches an egg sac. Destroying the sac releases a
larva that can become a separate enemy after landing.

To exercise these features, start with `dlc_entity_assault` or
`dlc_mech_support`. For CE, add the `ce_` prefix to the scenario name and
select `v4_ce_dlc`. The scenarios put the colony first.

```python
import rwsim

config = rwsim.env_config(
    "dlc_mech_support", control=["policy", "vanilla"], observation_schema="v4_dlc"
)
with rwsim.Env(config) as env:
    state = env.reset(seed=1)
    slot = state.decisions[0]["slot"]
    enemies = env.schema.rows(state.features[slot])["enemy"]
    field = env.schema.families["enemy"].fields["carrier_ready"]
    print(enemies[:, field.offset])
```

Use `rwsim_soak --schema dlc` to select the layout for each ruleset.
