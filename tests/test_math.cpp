// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop

#include "vrknob/math.h"

#include <doctest/doctest.h>

using namespace vrknob;

TEST_CASE("rotation follows the glRotate right-hand rule") {
    const Vec3 p = Mat4::rotation({0, 0, 1}, 90).transform_point({1, 0, 0});
    CHECK(p.x == doctest::Approx(0).epsilon(1e-12));
    CHECK(p.y == doctest::Approx(1));
    CHECK(p.z == doctest::Approx(0));
}

TEST_CASE("matrix product applies the right-hand matrix first") {
    // T * R: rotate first, then translate (like OpenGL's matrix stack).
    const Mat4 m = Mat4::translation({10, 0, 0}) * Mat4::rotation({0, 0, 1}, 90);
    const Vec3 p = m.transform_point({1, 0, 0});
    CHECK(p.x == doctest::Approx(10));
    CHECK(p.y == doctest::Approx(1));
}
