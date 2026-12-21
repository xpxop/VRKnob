// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop
// VRKnob's OpenXR API layer (VRKnob_xr.dll).
//
// The plugin enables it for X-Plane only (environment variables XR_API_LAYER_PATH and
// XR_ENABLE_API_LAYERS, set in XPluginStart before X-Plane creates its OpenXR instance). The layer
// adds its own action set with one pose action, bound to /user/hand/{left,right}/input/aim/pose:
//   - xrSuggestInteractionProfileBindings: adds the two aim bindings to every controller profile the
//     app suggests;
//   - xrAttachSessionActionSets / xrSyncActions: adds the own action set;
//   - xrWaitFrame: locates both aim poses in VIEW space at the predicted display time.
// The plugin reads the result through vrknob_xr_get_state() (vrknob/xr_bridge.h).
//
// The controller buttons are in layer_input.cpp, the eye gaze in layer_eye.cpp. Loaded as
// XR_APILAYER_VRKNOB_msfs (manifest XR_APILAYER_VRKNOB_msfs.json), the same DLL only observes
// Microsoft Flight Simulator (layer_observe.cpp, project_plan.md §8 M4).
//
// Rule: never break the app. Every call that carries VRKnob's additions is retried unchanged when
// the runtime rejects it, and the layer then switches itself off (kXrDisabled + status).

#include "layer_state.h"

#include <openxr/openxr_loader_negotiation.h>

#include <cctype>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#ifndef _WIN32
#include <dlfcn.h>
#endif

namespace vrknob::xrlayer {

namespace fs = std::filesystem;

Layer& L() {
    static Layer l;
    return l;
}

// ---- logging: <folder of the DLL>/VRKnob_xr.log, overwritten per process ------------------------

fs::path module_dir() {
#ifdef _WIN32
    HMODULE self = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCWSTR>(&module_dir), &self);
    wchar_t buf[MAX_PATH * 2] = {};
    const DWORD n = GetModuleFileNameW(self, buf, static_cast<DWORD>(std::size(buf)));
    return n ? fs::path(buf).parent_path() : fs::path();
#else
    Dl_info info{}; // the tests (tests/test_xr_layer.cpp) read the log next to the .so
    if (dladdr(reinterpret_cast<const void*>(&module_dir), &info) == 0 || !info.dli_fname) return {};
    return fs::path(info.dli_fname).parent_path();
#endif
}

std::string exe_name() {
    try {
#ifdef _WIN32
        wchar_t buf[MAX_PATH * 2] = {};
        const DWORD n = GetModuleFileNameW(nullptr, buf, static_cast<DWORD>(std::size(buf)));
        return n ? fs::path(buf).filename().string() : std::string();
#else
        std::error_code ec;
        return fs::read_symlink("/proc/self/exe", ec).filename().string();
#endif
    } catch (...) { // a name that doesn't convert to the narrow code page: not "X-Plane.exe"
        return "?";
    }
}

void note_locked(bool status, const char* fmt, ...) {
    Layer& l = L();
    char text[512];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(text, sizeof text, fmt, ap);
    va_end(ap);
    if (status) copy_text(l.state.status, sizeof l.state.status, text);
    if (!l.log) {
        const fs::path dir = module_dir();
#ifdef _WIN32
        if (!dir.empty()) l.log = _wfopen((dir / L"VRKnob_xr.log").c_str(), L"w");
#else
        if (!dir.empty()) l.log = std::fopen((dir / "VRKnob_xr.log").c_str(), "w");
#endif
        if (!l.log) return;
    }
    const std::time_t t = std::time(nullptr);
    char when[32] = {};
    std::strftime(when, sizeof when, "%H:%M:%S", std::localtime(&t));
    std::fprintf(l.log, "%s %s\n", when, text);
    std::fflush(l.log);
}


std::string path_string(XrPath p) {
    Layer& l = L();
    if (!l.next_PathToString || p == XR_NULL_PATH) return {};
    char buf[XR_MAX_PATH_LENGTH] = {};
    uint32_t n = 0;
    if (XR_FAILED(l.next_PathToString(l.instance, p, sizeof buf, &n, buf))) return {};
    return buf;
}

/// Turns VRKnob's additions off for the rest of the instance (after the runtime rejected one).
void disable(const char* why, XrResult r) {
    std::lock_guard lk(L().mu);
    L().active = false;
    L().state.flags |= kXrDisabled;
    note_locked(true, "disabled: %s (XrResult %d); X-Plane continues without VRKnob's controller poses", why,
                static_cast<int>(r));
}

/// The own action set with the aim pose action and the controller input actions. Created at
/// instance creation and again after every session: an action set that was attached to a session
/// stays "attached" for the runtime, and VDXR then refuses the app's bindings for its next session
/// (XR_ERROR_ACTIONSETS_ALREADY_ATTACHED; X-Plane keeps its instance when VR is left and entered again).
bool create_action_set(XrInstance instance) {
    Layer& l = L();
    XrActionSetCreateInfo ci{};
    ci.type = XR_TYPE_ACTION_SET_CREATE_INFO;
    copy_text(ci.actionSetName, sizeof ci.actionSetName, "vrknob_input");
    copy_text(ci.localizedActionSetName, sizeof ci.localizedActionSetName, "VRKnob input");
    XrActionSet set = XR_NULL_HANDLE;
    if (XR_FAILED(l.next_CreateActionSet(instance, &ci, &set))) return false;
    XrActionCreateInfo ai{};
    ai.type = XR_TYPE_ACTION_CREATE_INFO;
    ai.actionType = XR_ACTION_TYPE_POSE_INPUT;
    copy_text(ai.actionName, sizeof ai.actionName, "aim_pose");
    copy_text(ai.localizedActionName, sizeof ai.localizedActionName, "VRKnob pointer");
    ai.countSubactionPaths = 2;
    ai.subactionPaths = l.hand;
    XrAction aim = XR_NULL_HANDLE;
    if (XR_FAILED(l.next_CreateAction(set, &ai, &aim))) {
        l.next_DestroyActionSet(set);
        return false;
    }
    {
        std::lock_guard lk(l.mu);
        l.set = set;
        l.aim = aim;
    }
    setup_inputs(instance, l.input_fns);
    create_eye_action(set);
    return true;
}

/// After a session: the old action set (and its actions) go, a fresh one for the next session.
void renew_action_set() {
    Layer& l = L();
    XrActionSet old;
    {
        std::lock_guard lk(l.mu);
        old = l.set;
        l.set = XR_NULL_HANDLE;
        l.aim = l.in_stick = l.in_touch = l.haptic = l.eye = XR_NULL_HANDLE;
        for (auto& a : l.in_bool) a = XR_NULL_HANDLE;
        l.suggested = l.inputs_bound = l.eye_bound = false;
        l.input_profiles.clear();
        l.aim_profiles = 0;
        l.profiles.clear();
        l.state.profiles[0] = '\0';
        l.state.flags &= ~kXrActionsReady;
    }
    if (old != XR_NULL_HANDLE) l.next_DestroyActionSet(old);
    if (l.instance != XR_NULL_HANDLE && create_action_set(l.instance)) {
        std::lock_guard lk(l.mu);
        note_locked(false, "own action set renewed for the next session (%d app action set(s) alive)", l.app_sets);
        return;
    }
    std::lock_guard lk(l.mu);
    l.active = false;
    l.state.flags |= kXrDisabled;
    note_locked(true, "disabled: cannot create a new action set after the session; X-Plane continues without "
                      "VRKnob's controller input");
}

/// After the instance exists: next functions, own action set, action and paths.
bool setup(const XrInstance instance, PFN_xrGetInstanceProcAddr gipa) {
    Layer& l = L();
    l.instance = instance;
    l.next_gipa = gipa;
    const bool fns = resolve(l.next_DestroyInstance, "xrDestroyInstance") &&
                     resolve(l.next_DestroySession, "xrDestroySession") &&
                     resolve(l.next_Suggest, "xrSuggestInteractionProfileBindings") &&
                     resolve(l.next_Attach, "xrAttachSessionActionSets") && resolve(l.next_Sync, "xrSyncActions") &&
                     resolve(l.next_WaitFrame, "xrWaitFrame") && resolve(l.next_StringToPath, "xrStringToPath") &&
                     resolve(l.next_PathToString, "xrPathToString") &&
                     resolve(l.next_CreateActionSet, "xrCreateActionSet") &&
                     resolve(l.next_DestroyActionSet, "xrDestroyActionSet") &&
                     resolve(l.next_CreateAction, "xrCreateAction") &&
                     resolve(l.next_CreateActionSpace, "xrCreateActionSpace") &&
                     resolve(l.next_CreateReferenceSpace, "xrCreateReferenceSpace") &&
                     resolve(l.next_DestroySpace, "xrDestroySpace") && resolve(l.next_LocateSpace, "xrLocateSpace") &&
                     resolve(l.next_GetInstanceProperties, "xrGetInstanceProperties");
    if (!fns) {
        NOTE("setup: the runtime is missing a core OpenXR function; layer inactive");
        return false;
    }
    l.input_fns = resolve(l.next_GetBool, "xrGetActionStateBoolean") &&
                           resolve(l.next_GetFloat, "xrGetActionStateFloat") &&
                           resolve(l.next_GetVec2, "xrGetActionStateVector2f") &&
                           resolve(l.next_ApplyHaptic, "xrApplyHapticFeedback") &&
                           resolve(l.next_GetProfile, "xrGetCurrentInteractionProfile") &&
                           resolve(l.next_PollEvent, "xrPollEvent");
    XrInstanceProperties props{};
    props.type = XR_TYPE_INSTANCE_PROPERTIES;
    if (XR_SUCCEEDED(l.next_GetInstanceProperties(instance, &props))) {
        std::lock_guard lk(l.mu);
        copy_text(l.state.runtime, sizeof l.state.runtime, props.runtimeName);
        note_locked(false, "runtime %s %u.%u.%u", props.runtimeName, XR_VERSION_MAJOR(props.runtimeVersion),
                    XR_VERSION_MINOR(props.runtimeVersion), XR_VERSION_PATCH(props.runtimeVersion));
    }
    XrResult r = XR_SUCCESS;
    const char* paths[4] = {"/user/hand/left", "/user/hand/right", "/user/hand/left/input/aim/pose",
                            "/user/hand/right/input/aim/pose"};
    XrPath* outs[4] = {&l.hand[0], &l.hand[1], &l.aim_path[0], &l.aim_path[1]};
    for (int i = 0; i < 4 && XR_SUCCEEDED(r); ++i) r = l.next_StringToPath(instance, paths[i], outs[i]);
    if (XR_SUCCEEDED(r)) setup_eye(instance);
    if (XR_FAILED(r) || !create_action_set(instance)) {
        NOTE("setup: cannot create the action set (XrResult %d); layer inactive", static_cast<int>(r));
        return false;
    }
    std::lock_guard lk(l.mu);
    l.state.flags |= kXrInstance;
    if (l.eye_ext) l.state.flags |= kXrEyeExtension;
    note_locked(true, "ready in %s; waiting for the app's controller bindings", exe_name().c_str());
    return true;
}

// ---- hooks -----------------------------------------------------------------------------------------

XrResult XRAPI_CALL hook_SuggestInteractionProfileBindings(XrInstance instance,
                                                           const XrInteractionProfileSuggestedBinding* s) {
    Layer& l = L();
    const std::string profile = s ? path_string(s->interactionProfile) : std::string();
    const ProfileInputs* pin = profile_inputs(profile);
    {
        std::lock_guard lk(l.mu);
        add_word(l.profiles, profile);
        copy_text(l.state.profiles, sizeof l.state.profiles, l.profiles);
        if (s) {
            auto& list = l.app_bindings[s->interactionProfile];
            list.clear();
            for (uint32_t i = 0; i < s->countSuggestedBindings; ++i)
                list.emplace_back(s->suggestedBindings[i].action, s->suggestedBindings[i].binding);
        }
    }
    if (pin && l.verbose) { // which X-Plane action reads which controller input
        for (uint32_t i = 0; i < s->countSuggestedBindings; ++i) {
            std::string name;
            {
                std::lock_guard lk(l.mu);
                const auto it = l.app_actions.find(s->suggestedBindings[i].action);
                name = it != l.app_actions.end() ? it->second.name : std::string("?");
            }
            const std::string path = path_string(s->suggestedBindings[i].binding);
            std::lock_guard lk(l.mu);
            note_locked(false, "  app binding %s <- %s", name.c_str(), path.c_str());
        }
    }
    if (l.active && s && l.eye != XR_NULL_HANDLE && s->interactionProfile == l.eye_profile)
        return suggest_eye_with_app(instance, s);
    if (!l.active || !s || !profile_wants_aim(profile)) return l.next_Suggest(instance, s);
    auto bindings = with_aim_bindings(s->suggestedBindings, s->countSuggestedBindings, l.aim,
                                      l.aim_path[0], l.aim_path[1]);
    const std::size_t aim_count = bindings.size();
    if (pin) {
        const auto in = input_bindings(instance, *pin);
        bindings.insert(bindings.end(), in.begin(), in.end());
    }
    XrInteractionProfileSuggestedBinding mine = *s;
    for (int attempt = 0; attempt < 2; ++attempt) {
        if (attempt == 1) {
            if (bindings.size() == aim_count) break; // nothing to drop
            bindings.resize(aim_count);
        }
        mine.countSuggestedBindings = static_cast<uint32_t>(bindings.size());
        mine.suggestedBindings = bindings.data();
        const XrResult r = l.next_Suggest(instance, &mine);
        if (XR_FAILED(r)) {
            NOTE("%s rejected VRKnob's %s bindings (XrResult %d)", profile.c_str(),
                 bindings.size() > aim_count ? "aim + button" : "aim", static_cast<int>(r));
            continue;
        }
        std::lock_guard lk(l.mu);
        l.suggested = true;
        ++l.aim_profiles;
        const bool inputs = bindings.size() > aim_count;
        if (inputs) {
            l.inputs_bound = true;
            l.input_profiles[s->interactionProfile] = pin->kind;
        }
        note_locked(false, "aim%s bindings added to %s (%u app bindings)", inputs ? " + button" : "",
                    profile.c_str(), s->countSuggestedBindings);
        return r;
    }
    const XrResult app = l.next_Suggest(instance, s);
    if (XR_SUCCEEDED(app))
        NOTE("%s: app bindings only", profile.c_str());
    else
        NOTE("%s not supported by the runtime (XrResult %d, the app's own bindings too)", profile.c_str(),
             static_cast<int>(app));
    return app;
}

void destroy_spaces(XrSpace (&spaces)[4]) {
    for (XrSpace s : spaces)
        if (s != XR_NULL_HANDLE) L().next_DestroySpace(s);
}

XrResult XRAPI_CALL hook_AttachSessionActionSets(XrSession session, const XrSessionActionSetsAttachInfo* a) {
    Layer& l = L();
    if (l.active && a && !l.attached) {
        try {
            suggest_eye_before_attach();
        } catch (...) {
        }
    }
    if (!l.active || !(l.suggested || l.eye_bound) || !a) return l.next_Attach(session, a);
    const auto sets = with_action_set(a->actionSets, a->countActionSets, l.set);
    XrSessionActionSetsAttachInfo mine = *a;
    mine.countActionSets = static_cast<uint32_t>(sets.size());
    mine.actionSets = sets.data();
    XrResult r = l.next_Attach(session, &mine);
    if (XR_FAILED(r)) {
        const XrResult orig = l.next_Attach(session, a);
        if (XR_SUCCEEDED(orig)) disable("attaching the action set failed", r);
        return orig;
    }
    // Own spaces for this session: both aim poses, the HMD (VIEW) and the eye gaze.
    XrSpace spaces[4] = {XR_NULL_HANDLE, XR_NULL_HANDLE, XR_NULL_HANDLE, XR_NULL_HANDLE};
    for (int i = 0; i < 2 && XR_SUCCEEDED(r); ++i) {
        XrActionSpaceCreateInfo si{};
        si.type = XR_TYPE_ACTION_SPACE_CREATE_INFO;
        si.action = l.aim;
        si.subactionPath = l.hand[i];
        si.poseInActionSpace.orientation.w = 1;
        r = l.next_CreateActionSpace(session, &si, &spaces[i]);
    }
    if (XR_SUCCEEDED(r)) {
        XrReferenceSpaceCreateInfo rs{};
        rs.type = XR_TYPE_REFERENCE_SPACE_CREATE_INFO;
        rs.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_VIEW;
        rs.poseInReferenceSpace.orientation.w = 1;
        r = l.next_CreateReferenceSpace(session, &rs, &spaces[2]);
    }
    if (XR_FAILED(r)) {
        destroy_spaces(spaces);
        NOTE("cannot create the pose spaces (XrResult %d); no controller poses this session", static_cast<int>(r));
        return XR_SUCCESS; // the attach itself worked; the app is unaffected
    }
    try {
        spaces[3] = create_eye_space(session);
    } catch (...) {
    }
    std::lock_guard lk(l.mu);
    l.session = session;
    l.hand_space[0] = spaces[0];
    l.hand_space[1] = spaces[1];
    l.view_space = spaces[2];
    l.eye_space = spaces[3];
    if (spaces[3] != XR_NULL_HANDLE) l.state.flags |= kXrEyeGazeReady;
    l.attached = true;
    l.locate_failures = 0;
    l.state.flags |= kXrActionsReady | kXrAttached;
    l.state.frame = 0;
    note_locked(false, "attached; profiles suggested by the app: %s", l.profiles.c_str());
    note_locked(true, "attached; aim poses bound in %d controller profile(s)", l.aim_profiles);
    return XR_SUCCESS;
}

XrResult XRAPI_CALL hook_SyncActions(XrSession session, const XrActionsSyncInfo* s) {
    Layer& l = L();
    if (!l.active || !l.attached || session != l.session || !s) return l.next_Sync(session, s);
    if (s->next) {
        std::lock_guard lk(l.mu);
        if (l.warn_logs < 5) {
            ++l.warn_logs;
            note_locked(false, "probe: the app's xrSyncActions has a next chain (type %d)",
                        static_cast<int>(static_cast<const XrBaseInStructure*>(s->next)->type));
        }
    }
    const auto sets = with_active_set(s->activeActionSets, s->countActiveActionSets, l.set);
    XrActionsSyncInfo mine = *s;
    mine.countActiveActionSets = static_cast<uint32_t>(sets.size());
    mine.activeActionSets = sets.data();
    const XrResult r = l.next_Sync(session, &mine);
    if (XR_SUCCEEDED(r)) {
        if (l.inputs_bound) {
            try {
                after_sync(session);
            } catch (...) {
            }
        }
        return r;
    }
    const XrResult orig = l.next_Sync(session, s);
    if (XR_SUCCEEDED(orig)) disable("xrSyncActions with the own action set failed", r);
    return orig;
}

XrResult XRAPI_CALL hook_WaitFrame(XrSession session, const XrFrameWaitInfo* info, XrFrameState* state) {
    Layer& l = L();
    const XrResult r = l.next_WaitFrame(session, info, state);
    if (XR_FAILED(r) || !state || !l.active) return r;
    XrSpace hand[2], view, eye;
    {
        std::lock_guard lk(l.mu);
        if (!l.attached || session != l.session) return r;
        hand[0] = l.hand_space[0];
        hand[1] = l.hand_space[1];
        view = l.view_space;
        eye = l.eye_space;
    }
    if (eye != XR_NULL_HANDLE) locate_eye(eye, view, state->predictedDisplayTime);
    XrSpaceLocation loc[2] = {};
    XrResult lr[2];
    for (int i = 0; i < 2; ++i) {
        loc[i].type = XR_TYPE_SPACE_LOCATION;
        lr[i] = l.next_LocateSpace(hand[i], view, state->predictedDisplayTime, &loc[i]);
    }
    std::lock_guard lk(l.mu);
    l.state.flags |= kXrSessionRunning;
    if (l.inputs_bound) l.state.flags |= kXrInputsReady;
    ++l.state.frame;
    l.state.display_time_ns = state->predictedDisplayTime;
    l.last_time = state->predictedDisplayTime;
    for (int i = 0; i < 2; ++i) {
        const bool ok = XR_SUCCEEDED(lr[i]) && location_valid(loc[i].locationFlags);
        l.state.hand_valid[i] = ok ? 1u : 0u;
        if (ok) l.state.hand_in_view[i] = to_bridge(loc[i].pose);
        if (XR_FAILED(lr[i]) && ++l.locate_failures <= 5)
            note_locked(true, "xrLocateSpace failed for the %s hand (XrResult %d)", i ? "right" : "left",
                        static_cast<int>(lr[i]));
    }
    return r;
}

XrResult XRAPI_CALL hook_DestroySession(XrSession session) {
    Layer& l = L();
    XrSpace spaces[4] = {XR_NULL_HANDLE, XR_NULL_HANDLE, XR_NULL_HANDLE, XR_NULL_HANDLE};
    {
        std::lock_guard lk(l.mu);
        if (session == l.session) {
            spaces[0] = l.hand_space[0];
            spaces[1] = l.hand_space[1];
            spaces[2] = l.view_space;
            spaces[3] = l.eye_space;
            l.hand_space[0] = l.hand_space[1] = l.view_space = l.eye_space = XR_NULL_HANDLE;
            l.session = XR_NULL_HANDLE;
            l.attached = false;
            l.state.flags &= ~(kXrAttached | kXrSessionRunning | kXrInputsReady | kXrEyeGazeReady);
            l.state.hand_valid[0] = l.state.hand_valid[1] = 0;
            l.state.input[0].kind = l.state.input[1].kind = kXrKindNone;
            l.state.eye_flags = 0;
            l.claims[0].reset();
            l.claims[1].reset();
            l.tracks.clear();
            l.current_profile[0] = l.current_profile[1] = XR_NULL_PATH;
            l.profile_dirty = true;
            note_locked(true, "session ended");
        }
    }
    destroy_spaces(spaces);
    const bool ours = spaces[2] != XR_NULL_HANDLE || spaces[0] != XR_NULL_HANDLE;
    const XrResult r = l.next_DestroySession(session);
    if (ours || l.suggested) {
        try {
            renew_action_set();
        } catch (...) {
        }
    }
    return r;
}

XrResult XRAPI_CALL hook_DestroyInstance(XrInstance instance) {
    Layer& l = L();
    const XrResult r = l.next_DestroyInstance(instance);
    std::lock_guard lk(l.mu);
    l.active = false;
    l.instance = XR_NULL_HANDLE;
    l.set = XR_NULL_HANDLE;
    l.aim = XR_NULL_HANDLE;
    l.suggested = false;
    l.profiles.clear();
    l.aim_profiles = 0;
    l.inputs_bound = l.raw_seen = false;
    l.in_stick = l.in_touch = l.haptic = l.eye = XR_NULL_HANDLE;
    for (auto& a : l.in_bool) a = XR_NULL_HANDLE;
    l.input_profiles.clear();
    l.eye_ext = l.eye_ext_added = l.eye_bound = false;
    l.eye_profile = l.eye_pose_path = XR_NULL_PATH;
    l.next_GetSystem = nullptr;
    l.next_GetSystemProperties = nullptr;
    l.app_actions.clear();
    l.app_bindings.clear();
    l.app_sets = 0;
    l.tracks.clear();
    l.cfg = XrBridgeConfig{};
    l.claims[0].reset();
    l.claims[1].reset();
    l.state = XrBridgeState{};
    note_locked(false, "instance destroyed");
    return r;
}

XrResult XRAPI_CALL layer_GetInstanceProcAddr(XrInstance instance, const char* name, PFN_xrVoidFunction* function);

XrResult XRAPI_CALL layer_CreateApiLayerInstance(const XrInstanceCreateInfo* info, const XrApiLayerCreateInfo* li,
                                                 XrInstance* instance) {
    if (!li || !li->nextInfo || !li->nextInfo->nextCreateApiLayerInstance) return XR_ERROR_INITIALIZATION_FAILED;
    XrApiLayerCreateInfo next_li = *li;
    next_li.nextInfo = li->nextInfo->next;
    const PFN_xrGetInstanceProcAddr gipa = li->nextInfo->nextGetInstanceProcAddr;
    std::string exe = exe_name();
    std::transform(exe.begin(), exe.end(), exe.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    const char* any = std::getenv("VRKNOB_XR_ANY_PROCESS");
    const bool any_process = any && std::string_view(any) == "1";
    if (L().msfs_layer) {
        // Loaded through the MSFS manifest: observe mode in Microsoft Flight Simulator
        // (FlightSimulator2024.exe; FlightSimulator.exe is 2020), pass-through without a log elsewhere
        // (an X-Plane run must not overwrite the MSFS log). The instance is created exactly as asked.
        const XrResult r = li->nextInfo->nextCreateApiLayerInstance(info, &next_li, instance);
        if (XR_FAILED(r)) return r;
        Layer& l = L();
        l.instance = *instance;
        l.next_gipa = gipa;
        if (exe.starts_with("flightsimulator") || any_process) {
            try {
                observe_setup(*instance, gipa, info, li, exe);
            } catch (...) {
                l.observing = false;
            }
        }
        return r;
    }
    // Only X-Plane: the variables that enable the layer are inherited by child processes.
    // VRKNOB_XR_ANY_PROCESS=1: unit tests (tests/test_xr_layer.cpp) drive the layer from their own process.
    const bool xplane = exe.starts_with("x-plane") || any_process;
    const char* verbose = std::getenv("VRKNOB_XR_VERBOSE");
    L().verbose = verbose && std::string_view(verbose) == "1";
    // Eye gaze: X-Plane may enable XR_EXT_eye_gaze_interaction itself; otherwise VRKnob asks for it,
    // and if the runtime doesn't have it, the instance is created exactly as X-Plane asked.
    // VRKNOB_XR_EYE=0 (plugin setting eye_tracking off): never added.
    const char* eye_env = std::getenv("VRKNOB_XR_EYE");
    const bool eye_wanted = !(eye_env && std::string_view(eye_env) == "0");
    const bool app_eye = info && has_extension(info->enabledExtensionNames, info->enabledExtensionCount,
                                               XR_EXT_EYE_GAZE_INTERACTION_EXTENSION_NAME);
    bool eye_added = false;
    XrResult r = XR_ERROR_INITIALIZATION_FAILED;
    XrResult eye_result = XR_SUCCESS;
    if (xplane && eye_wanted && info && !app_eye) {
        const auto names = with_extension(info->enabledExtensionNames, info->enabledExtensionCount,
                                          XR_EXT_EYE_GAZE_INTERACTION_EXTENSION_NAME);
        XrInstanceCreateInfo mine = *info;
        mine.enabledExtensionCount = static_cast<uint32_t>(names.size());
        mine.enabledExtensionNames = names.data();
        XrApiLayerCreateInfo eye_li = next_li;
        eye_result = li->nextInfo->nextCreateApiLayerInstance(&mine, &eye_li, instance);
        eye_added = XR_SUCCEEDED(eye_result);
        r = eye_result;
    }
    if (!eye_added) r = li->nextInfo->nextCreateApiLayerInstance(info, &next_li, instance);
    if (XR_FAILED(r)) return r;
    L().eye_ext = xplane && (app_eye || eye_added);
    L().eye_ext_added = eye_added;
    bool ok = false;
    try {
        if (xplane) ok = setup(*instance, gipa);
        else {
            Layer& l = L();
            l.instance = *instance;
            l.next_gipa = gipa;
            resolve(l.next_DestroyInstance, "xrDestroyInstance");
        }
    } catch (...) {
        ok = false;
    }
    std::lock_guard lk(L().mu);
    L().active = ok;
    if (!xplane) {
        note_locked(false, "not X-Plane (%s): pass-through only", exe.c_str());
        return r;
    }
    if (app_eye) note_locked(false, "eye gaze: X-Plane enables XR_EXT_eye_gaze_interaction");
    else if (eye_added) note_locked(false, "eye gaze: XR_EXT_eye_gaze_interaction added to X-Plane's extensions");
    else if (!eye_wanted) note_locked(false, "eye gaze: off (plugin setting eye_tracking)");
    else
        note_locked(false, "eye gaze: the runtime has no XR_EXT_eye_gaze_interaction (XrResult %d)",
                    static_cast<int>(eye_result));
    if (info && L().verbose) {
        std::string ext;
        for (uint32_t i = 0; i < info->enabledExtensionCount; ++i) add_word(ext, info->enabledExtensionNames[i]);
        note_locked(false, "probe: app extensions: %s", ext.c_str());
    }
    return r;
}

XrResult XRAPI_CALL layer_GetInstanceProcAddr(XrInstance instance, const char* name, PFN_xrVoidFunction* function) {
    Layer& l = L();
    if (!name || !function) return XR_ERROR_VALIDATION_FAILURE;
    const std::string_view n(name);
    if (n == "xrGetInstanceProcAddr") {
        *function = reinterpret_cast<PFN_xrVoidFunction>(&layer_GetInstanceProcAddr);
        return XR_SUCCESS;
    }
    if (!l.next_gipa) { // before xrCreateInstance: nothing below this layer is known yet
        *function = nullptr;
        return XR_ERROR_HANDLE_INVALID;
    }
    if (l.observing && l.instance != XR_NULL_HANDLE) {
        try {
            if (observe_gipa(instance, name, function)) return XR_SUCCESS;
        } catch (...) {
        }
        return l.next_gipa(instance, name, function);
    }
    if (l.active && l.instance != XR_NULL_HANDLE) {
#define VRKNOB_HOOK(x)                                                                                     \
    if (n == "xr" #x) {                                                                                    \
        *function = reinterpret_cast<PFN_xrVoidFunction>(&hook_##x);                                       \
        return XR_SUCCESS;                                                                                 \
    }
        VRKNOB_HOOK(SuggestInteractionProfileBindings)
        VRKNOB_HOOK(AttachSessionActionSets)
        VRKNOB_HOOK(SyncActions)
        VRKNOB_HOOK(WaitFrame)
        VRKNOB_HOOK(DestroySession)
        VRKNOB_HOOK(DestroyInstance)
        VRKNOB_HOOK(CreateAction)
        VRKNOB_HOOK(CreateActionSet)
        VRKNOB_HOOK(DestroyActionSet)
        if (l.next_GetBool && l.next_GetFloat && l.next_GetVec2 && l.next_PollEvent && l.next_GetProfile &&
            l.next_ApplyHaptic) {
            VRKNOB_HOOK(GetActionStateBoolean)
            VRKNOB_HOOK(GetActionStateFloat)
            VRKNOB_HOOK(GetActionStateVector2f)
            VRKNOB_HOOK(PollEvent)
        }
#undef VRKNOB_HOOK
    }
    return l.next_gipa(instance, name, function);
}

} // namespace vrknob::xrlayer

using namespace vrknob::xrlayer;

/// For the plugin (same process): a copy of the current state. See vrknob/xr_bridge.h.
VRKNOB_LAYER_EXPORT int vrknob_xr_get_state(vrknob::XrBridgeState* out) {
    if (!out || out->size != sizeof(vrknob::XrBridgeState) || out->version != vrknob::kXrBridgeVersion) return 0;
    std::lock_guard lk(L().mu);
    *out = L().state;
    return 1;
}

VRKNOB_LAYER_EXPORT XrResult XRAPI_CALL xrNegotiateLoaderApiLayerInterface(const XrNegotiateLoaderInfo* loader,
                                                                          const char* layer_name,
                                                                          XrNegotiateApiLayerRequest* request) {
    if (!loader || !request || loader->structType != XR_LOADER_INTERFACE_STRUCT_LOADER_INFO ||
        loader->structVersion != XR_LOADER_INFO_STRUCT_VERSION || loader->structSize != sizeof(XrNegotiateLoaderInfo) ||
        request->structType != XR_LOADER_INTERFACE_STRUCT_API_LAYER_REQUEST ||
        request->structVersion != XR_API_LAYER_INFO_STRUCT_VERSION ||
        request->structSize != sizeof(XrNegotiateApiLayerRequest))
        return XR_ERROR_INITIALIZATION_FAILED;
    if (loader->minInterfaceVersion > XR_CURRENT_LOADER_API_LAYER_VERSION ||
        loader->maxInterfaceVersion < XR_CURRENT_LOADER_API_LAYER_VERSION || loader->minApiVersion > XR_API_VERSION_1_0)
        return XR_ERROR_INITIALIZATION_FAILED;
    // The manifest's name picks the role: the X-Plane plugin's layer or the MSFS one (same DLL).
    L().msfs_layer = layer_name && std::string_view(layer_name) == kMsfsLayerName;
    request->layerInterfaceVersion = XR_CURRENT_LOADER_API_LAYER_VERSION;
    request->layerApiVersion = XR_API_VERSION_1_0;
    request->getInstanceProcAddr = &layer_GetInstanceProcAddr;
    request->createApiLayerInstance = &layer_CreateApiLayerInstance;
    return XR_SUCCESS;
}
