# Map corpus

These `rwsim-map-1` layouts exercise base assault and defense under Vanilla
and Combat Extended. Use the training split for learning and reserve the eval
split for comparisons with frozen opponents. A layout's eight rotations and
reflections stay in its original split.

Ground bridges keep the underlying channel. Destroying the span exposes
slow shallows or impassable deep water, so losing a shortcut changes the
available routes. The named gear and siege training scenarios use training
maps. The other split reserves different forts and approach terrain for
evaluation.

## Field atlas

Run `python3 -m tools.maps.atlas` from the repository root and open
`out/atlas.html` in a browser. It reads the committed maps and embeds
the data and controls in one offline page. Select **Base** to zoom
to a fort, drag to pan and use **Fit** to see the full approach. Inspect
a cell for its coordinates, terrain, foundation and contents. Toggle
**Spawns**, **Power** or **Roofs** to inspect the layout. The power
layer shows the installed wiring at the start of the scenario.

| Family | Train | Eval |
| --- | ---: | ---: |
| Ground colonies | 8 | 6 |
| Orbital stations | 5 | 3 |
| Large forts | 5 | 3 |
| Suit-up armories | 2 files on Citadel Corner | 2 files on the salt pans |
| Distinct geographies | **18** | **13** |

The 34 files cover 31 geographies. Imported blueprints, fixtures and
single-scenario maps live outside these counts. Compare policies on the
same revision of the maps and keep all eight orientations in the same
split. Older runs may have seen earlier versions of the siege camp,
armory keep and watchtower through named training raids.

## Ground colonies

| Layout | Split | Tactical geometry |
| --- | --- | --- |
| `harrow_ridge_colony` | Train | A walled colony: a west gate killbox with two fallback doors, an armory, a hospital, a workshop and six bedrooms off two corridors, a south postern and an east back door; outside it a tollbar blockhouse and gun pit on the west road, a mine, a farm with four fields, and a mortar pit behind the east wall |
| `ironvein_hold` | Train | A fortress cut into a mountain: a forecourt under two turrets, an S-bend of spike traps into a pillared hall, an armory vault, a cave passage and a sally port; a barbican of two towers down the west road, a watch post, a village with a tavern and a smithy, a mine, and a two-mortar court dug open to the sky behind the barracks |
| `saltmarsh_crossing` | Train | A palisaded river town: a plank bridge to a stone gatehouse, a shallow ford round to the south gate, a market square, lanes and furnished buildings; a toll house and gun pit on the west bank, a saltworks with eight pans, a hamlet, a wharf and a farmstead |
| `heronmere_citadel` | Train | An island keep in a deep lake: a causeway to an open gate between two towers, a second causeway with a waded gap to a steel water gate, a dock postern, a strongroom armory reached only through the keep and two mortars on the island behind the north wall; a barbican on the west shore, a village and farm, boathouses, a mill and a beacon islet |
| `firebase_kestrel` | Train | A field firebase with no walls: zigzag sandbag lines and wire belts, three pillboxes, a command bunker, a sandbagged generator pit, two tents; behind the lines a battery of three mortars round a magazine, an armory, a hospital, a landing pad, a supply dump and a motor pool, and out in front an observation bunker with a turret pit and a farmhouse strongpoint |
| `stonefall_quarry` | Train | An open pit in a granite massif: a haul road with two bends to the pit mouth, a two-wide gully behind the camp, a roofed one-wide adit ending at a door, a powder magazine, an armory against the rock face; a gatehouse and weighbridge on the road, a crusher shed, a stone yard, five cottages and an abandoned engine house by a flooded pit |
| `amberfield_freehold` | Train | A walled market town on a 120 by 100 map: an open west gate between two towers, a south gate, a north postern and a breach facing the brook; four blocks round a crossing (a slate keep, a court of houses, works and barracks, a tavern with the hospital and power house); a tollgate blockhouse and gun pit twenty cells out on the west road; a farmstead with potato fields and an orchard, a mill over the brook and a watchtower under a crag |
| `sunwheel_gardens` | Train | A 93 by 93 garden without a perimeter wall. Four avenues cross a canal ring by bridge or ford. A clinic, greenhouse, dining hall and armory break up the sight lines around the plaza. |
| `kingsrest_abbey` | Eval | A walled abbey: a gate passage between two towers, an outer court, a cloister, a pillared church, a treasury that is the armory and an east postern; a gate lodge and gun pit on the south road, a hospice, a vineyard and press house, a home farm with a tithe barn, three stew ponds, a mill and a burying ground |
| `blackreach_depot` | Eval | A walled supply yard: a gate chicane between turret nests, a breached south wall, a warehouse of shelf aisles with the armory in its west bays, a fuel dump, one exposed power trunk and two mortars in the yard; a checkpoint on the access road, a lorry park, a substation, barracks and a canteen, a tank farm, a scrapyard and a canal the south raid crosses by bridge |
| `sunspire_caravanserai` | Eval | A desert courtyard inn: an arched gate passage with the gate guards' arms store in its side, a breach through a roofless ruin, a ring of rooms, a strongroom armory behind the common hall and a feed across the open court; a toll tower and gun pit, an oasis with gardens, a caravan camp, a sun spire with a lookout, a well house, old town ruins and tombs below an escarpment |
| `greywatch_prison` | Eval | A slate-walled gaol: a sally port with two baffle walls, a delivery door through the kitchen, twenty-four cells in two blocks, a yard between them, an armory by the sally port and a power bus inside the walls; a perimeter fence with four watch posts, an outer gatehouse and gun pit, a generator house, a stone-breaking yard, a warden's house and staff quarters, and three work fields |
| `cinderpeak_works` | Eval | A mine and foundry in a cut in a mountain face on a 116 by 100 map: an open south gate, a powered lake gate and a postern; two feeds that cross the haul road in the open; an adit to a gallery with a pillared hall, a powder magazine and a vault; an old drift from the gallery out to the mountainside beyond the east wall; a checkpoint twenty cells down the road, a miners' camp and a pump house |
| `lantern_quay` | Eval | A 104 by 85 island market. Three bridges serve different shores. A southern sandbar stays passable if the bridges fall. The market counters, workshops and cargo sheds split the interior into short lanes. |

Most of the original colonies cover 120 by 100 cells. Cinderpeak is 116 by
100. Each has 14 defender posts, two at a forward outpost. The twelve
layouts mix faster paths, wet or sandy patches, irregular riverbanks, local
tree species and planted fields. Six have open-air mortar positions.
Sunwheel and Lantern have 16 posts apiece. All fourteen have stocked
armories, lit rooms and power networks.

## Fortresses and armories

The long approaches span 200 to 250 cells. Each fort has an open entrance,
a side door, an aid post, stored gear and a powered courtyard. The staging
area for a siege is on the south side. The gate plans and the ground around
them vary together.

| Layout | Split | What changes the approach |
| --- | --- | --- |
| `redoubt_killbox_220` | Train | A winding river, three road bridges and a ford, then a straight entry between angled wings |
| `bastion_mortars_240` | Train | Icy shores and slate cuts leading to an offset gate with dry lanes around an ice court |
| `outpost_bunker_200` | Train | Roads between dunes and mesas, ending at a shaded well and a sandstone arcade |
| `citadel_corner_250` | Train | An irrigated orchard, divided roads and two roofed walks into a limestone citadel |
| `siege_battery_220` | Train | A rail yard, a muddy floodplain, freight platforms and a crewed camp in the siege scenario |
| `watchtower_fortress_250` | Eval | A three-channel delta with an inner water gate, narrow bridges and a ford |
| `granite_keep_220` | Eval | Broken quarry terraces around a pit lake and twin entrances at a flooded stone court |
| `siege_camp_240` | Eval | A lava field with three cool routes and a side entrance into a volcanic court |
| `armory_keep_250` | Eval, gear | Salt pans, tidal creeks and a three-gate storehouse |

`--collection large` selects the eight general forts. `--collection gear`
selects the stocked suit-up maps. In training, the gear variant uses the
same geography as Citadel Corner. The held-out variant uses the salt pans.
Each has separate Vanilla and CE files because CE flak vests require a
material. Catalog generation picks the correct file from the template's
ruleset. Both variants of the salt pans moved from `maps/large/eval/` to
`maps/gear/eval/`. Use a fresh output directory for each set of scenarios.

```sh
python3 -m tools.maps.catalog train --collection large
python3 -m tools.maps.catalog eval --collection gear \
  --template data/scenarios/ce_raid_armory_suitup.json --out out/maps/gear-eval-ce
```

Use a general ground raid to sample all the large maps. The two siege camps
have attacker emplacements. The named `raid_enemy_siege_mortars` supplies a
crew and staging coordinates for Siege Battery in its original orientation.
Keep those coordinates with that map.

The `raid_armory_counterkit` scenario uses Bastion Mortars for a
mechanoid raid, with a crew post
and loose gear in the armory. Use `raid_large_corner_fortress` or its
`ce_` counterpart for evaluation at Watchtower Fortress.

## Orbital collection

`maps/orbital/{train,eval}` is a corpus of its own. The catalog lists it only
with `--collection orbital`, so ground raids never land on a station.

| Layout | Split | Tactical geometry |
| --- | --- | --- |
| `halcyon_ring` | Train | A wheel station on a 104 by 80 map: a vac barrier in the rim, a spoke straight to the hub door, the ring round both ways through four bulkheads, a second barrier at the south pole reached by a catwalk; a docking spindle with three berths, a guard pod and gun platform on the gantry, and a reactor, hydroponics, a crew pod, a medbay and a cargo module outside the wheel |
| `kepler_drydock` | Train | A shipyard fought mostly in the open on a 100 by 80 map: gantries and bridges round a half-plated hull and a second slip with a bare keel, small pods that hold air, generators and every feed on open deck; an outer dock, a guard pod and gun platform on the arm, a plate shop, a yard office, a parts store, a bunkhouse, a fuel point and a tug pier |
| `vesper_hangar` | Train | A square station round a hangar bay open to space on a 100 by 76 map: boarders stand in the bay with a vac barrier on three sides of them, two gatehouse autodoors beside the mouth and a hatch at the far corner; a landing deck with three pads, a control tower, barracks, a workshop, a medbay, a fuel hall and a tank farm |
| `meridian_port` | Train | A spaceport with a raider gravship at its collar on a 100 by 80 map: boarders arrive in the ship's open aft bay and go forward through it to the arrivals barrier, or down the gangways to the piers, the control room barrier and the cargo dock; a customs hall, a cargo hall, a gate lounge with a docked freighter, a control tower, two landing pads, a power hall, a garden and a medbay |
| `waystation_1107` | Train | A generated station (seed 1107) on a 100 by 80 map |
| `tessaly_drift` | Eval | A docked freighter on a 104 by 80 map: a boarding tube to a barrier in the cargo hold, a stern autodoor, a dorsal hatch along the north catwalk; round the berth a habitat block, a customs hall, a tug, a fuel boom, a cargo yard with a tally office and turret, and an outer quay |
| `ninefold_lattice` | Eval | Nine round pods in a grid joined by tubes on a 106 by 84 map, with no tube from the dock pod to the command pod: the way in is round by the north pods or the south ones, or through a second barrier into the reactor wing; a hydroponics gallery on its own plant, barracks, a fuel hall, a cargo pod, two lifeboats, a picket with a gun platform and an outer dock |
| `waystation_2311` | Eval | A generated station (seed 2311) on a 100 by 80 map |

Every station is `in_vacuum` on `Space`, with `Substructure` under every
floored cell on a map of about 100 by 80. Deck markings pick out docking
pads, gangways and room functions. Boarders
arrive at the east edge on open deck, 12 to 31 cells from the nearest defender
post, pass an outer guard pod, picket or gun platform, and can walk in through
at least one powered vac barrier; the other ways in are autodoors. In
`meridian_port` the east edge is the aft bay of the boarders' own ship: its
hull, barriers, grav engine and generator belong to the attacker and run on a
net of their own. Each compartment that holds a defender post is sealed by
hull and roof and has a powered oxygen pump, because half of the boarding
template's defenders wear no vacsuit. Every compartment of twelve cells or
more is lit, and one room is the armory: at least four guns of three kinds, a
grenade stack and two sets of recon armor beside its shelves. Generators on
the open deck feed the barriers over exposed conduit. No station has a mortar.

`tools.maps.authored.waystation` grows a large station from a seed on a 100
by 80 map: 14 to 22 modules of several shapes, a main body behind autodoors
in shared hull and two or three themed satellite clusters out in the void on
tubes or open catwalks. Boarders land on a dock at the east edge and cross 22
to 32 cells of open deck, past an outer guard pod, to the arrivals barrier;
catwalks lead round to a second barrier and one or two hatches on other
sides. Rooms are furnished by role, one of them is the armory, every room of
twelve cells or more is lit, and generators in reactor rooms, on the dock and
in power yards on open deck carry the load on one grid. One seed always gives
the same station.

```sh
python3 -m tools.maps.catalog train --collection orbital
python3 -m tools.maps.validate data/maps/orbital/{train,eval}/*.json
python3 -m tools.maps.catalog train --collection orbital \
  --template data/scenarios/raid_orbital_ebon_hawk.json --out out/maps/orbital-train
build/rwsim_soak --scenario-dir out/maps/orbital-train --control policy --schema space --seeds 1
```

Use an orbital boarding template so the raiders have vacsuits. For a
boarding drill, put `hold` on defense and `rush` on attack. For example,
try the two routes around the command pod on Ninefold Lattice.

```sh
python3 -m tools.maps.catalog eval --collection orbital --transforms 0 \
  --template data/scenarios/ce_raid_orbital_ebon_hawk.json --out out/maps/boarding-ce
build/rwsim_balance --control bot:hold,bot:rush --first-seed 9001 --seeds 8 \
  --file out/maps/boarding-ce/ce_raid_orbital_ebon_hawk_ninefold_lattice_t0.json
```

Controller choice matters on these decks. Across the eight stations in
their original orientation with the two Ebon Hawk templates, seeds 9001
through 9008 and a 9,000 tick limit, `vanilla,vanilla` reached the limit in
90 of 128 fights. The same fights timed out 7 times with `bot:hold,bot:rush`
and 4 times with `bot:rush,bot:rush`. A timeout counts as a successful
defense. Report it separately when comparing policies.

`sample_base.json` and `samples/imported_prefab_base.json` remain test
fixtures outside the corpus. The four authored power-grid killbox maps supply
the dedicated scenarios outside the corpus. [Power-grid killbox](../../docs/scenario.md#power-grid-killbox).

## Training and evaluation

The four named library raids use the new ground layouts with fixed
matchup definitions. Use the first pair for training and the second
for evaluation. These commands run the built-in controllers.

```sh
build/rwsim_balance --only raid_sunwheel_gardens,ce_raid_sunwheel_gardens --seeds 20
build/rwsim_balance --only raid_lantern_quay,ce_raid_lantern_quay --seeds 20
```

The native AI played both sides for seeds 1001 through 1200 under each
ruleset. All 800 fights ended with a winner and none threw. These results
measure the starting matchups. They do not measure a learned policy.

| Scenario | Defender wins, Vanilla | Defender wins, CE |
| --- | ---: | ---: |
| Sunwheel Gardens | 99/200 (49.5%) | 113/200 (56.5%) |
| Lantern Quay | 104/200 (52.0%) | 115/200 (57.5%) |

Use `maps/train`, `maps/large/train` and `maps/orbital/train` below
the data directory for training.
The named gear raids point directly to `maps/gear/train`. Use the maps
and scenarios from the same checkout when starting a new run. Keep a
running job's data directory fixed for reproducibility.

List maps as paths relative to `data/` and validate their definitions.

```sh
python3 -m tools.maps.catalog train
python3 -m tools.maps.catalog eval
python3 -m tools.maps.validate data/maps/{train,eval}/*.json
```

Generate scenarios in the ignored `out/` directory. Each generated scenario
takes its teams, ruleset and options from the template and its arrival edges
from the map. All eight transforms are generated by default. Use
`--transforms 0` to keep only the original orientation.

```sh
python3 -m tools.maps.catalog train --template data/scenarios/raid_6_vs_4_colonists.json \
  --out out/maps/train
python3 -m tools.maps.catalog eval --template data/scenarios/ce_raid_embrasure_bunker.json \
  --out out/maps/eval-ce

build/rwsim_soak --scenario-dir out/maps/train --control policy --schema v4 --check-path-requests --seeds 1
build/rwsim_soak --scenario-dir out/maps/eval-ce --control policy --schema v4 --check-path-requests --seeds 1
```

Pass an individual scenario file to `rwsim_fight --scenario` or
`rwsim_eval --scenario`. Rollout collectors can also pass an absolute
generated scenario path in the Python env config's `scenario_file`.
Use the matching pack and schema for each template.

```sh
build/rwsim_eval \
  --scenario out/maps/eval-ce/ce_raid_embrasure_bunker_kingsrest_abbey_t0.json \
  --a bot:ce_embrasure_defender --b vanilla --seeds 1..10
```

`--check-path-requests` checks for path starvation under native or policy
control. The policy soak checks every observed action mask and reports
timeouts separately from exceptions.

## Beeteedubs corpus

Generate the furnished gravships and Planning Extended plans after generating the vanilla pack.

```sh
python3 -m tools.maps.import_beeteedubs
python3 -m tools.maps.catalog train --include-beeteedubs
python3 -m tools.maps.catalog eval --include-beeteedubs
```

The importer writes `data/maps/beeteedubs/{train,eval}` and a manifest with pinned
source links, credits, and every skipped duplicate or oversized plan. Use
`--offline` to rebuild from local checkouts in `out/beeteedubs-src`, or
`--include-oversized` to import full colonies and maps over the default
120-cell dimension limit. Keep the eval split for held-out runs.

The source designs are by Beeteedubs Gaming under
[CC BY 4.0](https://creativecommons.org/licenses/by/4.0/). The conversion
replaces modded materials and buildings with documented equivalents, sets up
spawn zones and infers interior floors, roofs and furnishings from plan marks.

## Blueprint sources

The authored ground, fortress, armory and orbital collections are original to rwsim. The separate [Ebon Hawk fixture](../../NOTICE.md) is adapted from a third-party blueprint.
`tools/maps/authored` holds the script that builds each one and the checks it
has to pass. Edit the script and write the map again; `tools/maps/test_authored.py`
fails when a committed map differs from what its script builds.

```sh
python3 -m tools.maps.authored.gen                  # build, check and draw every layout
python3 -m tools.maps.authored.gen halcyon_ring     # one layout
python3 -m tools.maps.authored.gen --write          # also write the files under data/maps
```

The checks need no def pack. They cover footprints, doors, roof support,
reachability, arrival room, power (each net's draw against the generators on
that net, a sun lamp counted at 2900 W, and every consumer within reach of a
net with a generator on it), mortars (open sky over the mortar and a free,
reachable crew cell south of it) and, for a station, sealed compartments,
pumped air at every post and a walk-in route. The pump and vac barrier draws
in `checks.py` are estimates set high, and its footprints for
`LargeChemfuelTank` and `SmallThruster` are the largest the committed ship
map leaves room for, not values read from the pack. `tools.maps.validate`
remains the check against the pack.

The converter was tested with
NineteenReincarnation's authored
[Structure Editor layouts](https://github.com/NineteenReincarnation/Structure-Editor/tree/a23c1cff7cfd103d26e0a54ba668c02444bc7e59/structures/MechanoidSentryOutposts),
under the [MIT license](STRUCTURE-EDITOR-LICENSE.txt), and on the Azurian and
Stormguard designs by Beeteedubs Gaming from
[Blueprints Colonies](https://github.com/beeteedubs-gaming/Blueprints_Colonies/tree/3933db75decb53ec979a75580b9ff4e6d7bb4692/Colonies/Medieval),
under [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/). A converted
layout gains a walk-in margin and its placed buildings go to the defender. The
raid scenario supplies pawns. Structure Framework's scripted spawn modifiers
stay outside the map format. Plan marks become walls, doors and floors with
representative materials, and decorative object marks are left out.

To convert one of them, download the indicated file at the pinned revision
and run the converter.

```sh
source_xml=/path/to/MP_MechanoidSentryOutpost_I_A.xml
python3 -m tools.maps.import_blueprint "$source_xml" --def MP_MechanoidSentryOutpost_I_A \
  --name sentry_outpost_a -o /tmp/sentry_outpost_a.json --report /tmp/sentry_outpost_a.report.json

source_plan=/path/to/AM_Cathedral.pln
python3 -m tools.maps.import_blueprint "$source_plan" --margin 8 --name azurian_cathedral \
  -o /tmp/azurian_cathedral.json --report /tmp/azurian_cathedral.report.json
```

### Locally owned official prefabs

The RimWorld 1.7.9833 reference inventory found 12 PrefabDefs in Core, five in
Biotech and 159 in Odyssey. Royalty, Ideology and Anomaly contained no
PrefabDef entries. Odyssey contains the bunkers, orbital relays, turret rings
and mechhives. Use the pinned reference to populate the gitignored owner-local
Odyssey combat corpus (8 train + 4 eval layouts):

```sh
python3 -m tools.maps.import_odyssey_prefabs
python3 -m tools.maps.catalog train --include-local-odyssey
python3 -m tools.maps.catalog eval --include-local-odyssey
```

The importer reads `~/rimworld-reference/1.7.9833/Data/Odyssey/Defs/PrefabDefs`
and writes validated `rwsim-map-1` maps to `data/maps/local_odyssey/{train,eval}`
(kept out of git). You can also convert individual official layouts manually:

```sh
prefabs=~/rimworld-reference/1.7.9833/Data/Odyssey/Defs/PrefabDefs
local_corpus=out/local-prefab-corpus
mkdir -p "$local_corpus"
cp -R data/maps "$local_corpus/"
python3 -m tools.maps.import_blueprint "$prefabs/AncientExteriorPrefabs.xml" \
  --def Exterior_AncientBunker --name official_ancient_bunker --library "$prefabs" \
  -o "$local_corpus/maps/train/official_ancient_bunker.json" \
  --report "$local_corpus/official_ancient_bunker.report.json"
python3 -m tools.maps.import_blueprint "$prefabs/AncientExteriorPrefabs.xml" \
  --def Exterior_ContainerSite --name official_container_site --library "$prefabs" \
  -o "$local_corpus/maps/eval/official_container_site.json" \
  --report "$local_corpus/official_container_site.report.json"
python3 -m tools.maps.catalog train --data "$local_corpus" \
  --template data/scenarios/raid_6_vs_4_colonists.json --out "$local_corpus/scenarios/train"
python3 -m tools.maps.catalog eval --data "$local_corpus" \
  --template data/scenarios/raid_6_vs_4_colonists.json --out "$local_corpus/scenarios/eval"
build/rwsim_soak --data "$local_corpus" --pack data/packs/vanilla.json \
  --scenario-dir "$local_corpus/scenarios/train" --only raid_6_vs_4_colonists_official_ancient_bunker_t0 --seeds 1
build/rwsim_soak --data "$local_corpus" --pack data/packs/vanilla.json \
  --scenario-dir "$local_corpus/scenarios/eval" --only raid_6_vs_4_colonists_official_container_site_t0 --seeds 1
```

The converter also reads KCSG, Real Ruins and Fluffy Blueprints exports and
applies `tools/maps/fallback_mapping.json` to modded assets. See
[Blueprint converter](../../docs/scenario.md#blueprint-converter) for format
and mapping details.
