#pragma once
// Pure helpers of the OpenXR layer (no loader, no runtime): unit-tested on the host.

#include "vrknob/xr_bridge.h"

#include <openxr/openxr.h>

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace vrknob::xrlayer {

/// True if the layer adds its aim-pose bindings to this interaction profile: hand controllers
/// (they all have /input/aim/pose), not the eye-gaze profile or body trackers.
bool profile_wants_aim(std::string_view profile);

/// The app's suggested bindings plus `aim` bound to left_aim and right_aim (/user/hand/x/input/aim/pose).
std::vector<XrActionSuggestedBinding> with_aim_bindings(const XrActionSuggestedBinding* app, std::size_t count,
                                                        XrAction aim, XrPath left_aim, XrPath right_aim);

/// The app's action sets plus `own` (not added twice).
std::vector<XrActionSet> with_action_set(const XrActionSet* app, std::size_t count, XrActionSet own);

/// The app's active action sets plus `own` for all subaction paths (not added twice).
std::vector<XrActiveActionSet> with_active_set(const XrActiveActionSet* app, std::size_t count, XrActionSet own);

/// XrPosef -> bridge pose.
XrBridgePose to_bridge(const XrPosef& p);

/// True if the location has a valid position and orientation.
bool location_valid(XrSpaceLocationFlags flags);

/// Copies `text` into a fixed char array (truncated, always terminated).
void copy_text(char* out, std::size_t size, std::string_view text);

/// Adds `profile` to a ' '-separated list unless it is there already.
void add_word(std::string& list, std::string_view word);

} // namespace vrknob::xrlayer
