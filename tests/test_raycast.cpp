// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop

#include "vrknob/raycast.h"

#include <doctest/doctest.h>

#include <random>

using namespace vrknob;

TEST_CASE("ray/triangle intersection: hit, miss, behind, both sides") {
    const Triangle tri{{-1, -1, -2}, {1, -1, -2}, {0, 1, -2}};
    const Ray fwd{{0, 0, 0}, {0, 0, -1}};
    const auto t = intersect(fwd, tri);
    REQUIRE(t);
    CHECK(*t == doctest::Approx(2.0));

    CHECK_FALSE(intersect(Ray{{5, 0, 0}, {0, 0, -1}}, tri));  // misses to the side
    CHECK_FALSE(intersect(Ray{{0, 0, 0}, {0, 0, 1}}, tri));   // triangle behind the origin
    const auto back = intersect(Ray{{0, 0, -4}, {0, 0, 1}}, tri); // seen from the back side
    REQUIRE(back);
    CHECK(*back == doctest::Approx(2.0));
    CHECK_FALSE(intersect(Ray{{0, 0, 0}, {1, 0, 0}}, tri)); // parallel to the plane
}

TEST_CASE("BVH returns the same nearest hit as brute force") {
    std::mt19937 rng(42);
    std::uniform_real_distribution<double> pos(-1.0, 1.0), size(-0.05, 0.05);
    std::vector<Triangle> tris;
    for (int i = 0; i < 3000; ++i) {
        const Vec3 c{pos(rng), pos(rng), pos(rng)};
        tris.push_back({c + Vec3{size(rng), size(rng), size(rng)},
                        c + Vec3{size(rng), size(rng), size(rng)},
                        c + Vec3{size(rng), size(rng), size(rng)}});
    }
    const TriangleBvh bvh(tris);
    REQUIRE(bvh.size() == tris.size());

    int hits = 0;
    for (int i = 0; i < 500; ++i) {
        const Ray r{{pos(rng) * 2, pos(rng) * 2, 3.0}, normalize(Vec3{pos(rng), pos(rng), -2.0})};
        std::optional<double> brute;
        for (const auto& t : tris)
            if (auto d = intersect(r, t); d && (!brute || *d < *brute)) brute = d;
        const auto h = bvh.raycast(r);
        REQUIRE(h.has_value() == brute.has_value());
        if (!h) continue;
        ++hits;
        CHECK(h->t == doctest::Approx(*brute));
        CHECK(intersect(r, tris[h->id]).value_or(-1) == doctest::Approx(*brute)); // payload = index
        CHECK_FALSE(bvh.raycast(r, h->t * 0.999)); // max_t excludes it
    }
    CHECK(hits > 20);
}

TEST_CASE("BVH: empty and custom payloads") {
    CHECK_FALSE(TriangleBvh{}.raycast(Ray{{0, 0, 0}, {0, 0, -1}}));
    const TriangleBvh bvh({{{-1, -1, -2}, {1, -1, -2}, {0, 1, -2}}}, {77});
    const auto h = bvh.raycast(Ray{{0, 0, 0}, {0, 0, -1}});
    REQUIRE(h);
    CHECK(h->id == 77);
}
