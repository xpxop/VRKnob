// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop
// Gaze resolution on the real Laminar C172 (xp12_files/, gitignored; skipped when absent).

#include "vrknob/cockpit.h"
#include "vrknob/resolver.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <memory>
#include <string>

using namespace vrknob;

namespace {

const std::filesystem::path kAcf = VRKNOB_XP12_FILES_DIR "/Cessna 172 SP/Cessna_172SP.acf";
bool have_c172() { return std::filesystem::exists(kAcf); }

struct Fixture {
    AircraftModel model;
    Settings settings;
    Cockpit cockpit;
};

const Fixture& c172() {
    static const std::unique_ptr<Fixture> f = [] {
        auto p = std::make_unique<Fixture>();
        if (load_aircraft(kAcf, p->model)) throw std::runtime_error("cannot load the C172");
        p->cockpit = build_cockpit(p->model, zero_value, p->settings);
        return p;
    }();
    return *f;
}

int find_control(const Cockpit& cp, std::string_view label) {
    for (std::size_t i = 0; i < cp.controls.size(); ++i)
        for (const auto& part : cp.controls[i].parts)
            if (part.label == label) return static_cast<int>(i);
    return -1;
}

/// pilots_head_{x,y,z,psi,the} at the 15 probe marks of 2026-11-14 (10 VR, 5 desktop).
struct Mark {
    double x, y, z, psi, the;
    const char* label;
};
constexpr const char* kHdg = "Heading bug (autopilot)";
constexpr const char* kObs = "OBS VOR - nav1";
constexpr const char* kBaro = "Baro pressure adjust";
constexpr const char* kBat = "Battery - Give power to the systems";
constexpr const char* kFuel = "FUEL SELECTOR";
constexpr Mark kMarks[] = {
    {-0.2138, 0.3881, 0.0676, 359.8759, -28.5286, kHdg}, {-0.1958, 0.4026, 0.0703, 9.5823, -21.6924, kObs},
    {-0.2124, 0.4016, 0.0688, 2.2200, -22.1419, kBaro},  {-0.2745, 0.3622, 0.0642, 346.0904, -38.5242, kBat},
    {-0.1996, 0.2925, 0.0075, 23.7750, -57.5665, kFuel}, {-0.2347, 0.3739, 0.0223, 2.2967, -29.5615, kHdg},
    {-0.2158, 0.3932, 0.0294, 12.4370, -22.1207, kObs},  {-0.2322, 0.3929, 0.0290, 4.3683, -22.5107, kBaro},
    {-0.2850, 0.3512, 0.0235, 346.1531, -39.9397, kBat}, {-0.1819, 0.2925, 0.0127, 22.3317, -58.1013, kFuel},
    {-0.2438, 0.3688, 0.1829, 2.1094, -22.8750, kHdg},   {-0.2438, 0.3688, 0.1829, 11.9531, -15.6250, kObs},
    {-0.2438, 0.3688, 0.1829, 4.3594, -16.1250, kBaro},  {-0.2438, 0.3688, 0.1829, 346.0782, -33.5000, kBat},
    {-0.2438, 0.3688, 0.1829, 21.0938, -51.8750, kFuel},
};

} // namespace

TEST_CASE("C172 cockpit: grouping of concentric and push knobs" * doctest::skip(!have_c172())) {
    const Cockpit& cp = c172().cockpit;
    MESSAGE(cp.controls.size() << " controls, " << cp.hotspots.size() << " static + " << cp.dynamic_tris.size()
                               << " dynamic hotspot / " << cp.scene.size() << " scene triangles; "
                               << cp.dynamic_parts.size() << " dynamic parts driven by " << cp.dynamic_refs.size()
                               << " datarefs/commands");
    CHECK(cp.controls.size() > 100);
    CHECK(cp.scene.size() > 10000);

    const int gps = find_control(cp, "sim/GPS/g430n1_chapter_up");
    REQUIRE(gps >= 0);
    const Control& g = cp.controls[static_cast<std::size_t>(gps)];
    CHECK(g.parts.size() == 3);
    CHECK(g.parts[static_cast<std::size_t>(g.primary)].label == "sim/GPS/g430n1_chapter_up");
    CHECK(g.parts[static_cast<std::size_t>(g.secondary)].label == "sim/GPS/g430n1_page_up");
    CHECK(g.parts[static_cast<std::size_t>(g.push)].label == "sim/GPS/g430n1_cursor");

    const int baro = find_control(cp, kBaro);
    REQUIRE(baro >= 0);
    CHECK(baro == find_control(cp, "Baro pressure 2992")); // push function of the same knob

    // Neighbouring switches stay separate.
    CHECK(find_control(cp, kBat) != find_control(cp, "Generator/Alternator - Charge the battery when engine running"));
}

TEST_CASE("C172: the 15 recorded probe marks resolve to their targets" * doctest::skip(!have_c172())) {
    const Fixture& f = c172();
    for (const Mark& m : kMarks) {
        TargetResolver r(f.cockpit, f.settings);
        const GazeResult g = r.resolve(gaze_ray({m.x, m.y, m.z}, m.psi, m.the, f.cockpit.cg_offset));
        CAPTURE(m.label);
        REQUIRE(g.control >= 0);
        CHECK(f.cockpit.controls[static_cast<std::size_t>(g.control)].label == m.label);
        CHECK(g.direct);
        REQUIRE(g.hit);
        CHECK(g.hit_distance > 0.5);
        CHECK(g.hit_distance < 1.2);
    }
}

TEST_CASE("C172 synthetic gaze: looking from the pilot eye at each control picks it" *
          doctest::skip(!have_c172())) {
    const Fixture& f = c172();
    const Cockpit& cp = f.cockpit;
    int ok = 0, wrong = 0, none = 0, visible = 0;
    std::string failures;
    for (std::size_t i = 0; i < cp.controls.size(); ++i) {
        const Control& c = cp.controls[i];
        if (!c.visible) continue; // hidden at this pose (e.g. yoke-mounted buttons): not a target
        ++visible;
        TargetResolver r(cp, f.settings);
        const Ray ray{cp.pilot_eye, normalize(c.bounds.center - cp.pilot_eye)};
        const GazeResult g = r.resolve(ray);
        if (g.control == static_cast<int>(i)) {
            ++ok;
            continue;
        }
        (g.control < 0 ? none : wrong) += 1;
        failures += "  " + c.label + " -> " +
                    (g.control < 0 ? std::string("nothing")
                                   : cp.controls[static_cast<std::size_t>(g.control)].label) +
                    "\n";
    }
    // Cost of one gaze sample (the plugin resolves once per frame).
    TargetResolver timing(cp, f.settings);
    const auto t0 = std::chrono::steady_clock::now();
    int n = 0;
    for (int rep = 0; rep < 5; ++rep)
        for (const auto& c : cp.controls) {
            timing.resolve(Ray{cp.pilot_eye, normalize(c.bounds.center - cp.pilot_eye + Vec3{0.03, 0, 0})});
            ++n;
        }
    const double us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count() / n;
    MESSAGE("resolve: " << us << " us per gaze sample (this build)");
    MESSAGE(ok << " of " << visible << " visible controls picked (" << wrong << " wrong, " << none
               << " nothing; " << cp.controls.size() - static_cast<std::size_t>(visible) << " hidden)\n" << failures);
    CHECK(ok >= visible * 95 / 100);
}

TEST_CASE("C172: control triangles and referenced datarefs" * doctest::skip(!have_c172())) {
    const Fixture& f = c172();
    const auto tris = control_triangles(f.cockpit);
    REQUIRE(tris.size() == f.cockpit.controls.size());
    std::size_t total = 0;
    for (std::size_t i = 0; i < tris.size(); ++i) {
        CHECK(tris[i].empty() == !f.cockpit.controls[i].visible);
        total += tris[i].size();
    }
    CHECK(total == f.cockpit.hotspots.size() + f.cockpit.dynamic_tris.size()); // none ignored here

    const auto refs = referenced_datarefs(f.model);
    MESSAGE(refs.size() << " datarefs referenced by hide/ANIM");
    const DataRef slider{"sim/cockpit2/switches/custom_slider_on", 22, false};
    CHECK(std::find(refs.begin(), refs.end(), slider) != refs.end());
    for (const auto& r : refs) CHECK_FALSE(r.is_command);
}

TEST_CASE("C172: moving parts are excluded from the scene unless enabled" * doctest::skip(!have_c172())) {
    const Fixture& f = c172();
    CHECK_FALSE(f.settings.moving_parts_occlude); // default
    Settings with_moving = f.settings;
    with_moving.moving_parts_occlude = true;
    const Cockpit cp = build_cockpit(f.model, zero_value, with_moving);
    MESSAGE("scene triangles: " << f.cockpit.scene.size() << " static, " << cp.scene.size()
                                << " with moving parts");
    CHECK(cp.scene.size() > f.cockpit.scene.size());
    CHECK(cp.controls.size() == f.cockpit.controls.size());
}
