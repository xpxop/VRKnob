// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop

#pragma once
// Encoder input processing for turn inputs (vrknob/cw, ccw, cw2, ccw2), one filter per channel.
// Time is passed in (seconds, monotonic) so the logic is testable; tick() runs once per frame.
//
// X-Plane runs a command only once per frame even if it is triggered several times, so speed is
// produced by firing steps over frames (at most one per frame), never by bursts.
//
// Each press of a turn command ("click") goes through:
//  - bounce filter: a press in the same direction is dropped if it comes less than
//    `bounce_max_s` after the previous press AND less than `bounce_ratio` times the last accepted
//    interval (no interval after a pause or reversal = always "much shorter"). Relative, so it
//    adapts at once when the turning speed changes. bounce_max_s 0 = off.
//  - reverse filter: a press in the opposite direction within `reverse_window_s` of the last
//    accepted press is dropped. 0 = off.
//  - click-rate acceleration (clean encoders): from the smoothed click rate,
//      rate < accel_cutoff1_hz      every click fires one step
//      cutoff1 <= rate < cutoff2    clicks are not fired themselves; driven at accel_rate1_hz
//      rate >= accel_cutoff2_hz     driven at accel_rate2_hz
//    Driving stops 1 / accel_cutoff1_hz after the last click or on reversal. cutoff1 0 = off.
//  - hold = fast: a press held longer than `hold_fast_s` drives the knob at `hold_rate_hz` until
//    released. Covers plain buttons bound to cw/ccw and encoders that report fast turning as one
//    long press (Thrustmaster TCA Boeing AP knob). hold_rate_hz 0 = off.
// Trace analysis behind the TCA values: project_plan.md, status log 2026-11-15.

#include "vrknob/profile.h"
#include "vrknob/settings.h"

namespace vrknob {

struct EncoderParams {
    double bounce_max_s = 0, bounce_ratio = 0.25, reverse_window_s = 0;
    double accel_cutoff1_hz = 0, accel_cutoff2_hz = 0, accel_rate1_hz = 0, accel_rate2_hz = 0;
    double hold_fast_s = 0.4, hold_rate_hz = 0;
};

/// Global settings with the control's profile overrides applied.
EncoderParams encoder_params(const Settings& s, const ControlConfig& c);

class EncoderFilter {
public:
    /// A press. Returns how many steps to fire now (0 or 1): 0 if the press was dropped (`why` =
    /// "bounce" / "reverse") or if click-rate acceleration is driving the knob (`why` = nullptr).
    int click(double now, bool cw, const EncoderParams& p, const char** why = nullptr);
    /// Once per frame: steps due from acceleration driving or a long hold (0 or 1).
    int tick(double now, const EncoderParams& p);
    /// The press ended.
    void release() { held_since_ = -1; }
    void reset() { *this = {}; }

    [[nodiscard]] bool cw() const { return last_cw_; }
    /// 0 = single clicks, 1 / 2 = click-rate acceleration level driving the knob.
    [[nodiscard]] int level() const { return level_; }
    /// Smoothed click rate in Hz (0 if unknown).
    [[nodiscard]] double click_hz() const { return interval_ > 0 ? 1.0 / interval_ : 0.0; }
    /// True while a long hold drives the knob.
    [[nodiscard]] bool holding() const { return held_since_ >= 0 && hold_started_; }

private:
    bool has_last_ = false;   ///< an accepted press exists
    bool last_cw_ = true;
    double last_time_ = 0;    ///< last accepted press
    double last_raw_ = -1;    ///< last press, accepted or not
    double accepted_gap_ = 0; ///< last accepted same-direction interval, 0 = none (pause/reversal)
    double interval_ = 0;     ///< smoothed interval for click-rate acceleration, 0 = none
    int level_ = 0;
    double phase_ = 0;        ///< step accumulator for driving
    double last_tick_ = -1;
    double held_since_ = -1;
    bool hold_started_ = false;
};

} // namespace vrknob
