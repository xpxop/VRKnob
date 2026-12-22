// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop

#include "layer_logic.h"
#include "vrknob/frames.h"
#include "vrknob/resolver.h"
#include "vrknob/xr_mapping.h"

#include <doctest/doctest.h>

#include <array>
#include <cmath>
#include <map>
#include <set>
#include <string>
#include <vector>

using namespace vrknob;
using namespace vrknob::xrlayer;

namespace {

void check_vec(const Vec3& a, const Vec3& b, double eps = 1e-9) {
    CHECK(a.x == doctest::Approx(b.x).epsilon(eps));
    CHECK(a.y == doctest::Approx(b.y).epsilon(eps));
    CHECK(a.z == doctest::Approx(b.z).epsilon(eps));
}

/// Quaternion for a rotation of `deg` about a unit axis.
XrBridgePose rotation(Vec3 axis, double deg, Vec3 pos = {}) {
    const double h = deg_to_rad(deg) / 2;
    return {static_cast<float>(pos.x), static_cast<float>(pos.y), static_cast<float>(pos.z),
            static_cast<float>(axis.x * std::sin(h)), static_cast<float>(axis.y * std::sin(h)),
            static_cast<float>(axis.z * std::sin(h)), static_cast<float>(std::cos(h))};
}

} // namespace

TEST_CASE("head_rotation: -z column is the gaze direction, roll turns the right axis") {
    for (double psi : {0.0, 30.0, -100.0})
        for (double the : {0.0, -25.0, 40.0}) {
            const Mat4 r = head_rotation(psi, the, 0);
            check_vec(r.transform_dir({0, 0, -1}), dir_from_heading_pitch(psi, the), 1e-12);
        }
    // Positive roll (right side down, like the aircraft's phi) tips the head's +x downwards.
    CHECK(head_rotation(0, 0, 30).transform_dir({1, 0, 0}).y < -0.49);
}

TEST_CASE("quat_to_mat: identity, 90 degrees about y, normalisation") {
    check_vec(quat_to_mat(0, 0, 0, 1).transform_dir({0, 0, -1}), {0, 0, -1});
    const double s = std::sqrt(0.5);
    // +90 deg about +y turns -z (forward) to -x (left), right-handed.
    check_vec(quat_to_mat(0, s, 0, s).transform_dir({0, 0, -1}), {-1, 0, 0}, 1e-12);
    check_vec(quat_to_mat(0, 2 * s, 0, 2 * s).transform_dir({0, 0, -1}), {-1, 0, 0}, 1e-12);
    check_vec(quat_to_mat(0, 0, 0, 0).transform_dir({1, 2, 3}), {1, 2, 3});
}

TEST_CASE("pointer_ray: a controller at the eye pointing straight ahead is the gaze ray") {
    const Vec3 head{-0.2, 0.4, 0.1}, cg{0, 0.5, -1.0};
    for (double psi : {0.0, 45.0, 350.0})
        for (double the : {-30.0, 0.0, 20.0}) {
            const Ray g = gaze_ray(head, psi, the, cg);
            const Ray p = pointer_ray(head, psi, the, 0, XrBridgePose{}, cg);
            check_vec(p.origin, g.origin);
            check_vec(p.dir, g.dir, 1e-12);
        }
}

TEST_CASE("pointer_ray: the hand offset and direction turn with the head") {
    const Vec3 cg{0, 0, 0};
    // Hand 0.3 m right, 0.4 m below and 0.2 m in front of the eyes, pointing 90 deg left (in view space).
    const XrBridgePose hand = rotation({0, 1, 0}, 90, {0.3, -0.4, -0.2});
    // Head straight ahead: offset and direction as given.
    Ray r = pointer_ray({}, 0, 0, 0, hand, cg);
    check_vec(r.origin, {0.3, -0.4, -0.2}, 1e-6);
    check_vec(r.dir, {-1, 0, 0}, 1e-6);
    // Head turned 90 deg right (psi = 90): the view's right (+x) is the aircraft's back (+z), its
    // forward (-z) is the aircraft's right (+x); "left in view" becomes forward (-z).
    r = pointer_ray({}, 90, 0, 0, hand, cg);
    check_vec(r.origin, {0.2, -0.4, 0.3}, 1e-6);
    check_vec(r.dir, {0, 0, -1}, 1e-6);
    // Head pitched 90 deg up: the view's forward is up, so a hand pointing forward in view points up.
    r = pointer_ray({}, 0, 90, 0, XrBridgePose{}, cg);
    check_vec(r.dir, {0, 1, 0}, 1e-9);
}

TEST_CASE("xr layer: interaction profiles that get the aim bindings") {
    CHECK(profile_wants_aim("/interaction_profiles/oculus/touch_controller"));
    CHECK(profile_wants_aim("/interaction_profiles/khr/simple_controller"));
    CHECK(profile_wants_aim("/interaction_profiles/valve/index_controller"));
    CHECK(profile_wants_aim("/interaction_profiles/meta/touch_controller_plus"));
    CHECK_FALSE(profile_wants_aim("/interaction_profiles/ext/eye_gaze_interaction"));
    CHECK_FALSE(profile_wants_aim("/interaction_profiles/htc/vive_tracker_htcx"));
    CHECK_FALSE(profile_wants_aim(""));
}

TEST_CASE("xr layer: bindings and action sets are appended once, the app's stay first") {
    // Handles are opaque; fake ones are enough for the list logic.
    const auto action = [](std::uintptr_t v) { return reinterpret_cast<XrAction>(v); };
    const auto set = [](std::uintptr_t v) { return reinterpret_cast<XrActionSet>(v); };
    const XrActionSuggestedBinding app[2] = {{action(1), 100}, {action(2), 101}};
    auto b = with_aim_bindings(app, 2, action(9), 200, 201);
    REQUIRE(b.size() == 4);
    CHECK(b[0].action == action(1));
    CHECK(b[1].binding == 101);
    CHECK(b[2].action == action(9));
    CHECK(b[2].binding == 200);
    CHECK(b[3].binding == 201);
    b = with_aim_bindings(b.data(), b.size(), action(9), 200, 201);
    CHECK(b.size() == 4);

    const XrActionSet sets[1] = {set(5)};
    auto s = with_action_set(sets, 1, set(7));
    REQUIRE(s.size() == 2);
    CHECK(s[1] == set(7));
    CHECK(with_action_set(s.data(), s.size(), set(7)).size() == 2);
    CHECK(with_action_set(nullptr, 0, set(7)).size() == 1);

    const XrActiveActionSet active[1] = {{set(5), XR_NULL_PATH}};
    auto a = with_active_set(active, 1, set(7));
    REQUIRE(a.size() == 2);
    CHECK(a[1].actionSet == set(7));
    CHECK(a[1].subactionPath == XR_NULL_PATH);
    CHECK(with_active_set(a.data(), a.size(), set(7)).size() == 2);
}

TEST_CASE("xr layer: text helpers and location flags") {
    char buf[8];
    copy_text(buf, sizeof buf, "0123456789");
    CHECK(std::string(buf) == "0123456");
    std::string list;
    add_word(list, "/a");
    add_word(list, "/b");
    add_word(list, "/a");
    CHECK(list == "/a /b");
    CHECK(location_valid(XR_SPACE_LOCATION_POSITION_VALID_BIT | XR_SPACE_LOCATION_ORIENTATION_VALID_BIT));
    CHECK_FALSE(location_valid(XR_SPACE_LOCATION_ORIENTATION_VALID_BIT));
    XrPosef p{};
    p.orientation = {0.1f, 0.2f, 0.3f, 0.9f};
    p.position = {1, 2, 3};
    const XrBridgePose b = to_bridge(p);
    CHECK(b.qz == doctest::Approx(0.3f));
    CHECK(b.pz == doctest::Approx(3.0f));
}

TEST_CASE("xr layer logic: binding paths -> claimable inputs") {
    using namespace vrknob::xrlayer;
    const ProfileInputs* touch = profile_inputs("/interaction_profiles/oculus/touch_controller");
    REQUIRE(touch);
    auto in = [&](const char* p) { return bound_input(touch, p); };
    CHECK(in("/user/hand/right/input/a/click").hand == 1);
    CHECK(in("/user/hand/right/input/a/click").input == kXrLower);
    CHECK(in("/user/hand/left/input/x").input == kXrLower);
    CHECK(in("/user/hand/left/input/y/click").input == kXrUpper);
    CHECK(in("/user/hand/right/input/b/click").input == kXrUpper);
    CHECK(in("/user/hand/left/input/thumbstick").input == kXrStick);
    CHECK(in("/user/hand/left/input/thumbstick/y").input == kXrStick);
    CHECK(in("/user/hand/left/input/thumbstick/click").input == kXrStickClick);
    CHECK(in("/user/hand/right/input/trigger/value").input == kXrTrigger);
    CHECK(in("/user/hand/right/input/squeeze/value").input == kXrGrip);
    for (const char* no : {"/user/hand/right/input/a/touch", "/user/hand/left/input/trigger/touch",
                           "/user/hand/left/input/menu/click", "/user/hand/left/input/thumbstick/touch",
                           "/user/hand/left/input/aim/pose", "/user/gamepad/input/a/click"}) {
        CHECK_MESSAGE(in(no).input == -1, no);
        CHECK(in(no).hand == -1);
    }
    CHECK(bound_input(nullptr, "/user/hand/right/input/a/click").input == -1); // unknown controller

    // HTC Vive wand: menu = upper, trackpad click = stick click, trackpad (+ touch) = stick.
    const ProfileInputs* vive = profile_inputs("/interaction_profiles/htc/vive_controller");
    REQUIRE(vive);
    CHECK(vive->kind == kXrKindVive);
    auto v = [&](const char* p) { return bound_input(vive, p).input; };
    CHECK(v("/user/hand/left/input/menu/click") == kXrUpper);
    CHECK(v("/user/hand/left/input/trackpad/click") == kXrStickClick);
    CHECK(v("/user/hand/left/input/trackpad") == kXrStick);
    CHECK(v("/user/hand/right/input/trackpad/x") == kXrStick);
    CHECK(v("/user/hand/right/input/trackpad/touch") == kXrStick);
    CHECK(v("/user/hand/right/input/squeeze/click") == kXrGrip);
    CHECK(v("/user/hand/right/input/trigger/value") == kXrTrigger);
    CHECK(v("/user/hand/right/input/system/click") == -1);

    // WMR: menu = upper, trackpad click = lower; the trackpad itself stays the app's.
    const ProfileInputs* wmr = profile_inputs("/interaction_profiles/microsoft/motion_controller");
    REQUIRE(wmr);
    auto w = [&](const char* p) { return bound_input(wmr, p).input; };
    CHECK(w("/user/hand/left/input/menu/click") == kXrUpper);
    CHECK(w("/user/hand/left/input/trackpad/click") == kXrLower);
    CHECK(w("/user/hand/left/input/trackpad") == -1);
    CHECK(w("/user/hand/left/input/trackpad/touch") == -1);
    CHECK(w("/user/hand/left/input/thumbstick/click") == kXrStickClick);
    CHECK(w("/user/hand/left/input/thumbstick") == kXrStick);

    // Index: B / A on both hands; any squeeze component is the grip; the trackpad stays the app's.
    const ProfileInputs* index = profile_inputs("/interaction_profiles/valve/index_controller");
    REQUIRE(index);
    auto x = [&](const char* p) { return bound_input(index, p).input; };
    CHECK(x("/user/hand/left/input/b/click") == kXrUpper);
    CHECK(x("/user/hand/left/input/a/click") == kXrLower);
    CHECK(x("/user/hand/right/input/squeeze/value") == kXrGrip);
    CHECK(x("/user/hand/right/input/squeeze/force") == kXrGrip);
    CHECK(x("/user/hand/right/input/trackpad") == -1);
    CHECK(x("/user/hand/right/input/a/touch") == -1);

    CHECK(profile_inputs("/interaction_profiles/hp/mixed_reality_controller")->kind == kXrKindHp);
    CHECK(profile_inputs("/interaction_profiles/varjo/xr-4_controller") == nullptr);
    CHECK(profile_inputs(kXrKindIndex) == index);
}

TEST_CASE("xr layer logic: claims start on press edges with the modifier held") {
    using namespace vrknob::xrlayer;
    HandClaims c;
    XrBridgeHandInput out;
    HandClaims::Config cfg;
    cfg.enabled = true;
    cfg.mapped = (1u << kXrLower) | (1u << kXrStick);
    const std::uint32_t grip = 1u << kXrGrip, lower = 1u << kXrLower, upper = 1u << kXrUpper, stick = 1u << kXrStick;
    c.update(lower, cfg, out); // pressed without the grip: the app's
    CHECK(out.claimed == grip);
    c.update(lower | grip, cfg, out); // grip later: the press stays the app's
    CHECK(out.claimed == grip);
    c.update(grip, cfg, out);
    c.update(grip | lower | upper, cfg, out); // with the grip: lower is VRKnob's, upper isn't mapped
    CHECK(out.claimed == (grip | lower));
    CHECK(out.presses[kXrLower] == 1);
    c.update(lower, cfg, out); // grip released during the press: still VRKnob's
    CHECK((out.claimed & lower));
    c.update(0, cfg, out);
    CHECK(out.claimed == grip);
    CHECK(out.releases[kXrLower] == 1);
    c.update(grip | stick, cfg, out);
    CHECK((out.claimed & stick));
    cfg.enabled = false; // disabled mid-claim: the claim ends with its release, no new ones
    c.update(stick, cfg, out);
    CHECK(out.claimed == stick);
    c.update(0, cfg, out);
    c.update(grip | lower, cfg, out);
    CHECK(out.claimed == 0);
    CHECK(out.down == (grip | lower));
}

TEST_CASE("xr layer logic: masks for per-hand and both-hands queries") {
    using namespace vrknob::xrlayer;
    const std::uint32_t trig = 1u << kXrTrigger, a = 1u << kXrLower;
    const std::uint32_t bound[2] = {trig, trig}, claimed_right[2] = {0, trig}, none[2] = {0, 0};
    int other = -1;
    CHECK(mask_for(1, bound, claimed_right, true, other) == Mask::All);
    CHECK(mask_for(0, bound, claimed_right, true, other) == Mask::None);
    CHECK(mask_for(-1, bound, none, true, other) == Mask::None);
    CHECK(mask_for(-1, bound, claimed_right, true, other) == Mask::OtherHand);
    CHECK(other == 0);
    CHECK(mask_for(-1, bound, claimed_right, false, other) == Mask::All); // no subaction paths to split by
    const std::uint32_t only_right[2] = {0, a}, claimed_a[2] = {0, a};
    CHECK(mask_for(-1, only_right, claimed_a, true, other) == Mask::All);
}

TEST_CASE("xr layer logic: changedSinceLastSync follows what the app was shown") {
    using namespace vrknob::xrlayer;
    StateTrack t;
    CHECK_FALSE(t.report(1, 0, 0, false));
    CHECK(t.report(2, 0, 0, true)); // masked: the layer decides "changed"
    CHECK_FALSE(t.changed());
    CHECK(t.report(2, 0, 0, true)); // second query in the same sync: same answer
    CHECK_FALSE(t.changed());
    CHECK(t.report(3, 1, 0, false)); // unmasked, previous sync masked: still the layer's call
    CHECK(t.changed());
    CHECK_FALSE(t.report(4, 1, 0, false)); // runtime's own value from now on
}

TEST_CASE("xr mapping: defaults, layer configuration, stick directions") {
    Settings s;
    CHECK(hand_action(s, 1, kXrKindTouch, kXrUpper) == HandButton::Push); // B
    CHECK(hand_action(s, 1, kXrKindTouch, kXrLower) == HandButton::Pull); // A
    CHECK(hand_action(s, 0, kXrKindNone, kXrStickClick) == HandButton::PushLeft);
    CHECK(hand_action(s, 0, kXrKindIndex, kXrTrigger) == HandButton::PushRight);
    CHECK(hand_action(s, 0, kXrKindTouch, kXrGrip) == HandButton::None);
    CHECK(button_index(HandButton::Push) == 0);
    CHECK(button_index(HandButton::PushRight) == 3);
    CHECK(button_index(HandButton::Swap) == -1);
    CHECK(button_index(HandButton::None) == -1);
    CHECK(stick_for_channel(s, 0, 0) == 0); // left/right turns
    CHECK(stick_for_channel(s, 0, 1) == 1); // up/down turns the inner knob
    XrBridgeConfig c = xr_config(s);
    CHECK(c.enabled[0] == 1);
    CHECK(c.mapped[1] == ((1u << kXrUpper) | (1u << kXrLower) | (1u << kXrStickClick) | (1u << kXrTrigger) |
                          (1u << kXrStick)));
    CHECK(c.modifier[1] == kXrGrip);
    CHECK(c.stick_threshold[1] == doctest::Approx(0.1f));

    s.xr_right_upper = HandButton::None;
    s.xr_right_stick_lr.drives = StickAxis::None;
    s.xr_right_stick_ud.drives = StickAxis::None;
    s.xr_left_stick_ud.deadzone = 0.3;
    s.xr_left_buttons = false;
    c = xr_config(s);
    CHECK(c.enabled[0] == 0);
    CHECK(c.mapped[1] == ((1u << kXrLower) | (1u << kXrStickClick) | (1u << kXrTrigger)));
    CHECK(c.stick_threshold[0] == doctest::Approx(0.1f)); // the smaller deadzone of both directions
    s.xr_pointers = false;
    CHECK(xr_config(s).enabled[1] == 0);

    s.xr_left_stick_lr.drives = StickAxis::Turn2; // both drive turn2: left/right wins
    CHECK(stick_for_channel(s, 0, 1) == 0);
    CHECK(stick_for_channel(s, 0, 0) == -1);
    s.xr_left_stick_lr.invert = true;
    const AxisSettings a = stick_response(s.xr_left_stick_lr);
    CHECK(a.invert);
    CHECK(a.index == -1);
}

TEST_CASE("xr mapping: HTC Vive wand (stick and circle mode, d-pad)") {
    Settings s;
    const std::uint32_t vive[2] = {kXrKindVive, kXrKindVive};
    CHECK(s.xr_vive_pad == VivePad::Circle); // the default (user, 2026-12-02)
    s.xr_vive_pad = VivePad::Stick;
    // Stick mode: pad click = push, menu = pull, the pad is the stick.
    CHECK(hand_action(s, 1, kXrKindVive, kXrStickClick, 0.9, 0.0) == HandButton::Push);
    CHECK(hand_action(s, 1, kXrKindVive, kXrUpper) == HandButton::Pull);
    CHECK(hand_action(s, 1, kXrKindVive, kXrLower) == HandButton::None);
    CHECK(hand_action(s, 1, kXrKindVive, kXrTrigger) == HandButton::PushRight);
    CHECK(stick_for_channel(s, 1, 0, kXrKindVive) == 0);
    CHECK_FALSE(pad_circle(s, kXrKindVive));
    XrBridgeConfig c = xr_config(s, vive);
    CHECK(c.mapped[1] == ((1u << kXrUpper) | (1u << kXrStickClick) | (1u << kXrTrigger) | (1u << kXrStick)));

    // Circle mode: the click is a d-pad; the pad no longer acts as a stick.
    s.xr_vive_pad = VivePad::Circle;
    CHECK(pad_circle(s, kXrKindVive));
    CHECK_FALSE(pad_circle(s, kXrKindTouch));
    CHECK(stick_for_channel(s, 1, 0, kXrKindVive) == -1);
    CHECK(stick_for_channel(s, 1, 1, kXrKindVive) == -1);
    CHECK(stick_for_channel(s, 1, 0, kXrKindTouch) == 0);
    CHECK(hand_action(s, 1, kXrKindVive, kXrStickClick, 0.1, 0.1) == HandButton::Swap);   // centre
    CHECK(hand_action(s, 1, kXrKindVive, kXrStickClick, 0.2, 0.9) == HandButton::Push);   // up
    CHECK(hand_action(s, 1, kXrKindVive, kXrStickClick, -0.3, -0.8) == HandButton::Pull); // down
    CHECK(hand_action(s, 1, kXrKindVive, kXrStickClick, 0.9, 0.1) == HandButton::PushRight); // right = btn 4
    CHECK(hand_action(s, 1, kXrKindVive, kXrStickClick, 0.9, 0.1) == HandButton::PushRight);
    CHECK(hand_action(s, 0, kXrKindVive, kXrStickClick, -0.7, 0.6) == HandButton::PushLeft); // 4-way: left wins
    s.xr_vive_dpad = DpadWays::Eight;
    CHECK(hand_action(s, 0, kXrKindVive, kXrStickClick, -0.7, 0.6) == HandButton::None); // up-left, unmapped
    c = xr_config(s, vive);
    CHECK((c.mapped[0] & (1u << kXrStick)));
    CHECK((c.mapped[0] & (1u << kXrStickClick)));

    CHECK(pad_direction(0, 1, 0.35, false) == PadDir::Up);
    CHECK(pad_direction(1, 0, 0.35, false) == PadDir::Right);
    CHECK(pad_direction(0, -1, 0.35, false) == PadDir::Down);
    CHECK(pad_direction(-1, 0, 0.35, false) == PadDir::Left);
    CHECK(pad_direction(0.7, 0.7, 0.35, true) == PadDir::UpRight);
    CHECK(pad_direction(0.7, -0.7, 0.35, true) == PadDir::DownRight);
    CHECK(pad_direction(-0.7, -0.7, 0.35, true) == PadDir::DownLeft);
    CHECK(pad_direction(-0.2, 0.2, 0.35, true) == PadDir::Center);
    CHECK(std::string(pad_dir_name(PadDir::UpLeft)) == "up-left");

    CHECK(std::string(controller_name(kXrKindVive)) == "Vive wand");
    CHECK(std::string(controller_button(kXrKindTouch, 0, kXrUpper)) == "Y");
    CHECK(std::string(controller_button(kXrKindWmr, 1, kXrLower)) == "trackpad click");
    CHECK(std::string(controller_button(kXrKindVive, 1, kXrLower)).empty());
}

TEST_CASE("xr mapping: trackpad circle -> paced steps") {
    PadCircle p;
    auto at = [](double deg) { // position on the rim, clockwise from up
        const double r = deg * 3.14159265358979 / 180;
        return std::pair{std::sin(r), std::cos(r)};
    };
    // Clockwise 50 deg in 5 deg samples: 2 steps of 20 deg.
    for (int d = 0; d <= 50; d += 5) {
        const auto [x, y] = at(d);
        p.update(true, x, y, 20);
    }
    CHECK(p.steps() == 2);
    CHECK(p.take() == 1);
    CHECK(p.take() == 1);
    CHECK(p.take() == 0);
    // Back across "up" (wrap-around) counter-clockwise: 75 deg -> 3 steps ccw (10 deg left over before).
    for (int d = 50; d >= -25; d -= 5) {
        const auto [x, y] = at(d);
        p.update(true, x, y, 20);
    }
    int sum = 0;
    for (int v; (v = p.take()) != 0;) sum += v;
    CHECK(sum == -3);
    // Near the centre: ignored, no jump when the thumb comes back out elsewhere.
    p.update(true, 0.05, 0.0, 20);
    const auto [x, y] = at(170);
    p.update(true, x, y, 20);
    CHECK(p.take() == 0);
    // Lifted: the count starts again.
    p.update(false, 0, 0, 20);
    CHECK(p.steps() == 0);
    // Spinning fast: at most 10 pending steps.
    for (int d = 0; d <= 720; d += 10) {
        const auto [a, b] = at(d);
        p.update(true, a, b, 20);
    }
    sum = 0;
    for (int v; (v = p.take()) != 0;) sum += v;
    CHECK(sum == 10);
}

TEST_CASE("xr mapping: claimed press counters -> ordered events") {
    ClaimedPresses cp;
    XrBridgeHandInput in;
    std::vector<ClaimedPresses::Event> ev;
    in.presses[kXrLower] = 3;
    in.releases[kXrLower] = 3;
    cp.update(in, ev); // first call: counters only
    CHECK(ev.empty());
    in.presses[kXrLower] = 4;
    cp.update(in, ev);
    REQUIRE(ev.size() == 1);
    CHECK(ev[0].input == kXrLower);
    CHECK(ev[0].press);
    ev.clear();
    in.releases[kXrLower] = 4; // release, then a full tap between two frames
    in.presses[kXrLower] = 5;
    in.releases[kXrLower] = 5;
    in.presses[kXrUpper] = 1;
    cp.update(in, ev);
    REQUIRE(ev.size() == 4); // per input in order; inputs by id (upper before lower)
    CHECK(ev[0].input == kXrUpper);
    CHECK(ev[0].press);
    CHECK(ev[1].input == kXrLower);
    CHECK_FALSE(ev[1].press);
    CHECK(ev[2].press);
    CHECK_FALSE(ev[3].press);
    ev.clear();
    XrBridgeHandInput fresh; // a new instance: counters back to 0, no events
    cp.update(fresh, ev);
    CHECK(ev.empty());
}

TEST_CASE("xr layer observe helpers: value steps and pose text") {
    using namespace vrknob::xrlayer;
    CHECK(value_step(0) == 0);
    CHECK(value_step(0.1f) == 0);
    CHECK(value_step(0.5f) == 1);
    CHECK(value_step(1) == 2);
    CHECK(value_step(-0.5f) == -1);
    CHECK(value_step(-1) == -2);
    XrPosef p{};
    p.orientation = {0, 0, 0, 1};
    p.position = {0.1f, -0.2f, 0.3f};
    CHECK(pose_text(p) == "pos (0.100, -0.200, 0.300) yaw 0.0 pitch 0.0");
    p.orientation = {0.0f, 0.258819f, 0.0f, 0.965926f}; // 30 deg about +y: to the left
    CHECK(pose_text(p).ends_with("yaw 30.0 pitch 0.0"));
    p.orientation = {0.258819f, 0.0f, 0.0f, 0.965926f}; // 30 deg about +x: up
    CHECK(pose_text(p).ends_with("yaw 0.0 pitch 30.0"));
}

TEST_CASE("xr layer gaze aim: settings from the environment") {
    using namespace vrknob::xrlayer;
    std::map<std::string, std::string> vars;
    const auto env = [&](const char* name) -> const char* {
        const auto it = vars.find(name);
        return it != vars.end() ? it->second.c_str() : nullptr;
    };
    GazeAimSettings s = gaze_aim_settings(env);
    CHECK(s.on);
    CHECK(s.hand == 1);
    CHECK(s.drop_m == doctest::Approx(0.06f));
    CHECK(s.converge_m == doctest::Approx(0.7f));
    CHECK(s.toggle == "thumbstick_click");
    CHECK(s.toggle_s == doctest::Approx(1.0f));
    CHECK(s.lock_s == doctest::Approx(1.5f));
    CHECK(s.lock_inputs.size() == 8);
    CHECK(s.lock_inputs.front() == "a_click");

    vars = {{"VRKNOB_MSFS_GAZE", "0"},          {"VRKNOB_MSFS_GAZE_HAND", "left"},
            {"VRKNOB_MSFS_GAZE_DROP_M", "0.1"}, {"VRKNOB_MSFS_GAZE_CONVERGE_M", "1.5"},
            {"VRKNOB_MSFS_TOGGLE", "menu_click"}, {"VRKNOB_MSFS_TOGGLE_S", "3"},
            {"VRKNOB_MSFS_LOCK_S", "2.5"},      {"VRKNOB_MSFS_LOCK_INPUTS", " a_click,b_click  menu_click,"}};
    s = gaze_aim_settings(env);
    CHECK_FALSE(s.on);
    CHECK(s.hand == 0);
    CHECK(s.drop_m == doctest::Approx(0.1f));
    CHECK(s.converge_m == doctest::Approx(1.5f));
    CHECK(s.toggle == "menu_click");
    CHECK(s.toggle_s == doctest::Approx(3.0f));
    CHECK(s.lock_s == doctest::Approx(2.5f));
    CHECK(s.lock_inputs == std::vector<std::string>{"a_click", "b_click"}); // the toggle never locks

    // invalid keeps the default, out of range is clamped
    vars = {{"VRKNOB_MSFS_GAZE", "1"},          {"VRKNOB_MSFS_GAZE_HAND", "middle"},
            {"VRKNOB_MSFS_GAZE_DROP_M", "abc"}, {"VRKNOB_MSFS_GAZE_CONVERGE_M", "99"},
            {"VRKNOB_MSFS_TOGGLE_S", "20"},     {"VRKNOB_MSFS_LOCK_S", "-1"}};
    s = gaze_aim_settings(env);
    CHECK(s.on);
    CHECK(s.hand == 1);
    CHECK(s.drop_m == doctest::Approx(0.06f));
    CHECK(s.converge_m == doctest::Approx(5.0f));
    CHECK(s.toggle_s == doctest::Approx(10.0f));
    CHECK(s.lock_s == doctest::Approx(0.0f));
    vars = {{"VRKNOB_MSFS_GAZE", "off"}, {"VRKNOB_MSFS_TOGGLE", "off"}};
    s = gaze_aim_settings(env);
    CHECK_FALSE(s.on);
    CHECK(s.toggle.empty());
}

TEST_CASE("xr layer MSFS: hand lock, eye and joystick settings") {
    using namespace vrknob::xrlayer;
    std::map<std::string, std::string> vars;
    const auto env = [&](const char* name) -> const char* {
        const auto it = vars.find(name);
        return it != vars.end() ? it->second.c_str() : nullptr;
    };
    GazeAimSettings s = gaze_aim_settings(env);
    CHECK_FALSE(s.hand_lock);
    CHECK(s.eyes);
    CHECK(s.eye_min_cutoff_hz == doctest::Approx(1.0f));
    CHECK(s.eye_beta == doctest::Approx(2.0f));
    CHECK(s.eye_hold_s == doctest::Approx(0.3f));
    CHECK(s.joy_on);
    CHECK(s.joy.empty());
    CHECK(s.joy_press_syncs == 1);
    vars = {{"VRKNOB_MSFS_HAND_LOCK", "on"},       {"VRKNOB_MSFS_EYES", "off"},
            {"VRKNOB_MSFS_EYE_MIN_CUTOFF_HZ", "0.5"}, {"VRKNOB_MSFS_EYE_BETA", "99"},
            {"VRKNOB_MSFS_EYE_HOLD_S", "0.2"},     {"VRKNOB_MSFS_JOY", "TCA Q-Eng 1&2:17=b_click;TCA Q-Eng 1&2:18=a_click"},
            {"VRKNOB_MSFS_JOY_PRESS_FRAMES", "2"}};
    s = gaze_aim_settings(env);
    CHECK(s.hand_lock);
    CHECK_FALSE(s.eyes);
    CHECK(s.eye_min_cutoff_hz == doctest::Approx(0.5f));
    CHECK(s.eye_beta == doctest::Approx(50.0f)); // clamped
    CHECK(s.eye_hold_s == doctest::Approx(0.2f));
    REQUIRE(s.joy.size() == 2);
    CHECK(s.joy[0].device == "TCA Q-Eng 1&2");
    CHECK(s.joy[0].button == 17);
    CHECK(s.joy[0].action == "b_click");
    CHECK(s.joy[1].button == 18);
    CHECK(s.joy_error.empty());
    CHECK(s.joy_press_syncs == 2);
    vars = {{"VRKNOB_MSFS_JOY", "off"}};
    CHECK_FALSE(gaze_aim_settings(env).joy_on);
}

TEST_CASE("xr layer MSFS: joystick map and press queue") {
    using namespace vrknob::xrlayer;
    std::string error;
    auto m = parse_joy_map(" Stick: 3 = a_click ;; *:4=b_click; Throttle:Left:9=y_click ", error);
    CHECK(error.empty());
    REQUIRE(m.size() == 3);
    CHECK(m[0].device == "Stick");
    CHECK(m[0].button == 3);
    CHECK(m[0].action == "a_click");
    CHECK(m[1].device == "*");
    CHECK(m[2].device == "Throttle:Left"); // a ':' in the device name: the last one splits
    CHECK(m[2].button == 9);
    m = parse_joy_map("TCA YOKE:hat1up=b_click; TCA YOKE: hat2 left =a_click; Yoke:hat5up=a; Yoke:hat1middle=a", error);
    REQUIRE(m.size() == 2);
    CHECK(m[0].button == joy_hat_button(1, 0));
    CHECK(m[1].button == joy_hat_button(2, 3));
    CHECK(joy_button_name(m[0].button) == "hat1 up");
    CHECK(joy_button_name(m[1].button) == "hat2 left");
    CHECK(joy_button_name(17) == "button 17");
    CHECK(error.find("hat5up") != std::string::npos);
    CHECK(error.find("hat1middle") != std::string::npos);
    error.clear();
    CHECK(joy_hat_directions(0xFFFFFFFF) == 0);     // centred
    CHECK(joy_hat_directions(0) == 1);              // up
    CHECK(joy_hat_directions(9000) == 2);           // right
    CHECK(joy_hat_directions(4500) == (1 | 2));     // up-right
    CHECK(joy_hat_directions(18000) == 4);          // down
    CHECK(joy_hat_directions(27000) == 8);          // left
    CHECK(joy_hat_directions(31500) == (8 | 1));    // up-left
    m = parse_joy_map("Stick:0=a_click; Stick:129=a_click; Stick:x=a_click; Stick:3=; :3=a; Stick:3=b_click", error);
    REQUIRE(m.size() == 1);
    CHECK(m[0].action == "b_click");
    CHECK(error.find("\"Stick:0=a_click\" is not") != std::string::npos);
    CHECK(error.find("\":3=a\"") != std::string::npos);

    CHECK(joy_device_matches("q-eng", "TCA Q-Eng 1&2"));
    CHECK(joy_device_matches("*", "anything"));
    CHECK_FALSE(joy_device_matches("Alpha", "TCA Q-Eng 1&2"));
    CHECK_FALSE(joy_device_matches("", "TCA"));

    PressQueue q(1, 3);
    CHECK(q.advance() == -1);
    CHECK(q.push(0));
    CHECK(q.push(1));
    CHECK(q.push(0));
    CHECK_FALSE(q.push(1)); // full
    CHECK_FALSE(q.push(-1));
    CHECK(q.advance() == 0);  // pressed for one sync
    CHECK(q.advance() == -1); // then released for one
    CHECK(q.advance() == 1);
    CHECK(q.advance() == -1);
    CHECK(q.advance() == 0);
    CHECK(q.advance() == -1);
    CHECK(q.advance() == -1);
    PressQueue q2(2, 8);
    q2.push(5);
    CHECK(q2.advance() == 5);
    CHECK(q2.advance() == 5);
    CHECK(q2.advance() == -1);
    CHECK(q2.queued() == 0);
}

TEST_CASE("xr layer MSFS: held joystick buttons and eye correction") {
    using namespace vrknob::xrlayer;
    std::map<std::string, std::string> vars;
    const auto env = [&](const char* name) -> const char* {
        const auto it = vars.find(name);
        return it != vars.end() ? it->second.c_str() : nullptr;
    };
    GazeAimSettings s = gaze_aim_settings(env);
    CHECK(s.eye_yaw_deg == doctest::Approx(0.0f));
    CHECK(s.joy_hold_s == doctest::Approx(0.4f));
    CHECK(s.joy_hold_rate == doctest::Approx(15.0f));
    vars = {{"VRKNOB_MSFS_EYE_YAW_DEG", "-1.5"}, {"VRKNOB_MSFS_EYE_PITCH_DEG", "20"},
            {"VRKNOB_MSFS_JOY_HOLD_S", "0.13"}, {"VRKNOB_MSFS_JOY_HOLD_RATE", "40"}};
    s = gaze_aim_settings(env);
    CHECK(s.eye_yaw_deg == doctest::Approx(-1.5f));
    CHECK(s.eye_pitch_deg == doctest::Approx(10.0f)); // clamped
    CHECK(s.joy_hold_s == doctest::Approx(0.13f));
    CHECK(s.joy_hold_rate == doctest::Approx(36.0f));

    HoldRepeat r(0.4, 10.0);
    r.press(1, 0.0);
    CHECK(r.due(0.2).empty());
    CHECK(r.due(0.4) == std::vector<int>{1}); // the first repeat at the hold time
    CHECK(r.due(0.45).empty());
    CHECK(r.due(0.5) == std::vector<int>{1}); // then 10 a second
    r.press(2, 0.5);
    CHECK(r.due(0.6) == std::vector<int>{1});
    r.release(1);
    CHECK(r.due(0.85).empty());
    CHECK(r.due(0.9) == std::vector<int>{2}); // 0.4 s after its press
    r.release(2);
    CHECK(r.due(5.0).empty());
    HoldRepeat off(0.0, 10.0);
    off.press(1, 0.0);
    CHECK(off.due(10.0).empty());

    const XrQuaternionf id{0, 0, 0, 1};
    CHECK(pose_text({turn(id, 5, 0), {0, 0, 0}}).ends_with("yaw 5.0 pitch 0.0"));
    CHECK(pose_text({turn(id, 0, -3), {0, 0, 0}}).ends_with("yaw 0.0 pitch -3.0"));
    const XrQuaternionf left30{0.0f, 0.258819f, 0.0f, 0.965926f};
    CHECK(pose_text({turn(left30, 2, 4), {0, 0, 0}}).ends_with("yaw 32.0 pitch 4.0"));
}

TEST_CASE("xr layer MSFS: gaze point and cross image") {
    using namespace vrknob::xrlayer;
    // The gaze point lies converge_m ahead on the gaze ray itself, whatever the drop.
    const XrPosef head{{0.0f, 0.258819f, 0.0f, 0.965926f}, {1.0f, 2.0f, 3.0f}}; // 30 deg left
    for (const float drop : {0.0f, 0.06f, 0.3f}) {
        const XrPosef p = gaze_point(gaze_aim_pose(head, drop, 0.7f), drop, 0.7f);
        CHECK(p.position.x == doctest::Approx(1.0f - 0.7f * 0.5f).epsilon(1e-4));
        CHECK(p.position.y == doctest::Approx(2.0f).epsilon(1e-4));
        CHECK(p.position.z == doctest::Approx(3.0f - 0.7f * 0.866025f).epsilon(1e-4));
    }

    const auto rgba = cross_image(false), bgra = cross_image(true);
    const int n = kCrossSize;
    REQUIRE(rgba.size() == static_cast<std::size_t>(kAtlasCells * n * n * 4));
    REQUIRE(bgra.size() == rgba.size());
    const auto at = [&](const std::vector<unsigned char>& img, int x, int y) {
        const std::size_t i = static_cast<std::size_t>((y * kAtlasCells * n + x) * 4);
        return std::array<int, 4>{img[i], img[i + 1], img[i + 2], img[i + 3]};
    };
    CHECK(at(rgba, n / 2, n / 2)[3] == 0); // the centre and the corner stay free
    CHECK(at(rgba, 0, 0)[3] == 0);
    CHECK(at(rgba, n / 2 + 30, n / 2) == std::array<int, 4>{0, 255, 255, 255});     // following: cyan
    CHECK(at(rgba, n + n / 2 + 30, n / 2) == std::array<int, 4>{255, 160, 0, 255}); // locked: orange
    CHECK(at(bgra, n + n / 2 + 30, n / 2) == std::array<int, 4>{0, 160, 255, 255});
    CHECK(at(rgba, n / 2 + 30, n / 2 + 5) == std::array<int, 4>{0, 0, 0, 255}); // dark outline
    bool symmetric = true;
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x)
            symmetric = symmetric && at(rgba, x, y) == at(rgba, n - 1 - x, y) && at(rgba, x, y) == at(rgba, y, x);
    CHECK(symmetric);
    std::map<std::string, std::string> vars;
    const auto env = [&](const char* name) -> const char* {
        const auto it = vars.find(name);
        return it != vars.end() ? it->second.c_str() : nullptr;
    };
    CHECK(gaze_aim_settings(env).cross);
    vars = {{"VRKNOB_MSFS_CROSS", "0"}};
    CHECK_FALSE(gaze_aim_settings(env).cross);
}

TEST_CASE("xr layer MSFS: zone markers") {
    using namespace vrknob::xrlayer;
    const auto zones = parse_zones("0.1 -0.25 -0.7\r\nnonsense\n\n1 2\n-0.5 0 -1e0\n");
    REQUIRE(zones.size() == 2);
    CHECK(zones[0].y == doctest::Approx(-0.25f));
    CHECK(zones[1].x == doctest::Approx(-0.5f));
    CHECK(zones_text(zones) == "0.1000 -0.2500 -0.7000\n-0.5000 0.0000 -1.0000\n");
    CHECK(parse_zones(zones_text(zones)).size() == 2);
    CHECK(parse_zones("0 0 1\n0 0 1\n0 0 1\n0 0 1\n0 0 1\n0 0 1\n0 0 1\n0 0 1\n0 0 1\n0 0 1\n").size() == kMaxZones);

    const std::vector<XrVector3f> two{{0, 0, -1}, {0.1f, 0, -1}}; // 0 and 5.7 deg right
    float deg = 0;
    CHECK(pick_zone({0, 0, 0}, {0, 0, -1}, two, 4, deg) == 0);
    CHECK(deg == doctest::Approx(0.0f));
    CHECK(pick_zone({0, 0, 0}, {0.08f, 0, -1}, two, 4, deg) == 1); // the nearer one
    CHECK(deg == doctest::Approx(1.14f).epsilon(0.02));
    CHECK(pick_zone({0, 0, 0}, {0, 0.1f, -1}, two, 4, deg) == -1);
    CHECK(pick_zone({0, 0, 0}, {0, 0, 1}, two, 4, deg) == -1); // behind
    CHECK(pick_zone({0, 0, 0}, {0, 0, -1}, {}, 4, deg) == -1);

    // Every marker cell: free centre, ring in the look's colour, a number of its own.
    const auto img = cross_image(false);
    const int n = kCrossSize;
    const auto px = [&](int cell, int x, int y) {
        const std::size_t i = static_cast<std::size_t>((y * kAtlasCells * n + cell * n + x) * 4);
        return std::array<int, 4>{img[i], img[i + 1], img[i + 2], img[i + 3]};
    };
    std::set<std::string> shapes;
    for (int number = 1; number <= kMaxZones; ++number) {
        for (const bool lit : {false, true}) {
            const int cell = zone_cell(number, lit);
            REQUIRE(cell >= 2);
            REQUIRE(cell < kAtlasCells);
            CHECK(px(cell, n / 2, n / 2)[3] == 0);
            CHECK(px(cell, n / 2 + 36, n / 2) == (lit ? std::array<int, 4>{255, 160, 0, 255} : std::array<int, 4>{0, 255, 255, 255}));
        }
        std::string shape;
        for (int y = 0; y < 48; ++y)
            for (int x = 96; x < n; ++x) shape += px(zone_cell(number, false), x, y)[1] ? '#' : '.';
        shapes.insert(shape);
    }
    CHECK(shapes.size() == static_cast<std::size_t>(kMaxZones));

    const auto file = parse_settings_file("\xef\xbb\xbf# note\r\nVRKNOB_MSFS_ZONES = 1\r\nA=\"b c\"\n#X=1\nnothing\n=5\n");
    CHECK(file.size() == 2);
    CHECK(file.at("VRKNOB_MSFS_ZONES") == "1");
    CHECK(file.at("A") == "b c");
    const auto env = [&](const char* name) -> const char* {
        const auto it = file.find(name);
        return it != file.end() ? it->second.c_str() : nullptr;
    };
    CHECK(gaze_aim_settings(env).zones);
    CHECK_FALSE(gaze_aim_settings([](const char*) -> const char* { return nullptr; }).zones);
}

TEST_CASE("xr layer MSFS: look rotation and eye smoothing") {
    using namespace vrknob::xrlayer;
    CHECK(pose_text({look_rotation({0, 0, -1}, {0, 1, 0}), {0, 0, 0}}) == "pos (0.000, 0.000, 0.000) yaw 0.0 pitch 0.0");
    CHECK(pose_text({look_rotation({-1, 0, 0}, {0, 1, 0}), {0, 0, 0}}).ends_with("yaw 90.0 pitch 0.0"));
    const float c = std::cos(0.5236f), sn = std::sin(0.5236f); // 30 deg up
    CHECK(pose_text({look_rotation({0, sn, -c}, {0, 1, 0}), {0, 0, 0}}).ends_with("yaw 0.0 pitch 30.0"));
    // -z of the result is the forward direction, +y close to up (a tilted head keeps its roll)
    const XrQuaternionf q = look_rotation({0.3f, -0.2f, -0.9f}, {0.1f, 1.0f, 0.0f});
    const XrVector3f f = rotate(q, {0, 0, -1});
    const float n = std::sqrt(0.09f + 0.04f + 0.81f);
    CHECK(f.x == doctest::Approx(0.3f / n).epsilon(1e-4));
    CHECK(f.y == doctest::Approx(-0.2f / n).epsilon(1e-4));
    CHECK(f.z == doctest::Approx(-0.9f / n).epsilon(1e-4));
    CHECK(rotate(q, {1, 0, 0}).y < 0.0f); // rolled with the up vector (x tips down to the right)
    // looking straight up still gives a valid rotation
    const XrVector3f upf = rotate(look_rotation({0, 1, 0}, {0, 1, 0}), {0, 0, -1});
    CHECK(upf.y == doctest::Approx(1.0f));

    EyeSmoother e;
    const XrVector3f ahead{0, 0, -1};
    const XrVector3f right{std::sin(0.1f), 0, -std::cos(0.1f)};
    CHECK(e.filter(ahead, 0.0, 1.0, 2.0).z == doctest::Approx(-1.0f)); // the first sample passes
    // small jitter at rest is damped strongly
    const XrVector3f j = e.filter({0.01f, 0, -1}, 1.0 / 72, 1.0, 2.0);
    CHECK(j.x > 0.0f);
    CHECK(j.x < 0.005f);
    // a sustained move is followed
    XrVector3f last{};
    for (int i = 2; i < 72; ++i) last = e.filter(right, i / 72.0, 1.0, 2.0);
    CHECK(last.x == doctest::Approx(right.x).epsilon(0.05));
    CHECK(std::sqrt(last.x * last.x + last.y * last.y + last.z * last.z) == doctest::Approx(1.0f));
    e.reset();
    CHECK(e.filter(ahead, 5.0, 1.0, 2.0).x == doctest::Approx(0.0f)); // after a reset: the new sample
}

TEST_CASE("xr layer aim lock: compose and lock timing") {
    using namespace vrknob::xrlayer;
    // compose: a frame 1 m ahead, turned 90 deg left; a point 0.5 m ahead of it lies 0.5 m to the left
    XrPosef a{{0.0f, 0.7071068f, 0.0f, 0.7071068f}, {0, 0, -1}};
    XrPosef b{{0, 0, 0, 1}, {0, 0, -0.5f}};
    const XrPosef c = compose(a, b);
    CHECK(c.position.x == doctest::Approx(-0.5f));
    CHECK(c.position.y == doctest::Approx(0.0f));
    CHECK(c.position.z == doctest::Approx(-1.0f));
    CHECK(pose_text(c).ends_with("yaw 90.0 pitch 0.0"));
    const XrPosef id{{0, 0, 0, 1}, {0, 0, 0}};
    CHECK(pose_text(compose(id, b)) == pose_text(b));
    CHECK(pose_text(compose(a, id)) == pose_text(a));

    using E = AimLock::Event;
    AimLock lock(1.5);
    CHECK(lock.update(false, 0.0) == E::None);
    CHECK(lock.update(true, 1.0) == E::Lock);
    CHECK(lock.locked());
    CHECK(lock.update(true, 3.0) == E::None);  // held: stays locked
    CHECK(lock.update(false, 4.0) == E::None); // 1.0 s after the last use
    CHECK(lock.update(true, 4.2) == E::None);  // used again: the timeout restarts
    CHECK(lock.update(false, 5.6) == E::None);
    CHECK(lock.update(false, 5.7) == E::Unlock);
    CHECK_FALSE(lock.locked());
    CHECK(lock.update(true, 6.0) == E::Lock);
    CHECK(lock.release());
    CHECK_FALSE(lock.locked());
    CHECK_FALSE(lock.release());
    CHECK(lock.update(false, 6.1) == E::None);
    AimLock never(0.0);
    CHECK(never.update(true, 0.0) == E::None);
    CHECK_FALSE(never.locked());
}

TEST_CASE("xr layer gaze hand toggle: long presses") {
    using namespace vrknob::xrlayer;
    using E = LongPress::Event;
    LongPress lp(1.0, 0.3);
    // a short click: nothing
    CHECK(lp.update(false, true, 0.0) == E::None);
    CHECK(lp.update(false, false, 0.5) == E::None);
    // a long right press fires once, while held
    CHECK(lp.update(false, true, 1.0) == E::None);
    CHECK(lp.update(false, true, 1.9) == E::None);
    CHECK(lp.update(false, true, 2.0) == E::Right);
    CHECK(lp.update(false, true, 3.5) == E::None);   // still the same hold
    CHECK(lp.update(true, true, 3.6) == E::None);    // the other hand joins later: nothing
    CHECK(lp.update(true, false, 5.0) == E::None);   // left still held from the same hold
    CHECK(lp.update(false, false, 5.1) == E::None);
    // long left
    CHECK(lp.update(true, false, 6.0) == E::None);
    CHECK(lp.update(true, false, 7.0) == E::Left);
    CHECK(lp.update(false, false, 7.1) == E::None);
    // both within the window: Both, never Left or Right
    CHECK(lp.update(true, false, 8.0) == E::None);
    CHECK(lp.update(true, true, 8.2) == E::None);
    CHECK(lp.update(true, true, 9.0) == E::Both);
    CHECK(lp.update(true, true, 9.5) == E::None);
    CHECK(lp.update(false, false, 9.6) == E::None);
    // the second hand too late: the first hand's event
    CHECK(lp.update(false, true, 10.0) == E::None);
    CHECK(lp.update(true, true, 10.5) == E::None);
    CHECK(lp.update(true, true, 11.0) == E::Right);
    CHECK(lp.update(false, false, 11.1) == E::None);
    // the second hand released before the hold time: a single-hand event
    CHECK(lp.update(true, true, 12.0) == E::None);
    CHECK(lp.update(true, false, 12.4) == E::None);
    CHECK(lp.update(true, false, 13.0) == E::Left);
    CHECK(lp.update(false, false, 13.1) == E::None);
    // hold time 0 (tests): fires at the first update with the press
    LongPress now(0.0, 0.3);
    CHECK(now.update(true, true, 0.0) == E::Both);

    GazeHand g; // right, on
    g = toggled(g, E::Left);
    CHECK((g.on && g.hand == 0));
    g = toggled(g, E::Both);
    CHECK((!g.on && g.hand == 0));
    g = toggled(g, E::Both);
    CHECK((g.on && g.hand == 0));
    g = toggled(g, E::Both);
    g = toggled(g, E::Right); // off + long right: on, right hand
    CHECK((g.on && g.hand == 1));
    g = toggled(g, E::None);
    CHECK((g.on && g.hand == 1));
}

TEST_CASE("xr layer gaze aim: ray below the eyes, aimed at the head's point") {
    using namespace vrknob::xrlayer;
    const auto check = [](const XrPosef& head, float drop, float converge) {
        const XrPosef aim = gaze_aim_pose(head, drop, converge);
        const XrVector3f fwd = rotate(head.orientation, {0, 0, -1});
        const XrVector3f up = rotate(head.orientation, {0, 1, 0});
        // origin: drop below the eyes along the head's own down
        CHECK(aim.position.x == doctest::Approx(head.position.x - drop * up.x).epsilon(1e-4));
        CHECK(aim.position.y == doctest::Approx(head.position.y - drop * up.y).epsilon(1e-4));
        CHECK(aim.position.z == doctest::Approx(head.position.z - drop * up.z).epsilon(1e-4));
        // the ray passes through the head's point at `converge`
        const XrVector3f target{head.position.x + converge * fwd.x, head.position.y + converge * fwd.y,
                                head.position.z + converge * fwd.z};
        const XrVector3f dir = rotate(aim.orientation, {0, 0, -1});
        const float len = std::sqrt(drop * drop + converge * converge);
        CHECK(aim.position.x + len * dir.x == doctest::Approx(target.x).epsilon(1e-4));
        CHECK(aim.position.y + len * dir.y == doctest::Approx(target.y).epsilon(1e-4));
        CHECK(aim.position.z + len * dir.z == doctest::Approx(target.z).epsilon(1e-4));
        const auto& q = aim.orientation;
        CHECK(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w == doctest::Approx(1.0f));
    };
    XrPosef head{};
    head.orientation = {0, 0, 0, 1};
    head.position = {0, 0.1f, 0};
    check(head, 0.06f, 0.7f);
    CHECK(pose_text(gaze_aim_pose(head, 0.06f, 0.7f)) == "pos (0.000, 0.040, 0.000) yaw 0.0 pitch 4.9");
    head.orientation = {0.0f, 0.258819f, 0.0f, 0.965926f}; // 30 deg left
    check(head, 0.06f, 0.7f);
    CHECK(pose_text(gaze_aim_pose(head, 0.06f, 0.7f)).ends_with("yaw 30.0 pitch 4.9"));
    head.orientation = {0.1830127f, 0.1830127f, -0.0490381f, 0.9659258f}; // yaw, pitch and roll
    {
        auto& q = head.orientation;
        const float n = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
        q = {q.x / n, q.y / n, q.z / n, q.w / n};
    }
    head.position = {0.3f, -0.2f, 1.1f};
    check(head, 0.1f, 1.5f);
    check(head, 0.0f, 0.7f); // no drop: the head ray itself
    CHECK(pose_text(gaze_aim_pose(head, 0.0f, 0.7f)) == pose_text(head));
}
