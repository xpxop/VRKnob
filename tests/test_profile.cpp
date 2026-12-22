// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop
// Settings file, per-aircraft profiles and profile-driven input handling.

#include "vrknob/actuator.h"
#include "vrknob/cockpit.h"
#include "vrknob/paths.h"
#include "vrknob/profile.h"
#include "vrknob/resolver.h"
#include "vrknob/settings_io.h"

#include <doctest/doctest.h>

#include <filesystem>
#include <fstream>

using namespace vrknob;

TEST_CASE("settings: round trip, partial files and errors") {
    Settings a;
    a.mode = TargetingMode::PushToLock;
    a.lock_timeout_s = 2.25;
    a.concentric_primary = ConcentricPrimary::Gazed;
    a.look.focus_color = {0.1f, 0.2f, 0.3f, 0.4f};
    a.xr_left_highlight_own = true;
    a.xr_left_look.style = HighlightStyle::Halo;
    a.xr_left_look.ring_width_mm = 2.5;
    a.moving_parts_occlude = true;
    const std::string text = settings_json(a);
    CHECK(text.find("\"mode\": \"push_to_lock\"") != std::string::npos);

    Settings b;
    std::vector<std::string> w;
    REQUIRE(parse_settings(text, b, w));
    CHECK(w.empty());
    CHECK(b.mode == TargetingMode::PushToLock);
    CHECK(b.lock_timeout_s == doctest::Approx(2.25));
    CHECK(b.concentric_primary == ConcentricPrimary::Gazed);
    CHECK(b.look.focus_color.b == doctest::Approx(0.3f));
    CHECK(b.xr_left_highlight_own);
    CHECK(b.xr_left_look.style == HighlightStyle::Halo);
    CHECK(b.xr_left_look.ring_width_mm == doctest::Approx(2.5));
    CHECK(&source_look(b, 1) == &b.xr_left_look);
    CHECK(&source_look(b, 0) == &b.look);
        CHECK(b.moving_parts_occlude);
    Settings h;
    w.clear();
    REQUIRE(parse_settings(R"({ "highlight_style": "mesh", "mesh_period_m": 0.004 })", h, w));
    CHECK(w.empty());
    CHECK(h.look.style == HighlightStyle::Mesh);
    CHECK(h.look.mesh_period_m == doctest::Approx(0.004));
    CHECK(Settings{}.look.style == HighlightStyle::Ring);
    // A source's own look: an object; missing keys keep their value, unknown keys are reported.
    w.clear();
    REQUIRE(parse_settings(R"({ "gaze_highlight_own": true, "gaze_look": { "style": "halo", "glow_luminance": 800,
                                "bogus": 1 } })", h, w));
    CHECK(h.gaze_highlight_own);
    CHECK(h.gaze_look.style == HighlightStyle::Halo);
    CHECK(h.gaze_look.glow_luminance == doctest::Approx(800));
    CHECK(w.size() == 1);
    // A bad key is reported and skipped; the keys after it still count (one warning per look).
    Settings bad;
    w.clear();
    REQUIRE(parse_settings(R"({ "xr_right_look": { "bogus": 1, "ring_gap": "wide", "style": "dashed",
                                "dot_size_mm": 6 } })", bad, w));
    CHECK(bad.xr_right_look.style == HighlightStyle::Dashed);
    CHECK(bad.xr_right_look.dot_size_mm == doctest::Approx(6));
    CHECK(bad.xr_right_look.ring_gap == doctest::Approx(HighlightLook{}.ring_gap));
    REQUIRE(w.size() == 1);
    CHECK(w[0].find("bogus") != std::string::npos);
    CHECK(w[0].find("ring_gap") != std::string::npos);
    // Styles of the 1.3.0 test builds that became switches: converted and reported once; the other
    // keys of a look object still count.
    Settings o;
    w.clear();
    REQUIRE(parse_settings(R"({ "highlight_style": "glow", "xr_left_look": { "style": "spill", "ring_gap": 0.3 } })", o, w));
    CHECK(o.look.style == HighlightStyle::Ring);
    CHECK(o.look.glow);
    CHECK(o.xr_left_look.style == HighlightStyle::Ring);
    CHECK(o.xr_left_look.flashlight);
    CHECK(o.xr_left_look.ring_gap == doctest::Approx(0.3));
    CHECK(w.size() == 2);
    // New look keys round-trip.
    o.look.ring_size = RingSize::Absolute, o.look.ring_diameter_mm = 7, o.look.light_falloff = LightFalloff::Flat;
    o.look.light_dot_brightness = 0.2, o.look.flashlight_size = 2, o.look.dot_size_mm = 5;
    Settings o2;
    w.clear();
    REQUIRE(parse_settings(settings_json(o), o2, w));
    CHECK(w.empty());
    CHECK(o2.look == o.look);
    CHECK(o2.xr_left_look == o.xr_left_look);
    // Test-build names: glass -> light_dot, glass_shell -> dotted_shell, glass_* keys -> light_dot_*.
    Settings g;
    w.clear();
    REQUIRE(parse_settings(R"({ "highlight_style": "glass", "glass_brightness": 0.5,
                                "gaze_look": { "style": "glass_shell", "glass_size": 2 } })", g, w));
    CHECK(g.look.style == HighlightStyle::LightDot);
    CHECK(g.look.light_dot_brightness == doctest::Approx(0.5));
    CHECK(g.gaze_look.style == HighlightStyle::DottedShell);
    CHECK(g.gaze_look.light_dot_size == doctest::Approx(2.0));
    CHECK(w.size() == 2); // the two style conversions

    Settings c;
    w.clear();
    REQUIRE(parse_settings(R"({ "cone_deg": 3, "mode": "sometimes", "bogus": 1, "highlight": 1,
                                "_note": "ignored" })", c, w));
    CHECK(c.cone_deg == doctest::Approx(3.0));
    CHECK(c.mode == TargetingMode::Always); // bad value keeps the default
    CHECK(c.highlight);
    CHECK(w.size() == 3); // mode, bogus, highlight

    w.clear();
    CHECK_FALSE(parse_settings("not json", c, w));
    CHECK(w.size() == 1);
}

TEST_CASE("profile parsing: bindings, selectors and warnings") {
    Profile p;
    std::vector<std::string> w;
    REQUIRE(parse_profile(R"({
      "version": 1,
      "controls": [
        { "match": "command_knob a b", "invert": true, "step": 2, "accel_rate2_hz": 30, "hold_rate_hz": 15 },
        { "label": "Beacon", "object": "cockpit", "push": { "flip": "sim/beacon_on" },
          "cw": { "command": "sim/x" }, "ccw": "none",
          "cw2": { "dataref": "sim/v[1]", "add": 0.5, "min": 0, "max": 2, "wrap": true },
          "ccw2": { "dataref": "sim/v", "set": 3 }, "push2": { "dataref": "sim/t", "toggle": [1, 0] } },
        { "invert": true },
        { "match": "x", "cw": { "dataref": "sim/v" }, "frobnicate": 1, "_note": "fine" },
        42
      ]
    })", p, w));
    REQUIRE(p.entries.size() == 3);
    CHECK(p.entries[0].config.invert);
    CHECK(p.entries[0].config.step == 2);
    CHECK(p.entries[0].config.accel_rate2_hz == 30);
    CHECK(p.entries[0].config.hold_rate_hz == 15);
    CHECK_FALSE(p.entries[0].config.bounce_max_s.has_value());
    const auto& e = p.entries[1].config;
    CHECK(p.entries[1].object == "cockpit");
    CHECK(e.inputs[static_cast<std::size_t>(InputSlot::Push)].kind == InputBinding::Kind::Flip);
    CHECK(e.inputs[static_cast<std::size_t>(InputSlot::Cw)].command == "sim/x");
    CHECK(e.inputs[static_cast<std::size_t>(InputSlot::Ccw)].kind == InputBinding::Kind::None);
    const auto& add = e.inputs[static_cast<std::size_t>(InputSlot::Cw2)];
    CHECK(add.kind == InputBinding::Kind::Add);
    CHECK(add.dataref.index == 1);
    CHECK(add.wrap);
    CHECK(e.inputs[static_cast<std::size_t>(InputSlot::Ccw2)].value == 3);
    CHECK(e.inputs[static_cast<std::size_t>(InputSlot::Pull)].v1 == 1); // "push2" = older name of "pull"
    // entry 3 has no selector, entry 4: incomplete binding + unknown key, entry 5 not an object
    CHECK(w.size() == 4);

    w.clear();
    Profile bad;
    CHECK_FALSE(parse_profile("[1, 2]", bad, w));
}

namespace {

Control knob_control(Manipulator& m, AircraftModel& model, ManipType t, std::vector<std::string> cmds,
                     std::vector<double> params = {}, std::vector<std::string> drefs = {}) {
    m.type = t;
    m.commands = std::move(cmds);
    m.params = std::move(params);
    for (const auto& d : drefs) m.datarefs.push_back(DataRef::parse(d));
    model.objects.resize(1);
    model.objects[0].obj.manips = {m};
    Control c;
    ControlPart part;
    part.object = 0;
    part.manip = 0;
    part.type = t;
    part.kind = part_kind(t);
    c.parts = {part};
    assign_roles(c, ConcentricPrimary::Outer);
    return c;
}

InputBinding command_binding(std::string cmd) {
    InputBinding b;
    b.kind = InputBinding::Kind::Command;
    b.command = std::move(cmd);
    return b;
}

} // namespace

TEST_CASE("plan_input: invert, step, bindings and flip") {
    AircraftModel model;
    Manipulator m;
    Control c = knob_control(m, model, ManipType::CommandKnob, {"sim/down", "sim/up"});
    const ValueFn zero = zero_value;
    auto run = [&](Channel ch, Input in, const ValueFn& v = zero_value) {
        return plan_input(c, model, ch, in, ConcentricPrimary::Outer, -1, v);
    };
    CHECK(run(Channel::Primary, Input::Cw)[0].command == "sim/down");
    c.config.invert = true;
    CHECK(run(Channel::Primary, Input::Cw)[0].command == "sim/up");
    c.config.step = 3;
    const auto rep3 = run(Channel::Primary, Input::Cw);
    REQUIRE(rep3.size() == 3); // command repeated per click
    for (const auto& x : rep3) CHECK(x.command == "sim/up");

    // Binding override on the (inverted) slot: cw now uses the ccw binding.
    c.config.inputs[static_cast<std::size_t>(InputSlot::Ccw)] = command_binding("sim/custom");
    auto a = run(Channel::Primary, Input::Cw);
    REQUIRE(a.size() == 3);
    CHECK(a[0].command == "sim/custom");
    c.config = {};

    // Push binding with command: held.
    c.config.inputs[static_cast<std::size_t>(InputSlot::Push)] = command_binding("sim/press");
    CHECK(run(Channel::Primary, Input::PushBegin)[0].kind == Action::Kind::CommandBegin);
    CHECK(run(Channel::Primary, Input::PushEnd)[0].kind == Action::Kind::CommandEnd);

    // Flip: state 0 -> the control's cw action, state 1 -> its ccw action.
    InputBinding flip;
    flip.kind = InputBinding::Kind::Flip;
    flip.dataref = DataRef::parse("sim/state");
    c.config.inputs[static_cast<std::size_t>(InputSlot::Push)] = flip;
    CHECK(run(Channel::Primary, Input::PushBegin)[0].command == "sim/down");
    CHECK(run(Channel::Primary, Input::PushBegin, [](const DataRef&) { return 1.0; })[0].command == "sim/up");
    CHECK(run(Channel::Primary, Input::PushEnd).empty());

    // Dataref bindings.
    InputBinding add;
    add.kind = InputBinding::Kind::Add;
    add.dataref = DataRef::parse("sim/v");
    add.value = 1;
    add.min = 0;
    add.max = 3;
    add.wrap = true;
    c.config.inputs[static_cast<std::size_t>(InputSlot::Cw2)] = add;
    auto v = run(Channel::Secondary, Input::Cw, [](const DataRef&) { return 3.0; });
    REQUIRE(v.size() == 1);
    CHECK(v[0].value == doctest::Approx(1.0)); // 4 wraps to 1
    c.config.inputs[static_cast<std::size_t>(InputSlot::Ccw2)].kind = InputBinding::Kind::None;
    CHECK(run(Channel::Secondary, Input::Ccw).empty());
}

TEST_CASE("plan_input: acceleration scales value steps and command repeats") {
    AircraftModel model;
    Manipulator m;
    Control c = knob_control(m, model, ManipType::CommandKnob, {"sim/up", "sim/down"});
    const auto acc = plan_input(c, model, Channel::Primary, Input::Cw, ConcentricPrimary::Outer, -1, zero_value, nullptr, 3.0);
    REQUIRE(acc.size() == 3);
    for (const auto& x : acc) CHECK(x.command == "sim/up"); // 2026-11-14: copies came out empty (aliasing)
    CHECK(plan_input(c, model, Channel::Primary, Input::PushBegin, ConcentricPrimary::Outer, -1, zero_value, nullptr, 3.0).empty());

    AircraftModel model2;
    Manipulator m2;
    Control k = knob_control(m2, model2, ManipType::AxisKnob, {}, {0, 1, 0.1, 0.5}, {"sim/vol"});
    const auto a = plan_input(k, model2, Channel::Primary, Input::Cw, ConcentricPrimary::Outer, -1,
                              [](const DataRef&) { return 0.2; }, nullptr, 2.0);
    REQUIRE(a.size() == 1);
    CHECK(a[0].value == doctest::Approx(0.4));
}

TEST_CASE("plan_input: step overrides the value step of axis knobs") {
    AircraftModel model;
    Manipulator m;
    Control c = knob_control(m, model, ManipType::AxisKnob, {}, {0, 1, 0.1, 0.5}, {"sim/vol"});
    c.config.step = 0.25;
    const auto a = plan_input(c, model, Channel::Primary, Input::Cw, ConcentricPrimary::Outer, -1,
                              [](const DataRef&) { return 0.5; });
    REQUIRE(a.size() == 1);
    CHECK(a[0].value == doctest::Approx(0.75));
}

TEST_CASE("C172: the shipped profile and the generated template" *
          doctest::skip(!std::filesystem::exists(VRKNOB_XP12_FILES_DIR "/Cessna 172 SP/Cessna_172SP.acf"))) {
    AircraftModel model;
    REQUIRE_FALSE(load_aircraft(VRKNOB_XP12_FILES_DIR "/Cessna 172 SP/Cessna_172SP.acf", model));
    const auto text = read_text_file(VRKNOB_PROFILES_DIR "/Cessna_172SP.json");
    REQUIRE(text);
    Profile profile;
    std::vector<std::string> w;
    REQUIRE(parse_profile(*text, profile, w));
    CHECK(w.empty());
    const Settings s;
    const Cockpit cp = build_cockpit(model, zero_value, s, &profile);
    CHECK(cp.profile_entries == 12);
    CHECK(cp.profile_matched == 12);
    CHECK(cp.profile_ignored == 1);
    for (const auto& warn : cp.warnings) CHECK_MESSAGE(warn.find("profile") == std::string::npos, warn);

    // The ignored control can't be focused, even when looked at directly.
    int ignored = -1;
    for (std::size_t i = 0; i < cp.controls.size(); ++i)
        if (cp.controls[i].config.ignore) ignored = static_cast<int>(i);
    REQUIRE(ignored >= 0);
    TargetResolver r(cp, s);
    const auto& ic = cp.controls[static_cast<std::size_t>(ignored)];
    CHECK(r.resolve({cp.pilot_eye, normalize(ic.bounds.center - cp.pilot_eye)}).control != ignored);

    // OBS1 is not inverted (2026-11-14 sim test: cw = obs1_down turns it the right way).
    for (const auto& c : cp.controls)
        if (c.label == "OBS VOR - nav1")
            CHECK(plan_input(c, model, Channel::Primary, Input::Cw, s.concentric_primary, -1, zero_value)[0].command ==
                  "sim/radios/obs1_down");

    // The template is a valid profile that selects every control and changes nothing.
    const std::string tmpl = profile_template(build_cockpit(model, zero_value, s), model, "Cessna_172SP.acf");
    Profile tp;
    w.clear();
    REQUIRE(parse_profile(tmpl, tp, w));
    CHECK(w.empty());
    REQUIRE(tp.aircraft); // the template names its aircraft, so a copy is used only for it
    CHECK(tp.aircraft->studio == "Laminar Research");
    CHECK(identity_matches(*tp.aircraft, model.acf.identity));
    const Cockpit cp2 = build_cockpit(model, zero_value, s, &tp);
    CHECK(cp2.profile_matched == static_cast<int>(cp2.controls.size()));
    CHECK(cp2.profile_ignored == 0);
    CHECK(cp2.hotspots.size() == build_cockpit(model, zero_value, s).hotspots.size());
}

TEST_CASE("profile: shipped Zibo 737 profile and the zibo_smoke.txt aim poses" *
          doctest::skip(!std::filesystem::exists(VRKNOB_XP12_FILES_DIR "/B737-800X/b738_4k.acf"))) {
    AircraftModel model;
    REQUIRE_FALSE(load_aircraft(VRKNOB_XP12_FILES_DIR "/B737-800X/b738_4k.acf", model));
    const auto text = read_text_file(VRKNOB_PROFILES_DIR "/b738_4k.json");
    REQUIRE(text);
    Profile profile;
    std::vector<std::string> w;
    REQUIRE(parse_profile(*text, profile, w));
    CHECK(w.empty());
    const Settings s;
    const Cockpit cp = build_cockpit(model, zero_value, s, &profile);
    CHECK(cp.profile_entries == 7);
    CHECK(cp.profile_matched == 7);
    CHECK(cp.profile_ignored == 2);
    for (const auto& warn : cp.warnings) CHECK_MESSAGE(warn.find("profile") == std::string::npos, warn);

    // Head poses used by sim-tests/zibo_smoke.txt (pilot eye, aimed at the control centre).
    TargetResolver r(cp, s);
    auto look = [&](double psi, double the) -> const Control* {
        r.reset();
        const GazeResult g = r.resolve(gaze_ray({-0.5151, 1.3259, -15.6393}, psi, the, cp.cg_offset));
        return g.control < 0 ? nullptr : &cp.controls[static_cast<std::size_t>(g.control)];
    };
    auto first = [&](const Control& c, Channel ch, Input in) {
        const auto acts = plan_input(c, model, ch, in, s.concentric_primary, -1, zero_value);
        return acts.empty() ? std::string() : acts[0].command;
    };
    const Control* mcp = look(35.2616, -9.0337);
    REQUIRE(mcp);
    CHECK(mcp->label == "Bank Angle");
    CHECK(first(*mcp, Channel::Primary, Input::Cw) == "laminar/B738/autopilot/heading_up");
    CHECK(first(*mcp, Channel::Secondary, Input::Ccw) == "laminar/B738/autopilot/bank_angle_dn");
    const Control* baro = look(21.0689, -9.6946);
    REQUIRE(baro);
    CHECK(baro->label == "Capt Baro IN or HPA");
    CHECK(first(*baro, Channel::Primary, Input::Cw) == "laminar/B738/pilot/barometer_up");
    const Control* logo = look(52.7687, 8.5574);
    REQUIRE(logo);
    CHECK(logo->label == "logo light");
    const auto push = plan_button(*logo, model, Button::Push, true, zero_value);
    REQUIRE(push.size() == 1);
    CHECK(push[0].value == 1.0); // logo light off (0) -> on
}

TEST_CASE("profile: config_is_default agrees with the written entry for every field") {
    // config_is_default() checks the fields directly (it runs for every control each frame);
    // it must flag exactly the configs that write something into the profile.
    using Mod = void (*)(ControlConfig&);
    const Mod mods[] = {
        [](ControlConfig& c) { c.ignore = true; },
        [](ControlConfig& c) { c.gaze = true; },
        [](ControlConfig& c) { c.hands = false; },
        [](ControlConfig& c) { c.gaze_size = 1.5; },
        [](ControlConfig& c) { c.hand_size = 2; },
        [](ControlConfig& c) { c.invert = true; },
        [](ControlConfig& c) { c.swap = true; },
        [](ControlConfig& c) { c.step = 0.5; },
        [](ControlConfig& c) { c.step2 = 0.5; },
        [](ControlConfig& c) { c.detent_steps = false; },
        [](ControlConfig& c) { c.group = "x"; },
        [](ControlConfig& c) { c.axis_max_rate_hz = 1; },
        [](ControlConfig& c) { c.bounce_max_s = 1; },
        [](ControlConfig& c) { c.bounce_ratio = 1; },
        [](ControlConfig& c) { c.reverse_window_s = 1; },
        [](ControlConfig& c) { c.accel_cutoff1_hz = 1; },
        [](ControlConfig& c) { c.accel_cutoff2_hz = 1; },
        [](ControlConfig& c) { c.accel_rate1_hz = 1; },
        [](ControlConfig& c) { c.accel_rate2_hz = 1; },
        [](ControlConfig& c) { c.hold_fast_s = 1; },
        [](ControlConfig& c) { c.hold_rate_hz = 1; },
        [](ControlConfig& c) { c.inputs[7].kind = InputBinding::Kind::None; },
    };
    ProfileEntry e;
    CHECK(config_is_default(e.config));
    CHECK(profile_entry_text(e) == "{}");
    for (std::size_t i = 0; i < std::size(mods); ++i) {
        ProfileEntry m;
        mods[i](m.config);
        CAPTURE(i);
        CHECK_FALSE(config_is_default(m.config));
        CHECK(profile_entry_text(m) != "{}");
    }
    e.config.from_profile = true; // bookkeeping only, not written
    CHECK(config_is_default(e.config));
}

TEST_CASE("profile: what responds to the gaze and the hands") {
    const auto gaze = [](const ControlConfig& c, bool only) { return responds(c, only, TargetedBy::Gaze); };
    const auto hands = [](const ControlConfig& c, bool only) { return responds(c, only, TargetedBy::Hands); };
    ControlConfig c;
    CHECK((gaze(c, false) && hands(c, false)));       // default: both
    CHECK((!gaze(c, true) && hands(c, true)));        // only selected: the hands stay
    set_responds(c, true, TargetedBy::Gaze, true);    // select it
    CHECK((gaze(c, true) && c.gaze == true));
    set_responds(c, true, TargetedBy::Gaze, false);   // back to the default: nothing stored
    CHECK(config_is_default(c));
    set_responds(c, false, TargetedBy::Gaze, false);
    CHECK((c.gaze == false && !c.ignore && hands(c, false)));
    set_responds(c, false, TargetedBy::Hands, false); // off for both = ignore
    CHECK((c.ignore && !c.gaze && !c.hands));
    CHECK((!gaze(c, true) && !hands(c, true)));
    set_responds(c, false, TargetedBy::Hands, true);  // only the hands come back
    CHECK((!c.ignore && hands(c, false) && !gaze(c, false)));
    set_responds(c, false, TargetedBy::Gaze, true);
    CHECK(config_is_default(c));

    // File: round trip, the mode at the root, notes kept, bad values reported.
    ProfileEntry e;
    e.label = "Knob";
    e.config.gaze = true;
    e.config.hands = false;
    e.config.gaze_size = 2.5;
    e.config.hand_size = 1.5;
    std::string text = set_gaze_only_selected(upsert_profile_entry(R"({"_n": "note"})", e, "about"), true, "about");
    Profile p;
    std::vector<std::string> w;
    REQUIRE(parse_profile(text, p, w));
    CHECK(w.empty());
    CHECK(p.gaze_only_selected);
    REQUIRE(p.entries.size() == 1);
    CHECK((p.entries[0].config.gaze == true && p.entries[0].config.hands == false));
    CHECK((p.entries[0].config.gaze_size == 2.5 && p.entries[0].config.hand_size == 1.5));
    text = set_gaze_only_selected(text, false, "about");
    CHECK(text.find("gaze_only_selected") == std::string::npos);
    CHECK(text.find("note") != std::string::npos);
    Profile bad;
    REQUIRE(parse_profile(R"({"gaze_only_selected": 1, "controls": [{"label": "A", "gaze": 1, "gaze_size": 9}]})", bad, w));
    CHECK(w.size() == 3);
    CHECK_FALSE(bad.gaze_only_selected);
    CHECK(bad.entries[0].config.gaze_size == 1);
}

TEST_CASE("aircraft identity: matching ignores case, spaces and empty profile fields") {
    const AircraftIdentity toliss{"ToLiss", "Gliding Kiwi", "ToLiSs A321 Hi Def"};
    CHECK(identity_matches(toliss, toliss));
    CHECK(identity_matches({" toliss ", "GLIDING KIWI", "other name"}, toliss)); // name is not compared
    CHECK(identity_matches({"ToLiss", "", ""}, toliss));
    CHECK(identity_matches({}, toliss));
    CHECK_FALSE(identity_matches({"Other Studio", "Gliding Kiwi", ""}, toliss));
    CHECK_FALSE(identity_matches({"ToLiss", "Someone", ""}, toliss));
}

TEST_CASE("aircraft identity: parsed from the profile and written after version") {
    Profile p;
    std::vector<std::string> w;
    REQUIRE(parse_profile(R"({"version": 1, "aircraft": {"studio": "S", "author": "A", "name": "N"}})", p, w));
    CHECK(w.empty());
    REQUIRE(p.aircraft);
    CHECK(p.aircraft->studio == "S");
    CHECK(p.aircraft->author == "A");
    CHECK(p.aircraft->name == "N");
    Profile q;
    REQUIRE(parse_profile(R"({"version": 1})", q, w));
    CHECK_FALSE(q.aircraft);
    CHECK_FALSE(profile_aircraft(R"({"version": 1})"));

    const std::string t = set_profile_aircraft(R"({"_about": "x", "version": 1, "controls": []})", {"S", "A", "N"});
    CHECK(t.find("\"_about\"") < t.find("\"aircraft\""));
    CHECK(t.find("\"version\"") < t.find("\"aircraft\""));
    CHECK(t.find("\"aircraft\"") < t.find("\"controls\""));
    REQUIRE(profile_aircraft(t));
    CHECK(profile_aircraft(t)->author == "A");
    // Replaced in place, not duplicated.
    const std::string t2 = set_profile_aircraft(t, {"S2", "A2", "N2"});
    CHECK(profile_aircraft(t2)->studio == "S2");
    CHECK(t2.find("\"aircraft\"") == t2.rfind("\"aircraft\""));
}

TEST_CASE("choose_profile: same .acf name, different aircraft") {
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "vrknob_test_choose_profile";
    fs::remove_all(dir);
    const fs::path own = dir / "profiles", com = own / "community";
    fs::create_directories(com);
    const AircraftIdentity toliss{"ToLiss", "Gliding Kiwi", "ToLiSs A321"}, other{"Other Studio", "Someone", "A321"};
    auto write = [](const fs::path& f, const std::string& text) { std::ofstream(f, std::ios::binary) << text; };
    const std::string toliss_json = R"({"version": 1, "aircraft": {"studio": "ToLiss", "author": "Gliding Kiwi"}})";

    // Nothing there: a new own file with the plain name.
    ProfileChoice c = choose_profile(dir, "a321", toliss);
    CHECK_FALSE(c.load);
    CHECK(c.own == own / "a321.json");

    // Community profile for the ToLiss: loaded for the ToLiss (seed of the own file), skipped for the other.
    write(com / "a321.json", toliss_json);
    c = choose_profile(dir, "a321", toliss);
    CHECK(c.load == com / "a321.json");
    CHECK(c.community);
    CHECK(c.seed == com / "a321.json");
    CHECK(c.own == own / "a321.json");
    CHECK(profile_display_name(c) == "community/a321.json");
    c = choose_profile(dir, "a321", other);
    CHECK_FALSE(c.load);
    CHECK(c.skipped.size() == 1);
    CHECK(c.own == own / "a321.json");

    // Own ToLiss file: the other aircraft gets "a321 (Other Studio).json".
    write(own / "a321.json", toliss_json);
    c = choose_profile(dir, "a321", toliss);
    CHECK(c.load == own / "a321.json");
    CHECK_FALSE(c.community);
    c = choose_profile(dir, "a321", other);
    CHECK_FALSE(c.load);
    CHECK(c.own == own / "a321 (Other Studio).json");
    write(own / "a321 (Other Studio).json",
          R"({"version": 1, "aircraft": {"studio": "Other Studio", "author": "Someone"}})");
    c = choose_profile(dir, "a321", other);
    CHECK(c.load == own / "a321 (Other Studio).json");
    c = choose_profile(dir, "a321", toliss); // and the ToLiss still gets its own
    CHECK(c.load == own / "a321.json");
    // A third aircraft with the same studio name and another author.
    c = choose_profile(dir, "a321", {"Other Studio", "Third", ""});
    CHECK(c.own == own / "a321 (Other Studio 2).json");

    // Older own profile without "aircraft": used for any aircraft with that file name, before a
    // matching community one.
    write(own / "a321.json", R"({"version": 1})");
    c = choose_profile(dir, "a321", toliss);
    CHECK(c.load == own / "a321.json");
    // ... but a matching own file beats it.
    c = choose_profile(dir, "a321", other);
    CHECK(c.load == own / "a321 (Other Studio).json");
    // Other stems are not candidates.
    write(own / "a321_StdDef.json", "{}");
    c = choose_profile(dir, "a321_StdDef", toliss);
    CHECK(c.load == own / "a321_StdDef.json");
    fs::remove_all(dir);
}

TEST_CASE("profile: every community profile parses without warnings") {
    namespace fs = std::filesystem;
    int n = 0;
    for (const auto& f : fs::directory_iterator(VRKNOB_PROFILES_DIR)) {
        if (f.path().extension() != ".json") continue;
        ++n;
        const auto text = read_text_file(f.path());
        REQUIRE(text);
        Profile p;
        std::vector<std::string> w;
        CAPTURE(f.path().filename().string());
        CHECK(parse_profile(*text, p, w));
        CHECK(w.empty());
        CHECK_FALSE(p.entries.empty());
    }
    CHECK(n >= 4);
}

TEST_CASE("community profiles: \"aircraft\" matches the aircraft (needs xp12_files)") {
    namespace fs = std::filesystem;
    std::error_code ec;
    if (!fs::is_directory(VRKNOB_XP12_FILES_DIR, ec)) return;
    int checked = 0;
    for (const auto& f : fs::directory_iterator(VRKNOB_PROFILES_DIR)) {
        if (f.path().extension() != ".json") continue;
        const auto text = read_text_file(f.path());
        REQUIRE(text);
        const auto a = profile_aircraft(*text);
        CAPTURE(f.path().filename().string());
        CHECK(a.has_value()); // every shipped profile names its aircraft
        const std::string acf_name = f.path().stem().string() + ".acf";
        for (fs::recursive_directory_iterator it(VRKNOB_XP12_FILES_DIR, ec), end; !ec && it != end; it.increment(ec)) {
            if (it->path().filename() != acf_name) continue;
            const auto acf_text = read_text_file(it->path());
            Acf acf;
            REQUIRE(acf_text);
            REQUIRE_FALSE(parse_acf(*acf_text, acf));
            CHECK(identity_matches(*a, acf.identity));
            CHECK(a->name == acf.identity.name);
            ++checked;
            break;
        }
    }
    MESSAGE("community profiles checked against their .acf: " << checked);
}
