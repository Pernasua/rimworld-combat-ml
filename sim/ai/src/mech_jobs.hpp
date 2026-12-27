#pragma once

#include "rwsim/ai/job_driver.hpp"

namespace rwsim {

class JobDriver_ReleaseMechs final : public JobDriver {
 public:
  using JobDriver::JobDriver;
  bool try_make_pre_toil_reservations(bool) override { return true; }

 protected:
  std::vector<std::unique_ptr<Toil>> make_new_toils() override;
};

class JobDriver_CastAbilityGoTo final : public JobDriver {
 public:
  using JobDriver::JobDriver;
  bool try_make_pre_toil_reservations(bool) override { return true; }

 protected:
  std::vector<std::unique_ptr<Toil>> make_new_toils() override;
};

}  // namespace rwsim
