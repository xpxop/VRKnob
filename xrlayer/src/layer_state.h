// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop

#pragma once
// Shared state of VRKnob's OpenXR layer. layer.cpp: loader entry points, instance/session, the
// aim poses; layer_input.cpp: the controller buttons (claims, masking the app's input, vibration).

#ifndef XR_NO_PROTOTYPES
#define XR_NO_PROTOTYPES
#endif
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include "layer_logic.h"
#include "vrknob/xr_bridge.h"

#include <openxr/openxr.h>
#include <openxr/openxr_loader_negotiation.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <array>
#include <cmath>
#include <filesystem>
#include <map>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#ifdef _WIN32
#define VRKNOB_LAYER_EXPORT extern "C" __declspec(dllexport)
#else
#define VRKNOB_LAYER_EXPORT extern "C" __attribute__((visibility("default")))
#endif

namespace vrknob::xrlayer {

struct Layer {
    std::mutex mu; ///< guards everything below except the next_* pointers (set once per instance)
    XrBridgeState state{};
    std::FILE* log = nullptr;
    bool active = false; ///< hooks add VRKnob's action set (X-Plane, setup ok, not disabled)
    bool verbose = false; ///< VRKNOB_XR_VERBOSE=1 (plugin setting xr_verbose_log): X-Plane's actions, claims
    bool msfs_layer = false; ///< loaded as kMsfsLayerName (MSFS), not as the X-Plane plugin's layer
    bool observing = false;  ///< observe mode: the obs_* hooks log the app's calls (layer_observe.cpp)

    XrInstance instance = XR_NULL_HANDLE;
    PFN_xrGetInstanceProcAddr next_gipa = nullptr;
    PFN_xrDestroyInstance next_DestroyInstance = nullptr;
    PFN_xrDestroySession next_DestroySession = nullptr;
    PFN_xrSuggestInteractionProfileBindings next_Suggest = nullptr;
    PFN_xrAttachSessionActionSets next_Attach = nullptr;
    PFN_xrSyncActions next_Sync = nullptr;
    PFN_xrWaitFrame next_WaitFrame = nullptr;
    PFN_xrStringToPath next_StringToPath = nullptr;
    PFN_xrPathToString next_PathToString = nullptr;
    PFN_xrCreateActionSet next_CreateActionSet = nullptr;
    PFN_xrDestroyActionSet next_DestroyActionSet = nullptr;
    PFN_xrCreateAction next_CreateAction = nullptr;
    PFN_xrCreateActionSpace next_CreateActionSpace = nullptr;
    PFN_xrCreateReferenceSpace next_CreateReferenceSpace = nullptr;
    PFN_xrDestroySpace next_DestroySpace = nullptr;
    PFN_xrLocateSpace next_LocateSpace = nullptr;
    PFN_xrGetInstanceProperties next_GetInstanceProperties = nullptr;
    PFN_xrGetActionStateBoolean next_GetBool = nullptr;
    PFN_xrGetActionStateFloat next_GetFloat = nullptr;
    PFN_xrGetActionStateVector2f next_GetVec2 = nullptr;
    PFN_xrApplyHapticFeedback next_ApplyHaptic = nullptr;
    PFN_xrGetCurrentInteractionProfile next_GetProfile = nullptr;
    PFN_xrPollEvent next_PollEvent = nullptr;
    PFN_xrGetSystem next_GetSystem = nullptr;                     ///< optional (eye gaze support)
    PFN_xrGetSystemProperties next_GetSystemProperties = nullptr; ///< optional

    XrActionSet set = XR_NULL_HANDLE;
    XrAction aim = XR_NULL_HANDLE;
    XrPath hand[2] = {XR_NULL_PATH, XR_NULL_PATH};
    XrPath aim_path[2] = {XR_NULL_PATH, XR_NULL_PATH};
    bool suggested = false; ///< the aim bindings went into at least one profile
    int aim_profiles = 0;   ///< profiles that took the aim bindings
    std::string profiles;   ///< profiles the app suggested
    bool input_fns = false; ///< the runtime has the state / haptic functions for the controller buttons
    int app_sets = 0;       ///< action sets of the app alive (xrCreateActionSet - xrDestroyActionSet)

    // Controller inputs (per controller profile: profile_inputs() in layer_logic.cpp).
    XrAction in_bool[5] = {}; ///< upper, lower, stick click, trigger, grip (= XrInputId 0..4)
    XrAction in_stick = XR_NULL_HANDLE, in_touch = XR_NULL_HANDLE, haptic = XR_NULL_HANDLE;
    XrPath haptic_path[2] = {};
    bool inputs_bound = false;    ///< at least one profile took the input bindings
    std::map<XrPath, XrControllerKind> input_profiles; ///< profiles that took the input bindings
    struct AppAction {
        std::string name;
        XrActionType type = XR_ACTION_TYPE_BOOLEAN_INPUT;
        bool has_hands = false;           ///< created with both hand subaction paths
        std::uint32_t bound[2] = {0, 0};  ///< claimable inputs per hand (current profiles)
        bool logged_query[3] = {};        ///< left, right, both
        bool logged_mixed = false;
    };
    std::map<XrAction, AppAction> app_actions;
    std::map<XrPath, std::vector<std::pair<XrAction, XrPath>>> app_bindings; ///< per profile
    XrPath current_profile[2] = {XR_NULL_PATH, XR_NULL_PATH};
    bool profile_dirty = true;
    std::map<std::pair<XrAction, XrPath>, StateTrack> tracks;
    std::uint64_t sync_count = 0;
    XrTime last_time = 0;
    XrBridgeConfig cfg{};
    HandClaims claims[2];
    struct Pulse {
        float amplitude = 0, seconds = 0;
    } pulse[2];
    int claim_logs = 0, warn_logs = 0;
    bool raw_seen = false; ///< own input actions were active at least once

    // Eye gaze (XR_EXT_eye_gaze_interaction; layer_eye.cpp).
    bool eye_ext = false;       ///< the extension is enabled on the instance
    bool eye_ext_added = false; ///< ... by VRKnob (the app didn't ask for it)
    XrAction eye = XR_NULL_HANDLE;
    XrPath eye_profile = XR_NULL_PATH, eye_pose_path = XR_NULL_PATH;
    bool eye_bound = false;     ///< the runtime took the eye gaze binding (in the app's or an own suggestion)
    XrSpace eye_space = XR_NULL_HANDLE;
    std::uint32_t eye_logged_flags = ~0u;
    int eye_flag_logs = 0;

    XrSession session = XR_NULL_HANDLE; ///< session with the own action set attached
    XrSpace hand_space[2] = {XR_NULL_HANDLE, XR_NULL_HANDLE};
    XrSpace view_space = XR_NULL_HANDLE;
    bool attached = false;
    int locate_failures = 0;
};

Layer& L();

std::filesystem::path module_dir(); ///< the folder of this DLL

/// Writes a log line and, with `status`, the bridge's status text. Caller holds L().mu.
void note_locked(bool status, const char* fmt, ...);
#define NOTE(...)                                                                                          \
    do {                                                                                                   \
        std::lock_guard lk(::vrknob::xrlayer::L().mu);                                                     \
        ::vrknob::xrlayer::note_locked(true, __VA_ARGS__);                                                 \
    } while (0)

/// The path's string ("" for XR_NULL_PATH or an error).
std::string path_string(XrPath p);

template <class F> bool resolve(F& fn, const char* name) {
    Layer& l = L();
    PFN_xrVoidFunction f = nullptr;
    if (XR_FAILED(l.next_gipa(l.instance, name, &f)) || !f) return false;
    fn = reinterpret_cast<F>(f);
    return true;
}

/// Layer name of the MSFS manifest (XR_APILAYER_VRKNOB_msfs.json); the X-Plane one is kXrLayerName.
inline constexpr const char* kMsfsLayerName = "XR_APILAYER_VRKNOB_msfs";

// ---- layer_observe.cpp ----------------------------------------------------------------------------

/// Observe mode (MSFS, S1): resolves the next functions and logs the instance, the layer chain below
/// (`li`) and, on Windows, the OpenXR environment (variables, implicit layers, XR modules in the
/// process). False: pass-through.
bool observe_setup(XrInstance instance, PFN_xrGetInstanceProcAddr gipa, const XrInstanceCreateInfo* info,
                   const XrApiLayerCreateInfo* li, const std::string& exe);
/// The observe hook for `name`, if there is one (logs every name the app asks for once, and asks
/// repeated after the first frame).
bool observe_gipa(XrInstance instance, const char* name, PFN_xrVoidFunction* function);

// ---- layer_eye.cpp ---------------------------------------------------------------------------------

/// Paths and optional functions for the eye gaze (after the instance exists, before the action set).
void setup_eye(XrInstance instance);
/// The eye gaze pose action in the own action set (if the extension is enabled).
void create_eye_action(XrActionSet set);
/// The app suggests the eye gaze profile itself: its bindings plus VRKnob's.
XrResult suggest_eye_with_app(XrInstance instance, const XrInteractionProfileSuggestedBinding* s);
/// Before the own action set is attached: suggests the eye gaze binding unless the app's suggestion carried it.
void suggest_eye_before_attach();
/// After the attach: the eye gaze space (XR_NULL_HANDLE without eye gaze) and the system's support.
XrSpace create_eye_space(XrSession session);
/// In xrWaitFrame: locates the eye gaze in `view` and stores it in the bridge state.
void locate_eye(XrSpace eye, XrSpace view, XrTime time);

// ---- layer_input.cpp ------------------------------------------------------------------------------

/// Creates the input actions (Touch buttons, thumbstick, haptic) in the own action set; without
/// them (or `functions` false: the runtime lacks a state/haptic function) the buttons stay the app's.
void setup_inputs(XrInstance instance, bool functions);
/// VRKnob's input bindings (buttons, stick / trackpad, haptic; both hands) on controller profile `p`.
std::vector<XrActionSuggestedBinding> input_bindings(XrInstance instance, const ProfileInputs& p);
/// After a successful xrSyncActions: raw inputs -> claims; pending vibrations.
void after_sync(XrSession session);
XrResult XRAPI_CALL hook_CreateAction(XrActionSet set, const XrActionCreateInfo* ci, XrAction* action);
XrResult XRAPI_CALL hook_CreateActionSet(XrInstance instance, const XrActionSetCreateInfo* ci, XrActionSet* set);
XrResult XRAPI_CALL hook_DestroyActionSet(XrActionSet set);
XrResult XRAPI_CALL hook_PollEvent(XrInstance instance, XrEventDataBuffer* ev);
XrResult XRAPI_CALL hook_GetActionStateBoolean(XrSession session, const XrActionStateGetInfo* info,
                                               XrActionStateBoolean* st);
XrResult XRAPI_CALL hook_GetActionStateFloat(XrSession session, const XrActionStateGetInfo* info,
                                             XrActionStateFloat* st);
XrResult XRAPI_CALL hook_GetActionStateVector2f(XrSession session, const XrActionStateGetInfo* info,
                                                XrActionStateVector2f* st);

} // namespace vrknob::xrlayer
