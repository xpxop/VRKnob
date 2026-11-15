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
