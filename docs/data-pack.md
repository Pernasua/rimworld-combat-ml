# The game data pack

The simulator reads the game's defs from a JSON pack, `rwsim-defs-1`, generated
from the installed game's Def XML and decompiled type declarations by
`tools/defs` (Python, standard library only) and bound into C++ structs by
`sim/data`. The pack is not committed; `data/manifest.json` is. `scripts/check.sh`
regenerates the pack when it is missing or stale.

## Inputs

`RWSIM_REFERENCE` (default `~/rimworld-reference/1.7.9833`) holds:

- `Data/<Mod>/About/About.xml`, `Data/<Mod>/Defs/**/*.xml` and
  `Data/<Mod>/Patches/**/*.xml` for Core, Royalty, Ideology, Biotech, Anomaly
  and Odyssey, copied from the installed game.
- `Assembly-CSharp/`, the ilspycmd decompile, used only for type declarations
  (which class a def or a `Class` attribute names, which def type a class
  belongs to);
- `GameVersion.txt` and `Assembly-CSharp/Properties/AssemblyInfo.cs` for the
  version strings.

`RWSIM_CE_REFERENCE` (default `~/rimworld-reference/combat-extended-1.6`)
holds the Combat Extended checkout the overlay pack is made from ("The Combat
Extended pack" below).

## Generator

`python3 -m tools.defs.build_pack [--reference DIR] [--out data/packs/vanilla.json]
[--manifest data/manifest.json] [--update-manifest] [--force]`

The generator reproduces `Verse.LoadedModManager`'s pipeline for the active
mod list (Ludeon.RimWorld, Ludeon.RimWorld.Royalty, Ludeon.RimWorld.Ideology,
Ludeon.RimWorld.Biotech, Ludeon.RimWorld.Anomaly, Ludeon.RimWorld.Odyssey, in
load order). The mod list is fixed in `build_pack.py`; each id must match the
lowercased `packageId` of a `Data/<Mod>/About/About.xml`.

1. `LoadModXML`: every `Defs/**/*.xml` of every mod, in mod order, read from
   the mod's load folders (`ModContentPack.InitLoadFolders`,
   `DirectXmlLoader.XmlAssetsInModFolder`): with a `LoadFolders.xml`, the
   entries for the game's version (else the highest defined version not above
   it, else `default`) whose `IfModActive`, `IfModActiveAll` and
   `IfModNotActive` hold, taken last entry first; without one, the mod's root
   (a version or `Common` folder there is not modelled and fails the build).
   Within a load folder files go in the ordinal order of their path relative
   to it (the game takes the file system's order, which is unspecified), and
   a path already read from a higher-priority folder is skipped. Only names
   ending in `.xml` are read and names starting with `.` are skipped, as the
   game does. Files are parsed with the node model in `tools/defs/xmldoc.py`
   (Verse.LoadableXmlAsset). A file that does not parse fails the build (the
   game would log and drop the file; the reference is pinned, so a parse
   failure means a broken input).
2. `CombineIntoUnifiedXML`: the root children of every asset appended to one
   document in that order. A root not named `Defs` is a warning; its children
   are still imported, as the game does.
3. `ApplyPatches`: every `Patches/**/*.xml` in the same order
   (`tools/defs/patches.py`). The Verse operations, with or without the
   `Verse.` prefix: PatchOperationAdd, Insert (its `order` defaults to
   Prepend; with Append each child goes right after the match, so they land in
   reverse order), Replace, Remove, AttributeSet, AttributeAdd,
   AddModExtension, Test, Conditional, FindMod (by `ModMetaData.Name`: the
   folder name of the official content, About.xml's `name` for a mod) and
   Sequence, with their C# members and `success`. A loaded mod assembly adds
   its own operations (Combat Extended's below); its class names resolve only
   when the mod is active. Each operation's worker follows the C# one,
   including its result (Conditional and FindMod without a branch to run,
   AttributeAdd that adds nothing). The XPath subset (`tools/defs/xpath.py`)
   is what the loaded patches use, with XPath 1.0's meaning: a location path
   or a union of them (`|`), absolute or relative to the document, steps
   separated by `/` or `//`, each step a name (dots allowed), `*`, `text()`,
   `.`, `@name` or `self::name` with predicates; a predicate is a position
   (`[2]`), `last()`, or `or`-joined terms, each an `=` comparison of two
   operands or one operand alone, an operand being a string literal, a
   relative path or `contains(a, b)`. A patch class, member or XPath form
   outside that set is an error, not a skip. Selections are made before an
   operation edits; the game iterates some of them live (XPathNodeList), so
   an Add, Insert, AddModExtension or attribute edit whose own selection would
   reach a node it added (through `//`, or beside an Insert) fails the build.
   Like the game, a patch file whose root is not `Patch`, or an element that
   is not `Operation`, is skipped with a warning, and a top-level operation
   that never succeeded is reported with a warning (`[Mod] patch operation
   PatchOperationX(xpath) failed`, a sequence naming its last failed
   operation). A def that a patch inserts at the top level gets `"@source"`
   `<Mod>/Patches/<relative path>` and is added after every mod's defs, as
   `DefDatabase` does with `LoadedModManager.patchedDefs`.
4. `ParseAndProcessXML`: `XmlInheritance.TryRegister` for every top-level node
   with a `Name` or `ParentName` attribute (skipped when its `MayRequire`
   fails), `XmlInheritance.Resolve`, then one JSON object per non-abstract
   def. The parent of a node is the latest-loading node of that `Name` in the
   node's mod or an earlier one (`GetBestParentFor`); a patch-inserted node
   prefers a patch-inserted parent, else the earliest. The merge
   (`RecursiveNodeCopyOverwriteElements`) copies the parent's resolved node and
   overwrites it with the child: the child's attributes replace the parent's,
   a child text replaces every parent child, named members recurse into the
   parent's first member of that name, `li` items (and members of fields
   marked `[XmlInheritanceAllowDuplicateNodes]`) append, and `Inherit="False"`
   on a member replaces the parent's member wholesale. A `Name` used twice by
   the same mod, a missing parent and an inheritance cycle are warnings with
   the game's fallback (the later registration is dropped, the node resolves
   to itself). An abstract def (`Abstract="True"` on the original node) is not
   emitted.
5. `MayRequire` and `MayRequireAnyOf` on a def node follow
   `LoadedModManager.ParseAndProcessXML`: the ids are lowercased, split on `,`
   and compared with the active list, and a def whose requirement fails is
   dropped. Below the def every element with a failing requirement is dropped
   (the game checks list items and def references in
   `DirectXmlToObjectNew.ValidateMayRequires` and leaves plain members alone;
   with the vanilla DLC list active the two rules give the same result). With
   all five DLCs active nothing is dropped, but the rule runs so the pack
   reflects the game's own filter. The attributes are absent from the output.

Each def's concrete C# type is resolved like `GenTypes.GetTypeInAnyAssembly`
through `tools/defs/deftypes.py`: the element name (or the resolved node's
`Class` attribute), first as an exact type name across the game's namespaces,
then case-insensitively (`<jobDef>` is a `JobDef`). The types are the
decompile's and, for each active mod with an assembly, the declarations of
the C# source its project compiles (every `**/*.cs` under the project folder
but `bin/`, `obj/` and the project's `Compile Remove` items; partial types
joined). A mod type outside the game's namespaces is found by its full name
only (`<CombatExtended.AmmoSetDef>`). The def is listed under
the type whose `DefDatabase` the sim registers: the non-abstract type nearest
`Verse.Def` in the class chain (`CreepJoinerFormKindDef` under `PawnKindDef`,
`ThingDef` under itself since `BuildableDef` is abstract). A def whose
database type is not in `RWSIM_PACK_DEF_TYPES`
(`sim/data/include/rwsim/data/def_fwd.hpp`, read at run time) is counted
under that type name in `skipped_def_types` and not emitted. An element name
that is not a Def type, or names an abstract type, is a warning (once per
name) and the def is skipped without being counted, as the game logs "is not
a Def type or could not be found" and skips it.

The lists of each registered type follow `DefDatabase<T>.AddAllInMods`: the
core mod's defs first, then the other mods in load order, then the patched
defs; a mod that declares the same defName twice keeps the first (warning);
a later mod's def with the defName of an earlier one replaces it at the end
of the list. A def without a defName fails the build (the game gives it a
random name).

The implied genes follow (`DefGenerator.GenerateImpliedDefs_PreResolve`,
`GeneDefGenerator.ImpliedGeneDefs`): with Biotech active, every
GeneTemplateDef in database order makes one GeneDef per SkillDef (Skill
templates) or per ChemicalDef with `generateAddictionGenes` (Chemical
templates), appended after the XML GeneDefs. Each carries the members
`GeneDefGenerator.GetFromTemplate` sets, as XML text (`"@source"` is
`ImpliedDefs`; the text members the sim ignores are left out). GeneTemplateDef
also goes through the pipeline even though the sim does not register it and
counts it in `skipped_def_types`. ChemicalDef is registered for the combat
drug effects and genes that reference it. An implied gene
whose name an XML gene already has fails the build.

## Power components

Power components use the same XML inheritance and overlay pipeline as other
ThingDef components. `CompProperties_Power` binds `compClass`,
`transmitsPower`, `basePowerConsumption`, `idlePowerDraw` and
`shortCircuitInRain`. A plant supplies power through its component class or
a negative authored consumption. `CompProperties_Battery` adds
`storedEnergyMax` in watt-days and charge `efficiency`. Stored charge belongs
to the map's runtime state.

Custom component classes using standard power properties can describe their
role through the data. A positive draw is a consumer, a negative draw is a
producer, and a component with neither draw nor output can transmit. A
component using `CompProperties_Battery` supplies storage even with a modded
runtime class. Standard component classes retain their stock roles.

`CompProperties_Refuelable` provides a generator's starting fuel and burn
rate. `fuelConsumptionRate` is in fuel per game day. Its passive tick also
depends on `consumeFuelOnlyWhenUsed`, `consumeFuelOnlyWhenPowered` and
`externalTicking`.

The building flags `allowWireConnection` and `isPowerConduit` control wire
connections and placement. Targetability depends on `isTargetable` and
`canBeDamagedByAttacks` in `building` and on `selectable`, `useHitPoints` and
`destroyable` on the ThingDef. Stock hidden conduits inherit the same power
component and ThingDef flags as exposed conduits and override the building
flags. Omitted members retain their RimWorld defaults.

## Format

```json
{
  "format": "rwsim-defs-1",
  "game_version": "1.7.5028 rev893",
  "assembly_version": "1.7.9833.26819",
  "mods": ["ludeon.rimworld", "ludeon.rimworld.royalty", "..."],
  "source_hash": "<sha256 hex>",
  "defs": {
    "ThingDef": [ { "defName": "Gun_Autopistol", "@source": "Core/Defs/ThingDefs_Misc/Weapons/RangedNeolithic.xml", "...": "..." } ],
    "<OtherDefType>": [ "..." ]
  },
  "skipped_def_types": { "<DefType>": 12 }
}
```

`source_hash` is the SHA-256 over everything the content depends on, each
entry as its label, length and bytes: the mod list, the def type list, every
mod's `About/About.xml`, `LoadFolders.xml` when it has one, the loaded
`Defs/**/*.xml` and `Patches/**/*.xml` (relative path and content, in load
order), `GameVersion.txt`, every `Assembly-CSharp/**/*.cs` and every source
file of a mod assembly (type resolution reads all of them), the generator's
own sources (`tools/defs/build_pack.py`, `xmldoc.py`, `xpath.py`,
`patches.py`, `deftypes.py`, `tools/reference/paths.py`) and
`sim/data/include/rwsim/data/def_fwd.hpp`. A change to any of them makes the
pack stale. `defs` holds every type in
`RWSIM_PACK_DEF_TYPES`, in that order, an empty list when the type has no
defs; the list order is the game's `DefDatabase` order, which becomes
`Def.index`.

An XML element becomes JSON by these rules, which are the ones `bind.hpp`
accepts:

- an element without child elements becomes the string of its text (an empty
  string when empty); with attributes it becomes an object with one `"@Attr"`
  member per attribute and `"#text"` when the text is not empty;
- an element whose children are all named `li` and that has no attributes
  becomes an array of the converted children;
- an element with both text and child elements (a patch can add an element
  beside an element's text) keeps the text as `"#text"` after its attributes
  and before its members, as a loader that reads its first child's text sees
  it (`StatModifier.LoadDataFromXmlCustom`);
- any other element becomes an object with one member per child, in document
  order, duplicate names kept (the C++ `Json` keeps duplicates; Python readers
  use `object_pairs_hook`), plus `"@Attr"` members, which come first;
- the pipeline's own attributes (`Name`, `ParentName`, `Abstract`, `Inherit`,
  `MayRequire`, `MayRequireAnyOf`) are absent everywhere; every other
  attribute is kept (`Class` on a member, `IsNull`, and whatever else the XML
  carries);
- every def object starts with `"@source"` (`<Mod>/<relative path>`, the
  mod named by `ModMetaData.Name` and the path relative to the mod's folder,
  such as `Core/Defs/...`, `<Mod>/Patches/...` for a def a patch inserted, or
  `ImpliedDefs` for an implied gene), then
  `"@Class"` with the concrete C# type name when it differs from the type the
  def is listed under or when the element had a `Class` attribute (the full
  name for a type outside the game's namespaces, `CombatExtended.AmmoDef`),
  then the members; the def element's own `Class` attribute is not repeated;
- `IsNull="True"` is preserved as `"@IsNull"` and read as the C# null.

The generator writes the JSON with its own writer in a fixed order (header
fields, then one def per line per type, then `skipped_def_types` sorted by
name) so the file is byte-stable for the same inputs. Strings are written
unescaped UTF-8.

## Manifest

`data/manifest.json` records `format`, `pack` (`data/packs/vanilla.json`),
`game_version`, `assembly_version`, `mods`, `source_hash`, `def_counts` (the
def count per registered type) and `skipped_def_types`. The generator hashes
the inputs first and regenerates the pack when the file is missing or its
embedded `source_hash` differs from the inputs' hash (`--force` regenerates
regardless), then compares the result (or the fresh file) with the manifest
and fails with one line per difference unless `--update-manifest` is given
(which rewrites the manifest from the result). A changed count or hash in a
diff therefore means the inputs or the generator changed, and the reviewer
sees it. `scripts/check.sh` runs the generator before the C++ build with
`--reference "$RWSIM_REFERENCE"`, so a stale manifest fails the gate.

Conditions the game logs and skips (a duplicate `Name`, a missing parent, a
patch that matches nothing, a duplicate defName within a mod) are one-line
warnings on stderr naming the file and def; conditions where the game would
throw (an unparsable file, an unsupported patch, a def without a defName)
fail the run.

## Overlay packs

To build an XML race overlay, run `python3 -m tools.defs.race_pack --mod DIR
--out data/packs/mods/race.json`. Repeat `--mod` for dependencies in load
order, including the Humanoid Alien Races framework when required. The
exporter maps `AlienRace.ThingDef_AlienRace` to its inherited `ThingDef`
fields and omits the `alienRace` graphics and editor block. Imported body
parts, pawn kinds, genes and equipment use the standard defs pipeline. The
loader reports unrecognized component classes through its binding report
and retains their base properties. Code-driven mod patches still require a
simulator implementation.


A mod enters the simulator as an overlay pack, `rwsim-mod-pack-1`: a JSON
file under `data/packs/mods/` (generated, not committed, like
`vanilla.json`) holding the defs the mod adds, changes or removes, made
against one vanilla pack. A **pack set** is the vanilla pack with overlay packs layered on
it in order; its **ruleset** (`data/ruleset.hpp`: `vanilla`, or
`combat_extended` for Combat Extended's rules) is a property of the set.

```json
{
  "format": "rwsim-mod-pack-1",
  "mod_id": "combat_extended",
  "ruleset": "combat_extended",
  "mods": ["ludeon.rimworld", "...the five DLCs...", "ceteam.combatextended"],
  "mod_version": "1.6.7.4.0",
  "mod_commit": "979aed6f0dfe8d73775f0ef687445c6350bb120b",
  "base_source_hash": "<the source_hash of the vanilla pack it was made against>",
  "source_hash": "<sha256 over the overlay's own inputs and generator>",
  "removed_defs": { "<DefType>": ["defName", "..."] },
  "defs": { "<DefType>": [ { "@source": "...", "defName": "...", "...": "..." } ] },
  "skipped_def_types": { "<DefType>": 3 }
}
```

| Member | Value |
| --- | --- |
| `format` | `"rwsim-mod-pack-1"` (required) |
| `mod_id` | the overlay's id, a non-empty string; two overlays of one pack set have two ids (required) |
| `ruleset` | the ruleset the overlay needs: `vanilla` for a stat overlay, `combat_extended` for Combat Extended (required) |
| `mods` | the active mod ids the overlay was made with, the vanilla pack's first (required) |
| `mod_version`, `mod_commit` | strings naming the mod's release (optional) |
| `base_source_hash` | the `source_hash` of the vanilla pack the overlay was made against (required) |
| `source_hash` | the SHA-256 of the overlay's own inputs and generator, a non-empty string (required) |
| `removed_defs` | per def type, the defNames the overlay takes out, each once (optional, default none) |
| `defs` | per def type, the overlay's defs in order, each a whole resolved def in the `rwsim-defs-1` form above with a defName given once (required) |
| `skipped_def_types` | per def type the generator does not register, a count of at least 0 (optional) |

The reader is strict: anything else (an unknown member, a value of the wrong
type, a type listed twice in `removed_defs` or `defs`, a defName listed
twice) throws `std::invalid_argument` naming the overlay and the member
(`rwsim-mod-pack-1 mods/combat_extended.json: removed_defs.ThingDef[3]:
Gun_X is listed twice`). The format comes first, so another document (a
vanilla pack named by mistake) says what it is.

Layering an overlay on the current def lists, type by type: first every
`removed_defs` name leaves its list (a name the list lacks is an error), then
each def of `defs[type]` in order takes the place of the def of its defName
when the list has one, else joins the end of the list. A def a mod's patches
change stays where it was; a def the mod adds joins the end, as
`DefDatabase.AddAllInMods` adds a later mod's defs; a mod that redefines an
earlier mod's def, which the game moves to the end of the database, lists it
in both `removed_defs` and `defs`. The result is the game's `DefDatabase`
order with the mod loaded, so `Def.index` matches the game. The overlays of a
pack set layer in its order, each on the lists the ones before it left. The
game adds every mod's patch-inserted defs after all mods' defs; overlays
generated one mod each cannot interleave that way, so a pack set whose order
across mods matters is generated as one overlay.

A pack set refuses an overlay whose `base_source_hash` is not the loaded
vanilla pack's `source_hash` (regenerate it; a vanilla pack without a
`source_hash` takes no overlay), two overlays with one `mod_id` (the same
file twice included), and two overlays declaring different rulesets other
than `vanilla`. Its ruleset is `combat_extended` exactly when an overlay
declares it. Its mods are the vanilla pack's, then each overlay's not yet
listed. `DataPack::source_hash` stays the vanilla pack's; `mod_packs` names
the overlays.

Overlays are named by their path relative to the vanilla pack's folder
(`data/packs/`), such as `mods/combat_extended.json`; a name is never empty
or absolute (`mod_pack_name_problem`). The C++ entry points
(`data/data_pack.hpp`, `data/pack_set.hpp`):

- `DataPack::load(pack, mod_packs)` layers parsed overlays (`ModPack`: the
  name and the document) on a parsed vanilla pack;
- `DataPack::load_set(vanilla_file, mod_packs)` reads the vanilla pack and
  the overlay files beside it (an overlay that is not JSON is an
  `std::invalid_argument`, an unreadable file a `std::runtime_error`);
- `PackSetCache` keeps one pack set per overlay list for a tool that runs
  fights of several scenarios;
- `DataPack::ruleset`, `mod_packs` and `pack_set` describe the loaded set,
  and `World::ruleset` carries it into a fight.

Env configs and scenarios name the pack set they run on with the optional
members `ruleset` (default `vanilla`) and `mod_packs` (default `[]`),
`PackSet` in C++ (`read_pack_set`, `write_pack_set`; docs/formats.md,
docs/scenario.md). A document of the vanilla pack set writes neither, so
every document from before the members reads and writes back unchanged.
`tools/defs/pack_set.py` layers a pack set by the same rules for the Python
tools (the replay viewer draws a fight with the pack set its scenario names).

## Generating an overlay

`tools/defs/overlay.py` writes an overlay as the difference between the
pipeline's def lists with the mod loaded and the vanilla pack's: the defs at
the start of a full list that the vanilla list holds in the same order stay
in place, replaced when their JSON text differs; every other vanilla def is
removed and the rest of the full list appended, so a def the mod redefines
lands in both `removed_defs` and `defs`. `defs` lists every type the
overlay's ruleset registers (the vanilla list, then the mod's), an empty list
when nothing changed; `removed_defs` lists only the types with removals;
`skipped_def_types` counts the full pipeline's defs of unregistered types.
The generator layers the result on the vanilla pack with
`tools/defs/pack_set.py`, the simulator's rule, and fails unless that gives
the full pipeline's lists def for def, byte for byte. `source_hash` covers
everything the full pipeline reads (the vanilla inputs included), the mod's
version and commit, and the overlay generator's sources, so it alone decides
freshness. The file is laid out like the vanilla pack: header members one per
line, `removed_defs` one type per line, `defs` one def per line,
`skipped_def_types` sorted by name.

## The Combat Extended pack

`python3 -m tools.defs.ce_pack [--reference DIR] [--ce-reference DIR]
[--base data/packs/vanilla.json] [--out data/packs/mods/combat_extended.json]
[--manifest data/mods/combat_extended.manifest.json] [--update-manifest]
[--force]` writes the Combat Extended overlay (`mod_id` and `ruleset`
`combat_extended`). It runs the pipeline above for Core, the five DLCs, then
Combat Extended (`ceteam.combatextended`, named `Combat Extended`), whose
`LoadFolders.xml` loads `/` and the five DLC folders (each with `Defs/` and
`Patches/`, the DLC folders first as the game orders them); the `ModPatches/*`
folders need third-party mods and do not load, and
`Defs/ThingDefs_Buildings/AutoLoaderExample.xml_disabled` is not an `.xml`
file. Combat Extended's Patches apply to the unified document of every mod,
so the vanilla defs come out patched, then XmlInheritance and the type
resolution run over everything.

- Types: `Source/CombatExtended/CombatExtended.csproj` is CombatExtended.dll's
  project; its sources give the CE def types (`AmmoSetDef : Def`,
  `AmmoDef : ThingDef`, ...) next to the decompile's.
- Operations: `CombatExtended.PatchOperationMakeGunCECompatible` (each
  ThingDef of its `defName` rewritten in place in `ApplyWorker`'s order: the
  weapon platform, texture, attachment links, default graphic parts,
  `statBases` without the vanilla accuracies and with each patched stat
  replacing its namesake, `costList` cleared, the vanilla `Verb_Shoot`,
  `Verb_ShootOneUse` and `Verb_LaunchProjectile` verbs replaced by a
  `CombatExtended.VerbPropertiesCE`, the AmmoUser and FireModes comps,
  `weaponClasses`, `weaponTags`, the research prerequisite and RunAndGun's
  extension, inactive here) and
  `CombatExtended.PatchOperationSettingsConditional` (decided by the bool
  field's initializer in `ModSettings/Settings.cs`, the defaults the
  simulator plays with). CE's own `PatchOperationFindMod` and
  `PatchOperation_ConditionalGeneric` appear in no loaded folder and stay
  outside the supported set.
- Def types: the overlay registers the vanilla list and
  `RWSIM_CE_PACK_DEF_TYPES` (`sim/data/include/rwsim/data/ce_def_fwd.hpp`:
  AmmoCategoryDef, AmmoSetDef, BipodCategoryDef, BodyShapeDef, and the vanilla
  GameSetupStepDef, which the vanilla pack skips, for CE's
  CE_ExplosionFalloffCurve), which the C++ side reads as well. CE's ThingDef
  subclasses (AmmoDef, the laser beams) are ThingDefs with `"@Class"`; its
  other def types (ShellingResponseDef, the autopatcher presets and options,
  CustomWeaponTraitDef under WeaponTraitDef) are counted in
  `skipped_def_types`.
- Release: `mod_version` is the `v<version>` tag on the checkout's HEAD and
  `mod_commit` that commit, read from its `.git`.
- Checks: the vanilla pack must be fresh (its `source_hash` equal to the
  vanilla inputs'), and the overlay applied to its def lists must give the
  full pipeline's lists exactly, or the generator fails.
- Manifest: `data/mods/combat_extended.manifest.json` records the header,
  `def_counts` (each registered type's count after the overlay),
  `overlay_def_counts`, `removed_def_counts` and `skipped_def_types`, and is
  compared like `data/manifest.json`. `scripts/check.sh` runs the generator
  after the vanilla one, with `--reference "$RWSIM_REFERENCE"
  --ce-reference "$RWSIM_CE_REFERENCE"`.

### Combat Extended's startup changes

Once the game has loaded, resolved and generated its defs,
`StaticConstructorOnStartupUtility.CallAll` runs the static constructors of
the `[StaticConstructorOnStartup]` classes, and some of Combat Extended's
change defs. `tools/defs/ce_startup.py` runs the ones a fight reaches on the
full pipeline's defs before the overlay is taken, so the pack holds the defs
as the game has them after startup:

- `CombatExtended.Bipod_Injector.Add_and_change_all`: for each
  BipodCategoryDef, every ThingDef whose `weaponTags` hold its `bipod_id`
  and that has a `Verb_ShootCE` verb (or a subclass's) keeps a copy of the
  first such verb as its only verb, and gets a
  `CombatExtended.CompProperties_BipodComp` carrying the category's numbers
  (`catDef`, `swayMult`, `swayPenalty`, `additionalrange` from `ad_Range`,
  `recoilMulton`/`recoilMultoff` from `recoil_mult_setup`/`_NOT_setup`,
  `ticksToSetUp` from `setuptime`, `warmupMult`/`warmupPenalty` from
  `warmup_mult_setup`/`_NOT_setup`; a field the category leaves out takes
  BipodCategoryDef's C# default, read from its source) and `BipodStats` 0.
  With these mods: Gun_LMG and Gun_SniperRifle and their unique variants.
  `bipodMechanics` gates only the run-time rules (BipodComp, StatPart_Bipod,
  Verb_ShootCE), not the injection.
- `Bipod_Injector.AddJobModExts`: every JobDef whose defName contains `Wait`
  or `wait` gets a `JobDefBipodCancelExtension`, which BipodComp reads to set
  the bipod up (Wait_Combat among the ten).
- `CombatExtended.BurnCompAdder`: every ThingDef with a race gets a
  CompProperties of compClass `CombatExtended.Comp_BurnDamageCalc`, which
  `ArmorUtilityCE` reads while it applies damage.
- `CombatExtended.MeleeTargettingAdd`: every ThingDef whose race is humanlike
  gets a CompProperties of compClass `CombatExtended.CompMeleeTargettingGizmo`
  (after BurnCompAdder's), whose `finalHeight` aims a CE melee blow: Human and
  CreepJoiner.
- `CombatExtended.Compatibility.WeaponToughnessAutoPatcher` (setting
  `enableWeaponToughnessAutopatcher`, on): every weapon without
  `ToughnessRating` or `StuffEffectMultiplierToughness` but with Bulk gets a
  thickness, the square root of its Bulk, times 2, 4 or 8 for Spacer, Ultra
  and Archotech, times 2 for a melee weapon none of whose tools has a
  maneuver with Sharp damage. A stuffable weapon takes it as
  `StuffEffectMultiplierToughness`; any other as `ToughnessRating`, times the
  `StuffPower_Armor_Sharp` and `StuffToughnessMultiplierExtensionCE`
  multiplier of the biggest ingredient (the first of equal counts) of the
  first recipe that makes it: an XML recipe, else the `Make_` recipe
  `RecipeDefGenerator` makes from `recipeMaker` and `costList`, else none
  (one). An ingredient filter that allows more than one def gives the
  strongest of its `thingDefs`, or one without them. Arithmetic follows the
  C# floats, and a value is written as the shortest text that reads back as
  the same float. ArmorUtilityCE reads ToughnessRating when a weapon parries.
- `CombatExtended.Compatibility.PawnKindPatcher` (setting
  `enablePawnKindAutopatcher`, on): every PawnKindDef without a
  LoadoutPropertiesExtension whose race is not an animal and has a
  `CompProperties_Inventory` gets one with `primaryMagazineCount` 2~5 and
  every other field at its default: 77 kinds of Core and all five DLCs
  (Colonist, Empire_Royal_Knight, the mechanoids, Anomaly's entities).

Then the long events `CombatExtended.Controller` queued when the mod was made
run (LongEventHandler finishes the loading event, `CallAll` among its
ExecuteWhenFinished actions, before the next queued event), and two of them
change defs a fight reads:

- `CombatExtended.AmmoInjector.Inject` (`InjectAmmos`): over the weapons with
  `generateAllowChance` above 0, a tradeability traders sell, the `TurretGun`
  weapon tag or a `CompUniqueWeapon`, every round their
  `CompProperties_AmmoUser` and `CompProperties_UnderBarrel` ammo sets name
  whose `tradeTags` hold `CE_AmmoInjector` gets `menuHidden` and
  `destroyOnDrop` set to the ammo system being off (`enableAmmoSystem`, on: a
  mortar round's are off either way): 106 rounds are shown, and pawn
  generation picks only shown rounds; the trade, recipe and description
  changes serve trade and crafting.
- `CombatExtended.DefUtility.Initialize`'s `ProcessWeapons`: every ThingDef
  with a `Verb_LaunchProjectileCE` verb (or a subclass's) gets each of
  `TicksBetweenBurstShots`, `BurstShotCount` and `Recoil` its statBases lack,
  the largest `ticksBetweenBurstShots`, `burstShotCount` and VerbPropertiesCE
  `recoilAmount` over its verbs (an empty element reads as 0, as
  `DirectXmlToObject` makes a new value), and with a comp of compClass
  `CompAmmoUser`, `ReloadTime` and `AmmoGenPerMagOverride` from its first
  `CompProperties_AmmoUser`: 86 weapons, 64 with ammo users. The CE verb reads
  these stats through `useEquipmentStatValues` (on by default) and the reload
  job reads `ReloadTime`. A comp's compClass is its own member or the one its
  properties class's constructor sets.

The game gathers these classes with an unordered PLINQ query
(`GenTypes.AllTypesWithAttribute`), so their order is not fixed; the port
takes their order in CombatExtended.dll, where `CombatExtended`'s own types
come before its child namespaces', and only the order of `BipodStats` and
`ToughnessRating` on the four bipod guns and of the two comps BurnCompAdder
and MeleeTargettingAdd give a humanlike race depends on it. What these classes
read and the generator cannot know raises instead: a filter of categories
the game's generated defs could change the answer for, a member other than
`thingDefs` and `categories` in an ingredient filter, or a
`costListForDifficulty`. An exception the C# catches (a fixed ingredient
without statBases, an empty `thingDefs` list) is logged as a warning, as the
game logs it, and the weapon keeps its stats.

Not in the pack: `CombatExtended.OneHandedAutopatcher` adds `OneHandedness`
to the one-handed weapons' statBases, which only the stat's display reads
(`StatWorker_OneHandedness` takes the value from `weaponTags`);
`CombatExtended.Compatibility.RaceAutoPatcher` converts animals whose tools
are not ToolCE, and with these mods there is none (the generator fails if one
appears). Of the other long events `CombatExtended.Controller` queues,
`AmmoGeneralizer.GeneralizeAmmo` runs only with `genericAmmo` (off),
`AmmoInjector.Inject`'s trade, recipe and description changes serve trade and
crafting, `LoadoutPropertiesExtension.Reset` and the rest of
`DefUtility.Initialize` build caches, and `BoundsInjector.Inject` measures the
bounds of non-humanlike pawn kinds' and plants' textures into a static map at
run time (docs/ARCHITECTURE.md, data's Combat Extended deferrals).

## Binding in C++

The def structs live in `sim/data/include/rwsim/data/`: `stat_defs.hpp`,
`body_defs.hpp`, `damage_defs.hpp`, `hediff_defs.hpp` (HediffDef, stages,
comp properties, PawnCapacityDef, HediffGiverSetDef and the givers),
`verb_properties.hpp` (VerbProperties,
Tool), `ability_defs.hpp` (AbilityDef with its comp properties,
AbilityCategoryDef, AbilityGroupDef), `thing_defs.hpp` (ThingDef with its nested property classes, comp
properties and FleshTypeDef), `ingestion_defs.hpp` (IngestibleProperties and
the combat drug outcome classes), `pawn_kind_defs.hpp` (PawnKindDef, BackstoryDef,
XenotypeDef), `faction_defs.hpp` (FactionDef, PawnGroupMaker,
PawnGroupKindDef, BossDef), `job_defs.hpp` (JobDef, DutyDef, ThinkTreeDef,
ThinkNodeSpec, MentalStateDef, ManeuverDef, ClamorDef), `recipe_defs.hpp`
(ThingCategoryDef, ThingFilter, IngredientCount, RecipeDef) and `misc_defs.hpp`
(ChemicalDef, SkillDef, WorkTypeDef, LifeStageDef, TraitDef, GeneDef, TerrainDef, RoofDef,
WeatherDef, ApparelLayerDef, StuffCategoryDef, ToolCapacityDef, DifficultyDef,
PathGridDef, InventoryStockGroupDef), `royalty_defs.hpp` (RoyalTitleDef).
`comp_properties.hpp` holds the CompProperties base and
ThingDefCountClass, `ce_comp_properties.hpp` Combat Extended's comp properties
and `ce_defs.hpp` the rest of Combat Extended's classes ("Combat Extended's
classes" below). `bind.hpp` is the binder and `data_pack.cpp` the loader; only
those two, `ce_defs.cpp` and the tests include `bind.hpp`.

`DataPack::load` layers the overlay packs of a pack set on the pack's def
lists (above), then creates every def of every type first (names and
indices), then binds every def's fields, then runs the resolve pass, so the
passes see one database whatever pack each def came from. Creating before
binding lets a def reference any def of any type regardless of list order, as
the game's cross-reference loader does. The resolve pass does what the game's
`PostLoad` and `ResolveReferences` do with data the sim reads: `BodyDef` part
caches (`all_parts`, `coverage_abs`, parent links, inherited height and depth,
the frostbite list; `BodyDef.ResolveReferences`), `Tool` ids (the tool's index
as text; `ThingDef.PostLoad`), a lone verb taking its weapon's label, a
building def without `<building>` getting default `BuildingProperties`, a
`StatDef`'s parts ordered by priority, highest first, keeping XML order among
equals (`StatDef.PostLoad`), `backstoryCategories` folded into one more
`BackstoryCategoryFilter` on `PawnKindDef` and `FactionDef` (their `PostLoad`),
a `HediffCompProperties`' `compClass` resolved to the `HediffCompClass` it
names, an `AbilityCompProperties`' to the `AbilityCompClass` and a
`CompProperties`' to the `ThingCompClass` (the System.Type the game's loader makes of it; a polymorphic object's
`post_load` runs as soon as it is bound and named, so a hot path never matches
the class by name), the thing category tree (`ThingCategoryNodeDatabase.FinalizeInit`: each
category's child categories and child things in database order), the recipe
ingredient filters' allowed defs (`RecipeDef.ResolveReferences`,
`ThingFilter.ResolveReferences`, kept in a `dotnet::HashSet` so `AnyAllowedDef`
is the game's first element), each ThingDef's `all_recipes`
(`ThingDef.AllRecipes`) and each FactionDef's royal titles
(`FactionDef.RoyalTitlesAwardableInSeniorityOrderForReading`: the
awardable titles, favorCost above 0, sharing one of its `royalTitleTags`,
sorted by seniority with .NET's sort).

A def struct lists its XML members in `bind()` in C# declaration order with the
C# defaults as member initializers; `bind.hpp` documents the value rules
(`DirectXmlToObject`): def references by name, `Class` attributes choosing
subclasses from `PolyClasses<Base>`, `li` lists, keyed elements such as
`<Steel>5</Steel>`, curves, ranges as `min~max` text or as `<min>` and `<max>`
child elements, enums, nullable members as `std::optional`. A def's own `"@Class"` is kept in `Def::class_name`.
`PolyBase::as<T>()` answers what `dynamic_cast` answers. The binder records
the class it made each polymorphic object as (`mark_poly_class`: its
`type_info`, its family's base, declared by `using PolyRoot = Base;`, and its
place in `PolyClasses<Base>`), and `as<T>()` answers from a compile-time table
of which classes of the family are or derive from `T`, once the object's own
`type_info` matches the record. An object made any other way, or a copy sliced
to a base, takes `dynamic_cast`. No hot path compares type names: on Apple
arm64 the RTTI of a class without a key function is not unique, so two
`type_info`s that differ compare their mangled names with `strcmp`. Think
node trees bind as `ThinkNodeSpec`, which keeps every member the node class
defines beyond the `ThinkNode` base verbatim as JSON for the ai area. Members
the simulator does not model are either ignored explicitly (`b.ignore({...})`,
for labels, graphics, sounds and UI) or counted in
`BindReport::unbound_members` so a reviewer can see what a def carries that
the sim drops. Conditions the game only logs (a missing reference, an unknown
class) are counted in the report; a value the binder cannot read, or that the
game would also fail on, throws `BindError`. Def types in the pack that no
registry takes are listed in `BindReport::skipped_def_types`.

With the vanilla pack the report lists only the members `docs/ARCHITECTURE.md`
defers, the comp, stat part and hediff giver classes the sim does not model,
and the defs the game generates at load that the pack does not make: the meat
from `ThingDefGenerator_Meat` and the corpses from `ThingDefGenerator_Corpses`
(missing references from the mechanoid resurrection recipes; every
`virtualDefs` list is empty for the same reason).
The recipes `RecipeDefGenerator` makes (`Make_` recipes from `recipeMaker`,
`Administer_` recipes for drugs) are absent without a reference to report: no
XML names them. `sim/data/tests/test_vanilla_pack.cpp` pins that list. Def
subclasses the generator folds under their base type (Anomaly's
`CreepJoinerFormKindDef` under PawnKindDef) have their extra members ignored.

Def types the pack does not carry (MutantDef, MemeDef, RaidStrategyDef,
WeaponClassDef, TerrainAffordanceDef and the like) are bound as their names
in `std::string` members, so the area that models them later can look them
up. NeedDef, ExpectationDef and ThoughtDef (with its ThoughtStage list,
whose null entries the pack keeps) are carried for the mood need
(docs/ARCHITECTURE.md, Ai, "Mood"); a ThoughtDef's tales and precepts stay
names.

### Combat Extended's classes

The loader registers `RWSIM_REGISTERED_DEF_TYPES`: the vanilla
`RWSIM_PACK_DEF_TYPES`, then `RWSIM_CE_PACK_DEF_TYPES` (`ce_def_fwd.hpp`:
AmmoCategoryDef, AmmoSetDef, BipodCategoryDef, BodyShapeDef, GameSetupStepDef),
whose registries only a pack set with the Combat Extended overlay fills.
GameSetupStepDef is the game's own type: its `setupStep` binds the four
vanilla steps as field-less classes and CE's GameSetupStep_ExplosionCurve with
its `defaultExplosionFalloffCurve` (ExplosionCE.defaultCurve). The filth CE's
fire makes reads `ThingDef::filth` (FilthProperties) and
`TerrainDef::filth_acceptance_mask`, and HediffCompProperties_Prometheum binds
for PrometheumSoaked. Each CE class binds its C# fields in declaration order
with their defaults, as the vanilla ones do, under its XML name without the
namespace.

- A CE subclass of a class the simulator binds by value adds its own fields as
  a part the vanilla struct holds: `ThingDef::ammo` (AmmoDef and its
  LaserBeamDefCE), `VerbProperties::ce` (VerbPropertiesCE), `Tool::ce` (ToolCE),
  `ProjectileProperties::ce` (ProjectilePropertiesCE) and `GasProperties::ce`
  (GasPropertiesCE; `ThingDef::gas` is bound for CE's smoke). The vanilla
  struct's `bind()` ends with `b.subclass(base, part)`: when the element's
  Class names a class of the part's `PolyClasses`, that class's `bind()` reads
  its fields from the same members; no Class, or the base's own name, leaves
  the part null; another class is counted as unknown and, as for an unknown
  polymorphic class, its members are not reported. A part is a polymorphic
  object, so `part->as<T>()` works on it (`ammo->as<LaserBeamDefCE>()`).
- CE's comp properties (AmmoUser, FireModes, Fragments, ArmorDurability,
  ExplosiveCE, Charges, Suppressable, Inventory, TacticalManager, and the
  BipodComp the startup changes add) join
  `PolyClasses<CompProperties>`; their comp classes are CE's, so
  `CompProperties::comp` stays `ThingCompClass::Other`.
- `Def::mod_extensions` binds `modExtensions` as `DefModExtension` objects;
  `Def::mod_extension<T>()` is `GetModExtension<T>`. The modelled classes are
  CE's (`PolyClasses<DefModExtension>` in `ce_defs.hpp`); any other binds as the
  base, counted as unknown.
- A class with its own XML loader that is no keyed element binds through
  `T::load_custom(ctx, value)` (`ApparelPartialStat`, read as
  `ApparelPartialStat.LoadDataFromXmlCustom` reads it). A keyed element whose
  own text sits beside a child element takes the text, as loaders reading the
  first child's text do (`StatModifier.LoadDataFromXmlCustom`). Attributes
  other than Class are not members: `FieldBinder::finish` passes over them as
  `DirectXmlToObject` does.

With the Combat Extended pack set the report has no unbound member, the
vanilla pack's missing references only, no skipped type, and the CE classes it
leaves unknown are pinned in `sim/data/tests/test_ce_defs.cpp` (graphics, UI,
the world map, settings off by default, and the classes later CE slices bind:
CE's stat parts, underbarrel launchers and the ability explosion only a
weapon trait uses).
The C# def changes CE makes at startup are not part of the pack
(docs/ARCHITECTURE.md).

Adding a def type: add it to `RWSIM_PACK_DEF_TYPES` before its first referrer,
define the struct in a header under `sim/data/include/rwsim/data/`, include
that header from `data_pack.cpp`, regenerate the pack, and update the manifest
with `--update-manifest` in the same commit.
