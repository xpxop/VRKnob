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
//   vrknob/cw, ccw, push     primary knob / push (locks the looked-at control)
//   vrknob/cw2, ccw2, push2  secondary (inner) knob / second push
//   vrknob/reload            re-read settings.json and the aircraft profile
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
