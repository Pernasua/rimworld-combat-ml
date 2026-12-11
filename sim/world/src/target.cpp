#include "rwsim/world/target.hpp"

#include "rwsim/world/thing.hpp"

namespace rwsim {

Cell LocalTarget::cell_of() const { return thing != nullptr ? thing->position_held() : cell; }

}  // namespace rwsim
