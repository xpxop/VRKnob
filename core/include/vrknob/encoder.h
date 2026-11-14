#pragma once
// Encoder input processing for turn inputs (vrknob/cw, ccw, cw2, ccw2), one filter per channel.
// Time is passed in (seconds, monotonic) so the logic is testable.
//
// X-Plane runs a command only once per frame even if it is triggered several times, so speed is
// produced by firing steps over time (at most one per frame), never by bursts:
//
//  - debounce: a click in the same direction closer than `debounce_s` to the previous accepted
//    click is dropped (bouncing contacts). 0 = off.
//  - reverse jitter: a click in the opposite direction within `reverse_window_s` of the previous
//    accepted click is dropped (an encoder "ticking back" while spinning). 0 = off.
//  - stepped acceleration (user design, 2026-11-14), from the smoothed click rate:
//      rate < accel_cutoff1_hz                  every click fires one step
//      accel_cutoff1_hz <= rate < cutoff2       clicks are not fired themselves; the knob is
//                                               driven at accel_rate1_hz
//      rate >= accel_cutoff2_hz                 driven at accel_rate2_hz
//    Driving stops when no click came for 1 / accel_cutoff1_hz (the clicks slowed down or
//    stopped) or the direction changes. accel_cutoff1_hz = 0 turns acceleration off.
//  - auto-repeat: while a turn command is held (a plain button bound to cw/ccw), steps fire at
//    `repeat_hz` after `repeat_delay_s`. repeat_hz 0 = off.

#include "vrknob/profile.h"
#include "vrknob/settings.h"

namespace vrknob {

struct EncoderParams {
    double debounce_s = 0, reverse_window_s = 0;
    double accel_cutoff1_hz = 0, accel_cutoff2_hz = 0, accel_rate1_hz = 0, accel_rate2_hz = 0;
    double repeat_delay_s = 0.4, repeat_hz = 0;
};

/// Global settings with the control's profile overrides applied.
EncoderParams encoder_params(const Settings& s, const ControlConfig& c);

class EncoderFilter {
public:
    /// A click (turn command begin). Returns how many steps to fire now (0 or 1): 0 if the click
    /// was dropped (`why` = "debounce" / "reverse jitter") or if acceleration is driving the knob
    /// (`why` = nullptr then).
    int click(double now, bool cw, const EncoderParams& p, const char** why = nullptr);
    /// Once per frame: steps due from acceleration driving or auto-repeat (0 or 1).
    int tick(double now, const EncoderParams& p);
    /// Turn command released (ends auto-repeat).
    void release() { held_since_ = -1; }
    void reset() { *this = {}; }

    [[nodiscard]] bool cw() const { return last_cw_; }
    /// 0 = single clicks, 1 / 2 = acceleration level driving the knob.
    [[nodiscard]] int level() const { return level_; }
    /// Smoothed click rate in Hz (0 if unknown).
    [[nodiscard]] double click_hz() const { return interval_ > 0 ? 1.0 / interval_ : 0.0; }
    [[nodiscard]] bool repeating() const { return held_since_ >= 0 && repeat_started_; }

private:
    bool has_last_ = false;
    bool last_cw_ = true;
    double last_time_ = 0;
    double interval_ = 0;     ///< smoothed same-direction click interval, 0 = none yet
    int level_ = 0;
    double phase_ = 0;        ///< step accumulator for driving / repeat
    double last_tick_ = -1;
    double held_since_ = -1;
    bool repeat_started_ = false;
};

} // namespace vrknob
