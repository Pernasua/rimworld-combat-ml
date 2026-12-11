# Domain glossary

Terms used across rwsim, its docs and its tests. Game terms keep the game's
meaning; sim terms are marked.

- **Area**: one layer of the library (`sim/<area>/`): core, data, world, health,
  stats, sight, combat, ai, game, scenario, env, tools. An area includes only
  its own headers and lower ones (docs/ARCHITECTURE.md).
- **Def**: a game definition loaded from XML (`Verse.Def`); immutable after
  load, referenced by `const T*`, indexed in load order (`Def.index`).
- **Pack**: the `rwsim-defs-1` JSON file holding the defs the sim reads,
  generated from the game's XML (docs/data-pack.md). **Manifest**: the committed
  record of the pack's hash and counts.
- **Overlay pack** (sim, `rwsim-mod-pack-1`; also **mod pack**): the defs one
  mod adds, changes or removes, made against one vanilla pack (its
  `base_source_hash`) and layered on it: its removed defs leave their lists,
  then each of its defs takes the place of the def of its name or joins the
  end of its type's list, which gives the game's DefDatabase order with the
  mod loaded (docs/data-pack.md, "Overlay packs"). Generated under
  `data/packs/mods/`, not committed.
- **Pack set** (sim, `PackSet`): the vanilla pack with overlay packs layered
  on it in order, named by the overlays' paths relative to `data/packs/`.
  Scenarios and env configs name theirs (`ruleset`, `mod_packs`); one that
  names another set than the loaded one is refused, never reloaded.
- **Ruleset** (sim, `Ruleset`): the rules a fight plays under, the game's own
  (`vanilla`) or Combat Extended's where CE replaces them
  (`combat_extended`). A property of the pack set (combat_extended exactly
  when an overlay declares it), read in a fight as `World::ruleset()`; a rule
  that differs dispatches on it once at its top.
- **CE part** (sim): the own fields of a Combat Extended subclass of a class
  the simulator binds by value, held by the vanilla struct when the XML's Class
  names the subclass: `ThingDef::ammo` (AmmoDef), `VerbProperties::ce`
  (VerbPropertiesCE), `Tool::ce` (ToolCE), `ProjectileProperties::ce`
  (ProjectilePropertiesCE), `GasProperties::ce` (GasPropertiesCE); null for
  every vanilla def (docs/data-pack.md, "Combat Extended's classes").
- **CE startup changes**: the def changes Combat Extended's
  `[StaticConstructorOnStartup]` classes make once the game has loaded its
  defs (bipod comps, wait jobs' bipod extension, burn comps, weapon
  toughness, default pawn kind loadouts), which `tools/defs/ce_startup.py`
  applies before the CE overlay is taken, so the pack holds the defs as the
  game has them after startup (docs/data-pack.md, "Combat Extended's startup
  changes").
- **mm RHA and MPa** (Combat Extended): the units of CE's armor. A sharp
  attack's penetration and an armor's ArmorRating_Sharp are millimetres of
  rolled homogeneous armour, a blunt attack's penetration and ArmorRating_Blunt
  megapascals; a DamageInfo's `armor_penetration` carries the one its damage
  type's armor category reads.
- **Layer** (Combat Extended armor): one thing a hit meets on its way to the
  hit part, in ArmorUtilityCE.GetAfterArmorDamage's order: a worn CE shield
  covering the part, then each worn apparel covering it from the outermost
  (`Pawn::apparel` is in draw order, read backwards), then the pawn's natural
  armor and the part's own density (BodyPartSharpArmor or BodyPartBluntArmor).
  A layer's rating is its armor stat, by PartialArmorExt for the parts the
  extension names.
- **Deflection** (Combat Extended armor): a sharp hit whose penetration is
  below a layer's rating (or whose damage the layer takes whole) is stopped
  and comes back as a blunt hit on the outermost part, its penetration the
  projectile's armorPenetrationBlunt (a melee verb's blunt penetration
  otherwise) and its damage the cube root of 10000 times that penetration,
  over 10; the deflecting layer meets it again. A blunt hit a layer stops
  ends there.
- **Partial penetration** (Combat Extended armor): a sharp hit that passes
  every layer keeps the damage share its remaining penetration allows; the
  share the layers stopped comes back as a separate blunt hit, applied before
  the sharp injury, without the weapon so its secondary damage is not
  repeated.
- **Armor wear** (Combat Extended armor): the hit points a layer that is a
  thing loses to a hit (ArmorUtilityCE.TryDamageArmor): soft armor (fabric or
  leather stuff, or ApparelDefExtension.isSoftArmor) the share of a sharp hit
  it absorbed, at least a fifth; hard armor half of a mix of the stopped and
  passed damage, most when the penetration matches the rating and none under
  a blunt hit below half the rating. The fraction rounds up on a draw.
- **Secondary damage** (Combat Extended): a CE projectile's `secondaryDamage`
  list (an incendiary round's burn, an HE round's blast), applied in order
  after the projectile's hit on a pawn by the damage worker's postfix, each on
  its chance, at the primary's part and height.
- **Parry, riposte and crit** (Combat Extended melee): a blow that lands can be
  parried (on the defender's comparative MeleeParryChance against the
  attacker's, scaled by the weapon's MeleeCounterParryBonus) onto the
  defender's shield, weapon or body, which takes the blow through its own
  armor or toughness unless the first of two comparative MeleeCritChance
  rolls spares it; the second answers with a riposte, the defender's own blow
  (a shield's bash). A blow that is not parried is a crit on the attacker's
  comparative MeleeCritChance: full damage variation, doubled sharp
  penetration for a humanlike, a stun for a blunt blow on flesh, an animal's
  knockdown.
- **Last attack verb** (Combat Extended, sim `CeCombatStatics`):
  Verb_MeleeAttackCE.LastAttackVerb, the melee verb whose blow the armor is
  resolving, set around each TakeDamage of a CE blow; its blunt penetration is
  a deflected blow's. Held on the World with CE's other static armor state.
- **CE verb** (sim): a verb whose class derives from Combat Extended's
  `Verb_LaunchProjectileCE` (`VerbProperties::is_ce_launch_verb`, which needs
  the verb's VerbPropertiesCE part, so no vanilla verb is one). Combat's cast
  lifecycle dispatches each member CE overrides to `combat/ce_shooting.hpp`.
- **ShiftVecReport**: what moves a CE shot off its target for one burst
  shot: the shooter's range estimate (`distShift`), its sight of the target
  (light, weather and blind smoke: `visibilityShift`), the lead on a moving
  target, the weapon's sway (by the tick), the burst's recoil and the round's
  spread. **Aim mode** (`AimMode`): AimedShot spends a second warmup that
  steadies the sway, Snapshot does not, SuppressFire shoots over partial
  cover at a target the cover hides.
  **Fire mode** (`FireMode`): AutoFire (the verb's burst), BurstFire (the
  weapon's aimedBurstShotCount) or SingleFire, from the weapon's
  CompFireModes.
- **Burst hit chance** (sim, `combat::ce::burst_hit_chance`): the share of a
  CE burst in an aim mode expected to hit a target, worked out from the
  laws CE draws a shot's errors from (the sway's sine, the spread, the aim
  point's circle, the lead, the range error, each later shot's recoil)
  without a draw; what the observation shows as a CE gun's hit chance, in
  place of ShiftVecReport's tooltip estimate, which overstates the shots CE
  fires.
- **Attack mode** (sim, `combat::ce::AttackMode`): one of the four ways a
  controller attacks a target under Combat Extended: an aimed shot, a
  snapshot or suppressive fire (the primary gun's aim modes) or melee. Its
  **legality query** (`attack_mode_refusal`) says whether the pawn may attack
  the target that way now, and why not.
- **Fire selection** (Combat Extended, CompFireSelection): the game's AI
  choosing a gun's aim and fire modes as a cast starts, by the target's
  distance and approach, the light, the recoil and the rounds left; the
  player's pawns and a controller's keep the modes they were given.
- **Tactical manager** (Combat Extended, CompTacticalManager, sim
  `CeTacticsState`): the comp that runs CE's tactical comps for a pawn: the
  checks before a cast (the opportunistic switch, the reload of an empty
  magazine, the fire selection), the rare tick's self tend and gas mask, and
  the urgent weapon pickup when bullets land near an unarmed pawn.
- **Opportunistic attack** (Combat Extended, the OpportunisticAttack job): a
  pawn's switch to a carried flare gun, grenade or launcher for one attack,
  its primary equipped again after; also the help a smoke grenade carrier
  gives a suppressed ally.
- **Fight-start convention** (sim, `kCeLongAgoTick`, `load_colony_gear`): a
  fight starts as in a game that has been running long: the cooldowns Combat
  Extended starts at -1 and reads without a guard start long ago, so its
  comps act from the fight's first tick although the sim's clock starts at
  0, and a colony's guns are as a saved colony holds them (each BipodComp has
  run PostLoadInit, so a drafted colonist's LMG sets up while it waits).
- **Flare** (Combat Extended, `CombatExtended.Flare`): the burning thing a
  flare round leaves where it flares on its way down; its light lets the
  shooters near it see at night until it burns out.
- **Game null reference** (sim, `GameNullReference`): the
  NullReferenceException the game's own code raises in a fight (a queued
  null job, a weapon switch whose take finds the weapon gone, the help
  request of a pawn in flight, a shield with hit points stopping a
  projectile without a damage def, a melee cast at a cell, the reads of a
  cleared job, a reload's null toil for a gun its pawn dropped, StartJob for
  a pawn its cancelled stance got killed), which a think tree's priority
  node passes over, a job driver's (SetupToils' among them) or the job
  tracker's catch answers with the error recover job, or the tick list's
  catch ends the thing's tick on, as the game does. Out of a policy's or
  bot's command the Env logs it as a **command error** and goes on, as the
  game's UI does for a player's command.
- **Cleared job** (sim, `cur_job_cleared`, ai's `clear_current_job`): a
  current job Job.Clear emptied in place, which Combat Extended's
  CompSuppressable.IsHunkering does to a HunkerDown job when it repairs a
  pawn hunkering without suppression. It stays current with no def; its
  driver either lost it (no toil, cannot end it) or kept it (tries to end it
  each tick), each read of its def raises a game null reference, and only a
  new job's StartJob or StopAll removes it.
- **Observer read** (sim, `World::ObserverReads`, `observed_hunkering`,
  `observed_crouching`): a read of the world the env makes for an
  observation, a mask or a bot's senses, which leaves out the game rules a
  rule's own read would set off (a cache refresh, IsHunkering's repair,
  TraverseParms.For's cached driver), so observing never changes the fight.
- **Bipod set up** (Combat Extended, BipodComp): a drafted gunner standing on
  a wait job sets its gun's bipod up (JobDef_SetUpBipod): less recoil and
  sway, a shorter warmup and more range; walking folds it, and a gun whose
  bipod is folded shoots with the comp's penalties.
- **CollisionVertical**: a thing's height range in vertical cells for CE's
  collisions (a wall is 2, a cell 1.75 m tall; a standing human 0 to 1) and
  the height it shoots from (0.85 for a standing human). **Crouching**
  (`CE_Utility.IsCrouching`): a humanlike pawn on a crouch job (Wait_Combat,
  AttackStatic, ...) lowers its top to just above the highest partial cover
  around it.
- **Suppression** (Combat Extended, sim `CompSuppressableState`): the
  pressure fire puts on a pawn whose def has CompSuppressable
  (`currentSuppression`, 0 to 1050), built by every ProjectileCE flight tick
  that passes within 3 cells (ApplySuppression: the round's damage, its
  suppression factors, the armor it cannot beat) and by blasts, and decaying
  4 a tick once 30 ticks pass without more. **Suppressed** above the pawn's
  threshold (the root of its mood's distance above its major break
  threshold: 71.889 for a human without traits at mood 0.5, 45.47 at
  0.32): it runs for cover or
  crouch-walks, and its aim suffers. **Hunkering** above ten times the
  threshold (or for the first 240 ticks of a hunker): it lies down on a
  HunkerDown job and does not shoot. **Crouch walking**: a suppressed pawn
  that took no reaction job moves at 0.67 of its speed. **Suppressor**
  (`suppressorLoc`): the origin cell whose suppression dominates, the one a
  run for cover flees.
- **Run for cover** (Combat Extended, the RunForCover job): a suppressed
  pawn's Sprint to the best rated cell within 10 of it, rated on its cover
  from the suppressor, its danger and light and the walk
  (SuppressionUtility.GetRunForCoverJob).
- **DangerTracker** (Combat Extended, sim `DangerTrackerState`): CE's per-cell
  danger, the tick until which a cell counts as under fire, marked by the
  bullets flying through it and the blasts around it; the run for cover
  rates a dangerous cell down.
- **Driving insert** (sim, `ThinkTreeInsert::drives_pawns`): a think tree
  insert whose root conditional hands the pawns it takes to an outside
  controller (the env's policy and bots); rules that move a pawn on their
  own, as CE's run for cover, leave such a pawn to its controller.
- **ProjectileCE** (sim, `ProjectileCeState`): Combat Extended's projectile, a
  ThingWithComps that flies a 3D arc and collides with whatever the segment it
  crossed this tick meets in height (`combat/ce_projectile.hpp`); not a
  `Verse.Projectile` (`ThingKind::Projectile`).
- **Round** (Combat Extended, `AmmoDef`): an item a gun fires, a ThingDef
  with CE's ammo part (`ThingDef::ammo`). A gun's ammo set (`AmmoSetDef`)
  links each round it takes to the projectile it fires.
- **Magazine** (Combat Extended, sim `AmmoUserState`): the rounds a gun with
  CompAmmoUser holds (`curMagCount`, at most the MagazineCapacity stat), all
  of its **loaded round** (`currentAmmo`); the **selected round** is the one
  the next reload loads. A gun without a magazine (magazine size 0) feeds each
  shot from the carried rounds.
- **Reserve** (sim; Combat Extended's carried rounds): the rounds in a pawn's
  inventory, which a reload takes from (CompAmmoUser.LoadAmmo) and an unload
  gives back to (TryUnload).
- **Load** (Combat Extended, CompInventory): the weight (Mass) and bulk of
  what a pawn holds, its primary, worn apparel (WornBulk) and inventory, that
  CompInventory.UpdateInventory keeps in `CePawnState` after every change of
  holdings; past a quarter of CarryWeight it slows the pawn
  (StatWorker_MoveSpeed), and CarryWeight and CarryBulk cap what fits.
- **Reload** (Combat Extended): the ReloadWeapon job a gun's
  CompAmmoUser.TryStartReload starts (a wait of the gun's reload time over the
  pawn's ReloadSpeed, then the magazine filled, or one round per wait for a
  gun that reloads one round at a time), and the ReloadTurret job a defender
  takes to carry rounds from the floor into its faction's turret.
- **TurretTracker** (Combat Extended, sim `CeTurretTrackerState`): the map
  component listing the spawned Building_TurretGunCEs, the set a defender's
  search for a turret to reload walks, in its .NET HashSet order.
- **ExplosionCE** (Combat Extended, sim `ExplosionCeState`): CE's explosion, a
  Verse.Explosion whose damage and armor penetration fall off by the
  **falloff curve** (the projectile's explosionFalloffCurve, else the pack's
  CE_ExplosionFalloffCurve: full to 1.5 cells, half at 2.5) and whose cells
  depend on its **height** (at or above wall height it reaches the cells open
  to the sky). Two explosions within 3 cells and 3 ticks that match
  **merge**: the one started last goes on with both damages and the other
  ends (`combat/ce_explosion.hpp`).
- **Fragments** (Combat Extended, `CompFragments`): the ProjectileCE an
  explosion throws in every direction at a low random elevation, each its own
  equipment; a **FragRoutine** (sim `FragmentRoutine`) throws a tenth of a
  kind's count at once and a tenth at the end of each later frame.
- **Black smoke** (Combat Extended, `CombatExtended.Smoke`, sim
  `SmokeState`): the Gas thing a fire under a roof feeds; its density spreads
  by halves to the open cardinal neighbours, thins under the open sky, marks
  danger for CE's AI and gives the pawns breathing it SmokeInhalation
  (`combat/ce_smoke.hpp`). Not the vanilla gas grid's smoke.
- **Cook-off** (Combat Extended, `AmmoThing`, sim `AmmoThingState`): a
  spawned ammunition stack hit by fire or a blast gets rounds to cook off,
  which go one by one (no projectile: realisticCookOff); a round with an
  explosive part may detonate instead (`combat/ce_ammo_thing.hpp`).
- **IncendiaryFuel** (Combat Extended): the burning puddle (FilthPrometheum,
  and under CE the chemfuel puddle Filth_Fuel) an incendiary round, molotov or
  flamethrower leaves on some of the cells it blasts: it sets the pawns on its
  cell alight and keeps a fire of 1.75 going there until the fire burns it.
- **WeatherTracker** (Combat Extended, sim `CeWeatherTracker`): CE's map
  component of humidity and wind; its wind (the vanilla wind speed on CE's
  scale, 0 indoors) speeds up and steers CE's fire spread, and its humidity
  sets how readily plants burn.
- **LightingTracker** and **ThingsTracker**: Combat Extended's map
  components, the muzzle flashes and per-tick glow and cover caches the aim
  reads (`combat/ce_lighting.hpp`), and the pawns sorted by x that mid-burst
  retargeting searches (`world/things_tracker.hpp`).
- **Load folders** (`ModContentPack.foldersToLoadDescendingOrder`): the folders
  of a mod the game reads `Defs/` and `Patches/` from, picked by its
  `LoadFolders.xml` for the game version and the active mods.
- **Flesh type** (`FleshTypeDef`): Normal, Insectoid, Mechanoid and the rest;
  `isOrganic` separates flesh from mechanoids for damage and healing rules.
- **Pawn group kind** (`PawnGroupKindDef`): the role of a `pawnGroupMakers`
  entry on a faction (Combat, Trader, Settlement); its worker builds the group.
- **Backstory** (`BackstoryDef`): a pawn's childhood or adulthood story: skill
  gains, disabled work tags, forced and disallowed traits, spawn categories.
- **Reference**: the decompiled game and its Data folder at
  `~/rimworld-reference/1.7.9833`, the oracle for every rule.
  **CE reference**: Combat Extended 1.6.7.4.0, the checkout at
  `~/rimworld-reference/combat-extended-1.6` (tag v1.6.7.4.0,
  commit 979aed6f0dfe8d73775f0ef687445c6350bb120b), the oracle for the Combat
  Extended ruleset.
- **Thing**: anything on the map with an id (`Verse.Thing`): pawns, buildings,
  items, projectiles, fires. **ThingId**: `thingIDNumber`, assigned in creation
  order and never reused.
- **Pawn**: a thing with health, gear, a pather, combat state and a mind
  (`Verse.Pawn`). In rwsim a `Pawn` composes the state structs of the areas
  that own the rules.
- **World** (sim): the thing table, factions, map and the installed
  `StatSource` and `WorldListener`; owned by the Simulation.
- **Map** (`Verse.Map`): the cells of the fight with their per-cell grids
  (terrain, roofs, things, edifices, cover, glow) and lists (things by def and
  group, buildings, pawns, attack targets). A World has one, made by
  `World::create_map`.
- **Finalize init** (`Map.FinalizeInit`): the map's setup once its first things
  have spawned, of which the sim runs the world's part (the path costs of every
  cell, every region rebuilt, the avoid grid, and each thing's PostMapInit,
  which relights the glowers from the power and fuel the scenario set) once
  before the first map update.
- **Map update** (`Map.MapUpdate`): the map's once-per-frame work, of which
  the sim runs the world's part (the dirty regions rebuilt, then the glow
  update) once after every tick and once before the first, after finalize
  init.
- **Edifice** (`ThingDef.IsEdifice`): a building that is the main structure of
  its cells (walls, doors, sandbags, turrets); `EdificeGrid` holds at most one
  per cell, so spawning one wipes the edifice already there.
- **Door** (`RimWorld.Building_Door`): an edifice that, while closed, blocks
  every pawn that cannot open it. A pawn whose kind opens doors opens one of a
  faction it is not hostile to, unless it is that faction's prisoner or a
  factionless non-humanlike pawn or wild man (GenAI.MachinesLike), and a
  factionless one when its race opens factionless doors; a wild man heading
  outside, a pawn whose lord job opens any door and a kind that opens any door
  open every door. An open door counts down to closing, back to the close delay
  (110 ticks scaled by the def) on each tick a pawn stands in its doorway, and
  closes at 0 unless it is held open or blocked open (a pawn, item or corpse in
  the doorway, or a wall missing at an end of a multi-cell door). A vac barrier
  is always open.
- **Free passage** (`Building_Door.FreePassage`): an open door that any pawn
  may cross because it is held open or will not close soon. It will close soon
  (Building_Door.WillCloseSoon) when, not blocked open, its countdown is within
  the close delay plus one tick or a friendly pawn touched it in the last 120
  ticks, or when a friendly pawn that can open it is in or stepping into the
  doorway. A vac barrier always gives it. A pawn that cannot open a door still
  passes it with free passage, or while it is open when the pawn is hostile to
  it (Building_Door.CanPhysicallyPass).
- **Hold open** (`Building_Door.holdOpenInt`): the player's toggle on a door of
  the colony or of no faction. A held door never closes on its own; once
  released it stays open until a pawn that can open it and is not hostile to it
  touches it (stands in or approaches the doorway), and then closes after the
  close delay.
- **Power net** (`RimWorld.PowerNet`): buildings sharing electricity
  through cardinally adjacent transmitters. A wire joins a nearby connector
  to a transmitter. A connector can use the net without extending it.
- **Power roles**: a **producer** supplies power, a **consumer** draws
  power, and a **battery** stores energy in watt-days. Producers and
  batteries can also transmit power. Conduits conduct between cells.
- **Exposed power infrastructure**: sources, batteries and conduits whose
  building rules allow raiders to target and damage them. Hidden conduits
  still conduct power.
- **Cover grid** (`Verse.CoverGrid`): per cell, the spawned thing with the
  highest fillPercent (the first registered on a tie); `CoverUtility` reads it
  for cover.
- **Sight version** (sim, `Map::sight_version`): a counter that grows whenever
  the edifice grid, the cover grid or a door's open state changes, everything
  line of sight and cover read; between two changes lines and cover between
  two cells stay the same, which the observation cache relies on.
- **Path grid** (`Verse.AI.PathGrid`): per cell, the perceived path cost of one
  pathing context, 10000 (`ImpassableCost`) or more where that context cannot
  walk: impassable terrain or things, and fences for the fence-blocked context.
- **Perceived path cost** (`PathGrid.CalculatedCostAt` with perceivedStatic):
  what a path grid stores for a cell: the terrain's pathCost raised to the
  pathCost of each thing in the cell, plus 1000 for a fire in the cell and 150
  for each neighbour with a fire. The cost of an actual step
  (`Pawn_PathFollower.CostToMoveIntoCell`) has no fire terms and reads the
  previous cell instead: a door entered from a door adds 45, and in a line of
  sandbags only the first costs its pathCost (`pathCostIgnoreRepeat`).
- **Pathing context** (`Verse.AI.PathingContext`): the path grid of one kind of
  traverser (`Map::pathing()`): Normal for most pawns, FenceBlocked for a
  roamer that fences stop unless its job bashes them. The game's Flying context
  is not built.
- **Traverse parameters** (`Verse.TraverseParms`): who makes a path search and
  what it may pass: the pawn or none, the traverse mode (by pawn, pass doors,
  pass destroyable things and the rest), the highest danger it accepts, and
  whether it bashes doors or fences, uses the avoid grid, is fence-blocked and
  avoids persistent danger or unnatural darkness.
- **Region** (`Verse.Region`): the cells of one type (Normal, Portal, Fence or
  ImpassableFreeAirExchange) a flood fill joins inside one 12 x 12 section of
  the map; a full-fill wall's cell has none. Its **links**
  (`Verse.RegionLink`) are the edge runs (`EdgeSpan`) it shares with its
  neighbours, in the order its edges were swept. Its **lister** holds the
  things it can touch, so a thing on a region line is listed twice.
- **Portal region**: a door's one-cell region (`RegionType.Portal`); a walk
  enters it only when its entry test admits the door.
- **District** (`Verse.District`): the regions of one type joined by their
  links; a door's portal region is a district of its own. Reachability caches
  its answers between districts.
- **Room** (`Verse.Room`): the districts joined across Normal,
  ImpassableFreeAirExchange and Fence regions; a doorway is a one-cell room.
  The sim keeps its membership and cell count.
- **Dirty region** (`RegionDirtyer`): a region discarded by a change of
  walkability or by a door, fence or impassable thing spawning or despawning;
  its cells are rebuilt at the next region query or map update.
- **Region walk** (`RegionTraverser.BreadthFirstTraverse`): a breadth-first
  visit of regions from a root in link order, admitting each by an entry test
  and stopping after a number of regions that are not doorways.
- **Reachability cache** (`ReachabilityCache`): the answers of CanReach
  searches by district pair and traverse parameters, cleared when walls,
  doors or walkability change and, for the pawns hostile to a door, when it
  opens or closes.
- **Path request** (`Verse.PathRequest`): a pawn's ask for a path from the
  cell it is stepping into to its destination, with the traverse parameters
  its current job gives. Made on tick T, the path finder computes it before
  tick T + 1 and makes it ready before tick T + 2, when the path follower
  claims it. **Set** a new request (SetNewPathRequest) replaces a pending one;
  **try** to set one (TrySetNewPathRequest) makes one only when none is
  pending, so a pawn that asks again on every tick still gets its path.
- **Path follower** (`Verse.AI.Pawn_PathFollower`, `PathFollowerState`): a
  pawn's walk along its claimed path, one step at a time: it pays a step's
  cost a tick at a time, enters the next cell when nothing is left to pay,
  waits for a pawn in the way or a door it opens, bashes or walks round a
  building that blocks it, and asks for a new path when the old one ends short
  of the destination or, on its 30-tick hash interval, no longer serves
  (NeedNewPath). **Reset to the current position**
  (ResetToCurrentPosition): drop the path and the step under way and ask for a
  path from the pawn's own cell.
- **Avoid grid** (`Verse.AI.AvoidGrid`): per cell, a weight from 0 to 255 the
  path finder adds for pawns that keep clear of the player's turrets: 45 for
  each combat-dangerous colony turret that sees the cell within its range plus
  4, and an edifice next to a weighted cell takes the largest such weight. A
  dangerous building, or one that cannot be seen over, spawning or despawning
  marks it for regeneration at its next read.
- **Glow** (`Verse.GlowGrid`): per cell, the colour the map's lights add up to
  (glowers and glowing terrain, each flooding a square around it in distance
  order), kept as of the last map update, with and without cave plants.
- **Glower** (`Verse.CompGlower`): a thing with a light of its own (lamps,
  torches, braziers, fires, glowing plants), which the glow grid holds while it
  is lit: spawned, powered if it has a CompPowerTrader and fuelled if it has a
  CompRefuelable. Its light changes when it spawns or despawns, at finalize
  init, when its power turns on or off and when it runs out of fuel.
- **Ground glow** (`GlowGrid.GroundGlowAt`): a cell's light level from 0 to 1:
  the sky glow on an unroofed cell, 1 where overlit, otherwise the larger of
  the sky glow and the brightest glow channel / 255 * 3.6, capped at 0.5.
  **Psych glow** (`PsychGlow`): Dark up to 0.3, Lit up to 0.9, Overlit above.
- **Light blocker** (`ThingDef.blockLight`): a building (walls, doors, rock)
  whose cells no light floods into.
- **Overlight** (`CompProperties_Glower.overlightRadius`): the radius of a
  light's inner part (7 for a sun lamp), whose cells are overlit and read a
  ground glow of 1.
- **Tick list** (`Verse.TickList`): the things ticked every tick (Normal), every
  250 ticks (Rare) or every 2000 (Long), by the def's tickerType. Rare and Long
  things fall into buckets by id and one bucket ticks per tick; joining or
  leaving a list takes effect the next time it ticks.
- **Attack target** (`IAttackTarget`): a thing a fight targets and that can
  threaten: pawns, turrets and hives. `AttackTargetsCache` files each spawned
  one under every faction it is hostile to.
- **Threat-disabled** (`IAttackTarget.ThreatDisabled`): an attack target that
  does not count as a threat for now: a pawn that is unspawned, downed or
  inactive, on a threat-disabled duty or a non-aggressive roamer; a foam
  turret, an unpowered turret or a mannable turret nobody mans; an unspawned
  hive.
- **Active threat** (`GenHostility.IsActiveThreatTo`): a hostile attack target
  that can search for targets (a pawn or a turret), is not threat-disabled, and
  is neither fleeing in panic nor a prisoner. `any_hostile_active_threat_to`
  asks whether a map holds one for a faction.
- **Roamer** (`Pawn.Roamer`): a pawn whose race has roamMtbDays (a farm animal
  that wanders off) and no hediff whose current stage has removeRoamMtb. A
  roamer is fence-blocked unless its job ignores fences, and a player roamer
  that is not fighting, not in an aggro mental state and has not engaged a
  target for 360 ticks is threat-disabled.
- **Predator threat** (`Faction.predatorThreats`): a predator that hurt a member
  of a faction while on a PredatorHunt job. It stays hostile to that faction
  until it despawns or 600 ticks pass after its last attack, when
  `faction_manager_tick` drops it. A predator hunting a member of a faction is
  also hostile to the faction, and to each of its members while the predator is
  within 12 cells of the prey.
- **Simulation** (sim): the `game` object that owns a World with the real
  stat source, think trees, lords and listener installed, and runs ticks in
  the game's order (`TickManager.DoSingleTick` for one map, then the frame's
  map update). `start()` runs Map.FinalizeInit and the first map update once,
  after the initial spawns and before any lord or order moves a pawn.
- **Game listener** (sim, `GameListener`): the WorldListener the Simulation
  installs; each hook runs the C# call site's steps in the areas that own
  them. **Tap** (sim): the observer a Simulation hands every listener event
  to after those steps (the env's replays and rewards).
- **State hash** (sim, `Simulation::state_hash`): an FNV-1a digest of the
  simulation state after a tick, equal tick for tick between two runs with
  the same pack, seed, settings and inputs.
- **Held things** (`Thing.DoTick`'s holder pass): the inventory, carried
  thing, equipment and apparel of a pawn, ticked after the pawn's own Tick
  and TickInterval, each list from last to first (a worn shield belt charges
  there).
- **Item room** (`GridsUtility.GetMaxItemsAllowedInCell`): how many item
  stacks a cell holds: 1, or its edifice's `maxItemsInCell` (shelves). A
  full cell takes an item only into a stack already there that has room
  below its stack limit.
- **Place spot** (`GenPlace.TryFindPlaceSpotNear`): where a thing placed
  near a cell lands (a dropped carried thing, an item Wallraise lifts with
  no free cell around it): the first cell of the best place spot quality
  among the radial cells around the cell, in three passes of 9 cells,
  radius 3 and radius 12.9, each stopping at a Perfect cell. With no usable
  cell nothing is placed.
- **Place spot quality** (`GenPlace.PlaceSpotQuality`): a candidate cell's
  rank: Unusable (the thing cannot spawn there, or a full cell has no stack
  to take the item), Awful (another room the centre cannot reach), Bad
  (another room it can reach, or a cell with a door, a full-fillage thing,
  a work table or a downed pawn), Okay (a selectable plant) or Perfect (a
  stack to join, or nothing in the way).
- **Clamor** (`GenClamor.DoClamor`, `ClamorDef`): a noise of a kind
  (Movement, Harm, Impact) a thing makes at a cell; the pawns listed in the
  regions a walk from the cell enters through open doors hear it within its
  radius times their Hearing (`Pawn.HearClamor`), once per listing region.
- **Tick**: one step of `TickManager.DoSingleTick`; 60 per second, 2500 per
  hour, 60000 per day (`core/ticks.hpp`). **Hash interval tick**: a tick where
  `(TicksGame + HashOffset(id)) % interval == 0`, how the game spreads periodic
  work across things.
- **Update rate** (`Thing.UpdateRateTicks`): how many ticks pass between a
  thing's `TickInterval` calls in 1.6; camera-dependent in the game, a
  Simulation setting in rwsim (default 1), clamped per thing between 1 (6 for
  a building) and 15, with animals and fires always at 15 and projectiles at
  1 while in view.
- **Stance** (`Pawn_StanceTracker`): Mobile, Warmup (aiming) or Cooldown; a
  busy stance blocks movement and new attacks until its ticks run out.
- **Verb** (`Verse.Verb`): one way of attacking: a ranged weapon's shot, a melee
  tool's maneuver, a native bite. Its **caster** (`Verb.caster`) is the pawn
  that wields it, or the turret whose gun it is. **VerbRef** (sim): a stable
  handle to a caster's verb by owner, source and index.
- **Beam verb** (`Verse.Verb_ShootBeam`): a ranged verb that fires no
  projectile: its burst sweeps a path across the target and each shot hits
  the last cell in sight on the way. The incinerator's
  (`Verb_ArcSprayIncinerator`) burns what it sweeps and leaves an
  **incinerator spray** (`IncineratorSpray`), an invisible thing that lives
  until the flame's motions finish.
- **Native verbs** (`RimWorld.Pawn_NativeVerbs`): the two verbs every tool
  user carries besides its attacks: **BeatFire** (patting out a fire in
  reach) and **Ignite** (setting a flammable thing alight after a 3 second
  aim). Raiders ignite buildings they trash; a drafted colonist beats the
  fires next to it while it waits.
- **Ability** (`RimWorld.Ability`, `AbilityDef`): something a pawn casts
  through a verb of its own (`VerbSource::Ability`): a gene's spew or jump, a
  psycast, a kind's or a trait's power. It has a warmup, a cooldown or
  charges, a range and effect comps (`CompAbilityEffect`) applied to each
  affected target. The pawn's abilities are its **ability tracker**
  (`Pawn_AbilityTracker`, `CombatState::abilities`); an **ability id** (sim,
  `AbilityState::id`) names one for jobs, commands and the env.
- **Psycast** (`RimWorld.Psycast`): an ability of a psylink level (1 to 6)
  that costs psyfocus and adds neural heat. A **psylink**
  (`Hediff_Psylink`, PsychicAmplifier) gives its level and a psycast of it.
- **Psyfocus** (`Pawn_PsychicEntropyTracker.currentPsyfocus`): 0 to 1; a
  psycast spends its cost from it, and its band (below 0.25, 0.5, above)
  caps the castable psycast level (2, 4, 6). It falls slowly while a psylink
  pawn is spawned.
- **Neural heat** (psychic entropy, `Pawn_PsychicEntropyTracker.currentEntropy`):
  what psycasts add, recovering every tick; a cast that would take it over the
  limit (PsychicEntropyMax, 30 at sensitivity 1) is refused, and heat over the
  limit (a pawn pushed past it) brings psychic breakdown and shock.
- **Cast refusal** (sim, `combat::CastRefusal`): the legality query's answer to
  whether a cast of an ability at a target goes through, and why not, in the
  order the player's cast path checks; the one cast entry point
  (`queue_casting_job`) asks it first, so the query and the cast agree.
- **AI-castable** (`AbilityDef.aiCanUse`): an ability the vanilla AI's fight
  givers may pick (Pawn_AbilityTracker.AICastableAbilities); no psycast is,
  so only a controller casts psycasts.
- **Hemogen** (`Gene_Hemogen`, the Hemogenic gene's resource): 0 to 1 (shown
  as 0 to 100), full when the gene is added; Biotech's piercing spine (0.2),
  coagulate (0.2) and longjump (0.05) spend it (`CompAbilityEffect_HemogenCost`,
  refused without enough), the hemogen genes drain it slowly (0.02 and 0.08 a
  day), and an empty one brings a **hemogen craving** that clouds
  consciousness.
- **Coagulate** (Biotech, `CompAbilityEffect_Coagulate`): a sanguophage's
  touch ability that tends every wound of another pawn tendable now, each
  with a quality drawn from 0.4 to 0.8 and varied as any tend is (by 0.25,
  0.15 under Combat Extended, capped at 0.8), which stops its bleeding; it
  costs 0.2 hemogen, needs Manipulation, has no cooldown, cannot target the
  caster and is never cast by the vanilla AI.
- **Touch ability** (`Verb_CastAbilityTouch`): an ability with no range whose
  target need not be in reach when ordered: its job
  (`JobDriver_CastAbilityMelee`) walks to touch the target, then warms up
  beside it.
- **Equipment ability** (`CompEquippableAbility`): an ability a weapon gives
  its holder while it is the primary, its charges kept on the weapon: the
  Anomaly hellcat rifle's and incinerator's **burners** (a cone of fire, two
  charges and one). It joins the pawn's ability list after its own abilities.
- **Jump ability** (`Verb_CastAbilityJump`): an ability whose cast is a jump
  (Biotech's longjump): the cast spends its cost, then the pawn flies to the
  cell as a jump pack's wearer does.
- **Combat drug** (`CompProperties_Drug.isCombatEnhancingDrug`): go-juice and
  yayo; the vanilla AI's lord duty takes one, and a controller gives one with
  the **explicit drug use** (sim, `use_drug` behind `drug_use_refusal`): the
  gear tab's consume order, the same Ingest job. **Drug buff ticks left**
  (sim, `drug_buff_ticks_left`) is the time until the pawn's drug highs wear
  off.
- **Field tend** (sim, ai/tend.hpp): the drafted tend order a controller gives
  a pawn (the **doctor**) for itself or another pawn (the **patient**),
  standing or downed: FloatMenuOptionProvider_DraftedTend's first option, the
  TendPatient job with the medicine HealthAIUtility.FindBestMedicine picks
  from the doctor's inventory (the highest potency the patient's medical care
  allows, or none), or under Combat Extended its Stabilize where CE offers
  it. `field_tend_refusal` is the float menu's checks, `order_field_tend` the
  order.
- **Treatment** (TendUtility.DoTend): one tend: the hediffs
  GetOptimalHediffsToTendWithSingleTreatment takes (the most urgent; with
  medicine, more injuries up to 20 severity in all) each tended at the
  **base tend quality** (the doctor's MedicalTendQuality times the medicine's
  potency, 0.3 without, times 0.7 when tending oneself, capped by the
  medicine's MedicalQualityMax, 0.7 without) plus a draw of up to 0.25 either
  way (0.15 under Combat Extended), using one dose of medicine when it has
  some. A tended injury stops bleeding.
- **Medical care** (`Pawn_PlayerSettings.medCare`): the medicine a pawn with
  player settings may be tended with; the defaults are Best for colonists and
  HerbalOrWorse for slaves, prisoners and guests, and a pawn without player
  settings takes any medicine its doctor carries. **Self tend**
  (`Pawn_PlayerSettings.selfTend`, sim `AiState::self_tend`, set through
  `set_self_tend`): whether the player lets a pawn tend itself; off by
  default, on for the pawns a policy or a bot drives (the env sets it at
  reset in every env; only the field tend reads it).
- **Inventory stock** (`Pawn_InventoryStockTracker`, `InventoryStockGroupDef`):
  what a player tells a colonist to keep in its inventory, one thing of each
  group up to the group's max; the Medicine group keeps up to 3 herbal,
  industrial or ultratech medicine (default industrial). The realistic raids'
  colonists carry 3 industrial medicine that way.
- **Order's player side** (sim): the faction that stands for the player's
  where the field tend's rules read Faction.OfPlayer: the doctor's, since a
  pawn the policy or a bot controls is a player's pawn. Its colonists,
  prisoners and slaves are the colony a standing patient must belong to.
- **Stabilize** (Combat Extended, `JobDriver_Stabilize`,
  `HediffComp_Stabilize`): a medic's quick field treatment of another pawn's
  bleeding: one wound per (int)(60 / MedicalTendSpeed) ticks, the most bleeding
  first, its bleedModifier set to 1 - 2 x MedicalTendQuality x MedicalPotency
  and coming back by 0.01 a second; one dose for the whole job. It stops
  bleeding without tending the wound.
- **Psychological invisibility** (`InvisibilityUtility.IsPsychologicallyInvisible`,
  `HediffComp_Invisibility`): the Invisibility psycast's state, from its
  PsychicInvisibility hediff (15 seconds): no pawn hostile to the invisible
  pawn can hit it with any verb, it is no threat, no turret is hostile to it,
  and the player's targeter offers it only to its own faction. A stun (on a
  pawn not the player's), downing, fire or firefoam forces it visible while it
  lasts; a hit does not. The env hides an invisible pawn from the pawns hostile
  to it (`hidden_by_invisibility`) and shows its allies its invisibility.
- **Skip** (the Skip, ChaosSkip and MassChaosSkip psycasts,
  `CompAbilityEffect_Teleport`): an instant move of a pawn or item to a
  destination: one the caster picks (Skip's **dual target**: the target, then
  a cell the target can stand on, within 27.9 cells and in sight of it), or a
  random standable cell 6.9 to 24.9 cells away (the chaos skips). The skipped
  pawn is stunned briefly and its job ends.
- **Raised rocks** (`RaisedRocks`, Wallraise): the five-cell cross of
  impassable rock Wallraise spawns, pushing the pawns on it to the nearest free
  cell; it blocks movement, sight and shots like a wall and collapses after
  10,000 ticks (`CompLifespan`, aged 250 at each rare tick).
- **Forced walk** (`CompAbilityEffect_ForceJob`, `JobDriver_GotoMindControlled`):
  Beckon's GotoMindControlled job, which walks its target to the cell next to
  the caster and holds it there until the job expires (8 seconds times the
  target's psychic sensitivity); the vertigo pulse's disorientation sends a
  pawn on a 180-tick walk of the same job.
- **Projectile**: a thing launched by a ranged verb that travels for
  `ticksToImpact` ticks (the 3D distance from the launcher's draw position to
  its destination over speed / 100, rounded up) and then impacts something;
  the class its def names (Bullet, Beam, Projectile_Explosive, the doomsday
  rocket, Spark, FireArrow) decides what the impact does.
- **Burst** (`Verb.burstShotsLeft`): the shots of one cast. The first fires
  when the warmup ends; each later one after `ticksBetweenBurstShots` verb
  ticks. A pawn gets a cooldown stance of that plus one between shots and the
  verb's adjusted cooldown after the last; a turret's gun ends its burst with
  the turret's burst cooldown. A stun of a pawn or a failed shot ends it.
- **Hit flags** (`ProjectileHitFlags`): what a projectile may hit besides
  the ground: its intended target, other pawns, other things (the world). A
  shot on target at a pawn cannot hit walls or cover; a wild or cover miss
  can, and pawns only on a coin flip for a wild miss.
- **Free intercept** (`Projectile.CheckForFreeIntercept`): a thing in a
  cell the projectile crosses stopping it: a wall or closed door always, a
  pawn by its size, cover by its fill, each times the **distance factor**
  (`VerbUtility.InterceptChanceFactorFromDistance`), 0 within 5 cells of the
  shooter and 1 from 12, so nothing near the shooter, friendly or not, ever
  stops a shot. A pawn not hostile to the shooter also takes the
  friendly-fire factor 0.4 (0 for a shot that avoids friendly fire).
- **Melee threat** (`Pawn_MindState.meleeThreat`): the last pawn to attack
  this one in melee; while it stays adjacent, awake, in sight and within 400
  ticks of its last blow, a non-player pawn cannot launch projectiles.
- **Draw position** (`Thing.DrawPos`): where a thing is drawn; a pawn's sits
  at its cell centre (blended toward the next cell while moving) about 8.4
  units above the ground, and a projectile starts from it.
- **Fuse** (`Projectile_Explosive.ticksToDetonation`): a grenade with an
  `explosionDelay` **lands** where it impacts and explodes when the fuse,
  burnt from the landing tick on, reaches 0: 99 ticks after landing for a
  frag. Landing warns the thrower's side nearby (**dangerous exploder**,
  `Pawn_MindState.knownExploder`), which sends undrafted humanlikes fleeing.
  Combat Extended's (`ProjectileCE_Explosive.ticksToDetonation`) burns on the
  landing tick too: 59 ticks after landing for its frag (60); its **timed
  fuse** (`ProjectileCE_Bursting.ticksToBurst`) bursts an airburst round at
  the distance it was aimed at.
- **Explosion** (`Verse.Explosion`): the thing an explosion spawns at its
  centre. Its **cells** are those within the radius the centre sees plus the
  walls next to them; it affects each on its **affect tick**, 1.5 ticks per
  cell of distance after the start, nearest first, and damages each thing
  once. **Damage falloff** lerps the damage to a fifth at the radius.
  Buildings take Bomb damage times 4 when impassable and 2 when passable,
  walls doubling it first.
- **Wick** (`CompExplosive`): the countdown an explosive thing (chemfuel, a
  grenade item, an IED, a turret) lights when damaged; at 0 it **detonates**.
  Damage that would destroy it detonates it at once.
- **Turret** (`Building_TurretGun`): a building that fires its **turret gun**
  (`Building_TurretGun.gun`, a weapon made with it and never spawned) as the
  caster of the gun's verb. Once its **burst cooldown** (`burstCooldownTicksLeft`,
  `turretBurstCooldownTime` after each burst) is over it looks for a target
  every 15 ticks on its hash interval, aims for a **burst warmup**
  (`turretBurstWarmupTime`, drawn for each target), then bursts. It does
  nothing while unpowered, unmanned when it needs a crew (a mortar), stunned,
  or waiting for a colonist to activate it (the foam turret, the rocketswarm
  launcher). Each shot wears its **barrel** (`CompRefuelable` fuel,
  `consumeFuelPerShot`); an empty barrel silences it.
- **Mannable turret** (RimWorld's `CompMannable`): a turret that needs a
  pawn to run ManTurret at its interaction cell before its own gun can
  acquire targets and fire. A policy's **manning intent** holds that job
  across decisions and Combat Extended's ReloadTurret. **TargetTurret**
  gives the gun a forced target while the pawn crews it.
- **Outfit stand** (RimWorld 1.7's `Building_OutfitStand`): a 1x1 storage
  building that holds a kit of apparel and at most one weapon off the map. Its
  **swap** (`JobDriver_UseOutfitStand`) trades the pawn's conflicting worn
  apparel and primary for the stand's after one wait. A thing dropped beside a
  stand only goes into it when the stand's storage accepts it.
- **Gear order** (sim, `ai/gear.hpp`): the player's Wear order on loose
  apparel or a stand's swap. A pawn on a gear job is **suiting up**: it
  decides on events alone and wakes when the job ends (`gear_done`).
- **Mortar** (`Turret_Mortar`): a crewed turret with a minimum range and
  overhead shells. Vanilla's crew uses **ManTurret** to replace a worn
  reinforced barrel and load one shell at a time. Combat Extended's crew
  reloads the mortar's magazine. Thick roofs stop overhead shells at impact.
- **Stunner** (`StunHandler`): a pawn's (`Pawn_StanceTracker.stunner`) or a
  building's (`CompStunnable`) stun countdown. A stunned pawn cannot act; a
  stunned turret does nothing. EMP stuns a turret for 30 ticks per point.
- **Fire** (`RimWorld.Fire`): a fire on the ground (**static fire**) burns
  its cell's terrain and things, grows with their flammability, spreads above
  size 1 and goes out when nothing burns; a fire **attached** to a pawn
  (`AttachableThing.parent`, the pawn's `CompAttachBase`) burns the pawn and
  follows it until the pawn puts it out. Only static fires add path cost.
- **Burning response** (the `BurningResponse` think tree): what a burning
  pawn does above every order, its controller's included: run to water
  near it, pat its fire out one think in ten (ExtinguishSelf, 150 ticks), or
  run about. The game has no order for a pawn's own fire.
- **Beat-fire order** (sim, `order_beat_fire` behind `beat_fire_refusal`):
  the player's order to put out the fire on a burning pawn of one's faction
  (FloatMenuOptionProvider_PutOutFireOnPawn): the pawn walks to it and beats
  the fire each time its BeatFire verb cools down (1.1 s), 0.32 off the fire a
  beat (0.48 under Combat Extended), until it is below 0.1.
- **Gas grid** (`Verse.GasGrid`): per cell, a density from 0 to 255 of each
  of four gases: **blind smoke**, **tox gas**, **rot stink** and **deadlife
  dust**. Gas added past 255 **overflows** into the nearest cells gas can
  enter (not walls or closed doors). Every tick a slice of the map's
  **shuffled cell order** (`Map.cellsInRandomOrder`) loses gas
  (**dissipation**: each cell about once in 64 ticks, blind smoke 4 a visit
  outdoors and 2 under a roof) and another slice spreads tox gas, rot stink
  and deadlife dust to its neighbours (**diffusion**); blind smoke only
  overflows. A wall or door spawned on a cell clears its gas.
- **Blind smoke** (`GasType.BlindSmoke`): gas that multiplies a shot's aim by
  0.7 when any cell of the shot line holds it, and stops a turret from taking
  a target behind it (`TargetScanFlags.LOSBlockableByGas`); it never blocks
  line of sight, and pawns still pick targets through it.
- **Projectile shield** (`CompProjectileInterceptor`): a bubble of a radius
  around a thing that stops projectiles crossing its outline, while **active**
  (not disarmed by EMP, not charging, hit points left, within its active
  duration when it must be activated). A shield without a faction stops
  everyone's shots; one with a faction stops only its enemies'. Projectiles
  fired from inside pass out unless the shield **intercepts outgoing**
  projectiles. The **burnout low-shield** (`BroadshieldProjector`, deployed by
  the low-shield pack) lets shots out and burns out after 1800 ticks; the
  **skipshield** (`BulletShieldPsychic`, the BulletShield psycast's) stops
  both ways and vanishes after 900 (`CompDestroyAfterDelay`).
- **Utility pack** (`CompApparelVerbOwner`): worn apparel whose verb its
  wearer casts: the **smokepop pack** (blind smoke around the wearer), the
  **low-shield pack** (a burnout low-shield on the wearer's cell), the **jump
  pack** (a jump to a cell in sight), the **turret pack** (a capsule that
  deploys a tactical turret of the wearer's faction, whose battery runs out
  after 12500 ticks) and the **firefoam pop pack** (an Extinguish blast that
  puts out fires around the wearer). A pack's **charges**
  (`CompApparelVerbOwner_Charged`) are spent one a use and never come back in
  a fight; a **destroyOnEmpty** pack (low-shield, turret) is gone with its
  last. Raiders use them on their own: smoke against a hostile turret's
  bullets, the low-shield against hostile bullets, firefoam while burning,
  and any pack as the attack verb when their gun cannot fire
  (FirstApparelVerb).
- **Carry** (`Pawn_CarryTracker`): the thing a pawn holds in its hands. A
  **carried pawn** (a downed pawn picked up by the drafted Carry order,
  CarryDownedPawnDrafted) is off the map, so nothing targets it; it bleeds
  on, its carrier walks at 0.6 of its speed, and it is put down near its
  carrier by the **Drop** command, by a job that does not keep it, or when
  the carrier goes down or dies.
- **Carry to a cell** (sim, `carry_to_cell` behind `carry_to_cell_refusal`,
  `AiState::carry_order`): a controller's carry of a downed pawn to a cell,
  the player's Carry order, a shift-queued move to the cell and the Drop
  pressed in the frame after the carrier arrives.
- **Jump** (`PawnFlyer`): a pawn taking off despawns into a flyer spawned on
  the landing cell, flies for a time set by the distance (12 cells a second,
  at least half a second), and spawns there again: in flight nothing can
  target or hit it, and it may cross walls and water no path crosses.
- **Explicit pack use** (sim, `pack_use_refusal`, `use_pack`): a
  controller's use of a worn pack verb, refused exactly where the player's
  gizmo and targeter would refuse it (the legality query), in the ability
  runtime's terms.
- **Combat stream** (sim, `CombatRngCounter`): the random stream combat opens
  for one acting thing; each thing's streams on one tick are numbered, so two
  actions of the same thing draw independent numbers.
- **Shot report** (`ShotReport`): the hit chance of a shot from its distance,
  the shooter's accuracy, weather, blind smoke on the shot line, cover and
  target size.
- **Cover**: a building or terrain feature that lowers hit chance from a
  direction (`CoverUtility`).
- **Line of sight** (`GenSight.LineOfSight`): the Bresenham-style check between
  cells, blocked by a cell before the end whose edifice fills it fully, unless
  it is an open door (`GenGrid.CanBeSeenOver`).
- **Hediff** (`Verse.Hediff`): a health difference on a pawn: injury, missing
  part, disease, implant, drug effect. **HediffSet**: the pawn's list.
- **Hediff record** (sim): the value form of one hediff in
  `HealthState::hediffs`, named by its **load id** (counted per pawn); a
  pointer to it lasts until the next call that takes a `World&`
  (docs/adr/0004).
- **Injury** (`Hediff_Injury`): damage on a part whose severity is the hit
  points it took; it can become **permanent** (a scar, HediffComp_GetsPermanent)
  and be **tended** (HediffComp_TendDuration).
- **Damage worker** (`DamageDef.Worker`; DamageWorker_AddInjury and its
  subclasses for a pawn): the class a damage type's hits apply through. It
  reads its own def's fields even when an armor layer turned the hit's type
  blunt; the hit's type then picks only the injury's hediff.
- **Cleave** (DamageWorker_Cut): the extra parts a cut on an outside part
  wounds beside it, taken at random from the part's children, parent and
  siblings, inner organs and missing parts included, which share the cut's
  damage with the cut's cleave bonus.
- **Inner hit** (DamageWorker_Blunt): the share of a blunt hit moved, with
  more added, onto a bone under the soft outside part it struck.
- **Missing part** (`Hediff_MissingPart`): a destroyed or removed part. It is
  **fresh**, and bleeds, from the destruction until it is tended; the parts
  under it get missing parts that are not fresh.
- **Added part** (`Hediff_AddedPart`): a prosthetic, bionic or tentacle that
  replaces a part and everything under it.
- **Part efficiency** (`PawnCapacityUtility.CalculatePartEfficiency`): what a
  part gives the capacities: its health over its maximum, or an added part's
  efficiency.
- **Pain shock** (`Pawn_HealthTracker.InPainShock`): total pain at or above the
  pawn's PainShockThreshold; it downs the pawn.
- **Death-on-downed chance**: the chance that a pawn outside the player faction
  dies instead of going down after violence (HealthTuning curves times the
  difficulty's enemyDeathOnDownedChanceFactor).
- **Lethal damage threshold** (`Pawn_HealthTracker.LethalDamageThreshold`):
  150 times HealthScale; injuries whose severities reach it kill.
- **Blood loss**: the BloodLoss hediff that HediffGiver_Bleeding raises by the
  bleed rate times 0.001 every 60 ticks; severity 1 kills.
- **Health interval** (`Pawn_HealthTracker.HealthTickInterval`): the hediff
  updates and removals of a pawn's interval tick, natural healing every 600
  hash ticks and the hediff givers every 60.
- **Hediff giver** (`HediffGiver`): a rule that adds or raises a hediff, run
  from the race's giver sets, a hediff def or a stage.
- **Capacity** (`PawnCapacityDef`): Moving, Manipulation, Sight, Consciousness
  and the rest, computed from body parts and hediffs.
- **Stat** (`StatDef`): a numeric property of a thing computed by a worker
  from a base value, offsets, factors and parts; `MoveSpeed`,
  `ShootingAccuracyPawn`, `ArmorRating_Sharp` and so on.
- **Stat request** (`StatRequest`): what a stat is computed for: a thing,
  with its stuff and quality, or a thing def with a stuff and a quality (an
  **abstract** request, `GetStatValueAbstract`, used to price and compare
  gear that does not exist yet).
- **Stat worker** (`StatWorker`): the class a StatDef names to compute its
  value; **StatWorkerSource** (sim) runs the base worker and the subclasses
  combat needs and is the world's `StatSource`.
- **Stat part** (`StatPart`): a transform a StatDef lists, applied in order to
  the value in `FinalizeValue` (quality, stuff, glow, age and so on).
- **Post process**: the steps of `FinalizeValue` that `applyPostProcess`
  controls: the `postProcessCurve`, the `postProcessStatFactors` and the
  min and max clamp. Parts and rounding always apply.
- **Immutable stat** (`StatDef.immutable`): a stat of the plain worker with
  no skill, capacity, factor, part or post process stat factor inputs, which
  no trait, hediff, gene, life stage, gear, precept, weapon trait,
  inspiration or facility changes (`StatDef.PopulateMutableStats`); the game
  caches it per thing forever.
- **Melee verb source** (sim, `MeleeVerbSource`): the interface through which
  stats asks combat for a pawn's available melee verbs and their selection
  weights, for MeleeDPS and MeleeArmorPenetration.
- **Downed** / **Dead**: `PawnHealthState.Down` and `.Dead`, held in
  `HealthState::state` and read by `Pawn::downed` and `Pawn::dead`; downing
  follows pain, consciousness and moving thresholds
  (`Pawn_HealthTracker.ShouldBeDowned`).
- **Gear drop** (`Pawn.DropAndForbidEverything`): what a pawn holds leaves it
  when it goes down or dies: the carried thing, then the equipment
  (forbidden; the primary becomes the **dropped weapon**,
  `Pawn_MindState.droppedWeapon`, which a colonist standing up again walks
  to and equips), then the inventory (forbidden outside the home area: always
  on a sim map), each near its cell (GenPlace, Near). A death's drops keep
  off the cell the corpse would take.
- **Forbidden** (`CompForbiddable`, sim `Thing::forbidden`): a thing the
  player's pawns leave alone while they care (not drafted, in no mental
  state, not a guest); other factions ignore the flag. Drops forbid, the
  player's take orders unforbid.
- **Verb caster** (sim `Thing::verb_caster`): the pawn a weapon's verbs took
  as their caster when it was last equipped (`Verb.caster`, never cleared),
  so a job that names the verb of a weapon put away or dropped still
  resolves it for that pawn.
- **Biocoded** (`CompBiocodable`, sim `Thing::biocoded_for`): gear coded to
  the pawn it was generated for on its kind's biocode chance; no other pawn
  may equip it (`EquipmentUtility.CanEquip`, combat's `can_equip`).
- **Sidearm** (sim, the scenario's `sidearms`): a weapon a pawn carries in
  its inventory, which a **weapon switch** draws.
- **Job** (`Verse.AI.Job`): what a pawn is doing, run by a **JobDriver** as a
  sequence of **Toils**. **Think tree**: the priority tree of job givers that
  picks the next job. **Duty** (`PawnDuty`): what a lord asks a pawn to do.
- **Job tracker** (`Pawn_JobTracker`): the current job, its driver and the
  **job queue**; a job **expires** after its `expiryInterval` (ending, or with
  `checkOverrideOnExpire` asking the think tree again); a **job override** is
  the tree's job replacing the current one (`CheckForJobOverride`). A job's
  **load id** (`Job.loadID`) identifies it where the game compares job objects.
- **Toil complete mode** (`ToilCompleteMode`): how a toil ends: at once
  (Instant), after its duration (Delay), when the pawn is no longer busy
  (FinishedBusy), when the path arrives (PatherArrival), or never (the driver
  ends the job).
- **Player order** (sim term for `TryTakeOrderedJob`): a job the player gives a
  drafted pawn; it is **player-forced** (`Job.playerForced`), goes through the
  queue, and is not overridden by damage.
- **Think node** (`ThinkNode`): one node of a think tree; a **job giver**
  (`ThinkNode_JobGiver`) gives a job, a **conditional** runs its children when
  its test holds. **Unmodeled node** (sim): a node of a class the sim leaves
  out, which keeps its name and gives no job. **Think tree insert**
  (`ThinkTreeDef.insertTag`): a tree joined at a tag
  (`ThinkNode_SubtreesByTag`), such as the env's external control at
  Humanlike_PostMentalState and the corresponding hook above queued jobs in
  Mechanoid.
- **Drafted** (`Pawn_DraftController.Drafted`): a colonist under direct player
  control: it waits in Wait_Combat, shoots targets in range while **fire at
  will** is on, and the **auto undrafter** releases it after 10000 quiet ticks.
- **Melee threat** (`Pawn_MindState.meleeThreat`): the last pawn to strike the
  pawn in melee, kept while it stays within 3 cells, in sight, awake and has
  struck in the last 400 ticks.
- **Individual flee** (`MentalStateHandler.Notify_DamageTaken`): a non-player
  humanlike panics (PanicFlee) when hurt below its kind's flee health threshold.
- **Intent** (sim, `PawnIntent`): the training command a pawn last took:
  **Continue** keeps everything, **Idle** waits in place without attacking on
  its own, **Move** and **Attack** go through the player order path.
- **Lord** (`Verse.AI.Group.Lord`): the group controller of a raid or squad
  that moves pawns between **lord toils** by triggers. Its **lord job**
  (`LordJob`) builds a **state graph** of toils and **transitions**; a
  transition fires when one of its **triggers** activates on a **trigger
  signal** (a tick, a pawn lost or damaged, a clamor) while its source toil is
  current. A toil gives each pawn its **duty**, the think tree the pawn runs
  under ThinkNode_Duty. **Assault**: LordJob_AssaultColony, the raid going
  for the colony, leaving after the **give-up timer** or **colony damage**
  (a drawn fraction of the colony's starting health). **Staging**:
  LordJob_StageThenAttack waiting at a cell before the assault. **Panic
  flight**: the toil every lord of a fleeing faction adds, entered when the
  drawn fraction of its pawns ever gained were lost violently (downed,
  killed or captured); its pawns go into PanicFlee and leave.
- **Cast position** (`CastPositionFinder`): the cell a pawn moves to before
  shooting, scored by cover from the target, distance walked and the verb's
  optimal range.
- **Hostility response** (`Pawn_PlayerSettings.hostilityResponse`): what an
  undrafted colonist does about a threat close by: ignore it, attack it from
  where it stands, or flee and cower (the default).
- **Trash** (`TrashUtility`): a raider attacking a colony building, a door
  or wall in its way included, in melee or with a grenade.
- **Mental state**: a temporary override of a pawn's mind (fleeing, berserk,
  the confused wandering dementia starts).
- **Mood** (`Need_Mood`, sim `MoodNeed`): a humanlike's need from 0 to 1,
  0.5 when generated, which every 150 ticks seeks its **instant level**
  (Clamp01(0.32 + the thoughts' total / 100), with a colonist's difficulty
  offset and the scenario's `mood_offset`) by 0.0072 up or 0.0048 down.
  Combat Extended's suppression threshold reads it; the game's
  MentalBreaker would test it against the **break thresholds** (the
  MentalBreakThreshold stat for minor, 4/7 of it for major, 1/7 for
  extreme), which the sim measures and does not act on.
- **Thought** (`Thought`, `ThoughtDef`): a mood offset with stages. A
  **situational thought** holds while its worker (`ThoughtWorker`) says so,
  cached until the need interval or a dirtying change (pain, a drug high,
  the expectations); a **memory** (`Thought_Memory`) is gained at an event
  (a death witnessed, a pyromaniac's fire, wet ground) and fades after its
  duration. Thoughts of one group stack at the def's
  stackedEffectMultiplier. **Expectations**: a raider's ExtremelyLow +30; a
  colonist's reads the colony, outside the fight.
- **Life outside the fight** (sim; PawnSpec `mood` and `mood_offset`): what a
  fight cannot see of a pawn's colony life, given as the mood it starts at
  and the mood points its colony thoughts add; left out, a freshly
  generated pawn's (0.5, none).
- **Faction** and **hostility**: factions relate as Hostile, Neutral or Ally;
  `GenHostility.HostileTo` combines faction relations and mental states.
  **Player faction** (`Faction.OfPlayer`): the faction whose def is `isPlayer`;
  `World::player_faction()`. The game always has one, so a scenario without a
  player team still makes it (PlayerColony, no pawns, no structures); a world
  built without a scenario may have none.
- **Life stage** (`LifeStageDef`): the age bracket of a pawn (baby, child,
  teenager, adult, fully-formed) chosen from `lifeStageAges` by biological age;
  it scales body size and health.
- **Scenario** (sim): a fight setup: arena map, squads, kinds, gear, seeds.
  **Scenario spec**: its `rwsim-scenario-1` document (docs/scenario.md): the
  map, the teams with faction, side and squads, the raid and the options.
  **Loadout override**: what a listed pawn is given beyond its kind's
  generation: a xenotype and genes the generation request forces, a psylink
  level with its psyfocus and psycasts, worn apparel (the utility packs, a
  shield belt), carried medicine and combat drugs, and the weapon.
  **Loadout legality** (`validate_ingame_loadout`): a listed pawn may have
  what a player can reach in the real game, exploits included; the check
  refuses only what no player path reaches and what the sim does not run,
  each with its path and reason. **Blocked shots** (`allow_blocked_shots`): a
  pawn's opt-in to wear a shield belt with a ranged primary, which the game
  allows and CompShield answers by blocking the pawn's shots.
  **Starting conditions**: a listed pawn's injuries and a fire burning on it
  when the fight starts (a wounded, downed or burning colonist: the healing
  drills). The **full-suite**
  library scenarios (`squad_4v4_full_suite`, `raid_killbox_full_suite`) put
  the packs, psycasters, gene abilities and drugs in one fight. The **Combat
  Extended library** (`kCeLibraryScenarios`) is the four scenarios on the CE
  pack set: a covered rifle duel, a 4v4 fireteam skirmish, the embrasure
  bunker raid and a full-suite CE raid on the killbox; each listed pawn names
  its rounds. The **realistic raids** (`raid_walls_outlanders`,
  `raid_killbox_tribals`, `raid_bunker_imperials`) are a points squad of an
  outlander, a tribal and a hostile Empire faction against five colonists with
  a player's mid-game gear and the medicine their inventory stock keeps.
- **Use counts** (sim, `UseCounter`): what a fight's pawns used, by def: the
  ability activations, the pack charges spent and the combat drug doses
  taken; the soak runner prints them per fight.
- **Soak** (sim, `rwsim_soak`, docs/soak.md): many whole fights run to their
  end to find what throws, breaks an invariant or stalls. The **policy
  soak** (`--control policy`, tools/policy_soak.hpp) plays them through the
  Env with every squad under a seeded random legal policy, to the episode's
  outcome, and also finds **invalid masks**: an action the mask allows that
  the Env refuses, a non-finite feature or reward, a malformed mask, or a
  seed whose state hashes differ when it runs twice.
- **Arena** (sim): a procedural fight map. The six **skirmish** generators
  (open, scattered cover, walls and doors, rooms, chokepoint, trees) lay out
  one half and, when **mirrored**, reflect it across the vertical midline;
  the two **raid bases** build a defended base: a **killbox** (a walled
  perimeter entered by one funnel corridor, a sandbag firing line, turrets, a
  weak flank) and a **bunker breach** (a compound of rooms joined by doors at
  the room corners, every door open and held open). A raid base may name an
  **embrasure** def and a turret count (the killbox's flanks and the bunker's
  exterior walls take the embrasures, the bunker's defenders standing right
  inside them).
  A **defended line** is a walls_and_doors arena whose east wall line has
  sandbagged firing slits beside its doors, with the colony's defenders right
  behind them. A library skirmish is **mirrored**: two hostile factions that
  generate pawns alike field the same squads on reflected cells.
- **Balance** (sim): how often each team of a scenario wins with the vanilla
  AI on every side, by the env's outcome, over many seeds (`rwsim_balance`,
  docs/scenario.md "Balance"). Mirrored skirmishes aim for even odds.
- **Map plan** (sim): a map in memory (`MapPlan`): terrain and roof grids,
  things in spawn order with their owner and state, and zones; what the
  arenas build and what an **rwsim-map-1** file holds. **Dihedral transform**:
  one of the eight rotations and mirrors of a map file (0 to 7).
- **Orbital map** (sim, `in_vacuum`): a map whose exposed rooms start in
  vacuum. **Vacuum** ranges from zero (breathable) to one (full vacuum).
  An airtight compartment has a roof and airtight boundaries. A powered
  **vac barrier** seals the opening while still letting pawns walk through.
  An **oxygen pump** reduces the room's vacuum while powered. **Vacuum
  resistance** protects a pawn against the **vacuum exposure** hediff.
- **Side zone** (sim): the standable cells six deep along the west or east
  edge where a team on that side starts. **Defender zone**: the cells a
  defending team starts on (inside a raid base or a map file's base).
  **Attacker edges**: the map edges a raid may walk in from.
- **Owner** (sim, `MapOwner`): defender, attacker or neutral, the side a map
  structure belongs to before the scenario gives it the faction of the team
  on that side.
- **Blueprint converter** (sim, `tools/maps`): the tool that turns a RimWorld
  base layout (a PrefabDef, a KCSG structure layout, a Real Ruins snapshot or
  a Blueprints mod file) into an rwsim-map-1 map. **Mapping table**
  (`rwsim-blueprint-mapping-1`): the names it maps to vanilla defs or skips,
  for modded structures and for vanilla defs the sim cannot spawn. **Combat
  role**: why a converted map keeps a def (door, turret, trap, explosive,
  power, wall, cover, obstacle); a def without one is decoration and is left
  out. **Walk-in margin**: the open ground the converter pads around a layout
  so a raid can arrive from the edges.
- **Arrival group** (`PawnsArrivalModeWorkerUtility.SplitIntoRandomGroupsNearMapEdge`):
  the one to three bands a walk-in raid enters in, each from its own edge
  cell; the raid's lords follow the groups (`IncidentParmsUtility.SplitIntoGroups`).
- **Raid strategy** (`RaidStrategyDef`): how a raid's lords behave; a scenario
  names ImmediateAttack (`assault_colony`) or StageThenAttack
  (`stage_then_attack`). **Raid seed** (`RaidStrategyWorker.MakeLords`'
  `raidSeed`): the one Rand.Int a raid draws for all its lords, so staging
  groups attack together.
- **Points squad** (sim): a squad given a points budget instead of listed
  pawns; its pawns are a Combat **pawn group** (`PawnGroupMakerUtility.GeneratePawns`):
  one of the faction's pawn group makers, picked by commonality, then pawn
  kind options bought by points (`ChoosePawnGenOptionsByPoints`), each at most
  `MaxPawnCost`.
- **Player's side** (sim): the player faction and the factions friendly to it
  (neither naturalEnemy nor permanently hostile to it); a scenario makes two
  of its factions allies when both are on it and enemies otherwise. A
  **hostile team** (`hostile`) takes its faction off the player's side, as
  the Empire raids once its goodwill is lost.
- **Royal title** (`RoyalTitleDef`, `Pawn_RoyaltyTracker`): a pawn's rank in
  a faction with titles (the Empire's freeholder, novice, acolyte, knight and
  up), drawn by its kind's generation, with the psylink level it gives, the
  minimum quality of its gear and, held **conceited**, the work it refuses.
- **Scenario instance** (sim, `ScenarioInstance`): what `build_scenario`
  reports about the fight it built: each team's faction, **role** (attacker,
  defender or skirmisher, from its hostility to the defending team) and
  **seat** (colonist, ally or raider, from its relation to the player), its
  squads with their lords, pawns, control and VIP values, the objectives, the
  map layout, the raid's arrival, the timeout and the seed. The env fills its
  episode view from it.
- **Squad centre** (sim): the start cell of a squad's pawns nearest to the
  mean of their starts; a side squad's defend point.
- **Env** (sim): the RL interface; a **decision point** is a tick at which a
  policy may change a pawn's action; an **episode** is one fight to its end.
- **Policy** (sim): the per-pawn network under training; **tier**: a strength
  setting that limits reaction time, attention, coordination, execution and
  discipline, never awareness; **unshackled**:
  the opt-in tier above the readable ladder with no limits at all.
- **Full map awareness** (sim): the brain sees every enemy on the revealed
  map with its current state, through walls; whether it may shoot one is a
  separate legality question the action mask answers with the game's rules.
  Actual concealment stays: an enemy its psychological invisibility hides
  from the deciding pawn is not observed at all.
- **Episode view** (sim, `EpisodeView`): the plain description of the fight a
  decision is made in: teams with their role (attacker, defender,
  skirmisher) and **seat** (raider, ally, colonist), participants with their
  **controller** (vanilla, policy, bot), **VIP value**, objective carrier flag
  and **allowed area**, objectives, reward dials and tier.
- **Observation schema** (sim, `ObservationSchema`): the versioned layout of
  an observation: **token families** of fixed-width float rows with hard row
  caps (self, context, verb, teammate, enemy, structure, hazard, cell target,
  candidate, ability, ability cell), each field named with its transform,
  scale and the version that added it; the **token mask** marks valid rows
  and the **action mask** legal actions. **Schema v2** is what an env of the
  vanilla ruleset writes; **v1** is its **projection** (v2 without what v2
  appended to each family and its new families), which a frozen v1 policy
  reads. **Schema v3_ce** (`rwsim-obs-schema-3`) is what an env of the
  Combat Extended ruleset writes: v2 with Combat Extended's fields appended to
  its families, every v2 field at its v2 column (the zero-loss weight surgery
  that warm-starts the CE brain from the vanilla one reads them), four verb
  rows and slots; it projects onto v2. **Schemas v4 and v4_ce**
  (`rwsim-obs-schema-4` and `-5`) are the **opt-in schemas** an env
  observes when its config names them (`observation_schema`): v2 and v3_ce
  with the **healing fields** appended (the carried medicine and its best
  potency, the Medicine skill, the hemogen, fires on the pawn and its
  teammates, the ability rows' `effects_v4` and hemogen cost), the **weapon
  fields** (the weapon order flags, and a weapon's kind, range, damage per
  second and penetration on the ability rows and the ability cells it lies
  on) and the **healing usables** and weapon orders in the ability rows;
  each projects onto the schema it
  extends, its **base**. A schema's **field versions** are the
  `since_version`s it holds (v4: 1, 2 and 4); its version names one layout
  (v4 is 4, v4_ce 5).
- **Usable thing** (sim, `Usable`): what a Use ability uses: a covered
  ability (a psycast, gene ability or equipment ability whose cast the sim
  runs whole, with an effect of the brain's list), a worn pack's verb or a
  carried combat drug, and under Combat Extended the **Reload** of the
  primary gun and a **SwitchAmmo** to another round of its set the pawn
  carries (Command_Reload's options). Each answers its mechanics, its
  legality query and its use entry point; an **ability row** shows one by
  mechanics only (readiness, costs, range, **target mode**, **effect
  families**), never by def name. Schemas v4 and v4_ce's **usable set**
  (`UsableSet::V4`) also covers Coagulate and lists the **drafted orders**
  that have a **subject** among the pawn and its teammate rows: the field
  tend (someone needs tending), beating a burning teammate's fire, carrying
  a downed teammate to a cell (a dual-target row); and the **weapon
  orders** (ai/equip.hpp): a **weapon switch** to each carried weapon (under
  the vanilla ruleset the gear tab's drop and the Equip order, under Combat
  Extended CompInventory.TrySwitchToWeapon), the **pick-up** (the Equip
  order on a weapon on the ground) and under Combat Extended the pick-up
  into the inventory, both aimed at the ability cell a weapon lies on.
- **Ability cell** (sim, `AbilityCell`): a cell a Use ability may target,
  shown as a token so the policy points at it; eleven **ability cell
  generators** (self, enemy, beside enemy, cluster, fire line, beside ally,
  choke, flank, beyond wall, candidate, and schema v4's weapon) propose them
  for the pawn's usables.
- **First target and destination** (sim): a Use ability's target slot (the
  pawn itself, a teammate row, an enemy row or an ability cell row) and, for
  a **dual-target** usable such as Skip, its destination ability cell; the
  mask holds one conservative destination set per row.
- **Down model** (sim, `shots_to_down`): the env's estimate of the hits of an
  attacker's main attack that bring a victim to pain shock, shown both ways
  in teammate and enemy rows (under Combat Extended through the penetration
  share).
- **Candidate cell** (sim): a destination a Move may choose, row 0 the pawn's
  own cell; each comes from one or more **generators** (cover, firing line,
  peek, kite, support, crossfire, breach, retreat, guard, objective, random).
- **Travel flood** (sim, world's `path_cost_flood`): the cheapest path cost
  from the deciding pawn's cell to every cell within a cap, over the path
  finder's step costs; the env reads it as the travel ticks to a cell, and
  only reached cells become candidates.
- **Observation cache** (sim, `ObservationCache`): work the observations and
  bot senses of one world state share, owned by the Env: **sight tables**
  (from a source cell, which cells it sees and the cover each has against it),
  **turret arcs** and, under Combat Extended, each cell's crouch cover, kept
  while the sight version holds, and the
  **per-state partition** (stat values through the **stat memo**, each pawn's
  weapon summary and armor), kept while the tick and the cache's **epoch**
  hold. It never changes a byte of an observation, only the time it takes.
- **Verb slot** (sim): the Attack action's choice of attack: the primary
  weapon's primary verb, or the melee attack. Under Combat Extended (schema
  v3_ce) the slots are the **ways to attack**: the primary gun's aim modes
  (AimedShot, Snapshot, SuppressFire, which the Attack sets on the gun's
  CompFireModes) and melee. An **attack option** is a target row (enemy,
  structure, cell target) paired with a verb slot.
- **Penetration share** (sim, `ce_damage_share`): the env's model of how much
  of a hit's damage Combat Extended's armor lets through, averaged over the
  body parts of the gear tab's armor (ITab_Inventory) by coverage: a sharp
  hit none where a part's armor exceeds its penetration (deflected), else
  TryPenetrateArmor's share; schema v3_ce's penetration fields, and under CE
  the DPS after armor and the down model.
- **Embrasure** (sim, observation): a building that stops movement but not
  the shots over its top: impassable with partial fillage (CE's
  CE_Embrasure, and the ancient barriers and containers); schema v3_ce's
  structure and candidate fields name it.
- **Structure token** (sim): a building row seen from the deciding pawn with
  its **relation** (friendly, hostile, neutral) and category flags (turret,
  door, wall, cover, power or explosive, flammable, high value, path
  blocker), the same buildings for either side. **Path blocker**: the first
  building a sapper meets on the way to the objective
  (PawnPathUtility.FirstBlockingBuilding).
- **Power target** (policy): exposed hostile generation, storage or
  transmission on a net with an active hostile powered turret. The same
  structure and attack slots serve it in all schemas. **v4_power** and
  **v4_ce_power** append its role and the count of active powered defenses.
- **External control** (sim): the env's think tree insert at
  `Humanlike_PostMentalState` (`ExternalController`): a pawn under the policy
  or a bot gets its jobs from **JobGiver_ExternalIntent**, which turns its
  **intent** (Idle, Move to a cell, Attack a target with a verb; ai's
  `PawnIntent`) into the job the game would use. An **intent job** is a job
  that giver issued; a **failed intent** holds as a wait and never retries by
  itself.
- **Control table** (sim): who controls each participant and, from its lord
  duty, whether the brain drives it now and where it may go: assault and hunt
  duties anywhere, Defend inside its circle, a drafted colonist inside its
  **leash**, exit and other duties left to the game.
- **Decision event** (sim): something that concerns a controlled pawn and
  makes it decide once the tier's reaction delay has passed (it arrived, its
  path or intent failed, its burst ended, it was hit, its target fell, an
  enemy came or went, its lord changed toil, an effect started or ended, a
  melee threat or a hazard appeared, it got up); otherwise the **decision
  floor** of 30 ticks. **Turn order**: teammates due on one tick decide in a
  shuffled order, one per team per **round**, each seeing the intents chosen
  before it.
- **Reward event** (sim, `RewardEvent`): a tick-stamped raw record (pawn,
  component, value, subject, tags) the trainer weights and discounts by game
  time; C++ holds no reward weight. **Outcome**: +1 or -1 to every
  participant at the end tick, standing or fallen.
- **Participant states** (sim): **active** (spawned, alive, not downed),
  **leaving** (its lord in an exit or panic flight toil, panicking, or a
  lordless non-player pawn), **fighting** (active and not leaving). A side
  with no fighting pawn is beaten.
- **Episode state** (sim): running, **terminated** (an outcome was decided,
  the timeout included) or **truncated** (the config's rollout length ran out
  first: no outcome, the trainer bootstraps).
- **Scripted anchor**, **bot** (sim): a fixed controller over the intent
  interface: rush, hold, range, focus and the human-meta anchors
  killbox_camper, door_peeker, deathball_focus and stagger_kiter, and
  **Combat Extended's anchors** ce_embrasure_defender and
  ce_suppress_flanker, which play only the Combat Extended ruleset and also
  pick an Attack's aim mode and use Reload, SwitchAmmo, packs and (the
  flanker) abilities. The flanker's **focus** is the enemy its team fires on
  (the most dangerous enemy its bursts down soonest) and its **menace** the
  most dangerous enemy, which its suppressor and smoke thrower answer. A
  bot's **choice** is one action of the env's law: an intent (with an
  Attack's aim mode) or a use. The
  **vanilla anchor** is a team left to the game's AI. A bot **advances** on
  an enemy along its path, **breaches** (attacks the path blocker of the
  structure rows) when no path reaches it, and takes a **firing cell** (a
  candidate cell from which its primary verb hits its target) when it can hit
  nothing where it stands. The kiter's **windows** are the moments a step
  back goes unpunished: the enemy aims at it, cools down or is staggered.
- **Replay** (sim): the `rwsim-replay-4` record of an episode: the map, teams
  and things at the start, then per tick the participants', turrets' and
  shields' state changes (stance timing and target, stun, stagger,
  destination, job target, lord, invisibility, a turret's battery, a shield
  bubble's state and burnout), the **gas records** (the cells whose density
  rose or cleared at once, the thinning ones every 250 ticks), the deaths,
  shots, impacts, melee blows, beam shots, explosions with their **blast**
  cells, fires and their sizes, damage, doors, lord toils, ability uses,
  **flights** (a jump's flyer with its start, landing cell and flight time),
  **timed effects** (a participant's hediff that disappears, with its family
  and ticks left, to its end) and decisions (with the picked **candidate**
  row's generators or the use), then the rewards and outcome. A Combat
  Extended fight adds its **CE state**: each participant's suppression,
  hunkering, crouch, reload, magazine and fire modes, the shots' **kind**
  (projectile, **pellet**, **fragment**) and each building's **embrasure**
  flag. A **replay
  counter** is a recorded value the game lowers each tick (stance ticks,
  stun, stagger, a turret's warmup, cooldown and battery, a shield's
  charging, disarming and burnout, an effect's ticks left), written only
  when it stops counting as its last record says, either counting or
  **held**; **observation log**: the
  `rwsim-obs-1` record of the policy's decisions as it saw them, readable
  under a later schema; **eval report**: the `rwsim-eval-1` summary of many
  episodes, with **mirrored** episodes (the controllers on swapped sides) for
  paired evaluation. **Env config**: `rwsim-env-config-1`, the Env's settings
  as JSON (docs/formats.md).
- **Fight runner** (sim, `rwsim_fight`): runs a scenario's fights over a seed
  range through the Env with a controller per team (the vanilla AI or a
  bot), each to its episode outcome, into an eval report and replays.
  **Paired evaluation** (sim, `rwsim_eval`): controller A against B on a
  two-team scenario, each seed played twice with the controllers swapped
  between the teams, so each plays every seat; per-team win rates score a
  raid's defence and attack separately. **Replay dump** (sim,
  `rwsim_replay_dump`): a replay as text, filtered by ticks and pawns.
- **Speed bench** (sim, `rwsim_bench`, `python3 -m rwsim.bench`): whole-fight
  throughput on one thread as the median over repetitions of the same seeds:
  the **pure simulation** (the vanilla AI through the Simulation alone),
  **Env step** (one step to the outcome with bots or the vanilla AI on both
  sides) and the **policy path** (one step per decision, a seeded random
  legal action, one observation each); ticks, episodes and policy steps per
  second (docs/bench.md).
- **Replay viewer** (sim): `tools/replay`, the page that plays a replay on a
  canvas and the SVG of its ticks. Its **timeline** is the replay compiled
  into **tracks**, per entity the sorted changes of one value (a pawn's
  cell, stance or intent, a thing's presence or hit points, a door, a lord's
  toil, a gas cell's density) and the spans of projectiles, fires, flights
  and timed effects; the state at a tick is the last change at or before it
  on every track. **Badges**: the marks above a pawn for its stun, berserk
  state, buffs, debuffs and invisibility with their time left; a **cast
  mark**: an ability use drawn for 60 ticks at its caster and target, a
  teleport's origin and landing ringed. A Combat Extended fight's **CE
  marks**: the suppression and magazine bars, the reload ring, the aim
  mode's **mode tag** (AIM, SNAP, SUPP), hunker and crouch badges, pellet
  and fragment **streaks** and embrasure slits. **Crossfire**: teammates
  attacking the same enemy, measured by the widest angle between them at the
  enemy. A **moment link** is the page's address with the tick, the selected
  pawn and the view.
- **Episode stats** (sim, `EpisodeStats`): per team the engagement measures
  (shots, first shot, damage between hostile teams, active **pawn ticks**)
  and the tier metrics (decisions, Continue rate, intent changes, measured
  **reaction**: ticks from the event a decision answered to the decision).
- **C ABI** (sim): `librwsim_c`, the Env as a shared library with C calls,
  status codes and caller buffers; **Python package**: `python/rwsim`, the
  ctypes binding with NumPy views over those buffers and **game-time
  discounted returns** (each decision earns its pawn's later events
  discounted by `gamma_per_tick ** (tick - t)`).
- **Parity fixture** (sim): a record captured from the running game through the
  exporter mod that a test replays to compare numbers; **exporter**: that mod
  (not built yet).
- **Stream key** (sim): `{tick, entity, purpose, sub}`, the address of an RNG
  stream (`core/rng.hpp`).
