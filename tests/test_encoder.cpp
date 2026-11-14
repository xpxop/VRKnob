#include "vrknob/encoder.h"

#include <doctest/doctest.h>

#include <string>

using namespace vrknob;

namespace {

EncoderParams params() {
    EncoderParams p;
    p.debounce_s = 0.01;
    p.reverse_window_s = 0.05;
    p.accel_cutoff1_hz = 8;
    p.accel_cutoff2_hz = 15;
    p.accel_rate1_hz = 20;
    p.accel_rate2_hz = 40;
    p.repeat_delay_s = 0.4;
    p.repeat_hz = 40;
    return p;
}

/// Simulates `seconds` of 60 fps frames with an encoder clicking at `click_hz` (each click is a
/// short press: begin + release). Returns the number of steps fired.
int spin(EncoderFilter& f, const EncoderParams& p, double& t, double seconds, double click_hz, bool cw = true,
         int* max_per_frame = nullptr) {
    const double frame = 1.0 / 60;
    double next_click = t;
    int steps = 0;
    for (const double end = t + seconds; t < end; t += frame) {
        int in_frame = 0;
        while (click_hz > 0 && next_click <= t) {
            in_frame += f.click(next_click, cw, p);
            f.release();
            next_click += 1.0 / click_hz;
        }
        in_frame += f.tick(t, p);
        steps += in_frame;
        if (max_per_frame) *max_per_frame = std::max(*max_per_frame, in_frame);
    }
    return steps;
}

} // namespace

TEST_CASE("encoder: slow clicks fire one step each") {
    EncoderFilter f;
    const auto p = params();
    double t = 0;
    CHECK(spin(f, p, t, 2.0, 4) == 8); // 4 Hz < cutoff 1
    CHECK(f.level() == 0);
}

TEST_CASE("encoder: level 1 and level 2 drive the knob at fixed rates, one step per frame") {
    const auto p = params();
    {
        EncoderFilter f;
        double t = 0;
        int max_frame = 0;
        const int steps = spin(f, p, t, 2.0, 10, true, &max_frame); // 10 Hz: level 1 (20 steps/s)
        CHECK(f.level() == 1);
        CHECK(steps >= 36);
        CHECK(steps <= 44);
        CHECK(max_frame == 1);
    }
    {
        EncoderFilter f;
        double t = 0;
        int max_frame = 0;
        const int steps = spin(f, p, t, 2.0, 25, true, &max_frame); // 25 Hz: level 2 (40 steps/s)
        CHECK(f.level() == 2);
        CHECK(steps >= 72);
        CHECK(steps <= 84);
        CHECK(max_frame == 1);
    }
}

TEST_CASE("encoder: driving stops soon after the clicks stop, and on reversal") {
    const auto p = params();
    EncoderFilter f;
    double t = 0;
    spin(f, p, t, 1.0, 25);
    REQUIRE(f.level() == 2);
    // No more clicks: at most 1/cutoff1 = 125 ms of driving (~5 steps at 40 Hz), then nothing.
    const int tail = spin(f, p, t, 0.5, 0);
    CHECK(tail <= 6);
    CHECK(f.level() == 0);
    CHECK(spin(f, p, t, 0.5, 0) == 0);

    // Spinning cw fast, then a deliberate ccw click: back to single clicks, now ccw.
    spin(f, p, t, 1.0, 25);
    REQUIRE(f.level() == 2);
    t += 0.1;
    CHECK(f.click(t, false, p) == 1);
    CHECK(f.level() == 0);
    CHECK_FALSE(f.cw());
}

TEST_CASE("encoder: debounce and reverse jitter") {
    EncoderFilter f;
    const auto p = params();
    const char* why = nullptr;
    CHECK(f.click(0.0, true, p) == 1);
    CHECK(f.click(0.005, true, p, &why) == 0); // bounce
    CHECK(std::string(why) == "debounce");
    CHECK(f.click(0.03, false, p, &why) == 0); // reverse tick while spinning
    CHECK(std::string(why) == "reverse jitter");
    CHECK(f.click(0.2, false, p, &why) == 1);  // a real reversal
    CHECK(why == nullptr);

    EncoderParams off = p;
    off.debounce_s = off.reverse_window_s = off.accel_cutoff1_hz = 0;
    EncoderFilter g;
    CHECK(g.click(0.0, true, off) == 1);
    CHECK(g.click(0.001, false, off) == 1);
    CHECK(g.click(0.002, true, off) == 1);
}

TEST_CASE("encoder: auto-repeat while a turn button is held") {
    const auto p = params();
    EncoderFilter f;
    CHECK(f.click(0.0, true, p) == 1);
    int steps = 0;
    double t = 0;
    for (; t < 0.39; t += 1.0 / 60) steps += f.tick(t, p);
    CHECK(steps == 0); // before the delay
    for (; t < 1.4; t += 1.0 / 60) steps += f.tick(t, p);
    CHECK(f.repeating());
    CHECK(steps >= 38); // ~1 s at 40 Hz
    CHECK(steps <= 42);
    f.release();
    for (int i = 0; i < 30; ++i) CHECK(f.tick(t += 1.0 / 60, p) == 0);
}

TEST_CASE("encoder: profile overrides on top of the settings") {
    Settings s;
    ControlConfig c;
    auto p = encoder_params(s, c);
    CHECK(p.accel_rate2_hz == s.accel_rate2_hz);
    CHECK(p.repeat_hz == s.repeat_hz);
    c.accel_cutoff1_hz = 0;
    c.repeat_hz = 20;
    c.reverse_window_s = 0;
    p = encoder_params(s, c);
    CHECK(p.accel_cutoff1_hz == 0);
    CHECK(p.repeat_hz == 20);
    CHECK(p.reverse_window_s == 0);
    CHECK(p.debounce_s == s.debounce_s);
}
