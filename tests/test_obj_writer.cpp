// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop

#include "vrknob/obj8.h"
#include "vrknob/highlight.h"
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
    CHECK(obj.vertices.size() == 20); // corners shared within each quad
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

TEST_CASE("facing highlight: sizes cover the control, gap and width from the look") {
    for (int k = 0; k < FacingSizes::kCount; ++k) CHECK(FacingSizes::size(FacingSizes::radius(k)) == k);
    CHECK(FacingSizes::size(0.001) == 0);
    CHECK(FacingSizes::radius(0) <= 0.0015 + 1e-12); // rings below the old 6 mm minimum
    CHECK(FacingSizes::size(5.0) == FacingSizes::kCount - 1);
    CHECK(FacingSizes::radius(FacingSizes::kCount - 1) > 0.14);
    for (double r : {0.007, 0.0123, 0.031, 0.09}) CHECK(FacingSizes::radius(FacingSizes::size(r)) >= r - 1e-12);

    HighlightLook look;
    look.ring_gap = 0.2, look.ring_gap_min_mm = 3;
    CHECK(ring_radius(look, 0.05) == doctest::Approx(0.06));  // 20 % of 5 cm
    CHECK(ring_radius(look, 0.005) == doctest::Approx(0.008)); // at least 3 mm
    const int v = facing_variant(look, 0.05, false);
    CHECK(v % 2 == 0);
    CHECK(facing_variant(look, 0.05, true) == v + 1);
    CHECK(FacingSizes::radius(v / 2) >= 0.06);
    CHECK(FacingSizes::radius(v / 2) < 0.06 * FacingSizes::kStep + 1e-9);
    // A negative gap shrinks the ring into the control (the minimum gap doesn't apply).
    look.ring_gap = -0.3;
    CHECK(ring_radius(look, 0.01) == doctest::Approx(0.007));
    // Absolute: one diameter for every control.
    look.ring_size = RingSize::Absolute, look.ring_diameter_mm = 6;
    CHECK(ring_radius(look, 0.05) == doctest::Approx(0.003));
    CHECK(ring_radius(look, 0.002) == doctest::Approx(0.003));
    CHECK(FacingSizes::radius(facing_variant(look, 0.05, false) / 2) < 0.003 * FacingSizes::kStep + 1e-9);
    CHECK(flashlight_variant(0.02, true) == FacingSizes::size(0.02) * 2 + 1);

    CHECK(make_ring(0.01, 0.012, 48).size() == 96);
    // Arcs: brackets cover 40 % of the circle, dashes half of it; dither every other cell.
    auto area = [](const std::vector<Triangle>& t) {
        double a = 0;
        for (const auto& x : t) a += length(cross(x.b - x.a, x.c - x.a)) / 2;
        return a;
    };
    const double ring = area(make_ring(0.02, 0.022, 64));
    CHECK(area(make_arcs(0.02, 0.022, 4, 0.4, 45)) == doctest::Approx(0.4 * ring).epsilon(0.02));
    CHECK(area(make_arcs(0.02, 0.022, 12, 0.5, 0)) == doctest::Approx(0.5 * ring).epsilon(0.02));
    CHECK(dither_png({1, 0, 0, 1}).size() > 57);
}

TEST_CASE("facing highlight objects: every style writes a parseable OBJ") {
    for (std::size_t st = 0; st < highlight_style_names().size(); ++st) {
        HighlightLook look;
        look.style = static_cast<HighlightStyle>(st);
        if (!is_facing(look.style)) continue;
        look.ring_width_mm = 1.5;
        look.glow = true, look.glow_luminance = 800;
        FacingFiles files;
        files.dither = "dither_focus.png";
        const std::string text = make_facing_object(look, palette_uv(1), palette_uv(2), files,
                                                    "vrknob/overlay/variant", "vrknob/overlay/light");
        CAPTURE(highlight_style_names()[st]);
        CHECK(text.starts_with("I\n800\nOBJ"));
        CHECK(text.find("e-") == std::string::npos); // no exponent notation
        CHECK(text.find("e+") == std::string::npos);
        // One variant block per size and lock state.
        std::size_t blocks = 0;
        for (std::size_t p = text.find("ANIM_begin"); p != std::string::npos; p = text.find("ANIM_begin", p + 1)) ++blocks;
        CHECK(blocks == static_cast<std::size_t>(2 * FacingSizes::kCount));
        Obj8 obj;
        const auto err = parse_obj8(text, obj);
        REQUIRE_MESSAGE(!err, (err ? err->message : ""));
        CHECK_MESSAGE(obj.warnings.empty(), (obj.warnings.empty() ? "" : obj.warnings[0]));
        if (is_light(look.style)) {
            CHECK(text.find("LIGHT_CUSTOM") != std::string::npos);
            CHECK(text.find(" vrknob/overlay/light\n") != std::string::npos);
            CHECK(text.find(look.style == HighlightStyle::LightDot ? "TEXTURE glass.png\n" : "TEXTURE halo.png\n") !=
                  std::string::npos);
            CHECK(text.find("GLOBAL_luminance") == std::string::npos); // no glow for lights
        } else {
            CHECK_FALSE(obj.vertices.empty());
        }
        CHECK(text.size() < 2'000'000); // loads in one frame
        if (look.style == HighlightStyle::Dither) {
            CHECK(text.find("TEXTURE dither_focus.png\nTEXTURE_LIT dither_focus.png\nGLOBAL_luminance 800\n") !=
                  std::string::npos);
            CHECK(text.find("ATTR_no_blend 0.5\n") != std::string::npos);
        } else if (!is_light(look.style)) { // the glow: the coloured base stays, the lit palette is added
            CHECK(text.find("TEXTURE palette.png\nTEXTURE_LIT palette_lit.png\nGLOBAL_luminance 800\n") !=
                  std::string::npos);
        }
    }
    // Glow off: no lit texture.
    HighlightLook plain;
    CHECK(make_facing_object(plain, palette_uv(1), palette_uv(2), {}, "v", "l").find("TEXTURE_LIT") == std::string::npos);
    // Halo, flat falloff: the glass billboard.
    plain.style = HighlightStyle::Halo, plain.light_falloff = LightFalloff::Flat;
    CHECK(make_facing_object(plain, {}, {}, {}, "v", "l").find("TEXTURE glass.png\n") != std::string::npos);
    // Shared vertices: a ring's corners are written once.
    const std::string ring = make_obj8_variants({{make_ring(0.01, 0.012, 48), palette_uv(1)}}, "p.png", "");
    CHECK(ring.find("POINT_COUNTS 96 0 0 288") != std::string::npos);
}

TEST_CASE("flashlight and dotted shell objects") {
    HighlightLook look;
    look.flashlight = true;
    const std::string flash = make_flashlight_object(look, "palette.png", "vrknob/overlay/variant", "vrknob/overlay/light");
    std::size_t lights = 0;
    for (std::size_t p = flash.find("LIGHT_SPILL_CUSTOM"); p != std::string::npos; p = flash.find("LIGHT_SPILL_CUSTOM", p + 1))
        ++lights;
    CHECK(lights == static_cast<std::size_t>(2 * FacingSizes::kCount));
    CHECK(flash.find("e-") == std::string::npos);
    Obj8 obj;
    auto err = parse_obj8(flash, obj);
    REQUIRE_MESSAGE(!err, (err ? err->message : ""));
    CHECK(obj.warnings.empty());

    // Dotted shell: dots spread over a 2 x 2 cm square, at most kDottedShellLights, evenly apart.
    AnimatedGroup g;
    g.tris = {{{0, 0, 0}, {0.02, 0, 0}, {0.02, 0.02, 0}}, {{0, 0, 0}, {0.02, 0.02, 0}, {0, 0.02, 0}}};
    double spacing = 0;
    const auto pts = spread_points(g.tris, kDottedShellLights, spacing);
    CHECK(pts.size() <= static_cast<std::size_t>(kDottedShellLights));
    CHECK(pts.size() >= static_cast<std::size_t>(kDottedShellLights / 3));
    for (std::size_t i = 0; i < pts.size(); ++i)
        for (std::size_t j = i + 1; j < pts.size(); ++j) CHECK(length(pts[i] - pts[j]) >= spacing - 1e-12);
    g.chain.push_back(AnimOp{});
    g.chain.back().kind = AnimKind::Hide, g.chain.back().dataref = DataRef::parse("sim/x"), g.chain.back().range_lo = 0.5,
    g.chain.back().range_hi = 1.5;
    const std::string shell = make_dotted_shell_object({g}, look, look.focus_color, "glass.png", "vrknob/overlay/light");
    CHECK(shell.find("ANIM_begin\nANIM_hide 0.5 1.5 sim/x\nLIGHT_CUSTOM") != std::string::npos);
    CHECK(shell.find("TEXTURE glass.png\n") != std::string::npos);
    // Dots of one fixed size (dot_size_mm), whatever the control's size.
    look.dot_size_mm = 4;
    const std::string sized = make_dotted_shell_object({g}, look, look.focus_color, "glass.png", "l");
    CHECK(billboard_size(0.002) == doctest::Approx(0.01));
    const std::string want = " 0.35 0.01 0 0 1 1 l\n"; // alpha, size
    CHECK(sized.find(want) != std::string::npos);
    Obj8 so;
    err = parse_obj8(shell, so);
    REQUIRE_MESSAGE(!err, (err ? err->message : ""));
    CHECK(so.warnings.empty());
    CHECK(glass_png().size() > 57);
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
