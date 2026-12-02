// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop

#include "vrknob/eye_gaze.h"
#include "vrknob/frames.h"
#include "vrknob/resolver.h"

#include <doctest/doctest.h>

#include <cmath>
#include <random>

using namespace vrknob;

namespace {

/// Eye gaze pose in VIEW space looking `yaw` deg right and `pitch` deg up of the head.
XrBridgePose eye_at(double yaw, double pitch) {
    // R = Ry(-yaw) * Rx(pitch): -z turns to the right for yaw > 0, up for pitch > 0.
    const double hy = deg_to_rad(-yaw) / 2, hp = deg_to_rad(pitch) / 2;
    const double cy = std::cos(hy), sy = std::sin(hy), cp = std::cos(hp), sp = std::sin(hp);
    XrBridgePose p;
    p.qw = static_cast<float>(cy * cp);
    p.qx = static_cast<float>(cy * sp);
    p.qy = static_cast<float>(sy * cp);
    p.qz = static_cast<float>(-sy * sp);
    return p;
}

double heading_of(const Vec3& d) { return rad_to_deg(std::atan2(d.x, -d.z)); }
double pitch_of(const Vec3& d) { return rad_to_deg(std::asin(d.y)); }

} // namespace

TEST_CASE("1€ filter: rest, step, jitter") {
    OneEuroFilter f;
    CHECK(f.filter(2.0, 0.0, 1.0, 0.0) == 2.0); // first sample passes
    for (int i = 1; i <= 10; ++i) CHECK(f.filter(2.0, i / 90.0, 1.0, 0.0) == doctest::Approx(2.0));

    // A step with beta 0 is a plain low-pass with the minimum cutoff: 1 Hz -> tau 0.16 s.
    OneEuroFilter slow, fast;
    slow.filter(0, 0, 1.0, 0.0);
    fast.filter(0, 0, 1.0, 5.0);
    double ys = 0, yf = 0;
    for (int i = 1; i <= 9; ++i) { // 0.1 s at 90 Hz
        ys = slow.filter(1.0, i / 90.0, 1.0, 0.0);
        yf = fast.filter(1.0, i / 90.0, 1.0, 5.0);
    }
    CHECK(ys == doctest::Approx(1 - std::exp(-0.1 / 0.159)).epsilon(0.08));
    CHECK(yf > ys + 0.2); // speed raises the cutoff: a saccade gets through faster

    // Jitter around a rest value is smoothed.
    std::mt19937 rng(7);
    std::normal_distribution<double> noise(0.0, 0.01);
    OneEuroFilter j;
    double raw2 = 0, out2 = 0;
    for (int i = 0; i < 900; ++i) {
        const double x = noise(rng);
        const double y = j.filter(x, i / 90.0, 1.0, 2.0);
        if (i > 90) {
            raw2 += x * x;
            out2 += y * y;
        }
    }
    CHECK(std::sqrt(out2 / raw2) < 0.5);

    // Same timestamp twice: the previous output.
    OneEuroFilter t;
    t.filter(1.0, 1.0, 1.0, 0.0);
    CHECK(t.filter(5.0, 1.0, 1.0, 0.0) == 1.0);
}

TEST_CASE("eye_sample_usable: flags, readiness, age") {
    XrBridgeState s;
    s.flags = kXrEyeGazeReady;
    s.eye_flags = kXrLocOrientationValid | kXrLocOrientationTracked;
    CHECK(eye_sample_usable(s));
    s.eye_flags = kXrLocOrientationValid; // last known direction, not tracked
    CHECK_FALSE(eye_sample_usable(s));
    s.eye_flags = kXrLocOrientationValid | kXrLocOrientationTracked;
    s.display_time_ns = 1'000'000'000;
    s.eye_time_ns = 950'000'000;
    CHECK(eye_sample_usable(s));
    s.eye_time_ns = 800'000'000; // 200 ms old
    CHECK_FALSE(eye_sample_usable(s));
    s.eye_time_ns = 0; // no sample time from the runtime
    CHECK(eye_sample_usable(s));
    s.flags = 0;
    CHECK_FALSE(eye_sample_usable(s));
}

TEST_CASE("EyeGaze: eyes, blink hold, head fallback, off") {
    Settings s;
    EyeGaze g;
    const Vec3 cg{0, 0.5, 1.0};
    HeadPose head{{0.1, 0.2, 0.3}, 10, -5, 0};
    const Ray head_ray = gaze_ray(head.pos, head.psi, head.the, cg);

    // No eye sample: the head.
    Ray r = g.update(s, 0.0, std::nullopt, head, cg);
    CHECK(g.source() == GazeSource::Head);
    CHECK(angle_between_deg(r.dir, head_ray.dir) < 1e-9);

    // Eyes 20 deg right, 10 deg down of the head (head level here, so angles add).
    head.the = 0;
    r = g.update(s, 1.0, eye_at(20, -10), head, cg);
    CHECK(g.source() == GazeSource::Eye);
    CHECK(heading_of(r.dir) == doctest::Approx(30).epsilon(0.001));
    CHECK(pitch_of(r.dir) == doctest::Approx(-10).epsilon(0.001));
    CHECK(g.eye_yaw_deg() == doctest::Approx(20).epsilon(0.001));
    CHECK(g.eye_pitch_deg() == doctest::Approx(-10).epsilon(0.001));
    CHECK(length(r.origin - (head.pos + cg)) < 1e-9);

    // Blink: the last eye direction, relative to the head that turned meanwhile.
    head.psi = 0;
    r = g.update(s, 1.1, std::nullopt, head, cg);
    CHECK(g.source() == GazeSource::EyeHeld);
    CHECK(heading_of(r.dir) > 10); // filtered towards 20, from 30
    for (int i = 1; i <= 15; ++i) r = g.update(s, 1.1 + i * 0.01, std::nullopt, head, cg);
    CHECK(g.source() == GazeSource::EyeHeld);
    CHECK(heading_of(r.dir) == doctest::Approx(20).epsilon(0.05));

    // Longer than eye_hold_s: the head.
    r = g.update(s, 1.0 + s.eye_hold_s + 0.01, std::nullopt, head, cg);
    CHECK(g.source() == GazeSource::Head);
    CHECK(heading_of(r.dir) == doctest::Approx(0).epsilon(0.001));

    // The eyes are back: at once, without lag from the head direction.
    r = g.update(s, 2.0, eye_at(-15, 0), head, cg);
    CHECK(g.source() == GazeSource::Eye);
    CHECK(heading_of(r.dir) == doctest::Approx(-15).epsilon(0.001));

    // Off: the head, whatever the eyes do.
    s.eye_tracking = false;
    r = g.update(s, 2.1, eye_at(-15, 0), head, cg);
    CHECK(g.source() == GazeSource::Head);
    CHECK(heading_of(r.dir) == doctest::Approx(0).epsilon(0.001));
}

TEST_CASE("EyeGaze: eyes holding a knob while the head turns -> steady gaze, no filter lag") {
    Settings s;
    EyeGaze g;
    Ray r;
    // The knob is 25 deg right; the head turns from 0 to 25 deg in 0.5 s, the eyes counter-rotate.
    for (int i = 0; i <= 45; ++i) {
        const double t = i / 90.0, psi = 25.0 * t / 0.5;
        r = g.update(s, t, eye_at(25.0 - psi, 0), HeadPose{{}, psi, 0, 0}, {});
        CHECK(heading_of(r.dir) == doctest::Approx(25).epsilon(0.002));
    }
}
