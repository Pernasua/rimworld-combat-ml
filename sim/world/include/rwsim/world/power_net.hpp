#pragma once

#include <span>
#include <vector>

namespace rwsim {

struct Building;
class Map;
struct ThingDef;

enum class PowerRole { None, Producer, Battery, Transmitter, Consumer };

PowerRole power_role(const ThingDef& def);
bool is_exposed_power_target(const ThingDef& def);
bool is_untargetable_power_infrastructure(const ThingDef& def);

// The current map topology. Views of a net last until the next topology update.
class PowerNet {
 public:
  std::span<Building* const> consumers() const { return consumers_; }

 private:
  friend class PowerGrid;
  bool has_power_source_ = false;
  std::vector<Building*> transmitters_;
  std::vector<Building*> traders_;
  std::vector<Building*> batteries_;
  std::vector<Building*> consumers_;
};

class PowerGrid {
 public:
  explicit PowerGrid(Map& map) : map_(map) {}

  const PowerNet* net_for(const Building& building) const;
  void building_spawned(Building& building);
  void building_despawned(Building& building);
  void topology_changed() {
    dirty_ = true;
    transmitters_changed_ = true;
  }

  void update_connections();
  // Powers on validly connected items at map start on nets that can supply them
  // (skipping buildings listed in explicit_off). Rebuilds connections first.
  void energize_connected(std::span<const Building* const> explicit_off = {});
  void tick();

 private:
  Map& map_;
  bool dirty_ = false;
  bool transmitters_changed_ = false;
  std::vector<Building*> buildings_;
  std::vector<PowerNet> nets_;
  std::vector<Building*> candidate_traders_;
  std::vector<Building*> available_batteries_;

  Building* first_connecting_transmitter(const Building& connector, bool require_power_source = false) const;
  Building* closest_transmitter(const Building& connector, bool require_power_source = false) const;
  void tick_net(PowerNet& net);
};

void set_power_switch(Building& building, bool on);
void set_power_breakdown(Building& building, bool broken);
void tick_power_building(Building& building);

}  // namespace rwsim
