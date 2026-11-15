// VRKnob X-Plane plugin entry points.
//
// Rules from the SDK docs that this file follows:
//  - No XPLM calls from global/static initialisers (they run before XPluginStart).
//  - Aircraft-dependent work is deferred to the first flight-loop callback and to
//    XPLM_MSG_PLANE_LOADED, never done in XPluginStart.

#include "aircraft_loader.h"
#include "controller.h"
#include "headprobe.h"
#include "log.h"
#include "vrknob/paths.h"
#include "vrknob/version.h"
#include "vrknob_git.h"

#include <XPLMDefs.h>
#include <XPLMMenus.h>
#include <XPLMPlanes.h>
#include <XPLMPlugin.h>
#include <XPLMProcessing.h>
#include <XPLMUtilities.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <map>
#include <memory>
#include <string>

namespace {

constexpr const char* kName = "VRKnob";
constexpr const char* kSignature = "vrknob.plugin";
constexpr const char* kDescription = "Look at a cockpit control and turn it with your encoder.";

/// "0.1.0 (4b03037)": version plus the git commit of the build ("-dirty" = uncommitted changes).
std::string full_version() {
    const std::string git = VRKNOB_GIT_DESCRIBE;
    return std::string(vrknob::version_string()) + (git.empty() ? "" : " (" + git + ")");
}

XPLMFlightLoopID g_deferred_init = nullptr;
XPLMFlightLoopID g_load_poll = nullptr;
std::unique_ptr<vrknob::xp::AircraftLoader> g_loader;
std::shared_ptr<const vrknob::AircraftModel> g_model;
XPLMMenuID g_menu = nullptr;
std::unique_ptr<vrknob::xp::Controller> g_controller;
std::unique_ptr<vrknob::xp::HeadProbe> g_headprobe;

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

std::string user_aircraft_path() {
    std::array<char, 512> file{};
    std::array<char, 1024> path{};
    XPLMGetNthAircraftModel(0, file.data(), path.data());
    vrknob::xp::log("user aircraft: {} ({})", file.data(), path.data());
    // X-Plane may mix '\\' and '/' even with native paths enabled.
    return vrknob::normalize_separators(path.data());
}

void log_load_result(const vrknob::xp::LoadResult& r) {
    if (r.error) {
        vrknob::xp::log("aircraft load failed: {}", *r.error);
        return;
    }
    const auto& m = *r.model;
    std::size_t ok = 0, interactive = 0;
    std::map<std::string, int> types;
    for (const auto& o : m.objects) {
        if (!o.ok()) {
            vrknob::xp::log("  object {} failed: {}", o.attachment.file, o.error);
            continue;
        }
        ++ok;
        for (const auto& man : o.obj.manips) {
            ++types[man.type_name];
            if (man.interactive()) ++interactive;
        }
    }
    vrknob::xp::log("aircraft parsed in {} ms: {}/{} objects, {} manipulators ({} interactive)",
                    r.duration.count(), ok, m.objects.size(), m.manipulator_count(), interactive);
    std::string summary;
    for (const auto& [type, n] : types) summary += std::format(" {}={}", type, n);
    vrknob::xp::log("  by type:{}", summary);
    for (const auto& w : m.warnings) vrknob::xp::log("  {}", w);
    if (m.vrconfig) {
        const auto holds = std::count_if(m.vrconfig->manips.begin(), m.vrconfig->manips.end(),
                                         [](const auto& h) { return h.hold; });
        vrknob::xp::log("  vrconfig: {} manipulator hints ({} HOLD_MANIP), {} teleport hotspots",
                        m.vrconfig->manips.size(), holds, m.vrconfig->teleport_hotspots);
    } else {
        vrknob::xp::log("  vrconfig: none");
    }
}

void start_aircraft_load() {
    const std::string path = user_aircraft_path();
    if (path.empty() || !g_loader) return;
    g_loader->start(path);
    XPLMScheduleFlightLoop(g_load_poll, 0.1f, 1);
}

float load_poll_cb(float, float, int, void*) {
    if (!g_loader) return 0.0f;
    if (auto r = g_loader->poll()) {
        log_load_result(*r);
        if (!r->error) {
            g_model = r->model;
            if (g_controller) g_controller->set_model(g_model);
            if (g_headprobe) g_headprobe->set_model(g_model);
        }
        return 0.0f; // done until the next load
    }
    return g_loader->pending() ? 0.1f : 0.0f;
}

float deferred_init_cb(float, float, int, void*) {
    vrknob::xp::log("deferred init: sim is running");
    start_aircraft_load(); // no-op if PLANE_LOADED already started it
    return 0.0f; // run once
}

} // namespace

PLUGIN_API int XPluginStart(char* outName, char* outSig, char* outDesc) {
    copy_out(outName, kName);
    copy_out(outSig, kSignature);
    copy_out(outDesc, ("VRKnob " + full_version() + ". " + kDescription).c_str()); // shown in PluginAdmin

    enable_feature("XPLM_USE_NATIVE_PATHS");
    enable_feature("XPLM_USE_NATIVE_WIDGET_WINDOWS");
    enable_feature("XPLM_WANTS_DATAREF_NOTIFICATIONS");

    int xplane_version = 0;
    int xplm_version = 0;
    XPLMHostApplicationID host{};
    XPLMGetVersions(&xplane_version, &xplm_version, &host);
    vrknob::xp::log("version {} starting (X-Plane {}, XPLM {})", full_version(),
                    xplane_version, xplm_version);

    XPLMCreateFlightLoop_t params{};
    params.structSize = sizeof(params);
    params.phase = xplm_FlightLoop_Phase_AfterFlightModel;
    params.callbackFunc = deferred_init_cb;
    params.refcon = nullptr;
    g_deferred_init = XPLMCreateFlightLoop(&params);
    XPLMScheduleFlightLoop(g_deferred_init, -1.0f, 1);

    params.callbackFunc = load_poll_cb;
    g_load_poll = XPLMCreateFlightLoop(&params);
    g_loader = std::make_unique<vrknob::xp::AircraftLoader>();

    XPLMMenuID plugins = XPLMFindPluginsMenu();
    const int item = XPLMAppendMenuItem(plugins, "VRKnob", nullptr, 0);
    g_menu = XPLMCreateMenu("VRKnob", plugins, item, nullptr, nullptr);
    g_controller = std::make_unique<vrknob::xp::Controller>(g_menu);
    XPLMAppendMenuSeparator(g_menu);
    g_headprobe = std::make_unique<vrknob::xp::HeadProbe>(g_menu);
    XPLMAppendMenuSeparator(g_menu);
    const int about = XPLMAppendMenuItem(g_menu, ("VRKnob " + full_version()).c_str(), nullptr, 0);
    XPLMEnableMenuItem(g_menu, about, 0); // information only
    return 1;
}

PLUGIN_API void XPluginStop() {
    g_headprobe.reset();
    g_controller.reset();
    if (g_menu) {
        XPLMDestroyMenu(g_menu);
        g_menu = nullptr;
    }
    g_loader.reset(); // waits for a pending load
    g_model.reset();
    for (XPLMFlightLoopID* loop : {&g_deferred_init, &g_load_poll}) {
        if (*loop) {
            XPLMDestroyFlightLoop(*loop);
            *loop = nullptr;
        }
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
            start_aircraft_load();
        }
        break;
    case XPLM_MSG_PLANE_UNLOADED:
        if (index == 0) {
            vrknob::xp::log("user plane unloaded");
            g_model.reset();
            if (g_controller) g_controller->set_model(nullptr);
            if (g_headprobe) g_headprobe->set_model(nullptr);
            if (g_loader) g_loader->forget();
        }
        break;
    case XPLM_MSG_LIVERY_LOADED:
        if (index == 0) vrknob::xp::log("user livery loaded");
        break;
    case XPLM_MSG_ENTERED_VR:
        vrknob::xp::log("entered VR");
        if (g_controller) g_controller->on_vr_changed(true);
        if (g_headprobe) g_headprobe->on_vr_changed(true);
        break;
    case XPLM_MSG_EXITING_VR:
        vrknob::xp::log("exiting VR");
        if (g_controller) g_controller->on_vr_changed(false);
        if (g_headprobe) g_headprobe->on_vr_changed(false);
        break;
    default:
        break;
    }
}
