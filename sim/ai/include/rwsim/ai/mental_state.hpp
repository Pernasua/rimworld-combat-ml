#pragma once

// Verse.AI.MentalStateHandler and Verse.AI.MentalState with the classes the
// sim models, MentalState_PanicFlee, MentalState_Berserk and
// MentalState_WanderConfused, through a registry keyed by
// MentalStateDef::state_class. The record lives in
// MindState::mental_state; world's GenHostility reads its class for
// ForceHostileTo. Mood-driven breaks (MentalBreaker), mental fits and
// inspirations are deferred, so a mental state starts from damage (the
// individual flee rule), from a hediff stage's mental state giver (the game
// listener's hediff_mental_state) or from try_start_mental_state, which
// scenario and env may call.

#include <string_view>

#include "rwsim/world/damage_info.hpp"
#include "rwsim/world/target.hpp"

namespace rwsim {

class World;
struct AiContext;
struct Pawn;
struct MentalStateDef;

// The arguments of MentalStateHandler.TryStartMentalState after the def and
// the reason text, with the C# defaults.
struct MentalStateStart {
  bool forced = false;
  bool force_wake = false;
  bool caused_by_mood = false;
  Pawn* other_pawn = nullptr;
  bool transition_silently = false;
  bool caused_by_damage = false;
  bool caused_by_psycast = false;
};

// MentalStateHandler.TryStartMentalState. Throws std::invalid_argument for a
// state class or worker class the sim does not model.
bool try_start_mental_state(World& world, AiContext& ctx, Pawn& pawn, const MentalStateDef& def,
                            const MentalStateStart& start = {});
// MentalState.RecoverFromState for the pawn's current state.
void recover_from_mental_state(World& world, AiContext& ctx, Pawn& pawn);
// MentalStateHandler.ClearMentalStateDirect and Reset.
void clear_mental_state_direct(World& world, Pawn& pawn);
// MentalStateHandler.MentalStateHandlerTickInterval.
void mental_state_handler_tick_interval(World& world, AiContext& ctx, Pawn& pawn, int delta);
// MentalStateHandler.Notify_DamageTaken: the individual flee rule.
void mental_state_notify_damage_taken(World& world, AiContext& ctx, Pawn& pawn, const DamageInfo& dinfo);
// MentalState.Notify_AttackedTarget for the pawn's current state.
void mental_state_notify_attacked_target(World& world, AiContext& ctx, Pawn& pawn, LocalTarget target);
// MentalStateWorker.StateCanOccur.
bool mental_state_can_occur(const World& world, const Pawn& pawn, const MentalStateDef& def);
// Whether the registry models the state class.
bool mental_state_class_registered(std::string_view state_class);

}  // namespace rwsim
