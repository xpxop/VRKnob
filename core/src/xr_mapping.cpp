// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop

#include "vrknob/xr_mapping.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace vrknob {

PadDir pad_direction(double x, double y, double center, bool eight) {
    if (std::hypot(x, y) <= center) return PadDir::Center;
    // Clockwise from up, 0..360.
    double a = std::atan2(x, y) * 180.0 / std::numbers::pi;
    if (a < 0) a += 360;
    if (eight) {
        static constexpr PadDir dirs[8] = {PadDir::Up,   PadDir::UpRight,  PadDir::Right, PadDir::DownRight,
                                           PadDir::Down, PadDir::DownLeft, PadDir::Left,  PadDir::UpLeft};
        return dirs[static_cast<int>(std::floor((a + 22.5) / 45.0)) % 8];
    }
    static constexpr PadDir dirs[4] = {PadDir::Up, PadDir::Right, PadDir::Down, PadDir::Left};
    return dirs[static_cast<int>(std::floor((a + 45.0) / 90.0)) % 4];
}

const char* pad_dir_name(PadDir d) {
    switch (d) {
    case PadDir::Center: return "centre";
    case PadDir::Up: return "up";
    case PadDir::UpRight: return "up-right";
    case PadDir::Right: return "right";
    case PadDir::DownRight: return "down-right";
    case PadDir::Down: return "down";
    case PadDir::DownLeft: return "down-left";
    case PadDir::Left: return "left";
    case PadDir::UpLeft: return "up-left";
    }
    return "?";
}

namespace {

HandButton dpad_action(const Settings& s, PadDir d) {
    switch (d) {
    case PadDir::Center: return s.xr_vive_click_center;
    case PadDir::Up: return s.xr_vive_click_up;
    case PadDir::UpRight: return s.xr_vive_click_up_right;
    case PadDir::Right: return s.xr_vive_click_right;
    case PadDir::DownRight: return s.xr_vive_click_down_right;
    case PadDir::Down: return s.xr_vive_click_down;
    case PadDir::DownLeft: return s.xr_vive_click_down_left;
    case PadDir::Left: return s.xr_vive_click_left;
    case PadDir::UpLeft: return s.xr_vive_click_up_left;
    }
    return HandButton::None;
}

} // namespace

HandButton hand_action(const Settings& s, std::size_t hand, std::uint32_t kind, std::uint32_t input, double pad_x,
                       double pad_y) {
    const bool left = hand == 0;
    if (kind == kXrKindVive) {
        switch (input) {
        case kXrUpper: return s.xr_vive_menu;
        case kXrStickClick:
            if (s.xr_vive_pad == VivePad::Stick) return s.xr_vive_pad_click;
            return dpad_action(s, pad_direction(pad_x, pad_y, s.xr_vive_dpad_center, s.xr_vive_dpad == DpadWays::Eight));
        case kXrTrigger: return left ? s.xr_left_trigger : s.xr_right_trigger;
        default: return HandButton::None;
        }
    }
    switch (input) {
    case kXrUpper: return left ? s.xr_left_upper : s.xr_right_upper;
    case kXrLower: return left ? s.xr_left_lower : s.xr_right_lower;
    case kXrStickClick: return left ? s.xr_left_stick_click : s.xr_right_stick_click;
    case kXrTrigger: return left ? s.xr_left_trigger : s.xr_right_trigger;
    default: return HandButton::None;
    }
}

bool pad_circle(const Settings& s, std::uint32_t kind) {
    return kind == kXrKindVive && s.xr_vive_pad == VivePad::Circle;
}

const char* controller_name(std::uint32_t kind) {
    switch (kind) {
    case kXrKindTouch: return "Touch";
    case kXrKindIndex: return "Valve Index";
    case kXrKindVive: return "Vive wand";
    case kXrKindWmr: return "WMR";
    case kXrKindHp: return "HP Reverb G2";
    default: return "";
    }
}

const char* controller_button(std::uint32_t kind, std::size_t hand, std::uint32_t input) {
    const bool left = hand == 0;
    switch (kind) {
    case kXrKindTouch:
    case kXrKindHp:
        if (input == kXrUpper) return left ? "Y" : "B";
        if (input == kXrLower) return left ? "X" : "A";
        break;
    case kXrKindIndex:
        if (input == kXrUpper) return "B";
        if (input == kXrLower) return "A";
        break;
    case kXrKindWmr:
        if (input == kXrUpper) return "menu";
        if (input == kXrLower) return "trackpad click";
        break;
    case kXrKindVive:
        if (input == kXrUpper) return "menu";
        if (input == kXrStickClick) return "trackpad click";
        if (input == kXrTrigger) return "trigger";
        return "";
    default: return "";
    }
    if (input == kXrStickClick) return "stick click";
    if (input == kXrTrigger) return "trigger";
    return "";
}

void PadCircle::update(bool touched, double x, double y, double step_deg, double min_radius) {
    if (!touched) {
        have_ = false;
        travel_ = 0;
        steps_ = 0;
        return;
    }
    if (std::hypot(x, y) < min_radius) { // too close to the centre for a direction: start again outside
        have_ = false;
        return;
    }
    const double deg = std::atan2(x, y) * 180.0 / std::numbers::pi; // clockwise from up
    if (have_) {
        double d = deg - last_deg_;
        if (d > 180) d -= 360;
        if (d < -180) d += 360;
        travel_ += d;
        const double step = std::max(step_deg, 1.0);
        while (travel_ >= step) {
            travel_ -= step;
            pending_ = std::min(pending_ + 1, 10);
            ++steps_;
        }
        while (travel_ <= -step) {
            travel_ += step;
            pending_ = std::max(pending_ - 1, -10);
            ++steps_;
        }
    }
    have_ = true;
    last_deg_ = deg;
}

int PadCircle::take() {
    if (pending_ > 0) {
        --pending_;
        return 1;
    }
    if (pending_ < 0) {
        ++pending_;
        return -1;
    }
    return 0;
}

void PadCircle::reset() {
    have_ = false;
    travel_ = 0;
    pending_ = steps_ = 0;
}

const StickSettings& stick(const Settings& s, std::size_t hand, bool up_down) {
    if (hand == 0) return up_down ? s.xr_left_stick_ud : s.xr_left_stick_lr;
    return up_down ? s.xr_right_stick_ud : s.xr_right_stick_lr;
}

int stick_for_channel(const Settings& s, std::size_t hand, std::size_t channel, std::uint32_t kind) {
    if (pad_circle(s, kind)) return -1;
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

XrBridgeConfig xr_config(const Settings& s, const std::uint32_t* kind) {
    XrBridgeConfig c;
    for (std::size_t h = 0; h < 2; ++h) {
        const std::uint32_t k = kind ? kind[h] : kXrKindNone;
        c.enabled[h] = s.xr_pointers && (h == 0 ? s.xr_left_buttons : s.xr_right_buttons) ? 1u : 0u;
        std::uint32_t m = 0;
        for (std::uint32_t in : {kXrUpper, kXrLower, kXrTrigger})
            if (hand_action(s, h, k, in) != HandButton::None) m |= 1u << in;
        bool click = hand_action(s, h, k, kXrStickClick) != HandButton::None;
        if (pad_circle(s, k)) // the d-pad: any direction in use
            for (const HandButton b : {s.xr_vive_click_center, s.xr_vive_click_up, s.xr_vive_click_down,
                                       s.xr_vive_click_left, s.xr_vive_click_right, s.xr_vive_click_up_left,
                                       s.xr_vive_click_up_right, s.xr_vive_click_down_left, s.xr_vive_click_down_right})
                click = click || b != HandButton::None;
        if (click) m |= 1u << kXrStickClick;
        double dz = 1.0;
        for (const bool ud : {false, true})
            if (stick(s, h, ud).drives != StickAxis::None) dz = std::min(dz, stick(s, h, ud).deadzone);
        if (dz < 1.0 || pad_circle(s, k)) m |= 1u << kXrStick;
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
