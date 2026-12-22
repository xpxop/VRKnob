// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop
// The OpenXR layer (xrlayer/src/layer.cpp) against a fake loader + runtime: the test loads the real
// layer library, negotiates like the OpenXR loader, creates an instance through it and makes the
// calls X-Plane makes. Linux only (dlopen); the Windows DLL is the same code.

#include "layer_logic.h"
#include "vrknob/xr_bridge.h"

#include <openxr/openxr.h>
#include <openxr/openxr_loader_negotiation.h>

#include <doctest/doctest.h>

#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#ifdef __linux__
#include <dlfcn.h>

using namespace vrknob;

namespace {

// ---- the fake runtime ------------------------------------------------------------------------------

struct Fake {
    std::map<std::string, XrPath> paths;
    std::map<XrPath, std::string> names;
    std::map<std::string, std::size_t> suggested; ///< profile -> number of bindings accepted
    std::size_t attached_sets = 0, synced_sets = 0;
    int spaces_created = 0, spaces_destroyed = 0, sessions_destroyed = 0, instances_destroyed = 0;
    bool reject_extra_bindings = false; ///< bindings beyond the app's 1 are an error
    bool reject_extra_sets = false;     ///< more than 1 action set on attach is an error
    std::uintptr_t next_handle = 100;
    // Inputs: bindings of the last suggestion per profile, physical input values by path.
    std::map<std::string, std::vector<XrActionSuggestedBinding>> bindings;
    std::map<std::string, float> value;                    ///< e.g. "/user/hand/right/input/a/click"
    std::map<std::string, std::pair<float, float>> stick;  ///< "/user/hand/right/input/thumbstick"
    struct Haptic {
        std::string hand;
        float amplitude;
        XrDuration duration;
    };
    std::vector<Haptic> haptics;
    // Like VDXR: bindings can't be suggested while an action set that was attached is still alive.
    std::vector<XrActionSet> attached;
    int sets_destroyed = 0;
    std::string profile = "/interaction_profiles/oculus/touch_controller"; ///< current profile of both hands
    // Eye gaze: the runtime has XR_EXT_eye_gaze_interaction (else the instance is refused with it).
    bool eye = false;
    bool eye_enabled = false; ///< the instance was created with the extension
    int instance_creates = 0;
    bool fail_locate = false; ///< xrLocateSpace returns XR_ERROR_TIME_INVALID
    std::set<XrSpace> view_spaces;  ///< VIEW reference spaces: located as the head
    std::set<XrSpace> local_spaces; ///< LOCAL reference spaces: located as the identity
    XrPosef head{{0, 0, 0, 1}, {0, 0.1f, 0}};
    XrSpaceLocationFlags head_flags = XR_SPACE_LOCATION_POSITION_VALID_BIT | XR_SPACE_LOCATION_ORIENTATION_VALID_BIT;
    int frames_ended = 0;
    std::map<XrAction, std::string> action_names;
    std::map<XrAction, uint32_t> action_subpaths;
    std::map<XrSpace, XrAction> space_actions;
    XrSpaceLocationFlags eye_flags = XR_SPACE_LOCATION_ORIENTATION_VALID_BIT | XR_SPACE_LOCATION_ORIENTATION_TRACKED_BIT |
                                     XR_SPACE_LOCATION_POSITION_VALID_BIT;
    XrPosef hand_aim{{0, 0, 0, 1}, {0.25f, -0.3f, -0.2f}}; ///< every other action space
    // Swapchains and the layers of the last accepted frame.
    std::vector<int64_t> formats = {10, 91};
    int swapchains = 0, images_released = 0, frames_refused = 0;
    bool refuse_quads = false; ///< frames with a quad layer are XR_ERROR_LAYER_INVALID
    uint32_t frame_layers = 0;
    std::vector<XrCompositionLayerQuad> quads;
};
Fake g;

template <class H> H new_handle() { return reinterpret_cast<H>(g.next_handle++); }

XrResult XRAPI_CALL f_StringToPath(XrInstance, const char* s, XrPath* p) {
    auto [it, fresh] = g.paths.try_emplace(s, static_cast<XrPath>(g.paths.size() + 1));
    if (fresh) g.names[it->second] = s;
    *p = it->second;
    return XR_SUCCESS;
}
XrResult XRAPI_CALL f_PathToString(XrInstance, XrPath p, uint32_t cap, uint32_t* n, char* buf) {
    const std::string& s = g.names[p];
    *n = static_cast<uint32_t>(s.size() + 1);
    if (cap >= *n) std::memcpy(buf, s.c_str(), *n);
    return XR_SUCCESS;
}
XrResult XRAPI_CALL f_Suggest(XrInstance, const XrInteractionProfileSuggestedBinding* s) {
    if (!g.attached.empty()) return XR_ERROR_ACTIONSETS_ALREADY_ATTACHED;
    if (g.names[s->interactionProfile] == "/interaction_profiles/ext/eye_gaze_interaction" && !g.eye_enabled)
        return XR_ERROR_PATH_UNSUPPORTED;
    if (g.reject_extra_bindings && s->countSuggestedBindings > 1) return XR_ERROR_PATH_UNSUPPORTED;
    g.suggested[g.names[s->interactionProfile]] = s->countSuggestedBindings;
    g.bindings[g.names[s->interactionProfile]].assign(s->suggestedBindings,
                                                       s->suggestedBindings + s->countSuggestedBindings);
    return XR_SUCCESS;
}
/// Physical inputs bound to `info` (Touch profile), limited to the subaction path's hand.
std::vector<std::string> bound_paths(const XrActionStateGetInfo* info) {
    std::vector<std::string> out;
    const std::string hand = info->subactionPath ? g.names[info->subactionPath] + "/" : std::string();
    for (const auto& b : g.bindings[g.profile])
        if (b.action == info->action && g.names[b.binding].starts_with(hand)) out.push_back(g.names[b.binding]);
    return out;
}
XrResult XRAPI_CALL f_GetBool(XrSession, const XrActionStateGetInfo* info, XrActionStateBoolean* st) {
    const auto paths = bound_paths(info);
    st->isActive = paths.empty() ? XR_FALSE : XR_TRUE;
    st->currentState = XR_FALSE;
    for (const auto& p : paths)
        if (g.value[p] > 0.5f) st->currentState = XR_TRUE;
    st->changedSinceLastSync = XR_FALSE;
    return XR_SUCCESS;
}
XrResult XRAPI_CALL f_GetFloat(XrSession, const XrActionStateGetInfo* info, XrActionStateFloat* st) {
    const auto paths = bound_paths(info);
    st->isActive = paths.empty() ? XR_FALSE : XR_TRUE;
    st->currentState = 0;
    for (const auto& p : paths) st->currentState = std::max(st->currentState, g.value[p]);
    st->changedSinceLastSync = XR_FALSE;
    return XR_SUCCESS;
}
XrResult XRAPI_CALL f_GetVec2(XrSession, const XrActionStateGetInfo* info, XrActionStateVector2f* st) {
    const auto paths = bound_paths(info);
    st->isActive = paths.empty() ? XR_FALSE : XR_TRUE;
    st->currentState = {0, 0};
    for (const auto& p : paths) {
        const auto [x, y] = g.stick[p];
        if (std::hypot(x, y) > std::hypot(st->currentState.x, st->currentState.y)) st->currentState = {x, y};
    }
    st->changedSinceLastSync = XR_FALSE;
    return XR_SUCCESS;
}
XrResult XRAPI_CALL f_ApplyHaptic(XrSession, const XrHapticActionInfo* info, const XrHapticBaseHeader* h) {
    const auto* v = reinterpret_cast<const XrHapticVibration*>(h);
    g.haptics.push_back({g.names[info->subactionPath], v->amplitude, v->duration});
    return XR_SUCCESS;
}
XrResult XRAPI_CALL f_GetProfile(XrSession, XrPath, XrInteractionProfileState* st) {
    st->interactionProfile = g.paths[g.profile];
    return XR_SUCCESS;
}
XrResult XRAPI_CALL f_PollEvent(XrInstance, XrEventDataBuffer*) { return XR_EVENT_UNAVAILABLE; }
XrResult XRAPI_CALL f_Attach(XrSession, const XrSessionActionSetsAttachInfo* a) {
    if (g.reject_extra_sets && a->countActionSets > 1) return XR_ERROR_VALIDATION_FAILURE;
    g.attached_sets = a->countActionSets;
    g.attached.insert(g.attached.end(), a->actionSets, a->actionSets + a->countActionSets);
    return XR_SUCCESS;
}
XrResult XRAPI_CALL f_DestroyActionSet(XrActionSet set) {
    ++g.sets_destroyed;
    std::erase(g.attached, set);
    return XR_SUCCESS;
}
XrResult XRAPI_CALL f_Sync(XrSession, const XrActionsSyncInfo* s) {
    g.synced_sets = s->countActiveActionSets;
    return XR_SUCCESS;
}
XrResult XRAPI_CALL f_WaitFrame(XrSession, const XrFrameWaitInfo*, XrFrameState* fs) {
    fs->predictedDisplayTime = 123456789;
    fs->shouldRender = XR_TRUE;
    return XR_SUCCESS;
}
XrResult XRAPI_CALL f_CreateActionSet(XrInstance, const XrActionSetCreateInfo*, XrActionSet* s) {
    *s = new_handle<XrActionSet>();
    return XR_SUCCESS;
}
XrResult XRAPI_CALL f_CreateAction(XrActionSet, const XrActionCreateInfo* ci, XrAction* a) {
    *a = new_handle<XrAction>();
    g.action_names[*a] = ci->actionName;
    g.action_subpaths[*a] = ci->countSubactionPaths;
    return XR_SUCCESS;
}
XrResult XRAPI_CALL f_CreateActionSpace(XrSession, const XrActionSpaceCreateInfo* ci, XrSpace* s) {
    ++g.spaces_created;
    *s = new_handle<XrSpace>();
    g.space_actions[*s] = ci->action;
    return XR_SUCCESS;
}
XrResult XRAPI_CALL f_CreateReferenceSpace(XrSession, const XrReferenceSpaceCreateInfo* ci, XrSpace* s) {
    CHECK((ci->referenceSpaceType == XR_REFERENCE_SPACE_TYPE_VIEW || ci->referenceSpaceType == XR_REFERENCE_SPACE_TYPE_LOCAL));
    ++g.spaces_created;
    *s = new_handle<XrSpace>();
    (ci->referenceSpaceType == XR_REFERENCE_SPACE_TYPE_VIEW ? g.view_spaces : g.local_spaces).insert(*s);
    return XR_SUCCESS;
}
XrResult XRAPI_CALL f_DestroySpace(XrSpace) {
    ++g.spaces_destroyed;
    return XR_SUCCESS;
}
XrResult XRAPI_CALL f_LocateSpace(XrSpace space, XrSpace, XrTime t, XrSpaceLocation* loc) {
    CHECK(t == 123456789);
    if (g.fail_locate) return XR_ERROR_TIME_INVALID;
    if (g.view_spaces.contains(space)) {
        loc->locationFlags = g.head_flags;
        loc->pose = g.head;
        return XR_SUCCESS;
    }
    if (g.local_spaces.contains(space)) { // the app's base stands in for LOCAL itself
        loc->locationFlags = XR_SPACE_LOCATION_POSITION_VALID_BIT | XR_SPACE_LOCATION_ORIENTATION_VALID_BIT;
        loc->pose = {{0, 0, 0, 1}, {0, 0, 0}};
        return XR_SUCCESS;
    }
    if (g.action_names[g.space_actions[space]] == "eye_gaze") {
        loc->locationFlags = g.eye_flags;
        loc->pose.position = {0, 0, 0};
        loc->pose.orientation = {0.0f, 0.258819f, 0.0f, 0.965926f}; // 30 deg to the left
        for (auto* n = static_cast<XrBaseOutStructure*>(loc->next); n; n = n->next)
            if (n->type == XR_TYPE_EYE_GAZE_SAMPLE_TIME_EXT) reinterpret_cast<XrEyeGazeSampleTimeEXT*>(n)->time = 123450000;
        return XR_SUCCESS;
    }
    loc->locationFlags = XR_SPACE_LOCATION_POSITION_VALID_BIT | XR_SPACE_LOCATION_ORIENTATION_VALID_BIT;
    loc->pose = g.hand_aim;
    return XR_SUCCESS;
}
XrResult XRAPI_CALL f_GetInstanceProperties(XrInstance, XrInstanceProperties* p) {
    std::strcpy(p->runtimeName, "FakeRuntime");
    p->runtimeVersion = XR_MAKE_VERSION(1, 2, 3);
    return XR_SUCCESS;
}
XrResult XRAPI_CALL f_GetSystem(XrInstance, const XrSystemGetInfo* gi, XrSystemId* id) {
    CHECK(gi->formFactor == XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY);
    *id = 7;
    return XR_SUCCESS;
}
XrResult XRAPI_CALL f_GetSystemProperties(XrInstance, XrSystemId id, XrSystemProperties* p) {
    CHECK(id == 7);
    for (auto* n = static_cast<XrBaseOutStructure*>(p->next); n; n = n->next)
        if (n->type == XR_TYPE_SYSTEM_EYE_GAZE_INTERACTION_PROPERTIES_EXT)
            reinterpret_cast<XrSystemEyeGazeInteractionPropertiesEXT*>(n)->supportsEyeGazeInteraction =
                g.eye ? XR_TRUE : XR_FALSE;
    return XR_SUCCESS;
}
XrResult XRAPI_CALL f_DestroySession(XrSession) {
    ++g.sessions_destroyed;
    return XR_SUCCESS;
}
XrResult XRAPI_CALL f_DestroyInstance(XrInstance) {
    ++g.instances_destroyed;
    return XR_SUCCESS;
}

XrResult XRAPI_CALL f_EndFrame(XrSession, const XrFrameEndInfo* info) {
    std::vector<XrCompositionLayerQuad> quads;
    for (uint32_t i = 0; i < info->layerCount; ++i)
        if (info->layers[i]->type == XR_TYPE_COMPOSITION_LAYER_QUAD)
            quads.push_back(*reinterpret_cast<const XrCompositionLayerQuad*>(info->layers[i]));
    if (g.refuse_quads && !quads.empty()) {
        ++g.frames_refused;
        return XR_ERROR_LAYER_INVALID;
    }
    ++g.frames_ended;
    g.frame_layers = info->layerCount;
    g.quads = quads;
    return XR_SUCCESS;
}
XrResult XRAPI_CALL f_EnumerateSwapchainFormats(XrSession, uint32_t cap, uint32_t* n, int64_t* out) {
    *n = static_cast<uint32_t>(g.formats.size());
    if (cap == 0) return XR_SUCCESS;
    if (cap < *n) return XR_ERROR_SIZE_INSUFFICIENT;
    std::copy(g.formats.begin(), g.formats.end(), out);
    return XR_SUCCESS;
}
XrResult XRAPI_CALL f_CreateSwapchain(XrSession, const XrSwapchainCreateInfo* ci, XrSwapchain* s) {
    CHECK(ci->format == 91);
    CHECK(ci->width == 20 * 128);
    CHECK(ci->height == 128);
    ++g.swapchains;
    *s = new_handle<XrSwapchain>();
    return XR_SUCCESS;
}
XrResult XRAPI_CALL f_DestroySwapchain(XrSwapchain) {
    return XR_SUCCESS;
}
XrResult XRAPI_CALL f_EnumerateSwapchainImages(XrSwapchain, uint32_t, uint32_t* n, XrSwapchainImageBaseHeader*) {
    *n = 0;
    return XR_SUCCESS;
}
XrResult XRAPI_CALL f_AcquireSwapchainImage(XrSwapchain, const XrSwapchainImageAcquireInfo*, uint32_t* index) {
    *index = 0;
    return XR_SUCCESS;
}
XrResult XRAPI_CALL f_WaitSwapchainImage(XrSwapchain, const XrSwapchainImageWaitInfo*) {
    return XR_SUCCESS;
}
XrResult XRAPI_CALL f_ReleaseSwapchainImage(XrSwapchain, const XrSwapchainImageReleaseInfo*) {
    ++g.images_released;
    return XR_SUCCESS;
}

XrResult XRAPI_CALL f_gipa(XrInstance, const char* name, PFN_xrVoidFunction* fn) {
    static const std::map<std::string, PFN_xrVoidFunction> table = {
        {"xrStringToPath", reinterpret_cast<PFN_xrVoidFunction>(&f_StringToPath)},
        {"xrPathToString", reinterpret_cast<PFN_xrVoidFunction>(&f_PathToString)},
        {"xrSuggestInteractionProfileBindings", reinterpret_cast<PFN_xrVoidFunction>(&f_Suggest)},
        {"xrAttachSessionActionSets", reinterpret_cast<PFN_xrVoidFunction>(&f_Attach)},
        {"xrSyncActions", reinterpret_cast<PFN_xrVoidFunction>(&f_Sync)},
        {"xrWaitFrame", reinterpret_cast<PFN_xrVoidFunction>(&f_WaitFrame)},
        {"xrEndFrame", reinterpret_cast<PFN_xrVoidFunction>(&f_EndFrame)},
        {"xrEnumerateSwapchainFormats", reinterpret_cast<PFN_xrVoidFunction>(&f_EnumerateSwapchainFormats)},
        {"xrCreateSwapchain", reinterpret_cast<PFN_xrVoidFunction>(&f_CreateSwapchain)},
        {"xrDestroySwapchain", reinterpret_cast<PFN_xrVoidFunction>(&f_DestroySwapchain)},
        {"xrEnumerateSwapchainImages", reinterpret_cast<PFN_xrVoidFunction>(&f_EnumerateSwapchainImages)},
        {"xrAcquireSwapchainImage", reinterpret_cast<PFN_xrVoidFunction>(&f_AcquireSwapchainImage)},
        {"xrWaitSwapchainImage", reinterpret_cast<PFN_xrVoidFunction>(&f_WaitSwapchainImage)},
        {"xrReleaseSwapchainImage", reinterpret_cast<PFN_xrVoidFunction>(&f_ReleaseSwapchainImage)},
        {"xrCreateActionSet", reinterpret_cast<PFN_xrVoidFunction>(&f_CreateActionSet)},
        {"xrDestroyActionSet", reinterpret_cast<PFN_xrVoidFunction>(&f_DestroyActionSet)},
        {"xrCreateAction", reinterpret_cast<PFN_xrVoidFunction>(&f_CreateAction)},
        {"xrCreateActionSpace", reinterpret_cast<PFN_xrVoidFunction>(&f_CreateActionSpace)},
        {"xrCreateReferenceSpace", reinterpret_cast<PFN_xrVoidFunction>(&f_CreateReferenceSpace)},
        {"xrDestroySpace", reinterpret_cast<PFN_xrVoidFunction>(&f_DestroySpace)},
        {"xrLocateSpace", reinterpret_cast<PFN_xrVoidFunction>(&f_LocateSpace)},
        {"xrGetInstanceProperties", reinterpret_cast<PFN_xrVoidFunction>(&f_GetInstanceProperties)},
        {"xrDestroySession", reinterpret_cast<PFN_xrVoidFunction>(&f_DestroySession)},
        {"xrDestroyInstance", reinterpret_cast<PFN_xrVoidFunction>(&f_DestroyInstance)},
        {"xrGetActionStateBoolean", reinterpret_cast<PFN_xrVoidFunction>(&f_GetBool)},
        {"xrGetActionStateFloat", reinterpret_cast<PFN_xrVoidFunction>(&f_GetFloat)},
        {"xrGetActionStateVector2f", reinterpret_cast<PFN_xrVoidFunction>(&f_GetVec2)},
        {"xrApplyHapticFeedback", reinterpret_cast<PFN_xrVoidFunction>(&f_ApplyHaptic)},
        {"xrGetCurrentInteractionProfile", reinterpret_cast<PFN_xrVoidFunction>(&f_GetProfile)},
        {"xrPollEvent", reinterpret_cast<PFN_xrVoidFunction>(&f_PollEvent)},
        {"xrGetSystem", reinterpret_cast<PFN_xrVoidFunction>(&f_GetSystem)},
        {"xrGetSystemProperties", reinterpret_cast<PFN_xrVoidFunction>(&f_GetSystemProperties)},
    };
    const auto it = table.find(name);
    *fn = it == table.end() ? nullptr : it->second;
    return it == table.end() ? XR_ERROR_FUNCTION_UNSUPPORTED : XR_SUCCESS;
}

XrResult XRAPI_CALL f_create_instance(const XrInstanceCreateInfo* ci, const XrApiLayerCreateInfo* li, XrInstance* i) {
    CHECK(li->nextInfo == nullptr); // the layer passed its own entry on
    ++g.instance_creates;
    bool eye = false;
    for (uint32_t k = 0; k < ci->enabledExtensionCount; ++k)
        eye = eye || std::string(ci->enabledExtensionNames[k]) == XR_EXT_EYE_GAZE_INTERACTION_EXTENSION_NAME;
    if (eye && !g.eye) return XR_ERROR_EXTENSION_NOT_PRESENT;
    g.eye_enabled = eye;
    *i = reinterpret_cast<XrInstance>(std::uintptr_t{1});
    return XR_SUCCESS;
}

// ---- the layer, as the loader sees it ------------------------------------------------------------

struct LoadedLayer {
    void* lib = nullptr;
    PFN_xrGetInstanceProcAddr gipa = nullptr;
    PFN_xrCreateApiLayerInstance create = nullptr;
    XrGetStateFn get_state = nullptr;
    XrConfigureFn configure = nullptr;
    XrHapticFn haptic = nullptr;

    explicit LoadedLayer(const char* name = kXrLayerName) {
        lib = dlopen(VRKNOB_XR_LAYER_PATH, RTLD_NOW | RTLD_LOCAL);
        REQUIRE_MESSAGE(lib, dlerror());
        auto negotiate = reinterpret_cast<PFN_xrNegotiateLoaderApiLayerInterface>(
            dlsym(lib, "xrNegotiateLoaderApiLayerInterface"));
        get_state = reinterpret_cast<XrGetStateFn>(dlsym(lib, kXrGetStateExport));
        configure = reinterpret_cast<XrConfigureFn>(dlsym(lib, kXrConfigureExport));
        haptic = reinterpret_cast<XrHapticFn>(dlsym(lib, kXrHapticExport));
        REQUIRE(configure);
        REQUIRE(haptic);
        REQUIRE(negotiate);
        REQUIRE(get_state);
        XrNegotiateLoaderInfo info{};
        info.structType = XR_LOADER_INTERFACE_STRUCT_LOADER_INFO;
        info.structVersion = XR_LOADER_INFO_STRUCT_VERSION;
        info.structSize = sizeof info;
        info.minInterfaceVersion = 1;
        info.maxInterfaceVersion = XR_CURRENT_LOADER_API_LAYER_VERSION;
        info.minApiVersion = XR_MAKE_VERSION(1, 0, 0);
        info.maxApiVersion = XR_MAKE_VERSION(1, 0x3ff, 0xfff);
        XrNegotiateApiLayerRequest req{};
        req.structType = XR_LOADER_INTERFACE_STRUCT_API_LAYER_REQUEST;
        req.structVersion = XR_API_LAYER_INFO_STRUCT_VERSION;
        req.structSize = sizeof req;
        REQUIRE(negotiate(&info, name, &req) == XR_SUCCESS);
        CHECK(XR_VERSION_MAJOR(req.layerApiVersion) == 1);
        CHECK(XR_VERSION_MINOR(req.layerApiVersion) == 0);
        gipa = req.getInstanceProcAddr;
        create = req.createApiLayerInstance;
    }
    ~LoadedLayer() { dlclose(lib); }

    XrInstance create_instance(std::vector<const char*> extensions = {}) {
        XrApiLayerNextInfo next{};
        next.structType = XR_LOADER_INTERFACE_STRUCT_API_LAYER_NEXT_INFO;
        next.structVersion = XR_API_LAYER_NEXT_INFO_STRUCT_VERSION;
        next.structSize = sizeof next;
        next.nextGetInstanceProcAddr = &f_gipa;
        next.nextCreateApiLayerInstance = &f_create_instance;
        XrApiLayerCreateInfo li{};
        li.structType = XR_LOADER_INTERFACE_STRUCT_API_LAYER_CREATE_INFO;
        li.structVersion = XR_API_LAYER_CREATE_INFO_STRUCT_VERSION;
        li.structSize = sizeof li;
        li.nextInfo = &next;
        XrInstanceCreateInfo ci{};
        ci.type = XR_TYPE_INSTANCE_CREATE_INFO;
        ci.enabledExtensionCount = static_cast<uint32_t>(extensions.size());
        ci.enabledExtensionNames = extensions.data();
        XrInstance inst = XR_NULL_HANDLE;
        REQUIRE(create(&ci, &li, &inst) == XR_SUCCESS);
        return inst;
    }
    template <class F> F fn(XrInstance inst, const char* name) {
        PFN_xrVoidFunction f = nullptr;
        REQUIRE(gipa(inst, name, &f) == XR_SUCCESS);
        REQUIRE(f);
        return reinterpret_cast<F>(f);
    }
    XrBridgeState state() {
        XrBridgeState s;
        REQUIRE(get_state(&s) == 1);
        return s;
    }
};

/// What X-Plane does with one profile, one action set and one session; returns the session.
XrSession run_app(LoadedLayer& layer, XrInstance inst) {
    XrPath profile = 0, binding = 0;
    f_StringToPath(inst, "/interaction_profiles/oculus/touch_controller", &profile);
    f_StringToPath(inst, "/user/hand/right/input/trigger/value", &binding);
    const XrActionSet app_set = new_handle<XrActionSet>();
    const XrActionSuggestedBinding app_binding{new_handle<XrAction>(), binding};
    XrInteractionProfileSuggestedBinding sb{};
    sb.type = XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING;
    sb.interactionProfile = profile;
    sb.countSuggestedBindings = 1;
    sb.suggestedBindings = &app_binding;
    CHECK(layer.fn<PFN_xrSuggestInteractionProfileBindings>(inst, "xrSuggestInteractionProfileBindings")(inst, &sb) ==
          XR_SUCCESS);

    const XrSession session = new_handle<XrSession>();
    XrSessionActionSetsAttachInfo ai{};
    ai.type = XR_TYPE_SESSION_ACTION_SETS_ATTACH_INFO;
    ai.countActionSets = 1;
    ai.actionSets = &app_set;
    CHECK(layer.fn<PFN_xrAttachSessionActionSets>(inst, "xrAttachSessionActionSets")(session, &ai) == XR_SUCCESS);

    const XrActiveActionSet active{app_set, XR_NULL_PATH};
    XrActionsSyncInfo si{};
    si.type = XR_TYPE_ACTIONS_SYNC_INFO;
    si.countActiveActionSets = 1;
    si.activeActionSets = &active;
    CHECK(layer.fn<PFN_xrSyncActions>(inst, "xrSyncActions")(session, &si) == XR_SUCCESS);

    XrFrameState fs{};
    fs.type = XR_TYPE_FRAME_STATE;
    CHECK(layer.fn<PFN_xrWaitFrame>(inst, "xrWaitFrame")(session, nullptr, &fs) == XR_SUCCESS);
    CHECK(fs.predictedDisplayTime == 123456789); // the app's result is untouched
    return session;
}

void end(LoadedLayer& layer, XrInstance inst, XrSession session) {
    CHECK(layer.fn<PFN_xrDestroySession>(inst, "xrDestroySession")(session) == XR_SUCCESS);
    CHECK(layer.fn<PFN_xrDestroyInstance>(inst, "xrDestroyInstance")(inst) == XR_SUCCESS);
}

} // namespace

TEST_CASE("xr layer (fake runtime): aim bindings, action set, poses in view space") {
    setenv("VRKNOB_XR_ANY_PROCESS", "1", 1);
    unsetenv("VRKNOB_XR_EYE");
    g = Fake{};
    LoadedLayer layer;
    const XrInstance inst = layer.create_instance();
    XrBridgeState s = layer.state();
    CHECK((s.flags & kXrInstance));
    CHECK(std::string(s.runtime) == "FakeRuntime");

    const XrSession session = run_app(layer, inst);
    // app's 1 + left/right aim + per hand 5 buttons, thumbstick, haptic
    CHECK(g.suggested["/interaction_profiles/oculus/touch_controller"] == 1 + 2 + 14);
    CHECK(g.attached_sets == 2);
    CHECK(g.synced_sets == 2);
    CHECK(g.spaces_created == 3); // two aim spaces + VIEW (the runtime has no eye gaze)
    CHECK(g.instance_creates == 2); // tried with XR_EXT_eye_gaze_interaction, then as the app asked
    CHECK_FALSE(g.eye_enabled);
    s = layer.state();
    CHECK_FALSE((s.flags & (kXrEyeExtension | kXrEyeGazeReady | kXrEyeGazeSupported)));
    CHECK(s.eye_flags == 0);
    CHECK((s.flags & kXrAttached));
    CHECK((s.flags & kXrSessionRunning));
    CHECK_FALSE((s.flags & kXrDisabled));
    CHECK(s.frame == 1);
    CHECK(s.display_time_ns == 123456789);
    CHECK(s.hand_valid[0] == 1);
    CHECK(s.hand_valid[1] == 1);
    CHECK(s.hand_in_view[1].px == doctest::Approx(0.25f));
    CHECK(s.hand_in_view[1].pz == doctest::Approx(-0.2f));
    CHECK(std::string(s.profiles) == "/interaction_profiles/oculus/touch_controller");

    end(layer, inst, session);
    CHECK(g.spaces_destroyed == 3);
    CHECK(g.sessions_destroyed == 1);
    CHECK(g.instances_destroyed == 1);
    CHECK(layer.state().flags == 0);

    // The size/version handshake protects against a stale plugin/layer pair.
    XrBridgeState wrong;
    wrong.version = kXrBridgeVersion + 1;
    CHECK(layer.get_state(&wrong) == 0);
}

TEST_CASE("xr layer (fake runtime): rejected additions fall back to the app's own calls") {
    setenv("VRKNOB_XR_ANY_PROCESS", "1", 1);
    {
        g = Fake{};
        g.reject_extra_bindings = true;
        LoadedLayer layer;
        const XrInstance inst = layer.create_instance();
        const XrSession session = run_app(layer, inst);
        CHECK(g.suggested["/interaction_profiles/oculus/touch_controller"] == 1); // the app's binding only
        CHECK(g.attached_sets == 1);  // nothing suggested -> own set not attached
        CHECK(g.synced_sets == 1);
        CHECK(g.spaces_created == 0);
        CHECK(layer.state().hand_valid[1] == 0);
        end(layer, inst, session);
    }
    {
        g = Fake{};
        g.reject_extra_sets = true;
        LoadedLayer layer;
        const XrInstance inst = layer.create_instance();
        const XrSession session = run_app(layer, inst);
        CHECK(g.attached_sets == 1); // the app's attach went through unchanged
        CHECK(g.synced_sets == 1);
        const XrBridgeState s = layer.state();
        CHECK((s.flags & kXrDisabled));
        CHECK(std::string(s.status).find("disabled") != std::string::npos);
        end(layer, inst, session);
    }
}

TEST_CASE("xr layer (fake runtime): controller buttons are VRKnob's while the grip is held") {
    setenv("VRKNOB_XR_ANY_PROCESS", "1", 1);
    g = Fake{};
    LoadedLayer layer;
    const XrInstance inst = layer.create_instance();
    auto path = [&](const char* s) {
        XrPath p = 0;
        f_StringToPath(inst, s, &p);
        return p;
    };
    const XrPath hands[2] = {path("/user/hand/left"), path("/user/hand/right")};
    // X-Plane-like actions, created through the layer.
    const auto create = layer.fn<PFN_xrCreateAction>(inst, "xrCreateAction");
    const XrActionSet app_set = new_handle<XrActionSet>();
    auto action = [&](const char* name, XrActionType type, bool both_hands) {
        XrActionCreateInfo ci{};
        ci.type = XR_TYPE_ACTION_CREATE_INFO;
        ci.actionType = type;
        std::strcpy(ci.actionName, name);
        ci.countSubactionPaths = both_hands ? 2 : 0;
        ci.subactionPaths = both_hands ? hands : nullptr;
        XrAction a = XR_NULL_HANDLE;
        REQUIRE(create(app_set, &ci, &a) == XR_SUCCESS);
        return a;
    };
    const XrAction select = action("select", XR_ACTION_TYPE_BOOLEAN_INPUT, true);
    const XrAction a_btn = action("a_button", XR_ACTION_TYPE_BOOLEAN_INPUT, false);
    const XrAction grab = action("grab", XR_ACTION_TYPE_FLOAT_INPUT, true);
    const XrAction move = action("move", XR_ACTION_TYPE_VECTOR2F_INPUT, true);
    const XrAction menu = action("menu", XR_ACTION_TYPE_BOOLEAN_INPUT, false);
    const XrActionSuggestedBinding app_bindings[] = {
        {select, path("/user/hand/left/input/trigger/value")}, {select, path("/user/hand/right/input/trigger/value")},
        {a_btn, path("/user/hand/right/input/a/click")},       {grab, path("/user/hand/left/input/squeeze/value")},
        {grab, path("/user/hand/right/input/squeeze/value")},  {move, path("/user/hand/left/input/thumbstick")},
        {move, path("/user/hand/right/input/thumbstick")},     {menu, path("/user/hand/left/input/menu/click")}};
    XrInteractionProfileSuggestedBinding sb{};
    sb.type = XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING;
    sb.interactionProfile = path("/interaction_profiles/oculus/touch_controller");
    sb.countSuggestedBindings = 8;
    sb.suggestedBindings = app_bindings;
    REQUIRE(layer.fn<PFN_xrSuggestInteractionProfileBindings>(inst, "xrSuggestInteractionProfileBindings")(inst, &sb) ==
            XR_SUCCESS);
    CHECK(g.suggested["/interaction_profiles/oculus/touch_controller"] == 8 + 2 + 14);
    const XrSession session = new_handle<XrSession>();
    XrSessionActionSetsAttachInfo ai{};
    ai.type = XR_TYPE_SESSION_ACTION_SETS_ATTACH_INFO;
    ai.countActionSets = 1;
    ai.actionSets = &app_set;
    REQUIRE(layer.fn<PFN_xrAttachSessionActionSets>(inst, "xrAttachSessionActionSets")(session, &ai) == XR_SUCCESS);

    const auto sync = layer.fn<PFN_xrSyncActions>(inst, "xrSyncActions");
    const auto wait = layer.fn<PFN_xrWaitFrame>(inst, "xrWaitFrame");
    const auto get_bool = layer.fn<PFN_xrGetActionStateBoolean>(inst, "xrGetActionStateBoolean");
    const auto get_float = layer.fn<PFN_xrGetActionStateFloat>(inst, "xrGetActionStateFloat");
    const auto get_vec2 = layer.fn<PFN_xrGetActionStateVector2f>(inst, "xrGetActionStateVector2f");
    auto frame = [&] {
        XrFrameState fs{};
        fs.type = XR_TYPE_FRAME_STATE;
        REQUIRE(wait(session, nullptr, &fs) == XR_SUCCESS);
        const XrActiveActionSet active{app_set, XR_NULL_PATH};
        XrActionsSyncInfo si{};
        si.type = XR_TYPE_ACTIONS_SYNC_INFO;
        si.countActiveActionSets = 1;
        si.activeActionSets = &active;
        REQUIRE(sync(session, &si) == XR_SUCCESS);
    };
    auto info = [](XrAction a, XrPath sub) {
        XrActionStateGetInfo gi{};
        gi.type = XR_TYPE_ACTION_STATE_GET_INFO;
        gi.action = a;
        gi.subactionPath = sub;
        return gi;
    };
    auto app_bool = [&](XrAction a, XrPath sub, bool* changed = nullptr) {
        const auto gi = info(a, sub);
        XrActionStateBoolean st{};
        st.type = XR_TYPE_ACTION_STATE_BOOLEAN;
        REQUIRE(get_bool(session, &gi, &st) == XR_SUCCESS);
        if (changed) *changed = st.changedSinceLastSync != XR_FALSE;
        return st.currentState != XR_FALSE;
    };
    auto app_float = [&](XrAction a, XrPath sub) {
        const auto gi = info(a, sub);
        XrActionStateFloat st{};
        st.type = XR_TYPE_ACTION_STATE_FLOAT;
        REQUIRE(get_float(session, &gi, &st) == XR_SUCCESS);
        return st.currentState;
    };
    auto app_vec2 = [&](XrAction a, XrPath sub) {
        const auto gi = info(a, sub);
        XrActionStateVector2f st{};
        st.type = XR_TYPE_ACTION_STATE_VECTOR2F;
        REQUIRE(get_vec2(session, &gi, &st) == XR_SUCCESS);
        return st.currentState;
    };
    const char* ra = "/user/hand/right/input/a/click";
    const char* rgrip = "/user/hand/right/input/squeeze/value";

    // Not configured: the layer reads the buttons but hides nothing.
    g.value[ra] = 1;
    g.value[rgrip] = 1;
    frame();
    CHECK(app_bool(a_btn, XR_NULL_PATH));
    CHECK(app_float(grab, hands[1]) == doctest::Approx(1.0f));
    XrBridgeState s = layer.state();
    CHECK((s.flags & kXrInputsReady));
    CHECK(s.input[1].down == ((1u << kXrLower) | (1u << kXrGrip)));
    CHECK(s.input[1].claimed == 0);

    // Right hand configured: grip = modifier (always hidden), everything else mapped.
    XrBridgeConfig cfg;
    cfg.enabled[1] = 1;
    cfg.mapped[1] = (1u << kXrUpper) | (1u << kXrLower) | (1u << kXrStickClick) | (1u << kXrTrigger) | (1u << kXrStick);
    CHECK(layer.configure(&cfg) == 1);
    frame();
    CHECK(app_float(grab, hands[1]) == 0.0f);          // the grip is VRKnob's
    CHECK(app_float(grab, XR_NULL_PATH) == 0.0f);      // both hands: the left grip (released)
    CHECK(app_bool(a_btn, XR_NULL_PATH));              // pressed before the grip: still X-Plane's
    s = layer.state();
    CHECK(s.input[1].claimed == (1u << kXrGrip));
    CHECK(s.input[1].presses[kXrLower] == 0);

    // A released, pressed again with the grip held: VRKnob's; X-Plane sees no change.
    g.value[ra] = 0;
    frame();
    CHECK_FALSE(app_bool(a_btn, XR_NULL_PATH));
    g.value[ra] = 1;
    frame();
    bool changed = true;
    CHECK_FALSE(app_bool(a_btn, XR_NULL_PATH, &changed));
    CHECK_FALSE(changed);
    s = layer.state();
    CHECK(s.input[1].presses[kXrLower] == 1);
    CHECK((s.input[1].claimed & (1u << kXrLower)));

    // Stick: right claimed, a both-hands query gets the left stick.
    g.stick["/user/hand/right/input/thumbstick"] = {0.8f, 0.0f};
    g.stick["/user/hand/left/input/thumbstick"] = {0.0f, 0.5f};
    frame();
    const XrVector2f rv = app_vec2(move, hands[1]), bv = app_vec2(move, XR_NULL_PATH), lv = app_vec2(move, hands[0]);
    CHECK(rv.x == 0.0f);
    CHECK(bv.y == doctest::Approx(0.5f));
    CHECK(bv.x == 0.0f);
    CHECK(lv.y == doctest::Approx(0.5f));
    s = layer.state();
    CHECK(s.input[1].stick_x == doctest::Approx(0.8f));
    CHECK((s.input[1].claimed & (1u << kXrStick)));

    // Trigger with the grip: VRKnob's; X-Plane's select still works with the left trigger.
    g.value["/user/hand/right/input/trigger/value"] = 1;
    frame();
    CHECK_FALSE(app_bool(select, hands[1]));
    CHECK_FALSE(app_bool(select, XR_NULL_PATH));
    g.value["/user/hand/left/input/trigger/value"] = 1;
    frame();
    CHECK(app_bool(select, XR_NULL_PATH));
    CHECK(app_bool(menu, XR_NULL_PATH) == false); // not claimable, untouched (and not pressed)

    // Grip released while the stick is still deflected: the deflection stays VRKnob's until it centres.
    g.value[rgrip] = 0;
    frame();
    CHECK(app_vec2(move, hands[1]).x == 0.0f);
    g.stick["/user/hand/right/input/thumbstick"] = {0.0f, 0.0f};
    frame();
    g.stick["/user/hand/right/input/thumbstick"] = {-0.9f, 0.0f}; // new deflection without grip: X-Plane's
    frame();
    CHECK(app_vec2(move, hands[1]).x == doctest::Approx(-0.9f));
    s = layer.state();
    CHECK(s.input[1].releases[kXrStick] == 1);
    CHECK(s.input[1].presses[kXrStick] == 1);

    // Vibration: sent at the next sync, on the right hand.
    CHECK(layer.haptic(1, 0.4f, 0.01f) == 1);
    CHECK(layer.haptic(1, 0.7f, 0.005f) == 1); // strongest / longest of both
    frame();
    REQUIRE(g.haptics.size() == 1);
    CHECK(g.haptics[0].hand == "/user/hand/right");
    CHECK(g.haptics[0].amplitude == doctest::Approx(0.7f));
    CHECK(g.haptics[0].duration == 10000000);
    frame();
    CHECK(g.haptics.size() == 1);

    // Disabled again: the grip is the app's again.
    g.value[rgrip] = 1;
    cfg.enabled[1] = 0;
    CHECK(layer.configure(&cfg) == 1);
    frame();
    CHECK(app_float(grab, hands[1]) == doctest::Approx(1.0f));
    end(layer, inst, session);
}

TEST_CASE("xr layer (fake runtime): HTC Vive wand: trackpad as stick (touch), menu, trackpad click") {
    setenv("VRKNOB_XR_ANY_PROCESS", "1", 1);
    g = Fake{};
    g.profile = "/interaction_profiles/htc/vive_controller";
    LoadedLayer layer;
    const XrInstance inst = layer.create_instance();
    auto path = [&](const char* s) {
        XrPath p = 0;
        f_StringToPath(inst, s, &p);
        return p;
    };
    const auto create = layer.fn<PFN_xrCreateAction>(inst, "xrCreateAction");
    const XrActionSet app_set = new_handle<XrActionSet>();
    auto action = [&](const char* name, XrActionType type) {
        XrActionCreateInfo ci{};
        ci.type = XR_TYPE_ACTION_CREATE_INFO;
        ci.actionType = type;
        std::strcpy(ci.actionName, name);
        XrAction a = XR_NULL_HANDLE;
        REQUIRE(create(app_set, &ci, &a) == XR_SUCCESS);
        return a;
    };
    // Like X-Plane: one action per physical input path, no subaction paths.
    const XrAction pad = action("_user_hand_right_input_trackpad", XR_ACTION_TYPE_VECTOR2F_INPUT);
    const XrAction pad_click = action("_user_hand_right_input_trackpad_click", XR_ACTION_TYPE_BOOLEAN_INPUT);
    const XrAction menu = action("_user_hand_right_input_menu_click", XR_ACTION_TYPE_BOOLEAN_INPUT);
    const XrAction grip = action("_user_hand_right_input_squeeze_click", XR_ACTION_TYPE_BOOLEAN_INPUT);
    const XrActionSuggestedBinding app_bindings[] = {{pad, path("/user/hand/right/input/trackpad")},
                                                     {pad_click, path("/user/hand/right/input/trackpad/click")},
                                                     {menu, path("/user/hand/right/input/menu/click")},
                                                     {grip, path("/user/hand/right/input/squeeze/click")}};
    XrInteractionProfileSuggestedBinding sb{};
    sb.type = XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING;
    sb.interactionProfile = path("/interaction_profiles/htc/vive_controller");
    sb.countSuggestedBindings = 4;
    sb.suggestedBindings = app_bindings;
    REQUIRE(layer.fn<PFN_xrSuggestInteractionProfileBindings>(inst, "xrSuggestInteractionProfileBindings")(inst, &sb) ==
            XR_SUCCESS);
    // app's 4 + 2 aim + per hand: menu, trackpad click, trigger, grip, trackpad, trackpad touch, haptic
    CHECK(g.suggested["/interaction_profiles/htc/vive_controller"] == 4 + 2 + 14);
    const XrSession session = new_handle<XrSession>();
    XrSessionActionSetsAttachInfo ai{};
    ai.type = XR_TYPE_SESSION_ACTION_SETS_ATTACH_INFO;
    ai.countActionSets = 1;
    ai.actionSets = &app_set;
    REQUIRE(layer.fn<PFN_xrAttachSessionActionSets>(inst, "xrAttachSessionActionSets")(session, &ai) == XR_SUCCESS);
    const auto sync = layer.fn<PFN_xrSyncActions>(inst, "xrSyncActions");
    const auto get_bool = layer.fn<PFN_xrGetActionStateBoolean>(inst, "xrGetActionStateBoolean");
    const auto get_vec2 = layer.fn<PFN_xrGetActionStateVector2f>(inst, "xrGetActionStateVector2f");
    auto frame = [&] {
        const XrActiveActionSet active{app_set, XR_NULL_PATH};
        XrActionsSyncInfo si{};
        si.type = XR_TYPE_ACTIONS_SYNC_INFO;
        si.countActiveActionSets = 1;
        si.activeActionSets = &active;
        REQUIRE(sync(session, &si) == XR_SUCCESS);
    };
    auto info = [](XrAction a) {
        XrActionStateGetInfo gi{};
        gi.type = XR_TYPE_ACTION_STATE_GET_INFO;
        gi.action = a;
        return gi;
    };
    auto app_bool = [&](XrAction a) {
        const auto gi = info(a);
        XrActionStateBoolean st{};
        st.type = XR_TYPE_ACTION_STATE_BOOLEAN;
        REQUIRE(get_bool(session, &gi, &st) == XR_SUCCESS);
        return st.currentState != XR_FALSE;
    };
    auto app_pad = [&] {
        const auto gi = info(pad);
        XrActionStateVector2f st{};
        st.type = XR_TYPE_ACTION_STATE_VECTOR2F;
        REQUIRE(get_vec2(session, &gi, &st) == XR_SUCCESS);
        return st.currentState;
    };
    XrBridgeConfig cfg;
    cfg.enabled[1] = 1;
    cfg.mapped[1] = (1u << kXrUpper) | (1u << kXrStickClick) | (1u << kXrStick);
    CHECK(layer.configure(&cfg) == 1);

    // A finger resting on the pad without the grip: X-Plane's; the layer reports the position.
    const char* touch = "/user/hand/right/input/trackpad/touch";
    g.value[touch] = 1;
    g.stick["/user/hand/right/input/trackpad"] = {0.3f, 0.6f};
    frame();
    XrBridgeState s = layer.state();
    CHECK(s.input[1].kind == kXrKindVive);
    CHECK(s.input[0].kind == kXrKindVive);
    CHECK((s.input[1].down & (1u << kXrStick)));
    CHECK(s.input[1].claimed == (1u << kXrGrip));
    CHECK(app_pad().y == doctest::Approx(0.6f));

    // Lift, grip, touch again: VRKnob's (even near the centre: a touch is a "deflection").
    g.value[touch] = 0;
    frame();
    CHECK(layer.state().input[1].stick_x == 0.0f); // no finger, no position
    g.value["/user/hand/right/input/squeeze/click"] = 1;
    frame();
    CHECK_FALSE(app_bool(grip));
    g.value[touch] = 1;
    g.stick["/user/hand/right/input/trackpad"] = {0.05f, -0.02f};
    frame();
    s = layer.state();
    CHECK((s.input[1].claimed & (1u << kXrStick)));
    CHECK(s.input[1].presses[kXrStick] == 1);
    CHECK(s.input[1].stick_x == doctest::Approx(0.05f));
    CHECK(app_pad().x == 0.0f);

    // Click the pad and the menu button: VRKnob's.
    g.value["/user/hand/right/input/trackpad/click"] = 1;
    g.value["/user/hand/right/input/menu/click"] = 1;
    frame();
    s = layer.state();
    CHECK(s.input[1].presses[kXrStickClick] == 1);
    CHECK(s.input[1].presses[kXrUpper] == 1);
    CHECK_FALSE(app_bool(pad_click));
    CHECK_FALSE(app_bool(menu));
    end(layer, inst, session);
}

TEST_CASE("xr layer (fake runtime): VR left and entered again in the same instance") {
    // X-Plane keeps its OpenXR instance when VR is left: new action set, new bindings, new session.
    setenv("VRKNOB_XR_ANY_PROCESS", "1", 1);
    g = Fake{};
    LoadedLayer layer;
    const XrInstance inst = layer.create_instance();
    const auto create_set = layer.fn<PFN_xrCreateActionSet>(inst, "xrCreateActionSet");
    const auto destroy_set = layer.fn<PFN_xrDestroyActionSet>(inst, "xrDestroyActionSet");
    const auto suggest = layer.fn<PFN_xrSuggestInteractionProfileBindings>(inst, "xrSuggestInteractionProfileBindings");
    const auto attach = layer.fn<PFN_xrAttachSessionActionSets>(inst, "xrAttachSessionActionSets");
    const auto destroy_session = layer.fn<PFN_xrDestroySession>(inst, "xrDestroySession");
    XrPath profile = 0, binding = 0;
    f_StringToPath(inst, "/interaction_profiles/oculus/touch_controller", &profile);
    f_StringToPath(inst, "/user/hand/right/input/trigger/value", &binding);
    for (int round = 0; round < 2; ++round) {
        CAPTURE(round);
        XrActionSetCreateInfo ci{};
        ci.type = XR_TYPE_ACTION_SET_CREATE_INFO;
        std::strcpy(ci.actionSetName, "xplane");
        XrActionSet app_set = XR_NULL_HANDLE;
        REQUIRE(create_set(inst, &ci, &app_set) == XR_SUCCESS);
        const XrActionSuggestedBinding b{new_handle<XrAction>(), binding};
        XrInteractionProfileSuggestedBinding sb{};
        sb.type = XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING;
        sb.interactionProfile = profile;
        sb.countSuggestedBindings = 1;
        sb.suggestedBindings = &b;
        CHECK(suggest(inst, &sb) == XR_SUCCESS); // round 1 failed with ALREADY_ATTACHED before the fix
        CHECK(g.suggested["/interaction_profiles/oculus/touch_controller"] == 1 + 2 + 14);
        const XrSession session = new_handle<XrSession>();
        XrSessionActionSetsAttachInfo ai{};
        ai.type = XR_TYPE_SESSION_ACTION_SETS_ATTACH_INFO;
        ai.countActionSets = 1;
        ai.actionSets = &app_set;
        CHECK(attach(session, &ai) == XR_SUCCESS);
        CHECK(g.attached_sets == 2);
        CHECK((layer.state().flags & kXrAttached));
        // VR left: X-Plane ends the session and destroys its action set.
        CHECK(destroy_session(session) == XR_SUCCESS);
        CHECK(destroy_set(app_set) == XR_SUCCESS);
        CHECK(g.attached.empty()); // the layer's old set is gone too
        CHECK_FALSE((layer.state().flags & kXrDisabled));
    }
    CHECK(g.sets_destroyed == 4); // two of X-Plane's, two of the layer's
    CHECK(layer.fn<PFN_xrDestroyInstance>(inst, "xrDestroyInstance")(inst) == XR_SUCCESS);
}

TEST_CASE("xr layer (fake runtime): eye gaze, extension added by the layer") {
    setenv("VRKNOB_XR_ANY_PROCESS", "1", 1);
    unsetenv("VRKNOB_XR_EYE");
    g = Fake{};
    g.eye = true;
    LoadedLayer layer;
    const XrInstance inst = layer.create_instance({"XR_KHR_vulkan_enable2"});
    CHECK(g.instance_creates == 1);
    CHECK(g.eye_enabled);
    CHECK((layer.state().flags & kXrEyeExtension));

    for (int round = 0; round < 2; ++round) { // VR entered twice in the same instance
        CAPTURE(round);
        g.attached.clear();
        g.spaces_created = g.spaces_destroyed = 0;
        const XrSession session = run_app(layer, inst);
        // The app didn't suggest the eye gaze profile: the layer did, with its one binding.
        REQUIRE(g.bindings["/interaction_profiles/ext/eye_gaze_interaction"].size() == 1);
        const auto& b = g.bindings["/interaction_profiles/ext/eye_gaze_interaction"][0];
        CHECK(g.names[b.binding] == "/user/eyes_ext/input/gaze_ext/pose");
        CHECK(g.action_names[b.action] == "eye_gaze");
        CHECK(g.action_subpaths[b.action] == 0);
        CHECK(g.spaces_created == 4); // two aim spaces + VIEW + eye gaze
        XrBridgeState s = layer.state();
        CHECK((s.flags & kXrEyeGazeReady));
        CHECK((s.flags & kXrEyeGazeSupported));
        CHECK(s.eye_flags == (kXrLocOrientationValid | kXrLocOrientationTracked | kXrLocPositionValid));
        CHECK(s.eye_in_view.qy == doctest::Approx(0.258819f));
        CHECK(s.eye_time_ns == 123450000);

        // Eyes lost: flags go to the plugin; the last pose stays.
        g.eye_flags = 0;
        XrFrameState fs{};
        fs.type = XR_TYPE_FRAME_STATE;
        REQUIRE(layer.fn<PFN_xrWaitFrame>(inst, "xrWaitFrame")(session, nullptr, &fs) == XR_SUCCESS);
        s = layer.state();
        CHECK(s.eye_flags == 0);
        CHECK(s.eye_in_view.qy == doctest::Approx(0.258819f));
        g.eye_flags = XR_SPACE_LOCATION_ORIENTATION_VALID_BIT | XR_SPACE_LOCATION_ORIENTATION_TRACKED_BIT |
                      XR_SPACE_LOCATION_POSITION_VALID_BIT;

        CHECK(layer.fn<PFN_xrDestroySession>(inst, "xrDestroySession")(session) == XR_SUCCESS);
        CHECK(g.spaces_destroyed == 4);
        s = layer.state();
        CHECK_FALSE((s.flags & kXrEyeGazeReady));
        CHECK(s.eye_flags == 0);
        CHECK((s.flags & kXrEyeExtension));
    }
    CHECK(layer.fn<PFN_xrDestroyInstance>(inst, "xrDestroyInstance")(inst) == XR_SUCCESS);
}

TEST_CASE("xr layer (fake runtime): eye gaze profile suggested by the app") {
    setenv("VRKNOB_XR_ANY_PROCESS", "1", 1);
    unsetenv("VRKNOB_XR_EYE");
    g = Fake{};
    g.eye = true;
    LoadedLayer layer;
    const XrInstance inst = layer.create_instance({XR_EXT_EYE_GAZE_INTERACTION_EXTENSION_NAME});
    CHECK(g.instance_creates == 1);
    CHECK(g.eye_enabled);
    XrPath profile = 0, gaze = 0;
    f_StringToPath(inst, "/interaction_profiles/ext/eye_gaze_interaction", &profile);
    f_StringToPath(inst, "/user/eyes_ext/input/gaze_ext/pose", &gaze);
    const XrActionSuggestedBinding app{new_handle<XrAction>(), gaze};
    XrInteractionProfileSuggestedBinding sb{};
    sb.type = XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING;
    sb.interactionProfile = profile;
    sb.countSuggestedBindings = 1;
    sb.suggestedBindings = &app;
    CHECK(layer.fn<PFN_xrSuggestInteractionProfileBindings>(inst, "xrSuggestInteractionProfileBindings")(inst, &sb) ==
          XR_SUCCESS);
    CHECK(g.bindings["/interaction_profiles/ext/eye_gaze_interaction"].size() == 2); // the app's + VRKnob's
    const XrSession session = run_app(layer, inst);
    // No second suggestion at the attach (it would replace the app's eye gaze binding).
    CHECK(g.bindings["/interaction_profiles/ext/eye_gaze_interaction"].size() == 2);
    CHECK((layer.state().flags & kXrEyeGazeReady));
    end(layer, inst, session);
}

TEST_CASE("xr layer (fake runtime): eye gaze off in the plugin settings") {
    setenv("VRKNOB_XR_ANY_PROCESS", "1", 1);
    setenv("VRKNOB_XR_EYE", "0", 1);
    g = Fake{};
    g.eye = true;
    LoadedLayer layer;
    const XrInstance inst = layer.create_instance();
    CHECK(g.instance_creates == 1);
    CHECK_FALSE(g.eye_enabled);
    const XrSession session = run_app(layer, inst);
    CHECK(g.spaces_created == 3);
    CHECK_FALSE((layer.state().flags & kXrEyeGazeReady));
    end(layer, inst, session);
    unsetenv("VRKNOB_XR_EYE");
}

TEST_CASE("xr layer (fake runtime): other processes get a pure pass-through") {
    setenv("VRKNOB_XR_ANY_PROCESS", "0", 1);
    g = Fake{};
    LoadedLayer layer;
    const XrInstance inst = layer.create_instance();
    // Every function is the runtime's own: the layer hooks nothing.
    PFN_xrVoidFunction f = nullptr;
    REQUIRE(layer.gipa(inst, "xrSyncActions", &f) == XR_SUCCESS);
    CHECK(f == reinterpret_cast<PFN_xrVoidFunction>(&f_Sync));
    REQUIRE(layer.gipa(inst, "xrWaitFrame", &f) == XR_SUCCESS);
    CHECK(f == reinterpret_cast<PFN_xrVoidFunction>(&f_WaitFrame));
    CHECK(g.paths.empty()); // no action set, no paths created
    CHECK(layer.state().flags == 0);
    f_DestroyInstance(inst);
}

TEST_CASE("xr layer (fake runtime): MSFS manifest observes and changes nothing") {
    setenv("VRKNOB_XR_ANY_PROCESS", "1", 1); // stands in for FlightSimulator2024.exe
    setenv("VRKNOB_XR_SUMMARY_S", "0", 1);   // a summary every frame
    setenv("VRKNOB_MSFS_GAZE", "0", 1);      // observe only (the gaze aim has its own test)
    unsetenv("VRKNOB_XR_EYE");
    g = Fake{};
    g.eye = true; // the layer must not add the eye gaze extension in observe mode either
    LoadedLayer layer("XR_APILAYER_VRKNOB_msfs");
    const XrInstance inst = layer.create_instance({"XR_KHR_D3D12_enable"});
    CHECK(g.instance_creates == 1);
    CHECK_FALSE(g.eye_enabled);
    PFN_xrVoidFunction f = nullptr;
    REQUIRE(layer.gipa(inst, "xrSyncActions", &f) == XR_SUCCESS);
    CHECK(f != reinterpret_cast<PFN_xrVoidFunction>(&f_Sync)); // observed
    REQUIRE(layer.gipa(inst, "xrStringToPath", &f) == XR_SUCCESS);
    CHECK(f == reinterpret_cast<PFN_xrVoidFunction>(&f_StringToPath)); // not hooked

    // What MSFS might do: one action set, a pose and a button action, Touch bindings.
    XrPath right = 0, profile = 0, a_click = 0, aim = 0;
    f_StringToPath(inst, "/user/hand/right", &right);
    f_StringToPath(inst, "/interaction_profiles/oculus/touch_controller", &profile);
    f_StringToPath(inst, "/user/hand/right/input/a/click", &a_click);
    f_StringToPath(inst, "/user/hand/right/input/aim/pose", &aim);
    const std::size_t paths_before = g.paths.size();
    XrActionSetCreateInfo sci{};
    sci.type = XR_TYPE_ACTION_SET_CREATE_INFO;
    std::strcpy(sci.actionSetName, "cockpit");
    std::strcpy(sci.localizedActionSetName, "Cockpit");
    XrActionSet set = XR_NULL_HANDLE;
    REQUIRE(layer.fn<PFN_xrCreateActionSet>(inst, "xrCreateActionSet")(inst, &sci, &set) == XR_SUCCESS);
    const auto create_action = layer.fn<PFN_xrCreateAction>(inst, "xrCreateAction");
    XrActionCreateInfo aci{};
    aci.type = XR_TYPE_ACTION_CREATE_INFO;
    aci.countSubactionPaths = 1;
    aci.subactionPaths = &right;
    aci.actionType = XR_ACTION_TYPE_BOOLEAN_INPUT;
    std::strcpy(aci.actionName, "increase");
    std::strcpy(aci.localizedActionName, "Increase");
    XrAction increase = XR_NULL_HANDLE, pointer = XR_NULL_HANDLE;
    REQUIRE(create_action(set, &aci, &increase) == XR_SUCCESS);
    aci.actionType = XR_ACTION_TYPE_POSE_INPUT;
    std::strcpy(aci.actionName, "pointer");
    std::strcpy(aci.localizedActionName, "Pointer");
    REQUIRE(create_action(set, &aci, &pointer) == XR_SUCCESS);
    const XrActionSuggestedBinding b[2] = {{increase, a_click}, {pointer, aim}};
    XrInteractionProfileSuggestedBinding sb{};
    sb.type = XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING;
    sb.interactionProfile = profile;
    sb.countSuggestedBindings = 2;
    sb.suggestedBindings = b;
    CHECK(layer.fn<PFN_xrSuggestInteractionProfileBindings>(inst, "xrSuggestInteractionProfileBindings")(inst, &sb) ==
          XR_SUCCESS);
    CHECK(g.suggested["/interaction_profiles/oculus/touch_controller"] == 2); // only the app's bindings

    const XrSession session = new_handle<XrSession>();
    XrSessionActionSetsAttachInfo ai{};
    ai.type = XR_TYPE_SESSION_ACTION_SETS_ATTACH_INFO;
    ai.countActionSets = 1;
    ai.actionSets = &set;
    CHECK(layer.fn<PFN_xrAttachSessionActionSets>(inst, "xrAttachSessionActionSets")(session, &ai) == XR_SUCCESS);
    CHECK(g.attached_sets == 1);
    XrActionSpaceCreateInfo asi{};
    asi.type = XR_TYPE_ACTION_SPACE_CREATE_INFO;
    asi.action = pointer;
    asi.subactionPath = right;
    asi.poseInActionSpace.orientation.w = 1;
    XrSpace pointer_space = XR_NULL_HANDLE, view = XR_NULL_HANDLE;
    REQUIRE(layer.fn<PFN_xrCreateActionSpace>(inst, "xrCreateActionSpace")(session, &asi, &pointer_space) == XR_SUCCESS);
    XrReferenceSpaceCreateInfo rsi{};
    rsi.type = XR_TYPE_REFERENCE_SPACE_CREATE_INFO;
    rsi.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_VIEW;
    rsi.poseInReferenceSpace.orientation.w = 1;
    REQUIRE(layer.fn<PFN_xrCreateReferenceSpace>(inst, "xrCreateReferenceSpace")(session, &rsi, &view) == XR_SUCCESS);
    CHECK(g.spaces_created == 2); // the app's two, none of the layer's

    const XrActiveActionSet active{set, XR_NULL_PATH};
    XrActionsSyncInfo si{};
    si.type = XR_TYPE_ACTIONS_SYNC_INFO;
    si.countActiveActionSets = 1;
    si.activeActionSets = &active;
    CHECK(layer.fn<PFN_xrSyncActions>(inst, "xrSyncActions")(session, &si) == XR_SUCCESS);
    CHECK(g.synced_sets == 1);
    g.value["/user/hand/right/input/a/click"] = 1;
    XrActionStateGetInfo gi{};
    gi.type = XR_TYPE_ACTION_STATE_GET_INFO;
    gi.action = increase;
    gi.subactionPath = right;
    XrActionStateBoolean st{};
    st.type = XR_TYPE_ACTION_STATE_BOOLEAN;
    CHECK(layer.fn<PFN_xrGetActionStateBoolean>(inst, "xrGetActionStateBoolean")(session, &gi, &st) == XR_SUCCESS);
    CHECK(st.currentState == XR_TRUE); // the app sees the real state
    XrFrameState fs{};
    fs.type = XR_TYPE_FRAME_STATE;
    CHECK(layer.fn<PFN_xrWaitFrame>(inst, "xrWaitFrame")(session, nullptr, &fs) == XR_SUCCESS);
    XrSpaceLocation loc{};
    loc.type = XR_TYPE_SPACE_LOCATION;
    CHECK(layer.fn<PFN_xrLocateSpace>(inst, "xrLocateSpace")(pointer_space, view, 123456789, &loc) == XR_SUCCESS);
    CHECK(loc.pose.position.x == doctest::Approx(0.25f)); // untouched
    CHECK(g.paths.size() == paths_before);               // the layer made no paths of its own
    CHECK(layer.state().flags == 0);                     // the X-Plane bridge stays empty

    // S1b diagnostics: calls per summary, calls that stop and resume, failures, frame layers.
    const auto locate = layer.fn<PFN_xrLocateSpace>(inst, "xrLocateSpace"); // asked again after a frame
    const auto wait = layer.fn<PFN_xrWaitFrame>(inst, "xrWaitFrame");
    for (int i = 0; i < 100; ++i) CHECK(locate(pointer_space, view, 123456789, &loc) == XR_SUCCESS);
    CHECK(wait(session, nullptr, &fs) == XR_SUCCESS); // summary: xrLocateSpace 101
    CHECK(wait(session, nullptr, &fs) == XR_SUCCESS); // summary: xrLocateSpace no longer called
    CHECK(locate(pointer_space, view, 123456789, &loc) == XR_SUCCESS); // resumes
    g.fail_locate = true;
    CHECK(locate(pointer_space, view, 123456789, &loc) == XR_ERROR_TIME_INVALID); // the runtime's result
    g.fail_locate = false;
    XrCompositionLayerProjection proj{};
    proj.type = XR_TYPE_COMPOSITION_LAYER_PROJECTION;
    proj.space = view;
    const XrCompositionLayerBaseHeader* layers[1] = {reinterpret_cast<const XrCompositionLayerBaseHeader*>(&proj)};
    XrFrameEndInfo fei{};
    fei.type = XR_TYPE_FRAME_END_INFO;
    fei.layerCount = 1;
    fei.layers = layers;
    CHECK(layer.fn<PFN_xrEndFrame>(inst, "xrEndFrame")(session, &fei) == XR_SUCCESS);
    CHECK(g.frames_ended == 1);
    CHECK(g.frame_layers == 1); // observe only: the app's layers, no cross
    CHECK(g.swapchains == 0);
    CHECK(wait(session, nullptr, &fs) == XR_SUCCESS); // summary with the failure
    CHECK(layer.fn<PFN_xrDestroySpace>(inst, "xrDestroySpace")(pointer_space) == XR_SUCCESS);

    std::ifstream in(std::filesystem::path(VRKNOB_XR_LAYER_PATH).parent_path() / "VRKnob_xr.log");
    std::stringstream log;
    log << in.rdbuf();
    const std::string text = log.str();
    CHECK(text.find("observe mode in") != std::string::npos);
    CHECK(text.find("app extensions: XR_KHR_D3D12_enable") != std::string::npos);
    CHECK(text.find("app asks for xrSyncActions") != std::string::npos);
    CHECK(text.find("action cockpit/increase (\"Increase\", type 1, subaction paths: /user/hand/right)") !=
          std::string::npos);
    CHECK(text.find("binding cockpit/pointer <- /user/hand/right/input/aim/pose") != std::string::npos);
    CHECK(text.find("attached action sets: cockpit") != std::string::npos);
    CHECK(text.find("space action cockpit/pointer [/user/hand/right] offset pos (0.000, 0.000, 0.000) yaw 0.0 pitch 0.0") !=
          std::string::npos);
    CHECK(text.find("locate: action cockpit/pointer [/user/hand/right]") != std::string::npos);
    CHECK(text.find("input: cockpit/increase [/user/hand/right] active pressed") != std::string::npos);
    CHECK(text.find("first frame") != std::string::npos);
    CHECK(text.find("observe: layers between VRKnob and the runtime: none") != std::string::npos);
    CHECK(text.find("observe: XR_ENABLE_API_LAYERS=") != std::string::npos);
    CHECK(text.find("thread: xrSyncActions called on thread") != std::string::npos);
    CHECK(text.find("app asks for xrLocateSpace again (#2, frame 1)") != std::string::npos);
    CHECK(text.find("summary:   calls: xrLocateSpace 101, xrWaitFrame 1") != std::string::npos);
    CHECK(text.find("summary:   no longer called: xrLocateSpace (101 calls before)") != std::string::npos);
    CHECK(text.find("not located since the last summary (101 times before)") != std::string::npos);
    CHECK(text.find("calls: xrLocateSpace is called again") != std::string::npos);
    CHECK(text.find("locate: action cockpit/pointer [/user/hand/right] offset pos (0.000, 0.000, 0.000) yaw 0.0 pitch 0.0 "
                    "in reference VIEW offset pos (0.000, 0.000, 0.000) yaw 0.0 pitch 0.0 again (after a pause)") !=
          std::string::npos);
    CHECK(text.find("fail: xrLocateSpace returned XrResult -30 (first time; call 103)") != std::string::npos);
    CHECK(text.find("xrLocateSpace 2 (1 failed, last -30)") != std::string::npos);
    CHECK(text.find("frame layers (change 1): projection in [reference VIEW offset pos (0.000, 0.000, 0.000) yaw 0.0 "
                    "pitch 0.0]") != std::string::npos);
    CHECK(text.find("space destroyed: action cockpit/pointer") != std::string::npos);

    CHECK(layer.fn<PFN_xrDestroySession>(inst, "xrDestroySession")(session) == XR_SUCCESS);
    CHECK(layer.fn<PFN_xrDestroyInstance>(inst, "xrDestroyInstance")(inst) == XR_SUCCESS);
    CHECK(g.instances_destroyed == 1);
    unsetenv("VRKNOB_XR_SUMMARY_S");
    unsetenv("VRKNOB_MSFS_GAZE");
}

TEST_CASE("xr layer (fake runtime): MSFS zone markers are saved, shown and loaded again") {
    namespace fs = std::filesystem;
    setenv("VRKNOB_XR_ANY_PROCESS", "1", 1);
    setenv("VRKNOB_XR_SUMMARY_S", "0", 1);
    for (const char* name : {"VRKNOB_MSFS_ZONES", "VRKNOB_MSFS_ZONE_DEG", "VRKNOB_MSFS_TOGGLE", "VRKNOB_MSFS_GAZE",
                             "VRKNOB_MSFS_GAZE_HAND", "VRKNOB_MSFS_EYES", "VRKNOB_MSFS_CROSS", "VRKNOB_MSFS_HAND_LOCK"})
        unsetenv(name);
    const fs::path dir = fs::temp_directory_path() / ("vrknob_zones_" + std::to_string(getpid()));
    fs::create_directories(dir);
    setenv("VRKNOB_MSFS_FILES", dir.c_str(), 1);
    setenv("VRKNOB_MSFS_TOGGLE_S", "5", 1); // the file wins
    std::ofstream(dir / "VRKnob_msfs.txt") << "VRKNOB_MSFS_ZONES=1\nVRKNOB_MSFS_TOGGLE_S=0.1\nVRKNOB_MSFS_JOY=off\n";
    const auto saved = [&] {
        std::ifstream in(dir / "VRKnob_zones.txt");
        return std::string{std::istreambuf_iterator<char>(in), {}};
    };

    for (int start = 0; start < 2; ++start) { // the second start finds the first one's markers
        g = Fake{};
        LoadedLayer layer("XR_APILAYER_VRKNOB_msfs");
        const XrInstance inst = layer.create_instance({"XR_KHR_D3D12_enable"});
        XrPath hands[2] = {0, 0}, profile = 0, p[4] = {};
        f_StringToPath(inst, "/user/hand/left", &hands[0]);
        f_StringToPath(inst, "/user/hand/right", &hands[1]);
        f_StringToPath(inst, "/interaction_profiles/oculus/touch_controller", &profile);
        f_StringToPath(inst, "/user/hand/left/input/aim/pose", &p[0]);
        f_StringToPath(inst, "/user/hand/right/input/aim/pose", &p[1]);
        f_StringToPath(inst, "/user/hand/left/input/thumbstick/click", &p[2]);
        f_StringToPath(inst, "/user/hand/right/input/thumbstick/click", &p[3]);
        XrActionSetCreateInfo sci{};
        sci.type = XR_TYPE_ACTION_SET_CREATE_INFO;
        std::strcpy(sci.actionSetName, "cockpit");
        std::strcpy(sci.localizedActionSetName, "Cockpit");
        XrActionSet set = XR_NULL_HANDLE;
        REQUIRE(layer.fn<PFN_xrCreateActionSet>(inst, "xrCreateActionSet")(inst, &sci, &set) == XR_SUCCESS);
        XrActionCreateInfo aci{};
        aci.type = XR_TYPE_ACTION_CREATE_INFO;
        aci.countSubactionPaths = 2;
        aci.subactionPaths = hands;
        aci.actionType = XR_ACTION_TYPE_POSE_INPUT;
        std::strcpy(aci.actionName, "aim_pose");
        std::strcpy(aci.localizedActionName, "AIM_POSE");
        XrAction aim = XR_NULL_HANDLE, click = XR_NULL_HANDLE;
        const auto create_action = layer.fn<PFN_xrCreateAction>(inst, "xrCreateAction");
        REQUIRE(create_action(set, &aci, &aim) == XR_SUCCESS);
        aci.actionType = XR_ACTION_TYPE_BOOLEAN_INPUT;
        std::strcpy(aci.actionName, "thumbstick_click");
        std::strcpy(aci.localizedActionName, "THUMBSTICK_CLICK");
        REQUIRE(create_action(set, &aci, &click) == XR_SUCCESS);
        const XrActionSuggestedBinding b[4] = {{aim, p[0]}, {aim, p[1]}, {click, p[2]}, {click, p[3]}};
        XrInteractionProfileSuggestedBinding sb{};
        sb.type = XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING;
        sb.interactionProfile = profile;
        sb.countSuggestedBindings = 4;
        sb.suggestedBindings = b;
        REQUIRE(layer.fn<PFN_xrSuggestInteractionProfileBindings>(inst, "xrSuggestInteractionProfileBindings")(inst, &sb) ==
                XR_SUCCESS);
        const XrSession session = new_handle<XrSession>();
        XrReferenceSpaceCreateInfo rsi{};
        rsi.type = XR_TYPE_REFERENCE_SPACE_CREATE_INFO;
        rsi.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_LOCAL;
        rsi.poseInReferenceSpace.orientation.w = 1;
        XrSpace base = XR_NULL_HANDLE, space[2] = {};
        REQUIRE(layer.fn<PFN_xrCreateReferenceSpace>(inst, "xrCreateReferenceSpace")(session, &rsi, &base) == XR_SUCCESS);
        XrActionSpaceCreateInfo asi{};
        asi.type = XR_TYPE_ACTION_SPACE_CREATE_INFO;
        asi.action = aim;
        asi.poseInActionSpace.orientation.w = 1;
        for (int h = 0; h < 2; ++h) {
            asi.subactionPath = hands[h];
            REQUIRE(layer.fn<PFN_xrCreateActionSpace>(inst, "xrCreateActionSpace")(session, &asi, &space[h]) == XR_SUCCESS);
        }
        XrFrameState st{};
        st.type = XR_TYPE_FRAME_STATE;
        XrCompositionLayerProjection proj{};
        proj.type = XR_TYPE_COMPOSITION_LAYER_PROJECTION;
        proj.space = base;
        const XrCompositionLayerBaseHeader* app[1] = {reinterpret_cast<const XrCompositionLayerBaseHeader*>(&proj)};
        XrFrameEndInfo fei{};
        fei.type = XR_TYPE_FRAME_END_INFO;
        fei.displayTime = 123456789;
        fei.layerCount = 1;
        fei.layers = app;
        const auto frame = [&](bool left, bool right) {
            const bool down[2] = {left, right};
            for (int h = 0; h < 2; ++h) {
                g.value[std::string(h ? "/user/hand/right" : "/user/hand/left") + "/input/thumbstick/click"] = down[h] ? 1.0f : 0.0f;
                XrActionStateGetInfo gi{};
                gi.type = XR_TYPE_ACTION_STATE_GET_INFO;
                gi.action = click;
                gi.subactionPath = hands[h];
                XrActionStateBoolean s{};
                s.type = XR_TYPE_ACTION_STATE_BOOLEAN;
                REQUIRE(layer.fn<PFN_xrGetActionStateBoolean>(inst, "xrGetActionStateBoolean")(session, &gi, &s) == XR_SUCCESS);
            }
            CHECK(layer.fn<PFN_xrWaitFrame>(inst, "xrWaitFrame")(session, nullptr, &st) == XR_SUCCESS);
            CHECK(layer.fn<PFN_xrEndFrame>(inst, "xrEndFrame")(session, &fei) == XR_SUCCESS);
        };
        const auto cell = [&](std::size_t i) { return g.quads[i].subImage.imageRect.offset.x / 128; };
        const auto hold = [&](bool left, bool right) {
            frame(left, right);
            std::this_thread::sleep_for(std::chrono::milliseconds(150));
            frame(left, right);
        };
        XrSpaceLocation loc{};
        loc.type = XR_TYPE_SPACE_LOCATION;
        REQUIRE(layer.fn<PFN_xrLocateSpace>(inst, "xrLocateSpace")(space[1], base, 123456789, &loc) == XR_SUCCESS);
        CHECK(loc.pose.position.x == doctest::Approx(0.25f)); // both hands stay real
        if (start == 0) {
            frame(false, false);
            CHECK(g.quads.empty()); // no markers and no cross
            frame(false, true);
            REQUIRE(g.quads.size() == 1); // the preview at the controller
            CHECK(cell(0) == xrlayer::zone_cell(1, true));
            CHECK(saved().empty());
            hold(false, true);
            REQUIRE(g.quads.size() == 1);
            CHECK(cell(0) == xrlayer::zone_cell(1, false)); // saved, not looked at
            CHECK(g.quads[0].space == base);
            CHECK(g.quads[0].pose.position.x == doctest::Approx(0.25f));
            CHECK(saved() == "0.2500 -0.3000 -0.2000\n");
            hold(false, true); // still held: no second one
            CHECK(saved() == "0.2500 -0.3000 -0.2000\n");
            frame(false, false);
            g.hand_aim.position = {0.01f, 0.1f, -0.7f}; // in front of the head (0, 0.1, 0)
            hold(true, false);
            REQUIRE(g.quads.size() == 2);
            CHECK(cell(1) == xrlayer::zone_cell(2, true)); // looked at
            frame(false, false);
            g.hand_aim.position = {0.25f, -0.28f, -0.2f};
            hold(false, true);
            CHECK(g.quads.size() == 3);
            frame(false, false);
            hold(true, true); // both hands: the last one goes
            CHECK(g.quads.size() == 2);
            frame(false, false);
        } else {
            frame(false, false);
            REQUIRE(g.quads.size() == 2);
            CHECK(cell(0) == xrlayer::zone_cell(1, false));
            CHECK(cell(1) == xrlayer::zone_cell(2, true));
            CHECK(g.quads[1].pose.position.z == doctest::Approx(-0.7f));
            g.refuse_quads = true; // refused: the app's frame goes through unchanged
            frame(false, false);
            CHECK(g.frame_layers == 1);
        }
        CHECK(saved() == "0.2500 -0.3000 -0.2000\n0.0100 0.1000 -0.7000\n");
        std::ifstream in(fs::path(VRKNOB_XR_LAYER_PATH).parent_path() / "VRKnob_xr.log");
        const std::string text{std::istreambuf_iterator<char>(in), {}};
        CHECK(text.find("zone marker test in ") != std::string::npos);
        CHECK(text.find("settings file VRKnob_msfs.txt: 3 settings") != std::string::npos);
        CHECK(text.find("zones: looking at marker 2 (head, 0.") != std::string::npos);
        if (start == 0) {
            CHECK(text.find("zones: marker 1 saved at (0.250, -0.300, -0.200)") != std::string::npos);
            CHECK(text.find(", 2.0 cm from marker 1 (right +0.0, up +2.0, back +0.0 cm)") != std::string::npos);
            CHECK(text.find("zones: marker 3 removed") != std::string::npos);
        } else {
            CHECK(text.find("zones: 2 loaded") != std::string::npos);
        }
    }
    unsetenv("VRKNOB_MSFS_FILES");
    fs::remove_all(dir);
}

TEST_CASE("xr layer (fake runtime): MSFS gaze aim replaces the right aim pose") {
    setenv("VRKNOB_XR_ANY_PROCESS", "1", 1);
    setenv("VRKNOB_XR_SUMMARY_S", "0", 1);
    setenv("VRKNOB_MSFS_TOGGLE_S", "0", 1); // a long press = held at one frame
    setenv("VRKNOB_MSFS_LOCK_S", "0.2", 1);
    setenv("VRKNOB_MSFS_HAND_LOCK", "1", 1);
    setenv("VRKNOB_MSFS_EYE_HOLD_S", "0.05", 1);
    setenv("VRKNOB_MSFS_JOY", "Test Stick:5=a_click; nonsense; Test Stick:hat1up=a_click", 1);
    setenv("VRKNOB_MSFS_JOY_HOLD_S", "0.1", 1);
    setenv("VRKNOB_MSFS_JOY_HOLD_RATE", "20", 1);
    unsetenv("VRKNOB_MSFS_EYES");
    unsetenv("VRKNOB_MSFS_CROSS");
    unsetenv("VRKNOB_MSFS_TOGGLE");
    unsetenv("VRKNOB_MSFS_LOCK_INPUTS");
    unsetenv("VRKNOB_MSFS_GAZE");
    unsetenv("VRKNOB_MSFS_GAZE_HAND");
    unsetenv("VRKNOB_MSFS_GAZE_DROP_M");
    unsetenv("VRKNOB_MSFS_GAZE_CONVERGE_M");
    g = Fake{};
    LoadedLayer layer("XR_APILAYER_VRKNOB_msfs");
    const XrInstance inst = layer.create_instance({"XR_KHR_D3D12_enable"});

    // Like MSFS: one aim pose action with both hands as subaction paths, bound for both hands.
    XrPath hands[2] = {0, 0}, profile = 0, aim_l = 0, aim_r = 0, click_l = 0, click_r = 0, hap_l = 0, hap_r = 0,
           a_l = 0, a_r = 0;
    f_StringToPath(inst, "/user/hand/left", &hands[0]);
    f_StringToPath(inst, "/user/hand/right", &hands[1]);
    f_StringToPath(inst, "/interaction_profiles/oculus/touch_controller", &profile);
    f_StringToPath(inst, "/user/hand/left/input/aim/pose", &aim_l);
    f_StringToPath(inst, "/user/hand/right/input/aim/pose", &aim_r);
    f_StringToPath(inst, "/user/hand/left/input/thumbstick/click", &click_l);
    f_StringToPath(inst, "/user/hand/right/input/thumbstick/click", &click_r);
    f_StringToPath(inst, "/user/hand/left/output/haptic", &hap_l);
    f_StringToPath(inst, "/user/hand/right/output/haptic", &hap_r);
    f_StringToPath(inst, "/user/hand/left/input/x/click", &a_l); // stands in for the left hand's own button
    f_StringToPath(inst, "/user/hand/right/input/a/click", &a_r);
    XrActionSetCreateInfo sci{};
    sci.type = XR_TYPE_ACTION_SET_CREATE_INFO;
    std::strcpy(sci.actionSetName, "cockpit");
    std::strcpy(sci.localizedActionSetName, "Cockpit");
    XrActionSet set = XR_NULL_HANDLE;
    REQUIRE(layer.fn<PFN_xrCreateActionSet>(inst, "xrCreateActionSet")(inst, &sci, &set) == XR_SUCCESS);
    XrActionCreateInfo aci{};
    aci.type = XR_TYPE_ACTION_CREATE_INFO;
    aci.countSubactionPaths = 2;
    aci.subactionPaths = hands;
    aci.actionType = XR_ACTION_TYPE_POSE_INPUT;
    std::strcpy(aci.actionName, "aim_pose");
    std::strcpy(aci.localizedActionName, "AIM_POSE");
    XrAction aim = XR_NULL_HANDLE, click = XR_NULL_HANDLE, haptic = XR_NULL_HANDLE, a_click = XR_NULL_HANDLE;
    const auto create_action = layer.fn<PFN_xrCreateAction>(inst, "xrCreateAction");
    REQUIRE(create_action(set, &aci, &aim) == XR_SUCCESS);
    aci.actionType = XR_ACTION_TYPE_BOOLEAN_INPUT; // MSFS's name for the stick click; the default toggle
    std::strcpy(aci.actionName, "thumbstick_click");
    std::strcpy(aci.localizedActionName, "THUMBSTICK_CLICK");
    REQUIRE(create_action(set, &aci, &click) == XR_SUCCESS);
    aci.actionType = XR_ACTION_TYPE_VIBRATION_OUTPUT;
    std::strcpy(aci.actionName, "haptic");
    std::strcpy(aci.localizedActionName, "HAPTIC");
    REQUIRE(create_action(set, &aci, &haptic) == XR_SUCCESS);
    aci.actionType = XR_ACTION_TYPE_BOOLEAN_INPUT; // a lock input
    std::strcpy(aci.actionName, "a_click");
    std::strcpy(aci.localizedActionName, "A_CLICK");
    REQUIRE(create_action(set, &aci, &a_click) == XR_SUCCESS);
    const XrActionSuggestedBinding b[8] = {{aim, aim_l},     {aim, aim_r},     {click, click_l}, {click, click_r},
                                           {haptic, hap_l}, {haptic, hap_r}, {a_click, a_l},  {a_click, a_r}};
    XrInteractionProfileSuggestedBinding sb{};
    sb.type = XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING;
    sb.interactionProfile = profile;
    sb.countSuggestedBindings = 8;
    sb.suggestedBindings = b;
    REQUIRE(layer.fn<PFN_xrSuggestInteractionProfileBindings>(inst, "xrSuggestInteractionProfileBindings")(inst, &sb) ==
            XR_SUCCESS);
    CHECK(g.suggested["/interaction_profiles/oculus/touch_controller"] == 8); // the app's bindings only

    const XrSession session = new_handle<XrSession>();
    XrReferenceSpaceCreateInfo rsi{};
    rsi.type = XR_TYPE_REFERENCE_SPACE_CREATE_INFO;
    rsi.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_VIEW; // the fake knows only VIEW; stands in for LOCAL
    rsi.poseInReferenceSpace.orientation.w = 1;
    XrSpace base = XR_NULL_HANDLE;
    REQUIRE(layer.fn<PFN_xrCreateReferenceSpace>(inst, "xrCreateReferenceSpace")(session, &rsi, &base) == XR_SUCCESS);
    const auto create_space = layer.fn<PFN_xrCreateActionSpace>(inst, "xrCreateActionSpace");
    XrActionSpaceCreateInfo asi{};
    asi.type = XR_TYPE_ACTION_SPACE_CREATE_INFO;
    asi.action = aim;
    asi.poseInActionSpace.orientation.w = 1;
    XrSpace left = XR_NULL_HANDLE, right = XR_NULL_HANDLE;
    asi.subactionPath = hands[0];
    REQUIRE(create_space(session, &asi, &left) == XR_SUCCESS);
    CHECK(g.spaces_created == 4); // + VRKnob's VIEW and LOCAL spaces (either hand can become the gaze hand)
    asi.subactionPath = hands[1];
    REQUIRE(create_space(session, &asi, &right) == XR_SUCCESS);
    CHECK(g.spaces_created == 5); // the same VRKnob spaces
    REQUIRE(create_space(session, &asi, &right) == XR_SUCCESS); // a second right aim space
    CHECK(g.spaces_created == 6);

    const auto locate = layer.fn<PFN_xrLocateSpace>(inst, "xrLocateSpace");
    XrSpaceLocation loc{};
    loc.type = XR_TYPE_SPACE_LOCATION;
    REQUIRE(locate(right, base, 123456789, &loc) == XR_SUCCESS);
    // The head (0, 0.1, 0) looking ahead -> origin 6 cm lower, tilted up to meet the head ray at 0.7 m.
    CHECK(loc.pose.position.x == doctest::Approx(0.0f));
    CHECK(loc.pose.position.y == doctest::Approx(0.04f));
    CHECK(loc.pose.position.z == doctest::Approx(0.0f));
    CHECK(loc.pose.orientation.x == doctest::Approx(std::sin(0.5f * std::atan2(0.06f, 0.7f))));
    CHECK(loc.pose.orientation.y == doctest::Approx(0.0f));
    CHECK(loc.locationFlags == g.head_flags);
    REQUIRE(locate(left, base, 123456789, &loc) == XR_SUCCESS); // the other hand stays real
    CHECK(loc.pose.position.x == doctest::Approx(0.25f));
    CHECK(loc.pose.position.y == doctest::Approx(-0.3f));
    g.head_flags = 0; // head not tracked: the real aim pose
    REQUIRE(locate(right, base, 123456789, &loc) == XR_SUCCESS);
    CHECK(loc.pose.position.x == doctest::Approx(0.25f));
    g.head_flags = XR_SPACE_LOCATION_POSITION_VALID_BIT | XR_SPACE_LOCATION_ORIENTATION_VALID_BIT;
    g.fail_locate = true; // the runtime's failure reaches the app
    CHECK(locate(right, base, 123456789, &loc) == XR_ERROR_TIME_INVALID);
    g.fail_locate = false;
    XrFrameState fs{};
    fs.type = XR_TYPE_FRAME_STATE;
    const auto wait = layer.fn<PFN_xrWaitFrame>(inst, "xrWaitFrame");
    CHECK(wait(session, nullptr, &fs) == XR_SUCCESS);
    CHECK(layer.state().flags == 0); // the X-Plane bridge stays empty
    CHECK(g.haptics.empty());

    // S2b: the app reads its stick clicks; a long press moves the gaze, nothing is hidden.
    const auto get_bool = layer.fn<PFN_xrGetActionStateBoolean>(inst, "xrGetActionStateBoolean");
    const auto app_reads_clicks = [&](float left_down, float right_down) {
        g.value["/user/hand/left/input/thumbstick/click"] = left_down;
        g.value["/user/hand/right/input/thumbstick/click"] = right_down;
        for (int h = 0; h < 2; ++h) {
            XrActionStateGetInfo gi{};
            gi.type = XR_TYPE_ACTION_STATE_GET_INFO;
            gi.action = click;
            gi.subactionPath = hands[h];
            XrActionStateBoolean st{};
            st.type = XR_TYPE_ACTION_STATE_BOOLEAN;
            REQUIRE(get_bool(session, &gi, &st) == XR_SUCCESS);
            CHECK((st.currentState == XR_TRUE) == ((h == 0 ? left_down : right_down) > 0.5f)); // the real state
        }
        CHECK(wait(session, nullptr, &fs) == XR_SUCCESS);
    };
    const auto gaze_on = [&](XrSpace space) {
        REQUIRE(locate(space, base, 123456789, &loc) == XR_SUCCESS);
        return loc.pose.position.y == doctest::Approx(0.04f);
    };
    app_reads_clicks(1, 0); // long left
    CHECK(gaze_on(left));
    CHECK_FALSE(gaze_on(right));
    REQUIRE(g.haptics.size() == 1); // one pulse on the new gaze hand, through the app's haptic action
    CHECK(g.haptics[0].hand == "/user/hand/left");
    CHECK(g.haptics[0].amplitude == doctest::Approx(0.6f));
    CHECK(g.haptics[0].duration == 80'000'000);
    app_reads_clicks(1, 0); // still the same hold: nothing more
    CHECK(g.haptics.size() == 1);
    app_reads_clicks(0, 0);
    app_reads_clicks(1, 1); // long both: gaze off
    CHECK_FALSE(gaze_on(left));
    CHECK_FALSE(gaze_on(right));
    CHECK(g.haptics.size() == 3); // first pulse on both hands, the second one 0.25 s later
    app_reads_clicks(0, 0);
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    CHECK(wait(session, nullptr, &fs) == XR_SUCCESS);
    CHECK(g.haptics.size() == 5);
    app_reads_clicks(0, 1); // long right: on again, right hand
    CHECK(gaze_on(right));
    CHECK_FALSE(gaze_on(left));
    CHECK(g.haptics.size() == 6);
    CHECK(g.haptics[5].hand == "/user/hand/right");
    app_reads_clicks(0, 0);

    // S3: A on the gaze hand freezes the aim; it stays while the head turns, until the timeout.
    const auto app_reads_a = [&](float left_down, float right_down) {
        g.value["/user/hand/left/input/x/click"] = left_down;
        g.value["/user/hand/right/input/a/click"] = right_down;
        for (int h = 0; h < 2; ++h) {
            XrActionStateGetInfo gi{};
            gi.type = XR_TYPE_ACTION_STATE_GET_INFO;
            gi.action = a_click;
            gi.subactionPath = hands[h];
            XrActionStateBoolean st{};
            st.type = XR_TYPE_ACTION_STATE_BOOLEAN;
            REQUIRE(get_bool(session, &gi, &st) == XR_SUCCESS);
        }
        CHECK(wait(session, nullptr, &fs) == XR_SUCCESS);
    };
    const auto aim_text = [&](XrSpace space) {
        REQUIRE(locate(space, base, 123456789, &loc) == XR_SUCCESS);
        return vrknob::xrlayer::pose_text(loc.pose);
    };
    const XrPosef ahead = g.head;
    XrPosef turned = g.head;
    turned.orientation = {0.0f, 0.258819f, 0.0f, 0.965926f}; // 30 deg left
    const std::string frozen = "pos (0.000, 0.040, 0.000) yaw 0.0 pitch 4.9";
    app_reads_a(0, 1); // A pressed on the gaze (right) hand: lock
    g.head = turned;
    CHECK(aim_text(right) == frozen);
    app_reads_a(0, 0); // released: still locked within the timeout
    CHECK(aim_text(right) == frozen);
    std::this_thread::sleep_for(std::chrono::milliseconds(250));
    CHECK(wait(session, nullptr, &fs) == XR_SUCCESS); // timeout: unlocked
    CHECK(aim_text(right).ends_with("yaw 30.0 pitch 4.9"));
    app_reads_a(1, 0); // the other hand's button doesn't lock
    g.head = ahead;
    CHECK(aim_text(right) == frozen); // follows the head (now ahead again)
    app_reads_a(0, 0);
    app_reads_a(0, 1); // lock again, then the app recentres: released at once
    g.head = turned;
    CHECK(aim_text(right) == frozen);
    XrSpace recentred = XR_NULL_HANDLE;
    REQUIRE(layer.fn<PFN_xrCreateReferenceSpace>(inst, "xrCreateReferenceSpace")(session, &rsi, &recentred) ==
            XR_SUCCESS);
    CHECK(aim_text(right).ends_with("yaw 30.0 pitch 4.9"));
    app_reads_a(0, 0);
    g.head = ahead;

    // S3c: with the hand lock, the left hand (pointing with its real controller) freezes its real aim.
    const std::string left_real = "pos (0.250, -0.300, -0.200) yaw 0.0 pitch 0.0";
    app_reads_a(1, 0);
    g.hand_aim.position.x = 0.4f; // the hand moves on
    CHECK(aim_text(left) == left_real);
    CHECK(aim_text(right) == frozen); // the gaze hand isn't locked by the left hand
    app_reads_a(0, 0);
    std::this_thread::sleep_for(std::chrono::milliseconds(250));
    CHECK(wait(session, nullptr, &fs) == XR_SUCCESS); // timeout: the real aim again
    CHECK(aim_text(left) == "pos (0.400, -0.300, -0.200) yaw 0.0 pitch 0.0");
    g.hand_aim.position.x = 0.25f;

    // S3b eyes: the app's own eye gaze space (bound to the eye gaze pose); the eyes look 30 deg left.
    XrAction eye_action = XR_NULL_HANDLE;
    aci.actionType = XR_ACTION_TYPE_POSE_INPUT;
    aci.countSubactionPaths = 0;
    aci.subactionPaths = nullptr;
    std::strcpy(aci.actionName, "eye_gaze");
    std::strcpy(aci.localizedActionName, "User Intent");
    REQUIRE(create_action(set, &aci, &eye_action) == XR_SUCCESS);
    XrPath eye_profile = 0, eye_pose = 0;
    f_StringToPath(inst, "/interaction_profiles/ext/eye_gaze_interaction", &eye_profile);
    f_StringToPath(inst, "/user/eyes_ext/input/gaze_ext/pose", &eye_pose);
    g.eye_enabled = true; // MSFS enables XR_EXT_eye_gaze_interaction itself
    const XrActionSuggestedBinding eb{eye_action, eye_pose};
    sb.interactionProfile = eye_profile;
    sb.countSuggestedBindings = 1;
    sb.suggestedBindings = &eb;
    REQUIRE(layer.fn<PFN_xrSuggestInteractionProfileBindings>(inst, "xrSuggestInteractionProfileBindings")(inst, &sb) ==
            XR_SUCCESS);
    asi.action = eye_action;
    asi.subactionPath = XR_NULL_PATH;
    XrSpace eye_space = XR_NULL_HANDLE;
    REQUIRE(create_space(session, &asi, &eye_space) == XR_SUCCESS);
    const std::string eyes = "pos (0.000, -0.060, 0.000) yaw 30.0 pitch 4.9";
    CHECK(wait(session, nullptr, &fs) == XR_SUCCESS);
    CHECK(aim_text(right) == eyes);
    CHECK(aim_text(left) == left_real); // the other hand stays real
    g.eye_flags = 0; // a blink: the last eye ray is held
    CHECK(wait(session, nullptr, &fs) == XR_SUCCESS);
    CHECK(aim_text(right) == eyes);
    std::this_thread::sleep_for(std::chrono::milliseconds(120));
    CHECK(wait(session, nullptr, &fs) == XR_SUCCESS); // eyes lost: the head ray
    CHECK(aim_text(right) == frozen);
    g.eye_flags = XR_SPACE_LOCATION_ORIENTATION_VALID_BIT | XR_SPACE_LOCATION_ORIENTATION_TRACKED_BIT |
                  XR_SPACE_LOCATION_POSITION_VALID_BIT;
    CHECK(wait(session, nullptr, &fs) == XR_SUCCESS);
    CHECK(aim_text(right) == eyes);
    app_reads_a(0, 1); // lock on the eye ray; it stays when the eyes are lost
    g.eye_flags = 0;
    std::this_thread::sleep_for(std::chrono::milliseconds(120));
    CHECK(wait(session, nullptr, &fs) == XR_SUCCESS);
    CHECK(aim_text(right) == eyes);
    app_reads_a(0, 0);
    std::this_thread::sleep_for(std::chrono::milliseconds(250));
    CHECK(wait(session, nullptr, &fs) == XR_SUCCESS);
    CHECK(aim_text(right) == frozen); // unlocked, eyes still lost: the head
    g.eye_flags = XR_SPACE_LOCATION_ORIENTATION_VALID_BIT | XR_SPACE_LOCATION_ORIENTATION_TRACKED_BIT |
                  XR_SPACE_LOCATION_POSITION_VALID_BIT;

    // S3b joystick: mapped button presses become presses of the app's a_click on the gaze hand, one
    // per step with a release in between; the real state is kept otherwise.
    using JoyFn = void (*)(const char*, int, int);
    const auto joy = reinterpret_cast<JoyFn>(dlsym(layer.lib, "vrknob_msfs_test_joystick"));
    REQUIRE(joy != nullptr);
    const auto sync = layer.fn<PFN_xrSyncActions>(inst, "xrSyncActions");
    XrActiveActionSet active{set, XR_NULL_PATH};
    XrActionsSyncInfo si{};
    si.type = XR_TYPE_ACTIONS_SYNC_INFO;
    si.countActiveActionSets = 1;
    si.activeActionSets = &active;
    const auto read_a = [&](int h) {
        XrActionStateGetInfo gi{};
        gi.type = XR_TYPE_ACTION_STATE_GET_INFO;
        gi.action = a_click;
        gi.subactionPath = hands[h];
        XrActionStateBoolean st{};
        st.type = XR_TYPE_ACTION_STATE_BOOLEAN;
        REQUIRE(get_bool(session, &gi, &st) == XR_SUCCESS);
        return std::pair<bool, bool>{st.currentState == XR_TRUE, st.changedSinceLastSync == XR_TRUE};
    };
    joy("FAKE test stick", 5, 1);
    joy("FAKE test stick", 5, 0);
    joy("FAKE test stick", 5, 1);
    joy("FAKE test stick", 5, 0); // released before the hold time: no repeats
    joy("FAKE test stick", 7, 1); // not mapped: logged
    joy("Other device", 5, 1);    // another device: not mapped
    REQUIRE(sync(session, &si) == XR_SUCCESS);
    CHECK(read_a(1) == std::pair{true, true});
    CHECK(read_a(1) == std::pair{true, true}); // the same within one sync
    CHECK(read_a(0) == std::pair{false, false}); // not the gaze hand
    REQUIRE(sync(session, &si) == XR_SUCCESS);
    CHECK(read_a(1) == std::pair{false, true});
    REQUIRE(sync(session, &si) == XR_SUCCESS);
    CHECK(read_a(1) == std::pair{true, true}); // the second step
    REQUIRE(sync(session, &si) == XR_SUCCESS);
    CHECK(read_a(1) == std::pair{false, true});
    REQUIRE(sync(session, &si) == XR_SUCCESS);
    CHECK(read_a(1) == std::pair{false, false});
    g.value["/user/hand/right/input/a/click"] = 1; // the real button still reaches the app
    REQUIRE(sync(session, &si) == XR_SUCCESS);
    CHECK(read_a(1).first);
    g.value["/user/hand/right/input/a/click"] = 0;
    CHECK(wait(session, nullptr, &fs) == XR_SUCCESS);
    // A hat held (a fast-turned encoder holds its button): one step, then repeats after the hold time.
    joy("FAKE test stick", vrknob::xrlayer::joy_hat_button(1, 0), 1);
    joy("FAKE test stick", vrknob::xrlayer::joy_hat_button(1, 2), 1); // not mapped
    std::this_thread::sleep_for(std::chrono::milliseconds(110));
    CHECK(wait(session, nullptr, &fs) == XR_SUCCESS); // first repeat
    std::this_thread::sleep_for(std::chrono::milliseconds(60));
    CHECK(wait(session, nullptr, &fs) == XR_SUCCESS); // second repeat (1/20 s later)
    joy("FAKE test stick", vrknob::xrlayer::joy_hat_button(1, 0), 0);
    std::this_thread::sleep_for(std::chrono::milliseconds(60));
    CHECK(wait(session, nullptr, &fs) == XR_SUCCESS); // released: no more
    int presses = 0;
    for (int i = 0; i < 8; ++i) {
        REQUIRE(sync(session, &si) == XR_SUCCESS);
        presses += read_a(1).first ? 1 : 0;
    }
    CHECK(presses == 3); // the press and two repeats

    // S3d: the cross, a quad layer after the app's own layers, at the gaze point 0.7 m ahead.
    app_reads_a(0, 0);
    std::this_thread::sleep_for(std::chrono::milliseconds(250));
    CHECK(wait(session, nullptr, &fs) == XR_SUCCESS); // the lock of the joystick steps ran out
    XrCompositionLayerProjection proj{};
    proj.type = XR_TYPE_COMPOSITION_LAYER_PROJECTION;
    proj.space = base;
    const XrCompositionLayerBaseHeader* app_layers[1] = {reinterpret_cast<const XrCompositionLayerBaseHeader*>(&proj)};
    XrFrameEndInfo fei{};
    fei.type = XR_TYPE_FRAME_END_INFO;
    fei.layerCount = 1;
    fei.layers = app_layers;
    const auto end_frame = layer.fn<PFN_xrEndFrame>(inst, "xrEndFrame");
    const auto check_at = [&](float x, float y, float z) {
        REQUIRE(g.quads.size() == 1);
        CHECK(g.quads[0].pose.position.x == doctest::Approx(x).epsilon(1e-3));
        CHECK(g.quads[0].pose.position.y == doctest::Approx(y).epsilon(1e-3));
        CHECK(g.quads[0].pose.position.z == doctest::Approx(z).epsilon(1e-3));
    };
    CHECK(end_frame(session, &fei) == XR_SUCCESS);
    CHECK(fei.layerCount == 1); // the app's struct is untouched
    CHECK(g.frame_layers == 2);
    check_at(-0.35f, 0.0f, -0.606f); // on the eye ray (30 deg left)
    CHECK(g.local_spaces.contains(g.quads[0].space));
    CHECK(g.quads[0].subImage.imageRect.offset.x == 0);
    CHECK(g.quads[0].size.width == doctest::Approx(0.0244f).epsilon(0.01));
    g.eye_flags = 0;
    std::this_thread::sleep_for(std::chrono::milliseconds(120));
    CHECK(wait(session, nullptr, &fs) == XR_SUCCESS);
    CHECK(end_frame(session, &fei) == XR_SUCCESS);
    check_at(0.0f, 0.0f, -0.7f); // eyes lost: straight ahead of the head
    CHECK(g.view_spaces.contains(g.quads[0].space));
    app_reads_a(0, 1);
    CHECK(end_frame(session, &fei) == XR_SUCCESS);
    check_at(0.0f, 0.1f, -0.7f); // locked: the frozen gaze point, the other colour
    CHECK(g.local_spaces.contains(g.quads[0].space));
    CHECK(g.quads[0].subImage.imageRect.offset.x == 128);
    app_reads_a(0, 0);
    CHECK(g.swapchains == 1); // one image, filled once
    CHECK(g.images_released == 1);
    fei.layerCount = 0; // a frame the app doesn't draw stays empty
    CHECK(end_frame(session, &fei) == XR_SUCCESS);
    CHECK(g.frame_layers == 0);
    fei.layerCount = 1;
    app_reads_clicks(1, 1); // gaze off: no cross
    CHECK(end_frame(session, &fei) == XR_SUCCESS);
    CHECK(g.frame_layers == 1);
    app_reads_clicks(0, 0);
    app_reads_clicks(0, 1); // on again
    app_reads_clicks(0, 0);
    const int ended = g.frames_ended;
    g.refuse_quads = true; // the runtime refuses the cross: the app's frame goes through unchanged
    CHECK(end_frame(session, &fei) == XR_SUCCESS);
    CHECK(g.frames_refused == 1);
    CHECK(g.frames_ended == ended + 1);
    CHECK(g.frame_layers == 1);
    CHECK(end_frame(session, &fei) == XR_SUCCESS); // and the cross stays off
    CHECK(g.frames_refused == 1);
    g.refuse_quads = false;
    // Another session whose runtime has no usable format: no cross, the app's frames go on.
    const XrSession session2 = new_handle<XrSession>();
    XrSpace right2 = XR_NULL_HANDLE;
    asi.action = aim;
    asi.subactionPath = hands[1];
    REQUIRE(create_space(session2, &asi, &right2) == XR_SUCCESS);
    g.formats = {10};
    CHECK(end_frame(session2, &fei) == XR_SUCCESS);
    CHECK(g.frame_layers == 1);
    CHECK(g.swapchains == 1);

    std::ifstream in(std::filesystem::path(VRKNOB_XR_LAYER_PATH).parent_path() / "VRKnob_xr.log");
    std::stringstream log;
    log << in.rdbuf();
    const std::string text = log.str();
    CHECK(text.find("with gaze aim: the right hand's aim pose follows the head "
                    "(ray 0.06 m below the eyes, aimed at 0.70 m)") != std::string::npos);
    CHECK(text.find("gaze aim: VRKnob's VIEW space created") != std::string::npos);
    CHECK(text.find("gaze aim: action cockpit/aim_pose [/user/hand/right] offset pos (0.000, 0.000, 0.000) yaw 0.0 "
                    "pitch 0.0 #2 is the right hand's aim") != std::string::npos); // the second right aim space
    CHECK(text.find("gaze aim: first pose replaced: pos (0.000, 0.040, 0.000) yaw 0.0 pitch 4.9") != std::string::npos);
    CHECK(text.find("gaze aim: head not located; the app gets the real aim pose") != std::string::npos);
    CHECK(text.find("summary:   gaze aim: 1 poses replaced, 2 real poses (head not located)") != std::string::npos);
    CHECK(text.find("observe: gaze hand toggle: long press (0.0 s) of the app's thumbstick_click") !=
          std::string::npos);
    CHECK(text.find("gaze aim: cockpit/thumbstick_click is the toggle") != std::string::npos);
    CHECK(text.find("gaze aim: long press (left): gaze on the left hand") != std::string::npos);
    CHECK(text.find("gaze aim: long press (both hands): gaze off, both hands real") != std::string::npos);
    CHECK(text.find("gaze aim: long press (right): gaze on the right hand") != std::string::npos);
    CHECK(text.find("observe: aim lock: the gaze hand's a_click b_click x_click y_click trigger_value trigger_click "
                    "thumbstick_x thumbstick_y freeze the aim until 0.2 s after the last use") != std::string::npos);
    CHECK(text.find("lock: cockpit/a_click locks the aim") != std::string::npos);
    CHECK(text.find("lock: right hand on (cockpit/a_click, head): aim frozen at pos (0.000, 0.040, 0.000) yaw 0.0 "
                    "pitch 4.9") != std::string::npos);
    CHECK(text.find("lock: right hand released after 0.") != std::string::npos);
    CHECK(text.find("lock: right hand released (the app created a reference space (recentre))") != std::string::npos);
    CHECK(text.find("summary:   lock: 1 new") != std::string::npos);
    CHECK(text.find("observe: hand lock on: the same inputs freeze a hand pointing with its controller") !=
          std::string::npos);
    CHECK(text.find("lock: left hand on (cockpit/a_click, controller): aim frozen at " + left_real) !=
          std::string::npos);
    CHECK(text.find("observe: eyes: the gaze follows the eyes when the runtime tracks them (1-euro 1.00 Hz, beta 2.0, "
                    "blinks held 0.05 s, correction yaw +0.0 pitch +0.0 deg), else the head") != std::string::npos);
    CHECK(text.find("eyes: the app's eye gaze space is action cockpit/eye_gaze") != std::string::npos);
    CHECK(text.find("eyes: tracked; the gaze follows the eyes") != std::string::npos);
    CHECK(text.find("eyes: first aim pose from the eyes: " + eyes) != std::string::npos);
    CHECK(text.find("lock: right hand on (cockpit/a_click, eyes): aim frozen at " + eyes) != std::string::npos);
    CHECK(text.find("summary:   eyes: ") != std::string::npos);
    CHECK(text.find("observe: cross: drawn at the gaze point, 0.70 m ahead (cyan; orange while locked)") !=
          std::string::npos);
    CHECK(text.find("cross: first shown (eyes) at pos (-0.350, 0.000, -0.606)") != std::string::npos);
    CHECK(text.find("cross: the runtime refused the frame with it (XrResult -23)") != std::string::npos);
    CHECK(text.find("cross: not available: the runtime has no 8-bit RGBA swapchain format") != std::string::npos);
    CHECK(text.find("observe:   VRKNOB_MSFS_JOY=Test Stick:5=a_click; nonsense") != std::string::npos);
    CHECK(text.find("observe: joystick: 'Test Stick' button 5 = a_click; 'Test Stick' hat1 up = a_click; pressed on "
                    "the gaze hand, 1 frame(s) per step, held: repeated after 0.10 s at 20/s") != std::string::npos);
    CHECK(text.find("joystick: 'FAKE test stick' hat1 down pressed (not mapped)") != std::string::npos);

    CHECK(text.find("observe: joystick: VRKNOB_MSFS_JOY: \"nonsense\" is not <device>:<button 1-128 or "
                    "hat1up..hat4left>=<action>") !=
          std::string::npos);
    CHECK(text.find("joystick: cockpit/a_click is pressed by joystick buttons") != std::string::npos);
    CHECK(text.find("joystick: 'FAKE test stick' button 7 pressed (not mapped)") != std::string::npos);
    CHECK(text.find("joystick: 'Other device' button 5 pressed (not mapped)") != std::string::npos);
    CHECK(text.find("joystick: first step: a_click pressed on the right hand") != std::string::npos);
    CHECK(text.find("summary:   joystick: steps a_click 2, 0 dropped") != std::string::npos);

    CHECK(layer.fn<PFN_xrDestroySession>(inst, "xrDestroySession")(session) == XR_SUCCESS);
    CHECK(layer.fn<PFN_xrDestroyInstance>(inst, "xrDestroyInstance")(inst) == XR_SUCCESS);
    unsetenv("VRKNOB_XR_SUMMARY_S");
    unsetenv("VRKNOB_MSFS_TOGGLE_S");
    unsetenv("VRKNOB_MSFS_LOCK_S");
    unsetenv("VRKNOB_MSFS_HAND_LOCK");
    unsetenv("VRKNOB_MSFS_EYE_HOLD_S");
    unsetenv("VRKNOB_MSFS_JOY");
    unsetenv("VRKNOB_MSFS_JOY_HOLD_S");
    unsetenv("VRKNOB_MSFS_JOY_HOLD_RATE");
}

TEST_CASE("xr layer (fake runtime): MSFS manifest outside MSFS is a silent pass-through") {
    setenv("VRKNOB_XR_ANY_PROCESS", "0", 1);
    g = Fake{};
    LoadedLayer layer("XR_APILAYER_VRKNOB_msfs");
    const XrInstance inst = layer.create_instance();
    PFN_xrVoidFunction f = nullptr;
    REQUIRE(layer.gipa(inst, "xrSyncActions", &f) == XR_SUCCESS);
    CHECK(f == reinterpret_cast<PFN_xrVoidFunction>(&f_Sync));
    REQUIRE(layer.gipa(inst, "xrSuggestInteractionProfileBindings", &f) == XR_SUCCESS);
    CHECK(f == reinterpret_cast<PFN_xrVoidFunction>(&f_Suggest));
    CHECK(g.paths.empty());
    CHECK(layer.state().flags == 0);
    f_DestroyInstance(inst);
}
#endif
