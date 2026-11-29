// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop

#include "vrknob/axis.h"

#include <algorithm>
#include <cmath>

namespace vrknob {

double axis_rate(double raw, const AxisSettings& a, double max_rate_hz) {
    double d = std::clamp((raw - 0.5) * 2.0, -1.0, 1.0); // -1..1
    if (a.invert) d = -d;
    const double dz = std::clamp(a.deadzone, 0.0, 0.95);
    const double mag = std::abs(d);
    if (mag <= dz) return 0.0;
    const double x = (mag - dz) / (1.0 - dz);                 // 0..1 beyond the deadzone
    const double e = std::clamp(a.expo, 0.0, 1.0);
    const double y = (1.0 - e) * x + e * x * x * x;           // linear .. cubic
    return std::copysign(y * std::max(0.0, max_rate_hz), d);
}

int AxisStepper::tick(double now, double rate) {
    const double dt = last_ < 0 ? 0 : std::max(0.0, now - last_);
    last_ = now;
    const int sign = rate > 0 ? 1 : (rate < 0 ? -1 : 0);
    if (sign == 0) {
        phase_ = 0;
        sign_ = 0;
        active_ = false;
        return 0;
    }
    if (sign != sign_) { // start (or reverse): first step right away
        sign_ = sign;
        phase_ = 1;
        active_ = true;
    } else {
        phase_ += dt * std::abs(rate);
    }
    if (phase_ < 1) return 0;
    phase_ = std::min(phase_ - 1, 1.0); // one step per frame, no backlog
    return sign;
}

} // namespace vrknob
