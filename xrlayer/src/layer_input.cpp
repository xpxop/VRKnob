// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop
// VRKnob's OpenXR layer: the controller buttons (see layer_state.h, vrknob/xr_bridge.h).
//
// Own boolean/vector2 actions on the Touch profile (B/Y, A/X, stick click, trigger, grip, thumbstick)
// are read after every xrSyncActions. Inputs VRKnob claims (HandClaims: pressed while the grip is
// held) are hidden from the app: xrGetActionState* for the app's actions bound to them report
// released / zero (a both-hands query: the other hand's state), with consistent
// changedSinceLastSync. The plugin configures this with vrknob_xr_configure(); vibrations come
// through vrknob_xr_haptic().

#include "layer_state.h"

namespace vrknob::xrlayer {

void setup_inputs(XrInstance instance, bool functions) {
    Layer& l = L();
    bool inputs = functions &&
                  XR_SUCCEEDED(l.next_StringToPath(instance, "/user/hand/left/output/haptic", &l.haptic_path[0])) &&
                  XR_SUCCEEDED(l.next_StringToPath(instance, "/user/hand/right/output/haptic", &l.haptic_path[1]));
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
             make(XR_ACTION_TYPE_BOOLEAN_INPUT, "pad_touch", "trackpad touch", &l.in_touch) &&
             make(XR_ACTION_TYPE_VIBRATION_OUTPUT, "haptic", "VRKnob click", &l.haptic);
    if (!inputs) {
        l.in_stick = l.in_touch = l.haptic = XR_NULL_HANDLE;
        for (auto& a : l.in_bool) a = XR_NULL_HANDLE;
        NOTE("setup: no controller input actions; VR controller buttons stay with the app");
    }
}

std::vector<XrActionSuggestedBinding> input_bindings(XrInstance instance, const ProfileInputs& p) {
    Layer& l = L();
    std::vector<XrActionSuggestedBinding> out;
    if (l.in_stick == XR_NULL_HANDLE) return out;
    static constexpr const char* sides[2] = {"/user/hand/left/input/", "/user/hand/right/input/"};
    auto add = [&](XrAction a, int h, const char* comp) {
        XrPath path = XR_NULL_PATH;
        if (comp && XR_SUCCEEDED(l.next_StringToPath(instance, (std::string(sides[h]) + comp).c_str(), &path)))
            out.push_back({a, path});
    };
    for (int h = 0; h < 2; ++h) {
        for (int k = 0; k < 4; ++k) add(l.in_bool[k], h, p.button[k][h]);
        add(l.in_bool[kXrGrip], h, p.grip);
        add(l.in_stick, h, p.stick);
        add(l.in_touch, h, p.touch);
        out.push_back({l.haptic, l.haptic_path[h]});
    }
    return out;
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

XrResult XRAPI_CALL hook_CreateActionSet(XrInstance instance, const XrActionSetCreateInfo* ci, XrActionSet* set) {
    Layer& l = L();
    const XrResult r = l.next_CreateActionSet(instance, ci, set);
    if (XR_SUCCEEDED(r)) {
        std::lock_guard lk(l.mu);
        ++l.app_sets;
        note_locked(false, "app action set %s created (%d alive)", ci ? ci->actionSetName : "?", l.app_sets);
    }
    return r;
}

XrResult XRAPI_CALL hook_DestroyActionSet(XrActionSet set) {
    Layer& l = L();
    const XrResult r = l.next_DestroyActionSet(set);
    if (XR_SUCCEEDED(r)) {
        std::lock_guard lk(l.mu);
        l.app_sets = std::max(0, l.app_sets - 1);
        note_locked(false, "app action set destroyed (%d alive)", l.app_sets);
    }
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
        for (int h = 0; h < 2; ++h) {
            if (const auto it = l.app_bindings.find(prof[h]); it != l.app_bindings.end()) list[h] = it->second;
            const auto k = l.input_profiles.find(prof[h]);
            l.state.input[h].kind = k != l.input_profiles.end() ? k->second : kXrKindNone;
        }
    }
    // Path strings outside the lock (xrPathToString goes to the runtime).
    std::vector<std::pair<XrAction, std::string>> paths[2];
    for (int h = 0; h < 2; ++h)
        for (const auto& [a, p] : list[h]) paths[h].emplace_back(a, path_string(p));
    const std::string names[2] = {path_string(prof[0]), path_string(prof[1])};
    const ProfileInputs* inputs[2] = {profile_inputs(names[0]), profile_inputs(names[1])};
    std::lock_guard lk(l.mu);
    for (auto& [a, info] : l.app_actions) info.bound[0] = info.bound[1] = 0;
    for (int h = 0; h < 2; ++h)
        for (const auto& [a, path] : paths[h]) {
            const BoundInput b = bound_input(inputs[h], path);
            const auto it = l.app_actions.find(a);
            if (b.hand != h || it == l.app_actions.end()) continue; // a hand's own profile only
            it->second.bound[b.hand] |= 1u << b.input;
        }
    auto buttons = [&](int h) {
        if (names[h].empty()) return "";
        if (l.state.input[h].kind != kXrKindNone) return " (buttons read)";
        return inputs[h] ? " (buttons NOT bound)" : " (no VRKnob buttons for it)";
    };
    note_locked(false, "current profiles: left %s%s, right %s%s", names[0].empty() ? "none" : names[0].c_str(),
                buttons(0), names[1].empty() ? "none" : names[1].c_str(), buttons(1));
    for (const auto& [a, info] : l.app_actions)
        if (l.verbose && (info.bound[0] | info.bound[1]))
            note_locked(false, "  app action %s reads claimable inputs left 0x%x, right 0x%x", info.name.c_str(),
                        info.bound[0], info.bound[1]);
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
    bool pad[2];
    {
        std::lock_guard lk(l.mu);
        threshold[0] = l.cfg.stick_threshold[0];
        threshold[1] = l.cfg.stick_threshold[1];
        for (int h = 0; h < 2; ++h) {
            const ProfileInputs* p = profile_inputs(static_cast<XrControllerKind>(l.state.input[h].kind));
            pad[h] = p && p->touch;
        }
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
            if (!pad[h] && std::hypot(sx[h], sy[h]) > threshold[h]) down[h] |= 1u << kXrStick;
        }
        if (pad[h]) { // trackpad: "down" while touched; no position without a finger on it
            XrActionStateGetInfo ti = gi;
            ti.action = l.in_touch;
            XrActionStateBoolean ts{};
            ts.type = XR_TYPE_ACTION_STATE_BOOLEAN;
            if (XR_SUCCEEDED(l.next_GetBool(session, &ti, &ts)) && ts.isActive && ts.currentState)
                down[h] |= 1u << kXrStick;
            else
                sx[h] = sy[h] = 0;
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

namespace {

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

} // namespace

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

} // namespace vrknob::xrlayer

using namespace vrknob::xrlayer;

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
