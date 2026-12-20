// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop
// Observe mode of VRKnob's OpenXR layer (MSFS 2024, project_plan.md §8 M4 step S1).
//
// The layer is loaded under the name XR_APILAYER_VRKNOB_msfs into Microsoft Flight Simulator. It
// changes nothing: every hook calls the runtime first, passes its result back unchanged and only
// writes what the app did into VRKnob_xr.log (next to the DLL):
//   - the instance (app, API version, extensions), runtime, system;
//   - every OpenXR function the app asks for (once);
//   - action sets, actions, suggested bindings per controller profile, attach, active sets;
//   - action and reference spaces, and which space the app locates against which (first time, then a
//     summary every 10 s with the latest pose and calls per frame);
//   - input changes per action and hand (coarse steps, so turning a knob doesn't flood the log);
//   - session states, controller profile changes, recentering, haptics;
//   - frames per second.
// The log stops adding detail lines after kMaxDetail lines; summaries continue.

#include "layer_state.h"

#include <set>
#include <unordered_map>

namespace vrknob::xrlayer {

namespace {

constexpr int kMaxDetail = 30000;
constexpr double kSummarySeconds = 10.0;

struct Located {
    std::uint64_t count = 0, window = 0;
    XrPosef pose{};
    XrSpaceLocationFlags flags = 0;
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

    int detail = 0;
    bool capped = false;
    std::set<std::string> requested; ///< function names the app asked for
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

std::string hand_of(XrPath p) {
    const std::string s = path_string(p);
    return s.empty() ? std::string("(no subaction path)") : s;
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
    if (secs < kSummarySeconds) return;
    const double frames = static_cast<double>(o.window_frames);
    note_locked(false, "summary: %.1f frames/s (%llu frames in total)", frames / secs,
                static_cast<unsigned long long>(o.frames));
    for (auto& [k, e] : o.located) {
        if (e.window == 0) continue;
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

XrResult XRAPI_CALL obs_GetSystem(XrInstance instance, const XrSystemGetInfo* gi, XrSystemId* id) {
    const XrResult r = O().GetSystem(instance, gi, id);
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
    const int graphics = ci && ci->next ? static_cast<int>(static_cast<const XrBaseInStructure*>(ci->next)->type) : 0;
    detail("session created (XrResult %d, graphics binding type %d)", static_cast<int>(r), graphics);
    return r;
}

XrResult XRAPI_CALL obs_BeginSession(XrSession session, const XrSessionBeginInfo* bi) {
    const XrResult r = O().BeginSession(session, bi);
    std::lock_guard lk(L().mu);
    detail("session begun (XrResult %d, view configuration %d)", static_cast<int>(r),
           bi ? static_cast<int>(bi->primaryViewConfigurationType) : -1);
    return r;
}

XrResult XRAPI_CALL obs_EndSession(XrSession session) {
    const XrResult r = O().EndSession(session);
    std::lock_guard lk(L().mu);
    detail("session ended (XrResult %d)", static_cast<int>(r));
    return r;
}

XrResult XRAPI_CALL obs_DestroySession(XrSession session) {
    const XrResult r = O().DestroySession(session);
    std::lock_guard lk(L().mu);
    maybe_summary();
    detail("session destroyed");
    O().located.clear();
    O().views_valid = false;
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
    if (XR_FAILED(r) || !ci || !set) return r;
    std::lock_guard lk(L().mu);
    O().sets[*set] = ci->actionSetName;
    detail("action set %s (\"%s\", priority %u)", ci->actionSetName, ci->localizedActionSetName, ci->priority);
    return r;
}

XrResult XRAPI_CALL obs_CreateAction(XrActionSet set, const XrActionCreateInfo* ci, XrAction* action) {
    const XrResult r = O().CreateAction(set, ci, action);
    if (XR_FAILED(r) || !ci || !action) return r;
    std::string subs;
    for (uint32_t i = 0; i < ci->countSubactionPaths; ++i) add_word(subs, path_string(ci->subactionPaths[i]));
    std::lock_guard lk(L().mu);
    const auto it = O().sets.find(set);
    const std::string name = (it != O().sets.end() ? it->second : std::string("?")) + "/" + ci->actionName;
    O().actions[*action] = name;
    detail("action %s (\"%s\", type %d, subaction paths: %s)", name.c_str(), ci->localizedActionName,
           static_cast<int>(ci->actionType), subs.empty() ? "none" : subs.c_str());
    return r;
}

XrResult XRAPI_CALL obs_Suggest(XrInstance instance, const XrInteractionProfileSuggestedBinding* s) {
    const XrResult r = O().Suggest(instance, s);
    if (!s) return r;
    const std::string profile = path_string(s->interactionProfile);
    std::vector<std::pair<XrAction, std::string>> list;
    for (uint32_t i = 0; i < s->countSuggestedBindings; ++i)
        list.emplace_back(s->suggestedBindings[i].action, path_string(s->suggestedBindings[i].binding));
    std::lock_guard lk(L().mu);
    detail("bindings for %s: %u, XrResult %d", profile.c_str(), s->countSuggestedBindings, static_cast<int>(r));
    for (const auto& [a, path] : list) detail("  binding %s <- %s", action_name(a).c_str(), path.c_str());
    return r;
}

XrResult XRAPI_CALL obs_Attach(XrSession session, const XrSessionActionSetsAttachInfo* a) {
    const XrResult r = O().Attach(session, a);
    std::lock_guard lk(L().mu);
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

XrResult XRAPI_CALL obs_GetBool(XrSession session, const XrActionStateGetInfo* info, XrActionStateBoolean* st) {
    const XrResult r = O().GetBool(session, info, st);
    if (XR_FAILED(r) || !st) return r;
    std::lock_guard lk(L().mu);
    const float v = st->currentState ? 1.0f : 0.0f;
    record_input(info, st->isActive != XR_FALSE, v, 0, st->currentState ? "pressed" : "released");
    return r;
}

XrResult XRAPI_CALL obs_GetFloat(XrSession session, const XrActionStateGetInfo* info, XrActionStateFloat* st) {
    const XrResult r = O().GetFloat(session, info, st);
    if (XR_FAILED(r) || !st) return r;
    char text[32];
    std::snprintf(text, sizeof text, "%.2f", st->currentState);
    std::lock_guard lk(L().mu);
    record_input(info, st->isActive != XR_FALSE, st->currentState, 0, text);
    return r;
}

XrResult XRAPI_CALL obs_GetVec2(XrSession session, const XrActionStateGetInfo* info, XrActionStateVector2f* st) {
    const XrResult r = O().GetVec2(session, info, st);
    if (XR_FAILED(r) || !st) return r;
    char text[48];
    std::snprintf(text, sizeof text, "(%.2f, %.2f)", st->currentState.x, st->currentState.y);
    std::lock_guard lk(L().mu);
    record_input(info, st->isActive != XR_FALSE, st->currentState.x, st->currentState.y, text);
    return r;
}

XrResult XRAPI_CALL obs_GetPose(XrSession session, const XrActionStateGetInfo* info, XrActionStatePose* st) {
    const XrResult r = O().GetPose(session, info, st);
    if (XR_FAILED(r) || !st) return r;
    std::lock_guard lk(L().mu);
    record_input(info, st->isActive != XR_FALSE, 0, 0, "(pose)");
    return r;
}

XrResult XRAPI_CALL obs_ApplyHaptic(XrSession session, const XrHapticActionInfo* info, const XrHapticBaseHeader* h) {
    const XrResult r = O().ApplyHaptic(session, info, h);
    if (!info) return r;
    std::lock_guard lk(L().mu);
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
    if (XR_FAILED(r) || !st) return r;
    std::lock_guard lk(L().mu);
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
    if (XR_FAILED(r) || !ci || !space) return r;
    const std::string hand = hand_of(ci->subactionPath);
    std::lock_guard lk(L().mu);
    add_space(*space, "action " + action_name(ci->action) + " [" + hand + "] offset " + pose_text(ci->poseInActionSpace));
    return r;
}

XrResult XRAPI_CALL obs_CreateReferenceSpace(XrSession session, const XrReferenceSpaceCreateInfo* ci, XrSpace* space) {
    const XrResult r = O().CreateReferenceSpace(session, ci, space);
    if (XR_FAILED(r) || !ci || !space) return r;
    std::lock_guard lk(L().mu);
    add_space(*space, std::string("reference ") + reference_name(ci->referenceSpaceType) + " offset " +
                          pose_text(ci->poseInReferenceSpace));
    return r;
}

XrResult XRAPI_CALL obs_DestroySpace(XrSpace space) {
    const XrResult r = O().DestroySpace(space);
    std::lock_guard lk(L().mu);
    for (auto it = O().located.begin(); it != O().located.end();)
        it = it->first.first == space || it->first.second == space ? O().located.erase(it) : std::next(it);
    O().spaces.erase(space);
    return r;
}

XrResult XRAPI_CALL obs_LocateSpace(XrSpace space, XrSpace base, XrTime time, XrSpaceLocation* loc) {
    const XrResult r = O().LocateSpace(space, base, time, loc);
    if (XR_FAILED(r)) return r;
    std::lock_guard lk(L().mu);
    record_location(space, base, loc);
    return r;
}

void record_locations(const XrSpacesLocateInfo* info, const XrSpaceLocations* out, const char* fn) {
    if (!info || !out) return;
    std::lock_guard lk(L().mu);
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
    if (XR_SUCCEEDED(r)) record_locations(info, out, "xrLocateSpaces");
    return r;
}

XrResult XRAPI_CALL obs_LocateSpacesKHR(XrSession session, const XrSpacesLocateInfo* info, XrSpaceLocations* out) {
    const XrResult r = O().LocateSpacesKHR(session, info, out);
    if (XR_SUCCEEDED(r)) record_locations(info, out, "xrLocateSpacesKHR");
    return r;
}

XrResult XRAPI_CALL obs_LocateViews(XrSession session, const XrViewLocateInfo* info, XrViewState* state,
                                    uint32_t capacity, uint32_t* count, XrView* views) {
    const XrResult r = O().LocateViews(session, info, state, capacity, count, views);
    if (XR_FAILED(r) || !info || !views || !count || *count < 2) return r;
    std::lock_guard lk(L().mu);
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

XrResult XRAPI_CALL obs_WaitFrame(XrSession session, const XrFrameWaitInfo* info, XrFrameState* state) {
    const XrResult r = O().WaitFrame(session, info, state);
    if (XR_FAILED(r)) return r;
    std::lock_guard lk(L().mu);
    ++O().frames;
    ++O().window_frames;
    if (O().frames == 1) detail("first frame");
    maybe_summary();
    return r;
}

} // namespace

bool observe_setup(XrInstance instance, PFN_xrGetInstanceProcAddr gipa, const XrInstanceCreateInfo* info,
                   const std::string& exe) {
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
    l.observing = l.next_StringToPath && l.next_PathToString && o.DestroyInstance;
    if (!l.observing) note_locked(true, "observe: the runtime lacks xrStringToPath/xrPathToString; pass-through only");
    return l.observing;
}

bool observe_gipa(XrInstance instance, const char* name, PFN_xrVoidFunction* function) {
    Layer& l = L();
    const std::string_view n(name);
    {
        std::lock_guard lk(l.mu);
        if (O().requested.insert(std::string(n)).second) detail("app asks for %s", name);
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
#undef VRKNOB_OBSERVE
    (void)instance;
    return false;
}

} // namespace vrknob::xrlayer
