// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop

#pragma once
// The VR controllers as VRKnob sees them, through its OpenXR layer (xr_input.h, vrknob/xr_bridge.h):
// poses, the claimed buttons and thumbstick, the grip, vibration; and the eye gaze. One update() per frame.

#include "vrknob/eye_gaze.h"
#include "vrknob/settings.h"
#include "vrknob/xr_bridge.h"
#include "vrknob/xr_mapping.h"
#include "xr_input.h"

#include <array>
#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace vrknob::xp {

class XrHands {
public:
    /// A controller button pressed or released on a hand, as what it does (a VRKnob button or Swap).
    struct Press {
        std::size_t hand;
        HandButton action;
        bool press;
    };

    /// Polls the layer, logs its status changes, sends the mapping, and appends the claimed button
    /// presses since the last call in order. When the layer stops reading (session ended), the
    /// buttons still held are released.
    void update(const Settings& s, float now, std::vector<Press>& out);

    [[nodiscard]] bool ok() const { return ok_; } ///< the layer is loaded and its state current
    /// Poses are coming (the layer's frame counter advanced within the last 0.5 s).
    [[nodiscard]] bool fresh() const { return fresh_; }
    /// The layer reads the controller buttons (and applies vibrations).
    [[nodiscard]] bool inputs_ready() const { return ok_ && (state_.flags & kXrInputsReady); }
    [[nodiscard]] bool pose_valid(std::size_t hand) const { return fresh_ && state_.hand_valid[hand]; }
    /// Aim pose of `hand` in VIEW space (vrknob/xr_bridge.h).
    [[nodiscard]] const XrBridgePose& pose(std::size_t hand) const { return state_.hand_in_view[hand]; }
    [[nodiscard]] bool grip_down(std::size_t hand) const {
        return inputs_ready() && (state_.input[hand].down & (1u << kXrGrip));
    }
    /// VRKnob holds the thumbstick (a deflection that started with the grip held).
    [[nodiscard]] bool stick_held(std::size_t hand) const {
        return inputs_ready() && (state_.input[hand].claimed & (1u << kXrStick));
    }
    /// The hand's controller as far as VRKnob reads its buttons (XrControllerKind).
    [[nodiscard]] std::uint32_t kind(std::size_t hand) const { return ok_ ? state_.input[hand].kind : kXrKindNone; }
    [[nodiscard]] std::array<std::uint32_t, 2> kinds() const { return {kind(0), kind(1)}; }
    /// Thumbstick deflection -1..1 (+ = right / up); Vive trackpad: the finger position (0 untouched).
    [[nodiscard]] double stick(std::size_t hand, bool up_down) const {
        return up_down ? state_.input[hand].stick_y : state_.input[hand].stick_x;
    }
    /// A VRKnob button press of `hand` is still down.
    [[nodiscard]] bool button_held(std::size_t hand) const;
    /// This frame's eye gaze pose in VIEW space, if the eyes are tracked (eye_sample_usable).
    [[nodiscard]] std::optional<XrBridgePose> eye() const {
        if (!fresh_ || !eye_sample_usable(state_)) return std::nullopt;
        return state_.eye_in_view;
    }
    /// The layer has eye gaze bound this session (whether or not the eyes are tracked right now).
    [[nodiscard]] bool eye_ready() const { return fresh_ && (state_.flags & kXrEyeGazeReady); }
    /// Vibration: the lock pulse or a step tick (settings xr_haptic_*).
    void haptic(const Settings& s, std::size_t hand, bool lock) const;

private:
    XrInput layer_;
    XrBridgeState state_;
    bool ok_ = false, fresh_ = false;
    std::uint64_t last_frame_ = 0;
    float frame_time_ = 0;
    std::uint32_t logged_flags_ = ~0u;
    std::string logged_status_;
    XrBridgeConfig sent_{};
    float sent_at_ = -1;
    std::array<ClaimedPresses, 2> presses_;
    std::array<std::array<HandButton, kXrInputCount>, 2> held_{}; ///< action of each held input (None = not held)
    std::array<std::uint32_t, 2> logged_kind_{kXrKindNone, kXrKindNone};
};

} // namespace vrknob::xp
