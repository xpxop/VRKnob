// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop

#include "vrknob/encoder.h"

#include <algorithm>
#include <cmath>

namespace vrknob {

namespace {
/// A pause longer than this ends a "sequence": the next press has no reference interval.
constexpr double kSequenceGap = 1.5;
} // namespace

EncoderParams encoder_params(const Settings& s, const ControlConfig& c) {
    EncoderParams p;
    p.bounce_max_s = c.bounce_max_s.value_or(s.bounce_max_s);
    p.bounce_ratio = c.bounce_ratio.value_or(s.bounce_ratio);
    p.reverse_window_s = c.reverse_window_s.value_or(s.reverse_window_s);
    p.accel_cutoff1_hz = c.accel_cutoff1_hz.value_or(s.accel_cutoff1_hz);
    p.accel_cutoff2_hz = c.accel_cutoff2_hz.value_or(s.accel_cutoff2_hz);
    p.accel_rate1_hz = c.accel_rate1_hz.value_or(s.accel_rate1_hz);
    p.accel_rate2_hz = c.accel_rate2_hz.value_or(s.accel_rate2_hz);
    p.hold_fast_s = c.hold_fast_s.value_or(s.hold_fast_s);
    p.hold_rate_hz = c.hold_rate_hz.value_or(s.hold_rate_hz);
    return p;
}

int EncoderFilter::click(double now, bool cw, const EncoderParams& p, const char** why) {
    if (why) *why = nullptr;
    const double raw_gap = last_raw_ >= 0 ? now - last_raw_ : 1e9;
    last_raw_ = now;

    if (has_last_) {
        const double dt = now - last_time_;
        const bool same = cw == last_cw_;
        const double reference = same && dt <= kSequenceGap && accepted_gap_ > 0 ? accepted_gap_ : 1e9;
        if (same && raw_gap < p.bounce_max_s && raw_gap < p.bounce_ratio * reference) {
            if (why) *why = "bounce";
            return 0;
        }
        if (!same && dt < p.reverse_window_s) {
            if (why) *why = "reverse";
            return 0;
        }
        accepted_gap_ = same && dt <= kSequenceGap ? dt : 0;
        const bool accel = p.accel_cutoff1_hz > 0;
        if (same && accel && dt < 2.0 / p.accel_cutoff1_hz)
            interval_ = interval_ > 0 ? 0.5 * interval_ + 0.5 * dt : dt; // smoothed
        else
            interval_ = 0; // reversal or pause: start with single clicks again
    }
    has_last_ = true;
    last_cw_ = cw;
    last_time_ = now;
    held_since_ = now;
    hold_started_ = false;

    const double hz = click_hz();
    const int old = level_;
    level_ = p.accel_cutoff1_hz <= 0 || hz < p.accel_cutoff1_hz ? 0
             : p.accel_cutoff2_hz > p.accel_cutoff1_hz && hz >= p.accel_cutoff2_hz ? 2
                                                                                   : 1;
    if (level_ == 0) return 1;
    if (old == 0) phase_ = 0; // start driving: the first driven step comes from tick()
    return 0;
}

int EncoderFilter::tick(double now, const EncoderParams& p) {
    const double dt = last_tick_ < 0 ? 0 : std::max(0.0, now - last_tick_);
    last_tick_ = now;

    double rate = 0;
    if (level_ > 0) {
        if (now - last_time_ > 1.0 / p.accel_cutoff1_hz) {
            level_ = 0; // clicks slowed down or stopped
            interval_ = 0;
        } else {
            rate = level_ == 2 ? p.accel_rate2_hz : p.accel_rate1_hz;
            if (phase_ == 0) phase_ = 1; // fire right away when driving starts
        }
    }
    if (rate == 0 && held_since_ >= 0 && p.hold_rate_hz > 0 && now - held_since_ > p.hold_fast_s) {
        rate = p.hold_rate_hz;
        if (!hold_started_) {
            hold_started_ = true;
            phase_ = 1;
        }
    }
    if (rate <= 0) {
        phase_ = 0;
        return 0;
    }
    phase_ += dt * rate;
    if (phase_ < 1) return 0;
    phase_ = std::min(phase_ - 1, 1.0); // one step per frame; no backlog after a stall
    return 1;
}

} // namespace vrknob
