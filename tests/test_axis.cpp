// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop
// Joystick axis as cw/ccw input; template defaults for all inputs.

#include "vrknob/actuator.h"
#include "vrknob/axis.h"
#include "vrknob/profile.h"
#include "vrknob/settings_io.h"

#include <doctest/doctest.h>

#include <filesystem>
#include <format>

using namespace vrknob;

TEST_CASE("axis: deflection to click rate (deadzone, linear, expo, invert)") {
    AxisSettings a; // deadzone 0.1, linear
    CHECK(axis_rate(0.5, a, 50) == 0);
    CHECK(axis_rate(0.54, a, 50) == 0);                       // inside the deadzone (8 %)
    CHECK(axis_rate(1.0, a, 50) == doctest::Approx(50));      // full cw
    CHECK(axis_rate(0.0, a, 50) == doctest::Approx(-50));     // full ccw
    CHECK(axis_rate(0.775, a, 50) == doctest::Approx(25));    // 55 % deflection = half way past the deadzone
    a.invert = true;
    CHECK(axis_rate(1.0, a, 50) == doctest::Approx(-50));
    a.invert = false;
    a.expo = 1.0; // cubic: half way -> 1/8 of the rate
    CHECK(axis_rate(0.775, a, 50) == doctest::Approx(50.0 / 8));
    CHECK(axis_rate(1.0, a, 50) == doctest::Approx(50));
}

TEST_CASE("axis stepper: steps at the rate, at most one per frame, immediate start and reversal") {
    AxisStepper s;
    int steps = 0;
    double t = 0;
    for (; t < 1.0; t += 1.0 / 60) steps += s.tick(t, 10.0); // 10 Hz for 1 s at 60 fps
    CHECK(steps >= 10);
    CHECK(steps <= 11);
    CHECK(s.active());
    int max_frame = 0, sum = 0;
    for (double end = t + 1.0; t < end; t += 1.0 / 45) { // 90 Hz requested at 45 fps
        const int st = s.tick(t, -90.0);
        max_frame = std::max(max_frame, std::abs(st));
        sum += st;
    }
    CHECK(max_frame == 1);
    CHECK(sum <= -44); // every frame, ccw
    CHECK(s.tick(t += 0.02, 0.0) == 0);
    CHECK_FALSE(s.active());
    CHECK(s.tick(t += 0.02, 5.0) == 1); // starts right away
}

TEST_CASE("axis settings: settings.json and the learn update") {
    Settings s;
    std::vector<std::string> w;
    REQUIRE(parse_settings(R"({ "axis_turn": { "index": 7, "invert": true, "max_rate_hz": 30, "expo": 0.5 },
                                "axis_turn2": { "index": 9 } })", s, w));
    CHECK(w.empty());
    CHECK(s.axis_turn.index == 7);
    CHECK(s.axis_turn.invert);
    CHECK(s.axis_turn.max_rate_hz == 30);
    CHECK(s.axis_turn.expo == 0.5);
    CHECK(s.axis_turn.deadzone == doctest::Approx(0.1)); // default kept
    CHECK(s.axis_turn2.index == 9);
    CHECK(settings_json(Settings{}).find("\"axis_turn\"") != std::string::npos);

    const auto updated = set_axis_index(R"({ "cone_deg": 3, "axis_turn2": { "invert": true } })", "axis_turn2", 4);
    REQUIRE(updated);
    Settings u;
    REQUIRE(parse_settings(*updated, u, w));
    CHECK(u.cone_deg == 3);
    CHECK(u.axis_turn2.index == 4);
    CHECK(u.axis_turn2.invert);
    CHECK_FALSE(set_axis_index("not json", "axis_turn", 1));

    Profile p;
    REQUIRE(parse_profile(R"({ "controls": [ { "label": "x", "axis_max_rate_hz": 20 } ] })", p, w));
    CHECK(w.empty());
    CHECK(p.entries[0].config.axis_max_rate_hz == 20);
}

TEST_CASE("template: defaults for all 8 inputs, still a valid no-op profile" *
          doctest::skip(!std::filesystem::exists(VRKNOB_XP12_FILES_DIR "/Cessna 172 SP/Cessna_172SP.acf"))) {
    AircraftModel model;
    REQUIRE_FALSE(load_aircraft(VRKNOB_XP12_FILES_DIR "/Cessna 172 SP/Cessna_172SP.acf", model));
    const Settings s;
    const Cockpit cp = build_cockpit(model, zero_value, s);
    const std::string t = profile_template(cp, model, "Cessna_172SP.acf");
    CHECK(t.find("\"_defaults\"") != std::string::npos);
    CHECK(t.find("\"push\": {\"command\": \"sim/electrical/battery_1_on\"}") != std::string::npos);
    CHECK(t.find("\"pull\": {\"command\": \"sim/electrical/battery_1_off\"}") != std::string::npos);
    CHECK(t.find("\"cw\": {\"command\": \"sim/autopilot/heading_up\"}") != std::string::npos);
    CHECK(t.find("\"_cw_note\": \"sim/cockpit2/controls/flap_ratio moves to the next detent stop") != std::string::npos);
    // COM volume: axis_knob 0..1 step 0.1
    CHECK(t.find("{\"dataref\": \"sim/cockpit2/radios/actuators/audio_volume_com1\", \"add\": 0.1, \"min\": 0, \"max\": 1}") !=
          std::string::npos);

    Profile p;
    std::vector<std::string> w;
    REQUIRE(parse_profile(t, p, w));
    CHECK(w.empty());
    const Cockpit cp2 = build_cockpit(model, zero_value, s, &p);
    CHECK(cp2.profile_matched == static_cast<int>(cp2.controls.size()));
    for (const auto& c : cp2.controls)
        for (const auto& b : c.config.inputs) CHECK(b.kind == InputBinding::Kind::Default); // changes nothing

    // Every default binding (apart from "default") is itself a valid profile binding.
    std::string all = "{ \"controls\": [";
    int n = 0;
    for (const auto& c : cp.controls)
        for (std::size_t k = 0; k < kInputSlotNames.size(); ++k) {
            const auto d = default_binding_json(c, model, static_cast<InputSlot>(k));
            all += std::format("{}{{ \"label\": \"x{}\", \"{}\": {} }}", n++ ? ", " : "", n, kInputSlotNames[k], d.json);
        }
    Profile everything;
    w.clear();
    REQUIRE(parse_profile(all + "] }", everything, w));
    CHECK(w.empty());
}
