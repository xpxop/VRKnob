// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop

#pragma once
// One targeting source of the controller: the gaze or a VR controller. Each has its own focus, lock,
// inputs and overlays, so both hands and the gaze can work on different controls at the same time.

#include "vrknob/axis.h"
#include "vrknob/encoder.h"
#include "vrknob/lock.h"
#include "vrknob/resolver.h"
#include "vrknob/settings.h"
#include "vrknob/xr_mapping.h"

#include <XPLMInstance.h>
#include <XPLMScenery.h>

#include <array>
#include <memory>
#include <string>

namespace vrknob::xp {

/// Log state of an encoder channel's driving (acceleration / auto-repeat).
struct DriveLog {
    int state = 0; ///< 0 idle, 1/2 acceleration level, 3 auto-repeat
    int steps = 0;
};

/// A targeting source (see the file comment).
struct Source {
    Source(const char* name, const char* prefix, const Settings& s, LockKind kind)
        : name(name), prefix(prefix), lock(s, kind) {}
    const char* name;   ///< "gaze", "left", "right"
    const char* prefix; ///< log prefix: "", "left ", "right "
    std::unique_ptr<TargetResolver> resolver;
    GazeResult focus;
    Ray ray;
    bool valid = false; ///< controllers: a fresh pose this frame
    LockStateMachine lock;
    int logged_focus = -1, logged_lock = -1;
    std::array<int, 2> pressed{-1, -1};                  ///< control a push began on, per channel
    std::array<int, 4> pressed_buttons{-1, -1, -1, -1}; ///< control each button press began on
    std::array<EncoderFilter, 2> filters{};              ///< per channel
    std::array<std::string, 4> held_turns{}; ///< command held by a turn input (cw, ccw, cw2, ccw2)
    std::array<DriveLog, 2> drive_log{};
    std::array<AxisStepper, 2> axis_steppers{};
    std::array<int, 2> axis_steps{};
    bool swapped = false; ///< controllers: turns drive the other knob (Swap button) until the grip is released
    PadCircle pad;        ///< controllers: Vive trackpad in circle mode
    std::array<double, 4> trace_press{-1, -1, -1, -1}; ///< press time per turn command
    std::array<int, 4> trace_press_frame{};
    XPLMInstanceRef hl_inst = nullptr, ring_inst = nullptr, cross_inst = nullptr, laser_inst = nullptr;
    XPLMInstanceRef flash_inst = nullptr; ///< the flashlight (HighlightLook::flashlight)
    XPLMObjectRef cross_obj = nullptr, laser_obj = nullptr; ///< this source's colour
    XPLMObjectRef hl_obj = nullptr;   ///< object of hl_inst
    XPLMObjectRef ring_obj = nullptr; ///< object of ring_inst
    int hl_control = -1, ring_control = -1, flash_control = -1;
    [[nodiscard]] bool hand() const { return prefix[0] != '\0'; }
    /// Control that receives this source's input: the locked one, else the focus.
    [[nodiscard]] int target() const { return lock.locked() ? lock.control() : focus.control; }
    [[nodiscard]] int target_part() const { return lock.locked() ? lock.gazed_part() : focus.part; }
};

} // namespace vrknob::xp
