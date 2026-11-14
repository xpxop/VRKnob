#include "vrknob/encoder.h"

#include <algorithm>
#include <cmath>

namespace vrknob {

EncoderParams encoder_params(const Settings& s, const ControlConfig& c) {
    EncoderParams p;
    p.debounce_s = c.debounce_s.value_or(s.debounce_s);
    p.reverse_window_s = c.reverse_window_s.value_or(s.reverse_window_s);
    p.accel_slow_s = s.accel_slow_s;
    p.accel_fast_s = s.accel_fast_s;
    p.accel_max = c.accel_max.value_or(s.accel_max);
    p.repeat_delay_s = c.repeat_delay_s.value_or(s.repeat_delay_s);
    p.repeat_hz = c.repeat_hz.value_or(s.repeat_hz);
    return p;
}

double EncoderFilter::click(double now, bool cw, const EncoderParams& p, const char** why) {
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
        if (cw == last_cw_ && dt < 2 * p.accel_slow_s)
            interval_ = interval_ > 0 ? 0.5 * interval_ + 0.5 * dt : dt; // smoothed
        else
            interval_ = 0; // direction change or a pause: start slow again
    }
    has_last_ = true;
    last_cw_ = cw;
    last_time_ = now;
    held_since_ = now;
    repeats_ = 0;

    if (p.accel_max <= 1 || interval_ <= 0 || interval_ >= p.accel_slow_s) return 1;
    if (interval_ <= p.accel_fast_s || p.accel_slow_s <= p.accel_fast_s) return p.accel_max;
    const double t = (p.accel_slow_s - interval_) / (p.accel_slow_s - p.accel_fast_s);
    return 1 + t * (p.accel_max - 1);
}

int EncoderFilter::held(double now, const EncoderParams& p) {
    if (held_since_ < 0 || p.repeat_hz <= 0) return 0;
    const double t = now - held_since_ - p.repeat_delay_s;
    if (t < 0) return 0;
    const int due = static_cast<int>(std::floor(t * p.repeat_hz + 1e-9)) + 1; // epsilon: 0.1 s * 10 Hz is 0.999...
    const int n = std::clamp(due - repeats_, 0, 10); // never a burst after a stall
    repeats_ = due;
    return n;
}

} // namespace vrknob
