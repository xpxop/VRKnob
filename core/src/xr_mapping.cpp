// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop

#include "vrknob/xr_mapping.h"

#include <algorithm>

namespace vrknob {

int hand_button(const Settings& s, std::size_t hand, std::uint32_t input) {
    const bool left = hand == 0;
    HandButton b = HandButton::None;
    switch (input) {
    case kXrUpper: b = left ? s.xr_left_y : s.xr_right_b; break;
    case kXrLower: b = left ? s.xr_left_x : s.xr_right_a; break;
    case kXrStickClick: b = left ? s.xr_left_stick_click : s.xr_right_stick_click; break;
    case kXrTrigger: b = left ? s.xr_left_trigger : s.xr_right_trigger; break;
    default: break;
    }
    return static_cast<int>(b) - 1; // None = 0 -> -1, Push = 1 -> 0, ...
}

const StickSettings& stick(const Settings& s, std::size_t hand, bool up_down) {
    if (hand == 0) return up_down ? s.xr_left_stick_ud : s.xr_left_stick_lr;
    return up_down ? s.xr_right_stick_ud : s.xr_right_stick_lr;
}

int stick_for_channel(const Settings& s, std::size_t hand, std::size_t channel) {
    const StickAxis want = channel == 0 ? StickAxis::Turn : StickAxis::Turn2;
    if (stick(s, hand, false).drives == want) return 0;
    if (stick(s, hand, true).drives == want) return 1;
    return -1;
}

AxisSettings stick_response(const StickSettings& st) {
    AxisSettings a;
    a.index = -1;
    a.invert = st.invert;
    a.deadzone = st.deadzone;
    a.max_rate_hz = st.max_rate_hz;
    a.expo = st.expo;
    return a;
}

XrBridgeConfig xr_config(const Settings& s) {
    XrBridgeConfig c;
    for (std::size_t h = 0; h < 2; ++h) {
        c.enabled[h] = s.xr_pointers && (h == 0 ? s.xr_left_buttons : s.xr_right_buttons) ? 1u : 0u;
        std::uint32_t m = 0;
        for (std::uint32_t in : {kXrUpper, kXrLower, kXrStickClick, kXrTrigger})
            if (hand_button(s, h, in) >= 0) m |= 1u << in;
        double dz = 1.0;
        for (const bool ud : {false, true})
            if (stick(s, h, ud).drives != StickAxis::None) dz = std::min(dz, stick(s, h, ud).deadzone);
        if (dz < 1.0) m |= 1u << kXrStick;
        c.mapped[h] = m;
        c.modifier[h] = kXrGrip;
        c.stick_threshold[h] = static_cast<float>(std::clamp(dz < 1.0 ? dz : 0.1, 0.02, 0.9));
    }
    return c;
}

void ClaimedPresses::update(const XrBridgeHandInput& in, std::vector<Event>& out) {
    for (std::uint32_t i = 0; i < kXrInputCount; ++i) {
        std::uint32_t& p = presses_[i];
        std::uint32_t& r = releases_[i];
        if (!seen_ || in.presses[i] < p || in.releases[i] < r) {
            p = in.presses[i];
            r = in.releases[i];
            continue;
        }
        while (p != in.presses[i] || r != in.releases[i]) { // press, release, press, ...
            if (p == r && p != in.presses[i]) {
                ++p;
                out.push_back({i, true});
            } else if (r != in.releases[i]) {
                ++r;
                out.push_back({i, false});
            } else {
                break;
            }
        }
    }
    seen_ = true;
}

} // namespace vrknob
