// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop
// Regression tests against the real Laminar C172 files in xp12_files/ (gitignored).
// Skipped automatically when the files are not present.

#include "vrknob/aircraft.h"

#include <doctest/doctest.h>

#include <filesystem>
#include <map>

using namespace vrknob;

namespace {

const std::filesystem::path kAcf = VRKNOB_XP12_FILES_DIR "/Cessna 172 SP/Cessna_172SP.acf";

bool have_c172() { return std::filesystem::exists(kAcf); }

const LoadedObject* find_object(const AircraftModel& m, std::string_view file) {
    for (const auto& o : m.objects)
        if (o.attachment.file == file) return &o;
    return nullptr;
}

} // namespace

TEST_CASE("C172: every attached object loads and the cockpit has 154 manipulators" *
          doctest::skip(!have_c172())) {
    AircraftModel model;
    REQUIRE_FALSE(load_aircraft(kAcf, model));
    CHECK(model.objects.size() == 42);
    for (const auto& o : model.objects) CHECK_MESSAGE(o.ok(), o.attachment.file << ": " << o.error);

    const LoadedObject* cockpit = find_object(model, "../Cessna_172SP_cockpit.obj");
    REQUIRE(cockpit);
    const Obj8& obj = cockpit->obj;
    CHECK(obj.manip_lines == 159);
    CHECK(obj.manips.size() == 154);

    std::map<std::string, int> counts;
    for (const auto& m : obj.manips) ++counts[m.type_name];
    CHECK(counts["command"] == 87);
    CHECK(counts["command_knob"] == 20);
    CHECK(counts["command_switch_up_down"] == 14);
    CHECK(counts["command_switch_left_right"] == 2);
    CHECK(counts["axis_knob"] == 13);
    CHECK(counts["toggle"] == 3);
    CHECK(counts["noop"] == 7);
    CHECK(counts["drag_axis"] == 4);
    CHECK(counts["drag_rotate"] == 1);
    CHECK(counts["drag_xy"] == 2);
    CHECK(counts["wrap"] == 1);
    for (const auto& m : obj.manips) CHECK(m.type != ManipType::Unknown);
}

TEST_CASE("C172: heading bug knob binding and position" * doctest::skip(!have_c172())) {
    AircraftModel model;
    REQUIRE_FALSE(load_aircraft(kAcf, model));
    const LoadedObject* cockpit = find_object(model, "../Cessna_172SP_cockpit.obj");
    REQUIRE(cockpit);

    int found = -1;
    for (std::size_t i = 0; i < cockpit->obj.manips.size(); ++i) {
        const auto& m = cockpit->obj.manips[i];
        if (m.type == ManipType::CommandKnob && m.commands.at(0) == "sim/autopilot/heading_up") {
            CHECK(m.commands.at(1) == "sim/autopilot/heading_down");
            CHECK(m.label() == "Heading bug (autopilot)");
            found = static_cast<int>(i);
        }
    }
    REQUIRE(found >= 0);

    const auto geo = build_manip_geometry(cockpit->obj, zero_value);
    const auto& g = geo[static_cast<std::size_t>(found)];
    CHECK(g.visible);
    CHECK(g.triangles.size() == 10);
    // Lower-left of the panel, in front of the pilot (-z is forward; the pilot eye is at z ~1.07 m).
    CHECK(g.bounds.center.x == doctest::Approx(-0.2167).epsilon(0.01));
    CHECK(g.bounds.center.y == doctest::Approx(0.1711).epsilon(0.01));
    CHECK(g.bounds.center.z == doctest::Approx(0.3684).epsilon(0.01));
}

TEST_CASE("C172: pilot eye point (feet) lies in the cockpit OBJ frame" * doctest::skip(!have_c172())) {
    AircraftModel model;
    REQUIRE_FALSE(load_aircraft(kAcf, model));
    REQUIRE(model.acf.pilot_eye_ft);
    const Vec3 eye_m = *model.acf.pilot_eye_ft * 0.3048;
    CHECK(eye_m.x == doctest::Approx(-0.2438).epsilon(0.01));
    CHECK(eye_m.z == doctest::Approx(1.0668).epsilon(0.01));
}

TEST_CASE("C172: second G430 and S-TEC are hidden by custom_slider_on[22]" *
          doctest::skip(!have_c172())) {
    AircraftModel model;
    REQUIRE_FALSE(load_aircraft(kAcf, model));
    const LoadedObject* stec = find_object(model, "instruments/autopilot_s-tec/autopilot_s-tec.obj");
    REQUIRE(stec);
    CHECK(stec->attachment.hide_dataref.to_string() == "sim/cockpit2/switches/custom_slider_on[22]");
}
