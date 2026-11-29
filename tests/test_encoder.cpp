// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop

#include "vrknob/encoder.h"
#include "vrknob/paths.h"
#include "vrknob/settings_io.h"

#include <doctest/doctest.h>

#include <map>
#include <sstream>
#include <string>
#include <vector>

using namespace vrknob;

namespace {

EncoderParams clean() { // a clean encoder: default preset values
    return encoder_params(Settings{}, ControlConfig{});
}

EncoderParams tca() {
    Settings s;
    apply_encoder_preset(s, EncoderPreset::TcaBoeing);
    return encoder_params(s, ControlConfig{});
}

/// Simulates `seconds` of 60 fps frames with an encoder clicking at `click_hz` (short presses).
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

struct TraceEvent {
    int gesture = 0;
    double t = 0; ///< seconds
    bool cw = true;
    bool press = true;
};

std::vector<TraceEvent> load_trace(const char* path) {
    std::vector<TraceEvent> out;
    const auto text = read_text_file(path);
    REQUIRE(text);
    std::istringstream in(*text);
    std::string line;
    int gesture = 0;
    while (std::getline(in, line)) {
        if (!line.starts_with("ENC ")) continue;
        std::istringstream ls(line.substr(4));
        double ms = 0;
        std::string frame, what, phase;
        ls >> ms >> frame >> what >> phase;
        if (what == "MARK") {
            gesture = std::stoi(phase);
            continue;
        }
        out.push_back({gesture, ms / 1000.0, what == "cw", phase == "press"});
    }
    return out;
}

struct Counts {
    int cw = 0, ccw = 0, dropped = 0;
};

/// Replays a trace at the recorded ~120 fps: events in order, one tick per frame.
std::map<int, Counts> replay(const std::vector<TraceEvent>& ev, const EncoderParams& p) {
    std::map<int, Counts> out;
    EncoderFilter f;
    const double frame = 1.0 / 120;
    std::size_t i = 0;
    int gesture = ev.front().gesture;
    for (double t = ev.front().t; i < ev.size() || f.holding() || f.level() > 0; t += frame) {
        for (; i < ev.size() && ev[i].t <= t; ++i) {
            gesture = ev[i].gesture;
            if (!ev[i].press) {
                f.release();
                continue;
            }
            const char* why = nullptr;
            const int n = f.click(ev[i].t, ev[i].cw, p, &why);
            (ev[i].cw ? out[gesture].cw : out[gesture].ccw) += n;
            if (why) ++out[gesture].dropped;
        }
        if (f.tick(t, p)) (f.cw() ? out[gesture].cw : out[gesture].ccw) += 1;
    }
    return out;
}

} // namespace

TEST_CASE("encoder: slow clicks fire one step each") {
    EncoderFilter f;
    double t = 0;
    CHECK(spin(f, clean(), t, 2.0, 4) == 8); // 4 Hz < cutoff 1
    CHECK(f.level() == 0);
}

TEST_CASE("encoder: click-rate levels drive the knob at fixed rates, one step per frame") {
    const auto p = clean();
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
    const auto p = clean();
    EncoderFilter f;
    double t = 0;
    spin(f, p, t, 1.0, 25);
    REQUIRE(f.level() == 2);
    CHECK(spin(f, p, t, 0.5, 0) <= 6); // <= 1/cutoff1 = 125 ms of driving
    CHECK(f.level() == 0);
    CHECK(spin(f, p, t, 0.5, 0) == 0);
    spin(f, p, t, 1.0, 25);
    t += 0.1;
    CHECK(f.click(t, false, p) == 1);
    CHECK(f.level() == 0);
    CHECK_FALSE(f.cw());
}

TEST_CASE("encoder: relative bounce filter and reverse filter") {
    EncoderParams p = clean();
    p.bounce_max_s = 0.15;
    p.bounce_ratio = 0.25;
    p.reverse_window_s = 0.05;
    p.accel_cutoff1_hz = 0;
    EncoderFilter f;
    const char* why = nullptr;
    CHECK(f.click(0.0, true, p) == 1);
    CHECK(f.click(0.1, true, p, &why) == 0); // 100 ms after a pause: bounce
    CHECK(std::string(why) == "bounce");
    CHECK(f.click(0.16, true, p, &why) == 0); // 60 ms after the bounced press: still bounce
    CHECK(f.click(1.0, true, p) == 1);
    CHECK(f.click(1.2, true, p) == 1);         // 200 ms: real
    CHECK(f.click(1.32, true, p) == 1);        // 120 ms after a 200 ms interval: real (medium speed)
    CHECK(f.click(1.345, true, p, &why) == 0); // 25 ms: bounce
    CHECK(f.click(1.36, false, p, &why) == 0); // reverse 40 ms after the last accepted press
    CHECK(std::string(why) == "reverse");
    CHECK(f.click(1.6, false, p) == 1);
}

TEST_CASE("encoder: a long press drives the knob (plain buttons and the TCA's fast turns)") {
    const auto p = clean(); // hold_fast_s 0.4, 40 steps/s
    EncoderFilter f;
    CHECK(f.click(0.0, true, p) == 1);
    int steps = 0;
    double t = 0;
    for (; t < 0.39; t += 1.0 / 60) steps += f.tick(t, p);
    CHECK(steps == 0);
    for (; t < 1.4; t += 1.0 / 60) steps += f.tick(t, p);
    CHECK(f.holding());
    CHECK(steps >= 38);
    CHECK(steps <= 42);
    f.release();
    for (int i = 0; i < 30; ++i) CHECK(f.tick(t += 1.0 / 60, p) == 0);
}

TEST_CASE("encoder presets and profile overrides") {
    Settings s;
    std::vector<std::string> w;
    REQUIRE(parse_settings(R"({ "encoder_preset": "tca_boeing", "hold_rate_hz": 60 })", s, w));
    CHECK(w.empty());
    CHECK(s.encoder_preset == EncoderPreset::TcaBoeing);
    CHECK(s.bounce_max_s == doctest::Approx(0.15));
    CHECK(s.hold_fast_s == doctest::Approx(0.13));
    CHECK(s.reverse_window_s == 0);
    CHECK(s.hold_rate_hz == 60); // explicit key beats the preset, wherever it is in the file

    ControlConfig c;
    c.hold_rate_hz = 20;
    c.bounce_ratio = 0.5;
    const auto p = encoder_params(s, c);
    CHECK(p.hold_rate_hz == 20);
    CHECK(p.bounce_ratio == 0.5);
    CHECK(p.bounce_max_s == doctest::Approx(0.15));
}

TEST_CASE("encoder: replay of the recorded TCA trace (2026-11-15)") {
    const auto ev = load_trace(VRKNOB_FIXTURES_DIR "/tca_trace_2026-11-15.txt");
    REQUIRE(ev.size() == 92); // 46 presses + 46 releases
    const auto r = replay(ev, tca());
    auto show = [&](int g) {
        const auto& c = r.at(g);
        return std::to_string(c.cw) + " cw / " + std::to_string(c.ccw) + " ccw / " + std::to_string(c.dropped) + " dropped";
    };
    for (int g = 1; g <= 7; ++g) MESSAGE("gesture " << g << ": " << show(g));
    // Slow / medium / single detents: exact (the user turned about 10 detents per gesture).
    CHECK(r.at(1).cw == 8);
    CHECK(r.at(1).ccw == 0);
    CHECK(r.at(1).dropped == 1);
    CHECK(r.at(2).ccw == 10);
    CHECK(r.at(2).cw == 0);
    CHECK(r.at(2).dropped == 2);
    CHECK(r.at(3).cw == 9);
    CHECK(r.at(3).dropped == 0);
    CHECK(r.at(7).cw == 3);
    CHECK(r.at(7).ccw == 2);
    CHECK(r.at(7).dropped == 1);
    // Fast turns arrive as long presses; the step count follows the hold time.
    CHECK(r.at(5).ccw >= 9);  // two fast ccw bursts (284 + 167 ms holds)
    CHECK(r.at(5).ccw <= 13);
    CHECK(r.at(6).cw >= 10);  // fast cw: one 384 ms hold
    CHECK(r.at(6).cw <= 13);
    CHECK(r.at(6).ccw == 5);  // the deliberate reversal
    // Gesture 4 (fast cw) arrives from the hardware as one ccw press: nothing to recover.
    CHECK(r.at(4).cw == 0);

    // The default preset (no bounce filter, 0.4 s hold) counts every bounce - and a bounce 116 ms
    // after a press even looks like 8.6 clicks/s and triggers click-rate acceleration - while fast
    // turns (holds shorter than 0.4 s) are mostly missed.
    const auto d = replay(ev, clean());
    CHECK(d.at(1).cw > r.at(1).cw);
    CHECK(d.at(2).ccw > r.at(2).ccw);
    CHECK(d.at(6).cw < r.at(6).cw);
}
