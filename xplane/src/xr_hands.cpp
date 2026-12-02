// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop

#include "xr_hands.h"

#include "log.h"

#include <algorithm>
#include <cstring>
#include <utility>

namespace vrknob::xp {

void XrHands::update(const Settings& s, float now, std::vector<Press>& out) {
    ok_ = layer_.poll(state_, now);
    if (ok_ && (state_.flags != logged_flags_ || logged_status_ != state_.status)) {
        logged_flags_ = state_.flags;
        logged_status_ = state_.status;
        log("XR layer: {}{}{}{}{}runtime \"{}\": {}", state_.flags & kXrInstance ? "instance, " : "",
            state_.flags & kXrAttached ? "attached, " : "", state_.flags & kXrSessionRunning ? "running, " : "",
            state_.flags & kXrDisabled ? "DISABLED, " : "",
            state_.flags & kXrEyeGazeReady
                ? (state_.flags & kXrEyeGazeSupported ? "eye gaze, " : "eye gaze (not reported by the system), ")
                : (state_.flags & kXrEyeExtension ? "eye extension, " : ""),
            state_.runtime, state_.status);
    }
    // Poses stay in the layer when X-Plane stops rendering VR frames: only fresh ones count.
    if (ok_ && state_.frame != last_frame_) {
        last_frame_ = state_.frame;
        frame_time_ = now;
    }
    fresh_ = ok_ && (state_.flags & kXrSessionRunning) && now - frame_time_ < 0.5f;
    if (!ok_) {
        for (auto& p : presses_) p.reset();
        return;
    }

    // Mapping -> layer: on change, and once a second (a new OpenXR instance starts unconfigured).
    const auto k = kinds();
    for (std::size_t h = 0; h < 2; ++h)
        if (k[h] != logged_kind_[h]) {
            logged_kind_[h] = k[h];
            if (k[h] != kXrKindNone) log("XR {} controller: {} (buttons read)", h ? "right" : "left", controller_name(k[h]));
        }
    const XrBridgeConfig c = xr_config(s, k.data());
    const bool changed = std::memcmp(&c, &sent_, sizeof c) != 0;
    if (changed || now - sent_at_ > 1.0f) {
        const bool accepted = layer_.configure(c);
        const bool switched = c.enabled[0] != sent_.enabled[0] || c.enabled[1] != sent_.enabled[1] || sent_at_ < 0;
        if (switched || !accepted)
            log("XR buttons: left {}, right {} (grip held = VRKnob){}", c.enabled[0] ? "on" : "off",
                c.enabled[1] ? "on" : "off", accepted ? "" : "; the layer doesn't accept the configuration");
        sent_ = c;
        sent_at_ = now;
    }

    for (std::size_t h = 0; h < 2; ++h) {
        if (!inputs_ready()) { // not reading (session ended): release what VRKnob holds
            for (auto& b : held_[h])
                if (b != HandButton::None) out.push_back({h, std::exchange(b, HandButton::None), false});
            presses_[h].reset();
            continue;
        }
        std::vector<ClaimedPresses::Event> ev;
        presses_[h].update(state_.input[h], ev);
        for (const auto& e : ev) {
            if (e.input == kXrGrip || e.input == kXrStick) continue; // modifier / axis, not buttons
            HandButton& held = held_[h][e.input];
            if (e.press) {
                // Vive circle mode: a trackpad click acts by where the thumb is (d-pad).
                const HandButton b = hand_action(s, h, k[h], e.input, state_.input[h].stick_x, state_.input[h].stick_y);
                held = b; // the release goes to what the press started, even if remapped meanwhile
                if (b != HandButton::None) out.push_back({h, b, true});
                if (k[h] == kXrKindVive && e.input == kXrStickClick && pad_circle(s, k[h]))
                    log("XR {} trackpad click {}: {}", h ? "right" : "left",
                        pad_dir_name(pad_direction(state_.input[h].stick_x, state_.input[h].stick_y,
                                                   s.xr_vive_dpad_center, s.xr_vive_dpad == DpadWays::Eight)),
                        b == HandButton::None ? "nothing" : b == HandButton::Swap ? "swap" : "button");
            } else if (held != HandButton::None) {
                out.push_back({h, std::exchange(held, HandButton::None), false});
            }
        }
    }
}

bool XrHands::button_held(std::size_t hand) const {
    return std::any_of(held_[hand].begin(), held_[hand].end(), [](HandButton b) { return b != HandButton::None; });
}

void XrHands::haptic(const Settings& s, std::size_t hand, bool lock) const {
    if (!fresh_ || !inputs_ready()) return;
    if (lock ? !s.xr_haptic_lock : !s.xr_haptic_ticks) return;
    const double ms = lock ? s.xr_haptic_lock_ms : s.xr_haptic_tick_ms;
    layer_.haptic(static_cast<int>(hand), static_cast<float>(s.xr_haptic_strength), static_cast<float>(ms / 1000.0));
}

} // namespace vrknob::xp
