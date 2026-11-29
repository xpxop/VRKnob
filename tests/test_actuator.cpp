// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop

#include "vrknob/actuator.h"

#include <doctest/doctest.h>

#include <filesystem>
#include <map>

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

double set_value(const std::vector<Action>& a) {
    REQUIRE(a.size() == 1);
    REQUIRE(a[0].kind == Action::Kind::SetValue);
    return a[0].value;
}

} // namespace

TEST_CASE("actuator: command types") {
    const auto knob = manip(ManipType::CommandKnob, {}, {"sim/up", "sim/down"});
    CHECK(plan_actions(knob, Input::Cw, value(0)) == std::vector<Action>{{Action::Kind::CommandOnce, "sim/up", {}, 0}});
    CHECK(plan_actions(knob, Input::Ccw, value(0))[0].command == "sim/down");
    CHECK(plan_actions(knob, Input::PushBegin, value(0)).empty());

    const auto button = manip(ManipType::Command, {}, {"sim/press"});
    CHECK(plan_actions(button, Input::PushBegin, value(0))[0].kind == Action::Kind::CommandBegin);
    CHECK(plan_actions(button, Input::PushEnd, value(0))[0].kind == Action::Kind::CommandEnd);
    CHECK(plan_actions(button, Input::Cw, value(0)).empty());

    const auto knob2 = manip(ManipType::CommandKnob2, {}, {"sim/one"});
    CHECK(plan_actions(knob2, Input::Ccw, value(0))[0].kind == Action::Kind::CommandOnce);
}

TEST_CASE("actuator: dataref types") {
    const auto axis = manip(ManipType::AxisKnob, {0, 1, 0.1, 0.5}, {}, {"sim/vol[2]"});
    CHECK(set_value(plan_actions(axis, Input::Cw, value(0.5))) == doctest::Approx(0.6));
    CHECK(set_value(plan_actions(axis, Input::Ccw, value(0.05))) == doctest::Approx(0.0)); // clamped
    CHECK(plan_actions(axis, Input::Cw, value(0))[0].dataref.index == 2);

    auto drag = manip(ManipType::DragAxis, {0, 0, -0.06, 0, 1}, {}, {"sim/throttle"});
    CHECK(set_value(plan_actions(drag, Input::Cw, value(0.5))) == doctest::Approx(0.55)); // 5 %
    drag.wheel_delta = 0.01;
    CHECK(set_value(plan_actions(drag, Input::Ccw, value(0.5))) == doctest::Approx(0.49));

    const auto rot = manip(ManipType::DragRotate, {0, 0, 0, 1, 0, 0, -1440, 1440, 0, -1, 1, 0, 0}, {},
                           {"sim/trim", "none"});
    CHECK(set_value(plan_actions(rot, Input::Cw, value(0.99))) == doctest::Approx(1.0));

    const auto wrap = manip(ManipType::Wrap, {1, 0, -1, 2}, {}, {"laminar/knob"});
    CHECK(set_value(plan_actions(wrap, Input::Cw, value(1))) == doctest::Approx(2));
    CHECK(set_value(plan_actions(wrap, Input::Cw, value(2))) == doctest::Approx(0));  // 3 wraps
    CHECK(set_value(plan_actions(wrap, Input::Ccw, value(0))) == doctest::Approx(-1));

    const auto toggle = manip(ManipType::Toggle, {1, 0}, {}, {"sim/adf"});
    CHECK(set_value(plan_actions(toggle, Input::PushBegin, value(1))) == 0);
    CHECK(set_value(plan_actions(toggle, Input::PushBegin, value(0))) == 1);
    CHECK(set_value(plan_actions(toggle, Input::Cw, value(0))) == 1);
    CHECK(set_value(plan_actions(toggle, Input::Ccw, value(1))) == 0);
    CHECK(plan_actions(toggle, Input::PushEnd, value(1)).empty());

    const auto push = manip(ManipType::Push, {1, 0}, {}, {"sim/btn"});
    CHECK(set_value(plan_actions(push, Input::PushBegin, value(0))) == 1);
    CHECK(set_value(plan_actions(push, Input::PushEnd, value(1))) == 0);

    CHECK(plan_actions(manip(ManipType::DragXY, {}), Input::Cw, value(0)).empty()); // no datarefs
}

TEST_CASE("select_part: primary/secondary/push and gazed concentric knobs") {
    Control c;
    auto part = [](PartKind k, double r) {
        ControlPart p;
        p.kind = k;
        p.bounds.radius = r;
        return p;
    };
    c.parts = {part(PartKind::Push, 0.005), part(PartKind::Rotary, 0.021), part(PartKind::Rotary, 0.013)};
    assign_roles(c, ConcentricPrimary::Outer);
    CHECK(select_part(c, Channel::Primary, Input::Cw, ConcentricPrimary::Outer, -1) == 1);
    CHECK(select_part(c, Channel::Secondary, Input::Ccw, ConcentricPrimary::Outer, -1) == 2);
    CHECK(select_part(c, Channel::Primary, Input::PushBegin, ConcentricPrimary::Outer, -1) == 0);
    CHECK(select_part(c, Channel::Secondary, Input::PushBegin, ConcentricPrimary::Outer, -1) == -1);
    // Gazed: looking at the inner knob makes it primary.
    CHECK(select_part(c, Channel::Primary, Input::Cw, ConcentricPrimary::Gazed, 2) == 2);
    CHECK(select_part(c, Channel::Secondary, Input::Cw, ConcentricPrimary::Gazed, 2) == 1);
    CHECK(select_part(c, Channel::Primary, Input::Cw, ConcentricPrimary::Gazed, 0) == 1); // push hit

    Control sw;
    sw.parts = {part(PartKind::Switch, 0.02)};
    assign_roles(sw, ConcentricPrimary::Outer);
    CHECK(select_part(sw, Channel::Primary, Input::PushBegin, ConcentricPrimary::Outer, -1) == 0);
    CHECK(select_part(sw, Channel::Secondary, Input::Cw, ConcentricPrimary::Outer, -1) == -1);
}

TEST_CASE("C172: encoder input on MVP controls" *
          doctest::skip(!std::filesystem::exists(VRKNOB_XP12_FILES_DIR "/Cessna 172 SP/Cessna_172SP.acf"))) {
    AircraftModel model;
    REQUIRE_FALSE(load_aircraft(VRKNOB_XP12_FILES_DIR "/Cessna 172 SP/Cessna_172SP.acf", model));
    const Settings s;
    const Cockpit cp = build_cockpit(model, zero_value, s);
    auto find = [&](std::string_view label) -> const Control& {
        for (const auto& c : cp.controls)
            for (const auto& p : c.parts)
                if (p.label == label) return c;
        FAIL("control not found: " << label);
        return cp.controls.front();
    };
    auto act = [&](const Control& c, Channel ch, Input in) {
        const int p = select_part(c, ch, in, s.concentric_primary, -1);
        REQUIRE(p >= 0);
        const auto& part = c.parts[static_cast<std::size_t>(p)];
        return plan_actions(model.objects[static_cast<std::size_t>(part.object)]
                                .obj.manips[static_cast<std::size_t>(part.manip)],
                            in, zero_value);
    };
    CHECK(act(find("Heading bug (autopilot)"), Channel::Primary, Input::Cw)[0].command == "sim/autopilot/heading_up");
    CHECK(act(find("Baro pressure adjust"), Channel::Primary, Input::PushBegin)[0].kind == Action::Kind::CommandBegin);
    CHECK(act(find("Battery - Give power to the systems"), Channel::Primary, Input::Cw)[0].command ==
          "sim/electrical/battery_1_on");
    const Control& gps = find("sim/GPS/g430n1_chapter_up");
    CHECK(act(gps, Channel::Primary, Input::Cw)[0].command == "sim/GPS/g430n1_chapter_up");
    CHECK(act(gps, Channel::Secondary, Input::Cw)[0].command == "sim/GPS/g430n1_page_up");
    CHECK(act(gps, Channel::Primary, Input::PushBegin)[0].command == "sim/GPS/g430n1_cursor");
    const auto vol = act(find("COM volume"), Channel::Primary, Input::Cw);
    CHECK(vol[0].kind == Action::Kind::SetValue);
    CHECK(vol[0].value == doctest::Approx(0.1));
}
