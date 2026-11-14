#include "headprobe.h"

#include "dataref.h"
#include "gl_draw.h"
#include "log.h"
#include "vrknob/frames.h"
#include "vrknob/obj8.h"

#include <XPLMCamera.h>
#include <XPLMDisplay.h>
#include <XPLMGraphics.h>
#include <XPLMProcessing.h>
#include <XPLMUtilities.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cctype>
#include <format>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace vrknob::xp {

namespace {

constexpr float kSampleInterval = 0.2f; // 5 Hz
constexpr double kFeetToMetres = 0.3048;

/// Targets for the user protocol (Laminar C172), identified by their first command.
struct TargetDef {
    const char* label;
    const char* command;
};
constexpr std::array kTargets{
    TargetDef{"Heading bug knob", "sim/autopilot/heading_up"},
    TargetDef{"OBS1 knob", "sim/radios/obs1_down"},
    TargetDef{"Baro knob", "sim/instruments/barometer_up"},
    TargetDef{"Battery switch", "sim/electrical/battery_1_on"},
    TargetDef{"Fuel selector", "laminar/c172/fuel_selector_up"},
};

std::string v3(const Vec3& v) { return std::format("({:.4f},{:.4f},{:.4f})", v.x, v.y, v.z); }

bool icontains(std::string_view hay, std::string_view needle) {
    auto it = std::search(hay.begin(), hay.end(), needle.begin(), needle.end(), [](char a, char b) {
        return std::tolower(static_cast<unsigned char>(a)) ==
               std::tolower(static_cast<unsigned char>(b));
    });
    return it != hay.end();
}

/// A gaze ray candidate in the aircraft frame (origin relative to the CG-or-reference point
/// is exactly what we are trying to find out, see the obj/cg variants below).
struct Source {
    std::string name;
    Vec3 origin; ///< aircraft frame
    Vec3 dir;    ///< aircraft frame, unit
};

struct ModelviewSample {
    CameraPose pose;     ///< in the local world frame
    double time = -1;    ///< XPLMGetElapsedTime when captured
    std::array<float, 16> raw{};
};

/// Rest-pose geometry of a probe target in the OBJ frame.
struct TargetGeom {
    std::vector<Triangle> tris;
    Sphere bounds;
};

constexpr gl::Color kReticleColor{0.2f, 1.0f, 0.2f, 0.95f};
constexpr gl::Color kObjColor{1.0f, 0.9f, 0.1f, 1.0f};   // yellow: OBJ frame == aircraft frame
constexpr gl::Color kCgColor{1.0f, 0.2f, 1.0f, 1.0f};    // magenta: OBJ = aircraft + CG offset
constexpr double kReticleArmDeg = 1.0;
constexpr double kDefaultReticleDistance = 0.7;

} // namespace

struct HeadProbe::Impl {
    // --- XPLM handles
    XPLMCommandRef cmd_toggle = nullptr, cmd_mark = nullptr, cmd_reset = nullptr;
    XPLMFlightLoopID loop = nullptr;
    XPLMWindowID window = nullptr;
    bool draw_cb_registered = false;

    // --- datarefs
    Dataref vr_enabled{"sim/graphics/VR/enabled"};
    Dataref view_type{"sim/graphics/view/view_type"};
    Dataref head_x{"sim/graphics/view/pilots_head_x"}, head_y{"sim/graphics/view/pilots_head_y"},
        head_z{"sim/graphics/view/pilots_head_z"};
    Dataref head_psi{"sim/graphics/view/pilots_head_psi"},
        head_the{"sim/graphics/view/pilots_head_the"}, head_phi{"sim/graphics/view/pilots_head_phi"};
    Dataref local_x{"sim/flightmodel/position/local_x"}, local_y{"sim/flightmodel/position/local_y"},
        local_z{"sim/flightmodel/position/local_z"};
    Dataref psi{"sim/flightmodel/position/psi"}, theta{"sim/flightmodel/position/theta"},
        phi{"sim/flightmodel/position/phi"};
    // Only valid inside draw callbacks:
    Dataref modelview{"sim/graphics/view/modelview_matrix"};
    Dataref projection{"sim/graphics/view/projection_matrix"};
    Dataref draw_call_type{"sim/graphics/view/draw_call_type"};
    Dataref world_render_type{"sim/graphics/view/world_render_type"};
    std::vector<Dataref> discovered; ///< VR/head datarefs found by introspection, sampled at marks
    bool discovery_done = false;

    // --- state
    bool active = false;
    int next_target = 0;
    int mark_count = 0;
    std::shared_ptr<const AircraftModel> model;
    std::array<std::optional<TargetGeom>, kTargets.size()> targets{};
    Vec3 cg_offset;                 ///< (0, cgY, cgZ) in metres, OBJ = aircraft + cg_offset (hypothesis)
    std::optional<Vec3> pilot_eye;  ///< _pe_xyz in metres
    std::map<int, ModelviewSample> mv; ///< by draw_call_type
    double ipd = 0;                    ///< metres, from the last left/right eye pair
    std::string last_sample_line;
    std::vector<std::string> window_lines;

    explicit Impl(XPLMMenuID menu);
    ~Impl();

    void find_datarefs();
    void discover_datarefs();
    void set_active(bool on);
    void create_windows();
    void destroy_windows();
    void place_window(bool vr);
    void set_model(std::shared_ptr<const AircraftModel> m);

    AircraftPose aircraft_pose() const {
        return {{local_x.get(), local_y.get(), local_z.get()}, psi.get(), theta.get(), phi.get()};
    }
    std::vector<Source> sources() const;
    std::string error_summary(int target, const std::vector<Source>& srcs, bool compact) const;
    void sample(bool is_mark);
    void do_mark();
    void draw_overlay(int draw_type, const ModelviewSample& eye, const float proj[16]);
    [[nodiscard]] std::optional<Vec3> target_center(int t) const {
        const auto& g = targets[static_cast<std::size_t>(t)];
        return g ? std::optional<Vec3>(g->bounds.center) : std::nullopt;
    }

    static int command_cb(XPLMCommandRef cmd, XPLMCommandPhase phase, void* refcon);
    static float loop_cb(float, float, int, void* refcon);
    static int draw3d_cb(XPLMDrawingPhase, int, void* refcon);
    static void draw_window_cb(XPLMWindowID id, void* refcon);
    static int click_cb(XPLMWindowID, int, int, XPLMMouseStatus, void*) { return 0; }
    static void key_cb(XPLMWindowID, char, XPLMKeyFlags, char, void*, int) {}
    static XPLMCursorStatus cursor_cb(XPLMWindowID, int, int, void*) { return xplm_CursorDefault; }
    static int wheel_cb(XPLMWindowID, int, int, int, int, void*) { return 0; }
};

// ---------------------------------------------------------------------------------------------

HeadProbe::Impl::Impl(XPLMMenuID menu) {
    cmd_toggle = XPLMCreateCommand("vrknob/headprobe/toggle", "VRKnob: head probe start/stop");
    cmd_mark = XPLMCreateCommand("vrknob/headprobe/mark", "VRKnob: head probe mark target");
    cmd_reset = XPLMCreateCommand("vrknob/headprobe/reset", "VRKnob: head probe restart targets");
    for (auto* c : {cmd_toggle, cmd_mark, cmd_reset}) XPLMRegisterCommandHandler(c, command_cb, 1, this);

    if (menu) {
        XPLMAppendMenuItemWithCommand(menu, "Head probe: start/stop", cmd_toggle);
        XPLMAppendMenuItemWithCommand(menu, "Head probe: mark target", cmd_mark);
        XPLMAppendMenuItemWithCommand(menu, "Head probe: restart targets", cmd_reset);
    }

    XPLMCreateFlightLoop_t params{};
    params.structSize = sizeof(params);
    params.phase = xplm_FlightLoop_Phase_AfterFlightModel;
    params.callbackFunc = loop_cb;
    params.refcon = this;
    loop = XPLMCreateFlightLoop(&params);
}

HeadProbe::Impl::~Impl() {
    set_active(false);
    for (auto* c : {cmd_toggle, cmd_mark, cmd_reset}) XPLMUnregisterCommandHandler(c, command_cb, 1, this);
    if (loop) XPLMDestroyFlightLoop(loop);
}

void HeadProbe::Impl::find_datarefs() {
    for (Dataref* d : {&vr_enabled, &view_type, &head_x, &head_y, &head_z, &head_psi, &head_the,
                       &head_phi, &local_x, &local_y, &local_z, &psi, &theta, &phi, &modelview,
                       &projection, &draw_call_type, &world_render_type}) {
        if (!d->find()) log("HP missing dataref {}", d->name());
    }
}

void HeadProbe::Impl::discover_datarefs() {
    if (discovery_done) return;
    discovery_done = true;
    const int count = XPLMCountDataRefs();
    std::vector<XPLMDataRef> refs(static_cast<std::size_t>(count));
    XPLMGetDataRefsByIndex(0, count, refs.data());
    int listed = 0;
    for (XPLMDataRef r : refs) {
        if (!r) continue;
        XPLMDataRefInfo_t info{};
        info.structSize = sizeof(info);
        XPLMGetDataRefInfo(r, &info);
        if (!info.name) continue;
        const std::string_view name = info.name;
        const bool vr = name.starts_with("sim/graphics/VR/");
        const bool head = icontains(name, "head") || icontains(name, "hmd");
        if (!vr && !(head && name.starts_with("sim/graphics/"))) continue;
        log("HP DREF {} type={} writable={}", name, static_cast<int>(info.type), info.writable);
        ++listed;
        const bool interesting = head || icontains(name, "pose") || icontains(name, "quat") ||
                                 icontains(name, "orient");
        const bool numeric = (info.type & (xplmType_Float | xplmType_Double | xplmType_Int |
                                           xplmType_FloatArray)) != 0;
        if (interesting && numeric) {
            Dataref d{std::string(name)};
            d.find();
            discovered.push_back(std::move(d));
        }
    }
    log("HP discovered {} VR/head datarefs of {} total; sampling {} at marks", listed, count,
        discovered.size());
}

void HeadProbe::Impl::set_model(std::shared_ptr<const AircraftModel> m) {
    model = std::move(m);
    targets.fill(std::nullopt);
    cg_offset = {};
    pilot_eye.reset();
    if (!model) return;
    cg_offset = Vec3{0, model->acf.cg_y_ft.value_or(0), model->acf.cg_z_ft.value_or(0)} * kFeetToMetres;
    if (model->acf.pilot_eye_ft) pilot_eye = *model->acf.pilot_eye_ft * kFeetToMetres;

    for (const auto& o : model->objects) {
        if (!o.ok() || o.obj.manips.empty()) continue;
        const auto geo = build_manip_geometry(o.obj, zero_value);
        for (std::size_t t = 0; t < kTargets.size(); ++t) {
            if (targets[t]) continue;
            for (std::size_t i = 0; i < o.obj.manips.size(); ++i) {
                const auto& man = o.obj.manips[i];
                if (!man.commands.empty() && man.commands.front() == kTargets[t].command &&
                    !geo[i].triangles.empty()) {
                    targets[t] = TargetGeom{geo[i].triangles, geo[i].bounds};
                    break;
                }
            }
        }
    }
    int found = 0;
    for (const auto& g : targets) found += g ? 1 : 0;
    log("HP {} of {} probe targets found in this aircraft", found, kTargets.size());
}

// ---------------------------------------------------------------------------------------------
// Sampling

std::vector<Source> HeadProbe::Impl::sources() const {
    std::vector<Source> out;
    // 1. pilots_head_* (documented as relative to the aircraft)
    out.push_back({"head", {head_x.get(), head_y.get(), head_z.get()},
                   dir_from_heading_pitch(head_psi.get(), head_the.get())});

    // 2. XPLMReadCameraPosition (local world frame) -> aircraft frame
    const Mat4 w2a = world_to_aircraft(aircraft_pose());
    XPLMCameraPosition_t cam{};
    XPLMReadCameraPosition(&cam);
    out.push_back({"cam", w2a.transform_point({cam.x, cam.y, cam.z}),
                   normalize(w2a.transform_dir(dir_from_heading_pitch(cam.heading, cam.pitch)))});

    // 3. modelview matrix per draw_call_type (1 mono, 3 left eye, 4 right eye)
    const double now = XPLMGetElapsedTime();
    for (const auto& [type, s] : mv) {
        if (now - s.time > 1.0) continue; // stale
        out.push_back({std::format("mv{}", type), w2a.transform_point(s.pose.position),
                       normalize(w2a.transform_dir(s.pose.forward))});
    }
    return out;
}

std::string HeadProbe::Impl::error_summary(int target, const std::vector<Source>& srcs,
                                           bool compact) const {
    const auto c = target_center(target);
    if (!c) return "no target geometry";
    std::string s;
    for (const auto& src : srcs) {
        // Two hypotheses for the source's origin: already in the OBJ frame, or relative to the CG.
        const double e_obj = angle_between_deg(src.dir, *c - src.origin);
        const double e_cg = angle_between_deg(src.dir, *c - (src.origin + cg_offset));
        s += compact ? std::format(" {} {:.1f}/{:.1f}", src.name, e_obj, e_cg)
                     : std::format(" | {} obj={:.2f} cg={:.2f}", src.name, e_obj, e_cg);
    }
    return s;
}

void HeadProbe::Impl::sample(bool is_mark) {
    XPLMCameraPosition_t cam{};
    XPLMReadCameraPosition(&cam);
    const AircraftPose ap = aircraft_pose();
    const auto srcs = sources();

    std::string line = std::format(
        "t={:.2f} vr={} vt={} head={} hpr=({:.2f},{:.2f},{:.2f}) cam={} cam_hpr=({:.2f},{:.2f},{:.2f}) "
        "zoom={:.2f} acf={} att=({:.2f},{:.2f},{:.2f})",
        XPLMGetElapsedTime(), vr_enabled.geti(), view_type.geti(),
        v3({head_x.get(), head_y.get(), head_z.get()}), head_psi.get(), head_the.get(), head_phi.get(),
        v3({cam.x, cam.y, cam.z}), cam.heading, cam.pitch, cam.roll, cam.zoom, v3(ap.local), ap.psi,
        ap.theta, ap.phi);
    for (const auto& s : srcs) line += std::format(" {}:o={} d={}", s.name, v3(s.origin), v3(s.dir));
    log("HP {}", line);

    // Live view for the window.
    window_lines.clear();
    window_lines.push_back(std::format("VRKnob head probe   VR={}   marks={}", vr_enabled.geti(),
                                       mark_count));
    window_lines.push_back(std::format("Next target {}/{}: {}", next_target + 1, kTargets.size(),
                                       kTargets[static_cast<std::size_t>(next_target)].label));
    window_lines.push_back(std::format("head pos {}  psi {:.1f} the {:.1f}",
                                       v3({head_x.get(), head_y.get(), head_z.get()}),
                                       head_psi.get(), head_the.get()));
    window_lines.push_back(std::format("cam  hdg {:.1f} pitch {:.1f}", cam.heading, cam.pitch));
    window_lines.push_back(std::format("green + = view centre, yellow = obj frame, magenta = cg frame"
                                       "   ipd={:.1f} mm", ipd * 1000));
    window_lines.push_back("error to target (deg) obj/cg:");
    window_lines.push_back(error_summary(next_target, srcs, true));
    (void)is_mark;
}

void HeadProbe::Impl::do_mark() {
    if (!active) set_active(true);
    ++mark_count;
    const int t = next_target;
    const auto c = target_center(t);
    const auto srcs = sources();
    log("MARK {} target={} \"{}\" center={}{}", mark_count, t + 1,
        kTargets[static_cast<std::size_t>(t)].label, c ? v3(*c) : std::string("n/a"),
        error_summary(t, srcs, false));
    if (pilot_eye) log("MARK {} pilot_eye_obj={} cg_offset={}", mark_count, v3(*pilot_eye), v3(cg_offset));
    for (const auto& [type, s] : mv) {
        std::string raw;
        for (float f : s.raw) raw += std::format(" {:.5f}", f);
        log("MARK {} mv{} age={:.2f} raw:{}", mark_count, type, XPLMGetElapsedTime() - s.time, raw);
    }
    for (const auto& d : discovered) {
        std::string val;
        if (d.types() & xplmType_FloatArray) {
            std::vector<float> f;
            d.get_floats(f, 16);
            for (float x : f) val += std::format(" {:.4f}", x);
        } else {
            val = std::format(" {:.4f}", d.get());
        }
        log("MARK {} dref {} ={}", mark_count, d.name(), val);
    }
    sample(true);
    next_target = (next_target + 1) % static_cast<int>(kTargets.size());
}

// ---------------------------------------------------------------------------------------------
// Activation, windows

void HeadProbe::Impl::set_active(bool on) {
    if (on == active) return;
    active = on;
    if (on) {
        find_datarefs();
        discover_datarefs();
        draw_cb_registered = XPLMRegisterDrawCallback(draw3d_cb, xplm_Phase_Modern3D, 0, this) != 0;
        if (!draw_cb_registered) log("HP could not register the Modern3D draw callback");
        create_windows();
        XPLMScheduleFlightLoop(loop, kSampleInterval, 1);
        log("HP started (marks so far: {}, next target {})", mark_count, next_target + 1);
    } else {
        if (draw_cb_registered) XPLMUnregisterDrawCallback(draw3d_cb, xplm_Phase_Modern3D, 0, this);
        draw_cb_registered = false;
        XPLMScheduleFlightLoop(loop, 0, 1);
        destroy_windows();
        mv.clear();
        log("HP stopped");
    }
}

void HeadProbe::Impl::create_windows() {
    int l = 0, t = 0, r = 0, b = 0;
    XPLMGetScreenBoundsGlobal(&l, &t, &r, &b);

    XPLMCreateWindow_t p{};
    p.structSize = sizeof(p);
    p.visible = 1;
    p.drawWindowFunc = draw_window_cb;
    p.handleMouseClickFunc = click_cb;
    p.handleRightClickFunc = click_cb;
    p.handleKeyFunc = key_cb;
    p.handleCursorFunc = cursor_cb;
    p.handleMouseWheelFunc = wheel_cb;
    p.refcon = this;
    p.layer = xplm_WindowLayerFloatingWindows;
    p.decorateAsFloatingWindow = xplm_WindowDecorationRoundRectangle;
    p.left = l + 50;
    p.top = t - 100;
    p.right = p.left + 560;
    p.bottom = p.top - 170;
    window = XPLMCreateWindowEx(&p);
    XPLMSetWindowTitle(window, "VRKnob head probe");

    place_window(vr_enabled.geti() != 0);
}

void HeadProbe::Impl::place_window(bool vr) {
    if (!window) return;
    if (vr) {
        XPLMSetWindowPositioningMode(window, xplm_WindowVR, -1);
        XPLMSetWindowGeometryVR(window, 560, 170);
    } else {
        XPLMSetWindowPositioningMode(window, xplm_WindowPositionFree, -1);
    }
}

void HeadProbe::Impl::destroy_windows() {
    if (window) {
        XPLMDestroyWindow(window);
        window = nullptr;
    }
}

// ---------------------------------------------------------------------------------------------
// Callbacks

int HeadProbe::Impl::command_cb(XPLMCommandRef cmd, XPLMCommandPhase phase, void* refcon) {
    auto* self = static_cast<Impl*>(refcon);
    if (phase != xplm_CommandBegin) return 0;
    if (cmd == self->cmd_toggle) self->set_active(!self->active);
    else if (cmd == self->cmd_mark) self->do_mark();
    else if (cmd == self->cmd_reset) {
        self->next_target = 0;
        log("HP targets restarted at 1");
    }
    return 0;
}

float HeadProbe::Impl::loop_cb(float, float, int, void* refcon) {
    auto* self = static_cast<Impl*>(refcon);
    if (!self->active) return 0;
    self->sample(false);
    return kSampleInterval;
}

int HeadProbe::Impl::draw3d_cb(XPLMDrawingPhase, int, void* refcon) {
    auto* self = static_cast<Impl*>(refcon);
    if (self->world_render_type.geti() != 0) return 1; // only the regular pass
    ModelviewSample s;
    std::vector<float> m;
    if (self->modelview.get_floats(m, 16) != 16) return 1;
    std::copy(m.begin(), m.end(), s.raw.begin());
    s.pose = camera_from_modelview(s.raw.data());
    s.time = XPLMGetElapsedTime();
    const int type = self->draw_call_type.geti();
    self->mv[type] = s;

    // IPD from the latest left/right pair (both eyes are rendered in the same frame).
    if (type == kDrawRightEye) {
        auto left = self->mv.find(kDrawLeftEye);
        if (left != self->mv.end() && s.time - left->second.time < 0.05)
            self->ipd = length(s.pose.position - left->second.pose.position);
    }

    std::vector<float> proj;
    if (self->projection.get_floats(proj, 16) == 16) self->draw_overlay(type, s, proj.data());
    return 1;
}

void HeadProbe::Impl::draw_overlay(int draw_type, const ModelviewSample& eye, const float proj[16]) {
    const CameraPose& cam = eye.pose;
    const Mat4 a2w = aircraft_to_world(aircraft_pose());
    const Vec3 head = head_center(cam, draw_type, ipd);

    gl::WorldScope scope(proj, eye.raw.data());

    // Target highlight for both frame hypotheses.
    double distance = kDefaultReticleDistance;
    if (const auto& g = targets[static_cast<std::size_t>(next_target)]) {
        const double pulse = 0.5 + 0.5 * std::sin(XPLMGetElapsedTime() * 2 * kPi * 1.5);
        struct Hyp {
            Mat4 obj_to_world;
            gl::Color color;
        };
        const Hyp hyps[] = {
            {a2w, kObjColor},
            {a2w * Mat4::translation(-cg_offset), kCgColor},
        };
        for (const auto& h : hyps) {
            std::vector<Triangle> tris;
            tris.reserve(g->tris.size());
            for (const auto& t : g->tris)
                tris.push_back({h.obj_to_world.transform_point(t.a),
                                h.obj_to_world.transform_point(t.b),
                                h.obj_to_world.transform_point(t.c)});
            gl::Color fill = h.color;
            fill.a = static_cast<float>(0.25 + 0.35 * pulse);
            gl::triangles(tris, fill);
            const Vec3 c = h.obj_to_world.transform_point(g->bounds.center);
            gl::circle(c, cam.right, cam.up, g->bounds.radius * 1.3 + 0.005, h.color, 3.0f);
        }
        const double d = length(a2w.transform_point(g->bounds.center) - head);
        if (d > 0.2 && d < 3.0) distance = d;
    }

    // Head-locked reticle at the target's distance, so both eyes converge on it.
    const Vec3 p = head + cam.forward * distance;
    const double arm = distance * std::tan(deg_to_rad(kReticleArmDeg));
    const double gap = arm * 0.3;
    gl::lines({p + cam.right * gap, p + cam.right * arm, p - cam.right * gap, p - cam.right * arm,
               p + cam.up * gap, p + cam.up * arm, p - cam.up * gap, p - cam.up * arm},
              kReticleColor, 3.0f);
    gl::disc(p, cam.right, cam.up, arm * 0.12, kReticleColor);
}

void HeadProbe::Impl::draw_window_cb(XPLMWindowID id, void* refcon) {
    auto* self = static_cast<Impl*>(refcon);
    XPLMSetGraphicsState(0, 0, 0, 0, 1, 1, 0);
    int l = 0, t = 0, r = 0, b = 0;
    XPLMGetWindowGeometry(id, &l, &t, &r, &b);
    float white[3] = {1, 1, 1};
    int y = t - 20;
    for (const auto& line : self->window_lines) {
        XPLMDrawString(white, l + 10, y, const_cast<char*>(line.c_str()), nullptr,
                       xplmFont_Proportional);
        y -= 18;
    }
}

// ---------------------------------------------------------------------------------------------

HeadProbe::HeadProbe(XPLMMenuID menu) : impl_(std::make_unique<Impl>(menu)) {}
HeadProbe::~HeadProbe() = default;

void HeadProbe::set_model(std::shared_ptr<const AircraftModel> model) {
    impl_->set_model(std::move(model));
}
void HeadProbe::on_vr_changed(bool entering) { impl_->place_window(entering); }
void HeadProbe::toggle() { impl_->set_active(!impl_->active); }
void HeadProbe::mark() { impl_->do_mark(); }
void HeadProbe::reset() { impl_->next_target = 0; }

} // namespace vrknob::xp
