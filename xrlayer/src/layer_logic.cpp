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

} // namespace vrknob::xrlayer
