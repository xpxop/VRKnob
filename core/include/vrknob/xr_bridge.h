// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop

#pragma once
// The interface between VRKnob's OpenXR API layer (VRKnob_xr.dll, xrlayer/) and the plugin.
//
// The OpenXR loader loads the layer into X-Plane's process, so the plugin calls it directly: it finds
// the loaded module and calls the exported vrknob_xr_get_state(). Plain C types only; the layer
// fills the struct under its own lock. Bump kXrBridgeVersion whenever the layout changes.
//
// Poses use OpenXR conventions: metres, +x right, +y up, -z forward, quaternion (x, y, z, w).
// Hand poses are relative to the OpenXR VIEW space (the HMD, centre between the eyes) at the frame's
// predicted display time, so the plugin can attach them to X-Plane's own head pose
// (sim/graphics/view/pilots_head_*) without knowing the tracking space. The eye gaze pose
// (XR_EXT_eye_gaze_interaction, since bridge v3) is in VIEW space too.

#include <cstdint>

namespace vrknob {

inline constexpr std::uint32_t kXrBridgeVersion = 4;
inline constexpr const char* kXrLayerName = "XR_APILAYER_VRKNOB_input";
inline constexpr const char* kXrLayerDll = "VRKnob_xr.dll";
inline constexpr const char* kXrGetStateExport = "vrknob_xr_get_state";
inline constexpr const char* kXrConfigureExport = "vrknob_xr_configure";
inline constexpr const char* kXrHapticExport = "vrknob_xr_haptic";

struct XrBridgePose {
    float px = 0, py = 0, pz = 0;
    float qx = 0, qy = 0, qz = 0, qw = 1;
};

/// Layer status flags.
enum XrBridgeFlags : std::uint32_t {
    kXrInstance = 1u << 0,      ///< the layer is part of an OpenXR instance (X-Plane)
    kXrActionsReady = 1u << 1,  ///< own action set created, bindings suggested
    kXrAttached = 1u << 2,      ///< own action set attached to the session
    kXrSessionRunning = 1u << 3,///< a session exists and frames are coming
    kXrDisabled = 1u << 4,      ///< the layer turned itself off after a runtime error (see status)
    kXrInputsReady = 1u << 5,   ///< the layer reads the controller buttons (Touch profile bound)
    kXrEyeGazeReady = 1u << 6,  ///< eye gaze bound: extension enabled, binding taken, space created
    kXrEyeGazeSupported = 1u << 7, ///< the system reports eye gaze (supportsEyeGazeInteraction)
    kXrEyeExtension = 1u << 8,  ///< XR_EXT_eye_gaze_interaction is enabled on the instance
};

/// Bits of XrBridgeState::eye_flags (= XrSpaceLocationFlags of the eye gaze pose).
inline constexpr std::uint32_t kXrLocOrientationValid = 0x1;
inline constexpr std::uint32_t kXrLocPositionValid = 0x2;
inline constexpr std::uint32_t kXrLocOrientationTracked = 0x4;
inline constexpr std::uint32_t kXrLocPositionTracked = 0x8;

/// Controller inputs the layer reads per hand (bit = 1 << id), by role. Which physical input has
/// which role depends on the controller (xrlayer/src/layer_logic.cpp, profile_inputs()):
///   Touch / HP Reverb G2: upper = B / Y, lower = A / X, stick click, trigger, grip, thumbstick;
///   Valve Index: upper = B, lower = A, stick click, trigger, grip = squeeze force, thumbstick;
///   WMR: upper = menu, lower = trackpad click, stick click, trigger, grip, thumbstick;
///   HTC Vive wand: upper = menu, stick click = trackpad click, trigger, grip, stick = trackpad.
enum XrInputId : std::uint32_t {
    kXrUpper = 0,
    kXrLower = 1,
    kXrStickClick = 2,
    kXrTrigger = 3,
    kXrGrip = 4,
    kXrStick = 5, ///< "down" = deflected beyond the hand's stick threshold (trackpad: touched)
    kXrInputCount = 6,
};

/// The controller of a hand (its current interaction profile), as far as VRKnob reads its buttons.
enum XrControllerKind : std::uint32_t {
    kXrKindNone = 0, ///< no controller, or a profile without VRKnob's input bindings
    kXrKindTouch = 1,
    kXrKindIndex = 2,
    kXrKindVive = 3, ///< trackpad instead of a thumbstick
    kXrKindWmr = 4,
    kXrKindHp = 5,
    kXrKindCount = 6,
};

/// One hand's inputs. Claimed inputs are hidden from X-Plane; their presses are counted for VRKnob.
struct XrBridgeHandInput {
    std::uint32_t down = 0;    ///< raw: inputs pressed now (bits)
    std::uint32_t claimed = 0; ///< inputs hidden from X-Plane now (bits)
    std::uint32_t presses[kXrInputCount] = {};  ///< claimed presses since the session started
    std::uint32_t releases[kXrInputCount] = {}; ///< their releases
    float stick_x = 0, stick_y = 0;             ///< raw thumbstick / trackpad, -1..1 (+x right, +y up)
    std::uint32_t kind = kXrKindNone;           ///< XrControllerKind of the hand's current profile
};

struct XrBridgeState {
    std::uint32_t size = sizeof(XrBridgeState); ///< set by the caller; checked by the layer
    std::uint32_t version = kXrBridgeVersion;  ///< set by the caller; checked by the layer
    std::uint32_t flags = 0;
    std::uint32_t hand_valid[2] = {0, 0}; ///< left, right: position and orientation valid
    std::uint64_t frame = 0;              ///< xrWaitFrame calls since the session started
    std::int64_t display_time_ns = 0;     ///< predicted display time of `frame`
    XrBridgePose hand_in_view[2];         ///< aim pose (the controller's pointing ray) in VIEW space
    char runtime[64] = {};                ///< runtime name (e.g. "VirtualDesktopXR")
    char profiles[256] = {};              ///< interaction profiles the app suggested, ' '-separated
    char status[256] = {};                ///< last notable event or error
    XrBridgeHandInput input[2];           ///< left, right
    // Eye gaze (v3): the gaze pose (-z = gaze direction, origin between the eyes) in VIEW space.
    std::uint32_t eye_flags = 0;          ///< location flags of `eye_in_view` this frame (kXrLoc*)
    XrBridgePose eye_in_view;
    std::int64_t eye_time_ns = 0;         ///< sample time of the eye gaze (0: the runtime didn't say)
};

/// What the plugin tells the layer (vrknob_xr_configure). Until it's called the layer hides nothing.
struct XrBridgeConfig {
    std::uint32_t size = sizeof(XrBridgeConfig);
    std::uint32_t version = kXrBridgeVersion;
    std::uint32_t enabled[2] = {0, 0}; ///< per hand: take the mapped inputs while the modifier is held
    std::uint32_t mapped[2] = {0, 0};  ///< inputs VRKnob uses (bits of XrInputId)
    std::uint32_t modifier[2] = {kXrGrip, kXrGrip};
    float stick_threshold[2] = {0.1f, 0.1f}; ///< deflection (0..1) that counts as "stick down"
};

/// The layer's export: fills `out` (out->size/version must match) and returns 1, else 0.
using XrGetStateFn = int (*)(XrBridgeState* out);
/// The layer's export: takes `cfg` (size/version must match) and returns 1, else 0.
using XrConfigureFn = int (*)(const XrBridgeConfig* cfg);
/// The layer's export: a vibration on `hand` (0 left, 1 right), applied at the next xrSyncActions.
using XrHapticFn = int (*)(int hand, float amplitude, float seconds);

} // namespace vrknob
