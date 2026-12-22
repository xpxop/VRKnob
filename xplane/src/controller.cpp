// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop

#include "controller.h"

#include "dataref.h"
#include "log.h"
#include "settings_window.h"
#include "editor_window.h"
#include "list_window.h"
#include "source.h"
#include "xr_hands.h"
#include "vrknob/control_editor.h"
#include "vrknob/actuator.h"
#include "vrknob/cockpit.h"
#include "vrknob/axis.h"
#include "vrknob/encoder.h"
#include "vrknob/eye_gaze.h"
#include "vrknob/frames.h"
#include "vrknob/lock.h"
#include "vrknob/highlight.h"
#include "vrknob/obj_writer.h"
#include "vrknob/paths.h"
#include "vrknob/profile.h"
#include "vrknob/resolver.h"
#include "vrknob/settings.h"
#include "vrknob/settings_io.h"
#include "vrknob/snapshot.h"
#include "vrknob/xr_mapping.h"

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
#include <cstring>
#include <cmath>
#include <filesystem>
#include <format>
#include <fstream>
#include <future>
#include <map>
#include <optional>
#include <unordered_map>
#include <utility>
#include <string>
#include <vector>

namespace vrknob::xp {

namespace {

namespace fs = std::filesystem;

/// Instance dataref selecting the variant of an overlay object (cross size, highlight colour).
constexpr const char* kVariantRef = "vrknob/overlay/variant";
/// Float-array dataref named by the highlight lights (halo, light dot, dotted shell, flashlight). X-Plane fills the
/// array with the light's parameters from the OBJ before it reads it; VRKnob leaves them unchanged.
constexpr const char* kLightRef = "vrknob/overlay/light";
// Palette cells: gaze cross, left and right controller (cross + laser), then the focus/locked
// colours of each highlight look (slot_cell).
constexpr std::size_t kCrossCell = 0, kLeftCell = 3, kRightCell = 4;
constexpr std::size_t slot_cell(std::size_t slot, bool locked) {
    return (slot == 0 ? 1 : 3 + 2 * slot) + (locked ? 1 : 0); // 1,2 | 5,6 | 7,8
}
constexpr float kFocusVariant = 0.0f, kLockedVariant = 1.0f;          // highlight colours
constexpr int kObjectsLoadedPerFrame = 12;
constexpr float kStatsInterval = 30.0f;
constexpr int kInfoWidth = 460, kInfoHeight = 190; // state, editing, label, 2 turn + 4 button lines

float variant_read(void*) { return 0.0f; }
int light_read(void*, float* values, int offset, int max) {
    if (!values) return 9;
    return std::clamp(9 - offset, 0, max); // the OBJ's values, unchanged
}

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

/// Look of the ring that shows the edited control's response area: thin, dashed, exactly that size.
HighlightLook area_look() {
    HighlightLook look;
    look.style = HighlightStyle::Dashed;
    look.ring_gap = look.ring_gap_min_mm = 0;
    look.ring_width_mm = 1.0;
    look.ring_locked_width = 1.0;
    return look;
}

/// Everything the worker thread produces for one aircraft load.
struct Prepared {
    int generation = 0;
    std::shared_ptr<const AircraftModel> model;
    std::shared_ptr<Cockpit> cockpit;
    fs::path dir;                         ///< the overlay folder (generated/ctl/g<generation>)
    std::string dir_rel;                  ///< relative to the X-Plane folder
    /// One per distinct highlight look of the three sources (gaze, left, right).
    struct Slot {
        HighlightLook look;
        std::string facing_file; ///< facing styles: one shared object
        std::string facing_locked_file; ///< dither: the locked colour's object ("" = facing_file)
        std::string flash_file;         ///< the flashlight ("" = off)
        std::vector<std::array<std::string, 2>> control_files; ///< mesh / shell: per control: focus, locked ("" = same)
    };
    std::vector<Slot> slots;
    std::array<int, 3> slot_of{}; ///< per source: index into slots
    std::array<std::string, 3> cross_files; ///< per source (gaze, left, right)
    std::array<std::string, 3> laser_files; ///< per source ("" for the gaze)
    std::string area_file; ///< dashed ring: the edited control's response area
    std::string error;
    std::vector<std::string> profile_messages; ///< profile file status + parse warnings
    std::string profile_name;                  ///< loaded profile file ("" = none)
    double ms = 0;
    bool overlays_only = false; ///< prepare_overlays(): the cockpit stays, only the overlays change
};

/// Writes the overlay objects (cross, laser, highlights of every look) into `dir` and records them
/// in `p`. Worker thread: core code and file I/O only.
/// `old_dirs`: overlay folders whose objects are unloaded; deleted first (here, so the main thread
/// doesn't wait for it).
void write_overlays(Prepared& p, const Cockpit& cockpit, const AircraftModel& model, const Settings& settings,
                    const fs::path& dir, const std::vector<fs::path>& old_dirs) {
    std::error_code ec;
    for (const fs::path& old : old_dirs) fs::remove_all(old, ec); // best effort
    ec.clear();
    p.dir = dir;
    fs::create_directories(dir, ec);
    if (ec) {
        p.error = "cannot create " + dir.string() + ": " + ec.message();
        return;
    }
    auto write = [&](const std::string& name, const void* data, std::size_t size) {
        std::ofstream f(dir / name, std::ios::binary);
        f.write(static_cast<const char*>(data), static_cast<std::streamsize>(size));
        return f.good();
    };
    // Highlight looks: sources with the same look share their objects.
    for (int i = 0; i < 3; ++i) {
        const HighlightLook& look = source_look(settings, i);
        auto it = std::find_if(p.slots.begin(), p.slots.end(), [&](const auto& sl) { return sl.look == look; });
        if (it == p.slots.end()) {
            p.slots.push_back(Prepared::Slot{look, {}, {}, {}, {}});
            it = p.slots.end() - 1;
        }
        p.slot_of[static_cast<std::size_t>(i)] = static_cast<int>(it - p.slots.begin());
    }
    std::vector<Rgba> colors(9, Rgba{0, 0, 0, 1});
    colors[kCrossCell] = settings.cross_color;
    colors[kLeftCell] = settings.xr_left_color;
    colors[kRightCell] = settings.xr_right_color;
    for (std::size_t k = 0; k < p.slots.size(); ++k) {
        colors[slot_cell(k, false)] = p.slots[k].look.focus_color;
        colors[slot_cell(k, true)] = p.slots[k].look.locked_color;
    }
    const auto png = palette_png(colors);
    std::vector<Rgba> opaque = colors;
    for (Rgba& c : opaque) c.a = 1;
    const auto lit_png = palette_png(opaque), halo = halo_png(), glass_tex = glass_png();
    bool ok = write("palette.png", png.data(), png.size()) && write("palette_lit.png", lit_png.data(), lit_png.size()) &&
              write("halo.png", halo.data(), halo.size()) && write("glass.png", glass_tex.data(), glass_tex.size());
    static constexpr std::array<std::size_t, 3> cells{kCrossCell, kLeftCell, kRightCell};
    static constexpr std::array<const char*, 3> names{"", "_left", "_right"};
    for (std::size_t i = 0; i < 3 && ok; ++i) {
        const std::string cross = make_obj8_variants(CrossSizes::make(palette_uv(cells[i])), "palette.png", kVariantRef);
        p.cross_files[i] = std::format("cross{}.obj", names[i]);
        ok = write(p.cross_files[i], cross.data(), cross.size());
        if (i == 0 || !ok) continue;
        const std::string laser = make_obj8_variants(LaserSizes::make(palette_uv(cells[i])), "palette.png", kVariantRef);
        p.laser_files[i] = std::format("laser{}.obj", names[i]);
        ok = write(p.laser_files[i], laser.data(), laser.size());
    }

    if (ok) { // variants: focus = the gaze's area, locked = the hands' area
        const std::string area = make_facing_object(area_look(), palette_uv(kCrossCell), palette_uv(kRightCell), {},
                                                    kVariantRef, kLightRef);
        p.area_file = "area.obj";
        ok = write(p.area_file, area.data(), area.size());
    }

    // Highlights. Facing styles: one shared object per look, placed every frame. Shell and mesh copy
    // each part's animation chain, so X-Plane moves/hides them with the original.
    const std::string glass = settings.highlight_blend == HighlightBlend::Glass ? kGlassHeader : "";
    for (std::size_t k = 0; k < p.slots.size() && ok; ++k) {
        auto& sl = p.slots[k];
        const UV focus = palette_uv(slot_cell(k, false)), locked = palette_uv(slot_cell(k, true));
        if (sl.look.flashlight) {
            const std::string text = make_flashlight_object(sl.look, "palette.png", kVariantRef, kLightRef);
            sl.flash_file = std::format("look{}_flash.obj", k);
            ok = write(sl.flash_file, text.data(), text.size());
        }
        if (is_facing(sl.look.style)) {
            FacingFiles files;
            if (sl.look.style == HighlightStyle::Dither) { // the colour is in the texture: one object per colour
                files.dither = std::format("look{}_dither_focus.png", k);
                const auto fp = dither_png(sl.look.focus_color), lp = dither_png(sl.look.locked_color);
                const std::string lname = std::format("look{}_dither_locked.png", k);
                ok = write(files.dither, fp.data(), fp.size()) && write(lname, lp.data(), lp.size());
                FacingFiles lfiles = files;
                lfiles.dither = lname;
                const std::string text = make_facing_object(sl.look, focus, locked, lfiles, kVariantRef, kLightRef);
                sl.facing_locked_file = std::format("look{}L.obj", k);
                ok = ok && write(sl.facing_locked_file, text.data(), text.size());
            }
            const std::string text = make_facing_object(sl.look, focus, locked, files, kVariantRef, kLightRef);
            sl.facing_file = std::format("look{}.obj", k);
            ok = ok && write(sl.facing_file, text.data(), text.size());
            continue;
        }
        sl.control_files.resize(cockpit.controls.size());
        if (sl.look.style == HighlightStyle::Mesh) {
            const auto focus_png = mesh_png(sl.look.focus_color), locked_png = mesh_png(sl.look.locked_color);
            const std::string fp = std::format("look{}_mesh_focus.png", k), lp = std::format("look{}_mesh_locked.png", k);
            ok = write(fp, focus_png.data(), focus_png.size()) && write(lp, locked_png.data(), locked_png.size());
            const ObjStyle mesh_f{glass + glow_header(sl.look, fp), "ATTR_no_blend 0.5\n", sl.look.mesh_period_m};
            const ObjStyle mesh_l{glass + glow_header(sl.look, lp), "ATTR_no_blend 0.5\n", sl.look.mesh_period_m};
            for (std::size_t i = 0; i < cockpit.controls.size() && ok; ++i) {
                const auto groups = highlight_groups(cockpit, model, i, 1.1, 0.002);
                if (groups.empty()) continue;
                const std::string f = make_obj8_animated(groups, {UV{}}, fp, "", mesh_f);
                const std::string l = make_obj8_animated(groups, {UV{}}, lp, "", mesh_l);
                const std::string fn = std::format("look{}_c{}.obj", k, i), ln = std::format("look{}_c{}L.obj", k, i);
                ok = write(fn, f.data(), f.size()) && write(ln, l.data(), l.size());
                sl.control_files[i] = {fn, ln};
            }
        } else if (sl.look.style == HighlightStyle::DottedShell) {
            for (std::size_t i = 0; i < cockpit.controls.size() && ok; ++i) {
                const auto groups = highlight_groups(cockpit, model, i, 1.1, 0.002);
                if (groups.empty()) continue;
                const std::string f = make_dotted_shell_object(groups, sl.look, sl.look.focus_color, "glass.png", kLightRef);
                const std::string l = make_dotted_shell_object(groups, sl.look, sl.look.locked_color, "glass.png", kLightRef);
                const std::string fn = std::format("look{}_c{}.obj", k, i), ln = std::format("look{}_c{}L.obj", k, i);
                ok = write(fn, f.data(), f.size()) && write(ln, l.data(), l.size());
                sl.control_files[i] = {fn, ln};
            }
        } else {
            const ObjStyle shell{glass + glow_header(sl.look, "palette_lit.png"), {}, 0};
            for (std::size_t i = 0; i < cockpit.controls.size() && ok; ++i) {
                const auto groups = highlight_groups(cockpit, model, i, 1.1, 0.002);
                if (groups.empty()) continue;
                const std::string text = make_obj8_animated(groups, {focus, locked}, "palette.png", kVariantRef, shell);
                const std::string name = std::format("look{}_c{}.obj", k, i);
                ok = write(name, text.data(), text.size());
                sl.control_files[i] = {name, ""};
            }
        }
    }
    if (!ok) p.error = "cannot write overlay files to " + dir.string();
}

Prepared prepare(int generation, std::shared_ptr<const AircraftModel> model,
                 std::map<std::string, double> values, Settings settings, fs::path dir,
                 std::string dir_rel, fs::path plugin_dir, fs::path template_path,
                 std::vector<fs::path> old_dirs) {
    // Worker thread: pure core code and file I/O only, no XPLM.
    Prepared p;
    p.generation = generation;
    const auto t0 = std::chrono::steady_clock::now();
    const ValueFn value = [&values](const DataRef& d) {
        const auto it = values.find(d.to_string());
        return it == values.end() ? 0.0 : it->second;
    };
    // Per-aircraft profile (optional): own file first, else the shipped community one; files made
    // for another aircraft with the same .acf name are skipped (choose_profile).
    const AircraftIdentity& id = model->acf.identity;
    const ProfileChoice choice = choose_profile(plugin_dir, model->acf_path.stem().string(), id);
    p.profile_messages.push_back(std::format("aircraft: \"{}\" by {} / {}", id.name, id.studio, id.author));
    for (const auto& m : choice.skipped) p.profile_messages.push_back("profile: " + m);
    std::optional<Profile> profile;
    if (choice.load) {
        const std::string name = profile_display_name(choice);
        if (auto text = read_text_file(*choice.load)) {
            profile.emplace();
            std::vector<std::string> warnings;
            if (!parse_profile(*text, *profile, warnings)) profile.reset();
            p.profile_messages.push_back(
                std::format("profile {}: {}", name, profile ? "loaded" : "NOT loaded (invalid JSON)"));
            for (auto& w : warnings) p.profile_messages.push_back("profile: " + w);
            if (profile && !profile->aircraft)
                p.profile_messages.push_back(std::format(
                    "profile {}: no \"aircraft\" yet (older profile); it is added on the next save", name));
        } else {
            p.profile_messages.push_back("profile: cannot read " + choice.load->string());
        }
        p.profile_name = name;
    } else {
        p.profile_messages.push_back(std::format("profile: none (edits will be saved to {})",
                                                 choice.own.filename().string()));
    }
    auto cp = std::make_shared<Cockpit>(build_cockpit(*model, value, settings, profile ? &*profile : nullptr));

    // Template listing every control, refreshed on each load.
    {
        std::error_code tec;
        fs::create_directories(template_path.parent_path(), tec);
        std::ofstream(template_path, std::ios::binary) << profile_template(*cp, *model, model->acf_path.filename().string());
    }

    write_overlays(p, *cp, *model, settings, dir, old_dirs);
    p.dir_rel = std::move(dir_rel);
    p.cockpit = std::move(cp);
    p.model = std::move(model);
    p.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    return p;
}

/// Overlays only (a highlight / colour setting changed): the cockpit, resolvers and locks stay.
/// `cockpit` is the worker's own copy (the main thread re-poses its cockpit every frame).
Prepared prepare_overlays(int generation, std::shared_ptr<const Cockpit> cockpit,
                          std::shared_ptr<const AircraftModel> model, Settings settings, fs::path dir,
                          std::string dir_rel, std::vector<fs::path> old_dirs) {
    Prepared p;
    p.generation = generation;
    p.overlays_only = true;
    const auto t0 = std::chrono::steady_clock::now();
    write_overlays(p, *cockpit, *model, settings, dir, old_dirs);
    p.dir_rel = std::move(dir_rel);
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
    int item_profile = -1; ///< greyed-out line: the loaded profile file
    XPLMCommandRef cmd_toggle = nullptr, cmd_hold = nullptr, cmd_mode = nullptr;
    /// Input commands of the gaze: vrknob/cw, ccw, cw2, ccw2 and the four buttons.
    struct InputCommand {
        XPLMCommandRef ref = nullptr;
        Channel channel = Channel::Primary;
        bool push = false;
        Input turn = Input::Cw;
        int button = -1; ///< 0..3 = push, pull, push_left, push_right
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
        head_the{"sim/graphics/view/pilots_head_the"}, head_phi{"sim/graphics/view/pilots_head_phi"};
    Dataref local_x{"sim/flightmodel/position/local_x"}, local_y{"sim/flightmodel/position/local_y"},
        local_z{"sim/flightmodel/position/local_z"};
    Dataref psi{"sim/flightmodel/position/psi"}, theta{"sim/flightmodel/position/theta"},
        phi{"sim/flightmodel/position/phi"};

    fs::path plugin_dir; ///< <X-Plane>/Resources/plugins/VRKnob
    std::shared_ptr<const AircraftModel> last_model; ///< for vrknob/reload
    XPLMCommandRef cmd_reload = nullptr;
    XPLMCommandRef cmd_snapshot = nullptr;

    // VR controllers through the OpenXR layer (xr_hands.h).
    XrHands hands;
    std::vector<XrHands::Press> hand_presses;
    std::array<bool, 2> grip_was{};       ///< grip held at the last frame (buttons enabled)
    std::array<bool, 2> unlock_pending{}; ///< grip released: unlock when nothing is held any more
    XPLMCommandRef cmd_add = nullptr;
    std::string edit_after_build; ///< label of an added control whose editor opens after the rebuild
    XPLMCommandRef cmd_settings = nullptr; ///< vrknob/settings: settings window
    std::unique_ptr<SettingsWindow> settings_window;
    double save_due = -1;    ///< elapsed time at which to write settings.json (-1 = nothing pending)
    double rebuild_due = -1; ///< elapsed time at which to rebuild the cockpit for new settings
    double overlay_due = -1; ///< elapsed time at which to rebuild only the overlays for new settings
    // Control editor (vrknob/edit): the edited control stays in focus while the window is open.
    XPLMCommandRef cmd_edit = nullptr;
    std::unique_ptr<EditorWindow> editor_window;
    int last_focus = -1;                     ///< last control the gaze found (for the menu item)
    std::vector<ProfileEntry> pending_entries; ///< edited entries waiting to be saved
    XPLMCommandRef cmd_edit_all = nullptr;     ///< vrknob/edit_all: list of all controls
    std::unique_ptr<ListWindow> list_window;
    double profile_save_due = -1;
    bool profile_rebuild = false;
    XPLMCommandRef cmd_trace = nullptr, cmd_mark = nullptr;
    std::array<XPLMCommandRef, 2> cmd_learn{}; ///< vrknob/axis_learn_turn, _turn2 (gaze joystick axes)
    // Joystick axes driving cw/ccw (axis_turn) and cw2/ccw2 (axis_turn2), per source.
    XPLMDataRef axis_values = nullptr; ///< sim/joystick/joystick_axis_values
    int learning = -1;                 ///< axis being learned (cmd_learn index), -1 = none
    std::vector<float> learn_base;
    float learn_until = 0;
    // Encoder trace: raw turn command timing (settings.encoder_trace, vrknob/encoder_trace).
    std::chrono::steady_clock::time_point trace_t0 = std::chrono::steady_clock::now();
    int trace_mark = 0;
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
    std::shared_ptr<Cockpit> cockpit; ///< mutated on the main thread by update_dynamic()
    /// Live inputs of the dynamic parts (aligned with cockpit->dynamic_refs).
    struct DynReader {
        XPLMDataRef ref = nullptr;
        XPLMDataTypeID types = 0;
        int index = -1;
        XPLMCommandRef cmd = nullptr; ///< CMND= reference: value = pressed state
    };
    std::vector<DynReader> dyn_readers;
    std::unique_ptr<double[]> cmd_state; ///< pressed state per reader (stable addresses for refcons)
    std::vector<double> dyn_values;
    // Scene refresh (Cockpit::scene_chains): checked every kSceneCheckS; a rebuild needs the same
    // change in two checks, >= kSceneMinTris triangles and kSceneMinGapS since the last one.
    static constexpr float kSceneCheckS = 2.0f, kSceneMinGapS = 30.0f;
    static constexpr int kSceneMinTris = 200;
    float scene_check_at = 0, scene_rebuilt_at = -1e9f;
    int scene_changed_before = 0;
    void check_scene(float now);
    void unload_overlays();               ///< destroys the instances, unloads every overlay object
    void adopt_overlays(const Prepared& p); ///< queues p's overlay objects for loading
    void start_overlay_build();           ///< prepare_overlays() on the worker (settings changed)
    float dyn_retry_at = 0;  ///< next lookup of still-missing inputs (xlua creates them late)
    int dyn_missing = 0;
    double stat_dyn_sum_us = 0;
    std::string dir_rel;
    fs::path overlay_dir;              ///< folder of the adopted overlay objects
    std::vector<fs::path> stale_dirs;  ///< overlay folders no longer in use: the next build deletes them
    /// Highlight objects per look (Prepared::Slot); load_list points into them, so they are
    /// filled once per build.
    struct SlotObjs {
        HighlightLook look;
        XPLMObjectRef facing = nullptr, facing_locked = nullptr; ///< facing_locked: dither only
        XPLMObjectRef flash = nullptr;                           ///< the flashlight (if on)
        std::vector<std::array<XPLMObjectRef, 2>> objs; ///< per control: focus, locked (nullptr = use focus)
    };
    std::vector<SlotObjs> slots;
    XPLMObjectRef area_obj = nullptr;    ///< dashed ring: the edited control's response area
    XPLMInstanceRef area_inst = nullptr;
    std::array<int, 3> slot_of{};
    XPLMDataRef light_ref = nullptr;
    std::vector<std::pair<std::string, XPLMObjectRef*>> load_list; ///< file -> where to store it
    std::size_t load_cursor = 0; ///< next entry of load_list
    bool objects_loaded = false;

    // Runtime state
    bool hold = false; ///< vrknob/hold is down (gaze, push-to-lock mode)
    static constexpr std::size_t kGaze = 0, kLeft = 1, kRight = 2;
    std::array<Source, 3> src{Source{"gaze", "", settings, LockKind::Gaze},
                              Source{"left", "left ", settings, LockKind::Controller},
                              Source{"right", "right ", settings, LockKind::Controller}};
    Source& gz() { return src[kGaze]; }
    [[nodiscard]] const Source& gz() const { return src[kGaze]; }
    std::size_t info_source = kGaze; ///< source that received the last input (info window)
    std::unordered_map<std::string, XPLMCommandRef> command_cache;
    std::vector<std::string> unwritable_logged;

    // Timing statistics
    double stat_sum_us = 0, stat_max_us = 0;
    int stat_n = 0;
    float stat_t0 = 0;

    // Eye tracking: the gaze source's direction (eyes or head), see vrknob/eye_gaze.h.
    EyeGaze eye_gaze;
    bool eye_was = false;     ///< the last frame's gaze came from the eyes
    bool eye_ready_was = false;
    int eye_switch_logs = 0;  ///< eyes <-> head lines in the log (the first ones only)
    int stat_eye_n = 0, stat_eye_switches = 0;
    void log_eye_source();
    void tick_pad_circle(Source& s, std::size_t hand);
    /// The gaze ray as the gaze source sees it now (eyes or head), for add_control.
    [[nodiscard]] Ray current_gaze_ray();

    explicit Impl(XPLMMenuID m);
    ~Impl();

    /// Gaze targeting is running.
    [[nodiscard]] bool targeting() const {
        return settings.enabled && gz().resolver && (settings.mode == TargetingMode::Always || hold);
    }
    [[nodiscard]] bool source_enabled(const Source& s) const {
        return s.hand() ? settings.xr_pointers : settings.enabled;
    }
    [[nodiscard]] bool any_locked() const {
        return std::any_of(src.begin(), src.end(), [](const Source& s) { return s.lock.locked(); });
    }
    void apply_model(std::shared_ptr<const AircraftModel> model);
    void clear_aircraft();
    void destroy_instances();
    void finish_prepare();
    void load_some_objects();
    void sync_instances();
    void update();
    void set_focus_logged(const Vec3& head, double hpsi, double hthe);
    void log_hand_focus(Source& s);
    void update_menu();
    void setup_dynamic();
    void release_dynamic();
    void read_dynamic();
    static int cmd_state_cb(XPLMCommandRef, XPLMCommandPhase phase, void* refcon);
    void load_settings();
    void on_setting_changed(const ClickResult& r);
    void tick_settings(double now);
    void toggle_editor();
    [[nodiscard]] int edited_control() const {
        return editor_window && editor_window->is_open() ? editor_window->editor().control : -1;
    }
    void on_editor_changed(const EditorClick& r);
    void apply_entry(const ProfileEntry& entry, bool rebuild, bool quiet = false);
    void on_list_action(const ListClick& r);
    void save_profile_entry();
    /// Reads, changes and writes profiles/<acf>.json (one-time .bak of the old file; started from
    /// profiles/community/<acf>.json if there is no own file yet).
    bool write_profile(const std::function<std::string(const std::string&, const std::string&)>& change);
    void check_profile_refs();
    void create_window();
    void place_window(bool vr);
    void update_info(float now);
    [[nodiscard]] std::string part_text(const Control& c, int part) const;
    static void draw_window_cb(XPLMWindowID id, void* refcon);
    static int status_int(void* refcon);   // refcon: StatusRef
    static float status_float(void* refcon);
    void handle_input(Source& s, Channel channel, Input in, double scale = 1.0, bool quiet = false);
    void tick_encoders(float now);
    void handle_button(Source& s, int button, bool press);
    void tick_axes(float now);
    [[nodiscard]] double read_axis(int index) const;
    void finish_learning(int index);
    bool held_turn(Source& s, Channel channel, Input turn, XPLMCommandPhase phase);
    void release_held_turns(Source& s);
    void trace_turn(Source& s, std::size_t index, XPLMCommandPhase phase);
    [[nodiscard]] std::string ignored_reason(const Source& s) const;
    [[nodiscard]] double trace_ms() const {
        return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - trace_t0).count();
    }
    [[nodiscard]] EncoderParams target_encoder_params(const Source& s) const;
    void execute(const std::vector<Action>& actions);
    void release_pressed(Source& s);
    void release_all();
    void log_lock_change(Source& s, const char* why);
    [[nodiscard]] const Manipulator& manipulator(const ControlPart& p) const {
        return part_manip(*model, p);
    }

    static int command_cb(XPLMCommandRef cmd, XPLMCommandPhase phase, void* refcon);
    /// vrknob/snapshot: writes <plugin>/diagnostics/<acf>_<time>.txt (core/snapshot.h).
    void write_snapshot();
    /// The VR controllers: layer state, claimed button presses -> handle_button(), grip locks, rays.
    void update_pointers(float now);
    /// The grip vs. the hand's lock (settings.xr_grip_lock): hold = no timeout while held; hold and
    /// release = releasing it unlocks once nothing started under it is still held.
    void grip_lock(std::size_t hand, bool enabled, float now);
    /// Vibration on the controller of `s` (lock = the longer lock pulse, else a step tick).
    void haptic(const Source& s, bool lock);
    /// vrknob/add_control: adds a control where the gaze meets the cockpit (profile "add").
    void add_control();
    void delete_added(const ControlEditor& ed);
    void rename_added(const ControlEditor& ed, const std::string& label);
    static float pre_cb(float, float, int, void* refcon);
    static float post_cb(float, float, int, void* refcon);
};

Controller::Impl::Impl(XPLMMenuID m) : menu(m) {
    // Custom datarefs used by objects must exist before the objects are loaded.
    variant_ref = XPLMRegisterDataAccessor(kVariantRef, xplmType_Float, 0, nullptr, nullptr,
                                           variant_read, nullptr, nullptr, nullptr, nullptr,
                                           nullptr, nullptr, nullptr, nullptr, nullptr, nullptr,
                                           nullptr);
    // Before any object loads: the facing highlights' lights name it.
    light_ref = XPLMRegisterDataAccessor(kLightRef, xplmType_FloatArray, 0, nullptr, nullptr, // int
                                         nullptr, nullptr, nullptr, nullptr,                   // float, double
                                         nullptr, nullptr, light_read, nullptr,                // int[], float[]
                                         nullptr, nullptr, nullptr, nullptr);                  // byte[], refcons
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
    for (Dataref* d : {&head_x, &head_y, &head_z, &head_psi, &head_the, &head_phi, &local_x, &local_y,
                       &local_z, &psi, &theta, &phi, &vr_enabled})
        if (!d->find()) log("dataref {} not found", d->name());

    {
        char xpl[1024] = {};
        XPLMGetPluginInfo(XPLMGetMyID(), nullptr, xpl, nullptr, nullptr);
        plugin_dir = fs::path(normalize_separators(xpl)).parent_path().parent_path();
    }
    load_settings();
    log("{}", settings.xr_layer ? enable_xr_layer(plugin_dir, settings.xr_verbose_log, settings.eye_tracking) : std::string("OpenXR layer: off (settings: xr_layer)"));

    cmd_reload = XPLMCreateCommand("vrknob/reload", "VRKnob: reload settings.json and the aircraft profile");
    XPLMRegisterCommandHandler(cmd_reload, command_cb, 1, this);
    cmd_settings = XPLMCreateCommand("vrknob/settings", "VRKnob: open/close the settings window");
    XPLMRegisterCommandHandler(cmd_settings, command_cb, 1, this);
    cmd_edit = XPLMCreateCommand("vrknob/edit", "VRKnob: open/close the control editor for the looked-at control");
    XPLMRegisterCommandHandler(cmd_edit, command_cb, 1, this);
    cmd_edit_all = XPLMCreateCommand("vrknob/edit_all", "VRKnob: open/close the list of all controls of this aircraft");
    XPLMRegisterCommandHandler(cmd_edit_all, command_cb, 1, this);
    cmd_add = XPLMCreateCommand("vrknob/add_control",
                                "VRKnob: add a control where you look (for buttons the aircraft handles itself)");
    XPLMRegisterCommandHandler(cmd_add, command_cb, 1, this);
    cmd_snapshot = XPLMCreateCommand("vrknob/snapshot",
                                     "VRKnob: write a diagnostics snapshot (dataref values, head pose) for bug reports");
    XPLMRegisterCommandHandler(cmd_snapshot, command_cb, 1, this);
    cmd_trace = XPLMCreateCommand("vrknob/encoder_trace", "VRKnob: encoder trace on/off (logs raw turn command timing)");
    cmd_mark = XPLMCreateCommand("vrknob/encoder_mark", "VRKnob: write a numbered marker into the encoder trace");
    XPLMRegisterCommandHandler(cmd_trace, command_cb, 1, this);
    XPLMRegisterCommandHandler(cmd_mark, command_cb, 1, this);
    cmd_learn[0] = XPLMCreateCommand("vrknob/axis_learn_turn", "VRKnob: learn the joystick axis for cw/ccw (move it now)");
    cmd_learn[1] = XPLMCreateCommand("vrknob/axis_learn_turn2", "VRKnob: learn the joystick axis for cw2/ccw2 (move it now)");
    for (auto* c : cmd_learn) XPLMRegisterCommandHandler(c, command_cb, 1, this);
    axis_values = XPLMFindDataRef("sim/joystick/joystick_axis_values");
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
        int button = -1;
    };
    // "%s" = the looked-at control.
    for (const Def& d : {Def{"cw", "turn the %s clockwise", Channel::Primary, false, Input::Cw},
                         Def{"ccw", "turn the %s counter-clockwise", Channel::Primary, false, Input::Ccw},
                         Def{"push", "push (btn 1; up) on the %s", Channel::Primary, true, Input::Cw, 0},
                         Def{"pull", "pull (btn 2; down) on the %s", Channel::Primary, true, Input::Cw, 1},
                         Def{"push_left", "push_left (btn 3; left) on the %s", Channel::Primary, true, Input::Cw, 2},
                         Def{"push_right", "push_right (btn 4; right) on the %s", Channel::Primary, true, Input::Cw, 3},
                         Def{"cw2", "turn the secondary (inner) knob of the %s clockwise", Channel::Secondary, false, Input::Cw},
                         Def{"ccw2", "turn the secondary (inner) knob of the %s counter-clockwise", Channel::Secondary, false, Input::Ccw},
                         Def{"push2", "older name of vrknob/pull", Channel::Secondary, true, Input::Cw, 1}})
    {
        // The VR controllers get their inputs through the OpenXR layer (XrHands), not commands.
        std::string desc = d.desc;
        if (const auto at = desc.find("%s"); at != std::string::npos) desc.replace(at, 2, "looked-at control");
        InputCommand ic{XPLMCreateCommand(std::format("vrknob/{}", d.name).c_str(), ("VRKnob: " + desc).c_str()),
                        d.channel, d.push, d.turn, d.button};
        XPLMRegisterCommandHandler(ic.ref, command_cb, 1, this);
        input_cmds.push_back(ic);
    }
    if (menu) {
        item_toggle = XPLMAppendMenuItemWithCommand(menu, "Gaze targeting on", cmd_toggle);
        item_mode = XPLMAppendMenuItemWithCommand(menu, "Push-to-lock mode", cmd_mode);
        XPLMAppendMenuItemWithCommand(menu, "Settings...", cmd_settings);
        XPLMAppendMenuItemWithCommand(menu, "Edit looked-at control...", cmd_edit);
        XPLMAppendMenuItemWithCommand(menu, "Edit all controls for this aircraft...", cmd_edit_all);
        XPLMAppendMenuItemWithCommand(menu, "Add control where I look...", cmd_add);
        XPLMAppendMenuItemWithCommand(menu, "Reload settings and profile", cmd_reload);
        item_profile = XPLMAppendMenuItem(menu, "Profile: (no aircraft)", nullptr, 0);
        XPLMEnableMenuItem(menu, item_profile, 0); // information only
        // Encoder trace and axis learning: commands only (the axes are learned in the settings window).
        XPLMAppendMenuItemWithCommand(menu, "Write diagnostics snapshot", cmd_snapshot);
        update_menu();
    }

    // Overlay folder, cleared once per session.
    char sys[1024] = {};
    XPLMGetSystemPath(sys);
    assets_root = plugin_dir / "generated" / "ctl";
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
    settings_window = std::make_unique<SettingsWindow>(settings, [this](const ClickResult& r) { on_setting_changed(r); });
    editor_window = std::make_unique<EditorWindow>(settings, [this](const EditorClick& r) { on_editor_changed(r); });
    list_window = std::make_unique<ListWindow>([this]() -> const Cockpit* { return cockpit.get(); },
                                               [this](const ListClick& r) { on_list_action(r); });
}

Controller::Impl::~Impl() {
    if (pending.valid()) pending.wait();
    clear_aircraft();
    for (auto* c : {cmd_toggle, cmd_hold, cmd_mode, cmd_reload, cmd_snapshot, cmd_add, cmd_settings, cmd_edit,
                    cmd_edit_all, cmd_trace, cmd_mark})
        XPLMUnregisterCommandHandler(c, command_cb, 1, this);
    for (auto* c : cmd_learn) XPLMUnregisterCommandHandler(c, command_cb, 1, this);
    for (const auto& ic : input_cmds) XPLMUnregisterCommandHandler(ic.ref, command_cb, 1, this);
    if (pre_loop) XPLMDestroyFlightLoop(pre_loop);
    if (post_loop) XPLMDestroyFlightLoop(post_loop);
    if (variant_ref) XPLMUnregisterDataAccessor(variant_ref);
    if (light_ref) XPLMUnregisterDataAccessor(light_ref);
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
    for (Source& s : src) {
        for (XPLMInstanceRef* i : {&s.hl_inst, &s.cross_inst, &s.ring_inst, &s.laser_inst, &s.flash_inst}) {
            if (*i) XPLMDestroyInstance(*i);
            *i = nullptr;
        }
        s.hl_obj = s.ring_obj = nullptr;
        s.hl_control = s.ring_control = s.flash_control = -1;
    }
    if (area_inst) XPLMDestroyInstance(area_inst);
    area_inst = nullptr;
}

void Controller::Impl::unload_overlays() {
    // Instances first: they refer to the objects.
    destroy_instances();
    for (auto& sl : slots) {
        for (auto& pair : sl.objs)
            for (auto& o : pair)
                if (o) XPLMUnloadObject(o);
        if (sl.facing) XPLMUnloadObject(sl.facing);
        if (sl.facing_locked) XPLMUnloadObject(sl.facing_locked);
        if (sl.flash) XPLMUnloadObject(sl.flash);
    }
    slots.clear();
    for (XPLMObjectRef* o : {&src[0].cross_obj, &src[1].cross_obj, &src[2].cross_obj, &src[1].laser_obj,
                             &src[2].laser_obj, &area_obj}) {
        if (*o) XPLMUnloadObject(*o);
        *o = nullptr;
    }
    load_list.clear();
    load_cursor = 0;
    objects_loaded = false;
}

void Controller::Impl::clear_aircraft() {
    release_all();
    for (Source& s : src) {
        s.lock.unlock();
        s.logged_lock = -1;
    }
    destroy_instances();
    unload_overlays();
    release_dynamic();
    for (Source& s : src) {
        s.resolver.reset();
        s.focus = {};
        s.valid = false;
        s.logged_focus = -1;
    }
    cockpit.reset();
    model.reset();
    load_cursor = 0;
    objects_loaded = false;
}

void Controller::Impl::apply_model(std::shared_ptr<const AircraftModel> new_model) {
    if (new_model != last_model) { // another aircraft: finish edits of the old one first
        if (!pending_entries.empty()) save_profile_entry();
        if (editor_window) editor_window->close();
        if (list_window) list_window->close();
    }
    clear_aircraft();
    ++generation; // a still-running build for an older aircraft is discarded when it finishes
    last_model = new_model;
    if (!new_model || !assets_ok) return;

    // Sample hide/ANIM datarefs here (main thread) so the build can run on a worker.
    std::map<std::string, double> values;
    for (const auto& d : referenced_datarefs(*new_model)) values[d.to_string()] = read_dataref(d);
    const std::string sub = std::format("g{}", generation);
    if (pending.valid()) { // an older build, never adopted: its folder goes with the next build
        const Prepared old = pending.get();
        if (!old.dir.empty()) stale_dirs.push_back(old.dir);
    }
    const std::string stem = new_model->acf_path.stem().string();
    pending = std::async(std::launch::async, prepare, generation, std::move(new_model), std::move(values),
                         settings, assets_root / sub, assets_root_rel + "/" + sub,
                         plugin_dir,
                         plugin_dir / "profiles" / "templates" / (stem + ".json"), std::exchange(stale_dirs, {}));
}

void Controller::Impl::check_scene(float now) {
    if (now < scene_check_at || cockpit->scene_chains.empty()) return;
    scene_check_at = now + kSceneCheckS;
    const int changed = scene_visibility_changes(*cockpit, *model, [](const DataRef& d) { return read_dataref(d); });
    const int before = std::exchange(scene_changed_before, changed);
    if (changed < kSceneMinTris || before < kSceneMinTris || now - scene_rebuilt_at < kSceneMinGapS) return;
    if (any_locked() || edited_control() >= 0 || pending_model) return; // not while turning / editing
    log("scene: {} triangles near the pilot changed visibility since the cockpit was built (datarefs set by the "
        "aircraft after loading, or an option switched): rebuilding",
        changed);
    scene_rebuilt_at = now;
    scene_changed_before = 0;
    pending_model = last_model;
}

void Controller::Impl::finish_prepare() {
    if (!pending.valid() ||
        pending.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
        return;
    Prepared p = pending.get();
    if (p.generation != generation) { // aircraft changed meanwhile
        if (!p.dir.empty()) stale_dirs.push_back(p.dir);
        return;
    }
    if (!p.error.empty()) log("overlay: {}", p.error);
    if (p.overlays_only) { // new looks: swap the overlay objects, keep cockpit, resolvers and locks
        unload_overlays();
        log("overlays rebuilt in {:.0f} ms", p.ms);
        adopt_overlays(p);
        return;
    }
    for (const auto& m : p.profile_messages) log("{}", m);
    if (menu && item_profile >= 0)
        XPLMSetMenuItemName(menu, item_profile,
                            ("Profile: " + (p.profile_name.empty() ? std::string("none") : p.profile_name)).c_str(), 0);
    for (const auto& w : p.cockpit->warnings) log("cockpit: {}", w);
    if (p.cockpit->profile_entries > 0)
        log("profile: {} entries, {} controls configured, {} ignored", p.cockpit->profile_entries,
            p.cockpit->profile_matched, p.cockpit->profile_ignored);
    if (p.cockpit->gaze_only_selected)
        log("profile: the gaze picks only the selected controls ({})",
            std::count_if(p.cockpit->controls.begin(), p.cockpit->controls.end(),
                          [](const Control& c) { return responds(c.config, true, TargetedBy::Gaze); }));
    for (const auto& [k, v] : p.cockpit->value_overrides)
        log("profile: VRKnob uses {} = {:g} (dataref_values), not the sim's value", k, v);
    scene_changed_before = 0;
    scene_check_at = XPLMGetElapsedTime() + kSceneCheckS;
    log("cockpit built in {:.0f} ms: {} controls, {} hotspot / {} scene triangles", p.ms,
        p.cockpit->controls.size(), p.cockpit->hotspots.size(), p.cockpit->scene.size());
    cockpit = p.cockpit;
    model = p.model;
    check_profile_refs();
    setup_dynamic();
    for (Source& s : src)
        s.resolver = std::make_unique<TargetResolver>(*cockpit, settings,
                                                      s.hand() ? RayOrigin::Controller : RayOrigin::Eye);
    if (!edit_after_build.empty()) { // a control was just added or renamed: edit it
        for (std::size_t i = 0; i < cockpit->controls.size(); ++i)
            if (cockpit->controls[i].added && cockpit->controls[i].label == edit_after_build && editor_window)
                editor_window->open(open_editor(*cockpit, *model, static_cast<int>(i)), vr_enabled.geti() != 0);
        edit_after_build.clear();
    }
    adopt_overlays(p);
}

void Controller::Impl::adopt_overlays(const Prepared& p) {
    // The previous objects are unloaded by now (unload_overlays / clear_aircraft): their folder can go.
    if (!overlay_dir.empty() && overlay_dir != p.dir) stale_dirs.push_back(overlay_dir);
    overlay_dir = p.dir;
    dir_rel = p.dir_rel;
    slots.clear();
    slots.resize(p.slots.size());
    slot_of = p.slot_of;
    load_list.clear();
    if (p.error.empty())
        for (std::size_t i = 0; i < src.size(); ++i) {
            if (!p.cross_files[i].empty()) load_list.emplace_back(p.cross_files[i], &src[i].cross_obj);
            if (!p.laser_files[i].empty()) load_list.emplace_back(p.laser_files[i], &src[i].laser_obj);
        }
    if (p.error.empty() && !p.area_file.empty()) load_list.emplace_back(p.area_file, &area_obj);
    for (std::size_t k = 0; k < p.slots.size(); ++k) {
        SlotObjs& so = slots[k];
        so.look = p.slots[k].look;
        if (!p.error.empty()) continue;
        if (!p.slots[k].facing_file.empty()) load_list.emplace_back(p.slots[k].facing_file, &so.facing);
        if (!p.slots[k].facing_locked_file.empty())
            load_list.emplace_back(p.slots[k].facing_locked_file, &so.facing_locked);
        if (!p.slots[k].flash_file.empty()) load_list.emplace_back(p.slots[k].flash_file, &so.flash);
        so.objs.assign(p.slots[k].control_files.size(), {nullptr, nullptr});
        for (std::size_t i = 0; i < p.slots[k].control_files.size(); ++i)
            for (std::size_t f = 0; f < 2; ++f)
                if (!p.slots[k].control_files[i][f].empty())
                    load_list.emplace_back(p.slots[k].control_files[i][f], &so.objs[i][f]);
    }
    load_cursor = 0;
    objects_loaded = !p.error.empty(); // nothing to load after a write error
}

void Controller::Impl::load_some_objects() {
    // Synchronous loads of tiny objects, spread over frames (no async callbacks that could
    // outlive the plugin).
    if (objects_loaded || !cockpit) return;
    for (int n = 0; n < kObjectsLoadedPerFrame && load_cursor < load_list.size(); ++n, ++load_cursor) {
        auto& [file, target] = load_list[load_cursor];
        *target = XPLMLoadObject((dir_rel + "/" + file).c_str());
        if (!*target) log("overlay: cannot load {}/{}", dir_rel, file);
    }
    if (load_cursor >= load_list.size()) {
        objects_loaded = true;
        const auto loaded = std::count_if(load_list.begin(), load_list.end(),
                                          [](const auto& e) { return *e.second != nullptr; });
        auto style = [&](std::size_t i) {
            const auto k = static_cast<std::size_t>(slot_of[i]);
            if (k >= slots.size()) return std::string("?");
            const HighlightLook& l = slots[k].look;
            std::string n = highlight_style_names()[static_cast<std::size_t>(l.style)];
            if (l.glow && !is_light(l.style)) n += "+glow";
            if (l.flashlight) n += "+flashlight";
            return n;
        };
        log("overlay objects loaded: {} of {} (highlight style gaze {}, left {}, right {}; {} look(s); cross {})",
            loaded, load_list.size(), style(kGaze), style(kLeft), style(kRight), slots.size(),
            gz().cross_obj ? "ok" : "FAILED");
    }
}

void Controller::Impl::sync_instances() {
    static const char* datarefs[] = {kVariantRef, nullptr};
    auto want_inst = [&](XPLMInstanceRef& inst, bool want, XPLMObjectRef obj) {
        if (want && !inst) inst = XPLMCreateInstance(obj, datarefs);
        if (!want && inst) {
            XPLMDestroyInstance(inst);
            inst = nullptr;
        }
    };
    const bool active = targeting();
    want_inst(gz().cross_inst, active && settings.cross && gz().cross_obj, gz().cross_obj);
    for (std::size_t i = kLeft; i <= kRight; ++i) {
        Source& h = src[i];
        const bool on = cockpit && h.valid && (!settings.xr_show_on_grip || hands.grip_down(i - kLeft));
        want_inst(h.cross_inst, on && settings.xr_cross && h.cross_obj, h.cross_obj);
        want_inst(h.laser_inst, on && settings.xr_laser && h.laser_obj, h.laser_obj);
    }

    // The edited control's response area, on the editor's Targeting page.
    want_inst(area_inst, cockpit && area_obj && edited_control() >= 0 && editor_window->editor().page == kTargetingPage,
              area_obj);

    // Per source, the locked control is shown (stronger colour) even when its targeting isn't
    // running (e.g. after releasing vrknob/hold, or the controller lost tracking); else the focus.
    std::array<int, 3> shown{};
    std::array<bool, 3> locked_shown{};
    for (std::size_t i = 0; i < src.size(); ++i) {
        const Source& so = src[i];
        const bool focus_on = i == kGaze ? active : so.valid;
        const bool hl = i == kGaze ? settings.highlight : i == kLeft ? settings.xr_left_highlight : settings.xr_right_highlight;
        shown[i] = hl ? (so.lock.locked() ? so.lock.control() : (focus_on ? so.focus.control : -1)) : -1;
        locked_shown[i] = so.lock.locked() && shown[i] == so.lock.control();
    }
    // A control shown by two sources gets one highlight (the locked one wins).
    for (std::size_t i = 0; i < src.size(); ++i)
        for (std::size_t j = i + 1; j < src.size(); ++j)
            if (shown[i] >= 0 && shown[i] == shown[j]) {
                if (locked_shown[j] && !locked_shown[i]) shown[i] = -1;
                else shown[j] = -1;
            }

    for (std::size_t i = 0; i < src.size(); ++i) {
        Source& so = src[i];
        const auto k = static_cast<std::size_t>(slot_of[i]);
        SlotObjs* sl = k < slots.size() ? &slots[k] : nullptr;
        // Facing styles: one shared object, placed every frame (dither: another one while locked).
        XPLMObjectRef facing = sl ? (locked_shown[i] && sl->facing_locked ? sl->facing_locked : sl->facing) : nullptr;
        if (shown[i] < 0) facing = nullptr;
        if (facing != so.ring_obj) {
            if (so.ring_inst) XPLMDestroyInstance(so.ring_inst);
            so.ring_inst = facing ? XPLMCreateInstance(facing, datarefs) : nullptr;
            so.ring_obj = facing;
        }
        so.ring_control = so.ring_inst ? shown[i] : -1;
        // The flashlight: any style, placed like the facing object.
        want_inst(so.flash_inst, sl && sl->flash && shown[i] >= 0, sl ? sl->flash : nullptr);
        so.flash_control = so.flash_inst ? shown[i] : -1;

        // Shell / mesh: one object per control (mesh: a separate object for the locked colour).
        XPLMObjectRef want = nullptr;
        if (sl && shown[i] >= 0 && static_cast<std::size_t>(shown[i]) < sl->objs.size()) {
            const auto& o = sl->objs[static_cast<std::size_t>(shown[i])];
            want = locked_shown[i] && o[1] ? o[1] : o[0];
        }
        if (want != so.hl_obj) {
            if (so.hl_inst) XPLMDestroyInstance(so.hl_inst);
            so.hl_inst = want ? XPLMCreateInstance(want, datarefs) : nullptr;
            so.hl_obj = want;
        }
        so.hl_control = want ? shown[i] : -1;
    }
}

void Controller::Impl::set_focus_logged(const Vec3& head, double hpsi, double hthe) {
    Source& g = gz();
    if (g.focus.control == g.logged_focus) return;
    g.logged_focus = g.focus.control;
    if (g.focus.control < 0) {
        log("FOCUS none");
        return;
    }
    const GazeResult& f = g.focus;
    const Control& c = cockpit->controls[static_cast<std::size_t>(f.control)];
    // With the eyes: gaze= is the direction used (obj8dump --gaze <head x y z> <gaze psi the> replays it).
    std::string eyes;
    if (eye_gaze.eyes()) {
        const auto [gpsi, gthe] = heading_pitch(g.ray.dir);
        eyes = std::format(" eyes={:.1f} {:.1f}{} gaze={:.2f} {:.2f}", eye_gaze.eye_yaw_deg(), eye_gaze.eye_pitch_deg(),
                           eye_gaze.source() == GazeSource::EyeHeld ? " (held)" : "", gpsi, gthe);
    }
    log("FOCUS #{} \"{}\" {} part={} angle={:.2f} dist={:.3f} head={:.4f} {:.4f} {:.4f} {:.2f} {:.2f}{}", f.control,
        c.label, f.direct ? "direct" : "cone", f.part, f.angle_deg, f.hit ? f.hit_distance : 0.0, head.x, head.y,
        head.z, hpsi, hthe, eyes);
}

void Controller::Impl::log_eye_source() {
    const bool ready = hands.eye_ready();
    if (ready != eye_ready_was) {
        eye_ready_was = ready;
        if (ready)
            log("EYE tracking: eye gaze available{}", settings.eye_tracking ? "" : " (off in the settings: eye_tracking)");
        else
            log("EYE tracking: no eye gaze (VR left or the layer stopped); head direction");
    }
    const bool eyes = eye_gaze.eyes();
    if (eyes == eye_was) return;
    eye_was = eyes;
    ++stat_eye_switches;
    if (eye_switch_logs >= 20) return;
    if (++eye_switch_logs == 20) log("EYE tracking: further eyes/head switches only in the GAZE statistics");
    else if (eyes) log("EYE tracking: following the eyes");
    else log("EYE tracking: eyes lost for more than {:.2f} s; head direction", settings.eye_hold_s);
}

Ray Controller::Impl::current_gaze_ray() {
    if (eye_gaze.eyes()) return gz().ray; // this frame's (filtered) eye ray
    return gaze_ray({head_x.get(), head_y.get(), head_z.get()}, head_psi.get(), head_the.get(), cockpit->cg_offset);
}

void Controller::Impl::log_hand_focus(Source& s) {
    // Verbose only; only controls: the laser crosses the gaps between them all the time.
    if (!settings.xr_verbose_log || s.focus.control == s.logged_focus) return;
    s.logged_focus = s.focus.control;
    if (s.focus.control < 0) return;
    const GazeResult& f = s.focus;
    log("{}FOCUS #{} \"{}\" {} part={} dist={:.3f}", s.prefix, f.control,
        cockpit->controls[static_cast<std::size_t>(f.control)].label, f.direct ? "direct" : "cone", f.part,
        f.hit ? f.hit_distance : 0.0);
}

void Controller::Impl::update() {
    const float now = XPLMGetElapsedTime();
    tick_encoders(now);
    for (Source& so : src)
        if (so.lock.tick(now)) {
            const bool on = source_enabled(so);
            if (!on) release_pressed(so);
            log_lock_change(so, on ? "timeout" : so.hand() ? "controller targeting off" : "targeting off");
        }
    struct InfoOnExit {
        Impl* self;
        float now;
        ~InfoOnExit() { self->update_info(now); }
    } info_on_exit{this, now};

    if (cockpit && model) check_scene(now);
    // Controller poses first: whether a hand points somewhere decides about the moving parts update.
    update_pointers(now);
    const bool pointing = src[kLeft].valid || src[kRight].valid;
    if (cockpit && model && (targeting() || pointing || any_locked())) { // moving parts: hit tests and the ring
        const auto td = std::chrono::steady_clock::now();
        read_dynamic();
        update_dynamic(*cockpit, *model, dyn_values);
        stat_dyn_sum_us += std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - td).count();
    }
    Source& g = gz();
    if (targeting()) {
        const Vec3 head{head_x.get(), head_y.get(), head_z.get()};
        const double hpsi = head_psi.get(), hthe = head_the.get();
        g.ray = eye_gaze.update(settings, now, hands.eye(), HeadPose{head, hpsi, hthe, head_phi.get()},
                                cockpit->cg_offset);
        log_eye_source();
        if (eye_gaze.eyes()) ++stat_eye_n;

        const auto t0 = std::chrono::steady_clock::now();
        g.focus = g.resolver->resolve(g.ray);
        if (g.focus.control >= 0) last_focus = g.focus.control;
        // "Only selected": the menu's edit item must also reach the controls that are off.
        if (cockpit->gaze_only_selected)
            if (const int any = g.resolver->looked_at(g.ray); any >= 0) last_focus = any;
        if (const int ed = edited_control(); ed >= 0 && static_cast<std::size_t>(ed) < cockpit->controls.size()) {
            // Editing: the edited control stays in focus (highlight, inputs); the cross keeps the real gaze.
            g.focus.control = ed;
            g.focus.part = -1;
            g.focus.direct = true;
            g.focus.angle_deg = 0;
        }
        const double us =
            std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
        stat_sum_us += us;
        stat_max_us = std::max(stat_max_us, us);
        ++stat_n;
        if (now - stat_t0 >= kStatsInterval) {
            if (stat_n > 0)
                log("GAZE {} samples{}, resolve avg {:.0f} us, max {:.0f} us; moving parts avg {:.0f} us", stat_n,
                    hands.eye_ready() || stat_eye_n > 0
                        ? std::format(" ({}% eyes, {} eyes/head switches)", 100 * stat_eye_n / stat_n, stat_eye_switches)
                        : std::string(),
                    stat_sum_us / stat_n, stat_max_us, stat_dyn_sum_us / stat_n);
            stat_sum_us = stat_max_us = stat_dyn_sum_us = 0;
            stat_n = stat_eye_n = stat_eye_switches = 0;
            stat_t0 = now;
        }
        set_focus_logged(head, hpsi, hthe);
    } else {
        eye_gaze.reset();
        if (g.focus.control >= 0 || g.logged_focus >= 0) {
            g.focus = {};
            if (g.resolver) g.resolver->reset();
            set_focus_logged({}, 0, 0);
        }
    }
    // Hands: resolved after the moving parts were posed.
    for (std::size_t i = kLeft; i <= kRight; ++i) {
        Source& h = src[i];
        if (!h.valid) continue;
        h.focus = settings.xr_targeting == HandTargeting::Touch ? h.resolver->touch(h.ray.origin, settings.xr_touch_reach_m)
                                                               : h.resolver->resolve(h.ray);
        log_hand_focus(h);
    }
    if (!cockpit) return;
    const bool any_inst = std::any_of(src.begin(), src.end(), [](const Source& so) {
        return so.hl_inst || so.cross_inst || so.ring_inst || so.laser_inst || so.flash_inst;
    });
    if (!any_inst && !area_inst) return;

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
    const Vec3 eye = Vec3{head_x.get(), head_y.get(), head_z.get()} + cockpit->cg_offset;
    if (const int ed = edited_control(); area_inst && ed >= 0 && static_cast<std::size_t>(ed) < cockpit->controls.size()) {
        // Around the control's centre, facing the eye, as large as the area in which a ray picks it.
        const Control& c = cockpit->controls[static_cast<std::size_t>(ed)];
        const bool hands_area = editor_window->editor().hand_area;
        const Source& by = !hands_area ? gz() : src[kLeft].valid && !src[kRight].valid ? src[kLeft] : src[kRight];
        const Vec3 from = hands_area && by.valid ? by.ray.origin : eye;
        const double r = hands_area && settings.xr_targeting == HandTargeting::Touch
                             ? c.bounds.radius * c.config.hand_size + settings.xr_touch_reach_m
                             : by.resolver->area_radius(from, c);
        const Vec3 to = c.bounds.center - eye;
        const double dist = length(to);
        if (dist > 1e-6) {
            const double front = std::min(c.bounds.radius, 0.5 * dist); // in front of the control, same angle
            const Vec3 dir = to / dist, wdir = normalize(a2w.transform_dir(dir));
            place(area_inst, a2w.transform_point(c.bounds.center - dir * front - cockpit->cg_offset),
                  rad_to_deg(std::asin(std::clamp(wdir.y, -1.0, 1.0))), rad_to_deg(std::atan2(wdir.x, -wdir.z)), 0.0,
                  static_cast<float>(facing_variant(area_look(), r * (dist - front) / dist, hands_area)));
        }
    }
    XPLMCameraPosition_t cam{};
    if (std::any_of(src.begin(), src.end(), [](const Source& so) { return so.cross_inst != nullptr; }))
        XPLMReadCameraPosition(&cam);
    for (std::size_t i = 0; i < src.size(); ++i) {
        const Source& so = src[i];
        if (so.hl_inst)
            place(so.hl_inst, a2w.transform_point(-cockpit->cg_offset), ap.theta, ap.psi, ap.phi,
                  so.lock.locked() && so.hl_control == so.lock.control() ? kLockedVariant : kFocusVariant);
        if (so.ring_inst && so.ring_control >= 0 && static_cast<std::size_t>(so.ring_control) < cockpit->controls.size()) {
            // Ring around the control's current bounds, at the front of its bounding sphere, facing the eye.
            const Sphere b = cockpit->controls[static_cast<std::size_t>(so.ring_control)].bounds;
            const Vec3 to = b.center - eye;
            const double dist = length(to);
            const auto k = static_cast<std::size_t>(slot_of[i]);
            if (dist > 1e-6 && k < slots.size()) {
                const HighlightLook& look = slots[k].look;
                const double r = ring_radius(look, b.radius);
                const Vec3 dir = to / dist;
                // At the front of the bounding sphere (a ring smaller than the control stays in front of it).
                const Vec3 p_obj = b.center - dir * std::min(std::max(r, b.radius), 0.5 * dist);
                const Vec3 wdir = normalize(a2w.transform_dir(dir));
                const double heading = rad_to_deg(std::atan2(wdir.x, -wdir.z));
                const double pitch = rad_to_deg(std::asin(std::clamp(wdir.y, -1.0, 1.0)));
                const bool locked_ring = so.lock.locked() && so.ring_control == so.lock.control();
                place(so.ring_inst, a2w.transform_point(p_obj - cockpit->cg_offset), pitch, heading, 0.0,
                      static_cast<float>(facing_variant(look, b.radius, locked_ring)));
            }
        }
        if (so.flash_inst && so.flash_control >= 0 &&
            static_cast<std::size_t>(so.flash_control) < cockpit->controls.size()) {
            // The flashlight: at the front of the control's bounding sphere, shining at it (-z).
            const Sphere b = cockpit->controls[static_cast<std::size_t>(so.flash_control)].bounds;
            const Vec3 to = b.center - eye;
            const double dist = length(to);
            if (dist > 1e-6) {
                const Vec3 dir = to / dist;
                const Vec3 p_obj = b.center - dir * std::min(b.radius, 0.5 * dist);
                const Vec3 wdir = normalize(a2w.transform_dir(dir));
                const double heading = rad_to_deg(std::atan2(wdir.x, -wdir.z));
                const double pitch = rad_to_deg(std::asin(std::clamp(wdir.y, -1.0, 1.0)));
                const bool locked = so.lock.locked() && so.flash_control == so.lock.control();
                place(so.flash_inst, a2w.transform_point(p_obj - cockpit->cg_offset), pitch, heading, 0.0,
                      static_cast<float>(flashlight_variant(b.radius, locked)));
            }
        }
        if (so.laser_inst) {
            // From the controller along its ray, ending at (just before) what the laser hits.
            double len = so.focus.hit ? so.focus.hit_distance : LaserSizes::length(LaserSizes::kCount - 1);
            if (settings.xr_targeting == HandTargeting::Touch) { // the focus is at the tip: the laser goes on
                const auto h = cockpit->scene.raycast(so.ray);
                len = h ? h->t : LaserSizes::length(LaserSizes::kCount - 1);
            }
            const Vec3 wdir = normalize(a2w.transform_dir(so.ray.dir));
            place(so.laser_inst, a2w.transform_point(so.ray.origin - cockpit->cg_offset),
                  rad_to_deg(std::asin(std::clamp(wdir.y, -1.0, 1.0))), rad_to_deg(std::atan2(wdir.x, -wdir.z)), 0.0,
                  static_cast<float>(LaserSizes::variant(len)));
        }
        if (!so.cross_inst || (i == kGaze && !targeting())) continue;
        // The cross sits where the ray meets the cockpit, sized for its distance to the eye.
        double d = so.focus.hit ? so.focus.hit_distance - settings.cross_surface_offset_m
                                : settings.cross_default_distance_m;
        d = std::max(d, 0.05);
        const Vec3 p_obj = so.ray.origin + so.ray.dir * d;
        place(so.cross_inst, a2w.transform_point(p_obj - cockpit->cg_offset), cam.pitch, cam.heading, cam.roll,
              static_cast<float>(CrossSizes::variant(length(p_obj - eye))));
    }
}

void Controller::Impl::update_pointers(float now) {
    hand_presses.clear();
    hands.update(settings, now, hand_presses);
    for (const auto& p : hand_presses) {
        Source& h = src[kLeft + p.hand];
        if (p.action == HandButton::Swap) {
            if (!p.press) continue;
            h.swapped = !h.swapped;
            log("{}SWAP: turns drive the {} knob", h.prefix, h.swapped ? "other (cw2/ccw2)" : "normal (cw/ccw)");
            haptic(h, false);
            continue;
        }
        if (const int b = button_index(p.action); b >= 0) handle_button(h, b, p.press);
    }
    for (std::size_t i = kLeft; i <= kRight; ++i) // a swap lasts while the grip is held
        if (src[i].swapped && !hands.grip_down(i - kLeft)) {
            src[i].swapped = false;
            log("{}SWAP: back to the normal knob (grip released)", src[i].prefix);
        }
    const auto kinds = hands.kinds();
    if (settings_window) settings_window->set_controllers(kinds[0], kinds[1]);
    const XrBridgeConfig cfg = xr_config(settings, kinds.data());
    for (std::size_t h = 0; h < 2; ++h) grip_lock(h, hands.inputs_ready() && cfg.enabled[h], now);
    for (std::size_t i = kLeft; i <= kRight; ++i) {
        Source& h = src[i];
        const bool was = h.valid;
        h.valid = settings.xr_pointers && cockpit && h.resolver && hands.pose_valid(i - kLeft);
        if (!h.valid) {
            if (was && h.logged_focus >= 0 && !hands.pose_valid(i - kLeft)) log("{}controller: no pose", h.prefix);
            h.focus = {};
            h.logged_focus = -1;
            if (h.resolver && was) h.resolver->reset();
            continue;
        }
        h.ray = pointer_ray({head_x.get(), head_y.get(), head_z.get()}, head_psi.get(), head_the.get(), head_phi.get(),
                            hands.pose(i - kLeft), cockpit->cg_offset);
    }
}

void Controller::Impl::haptic(const Source& s, bool lock) {
    if (s.hand()) hands.haptic(settings, static_cast<std::size_t>(&s - src.data()) - kLeft, lock);
}

void Controller::Impl::grip_lock(std::size_t hand, bool enabled, float now) {
    Source& so = src[kLeft + hand];
    const bool grip = enabled && hands.grip_down(hand);
    if (settings.xr_grip_lock == GripLock::Off) {
        so.lock.hold_open(now, false);
        unlock_pending[hand] = false;
        grip_was[hand] = grip;
        return;
    }
    so.lock.hold_open(now, grip && settings.xr_grip_lock == GripLock::Hold);
    if (grip_was[hand] && !grip) unlock_pending[hand] = true;
    if (grip) unlock_pending[hand] = false;
    grip_was[hand] = grip;
    if (!unlock_pending[hand]) return;
    // Wait for presses / a stick deflection that started under the grip to end.
    const bool busy =
        hands.button_held(hand) || hands.stick_held(hand) ||
        std::any_of(so.pressed.begin(), so.pressed.end(), [](int c) { return c >= 0; }) ||
        std::any_of(so.pressed_buttons.begin(), so.pressed_buttons.end(), [](int c) { return c >= 0; }) ||
        std::any_of(so.held_turns.begin(), so.held_turns.end(), [](const std::string& t) { return !t.empty(); }) ||
        so.axis_steppers[0].active() || so.axis_steppers[1].active();
    if (busy) return;
    unlock_pending[hand] = false;
    if (so.lock.locked()) {
        so.lock.unlock();
        log_lock_change(so, "grip released");
    }
}

void Controller::Impl::log_lock_change(Source& s, const char* why) {
    if (s.lock.control() == s.logged_lock) return;
    s.logged_lock = s.lock.control();
    if (s.logged_lock < 0) log("{}UNLOCK ({})", s.prefix, why);
    else {
        log("{}LOCK #{} \"{}\" ({})", s.prefix, s.logged_lock,
            cockpit ? cockpit->controls[static_cast<std::size_t>(s.logged_lock)].label : std::string{}, why);
        haptic(s, true);
    }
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

EncoderParams Controller::Impl::target_encoder_params(const Source& s) const {
    // Parameters of the control that will receive the input (locked, else in focus).
    const int c = s.target();
    if (cockpit && c >= 0 && static_cast<std::size_t>(c) < cockpit->controls.size())
        return encoder_params(settings, cockpit->controls[static_cast<std::size_t>(c)].config);
    return encoder_params(settings, ControlConfig{});
}

std::string Controller::Impl::ignored_reason(const Source& s) const {
    if (s.hand())
        return !settings.xr_pointers ? "controller targeting off (settings: xr_pointers)"
               : !s.valid            ? std::format("no {} controller pose", s.name)
                                     : std::format("the {} controller points at no control", s.name);
    return !settings.enabled                             ? "targeting off"
           : settings.mode == TargetingMode::PushToLock ? "no lock (hold vrknob/hold to target)"
                                                        : "nothing in focus";
}

void Controller::Impl::trace_turn(Source& s, std::size_t index, XPLMCommandPhase phase) {
    // Raw timing of turn commands, independent of locks and filters. One line per press and
    // release; "continue" phases (every frame while held) are only counted.
    if (!settings.encoder_trace || phase == xplm_CommandContinue) return;
    static constexpr const char* names[] = {"cw", "ccw", "cw2", "ccw2"};
    const double t = trace_ms();
    const int frame = XPLMGetCycleNumber();
    if (phase == xplm_CommandBegin) {
        log("ENC {:.1f} f={} {}{} press", t, frame, s.prefix, names[index]);
        s.trace_press[index] = t;
        s.trace_press_frame[index] = frame;
    } else {
        const double held = s.trace_press[index] >= 0 ? t - s.trace_press[index] : -1;
        log("ENC {:.1f} f={} {}{} release held={:.1f}ms frames={}", t, frame, s.prefix, names[index], held,
            frame - s.trace_press_frame[index]);
        s.trace_press[index] = -1;
    }
}

void Controller::Impl::handle_button(Source& s, int button, bool press) {
    if (!cockpit || !model) return;
    const auto b = static_cast<Button>(button);
    const std::string_view name = kButtonNames[static_cast<std::size_t>(button)];
    const float now = XPLMGetElapsedTime();
    int& pr = s.pressed_buttons[static_cast<std::size_t>(button)];
    if (!press) { // the release goes to the control the press began on
        if (pr < 0) return;
        const auto acts = plan_button(cockpit->controls[static_cast<std::size_t>(pr)], *model, b, false, read_dataref);
        execute(acts);
        if (!acts.empty()) log("{}ACT release {} #{} -> {}", s.prefix, name, pr, describe(acts));
        s.lock.push_held(now, false);
        pr = -1;
        return;
    }
    const int c = s.lock.input(now, s.focus.control, s.focus.part, !s.hand() && hold);
    log_lock_change(s, "input");
    if (c < 0) {
        log("{}INPUT {} ignored: {}", s.prefix, name, ignored_reason(s));
        return;
    }
    info_source = static_cast<std::size_t>(&s - src.data());
    const Control& ctl = cockpit->controls[static_cast<std::size_t>(c)];
    int part = -1;
    const auto acts = plan_button(ctl, *model, b, true, read_dataref, &part);
    execute(acts);
    if (!acts.empty()) haptic(s, false);
    const bool profile = ctl.config.inputs[static_cast<std::size_t>(button_slot(b))].kind != InputBinding::Kind::Default;
    log("{}ACT {} #{} \"{}\" {} -> {}", s.prefix, name, c, ctl.label,
        profile ? std::string("profile binding")
        : part >= 0 ? std::format("part {} ({})", part, std::string(vrknob::to_string(ctl.parts[static_cast<std::size_t>(part)].type)))
                    : std::string("no action for this button"),
        describe(acts));
    pr = c;
    s.lock.push_held(now, true);
}

bool Controller::Impl::held_turn(Source& s, Channel channel, Input turn, XPLMCommandPhase phase) {
    const std::size_t slot = (channel == Channel::Primary ? 0 : 2) + (turn == Input::Cw ? 0 : 1);
    if (phase == xplm_CommandContinue) return !s.held_turns[slot].empty();
    if (phase == xplm_CommandEnd) {
        if (s.held_turns[slot].empty()) return false;
        execute({Action{Action::Kind::CommandEnd, s.held_turns[slot], {}, 0}});
        log("{}ACT release {} -> end {}", s.prefix, to_string(turn), s.held_turns[slot]);
        s.held_turns[slot].clear();
        s.lock.push_held(XPLMGetElapsedTime(), false);
        return true;
    }
    // Begin: only if the control that would receive the turn is a held switch.
    if (!cockpit || !model || !source_enabled(s)) return false;
    const int target = s.target();
    if (target < 0) return false;
    if (held_turn_command(cockpit->controls[static_cast<std::size_t>(target)], *model, channel, turn,
                          settings.concentric_primary, s.target_part())
            .empty())
        return false;
    const float now = XPLMGetElapsedTime();
    const int c = s.lock.input(now, s.focus.control, s.focus.part, !s.hand() && hold);
    log_lock_change(s, "input");
    if (c < 0) return false;
    info_source = static_cast<std::size_t>(&s - src.data());
    const Control& ctl = cockpit->controls[static_cast<std::size_t>(c)];
    int part = -1;
    const std::string cmd =
        held_turn_command(ctl, *model, channel, turn, settings.concentric_primary, s.lock.gazed_part(), &part);
    if (cmd.empty()) return false;
    execute({Action{Action::Kind::CommandBegin, cmd, {}, 0}});
    log("{}ACT {}{} #{} \"{}\" part {} (held switch) -> begin {}", s.prefix, to_string(turn),
        channel == Channel::Primary ? "" : "2", c, ctl.label, part, cmd);
    s.held_turns[slot] = cmd;
    s.lock.push_held(now, true); // no timeout while the switch is held
    return true;
}

void Controller::Impl::release_held_turns(Source& s) {
    for (auto& h : s.held_turns)
        if (!h.empty()) {
            execute({Action{Action::Kind::CommandEnd, h, {}, 0}});
            h.clear();
        }
}

double Controller::Impl::read_axis(int index) const {
    float v = 0.5f; // missing axis = centred
    if (!axis_values || index < 0 || XPLMGetDatavf(axis_values, &v, index, 1) != 1) return 0.5;
    return v;
}

namespace {
/// settings.json keys of the learnable joystick axes, by cmd_learn index.
constexpr std::array<const char*, 2> kAxisKeys{"axis_turn", "axis_turn2"};
} // namespace

void Controller::Impl::tick_axes(float now) {
    // Learning: the axis that moved most from its value at the learn command.
    if (learning >= 0 && axis_values) {
        const int n = XPLMGetDatavf(axis_values, nullptr, 0, 0);
        std::vector<float> cur(static_cast<std::size_t>(std::max(n, 0)));
        if (n > 0) XPLMGetDatavf(axis_values, cur.data(), 0, n);
        int best = -1;
        float best_d = 0.25f;
        for (std::size_t i = 0; i < cur.size() && i < learn_base.size(); ++i)
            if (std::abs(cur[i] - learn_base[i]) > best_d) {
                best_d = std::abs(cur[i] - learn_base[i]);
                best = static_cast<int>(i);
            }
        if (best >= 0) finish_learning(best);
        else if (now > learn_until) {
            log("AXIS learn {}: no axis moved within 10 s", kAxisKeys[static_cast<std::size_t>(learning)]);
            learning = -1;
        }
    }
    // Driving: deflection -> click rate -> paced steps on the locked / focused control.
    for (std::size_t si = 0; si < src.size(); ++si) {
        Source& s = src[si];
        for (std::size_t k = 0; k < 2; ++k) {
            AxisSettings a;
            double raw = 0.5;
            if (s.hand()) {
                // Controllers: the thumbstick direction that drives this channel, through the layer
                // while VRKnob holds the stick (grip held); otherwise centred, which ends a drive.
                const std::size_t h = si - kLeft;
                if (k == 0 && pad_circle(settings, hands.kind(h))) tick_pad_circle(s, h);
                const int dir = stick_for_channel(settings, h, k, hands.kind(h));
                if (dir < 0) continue;
                a = stick_response(stick(settings, h, dir == 1));
                if (hands.stick_held(h)) raw = 0.5 + 0.5 * hands.stick(h, dir == 1);
            } else {
                a = k == 0 ? settings.axis_turn : settings.axis_turn2;
                if (a.index < 0 || learning == static_cast<int>(k)) continue;
                raw = read_axis(a.index);
            }
            const int target = s.target();
            double max_rate = a.max_rate_hz;
            if (cockpit && target >= 0 && static_cast<std::size_t>(target) < cockpit->controls.size())
                max_rate = cockpit->controls[static_cast<std::size_t>(target)].config.axis_max_rate_hz.value_or(max_rate);
            const double rate = source_enabled(s) && target >= 0 ? axis_rate(raw, a, max_rate) : 0.0;
            const bool was = s.axis_steppers[k].active();
            const int step = s.axis_steppers[k].tick(now, rate);
            const char* name = k == 0 ? "turn" : "turn2";
            if (!was && s.axis_steppers[k].active()) {
                s.axis_steps[k] = 0;
                log("{}AXIS {} {} started ({:.0f} steps/s)", s.prefix, name, rate > 0 ? "cw" : "ccw", std::abs(rate));
            } else if (was && !s.axis_steppers[k].active()) {
                log("{}AXIS {} ended after {} steps", s.prefix, name, s.axis_steps[k]);
            }
            if (step != 0) {
                ++s.axis_steps[k];
                const bool primary = (k == 0) != s.swapped;
                handle_input(s, primary ? Channel::Primary : Channel::Secondary, step > 0 ? Input::Cw : Input::Ccw, 1.0,
                             /*quiet=*/true);
            }
        }
    }
}

void Controller::Impl::tick_pad_circle(Source& s, std::size_t h) {
    // Vive trackpad, circle mode: thumb travel around the pad -> steps, one per frame.
    const bool touched = hands.stick_held(h);
    const int before = s.pad.steps();
    s.pad.update(touched, hands.stick(h, false), hands.stick(h, true), settings.xr_vive_circle_step_deg);
    if (!touched && before > 0) log("{}PAD circle: {} steps", s.prefix, before);
    const int step = s.pad.take();
    if (step == 0 || !source_enabled(s) || s.target() < 0) return;
    handle_input(s, s.swapped ? Channel::Secondary : Channel::Primary, step > 0 ? Input::Cw : Input::Ccw, 1.0,
                 /*quiet=*/true);
}

void Controller::Impl::finish_learning(int index) {
    const auto k = static_cast<std::size_t>(learning);
    learning = -1;
    const char* key = kAxisKeys[k];
    (k == 0 ? settings.axis_turn : settings.axis_turn2).index = index;
    const double rest = static_cast<std::size_t>(index) < learn_base.size() ? learn_base[static_cast<std::size_t>(index)] : 0.5;
    log("AXIS learn {}: axis {} (it rested at {:.2f}){}", key, index, rest,
        std::abs(rest - 0.5) > 0.15 ? " - WARNING: not centred; use a self-centring stick axis" : "");
    // Keep it: update settings.json (only this key changes).
    const fs::path path = plugin_dir / "settings.json";
    if (auto text = read_text_file(path)) {
        if (auto updated = set_axis_index(*text, key, index)) {
            std::ofstream(path, std::ios::binary) << *updated;
            log("AXIS learn: saved \"{}\": {{\"index\": {}}} in {}", key, index, path.string());
            return;
        }
    }
    log("AXIS learn: could not update {} (set \"{}\": {{\"index\": {}}} by hand)", path.string(), key, index);
}

void Controller::Impl::tick_encoders(float now) {
    tick_axes(now);
    // Steps from acceleration driving and auto-repeat: at most one per frame and channel
    // (X-Plane runs a command only once per frame).
    for (Source& s : src) {
        const EncoderParams p = target_encoder_params(s);
        for (std::size_t i = 0; i < s.filters.size(); ++i) {
            auto& f = s.filters[i];
            const Channel ch = i == 0 ? Channel::Primary : Channel::Secondary;
            const int fired = f.tick(now, p);
            const int state = f.level() > 0 ? f.level() : (f.holding() ? 3 : 0);
            auto& dl = s.drive_log[i];
            if (state != dl.state) {
                if (dl.state != 0) log("{}{} ended after {} steps", s.prefix, dl.state == 3 ? "HOLD" : "ACCEL", dl.steps);
                if (state == 3) log("{}HOLD {}{} at {:g} steps/s", s.prefix, f.cw() ? "cw" : "ccw", i ? "2" : "", p.hold_rate_hz);
                else if (state > 0)
                    log("{}ACCEL {}{} level {} (clicks {:.1f}/s -> {:g} steps/s)", s.prefix, f.cw() ? "cw" : "ccw",
                        i ? "2" : "", state, f.click_hz(), state == 2 ? p.accel_rate2_hz : p.accel_rate1_hz);
                dl = {state, 0};
            }
            if (fired > 0) {
                dl.steps += fired;
                handle_input(s, ch, f.cw() ? Input::Cw : Input::Ccw, 1.0, /*quiet=*/true);
            }
        }
    }
}

void Controller::Impl::handle_input(Source& s, Channel channel, Input in, double scale, bool quiet) {
    if (!cockpit || !model) return;
    const float now = XPLMGetElapsedTime();
    const char* ch = channel == Channel::Primary ? "" : "2";
    int& pr = s.pressed[channel == Channel::Primary ? 0 : 1];

    if (in == Input::PushEnd) { // release goes to the control the push began on
        if (pr < 0) return;
        const Control& ctl = cockpit->controls[static_cast<std::size_t>(pr)];
        const auto acts = plan_input(ctl, *model, channel, in, settings.concentric_primary, s.lock.gazed_part(),
                                     read_dataref, nullptr, 1.0, settings.detent_steps);
        execute(acts);
        if (!acts.empty()) log("{}ACT release{} #{} -> {}", s.prefix, ch, pr, describe(acts));
        s.lock.push_held(now, false);
        pr = -1;
        return;
    }

    const int c = s.lock.input(now, s.focus.control, s.focus.part, !s.hand() && hold);
    log_lock_change(s, "input");
    if (c < 0) {
        log("{}INPUT {}{} ignored: {}", s.prefix, to_string(in), ch, ignored_reason(s));
        return;
    }
    info_source = static_cast<std::size_t>(&s - src.data());
    const Control& ctl = cockpit->controls[static_cast<std::size_t>(c)];
    int part = -1;
    const auto acts = plan_input(ctl, *model, channel, in, settings.concentric_primary, s.lock.gazed_part(),
                                 read_dataref, &part, scale, settings.detent_steps);
    execute(acts);
    if (!acts.empty()) haptic(s, false); // a detent-like tick per step
    if (!quiet)
        log("{}ACT {}{}{} #{} \"{}\" {} -> {}", s.prefix, to_string(in), ch,
            scale > 1.001 ? std::format(" x{:.1f}", scale) : std::string{}, c, ctl.label,
            part >= 0 ? std::format("part {} ({})", part,
                                    std::string(vrknob::to_string(ctl.parts[static_cast<std::size_t>(part)].type)))
            : ctl.config.inputs[static_cast<std::size_t>(input_slot(channel, in))].kind != InputBinding::Kind::Default
                ? std::string("profile binding")
                : std::string("no part for this input"),
            describe(acts));
    if (in == Input::PushBegin) {
        pr = c;
        s.lock.push_held(now, true);
    }
}

void Controller::Impl::release_pressed(Source& s) {
    release_held_turns(s);
    for (int b = 0; b < 4; ++b) {
        int& pr = s.pressed_buttons[static_cast<std::size_t>(b)];
        if (pr >= 0 && cockpit && model && static_cast<std::size_t>(pr) < cockpit->controls.size())
            execute(plan_button(cockpit->controls[static_cast<std::size_t>(pr)], *model, static_cast<Button>(b), false,
                                read_dataref));
        pr = -1;
    }
    for (std::size_t i = 0; i < s.pressed.size(); ++i) {
        int& pr = s.pressed[i];
        if (pr >= 0 && cockpit && model && static_cast<std::size_t>(pr) < cockpit->controls.size())
            execute(plan_input(cockpit->controls[static_cast<std::size_t>(pr)], *model,
                               i == 0 ? Channel::Primary : Channel::Secondary, Input::PushEnd,
                               settings.concentric_primary, s.lock.gazed_part(), read_dataref, nullptr, 1.0,
                               settings.detent_steps));
        pr = -1;
    }
}

void Controller::Impl::release_all() {
    for (Source& s : src) release_pressed(s);
}

void Controller::Impl::setup_dynamic() {
    release_dynamic();
    const auto& refs = cockpit->dynamic_refs;
    dyn_readers.assign(refs.size(), {});
    cmd_state = std::make_unique<double[]>(refs.size());
    dyn_values.assign(refs.size(), 0.0);
    int commands = 0, missing = 0;
    for (std::size_t i = 0; i < refs.size(); ++i) {
        auto& r = dyn_readers[i];
        if (refs[i].is_command) {
            // Pass-through handler (runs before X-Plane's own) that only records the state.
            r.cmd = XPLMFindCommand(refs[i].name.c_str());
            if (r.cmd) {
                XPLMRegisterCommandHandler(r.cmd, cmd_state_cb, 1, &cmd_state[i]);
                ++commands;
            } else {
                ++missing;
            }
            continue;
        }
        r.ref = XPLMFindDataRef(refs[i].name.c_str());
        r.types = r.ref ? XPLMGetDataRefTypes(r.ref) : 0;
        r.index = refs[i].index;
        if (!r.ref) ++missing;
    }
    dyn_missing = missing;
    dyn_retry_at = XPLMGetElapsedTime() + 2.0f;
    {
        std::string names;
        int listed = 0;
        for (std::size_t i = 0; i < refs.size() && listed < 10; ++i)
            if (!dyn_readers[i].ref && !dyn_readers[i].cmd) {
                names += (listed++ ? ", " : "") + refs[i].to_string();
            }
        if (!names.empty()) log("moving parts: not found yet: {}{}", names, missing > 10 ? ", ..." : "");
    }
    log("moving parts: {} dynamic parts driven by {} datarefs/commands ({} commands tracked, {} not found yet)",
        cockpit->dynamic_parts.size(), refs.size(), commands, missing);
}

void Controller::Impl::release_dynamic() {
    for (std::size_t i = 0; i < dyn_readers.size(); ++i)
        if (dyn_readers[i].cmd) XPLMUnregisterCommandHandler(dyn_readers[i].cmd, cmd_state_cb, 1, &cmd_state[i]);
    dyn_readers.clear();
    dyn_values.clear();
    dyn_missing = 0;
}

void Controller::Impl::read_dynamic() {
    // Aircraft plugins (xlua, SASL) may create their datarefs/commands after our cockpit build:
    // look up the missing ones again every 2 s until all are found.
    if (dyn_missing > 0 && XPLMGetElapsedTime() >= dyn_retry_at) {
        dyn_retry_at = XPLMGetElapsedTime() + 2.0f;
        int found = 0;
        const auto& refs = cockpit->dynamic_refs;
        for (std::size_t i = 0; i < dyn_readers.size(); ++i) {
            auto& r = dyn_readers[i];
            if (refs[i].is_command && !r.cmd) {
                if ((r.cmd = XPLMFindCommand(refs[i].name.c_str()))) {
                    XPLMRegisterCommandHandler(r.cmd, cmd_state_cb, 1, &cmd_state[i]);
                    ++found;
                }
            } else if (!refs[i].is_command && !r.ref) {
                if ((r.ref = XPLMFindDataRef(refs[i].name.c_str()))) {
                    r.types = XPLMGetDataRefTypes(r.ref);
                    ++found;
                }
            }
        }
        if (found > 0) {
            dyn_missing -= found;
            log("moving parts: {} more inputs found ({} still missing)", found, dyn_missing);
        }
    }
    for (std::size_t i = 0; i < dyn_readers.size(); ++i) {
        const auto& r = dyn_readers[i];
        double v = 0;
        if (r.cmd) {
            v = cmd_state[i];
        } else if (r.ref) {
            if (r.index >= 0) {
                if (r.types & xplmType_FloatArray) {
                    float f = 0;
                    if (XPLMGetDatavf(r.ref, &f, r.index, 1) == 1) v = f;
                } else if (r.types & xplmType_IntArray) {
                    int n = 0;
                    if (XPLMGetDatavi(r.ref, &n, r.index, 1) == 1) v = n;
                }
            } else if (r.types & xplmType_Double) {
                v = XPLMGetDatad(r.ref);
            } else if (r.types & xplmType_Float) {
                v = XPLMGetDataf(r.ref);
            } else if (r.types & xplmType_Int) {
                v = XPLMGetDatai(r.ref);
            }
        }
        dyn_values[i] = v;
    }
}

int Controller::Impl::cmd_state_cb(XPLMCommandRef, XPLMCommandPhase phase, void* refcon) {
    *static_cast<double*>(refcon) = phase == xplm_CommandEnd ? 0.0 : 1.0;
    return 1; // let X-Plane and everyone else handle the command as usual
}

void Controller::Impl::load_settings() {
    const fs::path path = plugin_dir / "settings.json";
    Settings fresh;
    std::error_code ec;
    if (!fs::exists(path, ec)) {
        std::ofstream(path, std::ios::binary) << settings_json(fresh);
        log("settings: wrote defaults to {}", path.string());
    } else if (auto text = read_text_file(path)) {
        std::vector<std::string> warnings;
        if (!parse_settings(*text, fresh, warnings)) fresh = Settings{};
        for (const auto& w : warnings) log("{}", w);
        log("settings: loaded {}", path.string());
    } else {
        log("settings: cannot read {}, using defaults", path.string());
    }
    // Reference copy with every key and its default (new keys appear here after updates).
    std::ofstream(plugin_dir / "settings.defaults.json", std::ios::binary) << settings_json(Settings{});
    settings = fresh; // resolver and lock keep pointing at this object
}

void Controller::Impl::on_setting_changed(const ClickResult& r) {
    const double now = XPLMGetElapsedTime();
    std::string value;
    for (const auto& row : setting_rows())
        if (row.key == r.key) value = row_value_text(settings, row);
    log("settings: {} = {} (settings window){}", r.key, value,
        r.cockpit ? ", rebuilding the cockpit" : r.rebuild ? ", rebuilding overlays" : "");
    if (r.key == "enabled" && !settings.enabled) {
        release_pressed(gz());
        gz().lock.unlock();
        log_lock_change(gz(), "targeting off");
    }
    if (r.key == "xr_pointers" && !settings.xr_pointers)
        for (std::size_t i = kLeft; i <= kRight; ++i) {
            release_pressed(src[i]);
            src[i].lock.unlock();
            log_lock_change(src[i], "controller targeting off");
        }
    if (r.key == "mode") {
        gz().lock.unlock();
        log_lock_change(gz(), "mode change");
    }
    save_due = now + 1.0; // after a burst of clicks: one write
    if (r.cockpit) rebuild_due = now + 0.8;
    else if (r.rebuild) overlay_due = now + 0.8;
    update_menu();
}

void Controller::Impl::tick_settings(double now) {
    if (save_due >= 0 && now >= save_due) {
        save_due = -1;
        const fs::path path = plugin_dir / "settings.json";
        const auto text = read_text_file(path);
        std::ofstream out(path, std::ios::binary);
        out << merge_settings_text(text ? *text : std::string(), settings);
        if (out) log("settings: saved {}", path.string());
        else log("settings: cannot write {}", path.string());
    }
    if (profile_save_due >= 0 && now >= profile_save_due) {
        profile_save_due = -1;
        save_profile_entry();
    }
    if (rebuild_due >= 0 && now >= rebuild_due) {
        rebuild_due = -1;
        overlay_due = -1; // the full rebuild writes the overlays too
        if (last_model && !pending_model) pending_model = last_model; // like vrknob/reload, keeps the settings
    }
    if (overlay_due >= 0 && now >= overlay_due) start_overlay_build();
}

void Controller::Impl::start_overlay_build() {
    // A full rebuild that is queued or running writes the overlays with the current settings anyway.
    if (pending_model || (rebuild_due >= 0)) {
        overlay_due = -1;
        return;
    }
    if (!cockpit || !model || !assets_ok) {
        overlay_due = -1;
        return;
    }
    if (pending.valid()) return; // a build is still running: try again next frame
    overlay_due = -1;
    ++generation; // unique folder (X-Plane caches objects by path); a newer build wins
    const std::string sub = std::format("g{}", generation);
    pending = std::async(std::launch::async, prepare_overlays, generation, std::make_shared<const Cockpit>(*cockpit),
                         model, settings, assets_root / sub, assets_root_rel + "/" + sub,
                         std::exchange(stale_dirs, {}));
}

void Controller::Impl::toggle_editor() {
    if (!editor_window) return;
    if (editor_window->is_open()) {
        editor_window->close();
        return;
    }
    if (!cockpit || !model) {
        log("EDIT: no aircraft cockpit yet");
        return;
    }
    // The control the last-used source works on, else the gaze focus, else the last gaze focus.
    const Source& used = src[info_source];
    int target = used.target() >= 0 ? used.target() : gz().target() >= 0 ? gz().target() : last_focus;
    // A control that is switched off for this source is never in focus: edit it when it is looked at.
    if (!used.lock.locked() && used.resolver && (used.hand() ? used.valid : targeting()))
        if (const int any = used.resolver->looked_at(used.ray);
            any >= 0 && !responds(cockpit->controls[static_cast<std::size_t>(any)].config, cockpit->gaze_only_selected,
                                  used.hand() ? TargetedBy::Hands : TargetedBy::Gaze))
            target = any;
    if (target < 0 || static_cast<std::size_t>(target) >= cockpit->controls.size()) {
        log("EDIT: look at a control first");
        return;
    }
    editor_window->open(open_editor(*cockpit, *model, target), vr_enabled.geti() != 0);
}

void Controller::Impl::on_editor_changed(const EditorClick& r) {
    const ControlEditor& ed = editor_window->editor();
    if (ed.add && r.action == EditorAction::Remove) return delete_added(ed);
    if (ed.add && r.action == EditorAction::Rename) return rename_added(ed, r.text);
    apply_entry(editor_entry(ed), r.rebuild);
}

void Controller::Impl::add_control() {
    if (!cockpit || !model || !last_model) {
        log("ADD: no aircraft cockpit yet");
        return;
    }
    // Where the gaze (eyes or head) meets the cockpit: the visible surface (past the near zone: own
    // seat), else a hotspot.
    const Ray r = current_gaze_ray();
    const Ray past_near{r.origin + r.dir * settings.occlusion_near_m, r.dir};
    std::optional<Vec3> at;
    if (const auto h = cockpit->scene.raycast(past_near)) at = past_near.origin + past_near.dir * h->t;
    else if (gz().focus.hit) at = *gz().focus.hit;
    if (!at) {
        log("ADD: look at a panel (the gaze meets no cockpit surface)");
        return;
    }
    std::string label;
    for (int n = 1; label.empty(); ++n) {
        const std::string l = std::format("Added {}", n);
        if (std::none_of(cockpit->controls.begin(), cockpit->controls.end(), [&](const Control& c) { return c.label == l; }))
            label = l;
    }
    ProfileEntry e;
    e.label = label;
    e.match = kAddedMatch;
    e.add = AddedControl{{at->x, at->y, at->z}, 0};
    if (!pending_entries.empty()) save_profile_entry();
    if (!write_profile([&](const std::string& text, const std::string& about) {
            return upsert_profile_entry(text, e, about);
        }))
        return;
    log("ADD control \"{}\" at ({:.4f}, {:.4f}, {:.4f}); bind its inputs in the editor", label, at->x, at->y, at->z);
    if (editor_window) editor_window->close();
    edit_after_build = label;
    pending_model = last_model; // rebuild with the new control, then open its editor
}

void Controller::Impl::delete_added(const ControlEditor& ed) {
    if (!pending_entries.empty()) save_profile_entry();
    write_profile([&](const std::string& text, const std::string&) {
        return remove_profile_entry(text, ed.label, std::string(kAddedMatch), "").value_or(text);
    });
    log("EDIT added control \"{}\" deleted", ed.label);
    editor_window->close();
    pending_model = last_model;
}

void Controller::Impl::rename_added(const ControlEditor& ed, const std::string& label) {
    if (std::any_of(cockpit->controls.begin(), cockpit->controls.end(), [&](const Control& c) { return c.label == label; })) {
        log("EDIT: a control named \"{}\" exists already", label);
        return;
    }
    if (!pending_entries.empty()) save_profile_entry();
    ProfileEntry e = editor_entry(ed);
    write_profile([&](const std::string& text, const std::string& about) {
        const std::string without = remove_profile_entry(text, ed.label, std::string(kAddedMatch), "").value_or(text);
        e.label = label;
        return upsert_profile_entry(without, e, about);
    });
    log("EDIT added control \"{}\" renamed to \"{}\"", ed.label, label);
    editor_window->close();
    edit_after_build = label;
    pending_model = last_model;
}

void Controller::Impl::apply_entry(const ProfileEntry& entry, bool rebuild, bool quiet) {
    // Apply to the live controls the entry selects, so the change can be tried at once.
    int n = 0;
    if (cockpit)
        for (auto& c : cockpit->controls)
            if (entry_selects(entry, c)) {
                c.config = entry.config;
                c.config.from_profile = !config_is_default(entry.config);
                ++n;
            }
    if (!quiet) {
        log("EDIT \"{}\": {} ({} control{})", entry.label, profile_entry_text(entry), n, n == 1 ? "" : "s");
        if (cockpit) apply_groups(*cockpit, cockpit->group_names); // "group" may have changed
    }
    auto same = [&](const ProfileEntry& e) {
        return e.label == entry.label && e.match == entry.match && e.object == entry.object;
    };
    std::erase_if(pending_entries, same);
    pending_entries.push_back(entry);
    profile_save_due = XPLMGetElapsedTime() + 1.0; // one write after a burst of clicks
    if (rebuild) profile_rebuild = true;
}

void Controller::Impl::on_list_action(const ListClick& r) {
    if (!cockpit || !model) return;
    if (r.action == ListAction::GroupRename) {
        if (r.group < 0 || static_cast<std::size_t>(r.group) >= cockpit->groups.size()) return;
        const ControlGroup& g = cockpit->groups[static_cast<std::size_t>(r.group)];
        if (g.auto_title.empty()) {
            log("EDIT group \"{}\": created by a control's \"group\" setting; rename it there", g.title());
            return;
        }
        const std::string auto_title = g.auto_title, name = r.text;
        auto names = cockpit->group_names;
        if (name.empty() || name == auto_title) names.erase(auto_title);
        else names[auto_title] = name;
        apply_groups(*cockpit, names);
        write_profile([&](const std::string& text, const std::string& about) {
            return set_group_name(text, auto_title, name, about);
        });
        log("EDIT group \"{}\" renamed to \"{}\"", auto_title, name);
        return;
    }
    if (r.action == ListAction::GazeMode) {
        cockpit->gaze_only_selected = r.on;
        if (editor_window) editor_window->editor().gaze_only_selected = r.on;
        write_profile([&](const std::string& text, const std::string& about) {
            return set_gaze_only_selected(text, r.on, about);
        });
        log("EDIT gaze: {}", r.on ? "only selected controls" : "all controls");
        return;
    }
    const bool all_gaze = r.action == ListAction::GazeAll || r.action == ListAction::GroupGazeAll;
    if (all_gaze || r.action == ListAction::HandsAll || r.action == ListAction::GroupHandsAll) {
        for (int c : r.controls) {
            ProfileEntry e = control_entry(*cockpit, c);
            const bool ignored = e.config.ignore;
            set_responds(e.config, cockpit->gaze_only_selected, all_gaze ? TargetedBy::Gaze : TargetedBy::Hands, r.on);
            apply_entry(e, e.config.ignore != ignored, true);
            if (edited_control() == c) editor_window->editor().config = e.config;
        }
        log("EDIT {} {} for {} control{} (control list)", all_gaze ? "gaze" : "hands", r.on ? "on" : "off",
            r.controls.size(), r.controls.size() == 1 ? "" : "s");
        return;
    }
    if (r.control < 0 || static_cast<std::size_t>(r.control) >= cockpit->controls.size()) return;
    const bool vr = vr_enabled.geti() != 0;
    if (r.action == ListAction::Edit) {
        editor_window->open(open_editor(*cockpit, *model, r.control), vr);
        return;
    }
    ProfileEntry e = control_entry(*cockpit, r.control);
    bool rebuild = false;
    if (r.action == ListAction::Gaze || r.action == ListAction::Hands) {
        const bool ignored = e.config.ignore;
        set_responds(e.config, cockpit->gaze_only_selected,
                     r.action == ListAction::Gaze ? TargetedBy::Gaze : TargetedBy::Hands, r.on);
        rebuild = e.config.ignore != ignored;
    } else if (r.action == ListAction::Reset) {
        rebuild = e.config.ignore;
        e.config = {};
    } else {
        return;
    }
    apply_entry(e, rebuild);
    if (edited_control() == r.control) { // keep an open editor on the same control in step
        editor_window->editor().config = e.config;
    }
}

void Controller::Impl::save_profile_entry() {
    if (pending_entries.empty() || !last_model) return;
    if (write_profile([&](const std::string& text, const std::string& about) {
            return upsert_profile_entries(text, pending_entries, about);
        }))
        log("profile: saved {} entr{}", pending_entries.size(), pending_entries.size() == 1 ? "y" : "ies");
    pending_entries.clear();
    if (profile_rebuild) {
        profile_rebuild = false;
        if (!pending_model) pending_model = last_model; // "ignore" changes the gaze targets
    }
}

bool Controller::Impl::write_profile(
    const std::function<std::string(const std::string&, const std::string&)>& change) {
    if (!last_model) return false;
    const ProfileChoice files =
        choose_profile(plugin_dir, last_model->acf_path.stem().string(), last_model->acf.identity);
    const fs::path& path = files.own; // the community profile is never written
    std::error_code ec;
    fs::create_directories(path.parent_path(), ec);
    auto old = read_text_file(path);
    if (old) { // keep the hand-written original once: the writer drops comments and reformats
        const fs::path bak = fs::path(path.string() + ".bak");
        if (!fs::exists(bak, ec)) fs::copy_file(path, bak, ec);
    } else if (files.seed && (old = read_text_file(*files.seed))) {
        // First edit of an aircraft with a community profile: the own file starts as its copy.
        log("profile: {} starts as a copy of community/{}", path.filename().string(),
            files.seed->filename().string());
    } else if (path.stem().string() != last_model->acf_path.stem().string()) {
        log("profile: {}.json belongs to another aircraft; this one gets {}", last_model->acf_path.stem().string(),
            path.filename().string());
    }
    const std::string about =
        "VRKnob profile for " + last_model->acf_path.filename().string() + ", edited in the sim. See profiles/README.md.";
    const std::string text = set_profile_aircraft(change(old ? *old : std::string(), about), last_model->acf.identity);
    std::ofstream out(path, std::ios::binary);
    out << text;
    if (!out) {
        log("profile: cannot write {}", path.string());
        return false;
    }
    log("profile: wrote {}", path.string());
    return true;
}

void Controller::Impl::write_snapshot() {
    if (!last_model) {
        log("snapshot: no aircraft loaded");
        return;
    }
    Snapshot snap;
    snap.version = full_version();
    snap.acf = last_model->acf_path.generic_string();
    snap.head = std::array<double, 5>{head_x.get(), head_y.get(), head_z.get(), head_psi.get(), head_the.get()};
    if (eye_gaze.eyes()) {
        const auto [gpsi, gthe] = heading_pitch(gz().ray.dir);
        snap.gaze = std::array<double, 2>{gpsi, gthe};
    }
    for (const auto& d : referenced_datarefs(*last_model)) {
        if (XPLMFindDataRef(d.name.c_str())) snap.values[d.to_string()] = read_dataref(d);
        else snap.missing.push_back(d.to_string());
    }
    const auto t = std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now());
    const fs::path path = plugin_dir / "diagnostics" /
                          std::format("{}_{:%Y%m%d-%H%M%S}.txt", last_model->acf_path.stem().string(), t);
    std::error_code ec;
    fs::create_directories(path.parent_path(), ec);
    std::ofstream out(path, std::ios::binary);
    out << snapshot_text(snap);
    if (!out) {
        log("snapshot: cannot write {}", path.string());
        return;
    }
    log("snapshot: wrote {} ({} datarefs, {} missing; head {:.4f} {:.4f} {:.4f} {:.2f} {:.2f}; focus #{})",
        path.string(), snap.values.size(), snap.missing.size(), (*snap.head)[0], (*snap.head)[1], (*snap.head)[2],
        (*snap.head)[3], (*snap.head)[4], gz().focus.control);
}

void Controller::Impl::check_profile_refs() {
    // Commands and datarefs named in the profile must exist; say so once at load.
    std::vector<std::string> missing;
    for (const auto& c : cockpit->controls) {
        if (!c.config.from_profile) continue;
        for (const auto& b : c.config.inputs) {
            std::string name;
            bool ok = true;
            if (b.kind == InputBinding::Kind::Command) {
                name = b.command;
                ok = XPLMFindCommand(name.c_str()) != nullptr;
            } else if (b.kind != InputBinding::Kind::Default && b.kind != InputBinding::Kind::None) {
                name = b.dataref.to_string();
                ok = XPLMFindDataRef(b.dataref.name.c_str()) != nullptr;
            }
            if (!ok && std::find(missing.begin(), missing.end(), name) == missing.end()) {
                missing.push_back(name);
                log("profile: \"{}\" ({}) does not exist (yet; aircraft plugins may create it later)", name, c.label);
            }
        }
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
    auto slot_note = [](const Control& c, Channel ch, Input in) -> std::string {
        const auto& b = c.config.inputs[static_cast<std::size_t>(input_slot(ch, in))];
        if (b.kind == InputBinding::Kind::None) return " [profile: none]";
        if (b.kind == InputBinding::Kind::Command) return " [profile: " + b.command + "]";
        if (b.kind == InputBinding::Kind::Flip) return " [profile: flip by " + b.dataref.to_string() + "]";
        if (b.kind != InputBinding::Kind::Default) return " [profile: " + b.dataref.to_string() + "]";
        return {};
    };
    // The source shown: the last one used while it has a target, else a locked one, else the gaze
    // focus, else a controller's.
    std::size_t si = info_source;
    if (src[si].target() < 0 || (!src[si].lock.locked() && any_locked())) {
        for (std::size_t i = 0; i < src.size(); ++i)
            if (src[i].lock.locked()) {
                si = i;
                break;
            }
        if (!src[si].lock.locked()) {
            si = kGaze;
            for (std::size_t i = 0; i < src.size() && src[si].focus.control < 0; ++i) si = i;
        }
    }
    const Source& so = src[si];
    const int shown = so.target();
    const bool visible = settings.info_window && cockpit && model && shown >= 0;
    if (window && XPLMGetWindowIsVisible(window) != (visible ? 1 : 0)) XPLMSetWindowIsVisible(window, visible);
    info.clear();
    if (!visible) return;
    const Control& c = cockpit->controls[static_cast<std::size_t>(shown)];
    const std::array<float, 3> white{1, 1, 1}, blue{0.55f, 0.8f, 1.0f}, grey{0.7f, 0.7f, 0.7f};
    const std::string who = so.hand() ? std::format("{} controller: ", so.name) : std::string{};
    if (so.lock.locked())
        info.push_back({blue, std::format("{}LOCKED  {:.1f} s", who, so.lock.remaining(now))});
    else
        info.push_back({grey, who + (!so.hand() && settings.mode == TargetingMode::PushToLock
                                         ? "target (release hold to lock)"
                                         : "focus (turn or push to lock)")});
    std::string label = c.label;
    if (label.size() > 60) label = label.substr(0, 57) + "...";
    info.push_back({white, label});
    const int gp = so.target_part();
    if (edited_control() == shown) info.push_back({blue, "EDITING (vrknob/edit or close to finish)"});
    auto line = [&](const char* name, Channel ch, Input in) {
        if (c.config.swap) ch = ch == Channel::Primary ? Channel::Secondary : Channel::Primary;
        const int p = select_part(c, ch, in, settings.concentric_primary, gp);
        std::string note = slot_note(c, ch, in);
        if (in == Input::Cw && c.config.invert) note += " [inverted]";
        if (c.config.swap) note += " [swapped]";
        if (p >= 0 || !note.empty())
            info.push_back({grey, std::format("{}: {}{}", name, p >= 0 ? part_text(c, p) : std::string("-"), note)});
    };
    line("turn ", Channel::Primary, Input::Cw);
    line("turn2", Channel::Secondary, Input::Cw);
    // Buttons: model mapping, or the profile binding.
    const auto map = button_map(c, *model);
    for (std::size_t b = 0; b < 4; ++b) {
        const auto& bind = c.config.inputs[static_cast<std::size_t>(button_slot(static_cast<Button>(b)))];
        std::string what;
        if (bind.kind == InputBinding::Kind::None) what = "- [profile: none]";
        else if (bind.kind == InputBinding::Kind::Command) what = bind.command + " [profile]";
        else if (bind.kind == InputBinding::Kind::Flip) what = "flip by " + bind.dataref.to_string() + " [profile]";
        else if (bind.kind != InputBinding::Kind::Default) what = bind.dataref.to_string() + " [profile]";
        else if (map[b].part >= 0) what = map[b].text;
        if (!what.empty()) info.push_back({grey, std::format("{}: {}", kButtonNames[b], what)});
    }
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
    case 1: return self.gz().focus.control;
    case 2: return self.gz().lock.locked() ? 1 : 0;
    default: return 0;
    }
}

float Controller::Impl::status_float(void* refcon) {
    const auto* s = static_cast<const StatusRef*>(refcon);
    return static_cast<float>(s->impl->gz().lock.remaining(XPLMGetElapsedTime()));
}

int Controller::Impl::command_cb(XPLMCommandRef cmd, XPLMCommandPhase phase, void* refcon) {
    auto* self = static_cast<Impl*>(refcon);
    for (const auto& ic : self->input_cmds) {
        if (ic.ref != cmd) continue;
        Source& so = self->gz();
        if (ic.button >= 0) {
            if (phase == xplm_CommandBegin) self->handle_button(so, ic.button, true);
            if (phase == xplm_CommandEnd) self->handle_button(so, ic.button, false);
            return 0;
        }
        self->trace_turn(so, (ic.channel == Channel::Primary ? 0 : 2) + (ic.turn == Input::Cw ? 0 : 1), phase);
        // Turns go through the channel's encoder filter (debounce, reverse jitter,
        // acceleration, auto-repeat while held).
        auto& f = so.filters[ic.channel == Channel::Primary ? 0 : 1];
        const double now = XPLMGetElapsedTime();
        const EncoderParams p = self->target_encoder_params(so);
        // Switches: the turn press holds the command until release (spring-loaded switches).
        if ((self->settings.turn_holds_switches || phase != xplm_CommandBegin) &&
            self->held_turn(so, ic.channel, ic.turn, phase))
            return 0;
        if (phase == xplm_CommandBegin) {
            const char* why = nullptr;
            if (f.click(now, ic.turn == Input::Cw, p, &why) > 0) self->handle_input(so, ic.channel, ic.turn);
            else if (why)
                log("{}INPUT {}{} dropped ({}; bounce_max_s={:g}, bounce_ratio={:g}, reverse_window_s={:g})",
                    so.prefix, to_string(ic.turn), ic.channel == Channel::Primary ? "" : "2", why, p.bounce_max_s,
                    p.bounce_ratio, p.reverse_window_s);
            // else: acceleration is driving the knob (tick_encoders)
        } else if (phase == xplm_CommandEnd) {
            f.release();
        }
        return 0; // handled; nothing else needs our commands
    }
    if (cmd == self->cmd_hold) {
        if (phase == xplm_CommandBegin) {
            self->hold = true;
            if (self->settings.mode == TargetingMode::PushToLock) {
                self->gz().lock.hold_pressed();
                self->log_lock_change(self->gz(), "hold pressed");
            }
        }
        if (phase == xplm_CommandEnd) {
            self->hold = false;
            if (self->settings.mode == TargetingMode::PushToLock && self->settings.enabled) {
                if (!self->gz().lock.hold_released(XPLMGetElapsedTime(), self->gz().focus.control,
                                                   self->gz().focus.part))
                    log("HOLD released: nothing in focus");
                self->log_lock_change(self->gz(), "hold released");
            }
        }
        return 1;
    }
    if (phase != xplm_CommandBegin) return 1;
    if (cmd == self->cmd_trace) {
        self->settings.encoder_trace = !self->settings.encoder_trace;
        log("ENC trace {} (t in ms since plugin start, f = frame number)", self->settings.encoder_trace ? "on" : "off");
        self->update_menu();
        return 1;
    }
    for (int k = 0; k < static_cast<int>(self->cmd_learn.size()); ++k)
        if (cmd == self->cmd_learn[static_cast<std::size_t>(k)]) {
            if (!self->axis_values) {
                log("AXIS learn: sim/joystick/joystick_axis_values not available");
                return 1;
            }
            const int n = XPLMGetDatavf(self->axis_values, nullptr, 0, 0);
            self->learn_base.assign(static_cast<std::size_t>(std::max(n, 0)), 0.5f);
            if (n > 0) XPLMGetDatavf(self->axis_values, self->learn_base.data(), 0, n);
            self->learning = k;
            self->learn_until = XPLMGetElapsedTime() + 10.0f;
            self->gz().axis_steppers[static_cast<std::size_t>(k)].reset();
            log("AXIS learn {}: move the stick for {} now (fully to one side)", kAxisKeys[static_cast<std::size_t>(k)],
                k ? "cw2/ccw2" : "cw/ccw");
            return 1;
        }
    if (cmd == self->cmd_mark) {
        log("ENC {:.1f} f={} MARK {}", self->trace_ms(), XPLMGetCycleNumber(), ++self->trace_mark);
        return 1;
    }
    if (cmd == self->cmd_edit_all) {
        if (self->list_window) self->list_window->toggle(self->vr_enabled.geti() != 0);
        return 1;
    }
    if (cmd == self->cmd_edit) {
        self->toggle_editor();
        return 1;
    }
    if (cmd == self->cmd_settings) {
        if (self->settings_window) self->settings_window->toggle(self->vr_enabled.geti() != 0);
        return 1;
    }
    if (cmd == self->cmd_snapshot) {
        self->write_snapshot();
        return 1;
    }
    if (cmd == self->cmd_add) {
        self->add_control();
        return 1;
    }
    if (cmd == self->cmd_reload) {
        log("reload: settings and profile");
        self->load_settings();
        self->pending_model = self->last_model; // rebuilt in the next pre-flight-model loop
        self->update_menu();
        return 1;
    }
    if (cmd == self->cmd_toggle) {
        self->settings.enabled = !self->settings.enabled;
        log("gaze targeting {}", self->settings.enabled ? "on" : "off");
        if (!self->settings.enabled) {
            self->release_pressed(self->gz());
            self->gz().lock.unlock();
            self->log_lock_change(self->gz(), "targeting off");
        }
    } else if (cmd == self->cmd_mode) {
        self->settings.mode = self->settings.mode == TargetingMode::Always ? TargetingMode::PushToLock
                                                                           : TargetingMode::Always;
        self->gz().lock.unlock();
        self->log_lock_change(self->gz(), "mode change");
        log("targeting mode: {}",
            self->settings.mode == TargetingMode::Always ? "always on" : "push-to-lock (hold vrknob/hold)");
    }
    self->update_menu();
    return 1;
}

float Controller::Impl::pre_cb(float, float, int, void* refcon) {
    auto* self = static_cast<Impl*>(refcon);
    self->tick_settings(XPLMGetElapsedTime());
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
void Controller::on_vr_changed(bool entering) {
    impl_->place_window(entering);
    if (impl_->settings_window) impl_->settings_window->place(entering);
    if (impl_->editor_window) impl_->editor_window->place(entering);
    if (impl_->list_window) impl_->list_window->place(entering);
}

void Controller::set_model(std::shared_ptr<const AircraftModel> model) {
    impl_->pending_model = std::move(model);
}

} // namespace vrknob::xp
