// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop

#pragma once
// VR controller input mapping: what the OpenXR layer claims for VRKnob (vrknob/xr_bridge.h) and what
// VRKnob does with it, derived from the settings.

#include "vrknob/settings.h"
#include "vrknob/xr_bridge.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace vrknob {

/// Where a Vive trackpad click is (circle mode d-pad).
enum class PadDir { Center, Up, UpRight, Right, DownRight, Down, DownLeft, Left, UpLeft };
/// The d-pad direction of a click at (x, y) (pad radius 1, +y up): the centre within `center`,
/// else the nearest of 4 (90 deg sectors) or 8 directions (45 deg).
PadDir pad_direction(double x, double y, double center, bool eight);
const char* pad_dir_name(PadDir d);

/// What a controller input (kXrUpper, kXrLower, kXrStickClick, kXrTrigger) does on `hand` (0 left,
/// 1 right) with controller `kind` (XrControllerKind); `pad_x/y`: the Vive trackpad position (d-pad).
HandButton hand_action(const Settings& s, std::size_t hand, std::uint32_t kind, std::uint32_t input,
                       double pad_x = 0, double pad_y = 0);
/// VRKnob button index (0..3) of an action, -1 for None / Swap.
inline int button_index(HandButton b) {
    return b == HandButton::None || b == HandButton::Swap ? -1 : static_cast<int>(b) - 1;
}

/// The thumbstick direction (false = left/right, true = up/down) of `hand`.
const StickSettings& stick(const Settings& s, std::size_t hand, bool up_down);

/// The stick direction that drives `channel` (0 = turn, 1 = turn2) of `hand`: 0 = left/right,
/// 1 = up/down (left/right first if both do), -1 = none (also: a Vive trackpad in circle mode).
int stick_for_channel(const Settings& s, std::size_t hand, std::size_t channel, std::uint32_t kind = kXrKindNone);

/// True if `kind`'s trackpad turns by circling (Vive wand in circle mode).
bool pad_circle(const Settings& s, std::uint32_t kind);

/// Short controller name for the log and the settings window ("Vive wand", ...; "" for none).
const char* controller_name(std::uint32_t kind);
/// Name of the physical button with role `input` on `hand` of controller `kind` ("B", "menu", ...;
/// "" if it has none or VRKnob doesn't know the controller).
const char* controller_button(std::uint32_t kind, std::size_t hand, std::uint32_t input);

/// Circle mode of a trackpad: the thumb's travel around the centre, in steps of `step_deg`
/// (clockwise = +, cw). Steps are handed out one at a time (X-Plane runs a command once per frame).
class PadCircle {
public:
    /// One sample: touched or not, position (radius 1). Near the centre the angle is unreliable: ignored.
    void update(bool touched, double x, double y, double step_deg, double min_radius = 0.3);
    /// +1 / -1 for a pending step (and consumes it), 0 if none.
    int take();
    void reset();
    [[nodiscard]] int steps() const { return steps_; } ///< steps of the current touch (log)

private:
    bool have_ = false;
    double last_deg_ = 0, travel_ = 0;
    int pending_ = 0, steps_ = 0;
};

/// The direction's response as joystick-axis settings (for axis_rate(); index unused).
AxisSettings stick_response(const StickSettings& st);

/// The layer configuration: per hand enabled, the claimed inputs, the grip as modifier, the stick
/// threshold (the smaller deadzone of the stick directions in use). `kind`: each hand's controller
/// (XrBridgeHandInput::kind; nullptr = not known yet, thumbstick controllers assumed).
XrBridgeConfig xr_config(const Settings& s, const std::uint32_t* kind = nullptr);

/// The layer counts claimed presses and releases per input; this turns the counters of one hand
/// into ordered events (a short tap can start and end between two frames).
class ClaimedPresses {
public:
    struct Event {
        std::uint32_t input; ///< XrInputId
        bool press;
    };
    /// The first call after reset() only takes the counters; later calls append what happened since.
    /// Counters that went back (a new OpenXR instance) are taken without events.
    void update(const XrBridgeHandInput& in, std::vector<Event>& out);
    void reset() { seen_ = false; }

private:
    bool seen_ = false;
    std::array<std::uint32_t, kXrInputCount> presses_{}, releases_{};
};

} // namespace vrknob
