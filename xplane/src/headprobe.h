// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop

#pragma once
// Spike A: "head probe". Logs every head/camera pose source X-Plane offers so we can find out
// which one follows the VR headset and how it maps into the aircraft/OBJ frame.
//
// Commands (bind to joystick buttons or use the Plugins > VRKnob menu):
//   vrknob/headprobe/toggle  start/stop the probe (window + 5 Hz logging)
//   vrknob/headprobe/mark    log a MARK for the current target, then advance to the next target
//   vrknob/headprobe/reset   restart the target sequence at target 1
//
// Log lines start with "VRKnob: HP" (samples) and "VRKnob: MARK" (marks) for offline analysis.

#include "vrknob/aircraft.h"

#include <XPLMMenus.h>

#include <memory>

namespace vrknob::xp {

class HeadProbe {
public:
    /// Creates the commands and appends menu items to `menu` (may be nullptr).
    explicit HeadProbe(XPLMMenuID menu);
    ~HeadProbe();
    HeadProbe(const HeadProbe&) = delete;
    HeadProbe& operator=(const HeadProbe&) = delete;

    /// Gives the probe the parsed aircraft so marks can report errors against target centroids.
    void set_model(std::shared_ptr<const AircraftModel> model);
    /// Forward XPLM_MSG_ENTERED_VR / EXITING_VR.
    void on_vr_changed(bool entering);

    void toggle();
    void mark();
    void reset();

    struct Impl;

private:
    std::unique_ptr<Impl> impl_;
};

} // namespace vrknob::xp
