// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop

#pragma once
// Joystick axis as an alternative to an encoder (user design, 2026-11-15): a self-centring stick
// axis drives cw/ccw (another one cw2/ccw2). Deflection beyond the deadzone becomes a click rate,
// linear up to max_rate_hz at full deflection, optionally with expo (finer near the centre).
// Positive deflection = cw, negative = ccw (invert swaps). Steps are paced per frame like the
// encoder's acceleration, so at most one step per frame.

#include "vrknob/settings.h"

namespace vrknob {

/// Signed click rate (Hz) for a raw axis value (0..1, centre 0.5): > 0 = cw, < 0 = ccw.
double axis_rate(double raw, const AxisSettings& a, double max_rate_hz);

/// Paces axis steps: returns +1 (cw), -1 (ccw) or 0 for this frame.
class AxisStepper {
public:
    int tick(double now, double rate_hz);
    void reset() { *this = {}; }
    [[nodiscard]] bool active() const { return active_; }

private:
    double last_ = -1;
    double phase_ = 0;
    int sign_ = 0;
    bool active_ = false;
};

} // namespace vrknob
