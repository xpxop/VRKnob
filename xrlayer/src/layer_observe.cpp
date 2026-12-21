// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop
// MSFS role of VRKnob's OpenXR layer (MSFS 2024, project_plan.md §8 M4): observe mode (S1, S1b),
// gaze aim (S2), the gaze hand toggle (S2b) and the aim lock (S3).
//
// The layer is loaded under the name XR_APILAYER_VRKNOB_msfs into Microsoft Flight Simulator.
// Gaze aim (S2): when the app locates the gaze hand's aim space (an action space of that hand whose
// action is bound to <hand>/input/aim/pose), the layer answers with a ray from the head instead
// (gaze_aim_pose(): a little below the eyes, aimed at the head's point), located for the same time
// in the same base space through VRKnob's own VIEW space. If the head can't be located, the app gets
// its real pose. MSFS's laser, highlight and actuation then follow the head; the hand's grip pose
// and buttons stay real. Settings: GazeAimSettings (environment, VRKNOB_MSFS_GAZE*, VRKNOB_MSFS_TOGGLE*).
// Gaze hand toggle (S2b): a long press (LongPress) of the app's own toggle action (default
// thumbstick_click, read from the app's xrGetActionStateBoolean results; nothing is hidden from the
// app) moves the gaze to that hand; both hands together switch the gaze on/off. Confirmed with a
// vibration through the app's own haptic action: one pulse on the new gaze hand, two on both when off.
// Aim lock (S3): when the app reads one of the lock inputs (GazeAimSettings::lock_inputs, e.g. A/B,
// trigger, stick) in use on the gaze hand, the head ray of that moment is frozen in VRKnob's own
// LOCAL space (AimLock) and returned for every locate of the gaze hand's aim, in whatever base the
// app asks, until no lock input was used for lock_s. A hand switch or a recentre releases it.
// Everything else changes nothing: every hook calls the runtime first, passes its result back
// unchanged and only writes what the app did into VRKnob_xr.log (next to the DLL):
//   - the instance (app, API version, extensions), runtime, system;
//   - every OpenXR function the app asks for (once);
//   - action sets, actions, suggested bindings per controller profile, attach, active sets;
//   - action and reference spaces, and which space the app locates against which (first time, then a
//     summary every 10 s with the latest pose and calls per frame);
//   - input changes per action and hand (coarse steps, so turning a knob doesn't flood the log);
//   - session states, controller profile changes, recentering, haptics;
//   - frames per second.
// S1b (the first MSFS log showed hand poses located only in the first 10 s):
//   - the OpenXR environment: layers below VRKnob, XR_* variables, implicit layers in the registry
//     and XR modules in the process (layers above VRKnob answer calls before they reach it);
//   - calls per function in every summary, functions that stopped being called, failed calls,
//     the threads that call each function, spaces destroyed, located pairs that pause and resume,
//     the composition layers of xrEndFrame, function pointers fetched again after the first frame.
// The log stops adding detail lines after kMaxDetail lines; summaries continue.
// VRKNOB_XR_SUMMARY_S overrides the summary interval (tests: 0 = every frame).

#include "layer_state.h"

#include <set>
#include <thread>
#include <unordered_map>
#ifdef _WIN32
#include <tlhelp32.h>
#endif

namespace vrknob::xrlayer {

namespace {

constexpr int kMaxDetail = 30000;
constexpr double kSummarySeconds = 10.0;

struct Located {
    std::uint64_t count = 0, window = 0;
    XrPosef pose{};
    XrSpaceLocationFlags flags = 0;
    bool paused = false; ///< a summary reported it as not located; logged again when it resumes
};

/// Calls of one hooked function.
struct Calls {
    std::uint64_t total = 0, window = 0, failed = 0, window_failed = 0;
    int last_fail = 0;
    bool quiet = false;                  ///< reported as no longer called
    std::set<unsigned long long> threads; ///< calling threads
    std::set<int> fail_codes;             ///< failure codes logged once each
};

struct Obs {
    // Next functions (nullptr = the runtime doesn't have it; the hook isn't offered).
    PFN_xrGetSystem GetSystem = nullptr;
    PFN_xrGetSystemProperties GetSystemProperties = nullptr;
    PFN_xrCreateSession CreateSession = nullptr;
    PFN_xrBeginSession BeginSession = nullptr;
    PFN_xrEndSession EndSession = nullptr;
    PFN_xrDestroySession DestroySession = nullptr;
    PFN_xrDestroyInstance DestroyInstance = nullptr;
    PFN_xrPollEvent PollEvent = nullptr;
    PFN_xrCreateActionSet CreateActionSet = nullptr;
    PFN_xrCreateAction CreateAction = nullptr;
    PFN_xrSuggestInteractionProfileBindings Suggest = nullptr;
    PFN_xrAttachSessionActionSets Attach = nullptr;
    PFN_xrSyncActions Sync = nullptr;
    PFN_xrGetActionStateBoolean GetBool = nullptr;
    PFN_xrGetActionStateFloat GetFloat = nullptr;
    PFN_xrGetActionStateVector2f GetVec2 = nullptr;
    PFN_xrGetActionStatePose GetPose = nullptr;
    PFN_xrApplyHapticFeedback ApplyHaptic = nullptr;
    PFN_xrGetCurrentInteractionProfile GetProfile = nullptr;
    PFN_xrCreateActionSpace CreateActionSpace = nullptr;
    PFN_xrCreateReferenceSpace CreateReferenceSpace = nullptr;
    PFN_xrDestroySpace DestroySpace = nullptr;
    PFN_xrLocateSpace LocateSpace = nullptr;
    PFN_xrLocateSpaces LocateSpaces = nullptr;       ///< OpenXR 1.1
    PFN_xrLocateSpacesKHR LocateSpacesKHR = nullptr; ///< XR_KHR_locate_spaces
    PFN_xrLocateViews LocateViews = nullptr;
    PFN_xrWaitFrame WaitFrame = nullptr;
    PFN_xrBeginFrame BeginFrame = nullptr;
    PFN_xrEndFrame EndFrame = nullptr;
    PFN_xrStopHapticFeedback StopHaptic = nullptr;
    PFN_xrDestroyAction DestroyAction = nullptr;
    PFN_xrDestroyActionSet DestroyActionSet = nullptr;

    int detail = 0;
    bool capped = false;
    double summary_s = kSummarySeconds;
    std::set<std::string> requested;   ///< markers ("used xrLocateSpaces")
    std::map<std::string, int> asks;   ///< function name -> times the app asked for it
    std::map<std::string_view, Calls> calls; ///< hooked function -> calls
    std::string frame_layers;          ///< composition layers of the last xrEndFrame
    int frame_layer_changes = 0;

    // Gaze aim (S2).
    GazeAimSettings gaze{};
    std::map<XrAction, std::set<std::string>> bound; ///< action -> input paths suggested for it (all profiles)
    struct ActionSpace {
        XrSession session = XR_NULL_HANDLE;
        XrAction action = XR_NULL_HANDLE;
        std::string hand; ///< subaction path ("" = none)
    };
    std::map<XrSpace, ActionSpace> action_spaces;
    std::map<XrSpace, int> aim_hand;         ///< -1 no aim space, 0 left, 1 right (decided at the first locate)
    std::map<XrSession, XrSpace> own_view;   ///< VRKnob's VIEW space per session
    // Gaze hand toggle (S2b).
    GazeHand now{};                          ///< current gaze hand and on/off
    LongPress press;
    XrPath hand_path[2] = {XR_NULL_PATH, XR_NULL_PATH};
    std::set<XrAction> toggle_actions;       ///< the app's actions named like GazeAimSettings::toggle
    bool toggle_down[2] = {false, false};    ///< their last state per hand, as the app read it
    std::set<XrAction> haptic_actions;       ///< the app's vibration actions with subaction paths
    struct Pulse {
        double t;
        int hand;
    };
    std::vector<Pulse> pulses;               ///< confirmation vibrations to send
    bool told_no_haptic = false, told_haptic_fail = false;
    // Aim lock (S3).
    AimLock lock;
    std::set<XrAction> lock_actions;                      ///< the app's actions named in lock_inputs
    std::map<std::pair<XrAction, XrPath>, bool> lock_use; ///< in use on the gaze hand, as the app read it
    std::string lock_by;                                  ///< the input that started the lock (log)
    std::map<XrSession, XrSpace> own_local;               ///< VRKnob's LOCAL space per session
    bool frozen_valid = false;
    XrPosef frozen{};                                     ///< the frozen aim in own_local
    XrSession frozen_session = XR_NULL_HANDLE;
    double lock_start = 0;
    std::uint64_t window_locks = 0, window_locked_frames = 0;
    std::chrono::steady_clock::time_point t0{};
    std::uint64_t gaze_replaced = 0, gaze_fallbacks = 0, window_replaced = 0, window_fallbacks = 0;
    bool told_relative = false, told_locate_spaces = false;
    std::map<XrActionSet, std::string> sets;
    std::map<XrAction, std::string> actions; ///< "set/action"
    std::map<XrSpace, std::string> spaces;
    std::map<std::string, int> space_creates; ///< per description (spaces recreated every frame)
    std::map<std::pair<XrSpace, XrSpace>, Located> located;
    std::map<std::pair<XrAction, XrPath>, std::pair<int, int>> last_step; ///< logged step per action/hand
    std::map<std::pair<XrAction, XrPath>, int> last_active;               ///< -1 = not queried yet
    std::map<XrPath, XrPath> profile_of;                                  ///< current profile per hand
    std::string active_sets;
    std::map<std::pair<XrAction, XrPath>, int> haptics;
    XrSpace views_base = XR_NULL_HANDLE;
    XrPosef view_pose[2]{};
    bool views_valid = false;
    std::uint64_t frames = 0, window_frames = 0;
    std::chrono::steady_clock::time_point window_start{};
};

Obs& O() {
    static Obs o;
    return o;
}

/// A detail line (caller holds L().mu); stops after kMaxDetail lines.
void detail(const char* fmt, ...) {
    Obs& o = O();
    if (o.detail >= kMaxDetail) {
        if (!o.capped) {
            o.capped = true;
            note_locked(false, "observe: %d detail lines written; only summaries from now on", kMaxDetail);
        }
        return;
    }
    ++o.detail;
    char text[480];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(text, sizeof text, fmt, ap);
    va_end(ap);
    note_locked(false, "%s", text);
}

unsigned long long thread_id() {
#ifdef _WIN32
    return GetCurrentThreadId();
#else
    return static_cast<unsigned long long>(std::hash<std::thread::id>{}(std::this_thread::get_id()));
#endif
}

/// One call of a hooked function (caller holds L().mu): counts it, logs the first call from each
/// thread and the first failure with each result code.
void count_call(std::string_view fn, XrResult r) {
    Calls& c = O().calls[fn];
    ++c.total;
    ++c.window;
    if (c.quiet) {
        c.quiet = false;
        detail("calls: %.*s is called again", static_cast<int>(fn.size()), fn.data());
    }
    if (c.threads.size() < 8 && c.threads.insert(thread_id()).second)
        detail("thread: %.*s called on thread %llu%s", static_cast<int>(fn.size()), fn.data(), thread_id(),
               c.threads.size() > 1 ? " (another thread)" : "");
    if (XR_FAILED(r)) {
        ++c.failed;
        ++c.window_failed;
        c.last_fail = static_cast<int>(r);
        if (c.fail_codes.insert(c.last_fail).second)
            detail("fail: %.*s returned XrResult %d (first time; call %llu)", static_cast<int>(fn.size()), fn.data(),
                   c.last_fail, static_cast<unsigned long long>(c.total));
    }
}

/// A summary line with a list, split so that no line exceeds the log's line length.
void note_list(const char* prefix, const std::vector<std::string>& items) {
    std::string line;
    for (const std::string& item : items) {
        if (!line.empty() && line.size() + item.size() > 380) {
            note_locked(false, "%s%s", prefix, line.c_str());
            line.clear();
        }
        if (!line.empty()) line += ", ";
        line += item;
    }
    if (!line.empty()) note_locked(false, "%s%s", prefix, line.c_str());
}

std::string hand_of(XrPath p) {
    const std::string s = path_string(p);
    return s.empty() ? std::string("(no subaction path)") : s;
}

const char* hand_name(int hand) {
    return hand == 0 ? "/user/hand/left" : "/user/hand/right";
}

std::string action_name(XrAction a) {
    const auto it = O().actions.find(a);
    return it != O().actions.end() ? it->second : std::string("?");
}

std::string space_name(XrSpace s) {
    const auto it = O().spaces.find(s);
    return it != O().spaces.end() ? it->second : std::string("space?");
}

const char* reference_name(XrReferenceSpaceType t) {
    switch (t) {
    case XR_REFERENCE_SPACE_TYPE_VIEW: return "VIEW";
    case XR_REFERENCE_SPACE_TYPE_LOCAL: return "LOCAL";
    case XR_REFERENCE_SPACE_TYPE_STAGE: return "STAGE";
    case XR_REFERENCE_SPACE_TYPE_LOCAL_FLOOR: return "LOCAL_FLOOR";
    default: return "other";
    }
}

const char* state_name(XrSessionState s) {
    switch (s) {
    case XR_SESSION_STATE_IDLE: return "IDLE";
    case XR_SESSION_STATE_READY: return "READY";
    case XR_SESSION_STATE_SYNCHRONIZED: return "SYNCHRONIZED";
    case XR_SESSION_STATE_VISIBLE: return "VISIBLE";
    case XR_SESSION_STATE_FOCUSED: return "FOCUSED";
    case XR_SESSION_STATE_STOPPING: return "STOPPING";
    case XR_SESSION_STATE_LOSS_PENDING: return "LOSS_PENDING";
    case XR_SESSION_STATE_EXITING: return "EXITING";
    default: return "?";
    }
}

/// One located pose (caller holds L().mu).
void record_location(XrSpace space, XrSpace base, const XrSpaceLocation* loc) {
    Located& e = O().located[{space, base}];
    if (e.count == 0)
        detail("locate: %s in %s (first time)", space_name(space).c_str(), space_name(base).c_str());
    if (e.paused) {
        e.paused = false;
        detail("locate: %s in %s again (after a pause)", space_name(space).c_str(), space_name(base).c_str());
    }
    ++e.count;
    ++e.window;
    if (loc) {
        e.pose = loc->pose;
        e.flags = loc->locationFlags;
    }
}

/// An input value from xrGetActionState* (caller holds L().mu): logs the first query of each
/// action/hand, and changes of activity or of the coarse value step.
void record_input(const XrActionStateGetInfo* info, bool active, float a, float b, const char* text) {
    if (!info) return;
    Obs& o = O();
    const std::pair key{info->action, info->subactionPath};
    auto [act, fresh] = o.last_active.try_emplace(key, -1);
    const std::pair step{value_step(a), value_step(b)};
    if (fresh) detail("query: %s for %s", action_name(info->action).c_str(), hand_of(info->subactionPath).c_str());
    const auto it = o.last_step.find(key);
    const bool step_changed = it == o.last_step.end() || it->second != step;
    if (act->second != (active ? 1 : 0) || (active && step_changed)) {
        detail("input: %s [%s] %s %s", action_name(info->action).c_str(), hand_of(info->subactionPath).c_str(),
               active ? "active" : "inactive", active ? text : "");
        act->second = active ? 1 : 0;
        o.last_step[key] = step;
    }
}

/// Every kSummarySeconds (caller holds L().mu): frame rate, located spaces, views.
void maybe_summary() {
    Obs& o = O();
    const auto now = std::chrono::steady_clock::now();
    if (o.window_start == std::chrono::steady_clock::time_point{}) o.window_start = now;
    const double secs = std::chrono::duration<double>(now - o.window_start).count();
    if (secs < o.summary_s) return;
    const double frames = static_cast<double>(o.window_frames);
    note_locked(false, "summary: %.1f frames/s (%llu frames in total)", secs > 0 ? frames / secs : 0.0,
                static_cast<unsigned long long>(o.frames));
    std::vector<std::string> called, stopped;
    for (auto& [fn, c] : o.calls) {
        if (c.window > 0) {
            std::string item = std::string(fn) + " " + std::to_string(c.window);
            if (c.window_failed > 0)
                item += " (" + std::to_string(c.window_failed) + " failed, last " + std::to_string(c.last_fail) + ")";
            called.push_back(std::move(item));
        } else if (!c.quiet && c.total >= 100) { // per-frame functions, not one-time setup calls
            c.quiet = true;
            stopped.push_back(std::string(fn) + " (" + std::to_string(c.total) + " calls before)");
        }
        c.window = 0;
        c.window_failed = 0;
    }
    note_list("summary:   calls: ", called);
    note_list("summary:   no longer called: ", stopped);
    if (o.window_replaced > 0 || o.window_fallbacks > 0)
        note_locked(false, "summary:   gaze aim: %llu poses replaced, %llu real poses (head not located)",
                    static_cast<unsigned long long>(o.window_replaced),
                    static_cast<unsigned long long>(o.window_fallbacks));
    o.window_replaced = 0;
    o.window_fallbacks = 0;
    if (o.window_locks > 0 || o.window_locked_frames > 0)
        note_locked(false, "summary:   lock: %llu new, locked in %.0f%% of the frames",
                    static_cast<unsigned long long>(o.window_locks),
                    frames > 0 ? 100.0 * static_cast<double>(o.window_locked_frames) / frames : 0.0);
    o.window_locks = 0;
    o.window_locked_frames = 0;
    for (auto& [k, e] : o.located) {
        if (e.window == 0) {
            if (!e.paused) {
                e.paused = true;
                note_locked(false, "summary:   %s in %s: not located since the last summary (%llu times before)",
                            space_name(k.first).c_str(), space_name(k.second).c_str(),
                            static_cast<unsigned long long>(e.count));
            }
            continue;
        }
        note_locked(false, "summary:   %s in %s: %.1f per frame, flags 0x%llx, %s", space_name(k.first).c_str(),
                    space_name(k.second).c_str(), frames > 0 ? static_cast<double>(e.window) / frames : 0.0,
                    static_cast<unsigned long long>(e.flags), pose_text(e.pose).c_str());
        e.window = 0;
    }
    if (o.views_valid)
        note_locked(false, "summary:   views in %s: left %s, right %s", space_name(o.views_base).c_str(),
                    pose_text(o.view_pose[0]).c_str(), pose_text(o.view_pose[1]).c_str());
    o.window_frames = 0;
    o.window_start = now;
}

// ---- hooks: the runtime first, then the log; results unchanged -------------------------------------

void release_lock(const char* why);

XrResult XRAPI_CALL obs_GetSystem(XrInstance instance, const XrSystemGetInfo* gi, XrSystemId* id) {
    const XrResult r = O().GetSystem(instance, gi, id);
    {
        std::lock_guard lk(L().mu);
        count_call("xrGetSystem", r);
    }
    if (XR_SUCCEEDED(r) && id && O().GetSystemProperties) {
        XrSystemProperties p{};
        p.type = XR_TYPE_SYSTEM_PROPERTIES;
        if (XR_SUCCEEDED(O().GetSystemProperties(instance, *id, &p))) {
            std::lock_guard lk(L().mu);
            detail("system: %s (vendor %u), orientation tracking %u, position tracking %u", p.systemName, p.vendorId,
                   p.trackingProperties.orientationTracking, p.trackingProperties.positionTracking);
        }
    }
    return r;
}

XrResult XRAPI_CALL obs_CreateSession(XrInstance instance, const XrSessionCreateInfo* ci, XrSession* session) {
    const XrResult r = O().CreateSession(instance, ci, session);
    std::lock_guard lk(L().mu);
    count_call("xrCreateSession", r);
    const int graphics = ci && ci->next ? static_cast<int>(static_cast<const XrBaseInStructure*>(ci->next)->type) : 0;
    detail("session created (XrResult %d, graphics binding type %d)", static_cast<int>(r), graphics);
    return r;
}

XrResult XRAPI_CALL obs_BeginSession(XrSession session, const XrSessionBeginInfo* bi) {
    const XrResult r = O().BeginSession(session, bi);
    std::lock_guard lk(L().mu);
    count_call("xrBeginSession", r);
    detail("session begun (XrResult %d, view configuration %d)", static_cast<int>(r),
           bi ? static_cast<int>(bi->primaryViewConfigurationType) : -1);
    return r;
}

XrResult XRAPI_CALL obs_EndSession(XrSession session) {
    const XrResult r = O().EndSession(session);
    std::lock_guard lk(L().mu);
    count_call("xrEndSession", r);
    detail("session ended (XrResult %d)", static_cast<int>(r));
    return r;
}

XrResult XRAPI_CALL obs_DestroySession(XrSession session) {
    const XrResult r = O().DestroySession(session);
    std::lock_guard lk(L().mu);
    count_call("xrDestroySession", r);
    maybe_summary();
    detail("session destroyed");
    O().located.clear();
    O().views_valid = false;
    // The runtime destroyed the session's spaces with it (VRKnob's VIEW space included).
    O().own_view.erase(session);
    O().own_local.erase(session);
    release_lock("session ended");
    for (auto it = O().action_spaces.begin(); it != O().action_spaces.end();) {
        if (it->second.session == session) {
            O().aim_hand.erase(it->first);
            O().spaces.erase(it->first);
            it = O().action_spaces.erase(it);
        } else {
            ++it;
        }
    }
    return r;
}

XrResult XRAPI_CALL obs_DestroyInstance(XrInstance instance) {
    const XrResult r = O().DestroyInstance(instance);
    std::lock_guard lk(L().mu);
    note_locked(false, "observe: instance destroyed after %llu frames",
                static_cast<unsigned long long>(O().frames));
    L().observing = false;
    L().instance = XR_NULL_HANDLE;
    O() = Obs{};
    return r;
}

XrResult XRAPI_CALL obs_PollEvent(XrInstance instance, XrEventDataBuffer* ev) {
    const XrResult r = O().PollEvent(instance, ev);
    {
        std::lock_guard lk(L().mu);
        count_call("xrPollEvent", r);
    }
    if (r != XR_SUCCESS || !ev) return r;
    XrSession profile_session = XR_NULL_HANDLE;
    {
        std::lock_guard lk(L().mu);
        switch (ev->type) {
        case XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED: {
            const auto* e = reinterpret_cast<const XrEventDataSessionStateChanged*>(ev);
            detail("event: session state %s", state_name(e->state));
            break;
        }
        case XR_TYPE_EVENT_DATA_INTERACTION_PROFILE_CHANGED:
            profile_session = reinterpret_cast<const XrEventDataInteractionProfileChanged*>(ev)->session;
            detail("event: interaction profile changed");
            break;
        case XR_TYPE_EVENT_DATA_REFERENCE_SPACE_CHANGE_PENDING: {
            const auto* e = reinterpret_cast<const XrEventDataReferenceSpaceChangePending*>(ev);
            detail("event: %s space change pending (recentre?), pose valid %u, %s",
                   reference_name(e->referenceSpaceType), e->poseValid, pose_text(e->poseInPreviousSpace).c_str());
            release_lock("the runtime recentred");
            break;
        }
        default: detail("event: type %d", static_cast<int>(ev->type)); break;
        }
    }
    // The runtime's answer, read the same way the app reads it (no change to the app's state).
    if (profile_session != XR_NULL_HANDLE && O().GetProfile) {
        for (const char* hand : {"/user/hand/left", "/user/hand/right"}) {
            XrPath p = XR_NULL_PATH;
            if (XR_FAILED(L().next_StringToPath(instance, hand, &p))) continue;
            XrInteractionProfileState st{};
            st.type = XR_TYPE_INTERACTION_PROFILE_STATE;
            if (XR_FAILED(O().GetProfile(profile_session, p, &st))) continue;
            const std::string profile = path_string(st.interactionProfile);
            std::lock_guard lk(L().mu);
            detail("  current profile %s: %s", hand, profile.empty() ? "(none)" : profile.c_str());
        }
    }
    return r;
}

XrResult XRAPI_CALL obs_CreateActionSet(XrInstance instance, const XrActionSetCreateInfo* ci, XrActionSet* set) {
    const XrResult r = O().CreateActionSet(instance, ci, set);
    std::lock_guard lk(L().mu);
    count_call("xrCreateActionSet", r);
    if (XR_FAILED(r) || !ci || !set) return r;
    O().sets[*set] = ci->actionSetName;
    detail("action set %s (\"%s\", priority %u)", ci->actionSetName, ci->localizedActionSetName, ci->priority);
    return r;
}

XrResult XRAPI_CALL obs_CreateAction(XrActionSet set, const XrActionCreateInfo* ci, XrAction* action) {
    const XrResult r = O().CreateAction(set, ci, action);
    std::string subs;
    for (uint32_t i = 0; ci && XR_SUCCEEDED(r) && i < ci->countSubactionPaths; ++i)
        add_word(subs, path_string(ci->subactionPaths[i]));
    std::lock_guard lk(L().mu);
    count_call("xrCreateAction", r);
    if (XR_FAILED(r) || !ci || !action) return r;
    const auto it = O().sets.find(set);
    const std::string name = (it != O().sets.end() ? it->second : std::string("?")) + "/" + ci->actionName;
    O().actions[*action] = name;
    detail("action %s (\"%s\", type %d, subaction paths: %s)", name.c_str(), ci->localizedActionName,
           static_cast<int>(ci->actionType), subs.empty() ? "none" : subs.c_str());
    const GazeAimSettings& g = O().gaze;
    if (g.on && !g.toggle.empty() && g.toggle == ci->actionName && ci->actionType == XR_ACTION_TYPE_BOOLEAN_INPUT) {
        O().toggle_actions.insert(*action);
        detail("gaze aim: %s is the toggle (long press %.1f s)", name.c_str(), g.toggle_s);
    }
    if (g.on && ci->actionType == XR_ACTION_TYPE_VIBRATION_OUTPUT && ci->countSubactionPaths > 0)
        O().haptic_actions.insert(*action);
    if (g.on && g.lock_s > 0 &&
        std::find(g.lock_inputs.begin(), g.lock_inputs.end(), std::string(ci->actionName)) != g.lock_inputs.end() &&
        (ci->actionType == XR_ACTION_TYPE_BOOLEAN_INPUT || ci->actionType == XR_ACTION_TYPE_FLOAT_INPUT ||
         ci->actionType == XR_ACTION_TYPE_VECTOR2F_INPUT)) {
        O().lock_actions.insert(*action);
        detail("lock: %s locks the aim", name.c_str());
    }
    return r;
}

XrResult XRAPI_CALL obs_Suggest(XrInstance instance, const XrInteractionProfileSuggestedBinding* s) {
    const XrResult r = O().Suggest(instance, s);
    {
        std::lock_guard lk(L().mu);
        count_call("xrSuggestInteractionProfileBindings", r);
    }
    if (!s) return r;
    const std::string profile = path_string(s->interactionProfile);
    std::vector<std::pair<XrAction, std::string>> list;
    for (uint32_t i = 0; i < s->countSuggestedBindings; ++i)
        list.emplace_back(s->suggestedBindings[i].action, path_string(s->suggestedBindings[i].binding));
    std::lock_guard lk(L().mu);
    detail("bindings for %s: %u, XrResult %d", profile.c_str(), s->countSuggestedBindings, static_cast<int>(r));
    for (const auto& [a, path] : list) {
        detail("  binding %s <- %s", action_name(a).c_str(), path.c_str());
        if (XR_SUCCEEDED(r)) O().bound[a].insert(path);
    }
    return r;
}

XrResult XRAPI_CALL obs_Attach(XrSession session, const XrSessionActionSetsAttachInfo* a) {
    const XrResult r = O().Attach(session, a);
    std::lock_guard lk(L().mu);
    count_call("xrAttachSessionActionSets", r);
    std::string names;
    for (uint32_t i = 0; a && i < a->countActionSets; ++i) {
        const auto it = O().sets.find(a->actionSets[i]);
        add_word(names, it != O().sets.end() ? it->second : std::string("?"));
    }
    detail("attached action sets: %s (XrResult %d)", names.c_str(), static_cast<int>(r));
    return r;
}

XrResult XRAPI_CALL obs_Sync(XrSession session, const XrActionsSyncInfo* s) {
    const XrResult r = O().Sync(session, s);
    {
        std::lock_guard lk(L().mu);
        count_call("xrSyncActions", r);
    }
    if (!s) return r;
    std::string names;
    for (uint32_t i = 0; i < s->countActiveActionSets; ++i) {
        const auto it = O().sets.find(s->activeActionSets[i].actionSet);
        std::string n = it != O().sets.end() ? it->second : std::string("?");
        if (s->activeActionSets[i].subactionPath != XR_NULL_PATH)
            n += "@" + path_string(s->activeActionSets[i].subactionPath);
        add_word(names, n);
    }
    std::lock_guard lk(L().mu);
    if (names != O().active_sets) {
        O().active_sets = names;
        detail("sync: active action sets %s (XrResult %d)", names.c_str(), static_cast<int>(r));
    }
    return r;
}

/// A lock input as the app read it (caller holds L().mu): in use on the gaze hand when pressed or
/// deflected by >= 0.5.
void note_lock_input(const XrActionStateGetInfo* info, bool active, float magnitude) {
    Obs& o = O();
    if (!info || !o.lock_actions.contains(info->action) || !o.now.on) return;
    if (info->subactionPath == XR_NULL_PATH || info->subactionPath != o.hand_path[o.now.hand]) return;
    const bool use = active && magnitude >= 0.5f;
    bool& was = o.lock_use[{info->action, info->subactionPath}];
    if (use && !was && !o.lock.locked()) o.lock_by = action_name(info->action);
    was = use;
}

XrResult XRAPI_CALL obs_GetBool(XrSession session, const XrActionStateGetInfo* info, XrActionStateBoolean* st) {
    const XrResult r = O().GetBool(session, info, st);
    std::lock_guard lk(L().mu);
    count_call("xrGetActionStateBoolean", r);
    if (XR_FAILED(r) || !st) return r;
    const float v = st->currentState ? 1.0f : 0.0f;
    record_input(info, st->isActive != XR_FALSE, v, 0, st->currentState ? "pressed" : "released");
    Obs& o = O();
    if (info && o.toggle_actions.contains(info->action)) {
        for (int h = 0; h < 2; ++h)
            if (info->subactionPath == o.hand_path[h]) o.toggle_down[h] = st->isActive && st->currentState;
    }
    note_lock_input(info, st->isActive != XR_FALSE, st->currentState ? 1.0f : 0.0f);
    return r;
}

XrResult XRAPI_CALL obs_GetFloat(XrSession session, const XrActionStateGetInfo* info, XrActionStateFloat* st) {
    const XrResult r = O().GetFloat(session, info, st);
    std::lock_guard lk(L().mu);
    count_call("xrGetActionStateFloat", r);
    if (XR_FAILED(r) || !st) return r;
    char text[32];
    std::snprintf(text, sizeof text, "%.2f", st->currentState);
    record_input(info, st->isActive != XR_FALSE, st->currentState, 0, text);
    note_lock_input(info, st->isActive != XR_FALSE, std::fabs(st->currentState));
    return r;
}

XrResult XRAPI_CALL obs_GetVec2(XrSession session, const XrActionStateGetInfo* info, XrActionStateVector2f* st) {
    const XrResult r = O().GetVec2(session, info, st);
    std::lock_guard lk(L().mu);
    count_call("xrGetActionStateVector2f", r);
    if (XR_FAILED(r) || !st) return r;
    char text[48];
    std::snprintf(text, sizeof text, "(%.2f, %.2f)", st->currentState.x, st->currentState.y);
    record_input(info, st->isActive != XR_FALSE, st->currentState.x, st->currentState.y, text);
    note_lock_input(info, st->isActive != XR_FALSE, std::hypot(st->currentState.x, st->currentState.y));
    return r;
}

XrResult XRAPI_CALL obs_GetPose(XrSession session, const XrActionStateGetInfo* info, XrActionStatePose* st) {
    const XrResult r = O().GetPose(session, info, st);
    std::lock_guard lk(L().mu);
    count_call("xrGetActionStatePose", r);
    if (XR_FAILED(r) || !st) return r;
    record_input(info, st->isActive != XR_FALSE, 0, 0, "(pose)");
    return r;
}

XrResult XRAPI_CALL obs_ApplyHaptic(XrSession session, const XrHapticActionInfo* info, const XrHapticBaseHeader* h) {
    const XrResult r = O().ApplyHaptic(session, info, h);
    std::lock_guard lk(L().mu);
    count_call("xrApplyHapticFeedback", r);
    if (!info) return r;
    int& n = O().haptics[{info->action, info->subactionPath}];
    if (++n <= 3 || n % 100 == 0) {
        float amplitude = -1, seconds = -1;
        if (h && h->type == XR_TYPE_HAPTIC_VIBRATION) {
            const auto* v = reinterpret_cast<const XrHapticVibration*>(h);
            amplitude = v->amplitude;
            seconds = static_cast<float>(v->duration) * 1e-9f;
        }
        detail("haptic #%d: %s [%s] amplitude %.2f, %.3f s", n, action_name(info->action).c_str(),
               hand_of(info->subactionPath).c_str(), amplitude, seconds);
    }
    return r;
}

XrResult XRAPI_CALL obs_GetProfile(XrSession session, XrPath hand, XrInteractionProfileState* st) {
    const XrResult r = O().GetProfile(session, hand, st);
    std::lock_guard lk(L().mu);
    count_call("xrGetCurrentInteractionProfile", r);
    if (XR_FAILED(r) || !st) return r;
    auto [it, fresh] = O().profile_of.try_emplace(hand, st->interactionProfile);
    if (fresh || it->second != st->interactionProfile) {
        it->second = st->interactionProfile;
        const std::string p = path_string(st->interactionProfile);
        detail("app reads the profile of %s: %s", hand_of(hand).c_str(), p.empty() ? "(none)" : p.c_str());
    }
    return r;
}

/// A new space's description; counts recreations of the same description (caller holds L().mu).
void add_space(XrSpace s, std::string text) {
    int& n = O().space_creates[text];
    ++n;
    if (n <= 3 || n % 1000 == 0) detail("space %s%s", text.c_str(), n > 1 ? (" (created " + std::to_string(n) + " times)").c_str() : "");
    if (n > 1) text += " #" + std::to_string(n);
    O().spaces[s] = std::move(text);
}

XrResult XRAPI_CALL obs_CreateActionSpace(XrSession session, const XrActionSpaceCreateInfo* ci, XrSpace* space) {
    const XrResult r = O().CreateActionSpace(session, ci, space);
    const std::string hand = ci && XR_SUCCEEDED(r) ? hand_of(ci->subactionPath) : std::string();
    bool need_view = false;
    {
        std::lock_guard lk(L().mu);
        count_call("xrCreateActionSpace", r);
        if (XR_FAILED(r) || !ci || !space) return r;
        add_space(*space,
                  "action " + action_name(ci->action) + " [" + hand + "] offset " + pose_text(ci->poseInActionSpace));
        Obs& o = O();
        o.action_spaces[*space] = {session, ci->action, ci->subactionPath != XR_NULL_PATH ? hand : std::string()};
        o.aim_hand.erase(*space);
        need_view = o.gaze.on && (hand == hand_name(0) || hand == hand_name(1)) && !o.own_view.contains(session) &&
                    o.CreateReferenceSpace;
    }
    if (need_view) {
        // VRKnob's own spaces for this session: VIEW = the head pose in any base space, for any
        // time; LOCAL = the frame of the frozen aim while locked.
        XrReferenceSpaceCreateInfo rci{};
        rci.type = XR_TYPE_REFERENCE_SPACE_CREATE_INFO;
        rci.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_VIEW;
        rci.poseInReferenceSpace.orientation.w = 1;
        XrSpace view = XR_NULL_HANDLE, local = XR_NULL_HANDLE;
        const XrResult vr = O().CreateReferenceSpace(session, &rci, &view);
        rci.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_LOCAL;
        const XrResult lr = XR_SUCCEEDED(vr) ? O().CreateReferenceSpace(session, &rci, &local) : vr;
        bool extra = false;
        {
            std::lock_guard lk(L().mu);
            if (XR_FAILED(vr)) {
                detail("gaze aim: the runtime refused VRKnob's VIEW space (XrResult %d); gaze aim off for this session",
                       static_cast<int>(vr));
                O().own_view[session] = XR_NULL_HANDLE;
            } else if (O().own_view.contains(session)) {
                extra = true; // another thread was faster
            } else {
                O().own_view[session] = view;
                O().spaces[view] = "VRKnob VIEW";
                detail("gaze aim: VRKnob's VIEW space created");
                O().own_local[session] = XR_SUCCEEDED(lr) ? local : XR_NULL_HANDLE;
                if (XR_SUCCEEDED(lr))
                    O().spaces[local] = "VRKnob LOCAL";
                else
                    detail("lock: the runtime refused VRKnob's LOCAL space (XrResult %d); no lock", static_cast<int>(lr));
            }
        }
        if (extra && O().DestroySpace) {
            O().DestroySpace(view);
            if (XR_SUCCEEDED(lr)) O().DestroySpace(local);
        }
    }
    return r;
}

XrResult XRAPI_CALL obs_CreateReferenceSpace(XrSession session, const XrReferenceSpaceCreateInfo* ci, XrSpace* space) {
    const XrResult r = O().CreateReferenceSpace(session, ci, space);
    std::lock_guard lk(L().mu);
    count_call("xrCreateReferenceSpace", r);
    if (XR_FAILED(r) || !ci || !space) return r;
    release_lock("the app created a reference space (recentre)");
    add_space(*space, std::string("reference ") + reference_name(ci->referenceSpaceType) + " offset " +
                          pose_text(ci->poseInReferenceSpace));
    return r;
}

XrResult XRAPI_CALL obs_DestroySpace(XrSpace space) {
    const XrResult r = O().DestroySpace(space);
    std::lock_guard lk(L().mu);
    count_call("xrDestroySpace", r);
    detail("space destroyed: %s", space_name(space).c_str());
    O().action_spaces.erase(space);
    O().aim_hand.erase(space);
    for (auto it = O().located.begin(); it != O().located.end();)
        it = it->first.first == space || it->first.second == space ? O().located.erase(it) : std::next(it);
    O().spaces.erase(space);
    return r;
}

/// The hand whose aim pose `space` is: an action space of that hand whose action is bound to
/// <hand>/input/aim/pose. -1: none. Decided at its first locate, when the bindings are final (caller
/// holds L().mu).
int aim_hand_of(XrSpace space) {
    Obs& o = O();
    if (!o.gaze.on) return -1;
    if (const auto it = o.aim_hand.find(space); it != o.aim_hand.end()) return it->second;
    int hand = -1;
    if (const auto as = o.action_spaces.find(space); as != o.action_spaces.end()) {
        const auto b = o.bound.find(as->second.action);
        for (int h = 0; h < 2; ++h)
            if (as->second.hand == hand_name(h) && b != o.bound.end() &&
                b->second.contains(std::string(hand_name(h)) + "/input/aim/pose"))
                hand = h;
    }
    o.aim_hand[space] = hand;
    if (hand >= 0) detail("gaze aim: %s is the %s hand's aim", space_name(space).c_str(), hand == 0 ? "left" : "right");
    return hand;
}

/// Unlocks at once (caller holds L().mu).
void release_lock(const char* why) {
    Obs& o = O();
    o.lock_use.clear();
    if (!o.lock.release()) return;
    o.frozen_valid = false;
    detail("lock: released (%s)", why);
}

/// Is `space` the current gaze hand's aim (caller holds L().mu)?
bool is_gaze_space(XrSpace space) {
    const int hand = aim_hand_of(space);
    return hand >= 0 && O().now.on && hand == O().now.hand;
}

XrResult XRAPI_CALL obs_LocateSpace(XrSpace space, XrSpace base, XrTime time, XrSpaceLocation* loc) {
    XrSpace view = XR_NULL_HANDLE, local = XR_NULL_HANDLE;
    XrPosef frozen{};
    GazeAimSettings gaze;
    {
        std::lock_guard lk(L().mu);
        if (is_gaze_space(space)) {
            Obs& o = O();
            const XrSession session = o.action_spaces[space].session;
            const auto v = o.own_view.find(session);
            if (v != o.own_view.end()) view = v->second;
            gaze = o.gaze;
            if (o.lock.locked() && o.frozen_valid && o.frozen_session == session) {
                local = o.own_local[session];
                frozen = o.frozen;
            }
        }
        if (!O().told_relative && aim_hand_of(base) >= 0) {
            O().told_relative = true;
            detail("gaze aim: the app locates %s relative to the aim space; not adjusted", space_name(space).c_str());
        }
    }
    XrResult r = XR_ERROR_RUNTIME_FAILURE;
    bool replaced = false;
    if (local != XR_NULL_HANDLE && loc) {
        // Locked: the frozen aim (in VRKnob's LOCAL space) in the app's base space.
        r = O().LocateSpace(local, base, time, loc);
        replaced = XR_SUCCEEDED(r) && location_valid(loc->locationFlags);
        if (replaced) loc->pose = compose(loc->pose, frozen);
    }
    if (!replaced && view != XR_NULL_HANDLE && loc) {
        // The head in the app's base space at the app's time, through the same XrSpaceLocation
        // (a velocity in its chain becomes the head's).
        r = O().LocateSpace(view, base, time, loc);
        replaced = XR_SUCCEEDED(r) && location_valid(loc->locationFlags);
        if (replaced) loc->pose = gaze_aim_pose(loc->pose, gaze.drop_m, gaze.converge_m);
    }
    if (!replaced) r = O().LocateSpace(space, base, time, loc);
    std::lock_guard lk(L().mu);
    count_call("xrLocateSpace", r);
    Obs& o = O();
    if (replaced) {
        if (o.gaze_replaced++ == 0)
            detail("gaze aim: first pose replaced: %s", loc ? pose_text(loc->pose).c_str() : "?");
        ++o.window_replaced;
    } else if (view != XR_NULL_HANDLE) {
        if (o.gaze_fallbacks++ == 0) detail("gaze aim: head not located; the app gets the real aim pose");
        ++o.window_fallbacks;
    }
    if (XR_FAILED(r)) return r;
    record_location(space, base, loc);
    return r;
}

void record_locations(const XrSpacesLocateInfo* info, const XrSpaceLocations* out, const char* fn, XrResult r) {
    std::lock_guard lk(L().mu);
    count_call(fn, r);
    if (XR_FAILED(r) || !info || !out) return;
    for (uint32_t i = 0; !O().told_locate_spaces && i < info->spaceCount; ++i) {
        if (aim_hand_of(info->spaces[i]) >= 0) {
            O().told_locate_spaces = true;
            detail("gaze aim: the app locates the aim space with %s, which VRKnob doesn't adjust yet", fn);
        }
    }
    if (O().requested.insert(std::string("used ") + fn).second) detail("locate: the app uses %s", fn);
    for (uint32_t i = 0; i < info->spaceCount && i < out->locationCount; ++i) {
        XrSpaceLocation one{};
        one.locationFlags = out->locations[i].locationFlags;
        one.pose = out->locations[i].pose;
        record_location(info->spaces[i], info->baseSpace, &one);
    }
}

XrResult XRAPI_CALL obs_LocateSpaces(XrSession session, const XrSpacesLocateInfo* info, XrSpaceLocations* out) {
    const XrResult r = O().LocateSpaces(session, info, out);
    record_locations(info, out, "xrLocateSpaces", r);
    return r;
}

XrResult XRAPI_CALL obs_LocateSpacesKHR(XrSession session, const XrSpacesLocateInfo* info, XrSpaceLocations* out) {
    const XrResult r = O().LocateSpacesKHR(session, info, out);
    record_locations(info, out, "xrLocateSpacesKHR", r);
    return r;
}

XrResult XRAPI_CALL obs_LocateViews(XrSession session, const XrViewLocateInfo* info, XrViewState* state,
                                    uint32_t capacity, uint32_t* count, XrView* views) {
    const XrResult r = O().LocateViews(session, info, state, capacity, count, views);
    std::lock_guard lk(L().mu);
    count_call("xrLocateViews", r);
    if (XR_FAILED(r) || !info || !views || !count || *count < 2) return r;
    if (O().views_base != info->space) {
        O().views_base = info->space;
        detail("views: located in %s (view configuration %d, %u views)", space_name(info->space).c_str(),
               static_cast<int>(info->viewConfigurationType), *count);
    }
    O().view_pose[0] = views[0].pose;
    O().view_pose[1] = views[1].pose;
    O().views_valid = true;
    return r;
}

/// The toggle's long presses, once per frame (caller holds L().mu): switches the gaze hand and
/// queues the confirmation vibrations.
void update_toggle(double t) {
    Obs& o = O();
    if (o.toggle_actions.empty()) return;
    const LongPress::Event e = o.press.update(o.toggle_down[0], o.toggle_down[1], t);
    if (e == LongPress::Event::None) return;
    release_lock("gaze hand switched");
    o.now = toggled(o.now, e);
    const char* what = e == LongPress::Event::Left ? "left" : e == LongPress::Event::Right ? "right" : "both hands";
    if (o.now.on) {
        detail("gaze aim: long press (%s): gaze on the %s hand", what, o.now.hand == 0 ? "left" : "right");
        o.pulses.push_back({t, o.now.hand});
    } else {
        detail("gaze aim: long press (%s): gaze off, both hands real", what);
        for (const double dt : {0.0, 0.25})
            for (int h = 0; h < 2; ++h) o.pulses.push_back({t + dt, h});
    }
}

XrResult XRAPI_CALL obs_WaitFrame(XrSession session, const XrFrameWaitInfo* info, XrFrameState* state) {
    const XrResult r = O().WaitFrame(session, info, state);
    struct Send {
        XrAction action;
        XrPath hand;
    };
    std::vector<Send> send;
    XrSpace capture_view = XR_NULL_HANDLE, capture_local = XR_NULL_HANDLE;
    XrTime capture_time = 0;
    GazeAimSettings capture_gaze;
    {
        std::lock_guard lk(L().mu);
        count_call("xrWaitFrame", r);
        if (XR_FAILED(r)) return r;
        Obs& o = O();
        ++o.frames;
        ++o.window_frames;
        if (o.frames == 1) detail("first frame");
        const double t = std::chrono::duration<double>(std::chrono::steady_clock::now() - o.t0).count();
        update_toggle(t);
        bool in_use = false;
        for (const auto& [key, use] : o.lock_use) in_use = in_use || use;
        const AimLock::Event le = o.lock.update(in_use && o.now.on, t);
        if (le == AimLock::Event::Lock) {
            ++o.window_locks;
            o.lock_start = t;
            o.frozen_valid = false;
            const auto v = o.own_view.find(session);
            const auto lc = o.own_local.find(session);
            if (v != o.own_view.end() && lc != o.own_local.end() && v->second && lc->second && state) {
                capture_view = v->second;
                capture_local = lc->second;
                capture_time = state->predictedDisplayTime;
                capture_gaze = o.gaze;
            } else {
                detail("lock: on (%s), but VRKnob's spaces are missing; the aim keeps following the head",
                       o.lock_by.c_str());
            }
        } else if (le == AimLock::Event::Unlock) {
            o.frozen_valid = false;
            detail("lock: released after %.1f s (no lock input for %.1f s)", t - o.lock_start, o.gaze.lock_s);
        }
        if (o.lock.locked()) ++o.window_locked_frames;
        for (auto it = o.pulses.begin(); it != o.pulses.end();) {
            if (it->t > t) {
                ++it;
                continue;
            }
            // The app's own vibration action for that hand (bound to <hand>/output/haptic).
            XrAction action = XR_NULL_HANDLE;
            const std::string path = std::string(hand_name(it->hand)) + "/output/haptic";
            for (const XrAction a : o.haptic_actions)
                if (const auto b = o.bound.find(a); b != o.bound.end() && b->second.contains(path)) action = a;
            if (action != XR_NULL_HANDLE)
                send.push_back({action, o.hand_path[it->hand]});
            else if (!o.told_no_haptic) {
                o.told_no_haptic = true;
                detail("gaze aim: the app has no vibration action for %s; no confirmation pulse", hand_name(it->hand));
            }
            it = o.pulses.erase(it);
        }
        maybe_summary();
    }
    if (capture_view != XR_NULL_HANDLE) {
        // The head ray of this moment, frozen in VRKnob's LOCAL space.
        XrSpaceLocation head{};
        head.type = XR_TYPE_SPACE_LOCATION;
        const XrResult hr = O().LocateSpace(capture_view, capture_local, capture_time, &head);
        std::lock_guard lk(L().mu);
        Obs& o = O();
        if (o.lock.locked() && XR_SUCCEEDED(hr) && location_valid(head.locationFlags)) {
            o.frozen = gaze_aim_pose(head.pose, capture_gaze.drop_m, capture_gaze.converge_m);
            o.frozen_valid = true;
            o.frozen_session = session;
            detail("lock: on (%s): aim frozen at %s", o.lock_by.c_str(), pose_text(o.frozen).c_str());
        } else if (o.lock.locked()) {
            detail("lock: on (%s), but the head wasn't located (XrResult %d); the aim keeps following the head",
                   o.lock_by.c_str(), static_cast<int>(hr));
        }
    }
    for (const Send& p : send) {
        XrHapticActionInfo hi{};
        hi.type = XR_TYPE_HAPTIC_ACTION_INFO;
        hi.action = p.action;
        hi.subactionPath = p.hand;
        XrHapticVibration v{};
        v.type = XR_TYPE_HAPTIC_VIBRATION;
        v.duration = 80'000'000; // 80 ms
        v.frequency = XR_FREQUENCY_UNSPECIFIED;
        v.amplitude = 0.6f;
        const auto* header = reinterpret_cast<const XrHapticBaseHeader*>(&v);
        const XrResult hr = O().ApplyHaptic ? O().ApplyHaptic(session, &hi, header) : XR_ERROR_FUNCTION_UNSUPPORTED;
        if (XR_FAILED(hr)) {
            std::lock_guard lk(L().mu);
            if (!O().told_haptic_fail) {
                O().told_haptic_fail = true;
                detail("gaze aim: confirmation pulse refused (XrResult %d)", static_cast<int>(hr));
            }
        }
    }
    return r;
}

XrResult XRAPI_CALL obs_BeginFrame(XrSession session, const XrFrameBeginInfo* info) {
    const XrResult r = O().BeginFrame(session, info);
    std::lock_guard lk(L().mu);
    count_call("xrBeginFrame", r);
    return r;
}

const char* layer_type_name(XrStructureType t) {
    switch (t) {
    case XR_TYPE_COMPOSITION_LAYER_PROJECTION: return "projection";
    case XR_TYPE_COMPOSITION_LAYER_QUAD: return "quad";
    case XR_TYPE_COMPOSITION_LAYER_CYLINDER_KHR: return "cylinder";
    case XR_TYPE_COMPOSITION_LAYER_CUBE_KHR: return "cube";
    case XR_TYPE_COMPOSITION_LAYER_EQUIRECT_KHR: return "equirect";
    case XR_TYPE_COMPOSITION_LAYER_EQUIRECT2_KHR: return "equirect2";
    default: return nullptr;
    }
}

XrResult XRAPI_CALL obs_EndFrame(XrSession session, const XrFrameEndInfo* info) {
    const XrResult r = O().EndFrame(session, info);
    std::lock_guard lk(L().mu);
    count_call("xrEndFrame", r);
    if (!info) return r;
    // Which composition layers the app submits, in which space (logged when the set changes).
    std::string desc;
    for (uint32_t i = 0; i < info->layerCount; ++i) {
        const XrCompositionLayerBaseHeader* layer = info->layers ? info->layers[i] : nullptr;
        if (!layer) continue;
        const char* type = layer_type_name(layer->type);
        add_word(desc, (type ? std::string(type) : "type " + std::to_string(static_cast<int>(layer->type))) + " in [" +
                           space_name(layer->space) + "]");
    }
    if (desc.empty()) desc = "none";
    Obs& o = O();
    if (desc != o.frame_layers) {
        o.frame_layers = desc;
        if (++o.frame_layer_changes <= 20 || o.frame_layer_changes % 100 == 0)
            detail("frame layers (change %d): %s", o.frame_layer_changes, desc.c_str());
    }
    return r;
}

XrResult XRAPI_CALL obs_StopHaptic(XrSession session, const XrHapticActionInfo* info) {
    const XrResult r = O().StopHaptic(session, info);
    std::lock_guard lk(L().mu);
    count_call("xrStopHapticFeedback", r);
    return r;
}

XrResult XRAPI_CALL obs_DestroyAction(XrAction action) {
    const std::string name = [&] {
        std::lock_guard lk(L().mu);
        return action_name(action);
    }();
    const XrResult r = O().DestroyAction(action);
    std::lock_guard lk(L().mu);
    count_call("xrDestroyAction", r);
    detail("action destroyed: %s", name.c_str());
    return r;
}

XrResult XRAPI_CALL obs_DestroyActionSet(XrActionSet set) {
    const XrResult r = O().DestroyActionSet(set);
    std::lock_guard lk(L().mu);
    count_call("xrDestroyActionSet", r);
    const auto it = O().sets.find(set);
    detail("action set destroyed: %s", it != O().sets.end() ? it->second.c_str() : "?");
    return r;
}

std::string env_text(const char* name) {
    const char* v = std::getenv(name);
    return v ? std::string(v) : std::string("(not set)");
}

#ifdef _WIN32
std::string narrow(const wchar_t* w) {
    const int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    if (n <= 1) return {};
    std::string s(static_cast<std::size_t>(n - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w, -1, s.data(), n, nullptr, nullptr);
    return s;
}

/// Implicit OpenXR layers registered under `root` (caller holds L().mu). DWORD 0 = enabled.
void log_implicit_layers(HKEY root, const char* root_name) {
    HKEY key = nullptr;
    if (RegOpenKeyExW(root, L"SOFTWARE\\Khronos\\OpenXR\\1\\ApiLayers\\Implicit", 0, KEY_READ | KEY_WOW64_64KEY,
                      &key) != ERROR_SUCCESS) {
        note_locked(false, "observe: implicit layers in %s: none", root_name);
        return;
    }
    int n = 0;
    for (DWORD i = 0; i < 256; ++i) {
        wchar_t name[1024];
        DWORD name_len = static_cast<DWORD>(std::size(name));
        DWORD type = 0, data = 0, size = sizeof data;
        const LONG rc = RegEnumValueW(key, i, name, &name_len, nullptr, &type, reinterpret_cast<BYTE*>(&data), &size);
        if (rc == ERROR_NO_MORE_ITEMS) break;
        if (rc != ERROR_SUCCESS) continue;
        ++n;
        note_locked(false, "observe: implicit layer (%s) %s: %s", root_name, narrow(name).c_str(),
                    type != REG_DWORD ? "value not a DWORD" : data == 0 ? "enabled" : "disabled");
    }
    RegCloseKey(key);
    if (n == 0) note_locked(false, "observe: implicit layers in %s: none", root_name);
}

/// Modules in the process that look like OpenXR layers or runtimes (caller holds L().mu).
void log_xr_modules() {
    const HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, 0);
    if (snap == INVALID_HANDLE_VALUE) return;
    MODULEENTRY32W m{};
    m.dwSize = sizeof m;
    for (BOOL ok = Module32FirstW(snap, &m); ok; ok = Module32NextW(snap, &m)) {
        std::string file = narrow(m.szModule);
        std::transform(file.begin(), file.end(), file.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        for (const char* hint : {"xr", "layer", "pimax", "vrclient", "openvr", "steamvr", "toolkit", "tobii", "eye"}) {
            if (file.find(hint) != std::string::npos) {
                note_locked(false, "observe: module %s", narrow(m.szExePath).c_str());
                break;
            }
        }
    }
    CloseHandle(snap);
}
#endif

/// The OpenXR environment of the process (caller holds L().mu).
void log_environment(const XrApiLayerCreateInfo* li) {
    std::string below;
    for (const XrApiLayerNextInfo* n = li && li->nextInfo ? li->nextInfo->next : nullptr; n; n = n->next)
        add_word(below, n->layerName[0] ? std::string(n->layerName) : std::string("(unnamed)"));
    note_locked(false, "observe: layers between VRKnob and the runtime: %s", below.empty() ? "none" : below.c_str());
    note_locked(false, "observe: XR_ENABLE_API_LAYERS=%s", env_text("XR_ENABLE_API_LAYERS").c_str());
    note_locked(false, "observe: XR_API_LAYER_PATH=%s", env_text("XR_API_LAYER_PATH").c_str());
    note_locked(false, "observe: XR_RUNTIME_JSON=%s", env_text("XR_RUNTIME_JSON").c_str());
    note_locked(false, "observe: instance created on thread %llu", thread_id());
#ifdef _WIN32
    // Implicit layers sit between the app and the explicitly enabled ones (VRKnob): a layer there
    // can answer calls without passing them on.
    log_implicit_layers(HKEY_LOCAL_MACHINE, "HKLM");
    log_implicit_layers(HKEY_CURRENT_USER, "HKCU");
    log_xr_modules();
#endif
}

} // namespace

bool observe_setup(XrInstance instance, PFN_xrGetInstanceProcAddr gipa, const XrInstanceCreateInfo* info,
                   const XrApiLayerCreateInfo* li, const std::string& exe) {
    Layer& l = L();
    l.instance = instance;
    l.next_gipa = gipa;
    Obs& o = O();
    o = Obs{};
    const auto get = [&](auto& fn, const char* name) {
        PFN_xrVoidFunction f = nullptr;
        if (XR_SUCCEEDED(gipa(instance, name, &f)) && f) fn = reinterpret_cast<std::remove_reference_t<decltype(fn)>>(f);
    };
    get(l.next_StringToPath, "xrStringToPath");
    get(l.next_PathToString, "xrPathToString");
    get(l.next_DestroyInstance, "xrDestroyInstance");
    get(o.GetSystem, "xrGetSystem");
    get(o.GetSystemProperties, "xrGetSystemProperties");
    get(o.CreateSession, "xrCreateSession");
    get(o.BeginSession, "xrBeginSession");
    get(o.EndSession, "xrEndSession");
    get(o.DestroySession, "xrDestroySession");
    o.DestroyInstance = l.next_DestroyInstance;
    get(o.PollEvent, "xrPollEvent");
    get(o.CreateActionSet, "xrCreateActionSet");
    get(o.CreateAction, "xrCreateAction");
    get(o.Suggest, "xrSuggestInteractionProfileBindings");
    get(o.Attach, "xrAttachSessionActionSets");
    get(o.Sync, "xrSyncActions");
    get(o.GetBool, "xrGetActionStateBoolean");
    get(o.GetFloat, "xrGetActionStateFloat");
    get(o.GetVec2, "xrGetActionStateVector2f");
    get(o.GetPose, "xrGetActionStatePose");
    get(o.ApplyHaptic, "xrApplyHapticFeedback");
    get(o.GetProfile, "xrGetCurrentInteractionProfile");
    get(o.CreateActionSpace, "xrCreateActionSpace");
    get(o.CreateReferenceSpace, "xrCreateReferenceSpace");
    get(o.DestroySpace, "xrDestroySpace");
    get(o.LocateSpace, "xrLocateSpace");
    get(o.LocateSpaces, "xrLocateSpaces");
    get(o.LocateSpacesKHR, "xrLocateSpacesKHR");
    get(o.LocateViews, "xrLocateViews");
    get(o.WaitFrame, "xrWaitFrame");
    get(o.BeginFrame, "xrBeginFrame");
    get(o.EndFrame, "xrEndFrame");
    get(o.StopHaptic, "xrStopHapticFeedback");
    get(o.DestroyAction, "xrDestroyAction");
    get(o.DestroyActionSet, "xrDestroyActionSet");
    if (const char* s = std::getenv("VRKNOB_XR_SUMMARY_S")) o.summary_s = std::max(0.0, std::atof(s));
    o.gaze = gaze_aim_settings([](const char* name) -> const char* { return std::getenv(name); });
    if (!o.LocateSpace || !o.CreateReferenceSpace) o.gaze.on = false;
    o.now = {true, o.gaze.hand};
    o.press = LongPress(o.gaze.toggle_s, 0.3);
    o.lock = AimLock(o.gaze.lock_s);
    o.t0 = std::chrono::steady_clock::now();
    if (l.next_StringToPath) {
        l.next_StringToPath(instance, hand_name(0), &o.hand_path[0]);
        l.next_StringToPath(instance, hand_name(1), &o.hand_path[1]);
    }

    std::string runtime = "?";
    PFN_xrGetInstanceProperties props_fn = nullptr;
    get(props_fn, "xrGetInstanceProperties");
    XrInstanceProperties props{};
    props.type = XR_TYPE_INSTANCE_PROPERTIES;
    if (props_fn && XR_SUCCEEDED(props_fn(instance, &props))) {
        char buf[200];
        std::snprintf(buf, sizeof buf, "%s %u.%u.%u", props.runtimeName, XR_VERSION_MAJOR(props.runtimeVersion),
                      XR_VERSION_MINOR(props.runtimeVersion), XR_VERSION_PATCH(props.runtimeVersion));
        runtime = buf;
    }
    std::lock_guard lk(l.mu);
    if (o.gaze.on)
        note_locked(true, "observe mode in %s with gaze aim: the %s hand's aim pose follows the head (ray %.2f m "
                          "below the eyes, aimed at %.2f m); everything else is only logged",
                    exe.c_str(), o.gaze.hand == 0 ? "left" : "right", o.gaze.drop_m, o.gaze.converge_m);
    if (o.gaze.on && !o.gaze.toggle.empty())
        note_locked(false, "observe: gaze hand toggle: long press (%.1f s) of the app's %s: left or right = gaze on "
                           "that hand, both = gaze on/off",
                    o.gaze.toggle_s, o.gaze.toggle.c_str());
    if (o.gaze.on && o.gaze.lock_s > 0) {
        std::string inputs;
        for (const std::string& n : o.gaze.lock_inputs) add_word(inputs, n);
        note_locked(false, "observe: aim lock: the gaze hand's %s freeze the aim until %.1f s after the last use",
                    inputs.c_str(), o.gaze.lock_s);
    }
    else
        note_locked(true, "observe mode in %s: VRKnob only logs what the app does and changes nothing", exe.c_str());
    note_locked(false, "observe: runtime %s", runtime.c_str());
    if (info) {
        const XrApplicationInfo& a = info->applicationInfo;
        note_locked(false, "observe: app \"%s\" %u, engine \"%s\" %u, OpenXR %u.%u.%u", a.applicationName,
                    a.applicationVersion, a.engineName, a.engineVersion, XR_VERSION_MAJOR(a.apiVersion),
                    XR_VERSION_MINOR(a.apiVersion), XR_VERSION_PATCH(a.apiVersion));
        std::string ext;
        for (uint32_t i = 0; i < info->enabledExtensionCount; ++i) add_word(ext, info->enabledExtensionNames[i]);
        note_locked(false, "observe: app extensions: %s", ext.empty() ? "none" : ext.c_str());
        std::string layers;
        for (uint32_t i = 0; i < info->enabledApiLayerCount; ++i) add_word(layers, info->enabledApiLayerNames[i]);
        if (!layers.empty()) note_locked(false, "observe: layers the app asked for: %s", layers.c_str());
    }
    log_environment(li);
    l.observing = l.next_StringToPath && l.next_PathToString && o.DestroyInstance;
    if (!l.observing) note_locked(true, "observe: the runtime lacks xrStringToPath/xrPathToString; pass-through only");
    return l.observing;
}

bool observe_gipa(XrInstance instance, const char* name, PFN_xrVoidFunction* function) {
    Layer& l = L();
    const std::string_view n(name);
    {
        std::lock_guard lk(l.mu);
        const int asked = ++O().asks[std::string(n)];
        if (asked == 1)
            detail("app asks for %s", name);
        else if (O().frames > 0 && asked <= 5)
            detail("app asks for %s again (#%d, frame %llu)", name, asked, static_cast<unsigned long long>(O().frames));
    }
    Obs& o = O();
#define VRKNOB_OBSERVE(x, field)                                                                           \
    if (n == "xr" #x) {                                                                                    \
        if (!o.field) return false;                                                                        \
        *function = reinterpret_cast<PFN_xrVoidFunction>(&obs_##field);                                    \
        return true;                                                                                       \
    }
    VRKNOB_OBSERVE(GetSystem, GetSystem)
    VRKNOB_OBSERVE(CreateSession, CreateSession)
    VRKNOB_OBSERVE(BeginSession, BeginSession)
    VRKNOB_OBSERVE(EndSession, EndSession)
    VRKNOB_OBSERVE(DestroySession, DestroySession)
    VRKNOB_OBSERVE(DestroyInstance, DestroyInstance)
    VRKNOB_OBSERVE(PollEvent, PollEvent)
    VRKNOB_OBSERVE(CreateActionSet, CreateActionSet)
    VRKNOB_OBSERVE(CreateAction, CreateAction)
    VRKNOB_OBSERVE(SuggestInteractionProfileBindings, Suggest)
    VRKNOB_OBSERVE(AttachSessionActionSets, Attach)
    VRKNOB_OBSERVE(SyncActions, Sync)
    VRKNOB_OBSERVE(GetActionStateBoolean, GetBool)
    VRKNOB_OBSERVE(GetActionStateFloat, GetFloat)
    VRKNOB_OBSERVE(GetActionStateVector2f, GetVec2)
    VRKNOB_OBSERVE(GetActionStatePose, GetPose)
    VRKNOB_OBSERVE(ApplyHapticFeedback, ApplyHaptic)
    VRKNOB_OBSERVE(GetCurrentInteractionProfile, GetProfile)
    VRKNOB_OBSERVE(CreateActionSpace, CreateActionSpace)
    VRKNOB_OBSERVE(CreateReferenceSpace, CreateReferenceSpace)
    VRKNOB_OBSERVE(DestroySpace, DestroySpace)
    VRKNOB_OBSERVE(LocateSpace, LocateSpace)
    VRKNOB_OBSERVE(LocateSpaces, LocateSpaces)
    VRKNOB_OBSERVE(LocateSpacesKHR, LocateSpacesKHR)
    VRKNOB_OBSERVE(LocateViews, LocateViews)
    VRKNOB_OBSERVE(WaitFrame, WaitFrame)
    VRKNOB_OBSERVE(BeginFrame, BeginFrame)
    VRKNOB_OBSERVE(EndFrame, EndFrame)
    VRKNOB_OBSERVE(StopHapticFeedback, StopHaptic)
    VRKNOB_OBSERVE(DestroyAction, DestroyAction)
    VRKNOB_OBSERVE(DestroyActionSet, DestroyActionSet)
#undef VRKNOB_OBSERVE
    (void)instance;
    return false;
}

} // namespace vrknob::xrlayer
