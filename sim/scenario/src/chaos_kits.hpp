#pragma once

namespace rwsim {
class World;
struct Pawn;
namespace scenario {
struct ScenarioSpec;

void populate_chaos_kits(World& world, ScenarioSpec& spec);
void apply_chaos_training(World& world, Pawn& pawn, int slot, bool melee);
}  // namespace scenario
}  // namespace rwsim
