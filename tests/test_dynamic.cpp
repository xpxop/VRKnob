// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop
// M2c: moving / hideable controls and highlights that copy the aircraft's animations.

#include "vrknob/cockpit.h"
#include "vrknob/obj_writer.h"
#include "vrknob/resolver.h"

#include <doctest/doctest.h>

#include <filesystem>
#include <map>

using namespace vrknob;

namespace {

// Two 2 cm buttons facing +z: "Lever" moves up 10 cm with sim/test/lever 0..1; "Hideable" is
// hidden while sim/test/hide is 1.
constexpr const char* kObj = R"(A
800
OBJ

POINT_COUNTS 8 0 0 12
VT -0.01 -0.01 0  0 0 1  0 0
VT  0.01 -0.01 0  0 0 1  0 0
VT  0.01  0.01 0  0 0 1  0 0
VT -0.01  0.01 0  0 0 1  0 0
VT  0.19 -0.01 0  0 0 1  0 0
VT  0.21 -0.01 0  0 0 1  0 0
VT  0.21  0.01 0  0 0 1  0 0
VT  0.19  0.01 0  0 0 1  0 0
IDX10 0 1 2 0 2 3 4 5 6 4
IDX 6
IDX 7
ANIM_begin
ANIM_trans 0 0 0  0 0.1 0  0 1 sim/test/lever
ATTR_manip_command button sim/test/press Lever
TRIS 0 6
ANIM_end
ANIM_begin
ANIM_hide 0.5 1.5 sim/test/hide
ATTR_manip_command button sim/test/press2 Hideable
TRIS 6 6
ANIM_end
ATTR_manip_none
)";

AircraftModel model_from(const char* text) {
    AircraftModel m;
    m.objects.resize(1);
    m.objects[0].attachment.file = "test.obj";
    REQUIRE_FALSE(parse_obj8(text, m.objects[0].obj));
    return m;
}

ValueFn values(std::map<std::string, double> v) {
    return [v](const DataRef& d) {
        const auto it = v.find(d.to_string());
        return it == v.end() ? 0.0 : it->second;
    };
}

int find(const Cockpit& cp, const std::string& label) {
    for (std::size_t i = 0; i < cp.controls.size(); ++i)
        if (cp.controls[i].label == label) return static_cast<int>(i);
    return -1;
}

} // namespace

TEST_CASE("dynamic controls follow their datarefs") {
    const AircraftModel model = model_from(kObj);
    Settings s;
    s.scene_radius_m = 100;
    Cockpit cp = build_cockpit(model, values({}), s);
    REQUIRE(cp.controls.size() == 2);
    CHECK(cp.dynamic_parts.size() == 2);
    CHECK(cp.hotspots.size() == 0); // everything here is dynamic
    REQUIRE(cp.dynamic_refs.size() == 2);
    const int lever = find(cp, "Lever"), hideable = find(cp, "Hideable");
    REQUIRE(lever >= 0);
    REQUIRE(hideable >= 0);

    TargetResolver r(cp, s);
    auto look = [&](Vec3 at) {
        r.reset();
        return r.resolve({{at.x, at.y, 1.0}, {0, 0, -1}}).control;
    };
    CHECK(look({0, 0, 0}) == lever);
    CHECK(look({0.2, 0, 0}) == hideable);

    // Move the lever to 1 (up 10 cm) and hide the other button.
    std::vector<double> v(cp.dynamic_refs.size());
    std::fill(v.begin(), v.end(), 1.0); // lever = 1, hide = 1
    CHECK(update_dynamic(cp, model, v));
    CHECK_FALSE(update_dynamic(cp, model, v)); // nothing changed the second time
    CHECK(look({0, 0, 0}) != lever);
    CHECK(look({0, 0.1, 0}) == lever);
    CHECK(cp.controls[static_cast<std::size_t>(lever)].bounds.center.y == doctest::Approx(0.1));
    CHECK_FALSE(cp.controls[static_cast<std::size_t>(hideable)].visible);
    CHECK(look({0.2, 0, 0}) == -1); // hidden: neither a direct hit nor a cone pick

    // Back to rest.
    std::fill(v.begin(), v.end(), 0.0);
    CHECK(update_dynamic(cp, model, v));
    CHECK(look({0, 0, 0}) == lever);
    CHECK(look({0.2, 0, 0}) == hideable);
}

TEST_CASE("a hidden-at-load control appears when its dataref changes") {
    const AircraftModel model = model_from(kObj);
    Settings s;
    Cockpit cp = build_cockpit(model, values({{"sim/test/hide", 1.0}}), s);
    const int hideable = find(cp, "Hideable");
    REQUIRE(hideable >= 0);
    CHECK_FALSE(cp.controls[static_cast<std::size_t>(hideable)].visible);
    std::vector<double> v(cp.dynamic_refs.size(), 0.0);
    CHECK(update_dynamic(cp, model, v));
    CHECK(cp.controls[static_cast<std::size_t>(hideable)].visible);
}

TEST_CASE("animated highlight objects pose exactly like the original") {
    const AircraftModel model = model_from(kObj);
    Cockpit cp = build_cockpit(model, values({}), Settings{});
    const int lever = find(cp, "Lever");
    const auto groups = highlight_groups(cp, model, static_cast<std::size_t>(lever), 1.0, 0.0); // no inflation
    REQUIRE(groups.size() == 1);
    const std::string text = make_obj8_animated(groups, {UV{0.1, 0.1}, UV{0.9, 0.9}}, "palette.png",
                                                "vrknob/overlay/variant", ObjStyle{kGlassHeader, {}, 0});
    CHECK(text.find("TEXTURE palette.png\nBLEND_GLASS\nGLOBAL_specular 0\nPOINT_COUNTS") != std::string::npos);
    Obj8 out;
    auto err = parse_obj8(text, out);
    REQUIRE_MESSAGE(!err, (err ? err->message : ""));
    REQUIRE(out.batches.size() == 2); // two colour variants

    for (double lever_value : {0.0, 0.5, 1.0}) {
        const ValueFn v = [&](const DataRef& d) {
            if (d.name == "vrknob/overlay/variant") return 0.0;
            return d.name == "sim/test/lever" ? lever_value : 0.0;
        };
        const auto geo = build_manip_geometry(model.objects[0].obj, v); // original
        const ChainPose hp = evaluate_chain(out, out.batches[0].chain, v);
        CHECK(hp.visible);
        const Vec3 p = hp.transform.transform_point(out.vertices[0]);
        const auto& orig = geo[0].triangles.front().a;
        CHECK(p.x == doctest::Approx(orig.x));
        CHECK(p.y == doctest::Approx(orig.y));
        CHECK(p.z == doctest::Approx(orig.z));
        CHECK_FALSE(evaluate_chain(out, out.batches[1].chain, v).visible); // locked colour hidden
    }
}

TEST_CASE("ANIM op text round-trips through the parser") {
    AnimOp rot;
    rot.kind = AnimKind::Rotate;
    rot.axis = {0, 0, 1};
    rot.key_values = {0, 0.5, 1};
    rot.key_angles = {0, 30, 90};
    rot.dataref = DataRef::parse("sim/test/r[3]");
    AnimOp tr;
    tr.kind = AnimKind::Translate;
    tr.key_values = {0, 1};
    tr.key_offsets = {{0, 0, 0}, {0, 0, -0.06}};
    tr.dataref = DataRef::parse("CMND=sim/test/cmd");
    AnimOp hide;
    hide.kind = AnimKind::Show;
    hide.range_lo = 1;
    hide.range_hi = 2;
    hide.dataref = DataRef::parse("sim/test/h");
    const std::string text = "A\n800\nOBJ\nPOINT_COUNTS 3 0 0 3\nVT 0 0 0 0 0 1 0 0\nVT 1 0 0 0 0 1 0 0\n"
                             "VT 0 1 0 0 0 1 0 0\nIDX 0\nIDX 1\nIDX 2\nANIM_begin\n" +
                             anim_op_text(rot) + anim_op_text(tr) + anim_op_text(hide) + "TRIS 0 3\nANIM_end\n";
    Obj8 o;
    auto err = parse_obj8(text, o);
    REQUIRE_MESSAGE(!err, (err ? err->message : ""));
    REQUIRE(o.anims.size() == 3);
    CHECK(o.anims[0].key_angles == std::vector<double>{0, 30, 90});
    CHECK(o.anims[0].dataref.index == 3);
    CHECK(o.anims[1].dataref.is_command);
    CHECK(o.anims[1].key_offsets[1].z == doctest::Approx(-0.06));
    CHECK(o.anims[2].kind == AnimKind::Show);
}

TEST_CASE("C172: the throttle hotspot follows the throttle" *
          doctest::skip(!std::filesystem::exists(VRKNOB_XP12_FILES_DIR "/Cessna 172 SP/Cessna_172SP.acf"))) {
    AircraftModel model;
    REQUIRE_FALSE(load_aircraft(VRKNOB_XP12_FILES_DIR "/Cessna 172 SP/Cessna_172SP.acf", model));
    const Settings s;
    Cockpit cp = build_cockpit(model, zero_value, s);
    const int throttle = find(cp, "Throttle");
    REQUIRE(throttle >= 0);
    const Vec3 rest = cp.controls[static_cast<std::size_t>(throttle)].bounds.center;
    std::vector<double> v = cp.dynamic_values;
    for (std::size_t i = 0; i < v.size(); ++i)
        if (cp.dynamic_refs[i].to_string() == "sim/cockpit2/engine/actuators/throttle_ratio[0]") v[i] = 1.0;
    REQUIRE(update_dynamic(cp, model, v));
    const Vec3 full = cp.controls[static_cast<std::size_t>(throttle)].bounds.center;
    MESSAGE("throttle hotspot moved " << length(full - rest) * 100 << " cm");
    CHECK(length(full - rest) > 0.03);

    TargetResolver r(cp, s);
    const auto g = r.resolve({cp.pilot_eye, normalize(full - cp.pilot_eye)});
    CHECK(g.control == throttle);
}

TEST_CASE("obj writer: numbers in animation lines never use exponent notation") {
    AnimOp t;
    t.kind = AnimKind::Translate;
    t.key_values = {0, 0};
    t.key_offsets = {Vec3{-0.0008, 0.8777, 2.2757}, Vec3{-0.0008, 0.8777, 2.2757}};
    CHECK(anim_op_text(t) == "ANIM_trans -0.0008 0.8777 2.2757 -0.0008 0.8777 2.2757 0 0 none\n");
    AnimOp r;
    r.kind = AnimKind::Rotate;
    r.axis = {1e-7, 0.909965, -0.414684};
    r.key_values = {0, 1, 2};
    r.key_angles = {0, 45, 1e-5};
    const std::string text = anim_op_text(r);
    CHECK(text.find("e-") == std::string::npos);
    CHECK(text.find("ANIM_rotate_begin 0 0.909965 -0.414684 none\n") == 0); // 1e-7 rounds to 0
    CHECK(text.find("ANIM_rotate_key 2 0.00001\n") != std::string::npos);
}

TEST_CASE("Zibo 737: highlight objects of all controls are free of exponent notation (right wiper)" *
          doctest::skip(!std::filesystem::exists(VRKNOB_XP12_FILES_DIR "/B737-800X/b738_4k.acf"))) {
    AircraftModel model;
    REQUIRE_FALSE(load_aircraft(VRKNOB_XP12_FILES_DIR "/B737-800X/b738_4k.acf", model));
    const Settings s;
    const Cockpit cp = build_cockpit(model, zero_value, s);
    int checked = 0;
    for (std::size_t c = 0; c < cp.controls.size(); ++c) {
        for (const auto& g : highlight_groups(cp, model, c, 1.1, 0.002)) {
            for (const auto& op : g.chain) {
                const std::string line = anim_op_text(op);
                // Numbers end at the dataref; check the part before it.
                const std::string ref = op.dataref.empty() ? "none" : op.dataref.to_string();
                const std::string head = line.substr(0, line.rfind(ref));
                bool bad = false;
                for (std::size_t i = 1; i + 1 < head.size(); ++i)
                    if ((head[i] == 'e' || head[i] == 'E') && std::isdigit(static_cast<unsigned char>(head[i - 1])))
                        bad = true;
                CHECK_MESSAGE(!bad, cp.controls[c].label << ": " << line);
                ++checked;
            }
        }
    }
    CHECK(checked > 1000);
}

TEST_CASE("scene visibility changes and profile dataref_values (C172)" *
          doctest::skip(!std::filesystem::exists(VRKNOB_XP12_FILES_DIR "/Cessna 172 SP/Cessna_172SP.acf"))) {
    AircraftModel model;
    REQUIRE_FALSE(load_aircraft(VRKNOB_XP12_FILES_DIR "/Cessna 172 SP/Cessna_172SP.acf", model));
    const Settings s;
    const Cockpit cp = build_cockpit(model, zero_value, s);
    REQUIRE_FALSE(cp.scene_chains.empty());
    CHECK(scene_visibility_changes(cp, model, zero_value) == 0);
    // The outside view hides cockpit geometry: a large change.
    const ValueFn external = [](const DataRef& d) { return d.name == "sim/graphics/view/view_is_external" ? 1.0 : 0.0; };
    CHECK(scene_visibility_changes(cp, model, external) > 1000);

    // A profile can fix that dataref: the sim's value no longer matters.
    Profile p;
    std::vector<std::string> w;
    REQUIRE(parse_profile(R"({"dataref_values": {"sim/graphics/view/view_is_external": 0, "bad": "x"}})", p, w));
    CHECK(w.size() == 1);
    const Cockpit fixed = build_cockpit(model, external, s, &p);
    CHECK(fixed.scene.size() == cp.scene.size());
    CHECK(scene_visibility_changes(fixed, model, external) == 0);

    // Fixed values also win for the moving parts.
    REQUIRE_FALSE(cp.dynamic_refs.empty());
    const std::string ref = cp.dynamic_refs[0].to_string();
    Profile q;
    q.dataref_values[ref] = 0.5;
    Cockpit dyn = build_cockpit(model, zero_value, s, &q);
    REQUIRE(dyn.dynamic_overrides.size() == 1);
    std::vector<double> sim(dyn.dynamic_refs.size(), 0.0);
    sim[dyn.dynamic_overrides[0].first] = 7.0;
    update_dynamic(dyn, model, sim);
    CHECK(dyn.dynamic_values[dyn.dynamic_overrides[0].first] == 0.5);
}

TEST_CASE("profile static_datarefs: moving geometry joins the scene, a change triggers the refresh (C172)" *
          doctest::skip(!std::filesystem::exists(VRKNOB_XP12_FILES_DIR "/Cessna 172 SP/Cessna_172SP.acf"))) {
    AircraftModel model;
    REQUIRE_FALSE(load_aircraft(VRKNOB_XP12_FILES_DIR "/Cessna 172 SP/Cessna_172SP.acf", model));
    const Settings s;
    const Cockpit plain = build_cockpit(model, zero_value, s);
    std::vector<std::string> w;
    Profile bad;
    REQUIRE(parse_profile(R"({"static_datarefs": [3, "a/b"]})", bad, w));
    CHECK(w.size() == 1);
    CHECK(bad.static_datarefs == std::vector<std::string>{"a/b"});
    // A dataref that alone moves some geometry (e.g. a needle): with it static, that geometry joins.
    bool found = false;
    for (const auto& [name, tris] : plain.moving_tris) {
        Profile p;
        p.static_datarefs = {name};
        const Cockpit cp = build_cockpit(model, zero_value, s, &p);
        if (cp.static_ref_tris[0] == 0) continue; // its geometry also moves with other datarefs
        found = true;
        CAPTURE(name);
        CHECK(cp.scene.size() > plain.scene.size());
        CHECK_FALSE(cp.moving_tris.contains(name));
        CHECK(scene_visibility_changes(cp, model, zero_value) == 0);
        const ValueFn moved = [&](const DataRef& d) { return d.to_string() == name ? 0.5 : 0.0; };
        CHECK(scene_visibility_changes(cp, model, moved) == cp.static_ref_tris[0]);
        break;
    }
    CHECK(found);
}
