// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop

#pragma once
// Parser for an aircraft's VR configuration (<acf stem>_vrconfig.txt), the parts VRKnob uses:
//
//   BEGIN_MANIP <type> <commands/datarefs as in the OBJ>
//       HOLD_MANIP            the control is spring-loaded / must be held (e.g. starter key)
//       DEG_PER_ACTION <deg>  VR hand rotation per command (parsed, not used)
//       YOKE_MANIP_TRANSLATE  ... (parsed as present, not used)
//   END_MANIP
//   BEGIN_TELEPORT_HOTSPOT ... END_TELEPORT_HOTSPOT   (counted, not used)

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace vrknob {

struct VrManipHint {
    std::string signature; ///< "<type> <bindings...>", comparable with manip_signature()
    bool hold = false;
    std::optional<double> deg_per_action;
    bool yoke_translate = false;
    int line = 0;
};

struct VrConfig {
    std::vector<VrManipHint> manips;
    int teleport_hotspots = 0;
};

/// Lenient: unknown lines are ignored, problems go to `warnings`. Returns false only if the
/// header ("A / 1100 / VRCONFIG") is missing.
bool parse_vrconfig(std::string_view text, VrConfig& out, std::vector<std::string>& warnings);

} // namespace vrknob
