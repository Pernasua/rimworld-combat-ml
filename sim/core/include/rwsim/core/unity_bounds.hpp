#pragma once

// UnityEngine.Ray and UnityEngine.Bounds, the axis-aligned boxes Combat
// Extended tests its shots against. Arithmetic stays in float as in Unity;
// Bounds.Contains and Bounds.IntersectRay are native code in Unity (AABB
// IsInside and IntersectRayAABB), ported here as that code runs them: the
// inclusive box test, and the slab method over the x, y and z axes in turn
// with 1 / direction (an infinity for an axis the ray runs parallel to).

#include <limits>

#include "rwsim/core/types.hpp"

namespace rwsim {

// UnityEngine.Ray: the direction is normalized on construction.
struct Ray {
  Vector3 origin;
  Vector3 direction;

  Ray() = default;
  Ray(Vector3 origin_, Vector3 direction_) : origin(origin_), direction(direction_.normalized()) {}

  // Ray.GetPoint.
  Vector3 get_point(float distance) const { return origin + direction * distance; }
};

// UnityEngine.Bounds: a centre and half extents.
struct Bounds {
  Vector3 center;
  Vector3 extents;

  constexpr Bounds() = default;
  // new Bounds(center, size): extents = size * 0.5.
  constexpr Bounds(Vector3 center_, Vector3 size) : center(center_), extents(size * 0.5f) {}

  constexpr Vector3 size() const { return extents * 2.0f; }
  constexpr Vector3 min() const { return center - extents; }
  constexpr Vector3 max() const { return center + extents; }

  // Bounds.Contains (AABB::IsInside): inside or on the faces.
  constexpr bool contains(Vector3 point) const {
    if (point.x < center.x - extents.x) return false;
    if (point.x > center.x + extents.x) return false;
    if (point.y < center.y - extents.y) return false;
    if (point.y > center.y + extents.y) return false;
    if (point.z < center.z - extents.z) return false;
    if (point.z > center.z + extents.z) return false;
    return true;
  }

  // Bounds.IntersectRay(ray, out distance) (IntersectRayAABB): distance is
  // the entry along the ray's unit direction, negative when the ray starts
  // inside the box.
  bool intersect_ray(const Ray& ray, float& distance) const {
    float t_min = -std::numeric_limits<float>::infinity();
    float t_max = std::numeric_limits<float>::infinity();
    const Vector3 p = center - ray.origin;
    const float ps[3] = {p.x, p.y, p.z};
    const float es[3] = {extents.x, extents.y, extents.z};
    const float ds[3] = {ray.direction.x, ray.direction.y, ray.direction.z};
    for (int i = 0; i < 3; ++i) {
      const float f = 1.0f / ds[i];
      const float t0 = (ps[i] + es[i]) * f;
      const float t1 = (ps[i] - es[i]) * f;
      if (t0 < t1) {
        if (t0 > t_min) t_min = t0;
        if (t1 < t_max) t_max = t1;
      } else {
        if (t1 > t_min) t_min = t1;
        if (t0 < t_max) t_max = t0;
      }
      if (t_min > t_max) return false;
      if (t_max < 0.0f) return false;
    }
    distance = t_min;
    return true;
  }
};

}  // namespace rwsim
