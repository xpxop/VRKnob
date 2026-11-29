// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop

#pragma once
// The VRKnob controller: gaze targeting, lock and encoder actuation, overlays, info window.
//
// Every frame while targeting is active it reads the head pose, resolves the control the user
// looks at (core TargetResolver), highlights it (light blue shell) and draws a green cross where
// the gaze ray meets the cockpit. Overlays are XPLMInstance objects generated per aircraft load.
//
// Commands (bind to joystick buttons; also in Plugins > VRKnob):
//   vrknob/toggle       switch gaze targeting on/off
//   vrknob/hold         push-to-lock: targeting runs while held (only in push-to-lock mode)
//   vrknob/mode_toggle  switch between "always on" and "push-to-lock" targeting
//
//   vrknob/cw, ccw           turn the primary (outer) knob (locks the looked-at control)
//   vrknob/cw2, ccw2         turn the secondary (inner) knob
//   vrknob/push, pull, push_left, push_right   buttons 1-4 (push/up, pull/down, left, right),
//                            held like a mouse click; vrknob/push2 = older name of vrknob/pull
//   vrknob/settings          open/close the settings window (changes apply at once, saved to settings.json)
//   vrknob/edit              open/close the control editor for the locked / looked-at control (profile entry)
//   vrknob/edit_all          open/close the list of all controls (reset / edit / ignore per control)
//   vrknob/reload            re-read settings.json and the aircraft profile
//   vrknob/axis_learn_turn, axis_learn_turn2   learn the joystick axis for cw/ccw, cw2/ccw2
//   vrknob/encoder_trace     log raw turn command timing (ENC lines); vrknob/encoder_mark adds a marker
//
// Status datarefs (read-only, for sim test scripts): vrknob/status/ready, focus, locked,
// lock_remaining.
//
// Log lines: FOCUS (focus changes), LOCK/UNLOCK, ACT (every input), GAZE (timing every 30 s).

#include "vrknob/aircraft.h"

#include <XPLMMenus.h>

#include <memory>

namespace vrknob::xp {

class Controller {
public:
    /// Creates commands, menu items (appended to `menu`, may be nullptr) and the overlay dataref.
    explicit Controller(XPLMMenuID menu);
    ~Controller();
    Controller(const Controller&) = delete;
    Controller& operator=(const Controller&) = delete;

    /// New user aircraft (or nullptr when it was unloaded). Builds the cockpit on a worker thread.
    void set_model(std::shared_ptr<const AircraftModel> model);
    /// Forward XPLM_MSG_ENTERED_VR / EXITING_VR (moves the info window).
    void on_vr_changed(bool entering);

    struct Impl;

private:
    std::unique_ptr<Impl> impl_;
};

} // namespace vrknob::xp
