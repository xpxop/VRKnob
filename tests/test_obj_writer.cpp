// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop

#include "vrknob/obj8.h"
#include "vrknob/obj_writer.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>

using namespace vrknob;

TEST_CASE("generated OBJ8 parses back with our own parser") {
    const auto tris = make_reticle(0.01, 0.003, 0.001);
    CHECK(tris.size() == 10);
    const std::string text = make_obj8(tris, "palette.png", Palette::kGreen);
    Obj8 obj;
    auto err = parse_obj8(text, obj);
    REQUIRE_MESSAGE(!err, (err ? err->message : ""));
    CHECK(obj.vertices.size() == 30);
    CHECK(obj.indices.size() == 30);
    REQUIRE(obj.batches.size() == 1);
    CHECK(obj.batches[0].count == 30);
    CHECK(obj.vertices[0].z == doctest::Approx(0));
}

TEST_CASE("inflate grows geometry away from the centre") {
    const std::vector<Triangle> t{{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}};
    const auto big = inflate(t, {0, 0, 0}, 2.0, 0.5);
    CHECK(big[0].a.x == doctest::Approx(2.5));
    CHECK(big[0].b.y == doctest::Approx(2.5));
}

TEST_CASE("PNG encoder produces a well-formed file") {
    const auto png = Palette::png();
    REQUIRE(png.size() > 57);
    CHECK(png[0] == 0x89);
    CHECK(png[1] == 'P');
    // IEND chunk: length 0, "IEND", CRC AE 42 60 82.
    const std::size_t e = png.size() - 12;
    CHECK(png[e + 4] == 'I');
    CHECK(png[e + 7] == 'D');
    CHECK(png[png.size() - 4] == 0xAE);
    CHECK(png[png.size() - 1] == 0x82);
}

TEST_CASE("variant objects: each variant is shown only for its dataref value") {
    const std::vector<Triangle> a{{{0, 0, 0}, {1, 0, 0}, {0, 1, 0}}};
    const std::vector<Triangle> b{{{0, 0, 1}, {1, 0, 1}, {0, 1, 1}}, {{0, 0, 2}, {1, 0, 2}, {0, 1, 2}}};
    const std::string text =
        make_obj8_variants({{a, palette_uv(1)}, {b, palette_uv(2)}}, "p.png", "vrknob/overlay/variant");
    Obj8 obj;
    auto err = parse_obj8(text, obj);
    REQUIRE_MESSAGE(!err, (err ? err->message : ""));
    CHECK(obj.vertices.size() == 9);
    REQUIRE(obj.batches.size() == 2);
    CHECK(obj.batches[0].count == 3);
    CHECK(obj.batches[1].offset == 3);
    CHECK(obj.batches[1].count == 6);
    for (double value : {0.0, 1.0}) {
        const ValueFn v = [value](const DataRef& d) {
            CHECK(d.name == "vrknob/overlay/variant");
            return value;
        };
        CHECK(evaluate_chain(obj, obj.batches[0].chain, v).visible == (value == 0.0));
        CHECK(evaluate_chain(obj, obj.batches[1].chain, v).visible == (value == 1.0));
    }
}

TEST_CASE("palette cells and cross sizes") {
    const auto png = palette_png({{1, 0, 0, 1}, {0, 1, 0, 0.5f}});
    CHECK(png.size() > 57);
    CHECK(palette_uv(0).s == doctest::Approx(0.125));
    CHECK(palette_uv(0).t == doctest::Approx(0.875));
    CHECK(palette_uv(5).s == doctest::Approx(0.375));
    CHECK(palette_uv(5).t == doctest::Approx(0.625));

    CHECK(CrossSizes::variant(0.1) == 0);
    CHECK(CrossSizes::variant(100.0) == CrossSizes::kCount - 1);
    for (int k = 0; k < CrossSizes::kCount; ++k) CHECK(CrossSizes::variant(CrossSizes::distance(k)) == k);
    const auto v = CrossSizes::make(palette_uv(0));
    REQUIRE(v.size() == static_cast<std::size_t>(CrossSizes::kCount));
    // Same angular size at every distance: arm length / distance is constant.
    auto arm = [&](int k) {
        double m = 0;
        for (const auto& t : v[static_cast<std::size_t>(k)].tris) m = std::max({m, t.a.x, t.b.x, t.c.x});
        return m / CrossSizes::distance(k);
    };
    CHECK(arm(0) == doctest::Approx(arm(CrossSizes::kCount - 1)));
}

TEST_CASE("highlight ring: sizes cover the control, locked is thicker") {
    for (int k = 0; k < RingSizes::kCount; ++k) CHECK(RingSizes::size(RingSizes::radius(k)) == k);
    CHECK(RingSizes::size(0.001) == 0);
    CHECK(RingSizes::size(5.0) == RingSizes::kCount - 1);
    // Rounded up: the chosen ring is never smaller than asked for (within range).
    for (double r : {0.007, 0.0123, 0.031, 0.09}) CHECK(RingSizes::radius(RingSizes::size(r)) >= r - 1e-12);
    const auto v = RingSizes::make(palette_uv(1), palette_uv(2));
    REQUIRE(v.size() == static_cast<std::size_t>(2 * RingSizes::kCount));
    auto outer = [](const ObjVariant& x) {
        double m = 0;
        for (const auto& t : x.tris) m = std::max({m, length(t.a), length(t.b), length(t.c)});
        return m;
    };
    CHECK(outer(v[1]) > outer(v[0])); // locked ring wider
    CHECK(make_ring(0.01, 0.012, 48).size() == 96);
}

TEST_CASE("mesh highlight: grid texture and per-triangle grid UVs") {
    const auto png = mesh_png({0.5f, 0.8f, 1.0f, 0.2f});
    CHECK(png.size() > 57);
    AnimatedGroup g;
    g.tris = {{{0, 0, 0}, {0.012, 0, 0}, {0, 0.012, 0}}}; // faces +z: UV from x/y
    const std::string text = make_obj8_animated({g}, {UV{}}, "mesh_focus.png", "",
                                                ObjStyle{{}, "ATTR_no_blend 0.5\n", 0.006});
    CHECK(text.find("ATTR_no_blend 0.5\n") != std::string::npos);
    CHECK(text.find("ANIM_begin") == std::string::npos); // no variants, no chain
    Obj8 o;
    auto err = parse_obj8(text, o);
    REQUIRE_MESSAGE(!err, (err ? err->message : ""));
    CHECK(text.find("0.012000 0.000000 0.000000 0.0000 0.0000 1.0000 2.0000 0.0000") != std::string::npos);
}

TEST_CASE("laser: length variants end at or just before the hit, beam along -z") {
    CHECK(LaserSizes::variant(0.01) == 0);
    CHECK(LaserSizes::variant(100.0) == LaserSizes::kCount - 1);
    CHECK(LaserSizes::length(LaserSizes::kCount - 1) > 2.9);
    for (int k = 0; k < LaserSizes::kCount; ++k) CHECK(LaserSizes::variant(LaserSizes::length(k)) == k);
    for (double d : {0.07, 0.33, 0.61, 1.7}) {
        const double len = LaserSizes::length(LaserSizes::variant(d));
        CHECK(len <= d + 1e-9);
        CHECK(len > d / LaserSizes::kStep);
    }
    const auto beam = make_beam(0.5, 0.002);
    REQUIRE(beam.size() == 4);
    for (const auto& t : beam)
        for (const Vec3& p : {t.a, t.b, t.c}) {
            CHECK(p.z <= 0.0);
            CHECK(p.z >= -0.5);
            CHECK(std::abs(p.x) <= 0.001 + 1e-12);
            CHECK(std::abs(p.y) <= 0.001 + 1e-12);
        }
    const std::string obj = make_obj8_variants(LaserSizes::make(palette_uv(3)), "palette.png", "vrknob/overlay/variant");
    CHECK(obj.find("e-0") == std::string::npos); // fixed-point numbers only
}
