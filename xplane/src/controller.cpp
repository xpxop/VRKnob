#include "controller.h"

#include "dataref.h"
#include "log.h"
#include "vrknob/actuator.h"
#include "vrknob/cockpit.h"
#include "vrknob/frames.h"
#include "vrknob/lock.h"
#include "vrknob/obj_writer.h"
#include "vrknob/paths.h"
#include "vrknob/resolver.h"
#include "vrknob/settings.h"

#include <XPLMCamera.h>
#include <XPLMDataAccess.h>
#include <XPLMDisplay.h>
#include <XPLMGraphics.h>
#include <XPLMInstance.h>
#include <XPLMPlugin.h>
#include <XPLMProcessing.h>
#include <XPLMScenery.h>
#include <XPLMUtilities.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <format>
#include <fstream>
#include <future>
#include <map>
#include <optional>
#include <unordered_map>
#include <string>
#include <vector>

namespace vrknob::xp {

namespace {

namespace fs = std::filesystem;

/// Instance dataref selecting the variant of an overlay object (cross size, highlight colour).
constexpr const char* kVariantRef = "vrknob/overlay/variant";
constexpr std::size_t kCrossCell = 0, kFocusCell = 1, kLockedCell = 2; // palette cells
constexpr float kFocusVariant = 0.0f, kLockedVariant = 1.0f;          // highlight colours
constexpr int kObjectsLoadedPerFrame = 12;
constexpr float kStatsInterval = 30.0f;
constexpr int kInfoWidth = 460, kInfoHeight = 100;

float variant_read(void*) { return 0.0f; }

/// Reads one dataref value (scalar or array element) on the main thread; 0 if missing.
double read_dataref(const DataRef& d) {
    XPLMDataRef ref = XPLMFindDataRef(d.name.c_str());
    if (!ref) return 0.0;
    const XPLMDataTypeID t = XPLMGetDataRefTypes(ref);
    if (d.index >= 0) {
        if (t & xplmType_FloatArray) {
            float f = 0;
            return XPLMGetDatavf(ref, &f, d.index, 1) == 1 ? f : 0.0;
        }
        if (t & xplmType_IntArray) {
            int i = 0;
            return XPLMGetDatavi(ref, &i, d.index, 1) == 1 ? i : 0.0;
        }
        return 0.0;
    }
    if (t & xplmType_Double) return XPLMGetDatad(ref);
    if (t & xplmType_Float) return XPLMGetDataf(ref);
    if (t & xplmType_Int) return XPLMGetDatai(ref);
    return 0.0;
}

/// Writes one dataref value (scalar or array element) with the matching accessor.
/// Returns false if the dataref is missing or read-only.
bool write_dataref(const DataRef& d, double v) {
    XPLMDataRef ref = XPLMFindDataRef(d.name.c_str());
    if (!ref || !XPLMCanWriteDataRef(ref)) return false;
    const XPLMDataTypeID t = XPLMGetDataRefTypes(ref);
    if (d.index >= 0) {
        if (t & xplmType_FloatArray) {
            float f = static_cast<float>(v);
            XPLMSetDatavf(ref, &f, d.index, 1);
            return true;
        }
        if (t & xplmType_IntArray) {
            int i = static_cast<int>(std::lround(v));
            XPLMSetDatavi(ref, &i, d.index, 1);
            return true;
        }
        return false;
    }
    if (t & xplmType_Double) XPLMSetDatad(ref, v);
    else if (t & xplmType_Float) XPLMSetDataf(ref, static_cast<float>(v));
    else if (t & xplmType_Int) XPLMSetDatai(ref, static_cast<int>(std::lround(v)));
    else return false;
    return true;
}

std::string describe(const std::vector<Action>& acts) {
    std::string s;
    for (const auto& a : acts) {
        if (!s.empty()) s += ", ";
        switch (a.kind) {
        case Action::Kind::CommandOnce: s += "once " + a.command; break;
        case Action::Kind::CommandBegin: s += "begin " + a.command; break;
        case Action::Kind::CommandEnd: s += "end " + a.command; break;
        case Action::Kind::SetValue: s += std::format("{} = {:g}", a.dataref.to_string(), a.value); break;
        }
    }
    return s.empty() ? "nothing" : s;
}

/// Everything the worker thread produces for one aircraft load.
struct Prepared {
    int generation = 0;
    std::shared_ptr<const AircraftModel> model;
    std::shared_ptr<const Cockpit> cockpit;
    std::string dir_rel;                  ///< relative to the X-Plane folder
    std::vector<std::string> highlight_files; ///< per control
    std::string cross_file;
    std::string error;
    double ms = 0;
};

Prepared prepare(int generation, std::shared_ptr<const AircraftModel> model,
                 std::map<std::string, double> values, Settings settings, fs::path dir,
                 std::string dir_rel) {
    // Worker thread: pure core code and file I/O only, no XPLM.
    Prepared p;
    p.generation = generation;
    const auto t0 = std::chrono::steady_clock::now();
    const ValueFn value = [&values](const DataRef& d) {
        const auto it = values.find(d.to_string());
        return it == values.end() ? 0.0 : it->second;
    };
    auto cp = std::make_shared<Cockpit>(build_cockpit(*model, value, settings));

    std::error_code ec;
    fs::create_directories(dir, ec);
    if (ec) {
        p.error = "cannot create " + dir.string() + ": " + ec.message();
        return p;
    }
    auto write = [&](const std::string& name, const void* data, std::size_t size) {
        std::ofstream f(dir / name, std::ios::binary);
        f.write(static_cast<const char*>(data), static_cast<std::streamsize>(size));
        return f.good();
    };
    const Rgba cross_color{0.16f, 1.0f, 0.16f, 1.0f};
    const auto png = palette_png({cross_color, settings.focus_color, settings.locked_color});
    const std::string cross = make_obj8_variants(CrossSizes::make(palette_uv(kCrossCell)),
                                                 "palette.png", kVariantRef);
    bool ok = write("palette.png", png.data(), png.size()) && write("cross.obj", cross.data(), cross.size());

    const auto tris = control_triangles(*cp);
    p.highlight_files.resize(cp->controls.size());
    for (std::size_t i = 0; i < cp->controls.size() && ok; ++i) {
        if (tris[i].empty()) continue;
        const auto shell = inflate(tris[i], cp->controls[i].bounds.center, 1.1, 0.002);
        const std::string text = make_obj8_variants(
            {{shell, palette_uv(kFocusCell)}, {shell, palette_uv(kLockedCell)}}, "palette.png", kVariantRef);
        const std::string name = std::format("c{}.obj", i);
        ok = write(name, text.data(), text.size());
        p.highlight_files[i] = name;
    }
    if (!ok) p.error = "cannot write overlay files to " + dir.string();
    p.cross_file = "cross.obj";
    p.dir_rel = std::move(dir_rel);
    p.cockpit = std::move(cp);
    p.model = std::move(model);
    p.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    return p;
}

} // namespace

/// Refcon for a status dataref accessor.
struct StatusRef {
    Controller::Impl* impl;
    int which; // 0 ready, 1 focus, 2 locked, 3 lock_remaining
};

struct Controller::Impl {
    Settings settings;
    std::array<StatusRef, 4> status_refcons{};
    XPLMMenuID menu = nullptr;
    int item_toggle = -1, item_mode = -1;
    XPLMCommandRef cmd_toggle = nullptr, cmd_hold = nullptr, cmd_mode = nullptr;
    /// Encoder commands: vrknob/cw, ccw, push (primary) and cw2, ccw2, push2 (secondary).
    struct InputCommand {
        XPLMCommandRef ref = nullptr;
        Channel channel = Channel::Primary;
        bool push = false;
        Input turn = Input::Cw;
    };
    std::vector<InputCommand> input_cmds;
    XPLMDataRef variant_ref = nullptr;
    std::vector<XPLMDataRef> status_refs;
    XPLMWindowID window = nullptr;
    struct InfoLine {
        std::array<float, 3> color;
        std::string text;
    };
    std::vector<InfoLine> info;
    Dataref vr_enabled{"sim/graphics/VR/enabled"};
    XPLMFlightLoopID pre_loop = nullptr, post_loop = nullptr;

    Dataref head_x{"sim/graphics/view/pilots_head_x"}, head_y{"sim/graphics/view/pilots_head_y"},
        head_z{"sim/graphics/view/pilots_head_z"}, head_psi{"sim/graphics/view/pilots_head_psi"},
        head_the{"sim/graphics/view/pilots_head_the"};
    Dataref local_x{"sim/flightmodel/position/local_x"}, local_y{"sim/flightmodel/position/local_y"},
        local_z{"sim/flightmodel/position/local_z"};
    Dataref psi{"sim/flightmodel/position/psi"}, theta{"sim/flightmodel/position/theta"},
        phi{"sim/flightmodel/position/phi"};

    // Generated overlay files: <plugin>/generated/ctl/g<generation>/
    fs::path assets_root;
    std::string assets_root_rel;
    bool assets_ok = false;

    // Aircraft-dependent state
    /// Aircraft change requested by set_model(); applied in the pre-flight-model loop because
    /// instances may only be destroyed there.
    std::optional<std::shared_ptr<const AircraftModel>> pending_model;
    int generation = 0;
    std::future<Prepared> pending;
    std::shared_ptr<const AircraftModel> model;
    std::shared_ptr<const Cockpit> cockpit;
    std::unique_ptr<TargetResolver> resolver;
    std::string dir_rel;
    std::vector<std::string> highlight_files;
    std::vector<XPLMObjectRef> highlight_objs;
    std::string cross_file;
    XPLMObjectRef cross_obj = nullptr;
    std::size_t load_cursor = 0; ///< next object to load (cross first, then highlights)
    bool objects_loaded = false;

    // Runtime state
    bool hold = false;
    GazeResult gaze;
    Ray ray;
    int logged_focus = -1;
    int hl_control = -1;
    LockStateMachine lock{settings};
    int logged_lock = -1;
    /// Part that received a push begin, per channel, so the release goes to the same part.
    struct Pressed {
        int control = -1, part = -1;
    };
    std::array<Pressed, 2> pressed{};
    std::unordered_map<std::string, XPLMCommandRef> command_cache;
    std::vector<std::string> unwritable_logged;
    XPLMInstanceRef hl_inst = nullptr;
    XPLMInstanceRef cross_inst = nullptr;

    // Timing statistics
    double stat_sum_us = 0, stat_max_us = 0;
    int stat_n = 0;
    float stat_t0 = 0;

    explicit Impl(XPLMMenuID m);
    ~Impl();

    [[nodiscard]] bool targeting() const {
        return settings.enabled && resolver &&
               (settings.mode == TargetingMode::Always || hold);
    }
    void apply_model(std::shared_ptr<const AircraftModel> model);
    void clear_aircraft();
    void destroy_instances();
    void finish_prepare();
    void load_some_objects();
    void sync_instances();
    void update();
    void set_focus_logged(const Vec3& head, double hpsi, double hthe);
    void update_menu();
    void create_window();
    void place_window(bool vr);
    void update_info(float now);
    [[nodiscard]] std::string part_text(const Control& c, int part) const;
    static void draw_window_cb(XPLMWindowID id, void* refcon);
    static int status_int(void* refcon);   // refcon: StatusRef
    static float status_float(void* refcon);
    void handle_input(Channel channel, Input in);
    void execute(const std::vector<Action>& actions);
    void release_pressed();
    void log_lock_change(const char* why);
    [[nodiscard]] const Manipulator& manipulator(const ControlPart& p) const {
        return model->objects[static_cast<std::size_t>(p.object)].obj.manips[static_cast<std::size_t>(p.manip)];
    }

    static int command_cb(XPLMCommandRef cmd, XPLMCommandPhase phase, void* refcon);
    static float pre_cb(float, float, int, void* refcon);
    static float post_cb(float, float, int, void* refcon);
};

Controller::Impl::Impl(XPLMMenuID m) : menu(m) {
    // Custom datarefs used by objects must exist before the objects are loaded.
    variant_ref = XPLMRegisterDataAccessor(kVariantRef, xplmType_Float, 0, nullptr, nullptr,
                                           variant_read, nullptr, nullptr, nullptr, nullptr,
                                           nullptr, nullptr, nullptr, nullptr, nullptr, nullptr,
                                           nullptr);
    for (int i = 0; i < 4; ++i) {
        static constexpr const char* names[] = {"vrknob/status/ready", "vrknob/status/focus",
                                                "vrknob/status/locked", "vrknob/status/lock_remaining"};
        status_refcons[static_cast<std::size_t>(i)] = {this, i};
        void* rc = &status_refcons[static_cast<std::size_t>(i)];
        status_refs.push_back(i < 3 ? XPLMRegisterDataAccessor(names[i], xplmType_Int, 0, status_int, nullptr,
                                                               nullptr, nullptr, nullptr, nullptr, nullptr,
                                                               nullptr, nullptr, nullptr, nullptr, nullptr, rc, nullptr)
                                    : XPLMRegisterDataAccessor(names[i], xplmType_Float, 0, nullptr, nullptr,
                                                               status_float, nullptr, nullptr, nullptr, nullptr,
                                                               nullptr, nullptr, nullptr, nullptr, nullptr, rc, nullptr));
    }
    for (Dataref* d : {&head_x, &head_y, &head_z, &head_psi, &head_the, &local_x, &local_y,
                       &local_z, &psi, &theta, &phi, &vr_enabled})
        if (!d->find()) log("dataref {} not found", d->name());

    cmd_toggle = XPLMCreateCommand("vrknob/toggle", "VRKnob: gaze targeting on/off");
    cmd_hold = XPLMCreateCommand("vrknob/hold", "VRKnob: hold to target (push-to-lock mode)");
    cmd_mode = XPLMCreateCommand("vrknob/mode_toggle",
                                 "VRKnob: switch targeting mode (always on / push-to-lock)");
    for (auto* c : {cmd_toggle, cmd_hold, cmd_mode}) XPLMRegisterCommandHandler(c, command_cb, 1, this);
    struct Def {
        const char* name;
        const char* desc;
        Channel channel;
        bool push;
        Input turn;
    };
    for (const Def& d : {Def{"vrknob/cw", "VRKnob: turn the looked-at control clockwise", Channel::Primary, false, Input::Cw},
                         Def{"vrknob/ccw", "VRKnob: turn the looked-at control counter-clockwise", Channel::Primary, false, Input::Ccw},
                         Def{"vrknob/push", "VRKnob: push the looked-at control", Channel::Primary, true, Input::Cw},
                         Def{"vrknob/cw2", "VRKnob: turn the secondary (inner) knob clockwise", Channel::Secondary, false, Input::Cw},
                         Def{"vrknob/ccw2", "VRKnob: turn the secondary (inner) knob counter-clockwise", Channel::Secondary, false, Input::Ccw},
                         Def{"vrknob/push2", "VRKnob: secondary push", Channel::Secondary, true, Input::Cw}}) {
        InputCommand ic{XPLMCreateCommand(d.name, d.desc), d.channel, d.push, d.turn};
        XPLMRegisterCommandHandler(ic.ref, command_cb, 1, this);
        input_cmds.push_back(ic);
    }
    if (menu) {
        item_toggle = XPLMAppendMenuItemWithCommand(menu, "Gaze targeting on", cmd_toggle);
        item_mode = XPLMAppendMenuItemWithCommand(menu, "Push-to-lock mode", cmd_mode);
        update_menu();
    }

    // Overlay folder, cleared once per session.
    char xpl[1024] = {};
    XPLMGetPluginInfo(XPLMGetMyID(), nullptr, xpl, nullptr, nullptr);
    char sys[1024] = {};
    XPLMGetSystemPath(sys);
    assets_root = fs::path(normalize_separators(xpl)).parent_path().parent_path() / "generated" / "ctl";
    std::error_code ec;
    fs::remove_all(assets_root, ec);
    fs::create_directories(assets_root, ec);
    assets_root_rel = normalize_separators(
        fs::relative(assets_root, fs::path(normalize_separators(sys)), ec).generic_string());
    assets_ok = !ec && !assets_root_rel.empty() && !assets_root_rel.starts_with("..");
    if (!assets_ok)
        log("overlay folder {} is not usable (inside the X-Plane folder {}?)", assets_root.string(), sys);

    XPLMCreateFlightLoop_t params{};
    params.structSize = sizeof(params);
    params.refcon = this;
    // Instances must be created/destroyed before the flight model; positions are set after it.
    params.phase = xplm_FlightLoop_Phase_BeforeFlightModel;
    params.callbackFunc = pre_cb;
    pre_loop = XPLMCreateFlightLoop(&params);
    params.phase = xplm_FlightLoop_Phase_AfterFlightModel;
    params.callbackFunc = post_cb;
    post_loop = XPLMCreateFlightLoop(&params);
    XPLMScheduleFlightLoop(pre_loop, -1.0f, 1);
    XPLMScheduleFlightLoop(post_loop, -1.0f, 1);
    create_window();
}

Controller::Impl::~Impl() {
    if (pending.valid()) pending.wait();
    clear_aircraft();
    for (auto* c : {cmd_toggle, cmd_hold, cmd_mode}) XPLMUnregisterCommandHandler(c, command_cb, 1, this);
    for (const auto& ic : input_cmds) XPLMUnregisterCommandHandler(ic.ref, command_cb, 1, this);
    if (pre_loop) XPLMDestroyFlightLoop(pre_loop);
    if (post_loop) XPLMDestroyFlightLoop(post_loop);
    if (variant_ref) XPLMUnregisterDataAccessor(variant_ref);
    for (auto* r : status_refs)
        if (r) XPLMUnregisterDataAccessor(r);
    if (window) XPLMDestroyWindow(window);
}

void Controller::Impl::update_menu() {
    if (!menu) return;
    XPLMCheckMenuItem(menu, item_toggle, settings.enabled ? xplm_Menu_Checked : xplm_Menu_Unchecked);
    XPLMCheckMenuItem(menu, item_mode,
                      settings.mode == TargetingMode::PushToLock ? xplm_Menu_Checked : xplm_Menu_Unchecked);
}

void Controller::Impl::destroy_instances() {
    if (hl_inst) XPLMDestroyInstance(hl_inst);
    if (cross_inst) XPLMDestroyInstance(cross_inst);
    hl_inst = cross_inst = nullptr;
    hl_control = -1;
}

void Controller::Impl::clear_aircraft() {
    release_pressed();
    lock.unlock();
    logged_lock = -1;
    destroy_instances();
    for (auto& o : highlight_objs)
        if (o) XPLMUnloadObject(o);
    highlight_objs.clear();
    if (cross_obj) XPLMUnloadObject(cross_obj);
    cross_obj = nullptr;
    resolver.reset();
    cockpit.reset();
    model.reset();
    highlight_files.clear();
    load_cursor = 0;
    objects_loaded = false;
    gaze = {};
    logged_focus = -1;
}

void Controller::Impl::apply_model(std::shared_ptr<const AircraftModel> new_model) {
    clear_aircraft();
    ++generation; // a still-running build for an older aircraft is discarded when it finishes
    if (!new_model || !assets_ok) return;

    // Sample hide/ANIM datarefs here (main thread) so the build can run on a worker.
    std::map<std::string, double> values;
    for (const auto& d : referenced_datarefs(*new_model)) values[d.to_string()] = read_dataref(d);
    const std::string sub = std::format("g{}", generation);
    if (pending.valid()) pending.wait();
    pending = std::async(std::launch::async, prepare, generation, std::move(new_model), std::move(values),
                         settings, assets_root / sub, assets_root_rel + "/" + sub);
}

void Controller::Impl::finish_prepare() {
    if (!pending.valid() ||
        pending.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
        return;
    Prepared p = pending.get();
    if (p.generation != generation) return; // aircraft changed meanwhile
    if (!p.error.empty()) log("overlay: {}", p.error);
    for (const auto& w : p.cockpit->warnings) log("cockpit: {}", w);
    log("cockpit built in {:.0f} ms: {} controls, {} hotspot / {} scene triangles", p.ms,
        p.cockpit->controls.size(), p.cockpit->hotspots.size(), p.cockpit->scene.size());
    cockpit = p.cockpit;
    model = p.model;
    resolver = std::make_unique<TargetResolver>(*cockpit, settings);
    dir_rel = p.dir_rel;
    highlight_files = std::move(p.highlight_files);
    highlight_objs.assign(highlight_files.size(), nullptr);
    cross_file = p.error.empty() ? p.cross_file : std::string{};
    load_cursor = 0;
    objects_loaded = !p.error.empty(); // nothing to load after a write error
}

void Controller::Impl::load_some_objects() {
    // Synchronous loads of tiny objects, spread over frames (no async callbacks that could
    // outlive the plugin).
    if (objects_loaded || !cockpit) return;
    const std::size_t total = highlight_files.size() + 1;
    for (int n = 0; n < kObjectsLoadedPerFrame && load_cursor < total; ++n, ++load_cursor) {
        if (load_cursor == 0) {
            cross_obj = XPLMLoadObject((dir_rel + "/" + cross_file).c_str());
            if (!cross_obj) log("overlay: cannot load {}/{}", dir_rel, cross_file);
            continue;
        }
        const std::size_t i = load_cursor - 1;
        if (highlight_files[i].empty()) continue;
        highlight_objs[i] = XPLMLoadObject((dir_rel + "/" + highlight_files[i]).c_str());
    }
    if (load_cursor >= total) {
        objects_loaded = true;
        const auto n = std::count_if(highlight_objs.begin(), highlight_objs.end(),
                                     [](XPLMObjectRef o) { return o != nullptr; });
        log("overlay objects loaded: cross {}, {} of {} highlights", cross_obj ? "ok" : "FAILED", n,
            highlight_objs.size());
    }
}

void Controller::Impl::sync_instances() {
    static const char* datarefs[] = {kVariantRef, nullptr};
    const bool active = targeting();

    const bool want_cross = active && settings.cross && cross_obj;
    if (want_cross && !cross_inst) cross_inst = XPLMCreateInstance(cross_obj, datarefs);
    if (!want_cross && cross_inst) {
        XPLMDestroyInstance(cross_inst);
        cross_inst = nullptr;
    }

    // The locked control is shown (stronger colour) even when targeting is not running, e.g.
    // after releasing vrknob/hold; otherwise the gaze focus.
    const int shown = lock.locked() ? lock.control() : (active ? gaze.control : -1);
    int want_hl = -1;
    if (settings.highlight && shown >= 0 && static_cast<std::size_t>(shown) < highlight_objs.size() &&
        highlight_objs[static_cast<std::size_t>(shown)])
        want_hl = shown;
    if (want_hl != hl_control) {
        if (hl_inst) XPLMDestroyInstance(hl_inst);
        hl_inst = want_hl >= 0
                      ? XPLMCreateInstance(highlight_objs[static_cast<std::size_t>(want_hl)], datarefs)
                      : nullptr;
        hl_control = want_hl;
    }
}

void Controller::Impl::set_focus_logged(const Vec3& head, double hpsi, double hthe) {
    if (gaze.control == logged_focus) return;
    logged_focus = gaze.control;
    if (gaze.control < 0) {
        log("FOCUS none");
        return;
    }
    const Control& c = cockpit->controls[static_cast<std::size_t>(gaze.control)];
    log("FOCUS #{} \"{}\" {} part={} angle={:.2f} dist={:.3f} head={:.4f} {:.4f} {:.4f} {:.2f} {:.2f}",
        gaze.control, c.label, gaze.direct ? "direct" : "cone", gaze.part, gaze.angle_deg,
        gaze.hit ? gaze.hit_distance : 0.0, head.x, head.y, head.z, hpsi, hthe);
}

void Controller::Impl::update() {
    const float now = XPLMGetElapsedTime();
    if (lock.tick(now)) log_lock_change(settings.enabled ? "timeout" : "targeting off");
    struct InfoOnExit {
        Impl* self;
        float now;
        ~InfoOnExit() { self->update_info(now); }
    } info_on_exit{this, now};

    if (targeting()) {
        const Vec3 head{head_x.get(), head_y.get(), head_z.get()};
        const double hpsi = head_psi.get(), hthe = head_the.get();
        ray = gaze_ray(head, hpsi, hthe, cockpit->cg_offset);

        const auto t0 = std::chrono::steady_clock::now();
        gaze = resolver->resolve(ray);
        const double us =
            std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
        stat_sum_us += us;
        stat_max_us = std::max(stat_max_us, us);
        ++stat_n;
        if (now - stat_t0 >= kStatsInterval) {
            if (stat_n > 0)
                log("GAZE {} samples, resolve avg {:.0f} us, max {:.0f} us", stat_n,
                    stat_sum_us / stat_n, stat_max_us);
            stat_sum_us = stat_max_us = 0;
            stat_n = 0;
            stat_t0 = now;
        }
        set_focus_logged(head, hpsi, hthe);
    } else if (gaze.control >= 0 || logged_focus >= 0) {
        gaze = {};
        if (resolver) resolver->reset();
        set_focus_logged({}, 0, 0);
    }
    if (!cockpit || (!hl_inst && !cross_inst)) return;

    // Position overlays: OBJ frame -> aircraft (CG) frame -> local world frame.
    const AircraftPose ap{{local_x.get(), local_y.get(), local_z.get()}, psi.get(), theta.get(), phi.get()};
    const Mat4 a2w = aircraft_to_world(ap);
    auto place = [](XPLMInstanceRef inst, const Vec3& p, double pitch, double heading, double roll,
                    float variant) {
        XPLMDrawInfo_t di{};
        di.structSize = sizeof(di);
        di.x = static_cast<float>(p.x);
        di.y = static_cast<float>(p.y);
        di.z = static_cast<float>(p.z);
        di.pitch = static_cast<float>(pitch);
        di.heading = static_cast<float>(heading);
        di.roll = static_cast<float>(roll);
        XPLMInstanceSetPosition(inst, &di, &variant);
    };
    if (hl_inst)
        place(hl_inst, a2w.transform_point(-cockpit->cg_offset), ap.theta, ap.psi, ap.phi,
              lock.locked() && hl_control == lock.control() ? kLockedVariant : kFocusVariant);
    if (cross_inst && targeting()) {
        double d = gaze.hit ? gaze.hit_distance - settings.cross_surface_offset_m
                            : settings.cross_default_distance_m;
        d = std::max(d, 0.05);
        const Vec3 p_obj = ray.origin + ray.dir * d;
        XPLMCameraPosition_t cam{};
        XPLMReadCameraPosition(&cam);
        place(cross_inst, a2w.transform_point(p_obj - cockpit->cg_offset), cam.pitch, cam.heading,
              cam.roll, static_cast<float>(CrossSizes::variant(d)));
    }
}

void Controller::Impl::log_lock_change(const char* why) {
    if (lock.control() == logged_lock) return;
    logged_lock = lock.control();
    if (logged_lock < 0) log("UNLOCK ({})", why);
    else
        log("LOCK #{} \"{}\" ({})", logged_lock,
            cockpit ? cockpit->controls[static_cast<std::size_t>(logged_lock)].label : std::string{}, why);
}

void Controller::Impl::execute(const std::vector<Action>& actions) {
    for (const auto& a : actions) {
        if (a.kind == Action::Kind::SetValue) {
            if (!write_dataref(a.dataref, a.value)) {
                const std::string name = a.dataref.to_string();
                if (std::find(unwritable_logged.begin(), unwritable_logged.end(), name) == unwritable_logged.end()) {
                    unwritable_logged.push_back(name);
                    log("cannot write dataref {} (missing or read-only)", name);
                }
            }
            continue;
        }
        auto it = command_cache.find(a.command);
        if (it == command_cache.end()) it = command_cache.emplace(a.command, XPLMFindCommand(a.command.c_str())).first;
        if (!it->second) {
            log("command {} not found", a.command);
            continue;
        }
        switch (a.kind) {
        case Action::Kind::CommandOnce: XPLMCommandOnce(it->second); break;
        case Action::Kind::CommandBegin: XPLMCommandBegin(it->second); break;
        case Action::Kind::CommandEnd: XPLMCommandEnd(it->second); break;
        default: break;
        }
    }
}

void Controller::Impl::handle_input(Channel channel, Input in) {
    if (!cockpit || !model) return;
    const float now = XPLMGetElapsedTime();
    const char* ch = channel == Channel::Primary ? "" : "2";
    Pressed& pr = pressed[channel == Channel::Primary ? 0 : 1];

    if (in == Input::PushEnd) { // release goes to whatever the push began on
        if (pr.control < 0) return;
        const auto& part = cockpit->controls[static_cast<std::size_t>(pr.control)].parts[static_cast<std::size_t>(pr.part)];
        const auto acts = plan_actions(manipulator(part), in, read_dataref);
        execute(acts);
        if (!acts.empty()) log("ACT release{} #{} -> {}", ch, pr.control, describe(acts));
        lock.push_held(now, false);
        pr = {};
        return;
    }

    const int c = lock.input(now, gaze.control, gaze.part, hold);
    log_lock_change("input");
    if (c < 0) {
        log("INPUT {}{} ignored: {}", to_string(in), ch,
            !settings.enabled ? "targeting off"
            : settings.mode == TargetingMode::PushToLock ? "no lock (hold vrknob/hold to target)"
                                                         : "nothing in focus");
        return;
    }
    const Control& ctl = cockpit->controls[static_cast<std::size_t>(c)];
    const int p = select_part(ctl, channel, in, settings.concentric_primary, lock.gazed_part());
    if (p < 0) {
        log("INPUT {}{} on #{} \"{}\": no {} part", to_string(in), ch, c, ctl.label,
            channel == Channel::Primary ? "primary" : "secondary");
        return;
    }
    const auto& part = ctl.parts[static_cast<std::size_t>(p)];
    const auto acts = plan_actions(manipulator(part), in, read_dataref);
    execute(acts);
    log("ACT {}{} #{} \"{}\" part {} ({}) -> {}", to_string(in), ch, c, ctl.label, p,
        std::string(vrknob::to_string(part.type)), describe(acts));
    if (in == Input::PushBegin) {
        pr = {c, p};
        lock.push_held(now, true);
    }
}

void Controller::Impl::release_pressed() {
    for (auto& pr : pressed) {
        if (pr.control >= 0 && cockpit && model) {
            const auto& part = cockpit->controls[static_cast<std::size_t>(pr.control)].parts[static_cast<std::size_t>(pr.part)];
            execute(plan_actions(manipulator(part), Input::PushEnd, read_dataref));
        }
        pr = {};
    }
}

void Controller::Impl::create_window() {
    int l = 0, t = 0, r = 0, b = 0;
    XPLMGetScreenBoundsGlobal(&l, &t, &r, &b);
    XPLMCreateWindow_t p{};
    p.structSize = sizeof(p);
    p.visible = 0;
    p.drawWindowFunc = draw_window_cb;
    p.handleMouseClickFunc = [](XPLMWindowID, int, int, XPLMMouseStatus, void*) { return 0; };
    p.handleRightClickFunc = [](XPLMWindowID, int, int, XPLMMouseStatus, void*) { return 0; };
    p.handleKeyFunc = [](XPLMWindowID, char, XPLMKeyFlags, char, void*, int) {};
    p.handleCursorFunc = [](XPLMWindowID, int, int, void*) -> XPLMCursorStatus { return xplm_CursorDefault; };
    p.handleMouseWheelFunc = [](XPLMWindowID, int, int, int, int, void*) { return 0; };
    p.refcon = this;
    p.layer = xplm_WindowLayerFloatingWindows;
    p.decorateAsFloatingWindow = xplm_WindowDecorationRoundRectangle;
    p.left = l + 50;
    p.top = t - 150;
    p.right = p.left + kInfoWidth;
    p.bottom = p.top - kInfoHeight;
    window = XPLMCreateWindowEx(&p);
    XPLMSetWindowTitle(window, "VRKnob");
    place_window(vr_enabled.geti() != 0);
}

void Controller::Impl::place_window(bool vr) {
    if (!window) return;
    if (vr) {
        XPLMSetWindowPositioningMode(window, xplm_WindowVR, -1);
        XPLMSetWindowGeometryVR(window, kInfoWidth, kInfoHeight);
    } else {
        XPLMSetWindowPositioningMode(window, xplm_WindowPositionFree, -1);
    }
}

std::string Controller::Impl::part_text(const Control& c, int part) const {
    if (part < 0) return "-";
    const auto& p = c.parts[static_cast<std::size_t>(part)];
    const Manipulator& m = manipulator(p);
    if (!m.datarefs.empty() && !m.datarefs[0].empty())
        return std::format("{} = {:.4g}", m.datarefs[0].to_string(), read_dataref(m.datarefs[0]));
    std::string s;
    for (const auto& cmd : m.commands) s += (s.empty() ? "" : " | ") + cmd;
    return s.empty() ? std::string(vrknob::to_string(p.type)) : s;
}

void Controller::Impl::update_info(float now) {
    const int shown = lock.locked() ? lock.control() : gaze.control;
    const bool visible = settings.info_window && cockpit && model && shown >= 0;
    if (window && XPLMGetWindowIsVisible(window) != (visible ? 1 : 0)) XPLMSetWindowIsVisible(window, visible);
    info.clear();
    if (!visible) return;
    const Control& c = cockpit->controls[static_cast<std::size_t>(shown)];
    const std::array<float, 3> white{1, 1, 1}, blue{0.55f, 0.8f, 1.0f}, grey{0.7f, 0.7f, 0.7f};
    if (lock.locked())
        info.push_back({blue, std::format("LOCKED  {:.1f} s", lock.remaining(now))});
    else
        info.push_back({grey, settings.mode == TargetingMode::PushToLock ? "target (release hold to lock)"
                                                                         : "focus (turn or push to lock)"});
    std::string label = c.label;
    if (label.size() > 60) label = label.substr(0, 57) + "...";
    info.push_back({white, label});
    const int gp = lock.locked() ? lock.gazed_part() : gaze.part;
    auto line = [&](const char* name, Channel ch, Input in) {
        const int p = select_part(c, ch, in, settings.concentric_primary, gp);
        if (p >= 0) info.push_back({grey, std::format("{}: {}", name, part_text(c, p))});
    };
    line("turn ", Channel::Primary, Input::Cw);
    line("turn2", Channel::Secondary, Input::Cw);
    line("push ", Channel::Primary, Input::PushBegin);
}

void Controller::Impl::draw_window_cb(XPLMWindowID id, void* refcon) {
    auto* self = static_cast<Impl*>(refcon);
    XPLMSetGraphicsState(0, 0, 0, 0, 1, 1, 0);
    int l = 0, t = 0, r = 0, b = 0;
    XPLMGetWindowGeometry(id, &l, &t, &r, &b);
    int y = t - 20;
    for (auto& line : self->info) {
        XPLMDrawString(line.color.data(), l + 10, y, const_cast<char*>(line.text.c_str()), nullptr,
                       xplmFont_Proportional);
        y -= 18;
    }
}

int Controller::Impl::status_int(void* refcon) {
    const auto* s = static_cast<const StatusRef*>(refcon);
    const Impl& self = *s->impl;
    switch (s->which) {
    case 0: return self.cockpit && self.objects_loaded ? 1 : 0;
    case 1: return self.gaze.control;
    case 2: return self.lock.locked() ? 1 : 0;
    default: return 0;
    }
}

float Controller::Impl::status_float(void* refcon) {
    const auto* s = static_cast<const StatusRef*>(refcon);
    return static_cast<float>(s->impl->lock.remaining(XPLMGetElapsedTime()));
}

int Controller::Impl::command_cb(XPLMCommandRef cmd, XPLMCommandPhase phase, void* refcon) {
    auto* self = static_cast<Impl*>(refcon);
    for (const auto& ic : self->input_cmds) {
        if (ic.ref != cmd) continue;
        if (ic.push) {
            if (phase == xplm_CommandBegin) self->handle_input(ic.channel, Input::PushBegin);
            if (phase == xplm_CommandEnd) self->handle_input(ic.channel, Input::PushEnd);
        } else if (phase == xplm_CommandBegin) {
            self->handle_input(ic.channel, ic.turn);
        }
        return 0; // handled; nothing else needs our commands
    }
    if (cmd == self->cmd_hold) {
        if (phase == xplm_CommandBegin) {
            self->hold = true;
            if (self->settings.mode == TargetingMode::PushToLock) {
                self->lock.hold_pressed();
                self->log_lock_change("hold pressed");
            }
        }
        if (phase == xplm_CommandEnd) {
            self->hold = false;
            if (self->settings.mode == TargetingMode::PushToLock && self->settings.enabled) {
                if (!self->lock.hold_released(XPLMGetElapsedTime(), self->gaze.control, self->gaze.part))
                    log("HOLD released: nothing in focus");
                self->log_lock_change("hold released");
            }
        }
        return 1;
    }
    if (phase != xplm_CommandBegin) return 1;
    if (cmd == self->cmd_toggle) {
        self->settings.enabled = !self->settings.enabled;
        log("gaze targeting {}", self->settings.enabled ? "on" : "off");
        if (!self->settings.enabled) {
            self->release_pressed();
            self->lock.unlock();
            self->log_lock_change("targeting off");
        }
    } else if (cmd == self->cmd_mode) {
        self->settings.mode = self->settings.mode == TargetingMode::Always ? TargetingMode::PushToLock
                                                                           : TargetingMode::Always;
        self->lock.unlock();
        self->log_lock_change("mode change");
        log("targeting mode: {}",
            self->settings.mode == TargetingMode::Always ? "always on" : "push-to-lock (hold vrknob/hold)");
    }
    self->update_menu();
    return 1;
}

float Controller::Impl::pre_cb(float, float, int, void* refcon) {
    auto* self = static_cast<Impl*>(refcon);
    if (self->pending_model) {
        self->apply_model(std::move(*self->pending_model));
        self->pending_model.reset();
    }
    self->finish_prepare();
    self->load_some_objects();
    self->sync_instances();
    return -1.0f;
}

float Controller::Impl::post_cb(float, float, int, void* refcon) {
    static_cast<Impl*>(refcon)->update();
    return -1.0f;
}

// ---------------------------------------------------------------------------------------------

Controller::Controller(XPLMMenuID menu) : impl_(std::make_unique<Impl>(menu)) {}
Controller::~Controller() = default;
void Controller::on_vr_changed(bool entering) { impl_->place_window(entering); }

void Controller::set_model(std::shared_ptr<const AircraftModel> model) {
    impl_->pending_model = std::move(model);
}

} // namespace vrknob::xp
