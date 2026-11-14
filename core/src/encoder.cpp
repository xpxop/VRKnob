#include "vrknob/encoder.h"

#include <algorithm>
#include <cmath>

namespace vrknob {

EncoderParams encoder_params(const Settings& s, const ControlConfig& c) {
    EncoderParams p;
    p.debounce_s = c.debounce_s.value_or(s.debounce_s);
    p.reverse_window_s = c.reverse_window_s.value_or(s.reverse_window_s);
    p.accel_cutoff1_hz = c.accel_cutoff1_hz.value_or(s.accel_cutoff1_hz);
    p.accel_cutoff2_hz = c.accel_cutoff2_hz.value_or(s.accel_cutoff2_hz);
    p.accel_rate1_hz = c.accel_rate1_hz.value_or(s.accel_rate1_hz);
    p.accel_rate2_hz = c.accel_rate2_hz.value_or(s.accel_rate2_hz);
    p.repeat_delay_s = c.repeat_delay_s.value_or(s.repeat_delay_s);
    p.repeat_hz = c.repeat_hz.value_or(s.repeat_hz);
    return p;
}

int EncoderFilter::click(double now, bool cw, const EncoderParams& p, const char** why) {
    if (why) *why = nullptr;
    if (has_last_) {
        const double dt = now - last_time_;
        if (cw == last_cw_ && dt < p.debounce_s) {
            if (why) *why = "debounce";
            return 0;
        }
        if (cw != last_cw_ && dt < p.reverse_window_s) {
            if (why) *why = "reverse jitter";
            return 0;
        }
        const bool accel = p.accel_cutoff1_hz > 0;
        if (cw == last_cw_ && accel && dt < 2.0 / p.accel_cutoff1_hz)
            interval_ = interval_ > 0 ? 0.5 * interval_ + 0.5 * dt : dt; // smoothed
        else
            interval_ = 0; // reversal or pause: start with single clicks again
    }
    has_last_ = true;
    last_cw_ = cw;
    last_time_ = now;
    held_since_ = now;
    repeat_started_ = false;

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
    if (rate == 0 && held_since_ >= 0 && p.repeat_hz > 0 && now - held_since_ >= p.repeat_delay_s) {
        rate = p.repeat_hz;
        if (!repeat_started_) {
            repeat_started_ = true;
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
