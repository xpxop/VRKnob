// The OpenXR layer (xrlayer/src/layer.cpp) against a fake loader + runtime: the test loads the real
// layer library, negotiates like the OpenXR loader, creates an instance through it and makes the
// calls X-Plane makes. Linux only (dlopen); the Windows DLL is the same code.

#include "vrknob/xr_bridge.h"

#include <openxr/openxr.h>
#include <openxr/openxr_loader_negotiation.h>

#include <doctest/doctest.h>

#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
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
    if (g.reject_extra_bindings && s->countSuggestedBindings > 1) return XR_ERROR_PATH_UNSUPPORTED;
    g.suggested[g.names[s->interactionProfile]] = s->countSuggestedBindings;
    return XR_SUCCESS;
}
XrResult XRAPI_CALL f_Attach(XrSession, const XrSessionActionSetsAttachInfo* a) {
    if (g.reject_extra_sets && a->countActionSets > 1) return XR_ERROR_VALIDATION_FAILURE;
    g.attached_sets = a->countActionSets;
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
    CHECK(ci->actionType == XR_ACTION_TYPE_POSE_INPUT);
    CHECK(ci->countSubactionPaths == 2);
    *a = new_handle<XrAction>();
    return XR_SUCCESS;
}
XrResult XRAPI_CALL f_CreateActionSpace(XrSession, const XrActionSpaceCreateInfo*, XrSpace* s) {
    ++g.spaces_created;
    *s = new_handle<XrSpace>();
    return XR_SUCCESS;
}
XrResult XRAPI_CALL f_CreateReferenceSpace(XrSession, const XrReferenceSpaceCreateInfo* ci, XrSpace* s) {
    CHECK(ci->referenceSpaceType == XR_REFERENCE_SPACE_TYPE_VIEW);
    ++g.spaces_created;
    *s = new_handle<XrSpace>();
    return XR_SUCCESS;
}
XrResult XRAPI_CALL f_DestroySpace(XrSpace) {
    ++g.spaces_destroyed;
    return XR_SUCCESS;
}
XrResult XRAPI_CALL f_LocateSpace(XrSpace, XrSpace, XrTime t, XrSpaceLocation* loc) {
    CHECK(t == 123456789);
    loc->locationFlags = XR_SPACE_LOCATION_POSITION_VALID_BIT | XR_SPACE_LOCATION_ORIENTATION_VALID_BIT;
    loc->pose.position = {0.25f, -0.3f, -0.2f};
    loc->pose.orientation = {0, 0, 0, 1};
    return XR_SUCCESS;
}
XrResult XRAPI_CALL f_GetInstanceProperties(XrInstance, XrInstanceProperties* p) {
    std::strcpy(p->runtimeName, "FakeRuntime");
    p->runtimeVersion = XR_MAKE_VERSION(1, 2, 3);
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

XrResult XRAPI_CALL f_gipa(XrInstance, const char* name, PFN_xrVoidFunction* fn) {
    static const std::map<std::string, PFN_xrVoidFunction> table = {
        {"xrStringToPath", reinterpret_cast<PFN_xrVoidFunction>(&f_StringToPath)},
        {"xrPathToString", reinterpret_cast<PFN_xrVoidFunction>(&f_PathToString)},
        {"xrSuggestInteractionProfileBindings", reinterpret_cast<PFN_xrVoidFunction>(&f_Suggest)},
        {"xrAttachSessionActionSets", reinterpret_cast<PFN_xrVoidFunction>(&f_Attach)},
        {"xrSyncActions", reinterpret_cast<PFN_xrVoidFunction>(&f_Sync)},
        {"xrWaitFrame", reinterpret_cast<PFN_xrVoidFunction>(&f_WaitFrame)},
        {"xrCreateActionSet", reinterpret_cast<PFN_xrVoidFunction>(&f_CreateActionSet)},
        {"xrCreateAction", reinterpret_cast<PFN_xrVoidFunction>(&f_CreateAction)},
        {"xrCreateActionSpace", reinterpret_cast<PFN_xrVoidFunction>(&f_CreateActionSpace)},
        {"xrCreateReferenceSpace", reinterpret_cast<PFN_xrVoidFunction>(&f_CreateReferenceSpace)},
        {"xrDestroySpace", reinterpret_cast<PFN_xrVoidFunction>(&f_DestroySpace)},
        {"xrLocateSpace", reinterpret_cast<PFN_xrVoidFunction>(&f_LocateSpace)},
        {"xrGetInstanceProperties", reinterpret_cast<PFN_xrVoidFunction>(&f_GetInstanceProperties)},
        {"xrDestroySession", reinterpret_cast<PFN_xrVoidFunction>(&f_DestroySession)},
        {"xrDestroyInstance", reinterpret_cast<PFN_xrVoidFunction>(&f_DestroyInstance)},
    };
    const auto it = table.find(name);
    *fn = it == table.end() ? nullptr : it->second;
    return it == table.end() ? XR_ERROR_FUNCTION_UNSUPPORTED : XR_SUCCESS;
}

XrResult XRAPI_CALL f_create_instance(const XrInstanceCreateInfo*, const XrApiLayerCreateInfo* li, XrInstance* i) {
    CHECK(li->nextInfo == nullptr); // the layer passed its own entry on
    *i = reinterpret_cast<XrInstance>(std::uintptr_t{1});
    return XR_SUCCESS;
}

// ---- the layer, as the loader sees it ------------------------------------------------------------

struct LoadedLayer {
    void* lib = nullptr;
    PFN_xrGetInstanceProcAddr gipa = nullptr;
    PFN_xrCreateApiLayerInstance create = nullptr;
    XrGetStateFn get_state = nullptr;

    LoadedLayer() {
        lib = dlopen(VRKNOB_XR_LAYER_PATH, RTLD_NOW | RTLD_LOCAL);
        REQUIRE_MESSAGE(lib, dlerror());
        auto negotiate = reinterpret_cast<PFN_xrNegotiateLoaderApiLayerInterface>(
            dlsym(lib, "xrNegotiateLoaderApiLayerInterface"));
        get_state = reinterpret_cast<XrGetStateFn>(dlsym(lib, kXrGetStateExport));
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
        REQUIRE(negotiate(&info, kXrLayerName, &req) == XR_SUCCESS);
        CHECK(XR_VERSION_MAJOR(req.layerApiVersion) == 1);
        CHECK(XR_VERSION_MINOR(req.layerApiVersion) == 0);
        gipa = req.getInstanceProcAddr;
        create = req.createApiLayerInstance;
    }
    ~LoadedLayer() { dlclose(lib); }

    XrInstance create_instance() {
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
    g = Fake{};
    LoadedLayer layer;
    const XrInstance inst = layer.create_instance();
    XrBridgeState s = layer.state();
    CHECK((s.flags & kXrInstance));
    CHECK(std::string(s.runtime) == "FakeRuntime");

    const XrSession session = run_app(layer, inst);
    CHECK(g.suggested["/interaction_profiles/oculus/touch_controller"] == 3); // app's 1 + left/right aim
    CHECK(g.attached_sets == 2);
    CHECK(g.synced_sets == 2);
    CHECK(g.spaces_created == 3); // two aim spaces + VIEW
    s = layer.state();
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
#endif
