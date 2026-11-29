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
// Controller buttons (Touch profile): own boolean/vector2 actions on B/Y, A/X, stick click, trigger,
// grip and the thumbstick, read after every xrSyncActions. Inputs VRKnob claims (HandClaims: pressed
// while the grip is held) are hidden from the app: xrGetActionState* for the app's actions bound to
// them report released / zero (or the other hand's state for a both-hands query). The plugin
// configures this with vrknob_xr_configure(); vibrations come through vrknob_xr_haptic().
//
// Rule: never break the app. Every call that carries VRKnob's additions is retried unchanged when
// the runtime rejects it, and the layer then switches itself off (kXrDisabled + status).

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

namespace {

using namespace vrknob;
using namespace vrknob::xrlayer;
namespace fs = std::filesystem;

struct Layer {
    std::mutex mu; ///< guards everything below except the next_* pointers (set once per instance)
    XrBridgeState state{};
    std::FILE* log = nullptr;
    bool active = false; ///< hooks add VRKnob's action set (X-Plane, setup ok, not disabled)
    bool verbose = false; ///< VRKNOB_XR_VERBOSE=1 (plugin setting xr_verbose_log): X-Plane's actions, claims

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

    XrActionSet set = XR_NULL_HANDLE;
    XrAction aim = XR_NULL_HANDLE;
    XrPath hand[2] = {XR_NULL_PATH, XR_NULL_PATH};
    XrPath aim_path[2] = {XR_NULL_PATH, XR_NULL_PATH};
    bool suggested = false; ///< the aim bindings went into at least one profile
    int aim_profiles = 0;   ///< profiles that took the aim bindings
    std::string profiles;   ///< profiles the app suggested

    // Controller inputs (Touch).
    XrAction in_bool[5] = {}; ///< upper, lower, stick click, trigger, grip (= XrInputId 0..4)
    XrAction in_stick = XR_NULL_HANDLE, haptic = XR_NULL_HANDLE;
    XrPath in_path[2][6] = {};    ///< per hand: the five buttons + thumbstick
    XrPath haptic_path[2] = {};
    XrPath touch_profile = XR_NULL_PATH;
    bool inputs_bound = false;    ///< the Touch profile took the input bindings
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

    XrSession session = XR_NULL_HANDLE; ///< session with the own action set attached
    XrSpace hand_space[2] = {XR_NULL_HANDLE, XR_NULL_HANDLE};
    XrSpace view_space = XR_NULL_HANDLE;
    bool attached = false;
    int locate_failures = 0;
};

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
    return {};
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

/// Writes a log line and, with `status`, the bridge's status text. Caller holds L().mu.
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

#define NOTE(...)                                                                                          \
    do {                                                                                                   \
        std::lock_guard lk(L().mu);                                                                        \
        note_locked(true, __VA_ARGS__);                                                                    \
    } while (0)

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

template <class F> bool resolve(F& fn, const char* name) {
    Layer& l = L();
    PFN_xrVoidFunction f = nullptr;
    if (XR_FAILED(l.next_gipa(l.instance, name, &f)) || !f) return false;
    fn = reinterpret_cast<F>(f);
    return true;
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
                     resolve(l.next_CreateAction, "xrCreateAction") &&
                     resolve(l.next_CreateActionSpace, "xrCreateActionSpace") &&
                     resolve(l.next_CreateReferenceSpace, "xrCreateReferenceSpace") &&
                     resolve(l.next_DestroySpace, "xrDestroySpace") && resolve(l.next_LocateSpace, "xrLocateSpace") &&
                     resolve(l.next_GetInstanceProperties, "xrGetInstanceProperties");
    if (!fns) {
        NOTE("setup: the runtime is missing a core OpenXR function; layer inactive");
        return false;
    }
    const bool input_fns = resolve(l.next_GetBool, "xrGetActionStateBoolean") &&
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
    if (XR_SUCCEEDED(r)) {
        XrActionSetCreateInfo ci{};
        ci.type = XR_TYPE_ACTION_SET_CREATE_INFO;
        copy_text(ci.actionSetName, sizeof ci.actionSetName, "vrknob_input");
        copy_text(ci.localizedActionSetName, sizeof ci.localizedActionSetName, "VRKnob input");
        r = l.next_CreateActionSet(instance, &ci, &l.set);
    }
    if (XR_SUCCEEDED(r)) {
        XrActionCreateInfo ai{};
        ai.type = XR_TYPE_ACTION_CREATE_INFO;
        ai.actionType = XR_ACTION_TYPE_POSE_INPUT;
        copy_text(ai.actionName, sizeof ai.actionName, "aim_pose");
        copy_text(ai.localizedActionName, sizeof ai.localizedActionName, "VRKnob pointer");
        ai.countSubactionPaths = 2;
        ai.subactionPaths = l.hand;
        r = l.next_CreateAction(l.set, &ai, &l.aim);
    }
    if (XR_FAILED(r)) {
        NOTE("setup: cannot create the action set (XrResult %d); layer inactive", static_cast<int>(r));
        return false;
    }
    // Controller inputs: optional, the poses work without them.
    bool inputs = input_fns;
    static constexpr const char* hand_names[2] = {"left", "right"};
    static constexpr std::array<const char*, 2> upper{"y", "b"}, lower{"x", "a"};
    for (int h = 0; h < 2 && inputs; ++h) {
        const std::string base = std::string("/user/hand/") + hand_names[h];
        const std::string comps[6] = {base + "/input/" + upper[static_cast<std::size_t>(h)] + "/click",
                                      base + "/input/" + lower[static_cast<std::size_t>(h)] + "/click",
                                      base + "/input/thumbstick/click", base + "/input/trigger/value",
                                      base + "/input/squeeze/value", base + "/input/thumbstick"};
        for (int k = 0; k < 6 && inputs; ++k)
            inputs = XR_SUCCEEDED(l.next_StringToPath(instance, comps[k].c_str(), &l.in_path[h][k]));
        inputs = inputs && XR_SUCCEEDED(l.next_StringToPath(instance, (base + "/output/haptic").c_str(), &l.haptic_path[h]));
    }
    inputs = inputs &&
             XR_SUCCEEDED(l.next_StringToPath(instance, "/interaction_profiles/oculus/touch_controller", &l.touch_profile));
    auto make = [&](XrActionType type, const char* name, const char* label, XrAction* out) {
        XrActionCreateInfo ai{};
        ai.type = XR_TYPE_ACTION_CREATE_INFO;
        ai.actionType = type;
        copy_text(ai.actionName, sizeof ai.actionName, name);
        copy_text(ai.localizedActionName, sizeof ai.localizedActionName, label);
        ai.countSubactionPaths = 2;
        ai.subactionPaths = l.hand;
        return XR_SUCCEEDED(l.next_CreateAction(l.set, &ai, out));
    };
    static constexpr const char* names[5] = {"upper", "lower", "stick_click", "trigger", "grip"};
    for (int k = 0; k < 5 && inputs; ++k)
        inputs = make(XR_ACTION_TYPE_BOOLEAN_INPUT, names[k], names[k], &l.in_bool[k]);
    inputs = inputs && make(XR_ACTION_TYPE_VECTOR2F_INPUT, "thumbstick", "thumbstick", &l.in_stick) &&
             make(XR_ACTION_TYPE_VIBRATION_OUTPUT, "haptic", "VRKnob click", &l.haptic);
    if (!inputs) {
        l.in_stick = l.haptic = XR_NULL_HANDLE;
        for (auto& a : l.in_bool) a = XR_NULL_HANDLE;
        NOTE("setup: no controller input actions; VR controller buttons stay with the app");
    }
    std::lock_guard lk(l.mu);
    l.state.flags |= kXrInstance;
    note_locked(true, "ready in %s; waiting for the app's controller bindings", exe_name().c_str());
    return true;
}

// ---- hooks -----------------------------------------------------------------------------------------

XrResult XRAPI_CALL hook_SuggestInteractionProfileBindings(XrInstance instance,
                                                           const XrInteractionProfileSuggestedBinding* s) {
    Layer& l = L();
    const std::string profile = s ? path_string(s->interactionProfile) : std::string();
    const bool touch = s && l.touch_profile != XR_NULL_PATH && s->interactionProfile == l.touch_profile;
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
    if (touch && l.verbose) { // which X-Plane action reads which Touch input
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
    if (!l.active || !s || !profile_wants_aim(profile)) return l.next_Suggest(instance, s);
    auto bindings = with_aim_bindings(s->suggestedBindings, s->countSuggestedBindings, l.aim,
                                      l.aim_path[0], l.aim_path[1]);
    const std::size_t aim_count = bindings.size();
    if (touch && l.in_stick != XR_NULL_HANDLE) {
        for (int h = 0; h < 2; ++h) {
            for (int k = 0; k < 5; ++k) bindings.push_back({l.in_bool[k], l.in_path[h][k]});
            bindings.push_back({l.in_stick, l.in_path[h][5]});
            bindings.push_back({l.haptic, l.haptic_path[h]});
        }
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
        if (inputs) l.inputs_bound = true;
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

XrResult XRAPI_CALL hook_CreateAction(XrActionSet set, const XrActionCreateInfo* ci, XrAction* action) {
    Layer& l = L();
    const XrResult r = l.next_CreateAction(set, ci, action);
    if (XR_FAILED(r) || !ci || !action) return r;
    bool left = false, right = false;
    for (uint32_t i = 0; i < ci->countSubactionPaths; ++i) {
        left = left || ci->subactionPaths[i] == l.hand[0];
        right = right || ci->subactionPaths[i] == l.hand[1];
    }
    std::lock_guard lk(l.mu);
    Layer::AppAction& a = l.app_actions[*action];
    a.name = ci->actionName;
    a.type = ci->actionType;
    a.has_hands = left && right;
    if (l.verbose)
        note_locked(false, "app action %s (type %d, %u subaction paths%s)", ci->actionName, static_cast<int>(ci->actionType),
                ci->countSubactionPaths, a.has_hands ? ": both hands" : "");
    return r;
}

XrResult XRAPI_CALL hook_PollEvent(XrInstance instance, XrEventDataBuffer* ev) {
    Layer& l = L();
    const XrResult r = l.next_PollEvent(instance, ev);
    if (r == XR_SUCCESS && ev && ev->type == XR_TYPE_EVENT_DATA_INTERACTION_PROFILE_CHANGED) {
        std::lock_guard lk(l.mu);
        l.profile_dirty = true;
    }
    return r;
}

/// The hands' current interaction profiles -> claimable inputs of every app action. Caller: sync hook.
void refresh_profiles(XrSession session) {
    Layer& l = L();
    XrPath prof[2] = {XR_NULL_PATH, XR_NULL_PATH};
    for (int h = 0; h < 2; ++h) {
        XrInteractionProfileState st{};
        st.type = XR_TYPE_INTERACTION_PROFILE_STATE;
        if (XR_SUCCEEDED(l.next_GetProfile(session, l.hand[h], &st))) prof[h] = st.interactionProfile;
    }
    std::vector<std::pair<XrAction, XrPath>> list[2];
    {
        std::lock_guard lk(l.mu);
        l.profile_dirty = false;
        if (prof[0] == l.current_profile[0] && prof[1] == l.current_profile[1]) return;
        l.current_profile[0] = prof[0];
        l.current_profile[1] = prof[1];
        for (int h = 0; h < 2; ++h)
            if (const auto it = l.app_bindings.find(prof[h]); it != l.app_bindings.end()) list[h] = it->second;
    }
    // Path strings outside the lock (xrPathToString goes to the runtime).
    std::vector<std::pair<XrAction, std::string>> paths[2];
    for (int h = 0; h < 2; ++h)
        for (const auto& [a, p] : list[h]) paths[h].emplace_back(a, path_string(p));
    const std::string names[2] = {path_string(prof[0]), path_string(prof[1])};
    std::lock_guard lk(l.mu);
    for (auto& [a, info] : l.app_actions) info.bound[0] = info.bound[1] = 0;
    for (int h = 0; h < 2; ++h)
        for (const auto& [a, path] : paths[h]) {
            const BoundInput b = bound_input(path);
            const auto it = l.app_actions.find(a);
            if (b.hand != h || it == l.app_actions.end()) continue; // a hand's own profile only
            it->second.bound[b.hand] |= 1u << b.input;
        }
    note_locked(false, "current profiles: left %s, right %s", names[0].empty() ? "none" : names[0].c_str(),
                names[1].empty() ? "none" : names[1].c_str());
    for (const auto& [a, info] : l.app_actions)
        if (l.verbose && (info.bound[0] | info.bound[1]))
            note_locked(false, "  app action %s reads claimable inputs left 0x%x, right 0x%x", info.name.c_str(),
                        info.bound[0], info.bound[1]);
}

void destroy_spaces(XrSpace (&spaces)[3]) {
    for (XrSpace s : spaces)
        if (s != XR_NULL_HANDLE) L().next_DestroySpace(s);
}

XrResult XRAPI_CALL hook_AttachSessionActionSets(XrSession session, const XrSessionActionSetsAttachInfo* a) {
    Layer& l = L();
    if (!l.active || !l.suggested || !a) return l.next_Attach(session, a);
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
    // Own spaces for this session: both aim poses and the HMD (VIEW).
    XrSpace spaces[3] = {XR_NULL_HANDLE, XR_NULL_HANDLE, XR_NULL_HANDLE};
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
    std::lock_guard lk(l.mu);
    l.session = session;
    l.hand_space[0] = spaces[0];
    l.hand_space[1] = spaces[1];
    l.view_space = spaces[2];
    l.attached = true;
    l.locate_failures = 0;
    l.state.flags |= kXrActionsReady | kXrAttached;
    l.state.frame = 0;
    note_locked(false, "attached; profiles suggested by the app: %s", l.profiles.c_str());
    note_locked(true, "attached; aim poses bound in %d controller profile(s)", l.aim_profiles);
    return XR_SUCCESS;
}

/// After a successful sync: raw inputs -> claims; pending vibrations.
void after_sync(XrSession session) {
    Layer& l = L();
    bool dirty;
    {
        std::lock_guard lk(l.mu);
        dirty = l.profile_dirty || l.sync_count % 600 == 0;
    }
    if (dirty) refresh_profiles(session);
    std::uint32_t down[2] = {0, 0};
    float sx[2] = {0, 0}, sy[2] = {0, 0};
    bool active = false;
    float threshold[2];
    {
        std::lock_guard lk(l.mu);
        threshold[0] = l.cfg.stick_threshold[0];
        threshold[1] = l.cfg.stick_threshold[1];
    }
    for (int h = 0; h < 2; ++h) {
        for (int k = 0; k < 5; ++k) {
            XrActionStateGetInfo gi{};
            gi.type = XR_TYPE_ACTION_STATE_GET_INFO;
            gi.action = l.in_bool[k];
            gi.subactionPath = l.hand[h];
            XrActionStateBoolean st{};
            st.type = XR_TYPE_ACTION_STATE_BOOLEAN;
            if (XR_SUCCEEDED(l.next_GetBool(session, &gi, &st)) && st.isActive) {
                active = true;
                if (st.currentState) down[h] |= 1u << k;
            }
        }
        XrActionStateGetInfo gi{};
        gi.type = XR_TYPE_ACTION_STATE_GET_INFO;
        gi.action = l.in_stick;
        gi.subactionPath = l.hand[h];
        XrActionStateVector2f st{};
        st.type = XR_TYPE_ACTION_STATE_VECTOR2F;
        if (XR_SUCCEEDED(l.next_GetVec2(session, &gi, &st)) && st.isActive) {
            sx[h] = st.currentState.x;
            sy[h] = st.currentState.y;
            if (std::hypot(sx[h], sy[h]) > threshold[h]) down[h] |= 1u << kXrStick;
        }
    }
    Layer::Pulse pulse[2];
    {
        std::lock_guard lk(l.mu);
        ++l.sync_count;
        if (active && !l.raw_seen) {
            l.raw_seen = true;
            note_locked(false, "controller buttons: reading");
        }
        for (int h = 0; h < 2; ++h) {
            const std::uint32_t before = l.claims[h].claimed();
            HandClaims::Config c;
            c.enabled = l.cfg.enabled[h] != 0;
            c.mapped = l.cfg.mapped[h];
            c.modifier = static_cast<int>(l.cfg.modifier[h]);
            XrBridgeHandInput& in = l.state.input[h];
            l.claims[h].update(down[h], c, in);
            in.stick_x = sx[h];
            in.stick_y = sy[h];
            const std::uint32_t changed = before ^ l.claims[h].claimed();
            for (int k = 0; k < static_cast<int>(kXrInputCount) && changed; ++k)
                if ((changed >> k) & 1u && l.verbose && l.claim_logs < 300) {
                    ++l.claim_logs;
                    note_locked(false, "%s %s: %s", h ? "right" : "left", input_name(k),
                                (l.claims[h].claimed() >> k) & 1u ? "VRKnob's" : "back to the app");
                }
            pulse[h] = l.pulse[h];
            l.pulse[h] = {};
        }
    }
    for (int h = 0; h < 2; ++h) {
        if (pulse[h].seconds <= 0 || l.haptic == XR_NULL_HANDLE) continue;
        XrHapticActionInfo hi{};
        hi.type = XR_TYPE_HAPTIC_ACTION_INFO;
        hi.action = l.haptic;
        hi.subactionPath = l.hand[h];
        XrHapticVibration v{};
        v.type = XR_TYPE_HAPTIC_VIBRATION;
        v.duration = static_cast<XrDuration>(std::llround(static_cast<double>(pulse[h].seconds) * 1e9));
        v.frequency = XR_FREQUENCY_UNSPECIFIED;
        v.amplitude = std::clamp(pulse[h].amplitude, 0.0f, 1.0f);
        const XrResult r = l.next_ApplyHaptic(session, &hi, reinterpret_cast<const XrHapticBaseHeader*>(&v));
        if (XR_FAILED(r)) {
            std::lock_guard lk(l.mu);
            if (l.warn_logs++ < 5) note_locked(false, "xrApplyHapticFeedback failed (XrResult %d)", static_cast<int>(r));
        }
    }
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

/// What the app gets for a query of `info` (under the lock); logs the first query per hand.
struct Plan {
    bool tracked = false;
    Mask mask = Mask::None;
    int other = -1;
};
Plan plan_for(const XrActionStateGetInfo* info) {
    Layer& l = L();
    Plan p;
    if (!l.inputs_bound || !l.attached) return p;
    const auto it = l.app_actions.find(info->action);
    if (it == l.app_actions.end()) return p;
    Layer::AppAction& a = it->second;
    const int sub = info->subactionPath == XR_NULL_PATH ? -1
                    : info->subactionPath == l.hand[0] ? 0
                    : info->subactionPath == l.hand[1] ? 1
                                                       : -2;
    if (sub > -2 && !a.logged_query[sub + 1] && l.verbose) {
        a.logged_query[sub + 1] = true;
        note_locked(false, "probe: app reads %s for %s", a.name.c_str(), sub < 0 ? "both hands" : sub ? "right" : "left");
    }
    if (sub == -2 || !(a.bound[0] | a.bound[1])) return p;
    p.tracked = true;
    const std::uint32_t claimed[2] = {l.claims[0].claimed(), l.claims[1].claimed()};
    p.mask = mask_for(sub, a.bound, claimed, a.has_hands, p.other);
    if (p.mask == Mask::All) {
        // Inputs of this action that VRKnob doesn't claim are hidden too while the claim lasts.
        const int h0 = sub < 0 ? 0 : sub, h1 = sub < 0 ? 1 : sub;
        bool mixed = false;
        for (int h = h0; h <= h1; ++h) mixed = mixed || (a.bound[h] & ~claimed[h]);
        if (mixed && !a.logged_mixed) {
            a.logged_mixed = true;
            note_locked(false, "probe: app action %s also reads inputs VRKnob doesn't use; they are hidden while "
                               "VRKnob holds one",
                        a.name.c_str());
        }
    }
    return p;
}

void finish(const XrActionStateGetInfo* info, float v0, float v1, bool masked, XrBool32& changed,
            XrTime& last_change) {
    Layer& l = L();
    StateTrack& t = l.tracks[{info->action, info->subactionPath}];
    if (t.report(l.sync_count, v0, v1, masked)) {
        changed = t.changed() ? XR_TRUE : XR_FALSE;
        if (changed) last_change = l.last_time;
    }
}

template <class State> State other_hand(XrSession session, const XrActionStateGetInfo* info, int hand, XrStructureType type,
                                        XrResult (*next)(XrSession, const XrActionStateGetInfo*, State*)) {
    XrActionStateGetInfo o = *info;
    o.subactionPath = L().hand[hand];
    State st{};
    st.type = type;
    if (XR_FAILED(next(session, &o, &st))) st = State{};
    return st;
}

XrResult XRAPI_CALL hook_GetActionStateBoolean(XrSession session, const XrActionStateGetInfo* info,
                                               XrActionStateBoolean* st) {
    Layer& l = L();
    const XrResult r = l.next_GetBool(session, info, st);
    if (XR_FAILED(r) || !info || !st) return r;
    std::unique_lock lk(l.mu);
    const Plan p = plan_for(info);
    if (!p.tracked) return r;
    if (p.mask == Mask::OtherHand) {
        lk.unlock();
        const auto o = other_hand<XrActionStateBoolean>(session, info, p.other, XR_TYPE_ACTION_STATE_BOOLEAN, l.next_GetBool);
        lk.lock();
        st->currentState = o.currentState;
    } else if (p.mask == Mask::All) {
        st->currentState = XR_FALSE;
    }
    finish(info, st->currentState ? 1.0f : 0.0f, 0, p.mask != Mask::None, st->changedSinceLastSync, st->lastChangeTime);
    return r;
}

XrResult XRAPI_CALL hook_GetActionStateFloat(XrSession session, const XrActionStateGetInfo* info,
                                             XrActionStateFloat* st) {
    Layer& l = L();
    const XrResult r = l.next_GetFloat(session, info, st);
    if (XR_FAILED(r) || !info || !st) return r;
    std::unique_lock lk(l.mu);
    const Plan p = plan_for(info);
    if (!p.tracked) return r;
    if (p.mask == Mask::OtherHand) {
        lk.unlock();
        const auto o = other_hand<XrActionStateFloat>(session, info, p.other, XR_TYPE_ACTION_STATE_FLOAT, l.next_GetFloat);
        lk.lock();
        st->currentState = o.currentState;
    } else if (p.mask == Mask::All) {
        st->currentState = 0;
    }
    finish(info, st->currentState, 0, p.mask != Mask::None, st->changedSinceLastSync, st->lastChangeTime);
    return r;
}

XrResult XRAPI_CALL hook_GetActionStateVector2f(XrSession session, const XrActionStateGetInfo* info,
                                                XrActionStateVector2f* st) {
    Layer& l = L();
    const XrResult r = l.next_GetVec2(session, info, st);
    if (XR_FAILED(r) || !info || !st) return r;
    std::unique_lock lk(l.mu);
    const Plan p = plan_for(info);
    if (!p.tracked) return r;
    if (p.mask == Mask::OtherHand) {
        lk.unlock();
        const auto o = other_hand<XrActionStateVector2f>(session, info, p.other, XR_TYPE_ACTION_STATE_VECTOR2F, l.next_GetVec2);
        lk.lock();
        st->currentState = o.currentState;
    } else if (p.mask == Mask::All) {
        st->currentState = {0, 0};
    }
    finish(info, st->currentState.x, st->currentState.y, p.mask != Mask::None, st->changedSinceLastSync,
           st->lastChangeTime);
    return r;
}

XrResult XRAPI_CALL hook_WaitFrame(XrSession session, const XrFrameWaitInfo* info, XrFrameState* state) {
    Layer& l = L();
    const XrResult r = l.next_WaitFrame(session, info, state);
    if (XR_FAILED(r) || !state || !l.active) return r;
    XrSpace hand[2], view;
    {
        std::lock_guard lk(l.mu);
        if (!l.attached || session != l.session) return r;
        hand[0] = l.hand_space[0];
        hand[1] = l.hand_space[1];
        view = l.view_space;
    }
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
    XrSpace spaces[3] = {XR_NULL_HANDLE, XR_NULL_HANDLE, XR_NULL_HANDLE};
    {
        std::lock_guard lk(l.mu);
        if (session == l.session) {
            spaces[0] = l.hand_space[0];
            spaces[1] = l.hand_space[1];
            spaces[2] = l.view_space;
            l.hand_space[0] = l.hand_space[1] = l.view_space = XR_NULL_HANDLE;
            l.session = XR_NULL_HANDLE;
            l.attached = false;
            l.state.flags &= ~(kXrAttached | kXrSessionRunning | kXrInputsReady);
            l.state.hand_valid[0] = l.state.hand_valid[1] = 0;
            l.claims[0].reset();
            l.claims[1].reset();
            l.tracks.clear();
            l.current_profile[0] = l.current_profile[1] = XR_NULL_PATH;
            l.profile_dirty = true;
            note_locked(true, "session ended");
        }
    }
    destroy_spaces(spaces);
    return l.next_DestroySession(session);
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
    l.in_stick = l.haptic = XR_NULL_HANDLE;
    for (auto& a : l.in_bool) a = XR_NULL_HANDLE;
    l.app_actions.clear();
    l.app_bindings.clear();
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
    const XrResult r = li->nextInfo->nextCreateApiLayerInstance(info, &next_li, instance);
    if (XR_FAILED(r)) return r;
    std::string exe = exe_name();
    std::transform(exe.begin(), exe.end(), exe.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    // Only X-Plane: the variables that enable the layer are inherited by child processes.
    // VRKNOB_XR_ANY_PROCESS=1: unit tests (tests/test_xr_layer.cpp) drive the layer from their own process.
    const char* any = std::getenv("VRKNOB_XR_ANY_PROCESS");
    const bool xplane = exe.starts_with("x-plane") || (any && std::string_view(any) == "1");
    const char* verbose = std::getenv("VRKNOB_XR_VERBOSE");
    L().verbose = verbose && std::string_view(verbose) == "1";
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
    if (!xplane) note_locked(false, "not X-Plane (%s): pass-through only", exe.c_str());
    else if (info && L().verbose) {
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

} // namespace

/// For the plugin (same process): a copy of the current state. See vrknob/xr_bridge.h.
VRKNOB_LAYER_EXPORT int vrknob_xr_get_state(vrknob::XrBridgeState* out) {
    if (!out || out->size != sizeof(vrknob::XrBridgeState) || out->version != vrknob::kXrBridgeVersion) return 0;
    std::lock_guard lk(L().mu);
    *out = L().state;
    return 1;
}

/// For the plugin: which inputs VRKnob takes (vrknob/xr_bridge.h). Returns 1 if accepted.
VRKNOB_LAYER_EXPORT int vrknob_xr_configure(const vrknob::XrBridgeConfig* cfg) {
    if (!cfg || cfg->size != sizeof(vrknob::XrBridgeConfig) || cfg->version != vrknob::kXrBridgeVersion) return 0;
    std::lock_guard lk(L().mu);
    L().cfg = *cfg;
    return 1;
}

/// For the plugin: a vibration on `hand`, sent at the next xrSyncActions (the strongest / longest
/// request since the last one wins).
VRKNOB_LAYER_EXPORT int vrknob_xr_haptic(int hand, float amplitude, float seconds) {
    if (hand < 0 || hand > 1 || !(seconds > 0)) return 0;
    std::lock_guard lk(L().mu);
    auto& p = L().pulse[hand];
    p.amplitude = std::max(p.amplitude, amplitude);
    p.seconds = std::max(p.seconds, seconds);
    return L().inputs_bound ? 1 : 0;
}

VRKNOB_LAYER_EXPORT XrResult XRAPI_CALL xrNegotiateLoaderApiLayerInterface(const XrNegotiateLoaderInfo* loader,
                                                                          const char* /*layer_name*/,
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
    request->layerInterfaceVersion = XR_CURRENT_LOADER_API_LAYER_VERSION;
    request->layerApiVersion = XR_API_VERSION_1_0;
    request->getInstanceProcAddr = &layer_GetInstanceProcAddr;
    request->createApiLayerInstance = &layer_CreateApiLayerInstance;
    return XR_SUCCESS;
}
