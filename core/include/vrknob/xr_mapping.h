#pragma once
// VR controller input mapping: what the OpenXR layer claims for VRKnob (vrknob/xr_bridge.h) and what
// VRKnob does with it, derived from the settings.

#include "vrknob/settings.h"
#include "vrknob/xr_bridge.h"

#include <cstddef>
#include <cstdint>

namespace vrknob {

/// VRKnob button (0..3 = push, pull, push_left, push_right) of a controller input
/// (kXrUpper, kXrLower, kXrStickClick, kXrTrigger) on `hand` (0 left, 1 right), -1 = none.
int hand_button(const Settings& s, std::size_t hand, std::uint32_t input);

/// The thumbstick direction (false = left/right, true = up/down) of `hand`.
const StickSettings& stick(const Settings& s, std::size_t hand, bool up_down);

/// The stick direction that drives `channel` (0 = turn, 1 = turn2) of `hand`: 0 = left/right,
/// 1 = up/down (left/right first if both do), -1 = none.
int stick_for_channel(const Settings& s, std::size_t hand, std::size_t channel);

/// The direction's response as joystick-axis settings (for axis_rate(); index unused).
AxisSettings stick_response(const StickSettings& st);

/// The layer configuration: per hand enabled, the claimed inputs, the grip as modifier, the stick
/// threshold (the smaller deadzone of the stick directions in use).
XrBridgeConfig xr_config(const Settings& s);

} // namespace vrknob
