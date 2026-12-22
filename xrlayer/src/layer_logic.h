// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop

#pragma once
// Pure helpers of the OpenXR layer (no loader, no runtime): unit-tested on the host.

#include "vrknob/xr_bridge.h"

#include <openxr/openxr.h>

#include <cstddef>
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace vrknob::xrlayer {

/// True if the layer adds its aim-pose bindings to this interaction profile: hand controllers
/// (they all have /input/aim/pose), not the eye-gaze profile or body trackers.
bool profile_wants_aim(std::string_view profile);

/// The app's suggested bindings plus `aim` bound to left_aim and right_aim (/user/hand/x/input/aim/pose).
std::vector<XrActionSuggestedBinding> with_aim_bindings(const XrActionSuggestedBinding* app, std::size_t count,
                                                        XrAction aim, XrPath left_aim, XrPath right_aim);

/// The app's action sets plus `own` (not added twice).
std::vector<XrActionSet> with_action_set(const XrActionSet* app, std::size_t count, XrActionSet own);

/// The app's active action sets plus `own` for all subaction paths (not added twice).
std::vector<XrActiveActionSet> with_active_set(const XrActiveActionSet* app, std::size_t count, XrActionSet own);

/// XrPosef -> bridge pose.
XrBridgePose to_bridge(const XrPosef& p);

/// True if the location has a valid position and orientation.
bool location_valid(XrSpaceLocationFlags flags);

/// True if `ext` is among the `count` extension names.
bool has_extension(const char* const* names, std::size_t count, std::string_view ext);

/// The extension names plus `ext` (not added twice).
std::vector<const char*> with_extension(const char* const* names, std::size_t count, const char* ext);

/// Copies `text` into a fixed char array (truncated, always terminated).
void copy_text(char* out, std::size_t size, std::string_view text);

/// Adds `profile` to a ' '-separated list unless it is there already.
void add_word(std::string& list, std::string_view word);

// ---- controller inputs (button interception) -----------------------------------------------------

/// VRKnob's inputs on one controller profile: components below /user/hand/<side>/input/ per role
/// (XrInputId), nullptr = the controller has none. See vrknob/xr_bridge.h for the roles.
struct ProfileInputs {
    XrControllerKind kind = kXrKindNone;
    const char* profile = "";          ///< /interaction_profiles/...
    const char* name = "";             ///< for the log
    const char* button[4][2] = {};     ///< upper, lower, stick click, trigger: [role][hand] (boolean)
    const char* grip = nullptr;        ///< boolean (a float input is thresholded by the runtime)
    const char* stick = nullptr;       ///< vector2: thumbstick, or the Vive trackpad
    const char* touch = nullptr;       ///< stick "down" while touched (trackpad), else by deflection
};
/// The table entry of a profile, nullptr for profiles without VRKnob input bindings.
const ProfileInputs* profile_inputs(std::string_view profile);
const ProfileInputs* profile_inputs(XrControllerKind kind);

/// Hand (0 left, 1 right, -1 other) and claimable input (XrInputId, -1 = not claimable) of an app
/// binding path such as "/user/hand/right/input/a/click" on controller `p` (nullptr: nothing is
/// claimable). Touch sensors are not claimable, except the trackpad touch where the trackpad is the stick.
struct BoundInput {
    int hand = -1;
    int input = -1;
};
BoundInput bound_input(const ProfileInputs* p, std::string_view path);

/// Name of an input for the log ("upper (B/Y)", ...).
const char* input_name(int input);

/// Which inputs of one hand are VRKnob's, updated once per xrSyncActions from the raw state.
/// A press (stick: a deflection) is VRKnob's if it starts while the modifier is down and the hand
/// is enabled, and stays VRKnob's until it ends; everything else stays the app's. The modifier
/// itself is hidden from the app while the hand is enabled.
class HandClaims {
public:
    struct Config {
        bool enabled = false;
        std::uint32_t mapped = 0; ///< inputs VRKnob uses (bits of XrInputId)
        int modifier = kXrGrip;
    };
    /// `down`: raw input bits of this sync. Updates out.down, out.claimed and the press/release counters.
    void update(std::uint32_t down, const Config& c, XrBridgeHandInput& out);
    [[nodiscard]] std::uint32_t claimed() const { return claimed_; }
    void reset() { prev_ = claimed_ = 0; }

private:
    std::uint32_t prev_ = 0, claimed_ = 0;
};

/// How the layer answers the app's xrGetActionState* for an action.
enum class Mask {
    None,      ///< the runtime's state unchanged
    All,       ///< released / zero
    OtherHand, ///< the state of the other hand's subaction path (the claimed hand left out)
};
/// `sub_hand`: the query's subaction path (0, 1, or -1 = none, both hands combined); `bound[h]`:
/// the action's claimable inputs on hand h; `claimed[h]`: the inputs VRKnob holds; `has_subactions`:
/// the action was created with the hand subaction paths. Sets `other_hand` for Mask::OtherHand.
Mask mask_for(int sub_hand, const std::uint32_t bound[2], const std::uint32_t claimed[2], bool has_subactions,
              int& other_hand);

/// Keeps changedSinceLastSync consistent when the layer changes what the app sees: the value
/// reported per xrSyncActions, compared with the previous sync's.
struct StateTrack {
    std::uint64_t sync = 0;
    bool seen = false;
    float prev[2] = {0, 0}, cur[2] = {0, 0};
    bool masked_prev = false, masked_cur = false;
    /// Records the value reported in sync `n`; returns true if the layer is (or was at the previous
    /// sync) changing the state, so changedSinceLastSync must come from changed().
    bool report(std::uint64_t n, float a, float b, bool masked);
    [[nodiscard]] bool changed() const { return cur[0] != prev[0] || cur[1] != prev[1]; }
};

// ---- observe mode (MSFS, project_plan.md §8 M4 S1) ------------------------------------------------

/// Coarse step of an input value for the observe log, so only real changes are logged:
/// -2 (<= -0.9), -1 (< -0.2), 0, 1 (> 0.2), 2 (>= 0.9).
int value_step(float v);

/// "pos (x, y, z) yaw Y pitch P" of a pose: metres; the direction of its -z axis in degrees
/// (yaw positive to the left, pitch positive up).
std::string pose_text(const XrPosef& p);

// ---- gaze aim (MSFS, project_plan.md §8 M4 S2) ----------------------------------------------------

/// One joystick button mapping: a press of `button` (1-based, as Windows numbers them) on a device
/// whose name contains `device` (case-insensitive; "*" = any device) presses the app's `action`.
struct JoyMap {
    std::string device;
    int button = 0;
    std::string action;
};

/// Gaze aim settings; defaults, overridden by the environment (gaze_aim_settings()).
struct GazeAimSettings {
    bool on = true;            ///< VRKNOB_MSFS_GAZE (0/off/false: no gaze aim and no toggle, observe only)
    int hand = 1;              ///< VRKNOB_MSFS_GAZE_HAND: the gaze hand at the start, 0 left, 1 right (default)
    float drop_m = 0.06f;      ///< VRKNOB_MSFS_GAZE_DROP_M: ray origin below the eyes, 0..0.3 m
    float converge_m = 0.7f;   ///< VRKNOB_MSFS_GAZE_CONVERGE_M: the ray meets the head ray here, 0.2..5 m
    /// VRKNOB_MSFS_TOGGLE: the app's action (name without its set) whose long press switches the gaze
    /// hand; "" (VRKNOB_MSFS_TOGGLE=off) = no toggle.
    std::string toggle = "thumbstick_click";
    float toggle_s = 1.0f;     ///< VRKNOB_MSFS_TOGGLE_S: hold time of a long press, 0..10 s (0: tests)
    /// VRKNOB_MSFS_LOCK_S: the gaze hand's aim stays frozen until no lock input for this long
    /// (as X-Plane's lock_timeout_s), 0..30 s; 0 = no lock.
    float lock_s = 1.5f;
    /// VRKNOB_MSFS_LOCK_INPUTS: the app's actions (names without their set, separated by commas or
    /// spaces) whose use on the gaze hand locks the aim: pressed, or |value| >= 0.5. The toggle
    /// action never locks.
    std::vector<std::string> lock_inputs = {"a_click",       "b_click",      "x_click",      "y_click",
                                            "trigger_value", "trigger_click", "thumbstick_x", "thumbstick_y"};
    /// VRKNOB_MSFS_HAND_LOCK (1/on/true): the same lock for a hand that points with its real
    /// controller (the other hand while the gaze is on, both while it is off). Default off.
    bool hand_lock = false;
    /// VRKNOB_MSFS_EYES (0/off/false: never): the gaze follows the eyes when the runtime tracks them
    /// (through the app's own eye gaze action space), else the head.
    bool eyes = true;
    float eye_min_cutoff_hz = 1.0f; ///< VRKNOB_MSFS_EYE_MIN_CUTOFF_HZ: 1-euro cutoff at rest, 0.05..20
    float eye_beta = 2.0f;          ///< VRKNOB_MSFS_EYE_BETA: cutoff rise per rad/s of eye speed, 0..50
    float eye_hold_s = 0.3f;        ///< VRKNOB_MSFS_EYE_HOLD_S: blinks keep the last eye ray this long, 0..2 s
    /// VRKNOB_MSFS_EYE_YAW_DEG / _PITCH_DEG: correction added to the eye direction (eye tracker bias;
    /// + = left / up), -10..10 degrees.
    float eye_yaw_deg = 0.0f;
    float eye_pitch_deg = 0.0f;
    /// VRKNOB_MSFS_CROSS (0/off/false: none): a cross at the gaze point VRKnob detected, drawn over the
    /// scene converge_m ahead on the gaze ray (where the laser crosses it).
    bool cross = true;
    /// VRKNOB_MSFS_ZONES (1/on/true): zone marker test. The gaze doesn't aim a hand; a long press of
    /// `toggle` saves a marker at that hand's aim pose, both hands remove the last one. The marker
    /// nearest to the gaze, within zone_deg (VRKNOB_MSFS_ZONE_DEG), is highlighted.
    bool zones = false;
    float zone_deg = 4.0f;
    /// VRKNOB_MSFS_JOY (off/0: no joystick reading): joystick buttons that press one of the app's
    /// boolean actions on the gaze hand, "<device>:<button>=<action>" separated by ';'. Without
    /// entries the joysticks are only logged (button presses), to find the numbers.
    bool joy_on = true;
    std::vector<JoyMap> joy;
    std::string joy_error;    ///< parse problem of VRKNOB_MSFS_JOY (logged)
    int joy_press_syncs = 1;  ///< VRKNOB_MSFS_JOY_PRESS_FRAMES: frames one step is held pressed, 1..10
    /// VRKNOB_MSFS_JOY_HOLD_S: a mapped button held this long repeats its step (encoders like the TCA
    /// knob hold the button when turned fast), 0 = never, 0..5 s.
    float joy_hold_s = 0.4f;
    float joy_hold_rate = 15.0f; ///< VRKNOB_MSFS_JOY_HOLD_RATE: repeated steps per second, 1..36
};

/// Parses "<device>:<button>=<action>;..." (the device may contain ':'; the last one splits).
/// Bad entries are skipped and described in `error`.
std::vector<JoyMap> parse_joy_map(std::string_view text, std::string& error);

/// Hat switch directions as button numbers above the 128 real buttons: hat 1..4, direction 0 up,
/// 1 right, 2 down, 3 left. In VRKNOB_MSFS_JOY written "hat<N><up|right|down|left>".
int joy_hat_button(int hat, int direction);
/// "button 17" or "hat1 up".
std::string joy_button_name(int button);
/// The directions (bit 0 up, 1 right, 2 down, 3 left) a DirectInput POV value points to
/// (hundredths of a degree clockwise from up; centred = low word 0xFFFF). Diagonals set two.
unsigned joy_hat_directions(unsigned long pov);

/// Does the device name match the mapping's device pattern?
bool joy_device_matches(std::string_view pattern, std::string_view name);

/// Joystick steps turned into presses of the app's actions: each step is pressed for `press_syncs`
/// xrSyncActions and then released for one, so the app sees one press per step. At most
/// `max_queued` steps wait; more are dropped (a fast spin can't build a backlog).
class PressQueue {
public:
    PressQueue() = default;
    PressQueue(int press_syncs, std::size_t max_queued) : press_syncs_(press_syncs), max_(max_queued) {}
    /// Queues a step for target `target` (>= 0); false if dropped.
    bool push(int target);
    /// Once per xrSyncActions: the target pressed during this sync, or -1.
    int advance();
    [[nodiscard]] std::size_t queued() const { return queue_.size(); }

private:
    int press_syncs_ = 1;
    std::size_t max_ = 8;
    std::vector<int> queue_;
    int held_ = 0;
    bool release_ = false;
};

/// The gaze point of an aim from gaze_aim_pose(): the point converge_m ahead on the gaze ray, in the
/// aim's parent frame; its +z faces the viewer (as an OpenXR quad layer's front does).
XrPosef gaze_point(const XrPosef& aim, float drop_m, float converge_m);

/// The overlay image: kAtlasCells cells of kCrossSize x kCrossSize side by side: the cross (cell 0:
/// following the gaze, 1: locked), then the zone markers 1-9 (zone_cell()): a ring around the point
/// with the number beside it. 8 bits per channel in memory order R, G, B, A (bgra: B, G, R, A), premultiplied alpha.
/// The cross: two arms with a dark outline and a free centre, so the control stays visible.
inline constexpr int kCrossSize = 128;
inline constexpr int kMaxZones = 9;
inline constexpr int kAtlasCells = 2 + 2 * kMaxZones;
/// Atlas cell of zone marker `number` (1-9), highlighted (looked at) or not.
constexpr int zone_cell(int number, bool highlighted) { return 1 + number + (highlighted ? kMaxZones : 0); }
/// Width of a marker's quad for a ring of about 2.5 cm.
inline constexpr float kZoneQuadM = 0.041f;
std::vector<unsigned char> cross_image(bool bgra);

/// Zone markers (project_plan.md §8 M4b T1): positions in the app's cockpit space, one "x y z" line
/// (metres) each in the zones file; the line number is the marker's number. Lines that don't parse
/// are skipped; at most kMaxZones.
std::vector<XrVector3f> parse_zones(std::string_view text);
std::string zones_text(const std::vector<XrVector3f>& zones);
/// The zone nearest to the ray (index), within max_deg of it; -1 = none. `deg` gets its angle.
int pick_zone(const XrVector3f& origin, const XrVector3f& dir, const std::vector<XrVector3f>& zones, float max_deg,
              float& deg);

/// The settings file next to the DLL: NAME=VALUE lines, # comments. Quotes around the value and a
/// UTF-8 byte order mark are accepted.
std::map<std::string, std::string> parse_settings_file(std::string_view text);

/// Held joystick buttons repeat their step: from `hold_s` after the press, `rate` times a second,
/// until released. Ids are the caller's (one per mapping).
class HoldRepeat {
public:
    HoldRepeat() = default;
    HoldRepeat(double hold_s, double rate) : hold_s_(hold_s), rate_(rate) {}
    void press(int id, double t);
    void release(int id);
    /// The ids due for a repeated step at time t (call once per frame).
    std::vector<int> due(double t);

private:
    struct Held {
        double press = 0, last = 0;
    };
    double hold_s_ = 0.4, rate_ = 15.0;
    std::vector<std::pair<int, Held>> held_;
};

/// `q` turned by yaw (about its +y) and then pitch (about its +x), in degrees.
XrQuaternionf turn(const XrQuaternionf& q, float yaw_deg, float pitch_deg);

/// The unit-quaternion orientation whose -z points along `forward` and whose +y is as close to `up`
/// as possible.
XrQuaternionf look_rotation(const XrVector3f& forward, const XrVector3f& up);

/// 1-euro filter of a gaze direction (unit vector): steady while the eyes rest, little lag when they
/// move. One cutoff from the vector's speed, so the filtered direction doesn't bend.
class EyeSmoother {
public:
    XrVector3f filter(const XrVector3f& dir, double t, double min_cutoff_hz, double beta);
    void reset() { init_ = false; }

private:
    bool init_ = false;
    XrVector3f x_{}, dx_{};
    double t_ = 0;
};

/// Settings from the environment: `env(name)` returns a variable's value or nullptr (std::getenv).
/// Invalid values keep the default, out-of-range values are clamped.
GazeAimSettings gaze_aim_settings(const std::function<const char*(const char*)>& env);

/// Long presses of one input on both hands (S2b): a hold of `hold_s` fires once per hold, while
/// still held. Both hands pressed within `both_s` of each other = Both (decided when the hold time is
/// reached, so it never also fires Left or Right). Nothing more until both are released.
class LongPress {
public:
    enum class Event { None, Left, Right, Both };
    LongPress() = default;
    LongPress(double hold_s, double both_s) : hold_s_(hold_s), both_s_(both_s) {}
    /// The input's state on both hands at time t (seconds, increasing).
    Event update(bool left, bool right, double t);

private:
    double hold_s_ = 1.0, both_s_ = 0.3;
    double start_[2] = {-1, -1}; ///< press start per hand, -1 = up
    bool fired_ = false;         ///< this hold has fired; reset when both hands are up
};

/// The gaze hand state after a long press: Left/Right = gaze on that hand (turns it on), Both = on/off.
struct GazeHand {
    bool on = true;
    int hand = 1; ///< 0 left, 1 right
};
GazeHand toggled(GazeHand g, LongPress::Event e);

/// Rotates v by the unit quaternion q.
XrVector3f rotate(const XrQuaternionf& q, const XrVector3f& v);

/// `b` given in the frame of `a` (a in its parent) -> b in a's parent.
XrPosef compose(const XrPosef& a, const XrPosef& b);

/// The aim lock (S3): locks when a lock input is used, stays locked while one is held, and unlocks
/// `timeout_s` after the last use. timeout_s <= 0: never locks.
class AimLock {
public:
    enum class Event { None, Lock, Unlock };
    AimLock() = default;
    explicit AimLock(double timeout_s) : timeout_s_(timeout_s) {}
    /// Once per frame: whether a lock input is in use, at time t (seconds, increasing).
    Event update(bool in_use, double t);
    /// Unlocks at once (gaze hand switched, app recentred); true if it was locked.
    bool release();
    [[nodiscard]] bool locked() const { return locked_; }

private:
    double timeout_s_ = 1.5;
    double last_ = 0;
    bool locked_ = false;
};

/// The aim pose that replaces the gaze hand's: origin `drop_m` below the eyes (head frame), -z
/// aimed at the point `converge_m` ahead of the head along its own -z, so the app's laser is visible
/// and hits what the head points at (at other distances the miss is drop_m * |1 - d/converge_m|).
XrPosef gaze_aim_pose(const XrPosef& head, float drop_m, float converge_m);

} // namespace vrknob::xrlayer
