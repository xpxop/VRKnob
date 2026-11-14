#include "vrknob/encoder.h"

#include <doctest/doctest.h>

#include <string>

using namespace vrknob;

namespace {
EncoderParams params() {
    EncoderParams p;
    p.debounce_s = 0.01;
    p.reverse_window_s = 0.05;
    p.accel_slow_s = 0.15;
    p.accel_fast_s = 0.05;
    p.accel_max = 4;
    p.repeat_delay_s = 0.4;
    p.repeat_hz = 10;
    return p;
}
} // namespace

TEST_CASE("encoder: slow clicks are not accelerated, fast spinning is") {
    EncoderFilter f;
    const auto p = params();
    CHECK(f.click(0.0, true, p) == 1);
    CHECK(f.click(0.5, true, p) == 1); // slow
    CHECK(f.click(1.0, true, p) == 1);
    // Spinning: 30 ms between clicks -> the smoothed interval drops below accel_fast_s.
    double t = 2.0, m = 0;
    for (int i = 0; i < 8; ++i) m = f.click(t += 0.03, true, p);
    CHECK(m == doctest::Approx(4));
    // 100 ms intervals settle in the linear part: 1 + (0.15-0.1)/(0.1) * 3 = 2.5
    for (int i = 0; i < 12; ++i) m = f.click(t += 0.1, true, p);
    CHECK(m == doctest::Approx(2.5).epsilon(0.02));
    // A pause resets to 1.
    CHECK(f.click(t += 1.0, true, p) == 1);
}

TEST_CASE("encoder: debounce and reverse jitter") {
    EncoderFilter f;
    const auto p = params();
    CHECK(f.click(0.0, true, p) == 1);
    const char* why = "";
    CHECK(f.click(0.005, true, p, &why) == 0); // bounce
    CHECK(std::string(why) == "debounce");
    CHECK(f.click(0.03, false, p, &why) == 0); // reverse tick while spinning
    CHECK(std::string(why) == "reverse jitter");
    CHECK(f.click(0.04, true, p) > 0);     // still turning cw
    CHECK(f.click(0.2, false, p) == 1);    // a real reversal, slow enough
    CHECK(f.click(0.23, false, p) > 0);    // and continuing (30 ms later: not a bounce)

    EncoderParams off = p;
    off.debounce_s = off.reverse_window_s = 0;
    off.accel_max = 1;
    EncoderFilter g;
    CHECK(g.click(0.0, true, off) == 1);
    CHECK(g.click(0.001, false, off) == 1);
    CHECK(g.click(0.002, true, off) == 1);
}

TEST_CASE("encoder: auto-repeat while held") {
    EncoderFilter f;
    const auto p = params();
    CHECK(f.click(0.0, true, p) == 1);
    CHECK(f.held(0.2, p) == 0);  // before the delay
    CHECK(f.held(0.4, p) == 1);  // first repeat at the delay
    CHECK(f.held(0.45, p) == 0);
    CHECK(f.held(0.5, p) == 1);  // 10 Hz
    CHECK(f.held(0.8, p) == 3);  // frames can be slow: catch up
    CHECK(f.held(10.0, p) == 10); // never more than 10 at once
    f.release();
    CHECK(f.held(11.0, p) == 0);

    EncoderParams no_repeat = p;
    no_repeat.repeat_hz = 0;
    EncoderFilter g;
    g.click(0.0, true, no_repeat);
    CHECK(g.held(5.0, no_repeat) == 0);
}

TEST_CASE("encoder: profile overrides on top of the settings") {
    Settings s;
    ControlConfig c;
    auto p = encoder_params(s, c);
    CHECK(p.accel_max == s.accel_max);
    CHECK(p.repeat_hz == s.repeat_hz);
    c.accel_max = 1;
    c.repeat_hz = 20;
    c.reverse_window_s = 0;
    p = encoder_params(s, c);
    CHECK(p.accel_max == 1);
    CHECK(p.repeat_hz == 20);
    CHECK(p.reverse_window_s == 0);
    CHECK(p.debounce_s == s.debounce_s);
}
