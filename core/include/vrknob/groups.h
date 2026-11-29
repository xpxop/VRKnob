// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop

#pragma once
// Control groups for the control list ("Area | Side | Name", e.g. "Pedestal | Captain | FMC1").
//
// Automatic, for any aircraft (computed once per cockpit build):
//  - panels: controls closer than 6 cm with the same visible object behind them (ray from the pilot
//    eye through the control; aircraft authors usually split panels and instruments into objects)
//    form a group; groups of 1-2 controls join a group within 12 cm, else "Other" of their area/side;
//  - area: from the surface behind the group, turned towards the eye: facing down = Overhead,
//    facing up = Pedestal, facing sideways = Side, facing back = Glareshield (near eye level) or
//    Main panel;
//  - side: Captain / Centre / F/O from the lateral position (relative to the pilot eye's offset);
//  - name: the most common words of the labels, else a shared command token (fmc1, irs), else the
//    object name.
// The profile can rename groups (Profile::group_names, by automatic title) and move controls
// (ControlConfig::group).

#include "vrknob/aircraft.h"

#include <map>
#include <string>
#include <vector>

namespace vrknob {

struct Cockpit;

struct ControlGroup {
    std::string area, side, name;
    std::string auto_title;     ///< title before renames ("" for groups created by a control's "group")
    std::vector<int> controls;  ///< control indices, sorted by label
    [[nodiscard]] std::string title() const { return area + " | " + side + " | " + name; }
};

/// Fills cockpit.auto_groups / cockpit.auto_group (needs controls, scene and pilot eye).
void compute_groups(Cockpit& cockpit, const AircraftModel& model);

/// Builds cockpit.groups / cockpit.control_group from the automatic groups, the renames and the
/// controls' "group" overrides (call again after either changes). Empty groups are dropped.
void apply_groups(Cockpit& cockpit, const std::map<std::string, std::string>& renames);

} // namespace vrknob
