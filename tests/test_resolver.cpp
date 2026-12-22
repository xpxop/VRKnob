// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop
// Control grouping, role assignment and target resolution on small synthetic cockpits.

#include "vrknob/cockpit.h"
#include "vrknob/resolver.h"

#include <doctest/doctest.h>

using namespace vrknob;

namespace {

ControlPart part(ManipType type, Vec3 c, double r, std::string label) {
    ControlPart p;
    p.type = type;
    p.kind = part_kind(type);
    p.bounds = {c, r};
    p.label = std::move(label);
    return p;
}

/// Axis-aligned square facing +z (towards a viewer at z > 0), as two triangles.
std::vector<Triangle> square(Vec3 c, double half) {
    const Vec3 a{c.x - half, c.y - half, c.z}, b{c.x + half, c.y - half, c.z},
        d{c.x + half, c.y + half, c.z}, e{c.x - half, c.y + half, c.z};
    return {{a, b, d}, {a, d, e}};
}

/// Cockpit with controls built from squares; scene = extra occluder squares.
Cockpit make_cockpit(const std::vector<std::pair<ControlPart, std::vector<Triangle>>>& ctrls,
                     const std::vector<Triangle>& scene) {
    Cockpit cp;
    std::vector<Triangle> tris;
    std::vector<std::uint32_t> ids;
    for (std::size_t i = 0; i < ctrls.size(); ++i) {
        Control c;
        c.parts.push_back(ctrls[i].first);
        c.bounds = ctrls[i].first.bounds;
        assign_roles(c, ConcentricPrimary::Outer);
        cp.controls.push_back(c);
        for (const auto& t : ctrls[i].second) {
            tris.push_back(t);
            ids.push_back(encode_hotspot(i, 0));
        }
    }
    cp.hotspots = TriangleBvh(tris, ids);
    cp.scene = TriangleBvh(scene);
    return cp;
}

} // namespace

TEST_CASE("grouping: concentric knobs with push, switch row, button on a large hotspot") {
    std::vector<ControlPart> parts{
        // GPS-style concentric knob: outer, inner (sticks out in front), push in the centre.
        part(ManipType::CommandKnob, {0, 0, 0.378}, 0.021, "outer"),
        part(ManipType::CommandKnob, {0, 0, 0.389}, 0.0128, "inner"),
        part(ManipType::Command, {0, 0, 0.395}, 0.0055, "push"),
        // Two same-size switches 14 mm apart: separate controls.
        part(ManipType::CommandSwitchUpDown, {0.2, 0, 0.364}, 0.0246, "bus 1"),
        part(ManipType::CommandSwitchUpDown, {0.2142, 0, 0.364}, 0.0246, "bus 2"),
        // A small button on a large (non-rotary) popup hotspot: separate.
        part(ManipType::Command, {0.5, 0, 0.37}, 0.07, "popup"),
        part(ManipType::Command, {0.52, 0.01, 0.37}, 0.0086, "button"),
    };
    auto controls = group_parts(parts);
    REQUIRE(controls.size() == 5);
    const Control* knob = nullptr;
    for (auto& c : controls) {
        assign_roles(c, ConcentricPrimary::Outer);
        if (c.parts.size() == 3) knob = &c;
        else CHECK(c.parts.size() == 1);
    }
    REQUIRE(knob);
    CHECK(knob->parts[static_cast<std::size_t>(knob->outer)].label == "outer");
    CHECK(knob->parts[static_cast<std::size_t>(knob->inner)].label == "inner");
    CHECK(knob->parts[static_cast<std::size_t>(knob->primary)].label == "outer");
    CHECK(knob->parts[static_cast<std::size_t>(knob->secondary)].label == "inner");
    CHECK(knob->parts[static_cast<std::size_t>(knob->push)].label == "push");
    CHECK(knob->label == "outer");

    Control inner_first = *knob;
    assign_roles(inner_first, ConcentricPrimary::Inner);
    CHECK(inner_first.parts[static_cast<std::size_t>(inner_first.primary)].label == "inner");
    CHECK(inner_first.parts[static_cast<std::size_t>(inner_first.secondary)].label == "outer");
}

TEST_CASE("roles: switch-only and button-only controls") {
    Control sw;
    sw.parts = {part(ManipType::CommandSwitchUpDown, {}, 0.02, "switch")};
    assign_roles(sw, ConcentricPrimary::Outer);
    CHECK(sw.primary == 0);
    CHECK(sw.secondary == -1);
    CHECK(sw.push == -1);

    Control btn;
    btn.parts = {part(ManipType::Command, {}, 0.01, "button")};
    assign_roles(btn, ConcentricPrimary::Outer);
    CHECK(btn.primary == 0);
    CHECK(btn.push == 0);
}

TEST_CASE("resolver: direct hit, occlusion, cone fallback and hysteresis") {
    Settings s;
    // Panel at z = 0, viewer at z = 1 looking towards -z. Two buttons 2 cm wide, 6 cm apart.
    const Cockpit cp = make_cockpit(
        {{part(ManipType::Command, {0, 0, 0}, 0.014, "A"), square({0, 0, 0}, 0.01)},
         {part(ManipType::Command, {0.06, 0, 0}, 0.014, "B"), square({0.06, 0, 0}, 0.01)},
         {part(ManipType::Command, {0, 0.3, 0}, 0.014, "hidden"), square({0, 0.3, 0}, 0.01)}},
        // Panel surface just behind the buttons, plus a visor 20 cm in front of "hidden".
        [] {
            auto t = square({0, 0, -0.005}, 0.5);
            for (const auto& v : square({0, 0.24, 0.2}, 0.05)) t.push_back(v); // on the ray to it
            return t;
        }());
    TargetResolver r(cp, s);
    const Vec3 eye{0, 0, 1};
    auto look_at = [&](Vec3 p) { return Ray{eye, normalize(p - eye)}; };

    SUBCASE("direct hit picks the button, hit point on its face") {
        const auto g = r.resolve(look_at({0.005, 0.002, 0}));
        CHECK(g.control == 0);
        CHECK(g.direct);
        CHECK(g.part == 0);
        REQUIRE(g.hit);
        CHECK(g.hit->z == doctest::Approx(0.0).epsilon(1e-9));
    }
    SUBCASE("a hotspot behind visible geometry is not picked") {
        const auto g = r.resolve(look_at({0, 0.3, 0}));
        CHECK(g.control == -1); // also not via the cone: the line of sight is blocked
        REQUIRE(g.hit);
        CHECK(g.hit->z == doctest::Approx(0.2)); // the cross sits on the visor
    }
    SUBCASE("cone fallback near a button, nothing far away") {
        // 1.5 cm beside A's square edge: about 0.9 deg from A's bounding sphere.
        auto g = r.resolve(look_at({-0.025, 0, 0}));
        CHECK(g.control == 0);
        CHECK_FALSE(g.direct);
        CHECK(g.angle_deg < s.cone_deg);
        r.reset();
        g = r.resolve(look_at({-0.2, 0, 0}));
        CHECK(g.control == -1);
        REQUIRE(g.hit); // still on the panel, for the cross
    }
    SUBCASE("hysteresis keeps the focus between two candidates") {
        // Midpoint between A and B (both about equally far): starting from A, stay on A while
        // B is only marginally closer.
        CHECK(r.resolve(look_at({0.005, 0, 0})).control == 0);
        const auto g = r.resolve(look_at({0.031, -0.03, 0}));
        CHECK(g.control == 0);
        r.reset();
        CHECK(r.resolve(look_at({0.031, -0.03, 0})).control == 1);
    }
}

TEST_CASE("resolver: controller rays have no near zone, eye rays ignore geometry right in front") {
    // A knob 0.30 m in front of the ray origin, behind a cover plate at 0.20 m.
    const auto cp = make_cockpit({{part(ManipType::CommandKnob, {0, 0, -0.30}, 0.01, "knob"), square({0, 0, -0.30}, 0.01)}},
                                 square({0, 0, -0.20}, 0.05));
    Settings s; // occlusion_near_m = 0.35
    const Ray ray{{0, 0, 0}, {0, 0, -1}};
    TargetResolver eye(cp, s);
    const auto e = eye.resolve(ray);
    CHECK(e.control == 0); // the plate is inside the eye's near zone
    TargetResolver hand(cp, s, RayOrigin::Controller);
    const auto h = hand.resolve(ray);
    CHECK(h.control == -1); // the plate hides the knob from the controller
    REQUIRE(h.hit);
    CHECK(h.hit_distance == doctest::Approx(0.20));
}

TEST_CASE("resolver: touch targeting picks the control the tip touches") {
    const auto cp = make_cockpit({{part(ManipType::CommandKnob, {0, 0, 0}, 0.01, "A"), square({0, 0, 0}, 0.01)},
                                  {part(ManipType::CommandKnob, {0.05, 0, 0}, 0.01, "B"), square({0.05, 0, 0}, 0.01)}},
                                 {});
    Settings s;
    TargetResolver r(cp, s, RayOrigin::Controller);
    CHECK(r.touch({0, 0, 0.05}, 0.02).control == -1); // 4 cm in front of A: out of reach
    const auto a = r.touch({0.005, 0, 0.02}, 0.02);   // 1 cm outside A
    CHECK(a.control == 0);
    CHECK(a.part == 0);
    CHECK(a.direct);
    CHECK(r.touch({0.026, 0, 0}, 0.02).control == 0); // between both, a bit closer to B: A kept (hysteresis)
    CHECK(r.touch({0.045, 0, 0}, 0.02).control == 1); // inside B
    CHECK(r.touch({0.2, 0, 0}, 0.02).control == -1);
}

TEST_CASE("resolver: switched-off controls are transparent, per source") {
    // B sits right behind A on the ray; C is beside them.
    auto cp = make_cockpit({{part(ManipType::Command, {0, 0, 0.05}, 0.014, "A"), square({0, 0, 0.05}, 0.01)},
                            {part(ManipType::Command, {0, 0, 0}, 0.014, "B"), square({0, 0, 0}, 0.01)},
                            {part(ManipType::Command, {0.2, 0, 0}, 0.014, "C"), square({0.2, 0, 0}, 0.01)}},
                           {});
    const Settings s;
    TargetResolver gaze(cp, s), hand(cp, s, RayOrigin::Controller);
    const Ray ahead{{0, 0, 1}, {0, 0, -1}};
    const Ray at_c{{0, 0, 1}, normalize(Vec3{0.2, 0, -1})};
    CHECK(gaze.resolve(ahead).control == 0);
    cp.controls[0].config.gaze = false; // also drops the focus it has right now
    CHECK(gaze.resolve(ahead).control == 1);
    CHECK(hand.resolve(ahead).control == 0);
    CHECK(gaze.looked_at(ahead) == 0); // editing still reaches it
    CHECK(gaze.focus() == 1);
    cp.controls[0].config.hands = false;
    CHECK(hand.resolve(ahead).control == 1);
    CHECK(hand.touch({0, 0, 0.05}, 0.02).control == -1);

    cp.gaze_only_selected = true; // the gaze: nothing, until a control is selected
    CHECK(gaze.resolve(ahead).control == -1);
    CHECK(gaze.resolve(at_c).control == -1);
    CHECK(hand.resolve(at_c).control == 2);
    cp.controls[2].config.gaze = true;
    CHECK(gaze.resolve(at_c).control == 2);
}

TEST_CASE("resolver: response size widens the area of one control") {
    // Two buttons (radius 1 cm) 12 cm apart, 1 m away.
    auto cp = make_cockpit({{part(ManipType::Command, {0, 0, 0}, 0.01, "A"), square({0, 0, 0}, 0.008)},
                            {part(ManipType::Command, {0.12, 0, 0}, 0.01, "B"), square({0.12, 0, 0}, 0.008)}},
                           {});
    const Settings s; // cone 2 deg = 3.5 cm at 1 m
    TargetResolver gaze(cp, s), hand(cp, s, RayOrigin::Controller);
    const Vec3 eye{0, 0, 1};
    const auto pick = [&](TargetResolver& r, double x) {
        r.reset();
        return r.resolve({eye, normalize(Vec3{x, 0, -1})}).control;
    };
    CHECK(gaze.area_radius(eye, cp.controls[0]) == doctest::Approx(0.045).epsilon(0.02));
    CHECK(pick(gaze, -0.04) == 0);
    CHECK(pick(gaze, -0.07) == -1);
    CHECK(pick(gaze, 0.06) == -1); // between both areas
    cp.controls[0].config.gaze_size = 5; // radius 1 -> 5 cm, plus the cone
    CHECK(gaze.area_radius(eye, cp.controls[0]) == doctest::Approx(0.085).epsilon(0.02));
    CHECK(pick(gaze, -0.07) == 0);
    CHECK(pick(gaze, -0.09) == -1);
    CHECK(pick(gaze, 0.07) == 0);
    CHECK(pick(gaze, 0.12) == 1);   // looking at B itself always picks B
    CHECK(pick(gaze, 0.105) == 1);  // close to B, inside A's area: relative to its size B is nearer
    CHECK(pick(hand, -0.07) == -1); // the hands keep their own size
    cp.controls[0].config.hand_size = 5;
    CHECK(pick(hand, -0.07) == 0);
    CHECK(hand.touch({0, 0, 0.065}, 0.02).control == 0); // 5.5 cm outside A, reach 2 + 4 cm
    cp.controls[0].config.hand_size = 1;
    hand.reset();
    CHECK(hand.touch({0, 0, 0.065}, 0.02).control == -1);
}
