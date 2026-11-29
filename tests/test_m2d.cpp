// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop
// M2d: every manipulator type has a defined behaviour, detents, drag_xy, vrconfig hints.

#include "vrknob/actuator.h"
#include "vrknob/cockpit.h"
#include "vrknob/vrconfig.h"

#include <doctest/doctest.h>

#include <filesystem>

using namespace vrknob;

namespace {

Manipulator manip(ManipType t, std::vector<double> params, std::vector<std::string> cmds = {},
                  std::vector<std::string> drefs = {}) {
    Manipulator m;
    m.type = t;
    m.params = std::move(params);
    m.commands = std::move(cmds);
    for (const auto& d : drefs) m.datarefs.push_back(DataRef::parse(d));
    return m;
}

ValueFn value(double v) {
    return [v](const DataRef&) { return v; };
}

const std::filesystem::path kC172 = VRKNOB_XP12_FILES_DIR "/Cessna 172 SP/Cessna_172SP.acf";

} // namespace

TEST_CASE("every manipulator type has a defined behaviour") {
    struct Case {
        Manipulator m;
        bool turn, push; ///< expected to do something on cw / on push
    };
    const std::vector<Case> cases{
        {manip(ManipType::None, {}), false, false},
        {manip(ManipType::Noop, {}), false, false},
        {manip(ManipType::Command, {}, {"c"}), false, true},
        {manip(ManipType::CommandAxis, {0, 0.1, 0}, {"a", "b"}), true, false},
        {manip(ManipType::CommandKnob, {}, {"a", "b"}), true, false},
        {manip(ManipType::CommandKnob2, {}, {"a"}), true, true},
        {manip(ManipType::CommandSwitchUpDown, {}, {"a", "b"}), true, false},
        {manip(ManipType::CommandSwitchUpDown2, {}, {"a"}), true, true},
        {manip(ManipType::CommandSwitchLeftRight, {}, {"a", "b"}), true, false},
        {manip(ManipType::CommandSwitchLeftRight2, {}, {"a"}), true, true},
        {manip(ManipType::AxisKnob, {0, 1, 0.1, 0.5}, {}, {"d"}), true, false},
        {manip(ManipType::AxisSwitchUpDown, {0, 1, 0.5, 0.5}, {}, {"d"}), true, false},
        {manip(ManipType::AxisSwitchLeftRight, {0, 1, 0.5, 0.5}, {}, {"d"}), true, false},
        {manip(ManipType::Push, {1, 0}, {}, {"d"}), false, true},
        {manip(ManipType::Radio, {2}, {}, {"d"}), true, true},
        {manip(ManipType::Toggle, {1, 0}, {}, {"d"}), true, true},
        {manip(ManipType::Delta, {0.1, 0.5, 0, 1}, {}, {"d"}), true, true},
        {manip(ManipType::Wrap, {1, 0, 0, 3}, {}, {"d"}), true, false},
        {manip(ManipType::DragAxis, {0, 0, -0.06, 0, 1}, {}, {"d"}), true, false},
        {manip(ManipType::DragAxisPix, {100, 1, 1, 0, 1}, {}, {"d"}), true, false},
        {manip(ManipType::DragXY, {100, 100, -1, 1, 1, -1}, {}, {"x", "y"}), true, false},
        {manip(ManipType::DragRotate, {0, 0, 0, 1, 0, 0, -90, 90, 0, -1, 1, 0, 0}, {}, {"d", "none"}), true, false},
    };
    CHECK(cases.size() == 22);
    for (const auto& c : cases) {
        CAPTURE(std::string(to_string(c.m.type)));
        CHECK(plan_actions(c.m, Input::Cw, value(0.5)).empty() == !c.turn);
        CHECK(plan_actions(c.m, Input::PushBegin, value(0.5)).empty() == !c.push);
    }
}

TEST_CASE("detents: levers move from stop to stop") {
    Manipulator flaps = manip(ManipType::DragAxis, {0, -0.05, 0, 0, 1}, {}, {"sim/flaps"});
    flaps.detents = {{0, 0.333, 0}, {0.333, 0.666, 0.5}, {0.666, 1, 1}};
    CHECK(detent_stops(flaps) == std::vector<double>{0, 0.333, 0.666, 1});
    auto to = [&](Input in, double v, bool detents = true) {
        PlanOptions o;
        o.detents = detents;
        const auto a = plan_actions(flaps, in, value(v), o);
        REQUIRE(a.size() == 1);
        return a[0].value;
    };
    CHECK(to(Input::Cw, 0) == doctest::Approx(0.333));
    CHECK(to(Input::Cw, 0.2) == doctest::Approx(0.333));   // between stops: next stop
    CHECK(to(Input::Cw, 0.333) == doctest::Approx(0.666));
    CHECK(to(Input::Cw, 1.0) == doctest::Approx(1.0));     // at the end: stays
    CHECK(to(Input::Ccw, 1.0) == doctest::Approx(0.666));
    CHECK(to(Input::Ccw, 0.5) == doctest::Approx(0.333));
    CHECK(to(Input::Cw, 0, false) == doctest::Approx(0.05)); // detents off: 5 % steps

    // A single stop (the C172 trim wheel has "0 0") is not a detent lever.
    Manipulator trim = manip(ManipType::DragRotate, {0, 0, 0, 1, 0, 0, -90, 90, 0, -1, 1, 0, 0}, {}, {"t", "none"});
    trim.detents = {{0, 0, 0}};
    trim.wheel_delta = 0.005;
    CHECK(plan_actions(trim, Input::Cw, value(0))[0].value == doctest::Approx(0.005));
}

TEST_CASE("vrconfig parsing") {
    VrConfig c;
    std::vector<std::string> w;
    REQUIRE(parse_vrconfig(R"(A
1100
VRCONFIG
BEGIN_MANIP command_knob a/up a/dn   # comment
	DEG_PER_ACTION 20
	HOLD_MANIP
END_MANIP
#BEGIN_MANIP drag_xy x y
#END_MANIP
BEGIN_TELEPORT_HOTSPOT SITTING Pilot
	PRESET_XYZ 0 0 0
END_TELEPORT_HOTSPOT
)", c, w));
    CHECK(w.empty());
    REQUIRE(c.manips.size() == 1);
    CHECK(c.manips[0].signature == "command_knob a/up a/dn");
    CHECK(c.manips[0].hold);
    CHECK(c.manips[0].deg_per_action == 20);
    CHECK(c.teleport_hotspots == 1);
    VrConfig bad;
    CHECK_FALSE(parse_vrconfig("hello", bad, w));
}

TEST_CASE("C172: vrconfig, magneto key hold and flap detents" * doctest::skip(!std::filesystem::exists(kC172))) {
    AircraftModel model;
    REQUIRE_FALSE(load_aircraft(kC172, model));
    REQUIRE(model.vrconfig);
    CHECK(model.vrconfig->manips.size() == 3); // fuel selector, ignition (HOLD_MANIP), yoke
    CHECK(model.vrconfig->teleport_hotspots == 4);
    for (const auto& w : model.warnings) CHECK_MESSAGE(false, w);

    const Settings s;
    const Cockpit cp = build_cockpit(model, zero_value, s);
    auto find = [&](std::string_view label) -> const Control* {
        for (const auto& c : cp.controls)
            if (c.label == label) return &c;
        return nullptr;
    };
    const Control* key = find("MAGNETOS KEY / STARTER");
    REQUIRE(key);
    CHECK(key->parts[0].vr_hold);
    auto run = [&](const Control& c, Channel ch, Input in, double v) {
        return plan_input(c, model, ch, in, s.concentric_primary, -1, value(v), nullptr, 1.0, s.detent_steps);
    };
    const auto press = run(*key, Channel::Primary, Input::PushBegin, 0);
    REQUIRE(press.size() == 1);
    CHECK(press[0].kind == Action::Kind::CommandBegin);
    CHECK(press[0].command == "laminar/c172/ignition_up");
    CHECK(run(*key, Channel::Primary, Input::PushEnd, 0)[0].kind == Action::Kind::CommandEnd);
    CHECK(run(*key, Channel::Primary, Input::Cw, 0)[0].command == "laminar/c172/ignition_up"); // still steps

    const Control* flaps = find("Flaps handle");
    REQUIRE(flaps);
    const auto up = run(*flaps, Channel::Primary, Input::Cw, 0.0);
    REQUIRE(up.size() == 1);
    CHECK(up[0].dataref.name == "sim/cockpit2/controls/flap_ratio");
    CHECK(up[0].value == doctest::Approx(0.333));
    CHECK(run(*flaps, Channel::Primary, Input::Cw, 0.333)[0].value == doctest::Approx(0.666));
}

#include "vrknob/profile.h"
#include "vrknob/settings_io.h"

TEST_CASE("drag_xy: cw/ccw drive x, cw2/ccw2 drive y; detent_steps keys") {
    AircraftModel model;
    model.objects.resize(1);
    model.objects[0].obj.manips = {manip(ManipType::DragXY, {100, 100, -1, 1, 1, -1}, {}, {"sim/x", "sim/y"})};
    Control c;
    ControlPart p;
    p.object = 0;
    p.manip = 0;
    p.type = ManipType::DragXY;
    p.kind = part_kind(ManipType::DragXY);
    c.parts = {p};
    assign_roles(c, ConcentricPrimary::Outer);
    const auto x = plan_input(c, model, Channel::Primary, Input::Cw, ConcentricPrimary::Outer, -1, value(0));
    REQUIRE(x.size() == 1);
    CHECK(x[0].dataref.name == "sim/x");
    CHECK(x[0].value == doctest::Approx(0.1)); // 5 % of -1..1
    const auto y = plan_input(c, model, Channel::Secondary, Input::Ccw, ConcentricPrimary::Outer, -1, value(0));
    REQUIRE(y.size() == 1);
    CHECK(y[0].dataref.name == "sim/y");
    CHECK(y[0].value == doctest::Approx(-0.1));

    Settings s;
    std::vector<std::string> w;
    REQUIRE(parse_settings(R"({ "detent_steps": false })", s, w));
    CHECK_FALSE(s.detent_steps);
    Profile pr;
    REQUIRE(parse_profile(R"({ "controls": [ { "label": "Flaps handle", "detent_steps": false } ] })", pr, w));
    CHECK(w.empty());
    REQUIRE(pr.entries.size() == 1);
    CHECK(pr.entries[0].config.detent_steps == false);
}

TEST_CASE("held turns: switches and HOLD_MANIP parts hold their command, knobs don't") {
    AircraftModel model;
    model.objects.resize(1);
    Manipulator sw = manip(ManipType::CommandSwitchUpDown, {}, {"gpu_up", "gpu_dn"});
    Manipulator knob = manip(ManipType::CommandSwitchLeftRight, {}, {"khz_up", "khz_dn"});
    knob.cursor = "rotate_medium";
    Manipulator key = manip(ManipType::CommandKnob, {}, {"ign_up", "ign_dn"});
    model.objects[0].obj.manips = {sw, knob, key};
    auto control = [&](int mi, bool hold = false) {
        const Manipulator& m = model.objects[0].obj.manips[static_cast<std::size_t>(mi)];
        ControlPart p;
        p.object = 0;
        p.manip = mi;
        p.type = m.type;
        p.kind = part_kind(m.type, m.cursor);
        p.vr_hold = hold;
        Control c;
        c.parts = {p};
        assign_roles(c, ConcentricPrimary::Outer);
        return c;
    };
    auto held = [&](const Control& c, Input in) {
        return held_turn_command(c, model, Channel::Primary, in, ConcentricPrimary::Outer, -1);
    };
    Control gpu = control(0);
    CHECK(held(gpu, Input::Cw) == "gpu_up");
    CHECK(held(gpu, Input::Ccw) == "gpu_dn");
    CHECK(held(gpu, Input::PushBegin).empty());
    gpu.config.invert = true;
    CHECK(held(gpu, Input::Cw) == "gpu_dn");
    gpu.config = {};
    gpu.config.inputs[static_cast<std::size_t>(InputSlot::Cw)].kind = InputBinding::Kind::None;
    CHECK(held(gpu, Input::Cw).empty()); // the profile decides

    CHECK(held(control(1), Input::Cw).empty());       // rotate cursor: a knob, normal clicks
    CHECK(held(control(2), Input::Cw).empty());       // command_knob without HOLD_MANIP
    CHECK(held(control(2, true), Input::Cw) == "ign_up"); // HOLD_MANIP (C172 magneto key)
}

TEST_CASE("Zibo 737: MCP heading/bank and spring switches" *
          doctest::skip(!std::filesystem::exists(VRKNOB_XP12_FILES_DIR "/B737-800X/b738.acf"))) {
    AircraftModel model;
    REQUIRE_FALSE(load_aircraft(VRKNOB_XP12_FILES_DIR "/B737-800X/b738.acf", model));
    const Settings s;
    const Cockpit cp = build_cockpit(model, zero_value, s);
    auto find = [&](std::string_view label) -> const Control* {
        for (const auto& c : cp.controls)
            if (c.label == label) return &c;
        return nullptr;
    };
    const Control* mcp = find("Bank Angle");
    REQUIRE(mcp);
    REQUIRE(mcp->secondary >= 0);
    CHECK(mcp->parts[static_cast<std::size_t>(mcp->primary)].label == "Bank Angle");
    CHECK(mcp->parts[static_cast<std::size_t>(mcp->secondary)].label == "AP Heading");
    const Control* gpu = find("Ground Power");
    REQUIRE(gpu);
    CHECK(held_turn_command(*gpu, model, Channel::Primary, Input::Ccw, s.concentric_primary, -1) ==
          "laminar/B738/toggle_switch/gpu_dn");
    const Control* test = find("Extinguisher Circuit Test");
    REQUIRE(test);
    CHECK(held_turn_command(*test, model, Channel::Primary, Input::Ccw, s.concentric_primary, -1) ==
          "laminar/B738/toggle_switch/exting_test_lft");
    auto buttons = [&](const Control& c) { return button_map(c, model); };
    CHECK(buttons(*gpu)[0].command == "laminar/B738/toggle_switch/gpu_up");
    CHECK(buttons(*gpu)[1].command == "laminar/B738/toggle_switch/gpu_dn");
    CHECK(buttons(*test)[2].command == "laminar/B738/toggle_switch/exting_test_lft");
    CHECK(buttons(*test)[3].command == "laminar/B738/toggle_switch/exting_test_rgt");
    const Control* apu = find("APU Starter");
    REQUIRE(apu);
    CHECK(buttons(*apu)[1].command == "laminar/B738/spring_toggle_switch/APU_start_pos_dn");
    const Control* com = find("Mhz Knob L Comm");
    REQUIRE(com);
    CHECK(held_turn_command(*com, model, Channel::Primary, Input::Cw, s.concentric_primary, -1).empty());
}

TEST_CASE("buttons: mapping from the model and profile overrides") {
    AircraftModel model;
    model.objects.resize(1);
    Manipulator updown = manip(ManipType::CommandSwitchUpDown, {}, {"a/gpu_up", "a/gpu_dn"});
    Manipulator leftright = manip(ManipType::CommandSwitchLeftRight, {}, {"a/test_rgt", "a/test_lft"});
    Manipulator unclear = manip(ManipType::CommandSwitchLeftRight, {}, {"a/door_open", "a/door_close"});
    Manipulator fcu_push = manip(ManipType::Command, {}, {"airbus/fcu/hdg_push"});
    Manipulator fcu_pull = manip(ManipType::Command, {}, {"airbus/fcu/hdg_pull"});
    Manipulator knob = manip(ManipType::CommandKnob, {}, {"airbus/fcu/hdg_up", "airbus/fcu/hdg_dn"});
    Manipulator toggle = manip(ManipType::Toggle, {1, 0}, {}, {"sim/adf_power"});
    model.objects[0].obj.manips = {updown, leftright, unclear, fcu_pull, fcu_push, knob, toggle};
    auto control = [&](std::vector<int> mis) {
        Control c;
        for (int mi : mis) {
            const Manipulator& m = model.objects[0].obj.manips[static_cast<std::size_t>(mi)];
            ControlPart p;
            p.object = 0;
            p.manip = mi;
            p.type = m.type;
            p.kind = part_kind(m.type, m.cursor);
            c.parts.push_back(p);
        }
        assign_roles(c, ConcentricPrimary::Outer);
        return c;
    };
    auto cmd = [&](const Control& c, Button b) { return button_map(c, model)[static_cast<std::size_t>(b)].command; };

    const Control gpu = control({0});
    CHECK(cmd(gpu, Button::Push) == "a/gpu_up");
    CHECK(cmd(gpu, Button::Pull) == "a/gpu_dn");
    const auto press = plan_button(gpu, model, Button::Pull, true, value(0));
    REQUIRE(press.size() == 1);
    CHECK(press[0].kind == Action::Kind::CommandBegin);
    CHECK(plan_button(gpu, model, Button::Pull, false, value(0))[0].kind == Action::Kind::CommandEnd);

    const Control test = control({1});
    CHECK(cmd(test, Button::Left) == "a/test_lft");
    CHECK(cmd(test, Button::Right) == "a/test_rgt");
    CHECK(button_map(test, model)[0].part == -1); // nothing on push / pull

    const Control door = control({2}); // no left/right in the names: in order 1, 2
    CHECK(cmd(door, Button::Push) == "a/door_open");
    CHECK(cmd(door, Button::Pull) == "a/door_close");

    const Control fcu = control({5, 3, 4}); // Airbus-style knob with push and pull
    CHECK(cmd(fcu, Button::Push) == "airbus/fcu/hdg_push");
    CHECK(cmd(fcu, Button::Pull) == "airbus/fcu/hdg_pull");
    CHECK(button_map(fcu, model)[2].part == -1); // the knob itself is a turn control

    const Control adf = control({6});
    CHECK(button_map(adf, model)[0].manip);
    CHECK(plan_button(adf, model, Button::Push, true, value(1))[0].value == 0); // toggle flips

    Control over = gpu;
    over.config.inputs[static_cast<std::size_t>(InputSlot::PushRight)].kind = InputBinding::Kind::Command;
    over.config.inputs[static_cast<std::size_t>(InputSlot::PushRight)].command = "x/custom";
    CHECK(plan_button(over, model, Button::Right, true, value(0))[0].command == "x/custom");
    over.config.inputs[static_cast<std::size_t>(InputSlot::Push)].kind = InputBinding::Kind::None;
    CHECK(plan_button(over, model, Button::Push, true, value(0)).empty());

    Profile pr;
    std::vector<std::string> w;
    REQUIRE(parse_profile(R"({ "controls": [ { "label": "x", "pull": { "command": "c/p" }, "push_left": "none" } ] })", pr, w));
    CHECK(w.empty());
    CHECK(pr.entries[0].config.inputs[static_cast<std::size_t>(InputSlot::Pull)].command == "c/p");
    CHECK(pr.entries[0].config.inputs[static_cast<std::size_t>(InputSlot::PushLeft)].kind == InputBinding::Kind::None);
}

TEST_CASE("buttons on real aircraft" * doctest::skip(!std::filesystem::exists(kC172))) {
    AircraftModel model;
    REQUIRE_FALSE(load_aircraft(kC172, model));
    const Cockpit cp = build_cockpit(model, zero_value, Settings{});
    auto map_of = [&](std::string_view label) {
        for (const auto& c : cp.controls)
            if (c.label == label) return button_map(c, model);
        FAIL("no control " << label);
        return std::array<ButtonAction, 4>{};
    };
    const auto bat = map_of("Battery - Give power to the systems");
    CHECK(bat[0].command == "sim/electrical/battery_1_on");
    CHECK(bat[1].command == "sim/electrical/battery_1_off");
    CHECK(map_of("Baro pressure adjust")[0].command == "sim/instruments/barometer_2992");
    CHECK(map_of("MAGNETOS KEY / STARTER")[0].command == "laminar/c172/ignition_up"); // HOLD_MANIP
    CHECK(map_of("Heading bug (autopilot)")[0].part == -1);                           // a knob: no button
}
