// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop

#include "vrknob/obj8.h"
#include "vrknob/paths.h"

#include <doctest/doctest.h>

#include <string>

using namespace vrknob;

namespace {

Obj8 load_fixture() {
    auto text = read_text_file(VRKNOB_FIXTURES_DIR "/mini.obj");
    REQUIRE(text);
    Obj8 obj;
    auto err = parse_obj8(*text, obj);
    REQUIRE_MESSAGE(!err, (err ? err->message + " @" + std::to_string(err->line) : ""));
    return obj;
}

} // namespace

TEST_CASE("DataRef parsing") {
    CHECK(DataRef::parse("sim/a/b").name == "sim/a/b");
    CHECK(DataRef::parse("sim/a/b").index == -1);
    const DataRef idx = DataRef::parse("sim/a/b[22]");
    CHECK(idx.name == "sim/a/b");
    CHECK(idx.index == 22);
    const DataRef cmd = DataRef::parse("CMND=sim/x/y");
    CHECK(cmd.is_command);
    CHECK(cmd.name == "sim/x/y");
    CHECK(cmd.to_string() == "CMND=sim/x/y");
    CHECK(DataRef::parse("none").empty());
    CHECK(DataRef::parse("no_ref").empty());
}

TEST_CASE("OBJ8 fixture: geometry and batches") {
    const Obj8 obj = load_fixture();
    CHECK(obj.vertices.size() == 8);
    CHECK(obj.indices.size() == 12);
    CHECK(obj.batches.size() == 9);
    CHECK(obj.batches[0].manip == -1);
    CHECK(obj.batches[0].chain == 0);
}

TEST_CASE("OBJ8 fixture: manipulators") {
    const Obj8 obj = load_fixture();
    // knob, axis_knob, noop, command, toggle, lod0, lod1 (none/wheel are not definitions)
    REQUIRE(obj.manips.size() == 7);
    CHECK(obj.manip_lines == 9);

    const Manipulator& knob = obj.manips[0];
    CHECK(knob.type == ManipType::CommandKnob);
    CHECK(knob.cursor == "rotate_medium");
    REQUIRE(knob.commands.size() == 2);
    CHECK(knob.commands[0] == "sim/autopilot/heading_up");
    CHECK(knob.commands[1] == "sim/autopilot/heading_down");
    CHECK(knob.tooltip == "Heading bug (autopilot)");
    CHECK(knob.interactive());

    const Manipulator& axis = obj.manips[1];
    CHECK(axis.type == ManipType::AxisKnob);
    REQUIRE(axis.params.size() == 4);
    CHECK(axis.params[2] == doctest::Approx(0.1));
    CHECK(axis.datarefs.at(0).name == "sim/test/volume");
    REQUIRE(axis.wheel_delta);
    CHECK(*axis.wheel_delta == doctest::Approx(0.05));

    const Manipulator& noop = obj.manips[2];
    CHECK(noop.type == ManipType::Noop);
    CHECK_FALSE(noop.interactive());
    CHECK(noop.datarefs.at(0).name == "sim/test/gauge");

    const Manipulator& cmd = obj.manips[3];
    CHECK(cmd.type == ManipType::Command);
    CHECK(cmd.tooltip.empty());
    CHECK(cmd.label() == "sim/test/no_tooltip");

    const Manipulator& toggle = obj.manips[4];
    CHECK(toggle.type == ManipType::Toggle);
    CHECK(toggle.datarefs.at(0).index == 3);
    CHECK(toggle.tooltip == "Toggle with\ttabs   inside");

    // ATTR_manip_none ends the noop: the batch after it has no manipulator.
    CHECK(obj.batches[4].manip == -1);
}

TEST_CASE("OBJ8 fixture: malformed number is read leniently with a warning") {
    const Obj8 obj = load_fixture();
    bool found = false;
    for (const auto& w : obj.warnings)
        if (w.find("-2.5.000000") != std::string::npos) found = true;
    CHECK(found);
}

TEST_CASE("OBJ8 fixture: LODs") {
    const Obj8 obj = load_fixture();
    CHECK(obj.batches[7].lod == 0);
    CHECK(obj.batches[8].lod == 1);
    const auto geo = build_manip_geometry(obj, zero_value);
    CHECK(geo[5].triangles.size() == 1); // lod0 manip
    CHECK(geo[6].triangles.empty());     // lod1 manip ignored
}

TEST_CASE("OBJ8 fixture: animation chains") {
    const Obj8 obj = load_fixture();

    // Knob batch: static translate by +1 x.
    const ChainPose knob = evaluate_chain(obj, obj.batches[1].chain, zero_value);
    CHECK(knob.visible);
    CHECK(knob.transform.transform_point({0, 0, 0}).x == doctest::Approx(1));

    // Nested batch: translate, then rotate 0..90 deg about z driven by sim/test/rot[2].
    const int nested = obj.batches[2].chain;
    CHECK(obj.chains[static_cast<std::size_t>(nested)].size() == 3);
    auto values = [](const DataRef& d) {
        if (d.name == "sim/test/rot" && d.index == 2) return 1.0;
        return 0.0;
    };
    const Vec3 p = evaluate_chain(obj, nested, values).transform.transform_point({1, 0, 0});
    CHECK(p.x == doctest::Approx(1)); // rotated (1,0,0) -> (0,1,0), then +1 x
    CHECK(p.y == doctest::Approx(1));

    // ANIM_hide 1 1 on a command's pressed state.
    auto pressed = [](const DataRef& d) { return d.is_command ? 1.0 : 0.0; };
    CHECK_FALSE(evaluate_chain(obj, nested, pressed).visible);

    // Keyframed lever: value 1.5 is halfway between keys 1 (0,0,-0.5) and 2 (0,1,-0.5).
    auto lever = [](const DataRef& d) { return d.name == "sim/test/lever" ? 1.5 : 0.0; };
    const Vec3 l = evaluate_chain(obj, obj.batches[3].chain, lever).transform.transform_point({});
    CHECK(l.y == doctest::Approx(0.5));
    CHECK(l.z == doctest::Approx(-0.5));
}

TEST_CASE("keyframe interpolation clamps and handles descending keys") {
    const std::vector<double> keys{0, 1, 2};
    const std::vector<double> vals{0, 10, 30};
    CHECK(interpolate(keys, vals, -5) == doctest::Approx(0));
    CHECK(interpolate(keys, vals, 1.5) == doctest::Approx(20));
    CHECK(interpolate(keys, vals, 9) == doctest::Approx(30));
    const std::vector<double> desc{2, 0};
    const std::vector<double> dv{100, 0};
    CHECK(interpolate(desc, dv, 1) == doctest::Approx(50));
}

TEST_CASE("parse errors are reported with line numbers") {
    Obj8 obj;
    auto err = parse_obj8("A\n800\nOBJ\nTRIS 0 3\n", obj);
    REQUIRE(err);
    CHECK(err->message.find("TRIS") != std::string::npos);

    err = parse_obj8("A\n700\nOBJ\n", obj);
    REQUIRE(err);
    CHECK(err->line == 2);
}
