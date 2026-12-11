#pragma once

// RimWorld's VacuumComponent, installed only on maps whose biome is vacuum.
// Room membership is cached after topology changes. Stable ticks exchange
// air between rooms at the game's 250-tick cadence.

#include <cstdint>
#include <vector>

#include "rwsim/core/types.hpp"

namespace rwsim {

class Fnv1a64;
class Map;
struct Building;
struct Pawn;

class VacuumGrid {
 public:
  explicit VacuumGrid(Map& map) : map_(&map) {}

  void refresh();
  void tick();
  void push_oxygen(const Building& pump);
  float at(Cell cell) const;
  void hash_into(Fnv1a64& hash) const;

 private:
  struct RoomAir {
    int cells = 0;
    float vacuum = 0.0f;
    bool exposed = false;
    bool doorway = false;
  };

  struct Passage {
    const Building* building;
    int doorway;
    std::vector<int> neighbors;
  };

  void rebuild();
  void update_doorways();

  Map* map_;
  std::vector<int> cells_;
  std::vector<RoomAir> rooms_;
  std::vector<Passage> passages_;
  std::vector<std::vector<int>> adjacent_;
  std::vector<float> previous_;
  std::vector<std::uint8_t> vents_to_space_;
  std::vector<int> frontier_;
  std::uint64_t roof_version_ = 0;
  std::uint64_t terrain_version_ = 0;
  std::uint64_t edifice_version_ = 0;
};

inline constexpr float kVacuumExposureThreshold = 0.5f;

// Observations and exposure use the same resistance stat.
bool vacuum_immune_race(const Pawn& pawn);
float vacuum_resistance(const Pawn& pawn);
bool harmed_by_vacuum(const Pawn& pawn);
bool concerned_by_vacuum(const Pawn& pawn);
float vacuum_at(const Map& map, Cell cell);

}  // namespace rwsim
