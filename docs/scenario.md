# Scenario formats

[Example duel](../data/scenarios/duel_cover.json) · [Map format](#rwsim-map-1) · [Loadouts](#loadout-overrides) · [Blueprint import](#blueprint-converter) · [Balance](#balance)

Two JSON formats describe a fight's setup. `rwsim-scenario-1` names the map,
the teams and the run options; `rwsim-map-1` holds a base layout that a
scenario can load instead of a procedural arena. Both are read strictly: an
unknown key, an unknown def name or an inconsistent field throws
`std::invalid_argument` with the path of the value
(`rwsim-scenario-1: teams[1].squads[0].lord: ...`). The code is in
`sim/scenario/include/rwsim/scenario/` (`scenario_spec.hpp`, `map_file.hpp`,
`arena.hpp`, `placement.hpp`, `pawn_group.hpp`, `lords.hpp`, `scenario.hpp`);
docs/ARCHITECTURE.md ("Scenario") describes how a map and the pawns reach the
World, and "Building a scenario" below how a spec becomes a running fight.

Files live under `data/` in `scenarios/` and `maps/`. The
[map corpus](../data/maps/README.md) has train and eval splits. The catalog
can apply a raid template to every map in one split under all eight transforms.
Use `python3 -m tools.maps.atlas` to inspect terrain, spawn zones, wiring
and roofs in `out/atlas.html`. The library includes `raid_sunwheel_gardens`
for training and `raid_lantern_quay` for evaluation, each with a `ce_`
counterpart. Keep the quay out of learning batches, including reflections.

## rwsim-scenario-1

```json
{
  "format": "rwsim-scenario-1",
  "name": "raid_killbox_8v5",
  "map": {"generator": "killbox", "size": 70},
  "teams": [
    {"faction": "PlayerColony", "side": "defender", "squads": [
      {"pawns": [{"kind": "Colonist", "weapon": "Gun_AssaultRifle"}], "lord": "none", "drafted": true}]},
    {"faction": "Pirate", "side": "edge", "squads": [
      {"pawns": [{"kind": "Mercenary_Gunner"}, {"kind": "Mercenary_Slasher"}], "lord": "assault_colony"}]}
  ],
  "raid": {},
  "options": {"timeout_ticks": 40000}
}
```

### Canonical form

`ScenarioSpec::to_json` writes every object's members in the order of the
tables below and leaves out every field equal to its default (the default of
a generator parameter is the generator's). A document in that form reads and
writes back member for member; the library files in `data/scenarios/` are
canonical, and a test holds them to it. A document that spells out a default
reads the same and writes back without it.

### Top level

| Field | Value |
| --- | --- |
| `format` | `"rwsim-scenario-1"` |
| `name` | non-empty string |
| `ruleset` | `vanilla` (default) or `combat_extended`: the ruleset of the pack set the fight runs on |
| `mod_packs` | the overlay packs of that pack set in load order, paths relative to `data/packs/` (`mods/combat_extended.json`); default `[]`, the vanilla pack alone |
| `map` | the map (below) |
| `teams` | two or more teams |
| `raid` | present exactly when a team is on the `edge` side |
| `options` | run options; left out when all are defaults |

### Pack set

A scenario names the pack set it runs on (docs/data-pack.md, "Overlay
packs"), whose defs its names are: a Combat Extended scenario names
`"ruleset": "combat_extended"` and `"mod_packs": ["mods/combat_extended.json"]`.
The reader takes those two members first and refuses a document whose pack
set is not the loaded one before it looks up any def name
(`rwsim-scenario-1: mod_packs: the scenario runs on the pack set ruleset
vanilla, mod packs [mods/overlay_fixture.json], not the loaded ruleset
vanilla, mod packs []`), so a scenario never validates against another
mod's defs. The canonical form leaves both out for the vanilla pack set,
which the vanilla library's scenarios run on (`kLibraryScenarios`); the
Combat Extended library entries in `kCeLibraryScenarios` name the
Combat Extended pack set (Balance, "The Combat Extended library").
A tool reads a scenario file's pack set without a pack
(`scenario_file_pack_set`), loads that pack set, then the scenario; an env
config names the same pack set as its scenario (docs/formats.md).
On a Combat Extended pack set the generator gives each pawn its kind's CE
loadout (a loaded gun, its magazines, sidearms and a shield:
docs/ARCHITECTURE.md, Scenario, "Combat Extended loadouts"), and a listed pawn
can name its rounds (`ammo`, `loaded_ammo`, below).

### Chaos Crucible and mixed squads

A skirmish may set `"chaos_kits": true` or `"chaos_kits": false`. Either
value generates four to eight pawns in each of two squads. Define a west
and east team with different hostile factions and one matching humanlike
pawn template per squad. The template names the pawn kind. The seed draws
each kit's melee or ranged role, weapon progression, armor, utility items,
and combat skills. Both sides receive the same kits and skill levels.
The policy can control either side through the regular team controls.

With `true`, the pool includes Royalty packs, psycasts, cataphract armor,
Biotech xenotypes and genes, and supported DLC weapons. With `false`, the
generator uses Core equipment and a baseliner with no added genes or
psycasts. The CE ruleset still supplies its weapon patches and equivalents.
A CE kit carries up to three compatible ammunition types sampled from the
weapon's supported rounds, with one loaded. The pool includes armor-piercing,
hollow-point, buckshot, slug, EMP, and smoke rounds when compatible. CE
weapons without magazines share kits with broadshield packs in place of jump
packs because the native jump queue cannot restore a null reload job.

| Vanilla | Combat Extended | Roster and terrain |
| --- | --- | --- |
| `chaos_crucible_vanilla` | `chaos_crucible_ce` | Seeded and mirrored kits on scattered cover |
| `mixed_mechanitor_skirmish` | `ce_mixed_mechanitor_skirmish` | Mechanitor and three human specialists alongside Scyther and Militor escorts |
| `cqb_center_drop` | `ce_cqb_center_drop` | Shotgun, machine pistol, shielded melee, grenade specialists, and a Militor inside a base |

The mixed and interior fights equip both sides with EMP, smoke, and fire
counterplay. All members of a mixed squad share the same faction, including
the mechs. The Mechanitor starts with the scenario's VIP value.

### Map

Either a procedural generator:

| Field | Value |
| --- | --- |
| `generator` | `open`, `scattered_cover`, `walls_and_doors`, `rooms`, `chokepoint`, `trees`, `killbox`, `bunker_breach`, `center_drop` |
| `size` | the square side, 40 to 100 |
| `cover_density` | `scattered_cover` (default 0.05), `walls_and_doors` (0.02), `chokepoint` (0.03): the share of field cells under cover, 0 to 0.3 |
| `room_count` | `rooms` (default 2): rooms in each half, 1 to `max_room_count(size)` |
| `door_count` | `walls_and_doors` (default 2, 1 to 8): doors in each wall line; `rooms` (default 1, 1 to 4): doors in each room |
| `tree_density` | `trees` (default 0.08): the chance of an oak on each field cell, 0 to 0.5 |
| `defended` | `walls_and_doors` (default false): sandbags fill each wall line two and three rows to either side of every door (firing slits), and the east line is the colony's: its defender zone is the cells right behind those slits, its attacker edge the east one |
| `embrasure` | `killbox`, `bunker_breach` (default none): a ThingDef of a single-cell impassable building with partial cover, which stops movement and lets shots pass over it (Combat Extended's `CE_Embrasure`), built of granite blocks when made from stuff. The killbox's firing line has it for barricades toward its corners; the bunker has two in the middle of each exterior wall of each room, and its defender zone is the room cells right inside them |
| `turrets` | `killbox` (default `clamp(size / 20, 2, 5)`, 0 to 5), `bunker_breach` (default 2, 0 to 4): the mini-turrets, spaced along the killbox's firing line or off the bunker's corners (north-west, south-east, north-east, south-west, in that order) |
| `mirror` | the east half reflects the west half; default true, and never true for `killbox` and `bunker_breach` |
| `terrain` | `{"base": "Soil", "patches": [{"def": "Gravel", "share": 0.08}, {"def": "Sand", "share": 0.04}]}` by default: the base terrain and patches of permanent TerrainDefs laid over it, each covering a share in (0, 1]; `base` and `patches` each left out when default |

A parameter the generator does not read is an error. The generators are
described in `arena.hpp`; all of them keep the six-cell west and east zones
standable and every placement zone reachable from every other with the doors
closed. A raid base's turrets and generator stand ready, by their comps: a
full barrel (CompRefuelable) or, on a Combat Extended pack set, a turret's
full magazine (`ammo_ratio` 1, below), as a colony keeps them.

Or a map file:

| Field | Value |
| --- | --- |
| `map_file` | an `rwsim-map-1` file, relative to `data/` or absolute |
| `dihedral_transform` | 0 to 7 (default 0), below under rwsim-map-1 |

### Teams

| Field | Value |
| --- | --- |
| `faction` | a FactionDef (`PlayerColony`, `Pirate`, `OutlanderRough`, `TribeRough`, `Empire`, `OutlanderCivil` for allies, ...) |
| `hostile` | default false: the faction has turned hostile to the player though its FactionDef is on the player's side (neither naturalEnemy nor permanently hostile to the player's FactionDef), as the Empire raids once the player has lost its goodwill; refused for the player's faction and for a faction hostile already, and given alike by every team of the faction |
| `side` | `west` or `east` (a zone six cells deep along that edge), `defender` (the map's defender zone: a `killbox` or `bunker_breach` base, a `defended` `walls_and_doors` line, or a map file), `edge` (the raid, walking in from the map edge) |
| `squads` | one to four squads |

Teams may share a side; each cell of a zone takes one pawn. `killbox` and
`bunker_breach` need a team on the defender side. At most one team is on the
edge side.

### Squads and pawns

| Field | Value |
| --- | --- |
| `pawns` | listed pawns, at least one; or instead |
| `points` | a positive points budget for a Combat pawn group of the team's faction (`PawnGroupKindDef` Combat; below under Building a scenario) |
| `lord` | `none`, `assault_colony`, `stage_then_attack`, `defend_point`, `exit_map_best`, `man_turrets` (required) |
| `stage_cell` | `{"x", "z"}`, exactly for `stage_then_attack`: LordJob_StageThenAttack's stageLoc |
| `control` | `vanilla` (default), `policy` or `bot:<name>` (lowercase letters, digits and underscores); recorded for the env |
| `drafted` | default false; player factions only |
| `hostility_response` | `flee` (default, the game's), `attack` or `ignore`: Pawn_PlayerSettings.hostilityResponse, what an undrafted colonist does about a threat (JobGiver_ConfigurableHostilityResponse); player factions only |

The squads of the raid team all have the same lord, `assault_colony`
(RaidStrategyWorker_ImmediateAttack) or `stage_then_attack` with one stage
cell. On a map file, squads after the first may instead be siege crews with
`man_turrets` (see "Gear and siege raids").

| Pawn field | Value |
| --- | --- |
| `kind` | a PawnKindDef |
| `start_cell` | `{"x", "z"}` in the final map after any transform. Reserves a unique standable cell before side placement and disables implicit side mirroring. The remaining pawns draw from their usual zones. Edge teams use their raid arrival mode instead. |
| `weapon` | a weapon ThingDef that replaces the generated primary |
| `weapon_stuff` | the weapon's stuff, exactly when the weapon is made from stuff (StuffProperties.CanMake) |
| `vip_value` | at least 0 (default 0), the VIP value the env reads |
| `xenotype` | a XenotypeDef the generation forces (below) |
| `genes` | GeneDefs the generation forces as xenogenes, each once |
| `psycasts` | `{"psylink_level", "psyfocus", "abilities"}`: the psylink and its psycasts (below) |
| `apparel` | apparel worn after generation, in order: a ThingDef name, or `{"def", "stuff"}` for apparel made from stuff |
| `allow_blocked_shots` | default false: the pawn wears a shield that blocks its ranged verbs (the shield belt) with a ranged primary on purpose, to test blocked shots (below, Loadout legality) |
| `medicine` | `[{"def", "count"}]`: the medicine (herbal, industrial, ultratech) the pawn carries, replacing the generated medicine |
| `drugs` | `[{"def", "count"}]`: the combat drugs the pawn carries, replacing the generated ones |
| `sidearms` | the weapons the pawn carries in its inventory, in order: a weapon ThingDef name, or `{"def", "stuff"}` for a weapon made from stuff; they replace every weapon the generation put there (an empty list carries none) |
| `ammo` | `[{"def", "count"}]`, the AmmoDefs carried by a pawn with CE's CompInventory, replacing generated spares |
| `loaded_ammo` | on a `combat_extended` pack set, with `weapon`: the round of the weapon's ammo set it comes loaded with |
| `loaded_rounds` | optional starting magazine count for an explicit CE weapon, from zero to its equipped capacity. The default is a full magazine. `ammo` sets spare rounds separately. |
| `injuries` | `[{"def", "part", "severity"}]`: injuries the pawn starts the fight with (below, starting conditions) |
| `fire_size` | 0.1 to 1.75: a fire of the size burns on the pawn when the fight starts (below) |
| `mood` | 0 to 1: the mood the pawn starts the fight at (Need.CurLevel; left out, the 0.5 a freshly generated pawn has) (below, life outside the fight) |
| `mood_offset` | mood points its life outside the fight adds to its thoughts' total (default 0, any finite number) (below) |

### Loadout overrides

The pawn fields from `xenotype` on are a listed pawn's loadout
(`loadout.hpp`). Each is optional, and a document without them means what
it always did. They apply where the game's pawn generation gives each
(PawnGenerator.TryGenerateNewPawnInternal):

1. `xenotype` and `genes` go into the generation request
   (PawnGenerationRequest.ForcedXenotype and ForcedXenogenes), so the
   generator's traits, skills, hediffs and gear follow from them and each
   gene's abilities come from Pawn_GeneTracker.AddGene, the gene source of
   the ability runtime (FireSpew from the FireSpew gene or the Impid
   xenotype).
2. `psycasts`, on the generated pawn, where the generator gives a titled
   pawn its psylink: a pawn without a psylink gets a PsychicAmplifier at
   level 1 (PawnUtility.ChangePsylinkLevel), then Hediff_Level.SetLevelTo
   `psylink_level` (1 to the psylink's maxSeverity, 6). Each level gained
   gives a random psycast of that level when the pawn holds none
   (Hediff_Psylink.TryGiveAbilityOfLevel), so without `abilities` a pawn
   of level L holds one random psycast of each level up to L, as a titled
   pawn does. With `abilities` (AbilityDef names, even an empty list) the
   pawn's psycasts are exactly the list: every psycast it holds is removed
   (Pawn_AbilityTracker.RemoveAbility) and the list gained in order.
   `psyfocus` (0 to 1) then sets Pawn_PsychicEntropyTracker.currentPsyfocus
   as a save holds it; left out, it is what the psylink gave (at least
   0.75, Notify_GainedPsylink).
3. The gear in GenerateGearFor's order: `apparel`, each made at Normal
   quality and worn through Pawn_ApparelTracker.Wear, which takes off the
   worn apparel it cannot be worn with (ApparelUtility.CanWearTogether: a
   shared layer over interfering body part groups; the five utility packs
   and the shield belt all sit on the Belt layer over the waist, so a pawn
   wears one of them and a pack replaces a generated shield belt); a pawn
   off the map drops nothing, so what comes off is destroyed. Then the
   inventory, in PawnInventoryGenerator.GenerateInventoryFor's order:
   `medicine`, every medicine the pawn carries (ThingDef.IsMedicine)
   destroyed and each listed medicine made with its count (the supply a
   drafted pawn's field tend reads, as a player's Medicine inventory stock
   keeps it); then `drugs`, every drug the pawn carries (CompDrug) destroyed
   and each listed drug made with its count; then `sidearms`, every weapon
   the pawn carries destroyed and each listed weapon made (ThingMaker,
   Normal quality) at the end of the inventory, on a Combat Extended pack
   set through CompInventory with a gun's full magazine of its selected
   round (CompAmmoUser.ResetAmmoCount). Then `ammo`: every round the
   pawn carries is destroyed and each listed round joins the inventory with
   its count (ThingOwner.TryAdd, which merges a stack of a round already
   carried). A count past the def's stackLimit comes as several stacks.
   Then `weapon`; on a Combat Extended pack set a weapon with CompAmmoUser
   comes with a full magazine (CompAmmoUser.ResetAmmoCount) of
   `loaded_ammo`, else of its selected round, the first of its ammo set, as
   the generator loads the guns it gives (LoadoutPropertiesExtension).
   When set, `loaded_rounds` replaces this count before CompInventory
   takes the new load. The equipped gun's MagazineCapacity stat determines
   the upper limit at this point. The overrides are GenerateGearFor's
   gear, so on a Combat Extended pack set its postfix ends them
   (Harmony_PawnGenerator_GenerateGearFor): a pawn whose primary is
   two-handed takes off its shields, the ballistic shield a mercenary may be
   generated with included, which would bar every shot
   (Apparel_Shield.AllowVerbCast).

The loadout legality check below runs at parse time, each
refusal naming its path (`rwsim-scenario-1:
teams[0].squads[0].pawns[1].psycasts.psylink_level: psylink_level is 1 to
6`).

### Loadout legality

A loadout is legal if a player can assemble it in RimWorld 1.7, even when the game would never generate that pawn.
`validate_ingame_loadout(pack, pawn)` (`loadout_legality.hpp`) holds the
rules in one place: `ScenarioSpec::from_json` runs it on every listed pawn
after reading the document's shapes, and the tests run it on the specs they
build. It refuses what no player path reaches and what the sim does not run,
and nothing else; a refusal (`LoadoutRefusal`) carries the path inside the
pawn and the reason.

The refusals, in the order the check meets them, with the game rule of each:

| Refusal | Game rule |
| --- | --- |
| a kind, weapon, stuff, xenotype, gene, ability, apparel, medicine, drug, round or injury the pack lacks | no such def |
| `weapon` not a weapon; `weapon_stuff` without a weapon, missing for a weapon made from stuff, given for one that is not, or a stuff that cannot make it | ThingMaker.MakeThing, StuffProperties.CanMake |
| `xenotype`, `genes`, `psycasts`, `apparel`, `medicine`, `drugs` or `sidearms` on a kind that is not humanlike | genes, a psylink and an inventory are a humanlike's (Pawn_GeneTracker, the psychic entropy tracker, Pawn_InventoryTracker) |
| a sidearm that is not a weapon, or whose stuff is missing for a weapon made from stuff, given for one that is not, or cannot make it | ThingMaker.MakeThing, StuffProperties.CanMake |
| a gene listed twice | Pawn_GeneTracker holds a def once |
| a gene without its prerequisite, from the list or the xenotype (PiercingSpine and LongjumpLegs need Hemogenic) | GeneDef.prerequisite, which both gene editors require even with their restrictions off (GeneCreationDialogBase.CanAccept) |
| a gene giving an ability the vanilla AI casts (aiCanUse) whose effect the sim does not run | reachable; the cast is deferred (ai's `ability_cast_ported`), and JobGiver_AIFightEnemy would cast it |
| `psylink_level` outside 1 to the psylink's maxSeverity (6), `psyfocus` outside 0 to 1 | Hediff_Level clamps the level to the hediff's severity range; Pawn_PsychicEntropyTracker clamps the psyfocus |
| an ability that is not a psycast, a psycast the sim does not run (Flashstorm), or one listed twice | the psytrainer teaches psycasts (CompUseEffect_GainAbility); Pawn_AbilityTracker.GainAbility keeps one per def; the cast is deferred |
| apparel that is not apparel, of the wrong stuff, not worn by adults, or covering no part of the kind's body | ApparelProperties.PawnCanWear, ApparelUtility.HasPartsToWear |
| apparel giving an ability, or a verb other than a utility pack's (the tox pack, the lances, the targeters, the armors' launchers) | reachable; the apparel source of abilities and those verbs are deferred |
| two listed apparel that cannot be worn together (two utility or belt-layer items) | ApparelUtility.CanWearTogether: Pawn_ApparelTracker.Wear takes the other off |
| a shield that blocks its wearer's ranged verbs (the shield belt) with a ranged primary, listed or generated, unless the pawn says `allow_blocked_shots`; `allow_blocked_shots` without that pair | CompShield.blocksRangedWeapons; the pair is reachable (a player forces the belt on a gunner), so the opt-in records that a scenario means to test blocked shots |
| a drug that is not a combat enhancing drug (GoJuice, Yayo) | reachable; the fight ingests only combat drugs (JobGiver_TakeCombatEnhancingDrug, CompProperties_Drug isCombatEnhancingDrug), and the other drugs' use is deferred |
| medicine that is not medicine (ThingDef.IsMedicine); a count below 1; a medicine, drug or round listed twice | a count names the things carried, at least one; each def is listed once with its whole count, which the pawn carries as stacks of at most the def's stackLimit |
| `ammo`, `loaded_ammo` or `loaded_rounds` outside the `combat_extended` ruleset, an `ammo` list on a pawn without CompInventory, or a round that is not an AmmoDef | CompInventory holds spare rounds for humanlikes and mechs. |
| `loaded_ammo` without an explicit `weapon` or outside its ammo set | CompAmmoUser loads a round of the gun's set. A randomly generated gun is unknown when the document is read. |
| an injury that is not a Hediff_Injury, on a part the race's body lacks, of severity 0 or less, or whose severities on a part reach a grown adult's health of it (BodyPartDef.GetMaxHealth) | such injuries destroy the part, which is then missing, not injured |
| a `fire_size` outside 0.1 to 1.75 | Fire.MinFireSize to the fire's growth cap |
| a `mood` outside 0 to 1, a `mood_offset` that is not a finite number, either on a kind that is not humanlike | Need.CurLevel clamps to 0 to 1; the mood need is a humanlike's (NeedDef Mood's minIntelligence) |

The check leaves alone what a player reaches:

- **A carried weapon.** A caravan's goods ride in its pawns' inventories,
  and a caravan formed away and brought home keeps them while its pawns are
  drafted (JobGiver_UnloadYourInventory is undrafted work); a drafted pick-up
  away from the home map takes a weapon (PawnUtility.CanPickUp limits only
  the home map); under Combat Extended the pick-up order, the gear tab's put
  away and the loadouts put one there. A listed sidearm is any weapon, at
  any count, and its bulk and mass are not weighed (below).

- **Counts and load.** No drug, medicine or round count is capped (a count
  past the def's stackLimit is carried as several stacks, as a pawn holds
  it) and no load is weighed. Away from home a drafted pawn picks up
  any item up to MassUtility.Capacity (PawnUtility.GetMaxAllowedToPickUp caps
  a take group only on the home map), counted with the gear it wears at the
  time, so a pawn loaded with nothing on then dresses; the drug policy
  (JobGiver_MoveDrugsToInventory, the Drug take group's 3 of each) and the
  inventory stock (JobGiver_TakeForInventoryStock) take without weighing;
  and a caravan's trade hands its goods to an over-encumbered pawn when every
  pawn is (CaravanInventoryUtility.FindPawnToMoveInventoryTo), and the
  caravan can settle where it stands. Under Combat Extended,
  CompInventory.CanFitInInventory guards a pick-up, but a backpack or a
  tactical vest raises CarryBulk and CarryWeight, and taking it off drops
  nothing (the over-bulk drop in CompInventory.CompTickInterval is commented
  out), so a pawn stays over its bulk and weight.
- **A psycast above the psylink level.** The psytrainer teaches any
  psycast to a psylinked pawn after a warning
  (CompUseEffect_GainAbility.ConfirmMessage). The pawn holds it and never
  casts it: Psycast.CanCast and its gizmo ask for the level (combat's
  `cast_refusal` PsylinkLevelTooLow), the vanilla AI skips it and the env
  shows its row held but not available.
- **Genes that share an exclusionTag.** The xenogerm editor assembles them
  (and the xenotype editor with its restrictions off); the gene tracker
  overrides one (Pawn_GeneTracker.CheckForOverrides), whose effects then
  stay off, as on a generated pawn.

Where the healing specification and the game differ, the game rules:

| Specification | Game | Check |
| --- | --- | --- |
| combat drugs at most 2 in all | no total; the drug policy takes 3 of each, a drafted pick-up off the home map any count | at least 1 of each drug listed |
| medicine at most the Medicine inventory stock group's max (3) | the max bounds what the stock tracker fetches, not what a pawn carries | at least 1 of each medicine listed |
| everything within MassUtility.Capacity, and CompInventory's weight and bulk under Combat Extended | the pick-up, policy and caravan paths above load past both | not weighed |
| each psycast at or below `psylink_level` | the psytrainer teaches any psycast; the cast asks for the level | `psylink_level` 1 to 6; any psycast held |
| genes sharing an exclusionTag refused | the xenogerm editor assembles them and one is overridden | accepted |
| a shield belt with a ranged primary refused unless opted in | the player forces it; CompShield blocks the shots | refused unless `allow_blocked_shots` |

Some of the Combat Extended library's pawns are built past CompInventory's
limits. Over seeds 1 to 30, 6 of the 60 pawns of `ce_duel_cover` are over
their bulk, 19 of the 240 of `ce_squad_4v4_fireteam` (5 of them over their
weight too), 55 of the 300 of `ce_raid_embrasure_bunker` and 70 of the 360
of `ce_raid_full_suite`. Each is a listed adult's rounds on a generated
teenager, whose smaller body gives a smaller capacity, with the apparel the
generator gave it on top. A player reaches the same loads by the paths
above, so the scenarios stand as they are and nothing is clamped; the sim
plays each pawn with the load it carries, as the game would. Open: whether
the library lists rounds by each pawn's capacity is the library's choice,
and changing the listed rounds changes golden fights; the census above is
the measure to repeat after such a change.

### Starting conditions

`injuries` and `fire_size` set up a fight that starts after a first
exchange, as the healing drills do (sim/env/tests/test_healing.cpp, the C
ABI and Python tests): a wounded colonist, a downed one, a burning one. They
apply last, once every pawn is placed, the map finalized, the lords made and
the squads drafted:

- each injury is a HediffDef of class Hediff_Injury (`Cut`, `Gunshot`,
  `Stab`, `Bruise`, ...) on a part of the race's body, named by the record's
  custom label (`left leg`) or else its BodyPartDef (`Torso`), the first
  such record of the body; its severity is above 0, and the severities on
  a part stay below its health (BodyPartDef.hitPoints times the pawn's
  HealthScale: a human's Torso 40, a leg 30). The reader checks them
  against a grown adult of the race (Loadout legality, above), the build
  against the pawn it made, whose smaller body may give a part less health
  (`squad_4v4: Pawn 12's Torso has 40 health, which an injury of severity
  40 destroys`). It is made and
  added as Pawn_HealthTracker.AddHediff adds it (no permanent-scar roll: a
  fresh wound), so injuries that put the pawn in pain shock down it (and a
  downed pawn is undrafted), and a bleeding one bleeds from the first tick;
- a fire of `fire_size` is attached to the pawn (FireUtility.TryAttachFire,
  which stops its jobs): a standing pawn answers it through its
  BurningResponse, a downed one burns until someone beats it out.

Both are listed pawns' only, like the loadout overrides.

### Life outside the fight

A generated pawn is a fresh one: its mood need starts at 0.5
(Need.SetInitialLevel) and its thoughts are the fight's (docs/ARCHITECTURE.md,
Ai, "Mood"). A raider's expectation is ExtremelyLow (+30); a colonist's is
the colony's, which reads the colony's wealth, and with it its rooms, food,
rest, recreation, relationships and ideoligion lie outside the fight. Two
fields of a listed humanlike stand for that life, applied with the starting
conditions above:

- `mood` sets the level the fight starts at, 0 to 1, in place of the 0.5.
  Need.CurLevel's whole range is a player's to reach (a colonist on the
  edge of a break, a content one); the need seeks its instant level from
  there at the game's 0.0072 up or 0.0048 down every 150 ticks;
- `mood_offset` adds mood points to the thoughts' total in the instant
  level (Need_Mood.CurInstantLevel: Clamp01(0.32 + (the thoughts + the
  offset + a colonist's difficulty offset) / 100)): +20 for a colony whose
  expectations and comforts give that much, -30 for a miserable one. Any
  finite number is accepted; the clamp holds the level to 0 to 1.

The canonical writer leaves `mood` out when absent and `mood_offset` when 0,
so a document without them keeps its meaning and its bytes. The mood moves
Combat Extended's suppression threshold (CompSuppressable.SuppressionThreshold:
sqrt(mood - 0.2) times 131.25 for a human without traits, 71.89 at 0.5,
45.47 at 0.32, 0 at or below 0.2), the one rule of a fight that reads it.

At build time a pawn missing every part an apparel covers does not wear it
(Wear's HasPartsToWear), as in the game. The overrides are per listed pawn: a
`points` squad's pawns come from the group maker with drawn kinds and
xenotypes the spec cannot name, and a squad- or team-wide default for listed
pawns would give a second spelling of the same fight, which the canonical
form forbids.

The format keeps its name. The fields are additions a reader that knows
them reads with today's meaning for every document without them, and the
canonical writer leaves them out when empty, so today's files, the
documents embedded in replays and evaluation reports, and the golden fights
load and write back unchanged. A reader from before them refuses a document
that uses them by its strict unknown-key rule, naming the field.

### Raid

| Field | Value |
| --- | --- |
| `groups` | `random` (default): PawnsArrivalModeWorker_EdgeWalkInGroups, the game's split into 1 to 3 arrival groups; `one`: PawnsArrivalModeWorker_EdgeWalkIn |
| `can_timeout_or_flee` | LordJob_AssaultColony's canTimeoutOrFlee, default true; false only for an `assault_colony` raid (RaidStrategyWorker_StageThenAttack keeps LordJob_StageThenAttack's default) |
| `points` | IncidentParms.points, recorded for raid balancing |
| `edges` | the edges the raid may enter from (`north`, `east`, `south`, `west`, each once); left out for the map's attacker edges |

### Options

| Field | Default | Value |
| --- | --- | --- |
| `seed` | 0 | the seed the env and tools use when the caller gives none |
| `timeout_ticks` | 10800 | positive |
| `update_rate_ticks` | 1 | 1 to 15, Thing.UpdateRateTicks |
| `difficulty` | `Rough` | a DifficultyDef |
| `threat_scale` | 1 | positive; multiplies the squads' points |
| `simple_sidearms` | `false` | enable Simple Sidearms combat rules and backup weapon generation |
| `run_and_gun` | `false` | allow moving fire for both teams |

### Simple Sidearms and Run and Gun

These switches work independently with vanilla and Combat Extended. Add
either or both to the scenario's existing `options` object.

```json
{"simple_sidearms": true, "run_and_gun": true}
```

For a repeatable loadout, give a pawn specific weapons.

```json
{
  "kind": "Colonist",
  "weapon": "Gun_SniperRifle",
  "sidearms": ["Gun_Autopistol", {"def": "MeleeWeapon_Knife", "stuff": "Steel"}]
}
```

**Simple Sidearms** uses the Basic preset. Omit `sidearms` to keep
generated backups, or set it to `[]` to remove them. Eligible pawns roll
once. The first attempt requires a roll below 50%, the second below 25%.
Weapon tags, price, material, traits and carrying limits narrow the choices.
The primary counts toward the three slots and the limit of two per kind.
A standard adult can pick up a melee weapon under 1.9 kg or a gun under
2.7 kg. The limits scale with carrying capacity. Explicit loadouts can
exceed those limits.

- A weapon switch stows the held item and draws the chosen one immediately.
  A drafted choice stays selected until undrafting.
- A melee order can draw a blade. On a vanilla melee swing, the defender
  can also switch and may drop the old weapon. Recovery depends on the
  higher of Shooting and Melee. CE's own melee verb skips that reaction.
- A vanilla shooter can pick a better gun for the distance during early
  aim. A spent one-use launcher can be replaced from inventory. A drafted
  pawn waiting between attacks also checks its preference every 100 ticks,
  comparing passions first and skills second.
- CE retains its own inventory, reload and attack rules. Explicitly listed
  spare guns start loaded. A gun added by Simple Sidearms receives no extra
  ammunition. CE can stow an empty gun drawn by an automatic preference
  check. A controller cannot order that draw without compatible rounds.

**Run and Gun** assumes the toggle is on for both teams. A drafted colonist
or a non-colonist with a ranged weapon checks for a visible threat every
ten ticks during a move. Hold fire suppresses the scan. The pawn keeps
moving during aim and cooldown, and a new move can preserve the shot.
While shooting on the move, movement costs 10% more ticks with a light
weapon and 40% more at 3.4 kg or above, rounded down. Vanilla weapon
accuracy is multiplied by 0.9. CE uses its own firing calculation.

These rules cover combat. Custom presets, the weapon management UI,
out-of-combat retrieval and saved loadouts are outside the simulator.
The [weapon actions](formats.md) keep their existing observation layouts.

### Owners of map structures

The map's defender things belong to the first team on the defender side;
otherwise, in a raid, to the first team of a player faction (the colony the
raid targets); otherwise to no faction, so a skirmish's doors are factionless
and both sides open them. A map file's attacker things belong to the raid
team, else to the first team that does not defend (`defending_team`,
`attacking_team`).

## rwsim-map-1

```json
{
  "format": "rwsim-map-1",
  "name": "sample_base",
  "source": "hand-written test fixture",
  "width": 30,
  "height": 24,
  "default_terrain": "Soil",
  "terrain": [{"x": 3, "z": 3, "def": "Gravel"}],
  "roofs": [{"x": 11, "z": 7, "def": "RoofConstructed"}],
  "things": [
    {"def": "Door", "stuff": "Steel", "x": 10, "z": 10, "faction": "defender"},
    {"def": "Turret_MiniTurret", "stuff": "Steel", "x": 8, "z": 13, "faction": "defender",
     "power_on": true, "fuel_ratio": 0.5},
    {"def": "Battery", "x": 14, "z": 13, "rot": "east", "faction": "defender", "value_tag": "high_value"}
  ],
  "zones": {"defender_cells": [{"x": 12, "z": 9}], "attacker_edges": ["west", "north"], "colony_center": {"x": 14, "z": 10}}
}
```

| Field | Value |
| --- | --- |
| `format` | `"rwsim-map-1"` |
| `name`, `source` | strings: the layout's name and where it came from (an export, a blueprint, a mod prefab) |
| `width`, `height` | positive; the map need not be square |
| `in_vacuum` | optional boolean, default false. Enables room vacuum, life support and pawn vacuum exposure |
| `default_terrain` | a TerrainDef, default `Soil`. Use `Space` around substructure on orbital maps |
| `terrain` | sparse `[{x, z, def}]`, each cell at most once |
| `foundations` | optional sparse `[{x, z, def}]` of permanent foundation TerrainDefs. Use `terrain` at the same cell for a constructed floor or the ground beneath the foundation |
| `roofs` | sparse `[{x, z, def}]` of RoofDefs, each cell at most once |
| `things` | in spawn order, below |
| `zones` | optional, below |

A thing:

| Field | Value |
| --- | --- |
| `def` | a ThingDef of category Building, Plant or Item (pawns come from the scenario's teams) |
| `stuff` | exactly when the def is made from stuff, of a stuff category the def accepts |
| `x`, `z` | the position GenSpawn takes (the centre cell of a multi-cell footprint, GenAdj.OccupiedRect) |
| `rot` | `north` (default), `east`, `south`, `west`; a def that cannot rotate faces its defaultPlacingRot unless it is a non-square building |
| `faction` | `defender`, `attacker` or `neutral` (required) |
| `hp_ratio` | (0, 1]: hit points as a share of MaxHitPoints, rounded, at least 1 |
| `power_on` | CompPowerTrader.PowerOn, only for a def with one |
| `fuel_ratio` | [0, 1]: CompRefuelable.fuel as a share of fuelCapacity, only for a def with one |
| `ammo_ratio` | [0, 1], on a Combat Extended pack set: a turret whose gun has CompAmmoUser (Building_TurretGunCE) holds this share of its magazine (CompAmmoUser.curMagCount over MagSize, rounded) of its selected round, as a save holds it. Left out, the turret keeps what its first spawn gives it: a full magazine unless it is the player's (Building_TurretGunCE.SpawnSetup on the colony's map) |
| `open` | Building_Door.openInt as a save holds it, only for a door: the door spawns fully open (ticksSinceOpen at TicksToOpenNow, as Building_Door.ExposeData sets it on load); without `hold_open` it closes after a friendly pawn touches it |
| `hold_open` | Building_Door.holdOpenInt, only for a door; a door held open and open gives free passage (a hostile pawn walks through it) |
| `value_tag` | a designer's tag for the env (lowercase letters, digits and underscores), such as `high_value` |

Footprints stay inside the map. One power conduit can run under a compatible
building on the same cell, such as a wall or a door. A building that transmits
power occupies the connection itself. Give an undrafted AI squad
`"lord": "man_turrets"` to crew nearby friendly mortars. A Vanilla mortar
starts with an empty shell chamber. Place `Shell_HighExplosive` nearby for
the crew, or use `ammo_ratio` to set the starting magazine on a Combat
Extended map.

Zones:

| Field | Value |
| --- | --- |
| `defender_cells` | `[{x, z}]`: where a defender team stands; each must be standable and reachable from the attacker edges through doors. Left out, they are the standable cells of the rect around the defender's buildings that the attacker edges reach that way |
| `attacker_edges` | the edges raiders enter from, at least one, each once; left out, all four |
| `colony_center` | `{x, z}`; left out, the centre of the rect around the defender's buildings |

`north` is the row z = height - 1, `east` the column x = width - 1.

### Orbital boarding

`raid_orbital_ebon_hawk` and `ce_raid_orbital_ebon_hawk` put the furnished
Tier 0 Ebon Hawk at an orbital dock. Boarders arrive from the east platform.
The enlarged hangar uses a steel autodoor and powered vac barriers. Oxygen
pumps draw on the ship's power network. Boarders and part of the defender
squad wear full vacsuits. `raid_orbital_breach` and
`ce_raid_orbital_breach` use a smaller station with a single exposed
generator supplying both its barrier and pump. The boarders include Starjacks.

Vacuum above 0.5 makes a room deadly for a pawn with resistance below 0.75.
An undrafted vanilla pawn seeks reachable air when exposure reaches its
first visible stage. Policy candidates reserve a retreat cell when an
exposed pawn can reach one. Destruction of life support emits a dedicated
reward tag. Resistance combines the race, active genes, apparel and health
modifiers. Non-flesh races and mechanoids are immune.

On a map with `in_vacuum`, exterior deck is traversable vacuum. `Space`
terrain is impassable, so a walk-in raid requires a connected deck from its
arrival edge. Seal each compartment with airtight walls and roof, and put
powered oxygen pumps where they should restore pressure. A power loss opens
a vac barrier to air exchange while pawns can traverse it at any power level.
Destroying substructure can open a compartment to space.

Use `--schema space` with `rwsim_soak --control policy` to exercise the
orbital features. [Observation fields](formats.md#orbital-observation-schemas)

### Dihedral transforms

`dihedral_transform` t in 0 to 7 first mirrors the map when t >= 4, taking x
to width - 1 - x, then turns it t % 4 quarter turns clockwise, each taking
(x, z) to (z, width - 1 - x) and swapping width and height. Facings and attacker edges
turn with it: a quarter turn takes north to east, the mirror swaps east and
west. A multi-cell thing covers the transformed cells of its footprint; it
turns with the map, except that a def that cannot rotate keeps its
defaultPlacingRot when it is square or not a building (the rule
`Gravship.GetPlacementValues` applies), its position moving so the footprint
still lands on those cells. Transforms 1 and 3 undo each other; every other
transform is its own inverse.

## Blueprint converter

`tools/maps/import_blueprint.py` (Python standard library) turns a RimWorld base
layout into an rwsim-map-1 file. It checks the result with the loader's rules
(`tools/maps/validate.py` mirrors `map_plan_from_json` and `validate_map_plan`)
before it writes; the C++ loader stays the canonical reader.

```sh
python3 -m tools.maps.import_blueprint INPUT -o data/maps/train/NAME.json \
    [--pack data/packs/vanilla.json] [--mapping TABLE.json] [--faction defender|attacker|neutral] \
    [--margin 12] [--name NAME] [--report REPORT.json] [--def DEFNAME] [--library PATH ...]
```

| Option | Meaning |
| --- | --- |
| `--pack` | the rwsim-defs-1 pack every name is checked against (default `data/packs/vanilla.json`) |
| `--mapping` | a mapping table tried before the committed one (below) |
| `--faction` | the owner of the layout's buildings (default `defender`) |
| `--margin` | cells of open ground on every side (default 12; below) |
| `--name` | the map's name (default: the layout's defName, blueprint name or file name) |
| `--report` | where to write the conversion report (below) |
| `--def` | the PrefabDef or StructureLayoutDef to convert when the file holds several |
| `--library` | an XML file or folder (searched recursively) whose PrefabDefs and SymbolDefs the input uses, such as the game's `Data/Odyssey/Defs/PrefabDefs` (repeatable) |

The command prints one line with the map size and the counts; on any error it
prints `import_blueprint: error: ...`, writes nothing and exits 1.
`data/maps/samples/imported_prefab_base.json` is the conversion of
`tools/maps/testdata/prefab_outpost.xml` with `--name imported_prefab_base`; a
Python test keeps the two in step and a C++ test (`test_imported_map.cpp`) loads
it under all eight dihedral transforms and builds it.

### Inputs

The format is read from the content. The mod formats were checked against the
mods' source: Vanilla Expanded Framework (KCSG) at commit `b204aabe` (the 1.6
release), Real Ruins at `5f88e8bf`, Fluffy's Blueprints at `dd90d346` and its
1.6 continuation (rimhunter/blueprints) at `8100e931`.

| Input | Recognised by | Placement |
| --- | --- | --- |
| RimWorld 1.6 PrefabDef XML (the Core and DLC prefabs; also what VEF's "Export prefab(s)" writes) | `<PrefabDef>` under the root | PrefabUtility.SpawnPrefab at rotation North with the prefab's root (its bottom-left internal corner, PrefabUtility.GetRoot) at the origin: terrain, the things (each entry's `rects` cell by cell, then `positions`, else `position`), wall attachments, then the sub-prefabs; a thing's cell is turned by the prefab's rotation (GetAdjustedLocalPosition) and, for a def that cannot rotate, moved by GenAdj.AdjustForRotation from its defaultPlacingRot (GetAdjustedThingLocalPosition); a sub-prefab's position is adjusted for its size (GetAdjustedPrefabLocalPosition) and its rotation turned by `relativeRotation`. `hp` sets hit points |
| VEF KCSG StructureLayoutDef XML (Vanilla Base Generation Expanded and the other VE structure packs) | `<KCSG.StructureLayoutDef>` under the root | `layouts` are layers of rows split on `,` with `.` empty; the first row is the south row (z = 0) and the first symbol the west column; layer by layer, south to north, west to east (LayoutUtils.Generate). A symbol is a `KCSG.SymbolDef` (`thing`, `replacementDef`, `stuff`, `rotation`, `fuelPercent`, `spawnPartOfFaction`, `pawnKindDef`) or a name VEF generates: `Thing`, `Thing_Stuff`, a PawnKindDef, and any of them with `_North`, `_East`, `_South` or `_West` for the rotation (StructureLayoutDef.HotGenerateRotationSymbols; the 1.5 `Thing_Stuff_Rotation` names read the same way). `terrainGrid` names TerrainDefs; `roofGrid` holds 1 (RoofConstructed), 2 (RoofRockThin), 3 (RoofRockThick). A building is refuelled to its symbol's `fuelPercent`, full when unset, as KCSG does |
| Structure Framework v1 XML (Structure Editor export) | `<StructureFramework.StructureDef>` under the root | `things` lists each thing's `thingDef`, `position`, optional `stuffDef` and `rotation`. Scenario teams provide pawns. The report records omitted scripted modifiers |
| Planning Extended plan (`.pln`) | `<savedPlanInfo>` root | Wall and door marks enclose rooms. Indoor cells receive floors and roofs. Floor colors guide material choice, and indoor object marks place passable furniture and cover. Omitted positions denote the origin |
| Beeteedubs furnished gravship (`.btd`) | `BTD_GRAVSHIP_V1` | Preserves separate foundation, floor and roof layers and places conduits before furnished buildings. Refuelable buildings start full |
| Real Ruins snapshot (`.bp`, gzip, or its unpacked `.bp.xml`) | gzip bytes or a `<snapshot>` root | `<cell x z>` offsets from the saved rect's corner hold `<terrain def>`, `<roof/>` (RoofConstructed, as BlueprintLoader restores it) and `<item def stuffDef rot>`; items nested in an item are its contents. BlueprintLoader's replacements apply: CollapsedRocks is a granite wall, an empty MinifiedThing is dropped, and a missing def marked `isDoor` or acting as a wall (`actsAsWall`, a single-stack name with "wall", Cooler, Vent) takes the table's `roles` |
| Blueprints mod file (Fluffy's Blueprints and its continuation) | `<Blueprint>` holding `<BuildableThings>` | each `<li>` has `ThingDef` or `TerrainDef`, `Stuff`, `Position` and `Rotation` (number or name); a position is the offset from the centre cell bottomLeft + ((w - 1) / 2, (h - 1) / 2) of `Size`; Scribe leaves out a zero position, North and no stuff |

There is no grid format of the converter's own: a KCSG grid with VEF's
generated symbol names (`Wall_BlocksGranite`, `Door_Steel`, `Sandbags_Cloth`)
already draws a base by hand, and a hand-made map that needs zones is written
in rwsim-map-1 directly. The loader derives the placement zones for converted
maps.

### Rules

1. **Names.** A def resolves, in order: an exact entry of the `--mapping` table
   then of the committed table; the pack's def of that name; the first
   matching pattern (user's table first); the table's `roles` entry when the
   input records what the thing does (Real Ruins). Anything else is an unknown
   def: the conversion stops and lists every unknown name with where it was
   read, so one table covers them all.
2. **Spawning.** Things spawn in the input's order. A later thing removes the
   earlier things under its footprint that GenSpawn.SpawningWipes names (an
   edifice replaces an edifice, and a transmitter replaces a conduit under
   its footprint). For a
   PrefabDef, PrefabUtility.SpawnThing's GenSpawn.CanSpawnAt comes first: a
   thing whose position cell holds an impassable thing (a door listed after the
   wall on its cell), or an indestructible thing it would wipe, does not spawn.
   The report counts these as `wiped` and `blocked`.
3. **Combat role.** A survivor is kept when the fight can feel it, read from its
   def rather than from a list of names: a door, a turret
   (`building.turretGunDef`), a trap (`building.isTrap`), an explosive
   (CompExplosive), power (a generator, battery, or transmitter), anything
   Impassable or PassThroughOnly, and anything with cover
   (ThingDef.Fillage above None, what CoverGrid registers: sandbags,
   barricades, workbenches, beds, sculptures). A wall attachment
   (`building.isAttachment`) is left out, as are standable buildings without
   cover (floors, rugs, spots), plants
   without cover (trees, bushes, cacti and stumps stay), items that do not
   explode or are equipment (chemfuel and shells stay) and every category a map
   does not hold (filth, pawns). Pawn symbols and corpses are noted, not placed:
   pawns come from the scenario's teams.
4. **Stuff.** A def made from stuff gets the stuff its table entry forces, else
   the input's stuff (through the tables' `stuff` names and patterns) when that
   stuff can make it (StuffProperties.CanMake), else GenStuff.DefaultStuffFor:
   the def's defaultStuff, else the first of WoodLog, Steel, Plasteel,
   BlocksGranite, Cloth and Leather_Plain that can make it, else the first
   stuff in def order that can (what ThingMaker.MakeThing assigns a prefab
   thing without one). A stuff on a def without stuff is dropped. Both are
   counted in the report.
5. **Facing.** A PrefabDef thing whose def cannot rotate faces its
   defaultPlacingRot (PrefabUtility.SpawnThing); the mods spawn with the facing
   they read (GenSpawn.Spawn). A def the loader holds to defaultPlacingRot
   (cannot rotate and square, or not a building) always gets it.
6. **Owners and state.** Buildings take `--faction` (Thing.SetFaction where
   ThingDef.CanHaveFaction); natural rock, plants and items are `neutral`, and
   so is a KCSG symbol with `spawnPartOfFaction` false. `hp` becomes `hp_ratio`
   over Thing.MaxHitPoints (the stat's base plus the stuff's offset, times its
   factor, then StatWorker.FinalizeValue's roundToFiveOver and rounding); hit
   points at or above the maximum leave it out. KCSG fuel becomes `fuel_ratio`.
   Generators, batteries and work tables (the bills tab, ITab_Bills) carry
   `value_tag: "high_value"`, as the raid arenas tag theirs. The def supplies
   initial fuel when the input omits it. For a Combat Extended turret whose
   magazine replaces Vanilla fuel, `fuel_ratio` also sets the initial magazine
   share. An explicit `ammo_ratio` takes precedence. The map's connections and active
   supply determine which consumers have power.
7. **Shared cells.** A compatible building can occupy a cell with one conduit.
   Other overlapping footprints stop the conversion and name both things.
8. **Terrain and roofs.** A vanilla TerrainDef is kept, a table maps a modded
   one. Unknown and temporary terrains are reported and left at the default.
   A foundation and a floor can occupy the same cell. Roofs keep their RoofDef.
9. **Framing.** The map is the rect around the layout's declared size, the kept
   footprints, terrain and roofs, padded by `--margin` cells of Soil on every
   side. The default 12 leaves room for a walk-in raid: EdgeWalkIn.Arrive
   spreads a group up to 8 cells from its entry cell
   (CellFinder.RandomClosewalkCellNear), so the raid lands outside the walls.

### Mapping table

`tools/maps/fallback_mapping.json` is committed and always tried after a
`--mapping` table of the same shape:

```json
{
  "format": "rwsim-blueprint-mapping-1",
  "things": {"ModWall": {"def": "Wall", "stuff": "Steel"}, "ModLamp": {"skip": "decoration"}},
  "thing_patterns": [{"match": "*wall", "def": "Wall"}],
  "roles": {"door": {"def": "Door"}, "wall": {"def": "Wall"}},
  "stuff": {"ModSteel": "Steel"},
  "stuff_patterns": [{"match": "blocks*", "stuff": "BlocksGranite"}],
  "terrain": {"ModFloor": "Concrete"},
  "terrain_patterns": [{"match": "*tile*", "terrain": "MetalTile"}]
}
```

| Member | Value |
| --- | --- |
| `things` | exact def names: `{"def", "stuff"?}` (a vanilla building, plant or item, and a stuff that can make it) or `{"skip": "reason"}`; checked before the pack, so an entry can also replace a vanilla def |
| `thing_patterns` | `{"match", "def", "stuff"?}` or `{"match", "skip"}`, case-insensitive globs tried in order after the pack |
| `roles` | the def for an unknown thing whose input says it is a `door` or a `wall` |
| `stuff`, `stuff_patterns` | a vanilla stuff for a modded stuff name |
| `terrain`, `terrain_patterns` | a permanent vanilla TerrainDef for a modded terrain name |

Members starting with `_` are comments. Every def and stuff a table names is
checked against the pack when it loads. The committed table holds:

- the vanilla defs the sim refuses to spawn: the jammed and hackable doors
  (GrayDoor, AncientBlastDoor) become ordinary doors, a steel one for the blast
  door, and the things whose light the sim does not model (sealed and security
  crates, ProximityDetector, VoidMonolith, AtmosphericHeater,
  AncientMechGestatorTank and the two activators) are skipped with that reason;
- patterns for modded structures, first match wins: embrasures as walls
  (vanilla has no impassable cover that shots pass, and a wall keeps the
  perimeter closed), sandbags, barricades and barriers, turrets as the
  mini-turret, names ending in `door` or `gate` (or holding `door_`) as doors,
  names ending in `wall` (or holding `wall_`) as walls, fences;
- Real Ruins' roles, door and wall, as its BlueprintLoader replaces them;
- modded stone blocks (`blocks*`) as granite blocks.

### Report

`--report` writes `rwsim-blueprint-report-1`: the input, its format and layout,
the map (name, size, margin, things, terrain and roof cells), and `counts`
with `read`, `kept`, `mapped`, `fallback_mapped`, `skipped`, `stripped`,
`wiped` and `blocked` (every thing read lands in exactly one of the last six;
`kept` is mapped plus fallback-mapped). Per def: `mapped` (vanilla defs kept,
by name), `fallback_mapped` (`"ModWall -> Wall"` with the table rule),
`skipped` and `stripped` (with the reason), `wiped`, `blocked`,
`stuff_defaulted` (`"Wall <- Cloth"` with the stuff given and why),
`stuff_dropped`, `hp_clamped`, `chance_kept` (things whose spawn chance was
below 1), `terrain` (mapped, fallback-mapped and skipped names), `roofs`, and
`notes` for what was read but placed nowhere (pawns, corpses, contents,
fields the game's classes do not have).

### Limits

- A spawn chance below 1 (`chance`) is kept as certain: the map is the fullest
  version of the layout, and the report counts those things.
- Stack counts are not part of rwsim-map-1; an item stands as one thing.
- PrefabUtility.SpawnThing's CanSpawnAt tests that read the target map
  (terrain affordance, interaction cells, terrain walkability) are not applied,
  and wall attachments are left out rather than placed by
  RoomGenUtility.CanPlaceWallAttachment.
- A modded def inside a rotated sub-prefab is adjusted with the size of the
  vanilla def it maps to; its own size is unknown.
- KCSG's random stuffs (`randomizeWallStuffAtGen`, `randomizeStuff`, a wall
  symbol without stuff) take the default stuff rule; the difficulty factor of
  CompRefuelable.Refuel is not applied to `fuelPercent`; KCSG's test that keeps
  plants off player floors is not applied; `foundationGrid`, `underGrid` and
  `tempGrid` are noted and dropped; colours, styles and `spawnConduits` change
  nothing in a fight.
- Real Ruins does not save hit points (the mod randomizes them on spawn), so a
  ruin converts at full hit points.
- A Blueprints file lists blueprints; they convert as built things.
- XML inheritance (`ParentName`, `Abstract`) in an input file is refused.

## Building a scenario

`make_simulation(pack, spec, seed, data_dir)` (`scenario.hpp`) makes a
Simulation with the spec's update rate and difficulty and the caller's seed
(`options.seed` is only the default the env and tools use), then
`build_scenario` turns the spec into the fight:

1. Factions: one per distinct FactionDef, in team order; teams of one
   FactionDef share it. Two factions are allies when both are on the player's
   side (the player faction, and factions that are neither `naturalEnemy` nor
   permanently hostile to it, such as `OutlanderCivil` and the `Empire`,
   unless their teams say `hostile`), hostile otherwise. A scenario has at
   most one player FactionDef.
2. The map, its structures owned as above (Owners of map structures).
3. The pawns: a listed pawn is generated as a raid's group member would be
   (PawnGroupKindWorker_Normal's request, with its forced xenotype and
   genes) and then takes its loadout (psycasts, apparel, medicine, drugs,
   rounds) and its `weapon`; a
   `points` squad is a Combat pawn group of the faction for
   `points * threat_scale`, its raid strategy the squad's lord
   (`assault_colony` is ImmediateAttack, `stage_then_attack`
   StageThenAttack), drawn again when the group comes out empty (the game's
   raid would fail and the storyteller fire another). A kind with royal
   titles (the Empire's) is generated with the title PawnGenerator draws
   for it, held in its own faction or, for another faction's kind, in a
   royal faction of the fight (FactionManager.RandomRoyalFaction; the
   reader refuses such a kind when the fight has none). The pawn receives
   the title's psylink and granted abilities. Speech stays out of combat
   orders. Gear quality rises to the title's minimum. A player squad's pawns
   take its `hostility_response`, and their gear is as a saved colony holds
   it: on a Combat Extended pack set each gun's BipodComp has run
   PostLoadInit, so a drafted colonist's LMG sets its bipod up while it
   waits, which a raider's freshly generated gun never does (the fight-start
   convention, docs/ARCHITECTURE.md, Ai, "The fight-start tick (Combat
   Extended)").
4. The teams not on the edge spawn on their side zones, then the raid walks
   in group by group.
5. `Simulation::start`, then the lords: the raid's, one per arrival group with
   one raid seed (RaidStrategyWorker.MakeLords); each other squad's own: a
   raid of one group for `assault_colony` and `stage_then_attack`,
   LordJob_DefendPoint for `defend_point` (at the colony centre for a squad on
   the defender side, else at the squad's centre, the start cell nearest the
   mean of its pawns' starts), LordJob_ExitMapBest for `exit_map_best`, and
   LordJob_ManTurrets for `man_turrets`.
   Kidnapping and stealing are deferred, so raid lords take them false.
6. The drafted squads are drafted, with fire at will.

The `ScenarioInstance` it returns gives the env each team's faction, role
(with a defending team, the teams not hostile to it defend and the rest
attack; otherwise every team skirmishes), seat (colonist, ally or raider),
squads (control, lords, defend point, centre and pawns with kind, VIP value,
lord and start), objectives (the colony centre for attackers, the defend
points for defenders), the map layout, the raid's arrival, the timeout and
the seed.

## Randomness

Everything a scenario draws comes from fixed streams at tick 0
(`sim/scenario/include/rwsim/scenario/rng_purposes.hpp`): the arena from
`kArena`, side placement from `kSidePlacement`, the raid's arrival from
`kRaidArrival`, the pawn generator from `kPawnGen` (entity: the listed pawn's
index in the scenario) and `kPawnGroup` (entity: the squad's index), and the
raid seeds of the lords from `kRaidSeed`. A map file draws nothing. The same
scenario and seed give the same map, pawns, positions and lords.

## DLC encounters

These library scenarios set up combat decisions without prescribing an action.
Use `v4_dlc` for vanilla. For Combat Extended, prefix the scenario name with
`ce_` and use `v4_ce_dlc`. See [enemy fields](formats.md#dlc-observation-schemas).
Team 0 is the colony. Use vanilla control for team 1 in the first table so
the game's creature, mech and ability jobs run.

| Scenario | Starting situation |
| --- | --- |
| `dlc_entity_assault` | Mixed entities including a devourer and a shambler |
| `dlc_mech_support` | War queen, apocriton and escorts |
| `dlc_hive_queen` | An insect queen and escort in spray range |
| `dlc_nociosphere` | Projectile, skip and pulse attacks |
| `dlc_cult` | A gunner with Death Refusal and a ghoul |
| `dlc_revenant` | Four colonists near a hidden revenant |
| `dlc_manhunter_thrumbo` | An alpha thrumbo with Terror Roar |
| `dlc_shambler_watch`, `dlc_shambler_pursuit` | A distant shambler on guard duty or assaulting, 235 cells away |
| `dlc_manhunter_lane`, `dlc_manhunter_close` | A teammate beside a sniper's firing lane or directly in front of a revolver |
| `dlc_hunter_fuse` | Two fighters inside a hunter drone's blast radius before it arms |
| `dlc_raid_orbital_wasps` | A lone rifle user and three wasps at one or two cells on an orbital station |
| `dlc_raid_station_wall` | An ancient wall blocks the path and a powered turret covers a different lane |
| `dlc_manhunter_hunt` | A wounded donkey near a hunter, with three allies far away |

Both sides of the following encounters can be assigned a policy.

| Scenario | Starting situation |
| --- | --- |
| `dlc_raid_quarry` | Neutral sandstone, a downed raider and a distant survivor in a second squad. The starting casualty cannot rout the survivor before combat begins. |
| `dlc_raid_life_support` | A melee fighter next to a defender can also target a distant oxygen pump. |
| `dlc_long_approach` | Four fighters face a machine gunner across more than 120 cells with scattered cover. |
| `dlc_raid_battery` | Two empty turrets and one loaded turret have a firing line. In CE the attacker has one round and no spares. |
| `ce_dlc_empty_lmg` | A gunner has an empty LMG and no ammunition or sidearm. CE only. |

These are authored situations. A pawn may choose to move in or out of a
firing lane and a drone may die before its fuse expires. Starting positions
do not force those outcomes. The simulation covers combat, including
reloading and changing weapons. It does not model the time a hunter's
teammates would have spent on colony work.

## Combat mechanoid scenarios

| Scenario | Colonists | Mechanoids | Ruleset |
| --- | --- | --- | --- |
| `mech_cluster_skirmish` | Four drafted colonists with industrial and spacer gear | Scyther, Lancer, Pikeman and Militor | Vanilla |
| `raid_mechanoids_killbox` | Five drafted colonists in a fortified killbox | One Centipede Gunner, two Lancers, two Scythers and three Militors on an assault duty | Vanilla |
| `ce_mech_skirmish` | Four drafted colonists carrying AP, EMP, ion and FMJ ammunition | Scyther, Lancer, Centipede Gunner and Militor | Combat Extended |

The library soak includes all three. Skirmishes use asymmetric rosters on
terrain generated for both sides.

Vanilla AI against vanilla AI, seeds 1 to 100 for each scenario:

| Scenario | Colonist wins | Mechanoid wins | Timeouts |
| --- | ---: | ---: | ---: |
| `mech_cluster_skirmish` | 44 | 54 | 2 |
| `raid_mechanoids_killbox` | 45 | 55 | 0 |
| `ce_mech_skirmish` | 45 | 46 | 9 |

## Power-grid killbox

The four scenarios share a west firing lane, a south service entrance, and
two mini-turrets fed by a wood-fired generator and a battery outside the
compound. The exposed run crosses the yard before entering the service door
opening. Cutting its horizontal section separates the supply from both
turrets. The hidden variants use the same path and supply, with hidden
conduits in the run. The generator and battery remain exposed.

| Schema | Exposed conduit | Hidden conduit |
| --- | --- | --- |
| `v4` | `raid_power_grid_killbox` | `raid_power_grid_killbox_hidden` |
| `v4_ce` | `ce_raid_power_grid_killbox` | `ce_raid_power_grid_killbox_hidden` |

```sh
build/rwsim_balance --seeds 100 \
  --only raid_power_grid_killbox,raid_power_grid_killbox_hidden,ce_raid_power_grid_killbox,ce_raid_power_grid_killbox_hidden
```

Use `--schema v4` with the policy soak to select `v4` or `v4_ce` from the
scenario's ruleset. The CE maps start with filled turret magazines.

## Balance

Use `build/rwsim_balance` to check how often each side wins with the built-in AI on both teams. Keep the same seeds while adjusting the scenario. To compare different controllers, [swap their starting sides](eval.md).

### The Combat Extended library

Scenarios whose names start with `ce_` use the [Combat Extended overlay](data-pack.md#the-combat-extended-pack). Try `ce_duel_cover` for a small case or `ce_squad_4v4_fireteam` to inspect suppression and reloading.

## Crewed emplacement raids

`raid_firebase_mortars` uses the 120 by 100 Firebase Kestrel layout with
nearby shells and a crew squad. `ce_raid_manned_battery` has a Combat
Extended M240B and 81mm mortar at a small fortified outpost. Both start
their designated crew with `"lord": "man_turrets"`, which selects the
native ManClosestTurret duty. Regular Defend and DefendBase duties follow
their stock duty trees. Give the new mount observation schema to externally
controlled defenders where they should issue their own crew orders.

Use `rwsim_soak --control policy --schema mount` with either ruleset.

## Gear and siege raids

`raid_armory_suitup` and `ce_raid_armory_suitup` start lightly dressed
colonists, some unarmed, in the 250 by 250 orchard citadel
(`maps/gear/train/citadel_armory_250.json` or `citadel_armory_ce_250.json`
with Combat Extended's steel flak vests). The salt pans and their
three-gate keep are reserved for evaluation. Generate those matchups with
`tools.maps.catalog eval --collection gear` and the appropriate suit-up
template. Each armory holds loose apparel (recon armor, a flak vest, a
simple and a power armor helmet, a shield belt, a smokepop belt and a jump
pack), loose weapons (EMP grenades, a mace, an assault rifle, a chain
shotgun, molotovs) and three outfit stands: an anti-mech kit with a charge
rifle, an anti-humanoid kit with a chain shotgun, and a shielded breacher
with a mace. The raid walks in from far away: pirates under Vanilla,
mechanoids under Combat Extended. Give the defenders the gear schemas to let
them suit up.

`raid_armory_counterkit` puts a lightly armed team and a mortar crew
at Bastion Mortars against mechanoids. It uses the standard two rows
of loose gear, so a teacher can choose equipment for the arriving faction.

A map file's `Building_OutfitStand` takes `contents` (apparel and at most one
weapon, each `{"def", "stuff"}` or a def name) and `storage_allow` (the
ThingCategoryDefs its storage allows beyond the defaults: `Weapons` for a
weapon, `ApparelUtility` for a belt). The loader refuses contents the
stand's settings would not accept or a kit the Human body cannot wear
together.

A raid may also bring **siege crews**: squads after the first with
`"lord": "man_turrets"`, on a map file that places the raid's own
emplacements (`siege_camp_240`, `siege_battery_220`). A crew starts at the
seats of those emplacements, round robin, and mans them under
LordJob_ManTurrets while the rest of the raid walks in under its lord.
`raid_enemy_siege_mortars` brings two such gunners to the camp at Siege
Battery in the training split. Its staging cell is (108, 11). The caldera
at `siege_camp_240` is for evaluation.

Use `rwsim_soak --scenario-dir data/scenarios --control policy --schema gear`
with either ruleset.
