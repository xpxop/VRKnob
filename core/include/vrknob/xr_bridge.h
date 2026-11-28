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
// (sim/graphics/view/pilots_head_*) without knowing the tracking space.

#include <cstdint>

namespace vrknob {

inline constexpr std::uint32_t kXrBridgeVersion = 1;
inline constexpr const char* kXrLayerName = "XR_APILAYER_VRKNOB_input";
inline constexpr const char* kXrLayerDll = "VRKnob_xr.dll";
inline constexpr const char* kXrGetStateExport = "vrknob_xr_get_state";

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
};

/// The layer's export: fills `out` (out->size/version must match) and returns 1, else 0.
using XrGetStateFn = int (*)(XrBridgeState* out);

} // namespace vrknob
