// VRKnob X-Plane plugin entry points.
//
// Rules from the SDK docs that this file follows:
//  - No XPLM calls from global/static initialisers (they run before XPluginStart).
//  - Aircraft-dependent work is deferred to the first flight-loop callback and to
//    XPLM_MSG_PLANE_LOADED, never done in XPluginStart.

#include "log.h"
#include "vrknob/version.h"

#include <XPLMDefs.h>
#include <XPLMPlanes.h>
#include <XPLMPlugin.h>
#include <XPLMProcessing.h>
#include <XPLMUtilities.h>

#include <array>
#include <cstdint>
#include <cstdio>

namespace {

constexpr const char* kName = "VRKnob";
constexpr const char* kSignature = "vrknob.plugin";
constexpr const char* kDescription = "Look at a cockpit control and turn it with your encoder.";

XPLMFlightLoopID g_deferred_init = nullptr;

void copy_out(char* dst, const char* src) {
    // X-Plane gives us 256-byte buffers for name/signature/description.
    std::snprintf(dst, 256, "%s", src);
}

void enable_feature(const char* feature) {
    if (XPLMHasFeature(feature)) {
        XPLMEnableFeature(feature, 1);
    } else {
        vrknob::xp::log("feature {} not available", feature);
    }
}

void log_user_aircraft() {
    std::array<char, 512> file{};
    std::array<char, 1024> path{};
    XPLMGetNthAircraftModel(0, file.data(), path.data());
    vrknob::xp::log("user aircraft: {} ({})", file.data(), path.data());
}

float deferred_init_cb(float, float, int, void*) {
    vrknob::xp::log("deferred init: sim is running");
    log_user_aircraft();
    return 0.0f; // run once
}

} // namespace

PLUGIN_API int XPluginStart(char* outName, char* outSig, char* outDesc) {
    copy_out(outName, kName);
    copy_out(outSig, kSignature);
    copy_out(outDesc, kDescription);

    enable_feature("XPLM_USE_NATIVE_PATHS");
    enable_feature("XPLM_USE_NATIVE_WIDGET_WINDOWS");
    enable_feature("XPLM_WANTS_DATAREF_NOTIFICATIONS");

    int xplane_version = 0;
    int xplm_version = 0;
    XPLMHostApplicationID host{};
    XPLMGetVersions(&xplane_version, &xplm_version, &host);
    vrknob::xp::log("version {} starting (X-Plane {}, XPLM {})", vrknob::version_string(),
                    xplane_version, xplm_version);

    XPLMCreateFlightLoop_t params{};
    params.structSize = sizeof(params);
    params.phase = xplm_FlightLoop_Phase_AfterFlightModel;
    params.callbackFunc = deferred_init_cb;
    params.refcon = nullptr;
    g_deferred_init = XPLMCreateFlightLoop(&params);
    XPLMScheduleFlightLoop(g_deferred_init, -1.0f, 1);
    return 1;
}

PLUGIN_API void XPluginStop() {
    if (g_deferred_init) {
        XPLMDestroyFlightLoop(g_deferred_init);
        g_deferred_init = nullptr;
    }
    vrknob::xp::log("stopped");
}

PLUGIN_API int XPluginEnable() {
    vrknob::xp::log("enabled");
    return 1;
}

PLUGIN_API void XPluginDisable() { vrknob::xp::log("disabled"); }

PLUGIN_API void XPluginReceiveMessage(XPLMPluginID /*from*/, int msg, void* param) {
    const auto index = static_cast<int>(reinterpret_cast<std::intptr_t>(param));
    switch (msg) {
    case XPLM_MSG_PLANE_LOADED:
        if (index == 0) {
            vrknob::xp::log("user plane loaded");
            log_user_aircraft();
        }
        break;
    case XPLM_MSG_PLANE_UNLOADED:
        if (index == 0) vrknob::xp::log("user plane unloaded");
        break;
    case XPLM_MSG_LIVERY_LOADED:
        if (index == 0) vrknob::xp::log("user livery loaded");
        break;
    case XPLM_MSG_ENTERED_VR:
        vrknob::xp::log("entered VR");
        break;
    case XPLM_MSG_EXITING_VR:
        vrknob::xp::log("exiting VR");
        break;
    default:
        break;
    }
}
