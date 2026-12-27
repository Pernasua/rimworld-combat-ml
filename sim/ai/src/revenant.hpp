#pragma once

#include "rwsim/ai/job_driver.hpp"

namespace rwsim {

// Four native jobs share the revenant's target and visibility transitions.
class JobDriver_Revenant final : public JobDriver {
 public:
  using JobDriver::JobDriver;
  bool try_make_pre_toil_reservations(bool) override { return true; }
  bool is_continuation(const Job& other) const override;
  void notify_pather_failed() override;

 protected:
  std::vector<std::unique_ptr<Toil>> make_new_toils() override;

 private:
  void search(int delta);
  void check_escape(int delta);
  void track_target(int delta);
  void hypnotize();
  void retarget();
  Pawn* victim_ = nullptr;
  int hypnosis_end_tick_ = 0;
};

}  // namespace rwsim
