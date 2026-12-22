// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop

#include "layer_logic.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <sstream>
#include <locale>
#include <iomanip>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <utility>

namespace vrknob::xrlayer {

bool profile_wants_aim(std::string_view profile) {
    if (!profile.starts_with("/interaction_profiles/")) return false;
    for (std::string_view no : {"eye_gaze", "vive_tracker", "_tracker_", "/mndx/xbox"})
        if (profile.find(no) != std::string_view::npos) return false;
    return true;
}

std::vector<XrActionSuggestedBinding> with_aim_bindings(const XrActionSuggestedBinding* app, std::size_t count,
                                                        XrAction aim, XrPath left_aim, XrPath right_aim) {
    std::vector<XrActionSuggestedBinding> out(app, app + count);
    for (XrPath p : {left_aim, right_aim}) {
        const bool there = std::any_of(out.begin(), out.end(), [&](const XrActionSuggestedBinding& b) {
            return b.action == aim && b.binding == p;
        });
        if (!there) out.push_back({aim, p});
    }
    return out;
}

std::vector<XrActionSet> with_action_set(const XrActionSet* app, std::size_t count, XrActionSet own) {
    std::vector<XrActionSet> out(app, app + count);
    if (std::find(out.begin(), out.end(), own) == out.end()) out.push_back(own);
    return out;
}

std::vector<XrActiveActionSet> with_active_set(const XrActiveActionSet* app, std::size_t count, XrActionSet own) {
    std::vector<XrActiveActionSet> out(app, app + count);
    if (std::none_of(out.begin(), out.end(), [&](const XrActiveActionSet& a) { return a.actionSet == own; }))
        out.push_back({own, XR_NULL_PATH});
    return out;
}

XrBridgePose to_bridge(const XrPosef& p) {
    return {p.position.x,    p.position.y,    p.position.z,   p.orientation.x,
            p.orientation.y, p.orientation.z, p.orientation.w};
}

bool has_extension(const char* const* names, std::size_t count, std::string_view ext) {
    for (std::size_t i = 0; names && i < count; ++i)
        if (names[i] && ext == names[i]) return true;
    return false;
}

std::vector<const char*> with_extension(const char* const* names, std::size_t count, const char* ext) {
    std::vector<const char*> out;
    if (names) out.assign(names, names + count);
    if (!has_extension(names, count, ext)) out.push_back(ext);
    return out;
}

bool location_valid(XrSpaceLocationFlags flags) {
    return (flags & XR_SPACE_LOCATION_POSITION_VALID_BIT) && (flags & XR_SPACE_LOCATION_ORIENTATION_VALID_BIT);
}

void copy_text(char* out, std::size_t size, std::string_view text) {
    if (size == 0) return;
    const std::size_t n = std::min(size - 1, text.size());
    std::memcpy(out, text.data(), n);
    out[n] = '\0';
}

void add_word(std::string& list, std::string_view word) {
    std::size_t pos = 0;
    while (pos < list.size()) {
        const std::size_t end = std::min(list.find(' ', pos), list.size());
        if (std::string_view(list).substr(pos, end - pos) == word) return;
        pos = end + 1;
    }
    if (!list.empty()) list += ' ';
    list += word;
}

namespace {

// Roles per controller (vrknob/xr_bridge.h). Component paths from the OpenXR specification,
// "Interaction Profiles" (and XR_EXT_hp_mixed_reality_controller for the HP Reverb G2).
const ProfileInputs kProfiles[] = {
    {kXrKindTouch, "/interaction_profiles/oculus/touch_controller", "Touch",
     {{"y/click", "b/click"}, {"x/click", "a/click"}, {"thumbstick/click", "thumbstick/click"},
      {"trigger/value", "trigger/value"}},
     "squeeze/value", "thumbstick", nullptr},
    {kXrKindHp, "/interaction_profiles/hp/mixed_reality_controller", "HP Reverb G2",
     {{"y/click", "b/click"}, {"x/click", "a/click"}, {"thumbstick/click", "thumbstick/click"},
      {"trigger/value", "trigger/value"}},
     "squeeze/value", "thumbstick", nullptr},
    // Index: squeeze/value follows the fingers around the handle (always "held" with the strap);
    // the force sensor needs a real squeeze.
    {kXrKindIndex, "/interaction_profiles/valve/index_controller", "Valve Index",
     {{"b/click", "b/click"}, {"a/click", "a/click"}, {"thumbstick/click", "thumbstick/click"},
      {"trigger/click", "trigger/click"}},
     "squeeze/force", "thumbstick", nullptr},
    {kXrKindWmr, "/interaction_profiles/microsoft/motion_controller", "Windows Mixed Reality",
     {{"menu/click", "menu/click"}, {"trackpad/click", "trackpad/click"}, {"thumbstick/click", "thumbstick/click"},
      {"trigger/value", "trigger/value"}},
     "squeeze/click", "thumbstick", nullptr},
    {kXrKindVive, "/interaction_profiles/htc/vive_controller", "HTC Vive wand",
     {{"menu/click", "menu/click"}, {nullptr, nullptr}, {"trackpad/click", "trackpad/click"},
      {"trigger/click", "trigger/click"}},
     "squeeze/click", "trackpad", "trackpad/touch"},
};

/// "a/click" -> ("a", "click"); "thumbstick" -> ("thumbstick", "").
std::pair<std::string_view, std::string_view> split_component(std::string_view c) {
    const auto slash = c.find('/');
    if (slash == std::string_view::npos) return {c, {}};
    return {c.substr(0, slash), c.substr(slash + 1)};
}

/// True if the app's component `rest` reads the role's component `role`.
bool reads(std::string_view rest, const char* role) {
    if (!role) return false;
    const auto [rid, rcomp] = split_component(role);
    const auto [id, comp] = split_component(rest);
    if (id != rid) return false;
    if (rid == "thumbstick" || rid == "trackpad") return comp == rcomp; // click only; x/y are the stick's
    return comp.empty() || comp == "click" || comp == "value" || comp == "force"; // not touch
}

} // namespace

const ProfileInputs* profile_inputs(std::string_view profile) {
    for (const auto& p : kProfiles)
        if (profile == p.profile) return &p;
    return nullptr;
}

const ProfileInputs* profile_inputs(XrControllerKind kind) {
    for (const auto& p : kProfiles)
        if (p.kind == kind) return &p;
    return nullptr;
}

BoundInput bound_input(const ProfileInputs* p, std::string_view path) {
    BoundInput b;
    if (!p) return b;
    std::string_view rest;
    int hand = -1;
    if (path.starts_with("/user/hand/left/input/")) {
        hand = 0;
        rest = path.substr(22);
    } else if (path.starts_with("/user/hand/right/input/")) {
        hand = 1;
        rest = path.substr(23);
    } else {
        return b;
    }
    const auto h = static_cast<std::size_t>(hand);
    for (int k = 0; k < 4 && b.input < 0; ++k)
        if (reads(rest, p->button[k][h])) b.input = k;
    if (b.input < 0 && reads(rest, p->grip)) b.input = kXrGrip;
    if (b.input < 0 && p->stick) {
        const auto [id, comp] = split_component(rest);
        if (id == p->stick && (comp.empty() || comp == "x" || comp == "y" || (p->touch && comp == "touch")))
            b.input = kXrStick;
    }
    if (b.input >= 0) b.hand = hand;
    return b;
}

const char* input_name(int input) {
    switch (input) {
    case kXrUpper: return "upper (B/Y, menu)";
    case kXrLower: return "lower (A/X, trackpad click)";
    case kXrStickClick: return "stick / trackpad click";
    case kXrTrigger: return "trigger";
    case kXrGrip: return "grip";
    case kXrStick: return "thumbstick / trackpad";
    default: return "?";
    }
}

void HandClaims::update(std::uint32_t down, const Config& c, XrBridgeHandInput& out) {
    const std::uint32_t mod = c.modifier >= 0 && c.modifier < static_cast<int>(kXrInputCount) ? 1u << c.modifier : 0;
    const bool mod_down = (down & mod) != 0;
    const std::uint32_t pressed = down & ~prev_, released = ~down & prev_;
    for (std::uint32_t i = 0; i < kXrInputCount; ++i) {
        const std::uint32_t bit = 1u << i;
        if (bit == mod) continue;
        if ((pressed & bit) && c.enabled && (c.mapped & bit) && mod_down) {
            claimed_ |= bit;
            ++out.presses[i];
        }
        if ((released & bit) && (claimed_ & bit)) {
            claimed_ &= ~bit;
            ++out.releases[i];
        }
    }
    if (c.enabled) claimed_ |= mod;
    else claimed_ &= ~mod;
    prev_ = down;
    out.down = down;
    out.claimed = claimed_;
}

Mask mask_for(int sub_hand, const std::uint32_t bound[2], const std::uint32_t claimed[2], bool has_subactions,
              int& other_hand) {
    if (sub_hand == 0 || sub_hand == 1) return (bound[sub_hand] & claimed[sub_hand]) ? Mask::All : Mask::None;
    const bool hit0 = (bound[0] & claimed[0]) != 0, hit1 = (bound[1] & claimed[1]) != 0;
    if (!hit0 && !hit1) return Mask::None;
    if (has_subactions && hit0 != hit1) {
        other_hand = hit0 ? 1 : 0;
        return bound[other_hand] ? Mask::OtherHand : Mask::All;
    }
    return Mask::All;
}

bool StateTrack::report(std::uint64_t n, float a, float b, bool masked) {
    if (!seen) {
        prev[0] = a, prev[1] = b;
        masked_prev = false;
    } else if (n != sync) {
        prev[0] = cur[0], prev[1] = cur[1];
        masked_prev = masked_cur;
    }
    seen = true;
    sync = n;
    cur[0] = a, cur[1] = b;
    masked_cur = masked;
    return masked_cur || masked_prev;
}

int value_step(float v) {
    if (v <= -0.9f) return -2;
    if (v < -0.2f) return -1;
    if (v >= 0.9f) return 2;
    if (v > 0.2f) return 1;
    return 0;
}

std::string pose_text(const XrPosef& p) {
    const XrQuaternionf& q = p.orientation;
    // -z axis rotated by q (third column of the rotation matrix, negated).
    const float fx = -2 * (q.x * q.z + q.w * q.y);
    const float fy = -2 * (q.y * q.z - q.w * q.x);
    const float fz = -(1 - 2 * (q.x * q.x + q.y * q.y));
    constexpr float deg = 57.29578f;
    const auto tidy = [](float v) { return std::fabs(v) < 0.05f ? 0.0f : v; }; // no "-0.0"
    const float yaw = tidy(std::atan2(-fx, -fz) * deg);
    const float pitch = tidy(std::asin(std::clamp(fy, -1.0f, 1.0f)) * deg);
    char buf[128];
    std::snprintf(buf, sizeof buf, "pos (%.3f, %.3f, %.3f) yaw %.1f pitch %.1f", p.position.x, p.position.y,
                  p.position.z, yaw, pitch);
    return buf;
}

namespace {

bool parse_float(const char* text, float lo, float hi, float& out) {
    if (!text || !*text) return false;
    char* end = nullptr;
    const float v = std::strtof(text, &end);
    if (end == text || *end != '\0' || !std::isfinite(v)) return false;
    out = std::clamp(v, lo, hi);
    return true;
}

XrQuaternionf multiply(const XrQuaternionf& a, const XrQuaternionf& b) {
    return {a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y, a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
            a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w, a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z};
}

} // namespace

GazeAimSettings gaze_aim_settings(const std::function<const char*(const char*)>& env) {
    GazeAimSettings s;
    if (const char* on = env("VRKNOB_MSFS_GAZE")) {
        const std::string_view v(on);
        if (v == "0" || v == "off" || v == "false") s.on = false;
    }
    if (const char* hand = env("VRKNOB_MSFS_GAZE_HAND")) {
        const std::string_view v(hand);
        if (v == "left") s.hand = 0;
        if (v == "right") s.hand = 1;
    }
    parse_float(env("VRKNOB_MSFS_GAZE_DROP_M"), 0.0f, 0.3f, s.drop_m);
    parse_float(env("VRKNOB_MSFS_GAZE_CONVERGE_M"), 0.2f, 5.0f, s.converge_m);
    if (const char* toggle = env("VRKNOB_MSFS_TOGGLE"); toggle && *toggle) {
        const std::string_view v(toggle);
        s.toggle = v == "off" || v == "0" || v == "none" ? std::string() : std::string(v);
    }
    parse_float(env("VRKNOB_MSFS_TOGGLE_S"), 0.0f, 10.0f, s.toggle_s);
    parse_float(env("VRKNOB_MSFS_LOCK_S"), 0.0f, 30.0f, s.lock_s);
    if (const char* list = env("VRKNOB_MSFS_LOCK_INPUTS")) {
        s.lock_inputs.clear();
        std::string word;
        for (const char* c = list;; ++c) {
            if (*c == '\0' || *c == ',' || std::isspace(static_cast<unsigned char>(*c))) {
                if (!word.empty()) s.lock_inputs.push_back(word);
                word.clear();
                if (*c == '\0') break;
            } else {
                word += *c;
            }
        }
    }
    std::erase(s.lock_inputs, s.toggle);
    const auto flag = [&](const char* name, bool& out) {
        const char* v = env(name);
        if (!v) return;
        const std::string_view t(v);
        if (t == "1" || t == "on" || t == "true") out = true;
        if (t == "0" || t == "off" || t == "false") out = false;
    };
    flag("VRKNOB_MSFS_HAND_LOCK", s.hand_lock);
    flag("VRKNOB_MSFS_EYES", s.eyes);
    flag("VRKNOB_MSFS_CROSS", s.cross);
    flag("VRKNOB_MSFS_ZONES", s.zones);
    parse_float(env("VRKNOB_MSFS_ZONE_DEG"), 0.5f, 20.0f, s.zone_deg);
    parse_float(env("VRKNOB_MSFS_EYE_MIN_CUTOFF_HZ"), 0.05f, 20.0f, s.eye_min_cutoff_hz);
    parse_float(env("VRKNOB_MSFS_EYE_BETA"), 0.0f, 50.0f, s.eye_beta);
    parse_float(env("VRKNOB_MSFS_EYE_HOLD_S"), 0.0f, 2.0f, s.eye_hold_s);
    parse_float(env("VRKNOB_MSFS_EYE_YAW_DEG"), -10.0f, 10.0f, s.eye_yaw_deg);
    parse_float(env("VRKNOB_MSFS_EYE_PITCH_DEG"), -10.0f, 10.0f, s.eye_pitch_deg);
    parse_float(env("VRKNOB_MSFS_JOY_HOLD_S"), 0.0f, 5.0f, s.joy_hold_s);
    parse_float(env("VRKNOB_MSFS_JOY_HOLD_RATE"), 1.0f, 36.0f, s.joy_hold_rate);
    if (const char* joy = env("VRKNOB_MSFS_JOY")) {
        const std::string_view t(joy);
        if (t == "0" || t == "off" || t == "false" || t == "none")
            s.joy_on = false;
        else
            s.joy = parse_joy_map(t, s.joy_error);
    }
    float press = static_cast<float>(s.joy_press_syncs);
    if (parse_float(env("VRKNOB_MSFS_JOY_PRESS_FRAMES"), 1.0f, 10.0f, press))
        s.joy_press_syncs = static_cast<int>(std::lround(press));
    return s;
}

namespace {

std::string_view trim(std::string_view t) {
    while (!t.empty() && std::isspace(static_cast<unsigned char>(t.front()))) t.remove_prefix(1);
    while (!t.empty() && std::isspace(static_cast<unsigned char>(t.back()))) t.remove_suffix(1);
    return t;
}

} // namespace

std::vector<JoyMap> parse_joy_map(std::string_view text, std::string& error) {
    std::vector<JoyMap> out;
    while (!text.empty()) {
        const std::size_t end = text.find(';');
        const std::string_view entry = trim(text.substr(0, end));
        text = end == std::string_view::npos ? std::string_view() : text.substr(end + 1);
        if (entry.empty()) continue;
        const std::size_t eq = entry.rfind('=');
        const std::size_t colon = eq == std::string_view::npos ? eq : entry.rfind(':', eq);
        JoyMap m;
        if (colon != std::string_view::npos) {
            m.device = std::string(trim(entry.substr(0, colon)));
            m.action = std::string(trim(entry.substr(eq + 1)));
            std::string number(trim(entry.substr(colon + 1, eq - colon - 1)));
            for (char& c : number) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            std::erase(number, ' ');
            if (number.starts_with("hat") && number.size() > 4 && number[3] >= '1' && number[3] <= '4') {
                static constexpr const char* kDirs[] = {"up", "right", "down", "left"};
                for (int d = 0; d < 4; ++d)
                    if (number.substr(4) == kDirs[d]) m.button = joy_hat_button(number[3] - '0', d);
            } else {
                char* e = nullptr;
                const long b = std::strtol(number.c_str(), &e, 10);
                if (!number.empty() && *e == '\0' && b >= 1 && b <= 128) m.button = static_cast<int>(b);
            }
        }
        if (m.device.empty() || m.button == 0 || m.action.empty()) {
            if (!error.empty()) error += "; ";
            error += "\"" + std::string(entry) + "\" is not <device>:<button 1-128 or hat1up..hat4left>=<action>";
            continue;
        }
        out.push_back(std::move(m));
    }
    return out;
}

int joy_hat_button(int hat, int direction) {
    return 1000 + (hat - 1) * 4 + direction;
}

std::string joy_button_name(int button) {
    if (button >= 1000) {
        static constexpr const char* kDirs[] = {"up", "right", "down", "left"};
        return "hat" + std::to_string((button - 1000) / 4 + 1) + " " + kDirs[(button - 1000) % 4];
    }
    return "button " + std::to_string(button);
}

unsigned joy_hat_directions(unsigned long pov) {
    if ((pov & 0xFFFF) == 0xFFFF || pov >= 36000) return 0;
    unsigned d = 0;
    if (pov >= 31500 || pov <= 4500) d |= 1;
    if (pov >= 4500 && pov <= 13500) d |= 2;
    if (pov >= 13500 && pov <= 22500) d |= 4;
    if (pov >= 22500 && pov <= 31500) d |= 8;
    return d;
}

bool joy_device_matches(std::string_view pattern, std::string_view name) {
    if (pattern == "*") return true;
    const auto lower = [](std::string_view v) {
        std::string r(v);
        for (char& c : r) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return r;
    };
    return !pattern.empty() && lower(name).find(lower(pattern)) != std::string::npos;
}

bool PressQueue::push(int target) {
    if (target < 0 || queue_.size() >= max_) return false;
    queue_.push_back(target);
    return true;
}

int PressQueue::advance() {
    if (release_) {
        release_ = false;
        return -1;
    }
    if (queue_.empty()) return -1;
    const int target = queue_.front();
    if (++held_ >= press_syncs_) {
        queue_.erase(queue_.begin());
        held_ = 0;
        release_ = true;
    }
    return target;
}

XrPosef gaze_point(const XrPosef& aim, float drop_m, float converge_m) {
    XrPosef ahead{};
    ahead.orientation.w = 1;
    ahead.position.z = -std::hypot(drop_m, converge_m);
    return compose(aim, ahead);
}

std::vector<unsigned char> cross_image(bool bgra) {
    constexpr int n = kCrossSize;
    constexpr int kGap = 14, kEnd = 58, kHalf = 3, kEdge = 3; // arm from/to the centre, half width, outline
    static constexpr unsigned char kColors[2][3] = {{0, 255, 255}, {255, 160, 0}}; // cyan, orange
    std::vector<unsigned char> px(static_cast<std::size_t>(kAtlasCells * n * n * 4), 0);
    // Distances from the centre lines, doubled, so the even-sized image stays symmetric.
    const auto on_arm = [](int along2, int across2, int grow) {
        return along2 >= 2 * (kGap - grow) && along2 <= 2 * (kEnd + grow) && across2 <= 2 * (kHalf + grow);
    };
    for (int look = 0; look < 2; ++look) {
        for (int y = 0; y < n; ++y) {
            for (int x = 0; x < n; ++x) {
                const int dx = std::abs(2 * x + 1 - n), dy = std::abs(2 * y + 1 - n);
                const bool arm = on_arm(dx, dy, 0) || on_arm(dy, dx, 0);
                if (!arm && !on_arm(dx, dy, kEdge) && !on_arm(dy, dx, kEdge)) continue;
                unsigned char* p = &px[static_cast<std::size_t>((y * kAtlasCells * n + look * n + x) * 4)];
                for (int c = 0; c < 3; ++c) p[bgra ? 2 - c : c] = arm ? kColors[look][c] : 0;
                p[3] = 255;
            }
        }
    }
    // Zone markers: a ring (radius 34-39 px) around the cell's centre, a seven-segment number top right.
    // Segments per digit: top, upper right, lower right, bottom, lower left, upper left, middle.
    static constexpr unsigned char kDigits[10] = {0x3f, 0x06, 0x5b, 0x4f, 0x66, 0x6d, 0x7d, 0x07, 0x7f, 0x6f};
    static constexpr int kSegments[7][4] = {{102, 6, 120, 10},  {116, 6, 120, 24},  {116, 20, 120, 38}, {102, 34, 120, 38},
                                            {102, 20, 106, 38}, {102, 6, 106, 24}, {102, 20, 120, 24}}; // l, t, r, b
    for (int cell = 2; cell < kAtlasCells; ++cell) {
        const int number = (cell - 2) % kMaxZones + 1, look = cell - 2 >= kMaxZones ? 1 : 0;
        const auto inside = [&](int x, int y, int grow) {
            const double d = std::hypot(x + 0.5 - n / 2, y + 0.5 - n / 2);
            if (d >= 34 - grow && d <= 39 + grow) return true;
            for (int k = 0; k < 7; ++k) {
                const int* g = kSegments[k];
                if ((kDigits[number] >> k & 1) && x >= g[0] - grow && x < g[2] + grow && y >= g[1] - grow && y < g[3] + grow)
                    return true;
            }
            return false;
        };
        for (int y = 0; y < n; ++y)
            for (int x = 0; x < n; ++x) {
                const bool ink = inside(x, y, 0);
                if (!ink && !inside(x, y, kEdge)) continue;
                unsigned char* p = &px[static_cast<std::size_t>((y * kAtlasCells * n + cell * n + x) * 4)];
                for (int c = 0; c < 3; ++c) p[bgra ? 2 - c : c] = ink ? kColors[look][c] : 0;
                p[3] = 255;
            }
    }
    return px;
}

std::vector<XrVector3f> parse_zones(std::string_view text) {
    std::vector<XrVector3f> out;
    std::istringstream in{std::string(text)};
    for (std::string line; std::getline(in, line) && out.size() < kMaxZones;) {
        std::istringstream l(line);
        l.imbue(std::locale::classic());
        XrVector3f p{};
        if (l >> p.x >> p.y >> p.z && std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z)) out.push_back(p);
    }
    return out;
}

std::string zones_text(const std::vector<XrVector3f>& zones) {
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << std::fixed << std::setprecision(4);
    for (const XrVector3f& p : zones) out << p.x << ' ' << p.y << ' ' << p.z << '\n';
    return out.str();
}

int pick_zone(const XrVector3f& origin, const XrVector3f& dir, const std::vector<XrVector3f>& zones, float max_deg,
              float& deg) {
    int best = -1;
    float best_deg = max_deg;
    const float len = std::hypot(dir.x, dir.y, dir.z);
    for (std::size_t i = 0; i < zones.size(); ++i) {
        const XrVector3f to{zones[i].x - origin.x, zones[i].y - origin.y, zones[i].z - origin.z};
        const float d = std::hypot(to.x, to.y, to.z);
        if (d < 1e-4f || len < 1e-6f) continue;
        const float c = (to.x * dir.x + to.y * dir.y + to.z * dir.z) / (d * len);
        const float a = std::acos(std::clamp(c, -1.0f, 1.0f)) * 57.29578f;
        if (a <= best_deg) {
            best = static_cast<int>(i);
            best_deg = a;
        }
    }
    deg = best >= 0 ? best_deg : 0.0f;
    return best;
}

std::map<std::string, std::string> parse_settings_file(std::string_view text) {
    if (text.starts_with("\xef\xbb\xbf")) text.remove_prefix(3);
    std::map<std::string, std::string> out;
    std::istringstream in{std::string(text)};
    for (std::string line; std::getline(in, line);) {
        const std::string_view l = trim(line);
        const std::size_t eq = l.find('=');
        if (l.empty() || l.front() == '#' || eq == std::string_view::npos) continue;
        std::string_view value = trim(l.substr(eq + 1));
        if (value.size() >= 2 && value.front() == '"' && value.back() == '"') value = value.substr(1, value.size() - 2);
        if (const std::string_view name = trim(l.substr(0, eq)); !name.empty()) out[std::string(name)] = value;
    }
    return out;
}

void HoldRepeat::press(int id, double t) {
    release(id);
    held_.push_back({id, {t, t}});
}

void HoldRepeat::release(int id) {
    std::erase_if(held_, [id](const auto& h) { return h.first == id; });
}

std::vector<int> HoldRepeat::due(double t) {
    std::vector<int> out;
    if (hold_s_ <= 0 || rate_ <= 0) return out;
    for (auto& [id, h] : held_) {
        if (t - h.press < hold_s_) continue;
        const double next = h.last == h.press ? h.press + hold_s_ : h.last + 1.0 / rate_;
        if (t + 1e-9 < next) continue;
        h.last = t;
        out.push_back(id);
    }
    return out;
}

XrQuaternionf turn(const XrQuaternionf& q, float yaw_deg, float pitch_deg) {
    const float y = yaw_deg * 3.14159265f / 360.0f, p = pitch_deg * 3.14159265f / 360.0f; // half angles
    const XrQuaternionf r = multiply(q, multiply({0, std::sin(y), 0, std::cos(y)}, {std::sin(p), 0, 0, std::cos(p)}));
    const float n = std::sqrt(r.x * r.x + r.y * r.y + r.z * r.z + r.w * r.w);
    return n > 0 ? XrQuaternionf{r.x / n, r.y / n, r.z / n, r.w / n} : q;
}

XrQuaternionf look_rotation(const XrVector3f& forward, const XrVector3f& up) {
    const auto norm = [](XrVector3f v) {
        const float n = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
        return n > 0 ? XrVector3f{v.x / n, v.y / n, v.z / n} : XrVector3f{0, 0, 0};
    };
    const auto cross = [](const XrVector3f& a, const XrVector3f& b) {
        return XrVector3f{a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
    };
    const XrVector3f z = norm({-forward.x, -forward.y, -forward.z});
    XrVector3f x = norm(cross(up, z));
    if (x.x == 0 && x.y == 0 && x.z == 0) x = norm(cross({0, 0, 1}, z)); // looking straight along `up`
    const XrVector3f y = cross(z, x);
    // Rotation matrix with columns x, y, z -> quaternion.
    const float m00 = x.x, m11 = y.y, m22 = z.z;
    XrQuaternionf q{};
    const float tr = m00 + m11 + m22;
    if (tr > 0) {
        const float s = std::sqrt(tr + 1.0f) * 2;
        q = {(y.z - z.y) / s, (z.x - x.z) / s, (x.y - y.x) / s, 0.25f * s};
    } else if (m00 > m11 && m00 > m22) {
        const float s = std::sqrt(1.0f + m00 - m11 - m22) * 2;
        q = {0.25f * s, (y.x + x.y) / s, (z.x + x.z) / s, (y.z - z.y) / s};
    } else if (m11 > m22) {
        const float s = std::sqrt(1.0f + m11 - m00 - m22) * 2;
        q = {(y.x + x.y) / s, 0.25f * s, (z.y + y.z) / s, (z.x - x.z) / s};
    } else {
        const float s = std::sqrt(1.0f + m22 - m00 - m11) * 2;
        q = {(z.x + x.z) / s, (z.y + y.z) / s, 0.25f * s, (x.y - y.x) / s};
    }
    const float n = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
    return n > 0 ? XrQuaternionf{q.x / n, q.y / n, q.z / n, q.w / n} : XrQuaternionf{0, 0, 0, 1};
}

XrVector3f EyeSmoother::filter(const XrVector3f& dir, double t, double min_cutoff_hz, double beta) {
    if (!init_) {
        init_ = true;
        x_ = dir;
        dx_ = {0, 0, 0};
        t_ = t;
        return dir;
    }
    const double dt = t - t_;
    if (dt <= 0) return x_;
    t_ = t;
    const auto alpha = [dt](double cutoff) {
        const double tau = 1.0 / (2.0 * 3.14159265358979 * cutoff);
        return static_cast<float>(1.0 / (1.0 + tau / dt));
    };
    const float ad = alpha(1.0);
    const XrVector3f d{static_cast<float>((dir.x - x_.x) / dt), static_cast<float>((dir.y - x_.y) / dt),
                       static_cast<float>((dir.z - x_.z) / dt)};
    dx_ = {dx_.x + ad * (d.x - dx_.x), dx_.y + ad * (d.y - dx_.y), dx_.z + ad * (d.z - dx_.z)};
    const double speed = std::sqrt(dx_.x * dx_.x + dx_.y * dx_.y + dx_.z * dx_.z);
    const float a = alpha(min_cutoff_hz + beta * speed);
    x_ = {x_.x + a * (dir.x - x_.x), x_.y + a * (dir.y - x_.y), x_.z + a * (dir.z - x_.z)};
    const float n = std::sqrt(x_.x * x_.x + x_.y * x_.y + x_.z * x_.z);
    if (n > 0) x_ = {x_.x / n, x_.y / n, x_.z / n};
    return x_;
}

LongPress::Event LongPress::update(bool left, bool right, double t) {
    const bool down[2] = {left, right};
    for (int h = 0; h < 2; ++h) {
        if (!down[h])
            start_[h] = -1;
        else if (start_[h] < 0)
            start_[h] = t;
    }
    if (!left && !right) {
        fired_ = false;
        return Event::None;
    }
    if (fired_) return Event::None;
    const int first = !left ? 1 : !right ? 0 : (start_[0] <= start_[1] ? 0 : 1);
    if (t - start_[first] < hold_s_) return Event::None;
    fired_ = true;
    if (left && right && std::fabs(start_[0] - start_[1]) <= both_s_) return Event::Both;
    return first == 0 ? Event::Left : Event::Right;
}

GazeHand toggled(GazeHand g, LongPress::Event e) {
    switch (e) {
    case LongPress::Event::Left: return {true, 0};
    case LongPress::Event::Right: return {true, 1};
    case LongPress::Event::Both: return {!g.on, g.hand};
    case LongPress::Event::None: break;
    }
    return g;
}

XrVector3f rotate(const XrQuaternionf& q, const XrVector3f& v) {
    // v + 2w (u x v) + 2 u x (u x v), u = (x, y, z)
    const XrVector3f t{2 * (q.y * v.z - q.z * v.y), 2 * (q.z * v.x - q.x * v.z), 2 * (q.x * v.y - q.y * v.x)};
    return {v.x + q.w * t.x + (q.y * t.z - q.z * t.y), v.y + q.w * t.y + (q.z * t.x - q.x * t.z),
            v.z + q.w * t.z + (q.x * t.y - q.y * t.x)};
}

XrPosef compose(const XrPosef& a, const XrPosef& b) {
    XrQuaternionf q = multiply(a.orientation, b.orientation);
    const float n = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
    if (n > 0) q = {q.x / n, q.y / n, q.z / n, q.w / n};
    const XrVector3f p = rotate(a.orientation, b.position);
    XrPosef out;
    out.orientation = q;
    out.position = {a.position.x + p.x, a.position.y + p.y, a.position.z + p.z};
    return out;
}

AimLock::Event AimLock::update(bool in_use, double t) {
    if (timeout_s_ <= 0) return Event::None;
    if (in_use) {
        last_ = t;
        if (!locked_) {
            locked_ = true;
            return Event::Lock;
        }
        return Event::None;
    }
    if (locked_ && t - last_ >= timeout_s_) {
        locked_ = false;
        return Event::Unlock;
    }
    return Event::None;
}

bool AimLock::release() {
    const bool was = locked_;
    locked_ = false;
    return was;
}

XrPosef gaze_aim_pose(const XrPosef& head, float drop_m, float converge_m) {
    // In the head frame: origin (0, -drop, 0), direction to (0, 0, -converge) = -z tilted up about +x.
    const float half = 0.5f * std::atan2(drop_m, converge_m);
    XrQuaternionf q = multiply(head.orientation, {std::sin(half), 0.0f, 0.0f, std::cos(half)});
    const float n = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
    if (n > 0) q = {q.x / n, q.y / n, q.z / n, q.w / n};
    const XrVector3f down = rotate(head.orientation, {0.0f, -drop_m, 0.0f});
    XrPosef out;
    out.orientation = q;
    out.position = {head.position.x + down.x, head.position.y + down.y, head.position.z + down.z};
    return out;
}

} // namespace vrknob::xrlayer
