// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop

#include "layer_logic.h"

#include <algorithm>
#include <cstring>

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

BoundInput bound_input(std::string_view path) {
    BoundInput b;
    std::string_view rest;
    if (path.starts_with("/user/hand/left/input/")) {
        b.hand = 0;
        rest = path.substr(22);
    } else if (path.starts_with("/user/hand/right/input/")) {
        b.hand = 1;
        rest = path.substr(23);
    } else {
        return {};
    }
    auto is = [&](std::string_view id, std::initializer_list<std::string_view> comps) {
        if (rest == id) return true;
        for (std::string_view c : comps)
            if (rest.size() == id.size() + 1 + c.size() && rest.starts_with(id) && rest[id.size()] == '/' &&
                rest.ends_with(c))
                return true;
        return false;
    };
    if (is("a", {"click"}) || is("x", {"click"})) b.input = kXrLower;
    else if (is("b", {"click"}) || is("y", {"click"})) b.input = kXrUpper;
    else if (is("thumbstick", {"click"}) && rest != "thumbstick") b.input = kXrStickClick;
    else if (is("thumbstick", {"x", "y"})) b.input = kXrStick;
    else if (is("trigger", {"value", "click"})) b.input = kXrTrigger;
    else if (is("squeeze", {"value", "click", "force"})) b.input = kXrGrip;
    if (b.input < 0) b.hand = -1;
    return b;
}

const char* input_name(int input) {
    switch (input) {
    case kXrUpper: return "upper (B/Y)";
    case kXrLower: return "lower (A/X)";
    case kXrStickClick: return "stick click";
    case kXrTrigger: return "trigger";
    case kXrGrip: return "grip";
    case kXrStick: return "thumbstick";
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

} // namespace vrknob::xrlayer
