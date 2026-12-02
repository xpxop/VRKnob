// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop
// Eye gaze in VRKnob's OpenXR layer (XR_EXT_eye_gaze_interaction).
//
//   - xrCreateInstance (layer.cpp): the extension is added to X-Plane's list if X-Plane doesn't enable
//     it itself and the runtime has it (otherwise the instance is created unchanged);
//   - one pose action "eye_gaze" in the own action set, bound to /user/eyes_ext/input/gaze_ext/pose of
//     /interaction_profiles/ext/eye_gaze_interaction: in X-Plane's own suggestion for that profile if it
//     makes one, else in an own suggestion right before the attach;
//   - xrWaitFrame: the gaze pose in VIEW space at the predicted display time, with its location flags
//     and sample time (the plugin decides what counts as tracked).
// Same rule as everywhere: a call the runtime rejects is retried without VRKnob's additions, and
// without eye gaze the controllers keep working.

#include "layer_state.h"

namespace vrknob::xrlayer {

void setup_eye(XrInstance instance) {
    Layer& l = L();
    if (!l.eye_ext) return;
    resolve(l.next_GetSystem, "xrGetSystem");
    resolve(l.next_GetSystemProperties, "xrGetSystemProperties");
    if (XR_FAILED(l.next_StringToPath(instance, "/interaction_profiles/ext/eye_gaze_interaction", &l.eye_profile)) ||
        XR_FAILED(l.next_StringToPath(instance, "/user/eyes_ext/input/gaze_ext/pose", &l.eye_pose_path))) {
        l.eye_profile = l.eye_pose_path = XR_NULL_PATH;
        NOTE("eye gaze: no paths; no eye tracking");
    }
}

void create_eye_action(XrActionSet set) {
    Layer& l = L();
    if (!l.eye_ext || l.eye_profile == XR_NULL_PATH) return;
    XrActionCreateInfo ai{};
    ai.type = XR_TYPE_ACTION_CREATE_INFO;
    ai.actionType = XR_ACTION_TYPE_POSE_INPUT;
    copy_text(ai.actionName, sizeof ai.actionName, "eye_gaze");
    copy_text(ai.localizedActionName, sizeof ai.localizedActionName, "VRKnob eye gaze");
    XrAction eye = XR_NULL_HANDLE;
    if (XR_FAILED(l.next_CreateAction(set, &ai, &eye))) {
        NOTE("eye gaze: cannot create the action; no eye tracking");
        return;
    }
    std::lock_guard lk(l.mu);
    l.eye = eye;
}

XrResult suggest_eye_with_app(XrInstance instance, const XrInteractionProfileSuggestedBinding* s) {
    Layer& l = L();
    std::vector<XrActionSuggestedBinding> bindings(s->suggestedBindings, s->suggestedBindings + s->countSuggestedBindings);
    bindings.push_back({l.eye, l.eye_pose_path});
    XrInteractionProfileSuggestedBinding mine = *s;
    mine.countSuggestedBindings = static_cast<uint32_t>(bindings.size());
    mine.suggestedBindings = bindings.data();
    const XrResult r = l.next_Suggest(instance, &mine);
    if (XR_SUCCEEDED(r)) {
        std::lock_guard lk(l.mu);
        l.eye_bound = true;
        note_locked(false, "eye gaze binding added to the app's eye gaze profile (%u app bindings)",
                    s->countSuggestedBindings);
        return r;
    }
    NOTE("eye gaze: the runtime rejected the app's eye gaze profile with VRKnob's binding (XrResult %d)",
         static_cast<int>(r));
    return l.next_Suggest(instance, s);
}

void suggest_eye_before_attach() {
    Layer& l = L();
    if (l.eye == XR_NULL_HANDLE || l.eye_bound) return;
    const XrActionSuggestedBinding b{l.eye, l.eye_pose_path};
    XrInteractionProfileSuggestedBinding s{};
    s.type = XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING;
    s.interactionProfile = l.eye_profile;
    s.countSuggestedBindings = 1;
    s.suggestedBindings = &b;
    const XrResult r = l.next_Suggest(l.instance, &s);
    std::lock_guard lk(l.mu);
    l.eye_bound = XR_SUCCEEDED(r);
    if (l.eye_bound) note_locked(false, "eye gaze binding suggested");
    else note_locked(true, "eye gaze: the runtime rejected the eye gaze binding (XrResult %d); no eye tracking",
                     static_cast<int>(r));
}

/// supportsEyeGazeInteraction of the HMD system (false if it can't be asked).
bool system_supports_eye_gaze() {
    Layer& l = L();
    if (!l.next_GetSystem || !l.next_GetSystemProperties) return false;
    XrSystemGetInfo gi{};
    gi.type = XR_TYPE_SYSTEM_GET_INFO;
    gi.formFactor = XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;
    XrSystemId id = XR_NULL_SYSTEM_ID;
    if (XR_FAILED(l.next_GetSystem(l.instance, &gi, &id))) return false;
    XrSystemEyeGazeInteractionPropertiesEXT eye{};
    eye.type = XR_TYPE_SYSTEM_EYE_GAZE_INTERACTION_PROPERTIES_EXT;
    XrSystemProperties props{};
    props.type = XR_TYPE_SYSTEM_PROPERTIES;
    props.next = &eye;
    if (XR_FAILED(l.next_GetSystemProperties(l.instance, id, &props))) return false;
    return eye.supportsEyeGazeInteraction == XR_TRUE;
}

XrSpace create_eye_space(XrSession session) {
    Layer& l = L();
    if (l.eye == XR_NULL_HANDLE || !l.eye_bound) return XR_NULL_HANDLE;
    const bool supported = system_supports_eye_gaze();
    XrActionSpaceCreateInfo si{};
    si.type = XR_TYPE_ACTION_SPACE_CREATE_INFO;
    si.action = l.eye;
    si.poseInActionSpace.orientation.w = 1;
    XrSpace space = XR_NULL_HANDLE;
    const XrResult r = l.next_CreateActionSpace(session, &si, &space);
    std::lock_guard lk(l.mu);
    if (supported) l.state.flags |= kXrEyeGazeSupported;
    else l.state.flags &= ~kXrEyeGazeSupported;
    if (XR_FAILED(r)) {
        note_locked(true, "eye gaze: cannot create its space (XrResult %d); no eye tracking", static_cast<int>(r));
        return XR_NULL_HANDLE;
    }
    l.eye_logged_flags = ~0u;
    l.eye_flag_logs = 0;
    note_locked(false, "eye gaze: bound (extension %s); the system %s eye gaze", l.eye_ext_added ? "added by VRKnob" : "enabled by the app",
                supported ? "supports" : "does NOT report");
    return space;
}

void locate_eye(XrSpace eye, XrSpace view, XrTime time) {
    Layer& l = L();
    XrEyeGazeSampleTimeEXT st{};
    st.type = XR_TYPE_EYE_GAZE_SAMPLE_TIME_EXT;
    XrSpaceLocation loc{};
    loc.type = XR_TYPE_SPACE_LOCATION;
    loc.next = &st;
    const XrResult r = l.next_LocateSpace(eye, view, time, &loc);
    const std::uint32_t flags = XR_SUCCEEDED(r) ? static_cast<std::uint32_t>(loc.locationFlags) : 0u;
    std::lock_guard lk(l.mu);
    l.state.eye_flags = flags;
    if (flags & kXrLocOrientationValid) {
        l.state.eye_in_view = to_bridge(loc.pose);
        l.state.eye_time_ns = st.time;
    }
    // The first changes per session: which flags this runtime sets while tracking / after losing the eyes.
    const std::uint32_t shown = flags & 0xF;
    if (shown != l.eye_logged_flags && l.eye_flag_logs < 8) {
        l.eye_logged_flags = shown;
        ++l.eye_flag_logs;
        if (XR_FAILED(r))
            note_locked(false, "eye gaze: xrLocateSpace failed (XrResult %d)", static_cast<int>(r));
        else
            note_locked(false, "eye gaze: flags 0x%x (orientation %s%s, position %s%s), sample time %s", shown,
                        shown & kXrLocOrientationValid ? "valid" : "invalid",
                        shown & kXrLocOrientationTracked ? "+tracked" : "",
                        shown & kXrLocPositionValid ? "valid" : "invalid",
                        shown & kXrLocPositionTracked ? "+tracked" : "", st.time ? "set" : "not set");
    }
}

} // namespace vrknob::xrlayer
