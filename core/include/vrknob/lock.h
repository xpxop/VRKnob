// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop

#pragma once
// Lock state machine: decides which control receives encoder input. Time is passed in (seconds,
// any monotonic clock) so the logic is testable.
//
// Always-on mode:
//   IDLE   - the gaze focus is highlighted; the first input locks the focused control and is
//            passed through to it.
//   LOCKED - every input goes to the locked control (gaze ignored) and restarts the timeout;
//            the lock ends `lock_timeout_s` after the last input. A held push never times out.
// Push-to-lock mode:
//   holding vrknob/hold drops any lock and targets with the gaze; releasing locks the focused
//   control. Input while holding locks the focus at once. Input without a lock is ignored.
// VR controller pointers (LockKind::Controller) always work like always-on mode and follow
// `xr_pointers` instead of `enabled` / `mode` (pointing with a laser is deliberate), with their own
// timeout `xr_lock_timeout_s`. hold_open() suspends the timeout (the grip is held).

#include "vrknob/settings.h"

namespace vrknob {

enum class LockKind { Gaze, Controller };

class LockStateMachine {
public:
    explicit LockStateMachine(const Settings& settings, LockKind kind = LockKind::Gaze)
        : settings_(&settings), kind_(kind) {}

    /// An input arrives. `focus`/`focus_part` = current gaze result (-1 = nothing) and
    /// `holding` = vrknob/hold is down. Returns the control that receives the input, or -1.
    int input(double now, int focus, int focus_part, bool holding);
    /// A push input started/ended on the locked control (keeps the lock alive while held).
    void push_held(double now, bool held);
    /// While open, the lock doesn't time out (a controller's grip is held). Closing restarts the timeout.
    void hold_open(double now, bool open);
    [[nodiscard]] bool held_open() const { return hold_open_; }
    /// vrknob/hold pressed (push-to-lock mode): drop the lock, start targeting.
    void hold_pressed();
    /// vrknob/hold released (push-to-lock mode): lock the focused control, if any.
    /// Returns true if a lock was taken.
    bool hold_released(double now, int focus, int focus_part);
    /// Advances time; returns true if the lock just timed out.
    bool tick(double now);
    void unlock();

    [[nodiscard]] bool locked() const { return control_ >= 0; }
    [[nodiscard]] int control() const { return control_; }
    /// Part the gaze hit when the lock was taken (-1 for cone picks).
    [[nodiscard]] int gazed_part() const { return gazed_part_; }
    [[nodiscard]] double remaining(double now) const;

private:
    void lock(double now, int control, int part);
    [[nodiscard]] bool enabled() const;
    [[nodiscard]] bool push_to_lock() const;
    [[nodiscard]] double timeout() const;

    const Settings* settings_;
    LockKind kind_;
    int control_ = -1;
    int gazed_part_ = -1;
    double last_input_ = 0;
    bool push_held_ = false;
    bool hold_open_ = false;
};

} // namespace vrknob
