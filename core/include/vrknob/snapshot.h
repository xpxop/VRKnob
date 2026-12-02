// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop

#pragma once
// Diagnostics snapshot (command vrknob/snapshot): the sim state VRKnob saw, so a problem can be
// reproduced offline with `obj8dump <acf> --snapshot <file>`.
//
// Text format, one item per line ('#' starts a comment):
//   version 1.0.0 (4b03037)
//   acf C:/X-Plane 12/Aircraft/.../a321.acf
//   head <pilots_head_x> <y> <z> <psi> <the>
//   gaze <psi> <the>                     (eye tracking: direction of the eye gaze ray, aircraft frame)
//   value <dataref[idx]> <number>
//   missing <dataref[idx]>              (did not exist in the sim; read as 0)

#include "vrknob/obj8.h"

#include <array>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace vrknob {

struct Snapshot {
    std::string version, acf;
    std::optional<std::array<double, 5>> head; ///< x y z (m, CG-relative) psi the (deg)
    std::optional<std::array<double, 2>> gaze; ///< eye gaze direction psi the (deg), replaces the head's
    std::map<std::string, double> values;       ///< by DataRef::to_string()
    std::vector<std::string> missing;
};

std::string snapshot_text(const Snapshot& s);
/// Lenient: unknown or malformed lines are reported in `warnings` and skipped.
Snapshot parse_snapshot(std::string_view text, std::vector<std::string>& warnings);
/// Values of the snapshot (0 for datarefs it doesn't list).
ValueFn snapshot_values(const Snapshot& s);

} // namespace vrknob
