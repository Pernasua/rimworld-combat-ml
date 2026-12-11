#include "rwsim/world/thing.hpp"

#include "rwsim/data/thing_defs.hpp"

namespace rwsim {

std::string describe(const Thing& thing) {
  return "thing " + std::to_string(thing.id) + " (" + (thing.def != nullptr ? thing.def->def_name : "no def") + ")";
}

}  // namespace rwsim
