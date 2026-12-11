#pragma once

// CompCanBeDormant and CompInitiatable state that affects automatic attack
// targetability.

namespace rwsim {

class World;
struct Thing;

// CompCanBeDormant.Awake and CompInitiatable.Initiated.
bool comp_can_be_dormant_awake(const World& world, const Thing& thing);
bool comp_initiatable_initiated(const World& world, const Thing& thing);

// CompCanBeDormant.WakeUp and ToSleep state changes. Delayed signals and their
// effects are not modeled.
void wake_up_dormant_thing(const World& world, Thing& thing);
void put_dormant_thing_to_sleep(Thing& thing);

}  // namespace rwsim
