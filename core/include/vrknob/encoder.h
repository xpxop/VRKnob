#pragma once
// Encoder input processing for turn inputs (vrknob/cw, ccw, cw2, ccw2), one filter per channel.
// Time is passed in (seconds, monotonic) so the logic is testable.
//
//  - debounce: a click in the same direction closer than `debounce_s` to the previous accepted
//    click is dropped (bouncing contacts). 0 = off.
//  - reverse jitter: a click in the opposite direction within `reverse_window_s` of the previous
//    accepted click is dropped (a cheap encoder "ticking back" while spinning). 0 = off.
//  - acceleration: the interval between same-direction clicks is smoothed; at or above
//    `accel_slow_s` the step multiplier is 1, at or below `accel_fast_s` it is `accel_max`,
//    linear in between. accel_max <= 1 = off.
//  - auto-repeat: while a turn command is held (a plain button bound to cw/ccw), steps repeat
//    at `repeat_hz` after `repeat_delay_s`. repeat_hz 0 = off.

#include "vrknob/profile.h"
#include "vrknob/settings.h"

namespace vrknob {

struct EncoderParams {
    double debounce_s = 0, reverse_window_s = 0;
    double accel_slow_s = 0.15, accel_fast_s = 0.05, accel_max = 1;
    double repeat_delay_s = 0.4, repeat_hz = 0;
};

/// Global settings with the control's profile overrides applied.
EncoderParams encoder_params(const Settings& s, const ControlConfig& c);

class EncoderFilter {
public:
    /// A click (turn command begin), `cw` = direction. Returns the step multiplier, or 0 if the
    /// click is dropped. Also starts the auto-repeat timer.
    /// `why` (optional) receives "debounce" or "reverse jitter" for dropped clicks.
    double click(double now, bool cw, const EncoderParams& p, const char** why = nullptr);
    /// Called while the turn command is held; returns how many repeat steps are due now.
    int held(double now, const EncoderParams& p);
    /// Turn command released.
    void release() { held_since_ = -1; }
    void reset() { *this = {}; }

private:
    bool has_last_ = false;
    bool last_cw_ = true;
    double last_time_ = 0;
    double interval_ = 0; ///< smoothed same-direction interval, 0 = none yet
    double held_since_ = -1;
    int repeats_ = 0;
};

} // namespace vrknob
