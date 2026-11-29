// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop

#include "vrknob/lock.h"

#include <algorithm>

namespace vrknob {

void LockStateMachine::lock(double now, int control, int part) {
    control_ = control;
    gazed_part_ = part;
    last_input_ = now;
    push_held_ = false;
}

bool LockStateMachine::enabled() const {
    return kind_ == LockKind::Controller ? settings_->xr_pointers : settings_->enabled;
}

double LockStateMachine::timeout() const {
    return kind_ == LockKind::Controller ? settings_->xr_lock_timeout_s : settings_->lock_timeout_s;
}

void LockStateMachine::hold_open(double now, bool open) {
    if (hold_open_ && !open) last_input_ = now;
    hold_open_ = open;
}

bool LockStateMachine::push_to_lock() const {
    return kind_ == LockKind::Gaze && settings_->mode == TargetingMode::PushToLock;
}

int LockStateMachine::input(double now, int focus, int focus_part, bool holding) {
    if (!enabled()) return -1;
    const bool push_to_lock = this->push_to_lock();
    if (push_to_lock && holding) {
        // Targeting is running: the input goes to what the user looks at right now.
        if (focus < 0) return -1;
        if (focus != control_) lock(now, focus, focus_part);
    } else if (control_ < 0) {
        if (push_to_lock || focus < 0) return -1;
        lock(now, focus, focus_part);
    }
    last_input_ = now;
    return control_;
}

void LockStateMachine::push_held(double now, bool held) {
    if (control_ < 0) return;
    push_held_ = held;
    last_input_ = now;
}

void LockStateMachine::hold_pressed() { unlock(); }

bool LockStateMachine::hold_released(double now, int focus, int focus_part) {
    if (!enabled() || !push_to_lock() || focus < 0) return false;
    if (control_ != focus) lock(now, focus, focus_part);
    last_input_ = now;
    return true;
}

bool LockStateMachine::tick(double now) {
    if (control_ < 0) return false;
    if (enabled() && (push_held_ || hold_open_)) return false;
    if (!enabled() || now - last_input_ >= timeout()) {
        unlock();
        return true;
    }
    return false;
}

void LockStateMachine::unlock() {
    control_ = -1;
    gazed_part_ = -1;
    push_held_ = false;
}

double LockStateMachine::remaining(double now) const {
    if (control_ < 0) return 0;
    if (push_held_ || hold_open_) return timeout();
    return std::max(0.0, timeout() - (now - last_input_));
}

} // namespace vrknob
