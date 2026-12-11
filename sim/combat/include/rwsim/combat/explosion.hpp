#pragma once

// Verse.GenExplosion, Verse.Explosion and the explosion members of
// Verse.DamageWorker (with DamageWorker_Flame's override). An explosion is a
// spawned world Explosion (world/thing.hpp) whose ExplosionState combat owns:
// DoExplosion spawns it and lists its cells, and Explosion.Tick affects each
// cell on its affect tick, nearest first, then destroys the explosion.

#include <optional>
#include <vector>

#include "rwsim/combat/combat_state.hpp"
#include "rwsim/core/ranges.hpp"
#include "rwsim/core/rng.hpp"
#include "rwsim/core/types.hpp"
#include "rwsim/world/thing.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim {
struct Faction;
}

namespace rwsim::combat {

// The arguments of GenExplosion.DoExplosion after the map (the world's one),
// with the C# defaults. Sounds, screen shake and visual effects are left out
// with visuals (docs/ARCHITECTURE.md, Deferred (combat)).
struct ExplosionParams {
  Cell center;
  float radius = 0.0f;
  const DamageDef* dam_type = nullptr;
  Thing* instigator = nullptr;
  // Below 0: the damage def's defaultDamage, and its defaultArmorPenetration.
  int dam_amount = -1;
  // Below 0: 0.015 per point of damage.
  float armor_penetration = -1.0f;
  const ThingDef* weapon = nullptr;
  const ThingDef* projectile = nullptr;
  Thing* intended_target = nullptr;
  const ThingDef* post_explosion_spawn_thing_def = nullptr;
  float post_explosion_spawn_chance = 0.0f;
  int post_explosion_spawn_thing_count = 1;
  // The gas each affected cell within the gas radius (the override, else the
  // explosion's) receives, postExplosionGasAmount at a time.
  std::optional<GasType> post_explosion_gas_type;
  std::optional<float> post_explosion_gas_radius_override;
  int post_explosion_gas_amount = 255;
  bool apply_damage_to_explosion_cells_neighbors = false;
  const ThingDef* pre_explosion_spawn_thing_def = nullptr;
  float pre_explosion_spawn_chance = 0.0f;
  int pre_explosion_spawn_thing_count = 1;
  float chance_to_start_fire = 0.0f;
  bool damage_falloff = false;
  // The flight direction (Vector3Utility.AngleToFlat of origin to
  // destination) that picks the cells the blast must see from a centre that
  // cannot be seen over (GenExplosion.CalculateNeededLOSToCells).
  std::optional<float> direction;
  std::vector<Thing*> ignored_things;
  std::optional<FloatRange> affected_angle;
  float propagation_speed = 1.0f;
  float exclude_radius = 0.0f;
  const ThingDef* post_explosion_spawn_thing_def_water = nullptr;
  const SimpleCurve* flammability_chance_curve = nullptr;
  std::vector<Cell> override_cells;
  const ThingDef* post_explosion_spawn_single_thing_def = nullptr;
  const ThingDef* pre_explosion_spawn_single_thing_def = nullptr;
};

// GenExplosion.DoExplosion: the damage defaults, an Explosion spawned at the
// centre with the arguments copied in, then Explosion.StartExplosion (its
// cells, the cell order, Pawn.Notify_Explosion through the
// explosion_notified hook and the pre explosion single thing). The explosion
// is in the tick list from the next tick on; explosion_tick affects its cells.
// Throws std::logic_error for a damage worker whose explosion rules are not
// ported (DamageWorker_Vaporize, DamageWorker_MiningBomb's terrain).
Explosion& do_explosion(World& world, const ExplosionParams& params);

// DamageWorker.ExplosionCellsToHit: the radial cells within the radius that
// the centre sees (first cell skipped), filtered by the affected angle and the
// two cells the blast must see from, then the impassable edifices next to a
// walkable open cell (not a full, closed edifice) within the radius, each once.
std::vector<Cell> explosion_cells_to_hit(const World& world, Cell center, float radius,
                                         std::optional<Cell> need_los_to_cell1 = std::nullopt,
                                         std::optional<Cell> need_los_to_cell2 = std::nullopt,
                                         std::optional<FloatRange> affected_angle = std::nullopt);

// Explosion.GetCellAffectTick: startTick plus 1.5 ticks per cell of distance
// over the propagation speed, truncated.
int cell_affect_tick(const Explosion& explosion, Cell cell);
// Explosion.GetDamageAmountAt (with damage falloff: RoundRandom of the amount
// lerped toward a fifth at the radius, at least 1, one draw) and
// GetArmorPenetrationAt.
int damage_amount_at(const Explosion& explosion, Cell cell, Rand& rand);
float armor_penetration_at(const Explosion& explosion, Cell cell);

// Explosion.Tick: affects, from the back of cellsToAffect, every cell whose
// affect tick has come (Explosion.AffectCell), then destroys the explosion
// once no cell is left. Its draws use the explosion's kExplosion stream.
void explosion_tick(World& world, Explosion& explosion);

// GenExplosion.NotifyNearbyPawnsOfDangerousExplosive: the instigator pawn,
// then each pawn on the cells within 4.5 of the exploder, hears of it
// (dangerous_exploder_about_to_explode) when it is humanlike, of
// only_faction (any faction when null) and the damage is external violence
// for it; a nearby pawn other than the instigator must also be in no room or
// a one-cell room (a doorway), or share a room with the exploder (any room
// around the rect of an impassable one) and see it (GenSight.LineOfSightToThing,
// first cell skipped).
void notify_nearby_pawns_of_dangerous_explosive(World& world, Thing& exploder, const DamageDef& damage,
                                                const Faction* only_faction = nullptr, Thing* instigator = nullptr);

}  // namespace rwsim::combat
