#pragma once

// Combat Extended's fire (CE 1.6.7.4.0): CombatExtended.IncendiaryFuel, the
// filth CE's incendiaries and chemfuel leave, which sets the things on its
// cell alight and keeps a fire going there (with FilthMaker.TryMakeFilth for
// it), HediffComp_Prometheum's burning, and the Harmony_Fire_* and
// Harmony_FireUtility_* patches of the vanilla fire (combat/fire.hpp), which
// dispatch here under the Combat Extended ruleset and read the Fire def's
// FireSpreadExtension and the map's CE WeatherTracker (world/ce_weather.hpp).

#include "rwsim/core/rng.hpp"
#include "rwsim/core/types.hpp"
#include "rwsim/world/thing.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim::combat::ce {

// FilthMaker.TryMakeFilth(c, map, def, count) for an IncendiaryFuel def: per
// count, a puddle already on the cell thickens (its thickness stays at the
// def's maxThickness), else, on a cell walkable by any pawn and not exposed
// to vacuum whose terrain takes the filth (FilthMaker.CanMakeFilth: the
// terrain's FilthMultiplier roll unless ignoreFilthMultiplierStat, the
// filthAcceptanceMask), a new one is spawned (Filth.SpawnSetup: growTick, the
// disappearsInDays draw; IncendiaryFuel.SpawnSetup). True when a puddle was
// made or thickened. Throws for a cell where the game would spread the
// puddle to a random neighbour (not walkable, or a puddle that cannot
// thicken): no caller reaches it.
bool try_make_filth(World& world, const ThingDef& filth, Cell cell, int count, Rand& rand);

// IncendiaryFuel.TickInterval: Filth_FireFoam on the cell (the sim makes no
// other filth) or water puts the puddle out (destroyed); otherwise it starts
// a fire of 1.75 on its cell (FireUtility.TryStartFireIn, which a fire there
// refuses).
void incendiary_fuel_tick_interval(World& world, Thing& fuel);

// Harmony_Fire_SpreadInterval: FireSpread.values.baseSpreadTicks less the
// fire's size times fireSizeMultiplier, over max(1, sqrt(the wind strength at
// the fire times windSpeedMultiplier)), at least minSpreadTicks.
float spread_interval(const World& world, const Fire& fire);

// Harmony_Fire_DoFireDamage: Fire.DoFireDamage's amount, RoundRandom of the
// size's rate times 300 (CE's, for the game's 150) and at least 1; for a pawn
// the int amount then passes as a ref float through ApplySizeMult (amount *=
// BodySize), so its bits are read as a float, multiplied in float and stored
// back as the int's bits (a round to the nearest integer of the amount times
// the body size while it stays below 2^23, which it does).
int fire_damage_amount(const Fire& fire, const Thing& target, Rand& rand);

// Harmony_Fire_TrySpread: Fire.TrySpread with the neighbour chance
// 1 - spreadFarBaseChance * max(1, sqrt(wind strength) * windSpeedMultiplier)
// (for the game's 0.8) and each target cell the wind direction turned by a
// random angle within half the wide or narrow wind curve's spread (and, far,
// scaled by Rand.Range(1, max(2, wind strength * windSpeedMultiplier))),
// truncated to a cell offset (for the game's ManualRadialPattern picks).
void try_spread(World& world, Fire& fire, Rand& rand);

// Harmony_Fire_DoComplexCalcs: the growth of Fire.DoComplexCalcs per
// flammability, baseGrowthPerTick * (1 + sqrt(wind strength) *
// windSpeedMultiplier) for the game's 0.00055.
float growth_per_tick(const World& world, const Fire& fire);
// Harmony_Fire_DoComplexCalcs.Postfix: a spawned fire on a pawn shrinks by the
// pawn's flammability (150 ticks of 0.00055 a point) and grows by 0.00055 *
// 1.5 times the outside parts' coverage-weighted combustibility (the first
// worn apparel covering a part: (its Flammability - 0.1) / 0.5; 1 bare); below
// Fire.MinFireSize it goes out.
void complex_calcs_postfix(World& world, Fire& fire);

// Harmony_FireUtility_TryStartFireIn.Postfix: after a fire started on the
// cell, the first pawn there catches fire (FireUtility.TryAttachFire of the
// same size) on a chance of half its Flammability, drawn on the new fire's
// kFire stream.
void try_start_fire_in_postfix(World& world, Cell cell, float fire_size, Fire& fire);

// HediffComp_Prometheum's burning (the prometheum_burn hook): a fire of half
// the severity attached to the pawn, or the one it carries grown by as much
// (to 1.75 at most); then a mechanoid takes Flame_Secondary of
// 2 * BodySize * severity on a random inside part (GenCollection.RandomElement
// on its kDamageApplication stream), no instigator, angle drawn.
void prometheum_burn(World& world, Pawn& pawn, float severity);

}  // namespace rwsim::combat::ce
