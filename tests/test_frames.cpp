// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop

#include "vrknob/frames.h"

#include <doctest/doctest.h>

using namespace vrknob;

TEST_CASE("heading/pitch to direction") {
    const Vec3 north = dir_from_heading_pitch(0, 0);
    CHECK(north.z == doctest::Approx(-1));
    const Vec3 east = dir_from_heading_pitch(90, 0);
    CHECK(east.x == doctest::Approx(1));
    CHECK(east.z == doctest::Approx(0).epsilon(1e-12));
    const Vec3 up = dir_from_heading_pitch(0, 90);
    CHECK(up.y == doctest::Approx(1));
}

TEST_CASE("angle between vectors") {
    CHECK(angle_between_deg({1, 0, 0}, {0, 1, 0}) == doctest::Approx(90));
    CHECK(angle_between_deg({1, 0, 0}, {2, 0, 0}) == doctest::Approx(0));
}

TEST_CASE("aircraft frame: heading 90 maps aircraft forward (-z) to east (+x)") {
    AircraftPose p;
    p.local = {100, 5, -20};
    p.psi = 90;
    const Mat4 a2w = aircraft_to_world(p);
    const Vec3 fwd = a2w.transform_dir({0, 0, -1});
    CHECK(fwd.x == doctest::Approx(1));
    CHECK(fwd.z == doctest::Approx(0).epsilon(1e-12));
    const Vec3 origin = a2w.transform_point({0, 0, 0});
    CHECK(origin == Vec3{100, 5, -20});
}

TEST_CASE("aircraft frame: pitch up raises the nose, roll right lowers the right wing") {
    AircraftPose pitch;
    pitch.theta = 10;
    CHECK(aircraft_to_world(pitch).transform_dir({0, 0, -1}).y > 0);
    AircraftPose roll;
    roll.phi = 10;
    CHECK(aircraft_to_world(roll).transform_dir({1, 0, 0}).y < 0);
}

TEST_CASE("world_to_aircraft inverts aircraft_to_world") {
    AircraftPose p{{10, 20, 30}, 33, -7, 12};
    const Vec3 a{0.3, -0.2, 1.1};
    const Vec3 back = world_to_aircraft(p).transform_point(aircraft_to_world(p).transform_point(a));
    CHECK(back.x == doctest::Approx(a.x));
    CHECK(back.y == doctest::Approx(a.y));
    CHECK(back.z == doctest::Approx(a.z));
}

TEST_CASE("camera pose from a modelview matrix") {
    // Camera at (1,2,3) looking east (heading 90): modelview = inverse(T * Ry(-90)).
    const Mat4 cam_to_world = Mat4::translation({1, 2, 3}) * Mat4::rotation({0, 1, 0}, -90);
    const Mat4 mv = rigid_inverse(cam_to_world);
    float f[16];
    for (int i = 0; i < 16; ++i) f[i] = static_cast<float>(mv.m[i]);
    const CameraPose c = camera_from_modelview(f);
    CHECK(c.position.x == doctest::Approx(1).epsilon(1e-5));
    CHECK(c.position.y == doctest::Approx(2).epsilon(1e-5));
    CHECK(c.position.z == doctest::Approx(3).epsilon(1e-5));
    CHECK(c.forward.x == doctest::Approx(1).epsilon(1e-5));
}

TEST_CASE("head centre lies between the two eyes") {
    // Head at (0,1,0) looking north; eyes 64 mm apart along +x.
    const double ipd = 0.064;
    auto eye_pose = [](double x) {
        const Mat4 mv = rigid_inverse(Mat4::translation({x, 1, 0}));
        float f[16];
        for (int i = 0; i < 16; ++i) f[i] = static_cast<float>(mv.m[i]);
        return camera_from_modelview(f);
    };
    const CameraPose left = eye_pose(-ipd / 2), right = eye_pose(ipd / 2);
    CHECK(left.right.x == doctest::Approx(1));
    CHECK(left.up.y == doctest::Approx(1));
    const Vec3 cl = head_center(left, kDrawLeftEye, ipd);
    const Vec3 cr = head_center(right, kDrawRightEye, ipd);
    CHECK(cl.x == doctest::Approx(0).epsilon(1e-6));
    CHECK(cr.x == doctest::Approx(0).epsilon(1e-6));
    CHECK(head_center(left, kDrawMono, ipd) == left.position);
}

TEST_CASE("heading_pitch inverts dir_from_heading_pitch") {
    for (double h : {-170.0, -45.0, 0.0, 30.0, 135.0})
        for (double p : {-60.0, -10.0, 0.0, 25.0, 80.0}) {
            const auto [h2, p2] = heading_pitch(dir_from_heading_pitch(h, p) * 3.0);
            CHECK(h2 == doctest::Approx(h));
            CHECK(p2 == doctest::Approx(p));
        }
    const auto [h0, p0] = heading_pitch({0, 0, 0});
    CHECK(h0 == 0.0);
    CHECK(p0 == 0.0);
}
