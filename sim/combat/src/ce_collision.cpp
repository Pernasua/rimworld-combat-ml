#include "rwsim/combat/ce_collision.hpp"

#include <stdexcept>
#include <string>
#include <utility>

#include "rwsim/combat/projectile.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/ce_defs.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/job_defs.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/world/gen_grid.hpp"
#include "rwsim/world/map.hpp"

namespace rwsim::combat::ce {

namespace {

// FloatRange.Span: TrueMax - TrueMin.
float true_span(FloatRange range) { return mathf::max(range.min, range.max) - mathf::min(range.min, range.max); }

bool is_open_door(const Thing& thing) {
  const Building* building = as_building(thing);
  return building != nullptr && building->door.has_value() && building->door->open;
}

}  // namespace

BodyPartHeight CollisionVertical::collision_body_height(float projectile_height) const {
  if (projectile_height < bottom_height()) return BodyPartHeight::Bottom;
  if (projectile_height < middle_height()) return BodyPartHeight::Middle;
  return BodyPartHeight::Top;
}

bool is_plant(const Thing& thing) { return thing.def->category == ThingCategory::Plant; }

Vector2 collision_body_factors(const World& world, const Pawn& pawn) {
  // Patches.GetCollisionBodyFactors answers only for compatibility modules.
  const auto* extension = pawn.def->mod_extension<RacePropertiesExtensionCE>();
  const RacePropertiesExtensionCE defaults;
  const RacePropertiesExtensionCE& props = extension != nullptr ? *extension : defaults;
  Vector2 factors;
  if (!props.override_factors) {
    // BoundsInjector.ForPawn with Settings.variedHumanHeight off: (0.5, 1)
    // for a humanlike. For any other pawn the game measures the opaque part
    // of its life stage's body texture (BoundMap) scaled by the graphic's
    // drawSize; the sim has no textures, so it takes the rule ForPawn keeps
    // as its "old system", the body size both ways (docs/ARCHITECTURE.md,
    // Combat Extended shooting, Approximations).
    if (race_props(pawn).humanlike()) {
      factors = Vector2(0.5f, 1.0f);
    } else {
      const float size = body_size(pawn);
      factors = Vector2(size, size);
    }
    factors.x *= props.hori_scale;
    factors.y *= props.vert_scale;
  } else {
    factors = Vector2(props.hori_scale, props.vert_scale);
  }
  if (health::posture(pawn) != PawnPosture::Standing || pawn.downed()) {
    // CE_BodyShapeDefOf.Invalid when the race names none (the game logs an error).
    const BodyShapeDef& shape =
        props.body_shape != nullptr ? *props.body_shape : world.pack().get<BodyShapeDef>("Invalid");
    factors.x *= shape.width_laying / shape.width;
    factors.y *= shape.height_laying / shape.height;
    if (pawn.downed()) factors.y *= shape.height_laying;
  }
  return factors;
}

float collision_width(const World& world, const Thing& thing) {
  if (const Pawn* pawn = as_pawn(thing)) return collision_body_factors(world, *pawn).x;
  return 1.0f;
}

float highest_partial_cover_around(const World& world, const Map& map, Cell cell) {
  float highest = 0.0f;
  for (const Cell offset : gen_adj::kAdjacentCells) {
    const Cell c = cell + offset;
    if (!c.in_bounds(map.size())) continue;
    const Thing* cover = gen_grid::get_cover(c, map);
    if (cover != nullptr && cover->def->fillage() == FillCategory::Partial && !is_plant(*cover)) {
      highest = mathf::max(highest, collision_vertical(world, cover).max());
    }
  }
  return highest;
}

namespace {

// The tail of CollisionVertical.CalculateHeightRange: the thing's own height
// (fill) standing on the cover of its cell when it is on the map (a sandbag's
// top), and its shot height that far below the top.
CollisionVertical stacked_height_range(const World& world, const Thing& thing, const Map* map, Cell cell, float fill,
                                       float shot_height_offset, float height_adjust = 0.0f) {
  float edifice_height = 0.0f;
  if (map != nullptr) {
    const Thing* edifice = gen_grid::get_cover(cell, *map);
    // Thing.GetHashCode is the thing id.
    if (edifice != nullptr && edifice->id != thing.id && !is_plant(*edifice)) {
      edifice_height = collision_vertical(world, edifice).height_range.max;
    }
  }
  CollisionVertical result;
  result.height_range = FloatRange(mathf::min(edifice_height, edifice_height + fill) + height_adjust,
                                   mathf::max(edifice_height, edifice_height + fill) + height_adjust);
  result.shot_height = result.height_range.max - shot_height_offset;
  return result;
}

}  // namespace

CollisionVertical collision_vertical(const World& world, const Thing* thing) {
  CollisionVertical result;
  if (thing == nullptr) return result;
  // `thing as Plant`: the Plant class family, as tall as
  // BoundsInjector.ForPlant: visualSizeRange.LerpThroughRange(Growth) times
  // the opaque share of the height of its texture (BoundMap). The sim keeps no
  // growth, so Growth is Plant.growthInt's initializer 0.15, and has no
  // textures, so the share is the whole height (docs/ARCHITECTURE.md, Combat
  // Extended shooting, Approximations).
  if (thing->kind == ThingKind::Plant) {
    if (!thing->def->plant.has_value()) {
      throw std::logic_error(describe(*thing) + " is a Plant without PlantProperties");
    }
    constexpr float kPlantGrowth = 0.15f;
    const FloatRange size = thing->def->plant->visual_size_range;
    result.height_range = FloatRange(0.0f, mathf::lerp(size.min, size.max, kPlantGrowth));
    return result;
  }
  if (as_building(*thing) != nullptr) {
    // Patches.IsSubmerged answers only for compatibility modules.
    if (is_open_door(*thing)) return result;
    if (thing->def->fillage() == FillCategory::Full) {
      result.height_range = FloatRange(0.0f, kWallCollisionHeight);
      result.shot_height = kWallCollisionHeight;
      return result;
    }
    const float fill_percent = thing->def->fill_percent;
    result.height_range = FloatRange(mathf::min(0.0f, fill_percent), mathf::max(0.0f, fill_percent));
    result.shot_height = fill_percent;
    return result;
  }
  if (thing->projectile_ce.has_value()) {
    // ProjectileCE.Height: ExactPosition.y.
    const float height = thing->projectile_ce->exact_position.y;
    result.height_range = FloatRange(height, height);
    result.shot_height = height;
    return result;
  }
  if (const Pawn* pawn = as_pawn(*thing)) {
    return pawn_collision_vertical(world, *pawn, pawn->spawned ? pawn->map : nullptr, pawn->position,
                                   is_crouching(world, *pawn));
  }
  return stacked_height_range(world, *thing, thing->spawned ? thing->map : nullptr, thing->position,
                              thing->def->fill_percent, 0.0f);
}

CollisionVertical pawn_collision_vertical(const World& world, const Pawn& pawn, const Map* map, Cell cell,
                                          bool crouching) {
  float collision_height = collision_body_factors(world, pawn).y;
  const float shot_height_offset = collision_height * (1.0f - kBodyRegionMiddleHeight);
  // Pawn.Flying (Pawn_FlightTracker) shifts the pawn's vertical bounds up by 1m.
  const float height_adjust = pawn.flight.airborne() ? 1.0f : 0.0f;
  if (crouching) {
    // The minimum height a crouch goes down to, raised to the highest
    // partial cover around the pawn that is not a plant, offset by flight height.
    const float crouch_height = mathf::max(kBodyRegionBottomHeight * collision_height,
                                           highest_partial_cover_around(world, *pawn.map, cell) - height_adjust);
    // Low enough to stay behind the cover, high enough to shoot over it,
    // never above the body.
    collision_height = mathf::min(collision_height, crouch_height + 0.01f + shot_height_offset);
  }
  return stacked_height_range(world, pawn, map, cell, collision_height, shot_height_offset, height_adjust);
}

Bounds bounds_for(const World& world, const Thing* thing) {
  if (thing == nullptr) return Bounds();
  const CollisionVertical height = collision_vertical(world, thing);
  Vector3 position = draw_pos(world, *thing);
  position.y = height.max() - true_span(height.height_range) / 2.0f;
  float length = 0.0f;
  float width = 0.0f;
  if (as_building(*thing) != nullptr) {
    // Thing.RotatedSize.
    IntVec2 size = thing->def->size;
    if (thing->rotation.is_horizontal()) std::swap(size.x, size.z);
    length = static_cast<float>(size.x);
    width = static_cast<float>(size.z);
  } else {
    width = collision_width(world, *thing);
    length = width;
  }
  return Bounds(position, Vector3(length, true_span(height.height_range), width));
}

Bounds bounds_for_roof(Cell cell, const RoofDef* roof) {
  if (roof == nullptr) return Bounds();
  float height = kWallCollisionHeight;
  if (roof->is_natural) height *= kNaturalRoofThicknessMultiplier;
  if (roof->is_thick_roof) height *= kThickRoofThicknessMultiplier;
  height = mathf::max(0.1f, height - kWallCollisionHeight);
  Vector3 center = cell.to_vector3_shifted();
  center.y = kWallCollisionHeight + height / 2.0f;
  return Bounds(center, Vector3(1.0f, height, 1.0f));
}

}  // namespace rwsim::combat::ce
