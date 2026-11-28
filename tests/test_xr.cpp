#include "layer_logic.h"
#include "vrknob/frames.h"
#include "vrknob/resolver.h"

#include <doctest/doctest.h>

#include <cmath>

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

TEST_CASE("head_rotation: -z column is the gaze direction; roll turns the right axis") {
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
