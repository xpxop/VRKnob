// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop

#include "vrknob/settings_ui.h"
#include "vrknob/xr_mapping.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <tuple>

namespace vrknob {

namespace {

template <class T> SettingRow number(const char* key, const char* group, const char* label, const char* help,
                                     T Settings::* m, double step, double lo, double hi, bool rebuild = false) {
    SettingRow r;
    r.key = key, r.group = group, r.label = label, r.help = help, r.kind = RowKind::Number;
    r.step = step, r.min = lo, r.max = hi, r.rebuild = rebuild;
    r.get = [m](const Settings& s) { return static_cast<double>(s.*m); };
    r.set = [m](Settings& s, double v) { s.*m = static_cast<T>(v); };
    return r;
}

SettingRow boolean(const char* key, const char* group, const char* label, const char* help, bool Settings::* m,
                   bool rebuild = false) {
    SettingRow r;
    r.key = key, r.group = group, r.label = label, r.help = help, r.kind = RowKind::Bool, r.rebuild = rebuild;
    r.get = [m](const Settings& s) { return s.*m ? 1.0 : 0.0; };
    r.set = [m](Settings& s, double v) { s.*m = v != 0; };
    return r;
}

template <class E> SettingRow choice(const char* key, const char* group, const std::string& label,
                                     const std::string& help, E Settings::* m, std::vector<std::pair<E, const char*>> names,
                                     bool rebuild = false) {
    SettingRow r;
    r.key = key, r.group = group, r.label = label, r.help = help, r.kind = RowKind::Choice, r.rebuild = rebuild;
    for (const auto& [e, n] : names) r.choices.emplace_back(n);
    r.get = [m, names](const Settings& s) {
        for (std::size_t i = 0; i < names.size(); ++i)
            if (names[i].first == s.*m) return static_cast<double>(i);
        return 0.0;
    };
    r.set = [m, names](Settings& s, double v) {
        const auto i = static_cast<std::size_t>(std::clamp<double>(v, 0, static_cast<double>(names.size() - 1)));
        s.*m = names[i].first;
    };
    return r;
}

int preset_index(const Rgba& c) {
    const auto& p = color_presets();
    for (std::size_t i = 0; i < p.size(); ++i)
        if (std::abs(p[i].r - c.r) < 0.005f && std::abs(p[i].g - c.g) < 0.005f && std::abs(p[i].b - c.b) < 0.005f)
            return static_cast<int>(i);
    return -1;
}

/// Access to a value inside Settings (a member, or a member of the look being edited).
template <class T> using Access = std::function<T&(Settings&)>;
template <class T> const T& cget(const Access<T>& a, const Settings& s) { return a(const_cast<Settings&>(s)); }

/// Colour preset row (get/set = preset index, -1 = custom) plus its alpha row.
void color(std::vector<SettingRow>& rows, const std::string& key, const char* group, const std::string& label,
           const char* help, Access<Rgba> m, std::function<bool(const Settings&)> shown = {}) {
    SettingRow r;
    r.key = key, r.group = group, r.label = label, r.help = help, r.kind = RowKind::Color, r.rebuild = true;
    r.shown = shown;
    r.get = [m](const Settings& s) { return static_cast<double>(preset_index(cget(m, s))); };
    r.set = [m](Settings& s, double v) {
        const auto& p = color_presets();
        if (v < 0 || v >= static_cast<double>(p.size())) return;
        const auto& c = p[static_cast<std::size_t>(v)];
        Rgba& x = m(s);
        x.r = c.r, x.g = c.g, x.b = c.b;
    };
    rows.push_back(std::move(r));
    SettingRow a;
    a.key = key + ".a", a.group = group, a.label = label + " opacity (darkens only)";
    a.help = "X-Plane 12 can't draw plugin objects see-through: lower values only darken the colour.";
    a.kind = RowKind::Number, a.step = 0.05, a.min = 0, a.max = 1, a.rebuild = true, a.shown = std::move(shown);
    a.get = [m](const Settings& s) { return static_cast<double>(cget(m, s).a); };
    a.set = [m](Settings& s, double v) { m(s).a = static_cast<float>(v); };
    rows.push_back(std::move(a));
}
void color(std::vector<SettingRow>& rows, const char* key, const char* group, const char* label, const char* help,
           Rgba Settings::* m) {
    color(rows, key, group, label, help, Access<Rgba>([m](Settings& s) -> Rgba& { return s.*m; }));
}

/// The look rows of one look (global: flat keys; a source's own look: "<obj>.<key>").
/// `which` = Settings::highlight_edit value that shows them; `own` = its own-look switch.
void look_rows(std::vector<SettingRow>& rows, const char* group, int which, const char* obj,
               HighlightLook Settings::* look, bool Settings::* own) {
    const Access<HighlightLook> L = [look](Settings& s) -> HighlightLook& { return s.*look; };
    const auto active = [which, own](const Settings& s) { return s.highlight_edit == which && (!own || s.*own); };
    auto key = [obj](const char* inner, const char* flat) {
        return obj ? std::string(obj) + "." + inner : std::string(flat);
    };
    using Pred = std::function<bool(const HighlightLook&)>;
    auto when = [active, L](Pred uses) {
        return [active, L, uses](const Settings& s) { return active(s) && uses(cget(L, s)); };
    };
    auto look_pred = [L](Pred p) { return [L, p](const Settings& s) { return p(cget(L, s)); }; };
    auto num = [&](const char* inner, const char* label, const char* help, auto field, double step, double lo,
                   double hi, Pred uses, Pred enabled = {}) {
        SettingRow r;
        r.key = key(inner, inner), r.group = group, r.label = label, r.help = help, r.kind = RowKind::Number;
        r.step = step, r.min = lo, r.max = hi, r.rebuild = true;
        r.shown = when(uses);
        if (enabled) r.enabled = look_pred(enabled);
        r.get = [L, field](const Settings& s) { return static_cast<double>(cget(L, s).*field); };
        r.set = [L, field](Settings& s, double v) {
            using T = std::remove_reference_t<decltype(L(s).*field)>;
            L(s).*field = static_cast<T>(std::is_integral_v<T> ? std::round(v) : v);
        };
        rows.push_back(std::move(r));
    };
    auto flag = [&](const char* inner, const char* label, const char* help, bool HighlightLook::* field, Pred uses) {
        SettingRow r;
        r.key = key(inner, inner), r.group = group, r.label = label, r.help = help, r.kind = RowKind::Bool;
        r.rebuild = true, r.shown = when(uses);
        r.get = [L, field](const Settings& s) { return cget(L, s).*field ? 1.0 : 0.0; };
        r.set = [L, field](Settings& s, double v) { L(s).*field = v > 0.5; };
        rows.push_back(std::move(r));
    };
    auto pick = [&]<class E>(const char* inner, const char* label, const char* help, E HighlightLook::* field,
                             std::vector<const char*> names, Pred uses) {
        SettingRow r;
        r.key = key(inner, inner), r.group = group, r.label = label, r.help = help, r.kind = RowKind::Choice;
        r.rebuild = true, r.shown = when(uses);
        for (const char* n : names) r.choices.emplace_back(n);
        const double last = static_cast<double>(names.size() - 1);
        r.get = [L, field](const Settings& s) { return static_cast<double>(cget(L, s).*field); };
        r.set = [L, field, last](Settings& s, double v) { L(s).*field = static_cast<E>(static_cast<int>(std::clamp(v, 0.0, last))); };
        rows.push_back(std::move(r));
    };
    {
        SettingRow r;
        r.key = key("style", "highlight_style"), r.group = group, r.label = "  Style";
        r.help = "ring, brackets, dashed, dither, halo, light_dot (lights), dotted_shell, mesh, shell.";
        r.kind = RowKind::Choice, r.rebuild = true, r.shown = active;
        for (const char* n : highlight_style_names()) r.choices.emplace_back(n);
        r.get = [L](const Settings& s) { return static_cast<double>(cget(L, s).style); };
        r.set = [L](Settings& s, double v) {
            const double n = static_cast<double>(highlight_style_names().size() - 1);
            L(s).style = static_cast<HighlightStyle>(static_cast<int>(std::clamp(v, 0.0, n)));
        };
        rows.push_back(std::move(r));
    }
    color(rows, key("focus_color", "focus_color"), group, "  Focus colour", "Colour of the focused control's highlight.",
          Access<Rgba>([look](Settings& s) -> Rgba& { return (s.*look).focus_color; }), active);
    color(rows, key("locked_color", "locked_color"), group, "  Locked colour", "Colour of the locked control's highlight.",
          Access<Rgba>([look](Settings& s) -> Rgba& { return (s.*look).locked_color; }), active);
    const Pred facing = [](const HighlightLook& l) { return is_facing(l.style); };
    const Pred lined = [](const HighlightLook& l) { return is_lined(l.style); };
    const Pred relative = [](const HighlightLook& l) { return l.ring_size == RingSize::Relative; };
    const Pred absolute = [](const HighlightLook& l) { return l.ring_size == RingSize::Absolute; };
    pick("ring_size", "  Ring size", "relative: gap to each control's size; absolute: one diameter for every control.",
         &HighlightLook::ring_size, {"relative", "absolute"}, facing);
    num("ring_gap", "  Ring gap (x radius)",
        "Gap as a fraction of the control's radius (0.10 = 10 % larger); below 0 the ring shrinks into the control.",
        &HighlightLook::ring_gap, 0.02, -0.5, 2, facing, relative);
    num("ring_gap_min_mm", "  Ring gap min (mm)", "The gap is at least this wide (small knobs); not for a gap below 0.",
        &HighlightLook::ring_gap_min_mm, 0.5, 0, 20, facing, relative);
    num("ring_diameter_mm", "  Ring diameter (mm)", "Inner diameter of the ring, the same for every control.",
        &HighlightLook::ring_diameter_mm, 1, 3, 60, facing, absolute);
    num("ring_width_mm", "  Ring width (mm)", "Line width of the ring, the same for every control.",
        &HighlightLook::ring_width_mm, 0.1, 0.2, 10, lined);
    num("ring_locked_width", "  Locked width (x)", "The locked ring is this many times wider.",
        &HighlightLook::ring_locked_width, 0.25, 1, 5, lined);
    num("dither_cell_mm", "  Dither cell (mm)",
        "Checkerboard cell size; small cells look see-through (raise the ring width for a wider band).",
        &HighlightLook::dither_cell_mm, 0.1, 0.2, 5, [](const HighlightLook& l) { return l.style == HighlightStyle::Dither; });
    num("halo_dots", "  Halo lights", "Number of glow lights around the control; 1 = one glow on its centre.",
        &HighlightLook::halo_dots, 1, 1, 32, [](const HighlightLook& l) { return l.style == HighlightStyle::Halo; });
    pick("light_falloff", "  Halo falloff", "soft: bright centre fading out; flat: even disc with a soft edge.",
         &HighlightLook::light_falloff, {"soft", "flat"}, [](const HighlightLook& l) { return l.style == HighlightStyle::Halo; });
    num("light_size", "  Halo size (x)", "Size factor of the halo lights.", &HighlightLook::light_size, 0.1, 0.1, 10,
        [](const HighlightLook& l) { return l.style == HighlightStyle::Halo; });
    num("light_brightness", "  Halo brightness", "Alpha of the halo lights (0..1).", &HighlightLook::light_brightness,
        0.05, 0, 1, [](const HighlightLook& l) { return l.style == HighlightStyle::Halo; });
    const Pred light_dot = [](const HighlightLook& l) { return l.style == HighlightStyle::LightDot; };
    const Pred dotted = [](const HighlightLook& l) { return l.style == HighlightStyle::DottedShell; };
    num("light_dot_size", "  Light dot size (x)", "Size factor of the light dot (1 = about the ring size).",
        &HighlightLook::light_dot_size, 0.1, 0.1, 10, light_dot);
    num("light_dot_brightness", "  Light dot brightness", "Alpha of the light dot (0..1); low = faint tint.",
        &HighlightLook::light_dot_brightness, 0.05, 0, 1, light_dot);
    num("dot_size_mm", "  Dot size (mm)", "Diameter of each dot, the same on every control.",
        &HighlightLook::dot_size_mm, 0.5, 0.5, 20, dotted);
    num("dot_brightness", "  Dot brightness", "Alpha of the dots (0..1).", &HighlightLook::dot_brightness, 0.05, 0, 1,
        dotted);
    num("mesh_period_m", "  Mesh spacing (m)", "Grid spacing of the mesh highlight.", &HighlightLook::mesh_period_m,
        0.001, 0.002, 0.03, [](const HighlightLook& l) { return l.style == HighlightStyle::Mesh; });
    const Pred not_light = [](const HighlightLook& l) { return !is_light(l.style); };
    const Pred glow_on = [](const HighlightLook& l) { return l.glow; };
    flag("glow", "  Glow", "The highlight also lights itself: unchanged by day, glowing at night.",
         &HighlightLook::glow, not_light);
    num("glow_luminance", "  Glow luminance (nits)", "Brightness of the glow (GLOBAL_luminance); 0 = X-Plane's default.",
        &HighlightLook::glow_luminance, 100, 0, 10000, not_light, glow_on);
    const Pred any = [](const HighlightLook&) { return true; };
    const Pred flash_on = [](const HighlightLook& l) { return l.flashlight; };
    flag("flashlight", "  Flashlight", "A small light shining on the control (any style); shows at night, hardly by day.",
         &HighlightLook::flashlight, any);
    num("flashlight_size", "  Flashlight reach (x)", "Reach factor of the flashlight.", &HighlightLook::flashlight_size,
        0.1, 0.1, 10, any, flash_on);
    num("flashlight_brightness", "  Flashlight brightness", "Alpha of the flashlight (0..1).",
        &HighlightLook::flashlight_brightness, 0.05, 0, 1, any, flash_on);
}

/// Invert / deadzone / max steps/s / expo rows of an axis-like struct (AxisSettings, StickSettings),
/// keys "<key>.<field>".
template <class A>
void response_rows(std::vector<SettingRow>& rows, const std::string& k, const char* group, A Settings::* m,
                   const std::string& invert_label) {
    auto sub = [&](const char* name, const std::string& label, const std::string& help, RowKind kind, double step,
                   double lo, double hi, auto field) {
        SettingRow r;
        r.key = k + "." + name, r.group = group, r.label = label, r.help = help, r.kind = kind;
        r.step = step, r.min = lo, r.max = hi;
        r.get = [m, field](const Settings& s) { return static_cast<double>((s.*m).*field); };
        r.set = [m, field](Settings& s, double v) {
            using T = std::remove_reference_t<decltype((s.*m).*field)>;
            if constexpr (std::is_same_v<T, bool>) (s.*m).*field = v != 0;
            else (s.*m).*field = static_cast<T>(v);
        };
        rows.push_back(std::move(r));
    };
    sub("invert", invert_label, "Swap the directions.", RowKind::Bool, 1, 0, 1, &A::invert);
    sub("deadzone", "  deadzone", "Deflection (fraction of half the travel) that does nothing.", RowKind::Number,
        0.02, 0, 0.5, &A::deadzone);
    sub("max_rate_hz", "  max steps/s", "Steps per second at full deflection (at most one per frame).",
        RowKind::Number, 5, 1, 100, &A::max_rate_hz);
    sub("expo", "  expo", "0 = linear, 1 = cubic: finer control near the centre.", RowKind::Number, 0.1, 0, 1,
        &A::expo);
}

/// A joystick axis: learn button, axis number, response.
void axis(std::vector<SettingRow>& rows, const char* key, const char* group, const char* what,
          AxisSettings Settings::* m, const char* learn_command) {
    const std::string k = key, w = what;
    SettingRow learn;
    learn.key = k + ".learn", learn.group = group, learn.label = "Axis for " + w;
    learn.help = "Click, then move the stick fully to one side within 10 s (set the axis to \"none\" in X-Plane).";
    learn.kind = RowKind::Command, learn.command = learn_command;
    rows.push_back(std::move(learn));
    SettingRow index;
    index.key = k + ".index", index.group = group, index.label = "  axis number";
    index.help = "Index into sim/joystick/joystick_axis_values; -1 = off.";
    index.kind = RowKind::Number, index.step = 1, index.min = -1, index.max = 199;
    index.get = [m](const Settings& s) { return static_cast<double>((s.*m).index); };
    index.set = [m](Settings& s, double v) { (s.*m).index = static_cast<int>(v); };
    rows.push_back(std::move(index));
    response_rows(rows, k, group, m, "  invert");
}

/// A VR controller thumbstick direction: what it drives, then its response.
void stick_rows(std::vector<SettingRow>& rows, const char* key, const char* group, const char* what,
                const char* help, StickSettings Settings::* m) {
    static const std::vector<std::pair<StickAxis, const char*>> names{
        {StickAxis::None, "none"}, {StickAxis::Turn, "turn"}, {StickAxis::Turn2, "turn2"}};
    SettingRow r;
    r.key = std::string(key) + ".drives", r.group = group, r.label = what, r.help = help, r.kind = RowKind::Choice;
    for (const auto& [e, n] : names) r.choices.emplace_back(n);
    r.get = [m](const Settings& s) {
        for (std::size_t i = 0; i < names.size(); ++i)
            if (names[i].first == (s.*m).drives) return static_cast<double>(i);
        return 0.0;
    };
    r.set = [m](Settings& s, double v) {
        (s.*m).drives = names[static_cast<std::size_t>(std::clamp<double>(v, 0, static_cast<double>(names.size() - 1)))].first;
    };
    rows.push_back(std::move(r));
    response_rows(rows, key, group, m, "  invert");
}

std::vector<SettingRow> make_rows() {
    std::vector<SettingRow> r;
    const char* T = "Targeting";
    r.push_back(boolean("enabled", T, "Gaze targeting", "Master switch (also vrknob/toggle).", &Settings::enabled));
    r.push_back(choice("mode", T, "Mode",
                       "always: focus follows the gaze; push_to_lock: target while vrknob/hold is held.",
                       &Settings::mode,
                       {{TargetingMode::Always, "always"}, {TargetingMode::PushToLock, "push_to_lock"}}));
    r.push_back(number("lock_timeout_s", T, "Lock timeout (s)", "The lock ends this long after the last input.",
                       &Settings::lock_timeout_s, 0.1, 0.2, 10));
    r.push_back(number("cone_deg", T, "Cone (deg)", "Fallback: nearest control within this angle of the gaze.",
                       &Settings::cone_deg, 0.25, 0, 10));
    r.push_back(number("hysteresis_deg", T, "Hysteresis (deg)",
                       "A cone candidate must beat the focused control by this much.", &Settings::hysteresis_deg,
                       0.1, 0, 5));
    r.push_back(choice("concentric_primary", T, "Concentric primary",
                       "Which knob of a concentric pair cw/ccw turn (the other one gets cw2/ccw2).",
                       &Settings::concentric_primary,
                       {{ConcentricPrimary::Outer, "outer"},
                        {ConcentricPrimary::Inner, "inner"},
                        {ConcentricPrimary::Gazed, "gazed"}},
                       true));
    r.push_back(boolean("detent_steps", T, "Detent steps", "Levers with detents (flaps) move stop to stop.",
                        &Settings::detent_steps));
    r.push_back(boolean("turn_holds_switches", T, "Turns hold switches",
                        "cw/ccw on a switch hold its command while pressed (spring-loaded switches).",
                        &Settings::turn_holds_switches));

    const char* G = "Gaze";
    r.push_back(boolean("eye_tracking", G, "Eye tracking",
                        "VR: the gaze follows your eyes if the headset tracks them (OpenXR), else your head.",
                        &Settings::eye_tracking));
    r.push_back(number("eye_min_cutoff_hz", G, "  eye smoothing (Hz)",
                       "Lower: steadier gaze on a knob, but it follows slow eye moves later.",
                       &Settings::eye_min_cutoff_hz, 0.1, 0.1, 30));
    r.push_back(number("eye_beta", G, "  eye speed response",
                       "Higher: less lag when the eyes jump to another control.", &Settings::eye_beta, 0.5, 0, 50));
    r.push_back(number("eye_hold_s", G, "  blink hold (s)",
                       "While the eyes are lost (blink), the last eye direction is kept this long.",
                       &Settings::eye_hold_s, 0.05, 0, 2));
    r.push_back(number("occlusion_tolerance_m", G, "Occlusion tolerance (m)",
                       "A hotspot counts as visible if cockpit geometry is at most this much closer.",
                       &Settings::occlusion_tolerance_m, 0.005, 0, 0.2));
    r.push_back(number("occlusion_near_m", G, "Ignore geometry closer (m)",
                       "Own seat / armrest / HUD closer than this don't block the gaze.", &Settings::occlusion_near_m,
                       0.05, 0, 1));
    r.push_back(number("scene_radius_m", G, "Scene radius (m)", "Cockpit geometry farther than this is ignored.",
                       &Settings::scene_radius_m, 0.25, 0.5, 10, true));
    r.push_back(boolean("moving_parts_occlude", G, "Moving parts block gaze",
                        "Yokes, levers and needles block the gaze and catch the cross.",
                        &Settings::moving_parts_occlude, true));
    r.push_back(number("max_control_radius_m", G, "Max control radius (m)",
                       "Larger hotspots (doors, hide-yoke areas) are not targets.", &Settings::max_control_radius_m,
                       0.01, 0.02, 1, true));
    r.push_back(number("added_control_radius_m", G, "Added control radius (m)",
                       "Size of added controls without their own radius (Add control here).",
                       &Settings::added_control_radius_m, 0.002, 0.004, 0.05, true));

    const char* D = "Display";
    r.push_back(boolean("cross", D, "Gaze cross", "Cross where the gaze hits the cockpit.", &Settings::cross,
                        true));
    color(r, "cross_color", D, "Gaze cross colour", "Colour of the gaze cross.", &Settings::cross_color);
    r.push_back(number("cross_surface_offset_m", D, "Cross offset (m)",
                       "The cross hovers this far in front of what you look at; raise it if buttons hide it.",
                       &Settings::cross_surface_offset_m, 0.005, 0, 0.1));
    r.push_back(number("cross_default_distance_m", D, "Cross distance (m)",
                       "Distance of the cross when the gaze hits nothing.", &Settings::cross_default_distance_m, 0.1,
                       0.2, 3));
    r.push_back(boolean("info_window", D, "Info window", "Label / value / lock countdown window.",
                        &Settings::info_window));

    const char* HL = "Highlight";
    r.push_back(boolean("highlight", HL, "Gaze highlight", "Highlight the looked-at / locked control.",
                        &Settings::highlight, true));
    r.push_back(boolean("xr_left_highlight", HL, "Left controller highlight",
                        "Highlight the control the left controller points at / has locked.",
                        &Settings::xr_left_highlight));
    r.push_back(boolean("xr_right_highlight", HL, "Right controller highlight",
                        "Highlight the control the right controller points at / has locked.",
                        &Settings::xr_right_highlight));
    // An experiment without effect in X-Plane 12: shown only while set to glass (to set it back).
    r.push_back(choice("highlight_blend", HL, "Mesh / shell blend", "glass has no effect on plugin objects in XP12.",
                       &Settings::highlight_blend,
                       {{HighlightBlend::Glass, "glass"}, {HighlightBlend::Plain, "plain"}}, true));
    r.back().shown = [](const Settings& s) { return s.highlight_blend == HighlightBlend::Glass; };
    {
        SettingRow e;
        e.key = "highlight_edit", e.group = HL, e.label = "Edit the look of";
        e.help = "global: everyone without an own look; gaze / left / right: switch on their own look below.";
        e.kind = RowKind::Choice, e.choices = {"global", "gaze", "left controller", "right controller"};
        e.get = [](const Settings& s) { return static_cast<double>(s.highlight_edit); };
        e.set = [](Settings& s, double v) { s.highlight_edit = static_cast<int>(std::clamp(v, 0.0, 3.0)); };
        r.push_back(std::move(e));
    }
    const std::tuple<int, const char*, const char*, bool Settings::*, HighlightLook Settings::*> owns[] = {
        {1, "gaze_highlight_own", "gaze_look", &Settings::gaze_highlight_own, &Settings::gaze_look},
        {2, "xr_left_highlight_own", "xr_left_look", &Settings::xr_left_highlight_own, &Settings::xr_left_look},
        {3, "xr_right_highlight_own", "xr_right_look", &Settings::xr_right_highlight_own, &Settings::xr_right_look}};
    for (const auto& [which, key, obj, own, look] : owns) {
        SettingRow o = boolean(key, HL, "  Own look", "Off: uses the global look. On: starts as a copy of the global look.",
                               own, true);
        o.shown = [which](const Settings& s) { return s.highlight_edit == which; };
        o.set = [own, look](Settings& s, double v) {
            if (v != 0 && !(s.*own)) s.*look = s.look; // start from the current global look
            s.*own = v != 0;
        };
        r.push_back(std::move(o));
    }
    look_rows(r, HL, 0, nullptr, &Settings::look, nullptr);
    for (const auto& [which, key, obj, own, look] : owns) look_rows(r, HL, which, obj, look, own);

    const char* V = "VR";
    r.push_back(boolean("xr_layer", V, "OpenXR layer (restart)",
                        "Loads VRKnob's OpenXR layer for the controller poses; takes effect at the next X-Plane start.",
                        &Settings::xr_layer));
    r.push_back(boolean("xr_pointers", V, "Controller targeting",
                        "Each controller works the control it points at (hold the grip and use its buttons / stick).",
                        &Settings::xr_pointers));
    r.push_back(boolean("xr_cross", V, "Controller crosses",
                        "A cross where each laser meets the cockpit (X-Plane shows its own laser dot).",
                        &Settings::xr_cross));
    r.push_back(boolean("xr_laser", V, "Controller lasers",
                        "VRKnob's own laser from each controller to where it points (in the hand's colour).",
                        &Settings::xr_laser));
    r.push_back(boolean("xr_show_on_grip", V, "  only while grip held",
                        "Crosses and lasers appear only while that controller's grip is held.",
                        &Settings::xr_show_on_grip));
    r.push_back(number("xr_lock_timeout_s", V, "Controller lock timeout (s)",
                       "A controller's lock ends this long after its last input.", &Settings::xr_lock_timeout_s, 0.25,
                       0.25, 10));
    r.push_back(choice("xr_grip_lock", V, "Grip lock",
                       "off: normal timeout; hold: no timeout while the grip is held, release unlocks; release: "
                       "normal timeout, release unlocks.",
                       &Settings::xr_grip_lock,
                       {{GripLock::Off, "off"}, {GripLock::Hold, "hold"}, {GripLock::Release, "release"}}));
    r.push_back(choice("xr_targeting", V, "Controller targeting mode",
                       "laser: what the laser points at; touch: what the controller's tip touches.",
                       &Settings::xr_targeting, {{HandTargeting::Laser, "laser"}, {HandTargeting::Touch, "touch"}}));
    r.push_back(number("xr_touch_reach_m", V, "Touch reach (m)",
                       "Touch mode: how far outside a control the controller's tip may be.", &Settings::xr_touch_reach_m,
                       0.005, 0, 0.1));
    r.push_back(boolean("xr_haptic_lock", V, "Vibrate on lock", "Short vibration when a controller locks a control.",
                        &Settings::xr_haptic_lock));
    r.push_back(boolean("xr_haptic_ticks", V, "Vibrate per step", "A click-like tick on every step of a turn.",
                        &Settings::xr_haptic_ticks));
    r.push_back(number("xr_haptic_strength", V, "Vibration strength", "Amplitude of the vibrations (0..1).",
                       &Settings::xr_haptic_strength, 0.1, 0, 1));
    r.push_back(number("xr_haptic_tick_ms", V, "Tick length (ms)", "Length of the per-step tick.",
                       &Settings::xr_haptic_tick_ms, 2, 1, 50));
    r.push_back(number("xr_haptic_lock_ms", V, "Lock vibration (ms)", "Length of the lock vibration.",
                       &Settings::xr_haptic_lock_ms, 10, 5, 200));
    r.push_back(boolean("xr_verbose_log", V, "Verbose VR log",
                        "More detail in Log.txt and openxr/VRKnob_xr.log (the layer part from the next X-Plane start).",
                        &Settings::xr_verbose_log));
    const std::vector<std::pair<HandButton, const char*>> buttons{
        {HandButton::None, "none"},          {HandButton::Push, "push"},
        {HandButton::Pull, "pull"},          {HandButton::PushLeft, "push_left"},
        {HandButton::PushRight, "push_right"}, {HandButton::Swap, "swap"}};
    const char* kButtonHelp = "push = btn 1, pull = btn 2, push_left = btn 3, push_right = btn 4; swap: turns drive the "
                              "other (inner/outer) knob";
    for (const bool left : {true, false}) {
        const char* H = left ? "Left hand" : "Right hand";
        r.push_back(boolean(left ? "xr_left_buttons" : "xr_right_buttons", H, "Controller buttons",
                            "While the grip is held, the buttons/stick below work VRKnob and X-Plane doesn't see them "
                            "(nor the grip).",
                            left ? &Settings::xr_left_buttons : &Settings::xr_right_buttons));
        r.push_back(choice(left ? "xr_left_upper" : "xr_right_upper", H, "  Upper button",
                           std::string("Touch/HP: ") + (left ? "Y" : "B") + ", Index: B, WMR: menu. " + kButtonHelp,
                           left ? &Settings::xr_left_upper : &Settings::xr_right_upper, buttons));
        r.push_back(choice(left ? "xr_left_lower" : "xr_right_lower", H, "  Lower button",
                           std::string("Touch/HP: ") + (left ? "X" : "A") + ", Index: A, WMR: trackpad click. " +
                               kButtonHelp,
                           left ? &Settings::xr_left_lower : &Settings::xr_right_lower, buttons));
        r.push_back(choice(left ? "xr_left_stick_click" : "xr_right_stick_click", H, "  Stick click",
                           std::string("Pressing the thumbstick (Vive wand: see the Vive tab). ") + kButtonHelp,
                           left ? &Settings::xr_left_stick_click : &Settings::xr_right_stick_click, buttons));
        r.push_back(choice(left ? "xr_left_trigger" : "xr_right_trigger", H, "  Trigger",
                           "Only while the grip is held (else X-Plane's click); all controllers. " +
                               std::string(kButtonHelp),
                           left ? &Settings::xr_left_trigger : &Settings::xr_right_trigger, buttons));
        color(r, left ? "xr_left_color" : "xr_right_color", H, "Cross / laser colour",
              "Colour of this controller's cross and laser.", left ? &Settings::xr_left_color : &Settings::xr_right_color);
        stick_rows(r, left ? "xr_left_stick_lr" : "xr_right_stick_lr", H, "Stick left/right",
                   "Stick (Vive trackpad in stick mode) right = cw / left = ccw: turn = the knob, turn2 = inner knob.",
                   left ? &Settings::xr_left_stick_lr : &Settings::xr_right_stick_lr);
        stick_rows(r, left ? "xr_left_stick_ud" : "xr_right_stick_ud", H, "Stick up/down",
                   "Stick (Vive trackpad in stick mode) up = cw / down = ccw: turn = the knob, turn2 = inner knob.",
                   left ? &Settings::xr_left_stick_ud : &Settings::xr_right_stick_ud);
    }

    const char* W = "Vive";
    r.push_back(choice("xr_vive_pad", W, "Trackpad",
                       "HTC Vive wand. stick: finger position turns (like a thumbstick); circle: circle your thumb "
                       "to turn, click = d-pad.",
                       &Settings::xr_vive_pad, {{VivePad::Stick, "stick"}, {VivePad::Circle, "circle"}}));
    r.push_back(number("xr_vive_circle_step_deg", W, "  circle: degrees per step",
                       "Circle mode: one knob step per this much thumb travel around the pad.",
                       &Settings::xr_vive_circle_step_deg, 5, 5, 90));
    r.push_back(choice("xr_vive_menu", W, "Menu button", std::string("Grip held. ") + kButtonHelp,
                       &Settings::xr_vive_menu, buttons));
    r.push_back(choice("xr_vive_pad_click", W, "Trackpad click (stick mode)",
                       std::string("Stick mode: clicking the pad anywhere. ") + kButtonHelp, &Settings::xr_vive_pad_click,
                       buttons));
    r.push_back(choice("xr_vive_dpad", W, "D-pad (circle mode)",
                       "Circle mode: a pad click by where the thumb is: 4 directions or 8 (with diagonals), plus the "
                       "centre.",
                       &Settings::xr_vive_dpad, {{DpadWays::Four, "4"}, {DpadWays::Eight, "8"}}));
    r.push_back(number("xr_vive_dpad_center", W, "  centre size",
                       "Radius of the centre zone (the pad's radius = 1).", &Settings::xr_vive_dpad_center, 0.05, 0.1,
                       0.9));
    const std::pair<const char*, HandButton Settings::*> clicks[] = {
        {"centre", &Settings::xr_vive_click_center},       {"up", &Settings::xr_vive_click_up},
        {"down", &Settings::xr_vive_click_down},           {"left", &Settings::xr_vive_click_left},
        {"right", &Settings::xr_vive_click_right},         {"up-left", &Settings::xr_vive_click_up_left},
        {"up-right", &Settings::xr_vive_click_up_right},   {"down-left", &Settings::xr_vive_click_down_left},
        {"down-right", &Settings::xr_vive_click_down_right}};
    static constexpr const char* click_keys[] = {
        "xr_vive_click_center",    "xr_vive_click_up",        "xr_vive_click_down",
        "xr_vive_click_left",      "xr_vive_click_right",     "xr_vive_click_up_left",
        "xr_vive_click_up_right",  "xr_vive_click_down_left", "xr_vive_click_down_right"};
    for (std::size_t i = 0; i < std::size(clicks); ++i)
        r.push_back(choice(click_keys[i], W, std::string("  click ") + clicks[i].first,
                           std::string(i >= 5 ? "8-way d-pad only. " : "") + kButtonHelp, clicks[i].second, buttons));

    const char* E = "Encoder";
    r.push_back(choice("encoder_preset", E, "Preset", "Sets all values below; default or the TCA Boeing AP knob.",
                       &Settings::encoder_preset,
                       {{EncoderPreset::Default, "default"}, {EncoderPreset::TcaBoeing, "tca_boeing"}}));
    r.push_back(number("bounce_max_s", E, "Bounce max (s)", "Bounce filter: max gap to the previous press (0 = off).",
                       &Settings::bounce_max_s, 0.01, 0, 0.5));
    r.push_back(number("bounce_ratio", E, "Bounce ratio", "Bounce filter: max fraction of the last interval.",
                       &Settings::bounce_ratio, 0.05, 0, 1));
    r.push_back(number("reverse_window_s", E, "Reverse window (s)", "Drop a reverse click this soon after a click.",
                       &Settings::reverse_window_s, 0.01, 0, 0.3));
    r.push_back(number("accel_cutoff1_hz", E, "Accel cutoff 1 (Hz)", "Click rate from which level 1 drives the knob.",
                       &Settings::accel_cutoff1_hz, 1, 0, 50));
    r.push_back(number("accel_cutoff2_hz", E, "Accel cutoff 2 (Hz)", "Click rate from which level 2 drives the knob.",
                       &Settings::accel_cutoff2_hz, 1, 0, 50));
    r.push_back(number("accel_rate1_hz", E, "Accel rate 1 (steps/s)", "Steps per second at level 1.",
                       &Settings::accel_rate1_hz, 5, 0, 100));
    r.push_back(number("accel_rate2_hz", E, "Accel rate 2 (steps/s)", "Steps per second at level 2.",
                       &Settings::accel_rate2_hz, 5, 0, 100));
    r.push_back(number("hold_fast_s", E, "Hold delay (s)", "A turn press held longer than this drives the knob.",
                       &Settings::hold_fast_s, 0.05, 0, 2));
    r.push_back(number("hold_rate_hz", E, "Hold rate (steps/s)", "Steps per second while a turn is held (0 = off).",
                       &Settings::hold_rate_hz, 5, 0, 100));
    r.push_back(boolean("encoder_trace", E, "Encoder trace", "Log every turn press/release (vrknob/encoder_trace).",
                        &Settings::encoder_trace));

    const char* A = "Axis";
    axis(r, "axis_turn", A, "cw/ccw", &Settings::axis_turn, "vrknob/axis_learn_turn");
    axis(r, "axis_turn2", A, "cw2/ccw2", &Settings::axis_turn2, "vrknob/axis_learn_turn2");
    return r;
}

int decimals(double step) {
    int d = 0;
    while (d < 4 && std::abs(step * std::pow(10.0, d) - std::round(step * std::pow(10.0, d))) > 1e-9) ++d;
    return d;
}

} // namespace

const std::vector<ColorPreset>& color_presets() {
    static const std::vector<ColorPreset> p{
        {"light blue", 0.55f, 0.80f, 1.0f}, {"pale blue", 0.70f, 0.90f, 1.0f}, {"green", 0.30f, 1.0f, 0.40f},
        {"yellow", 1.0f, 0.90f, 0.20f},     {"orange", 1.0f, 0.60f, 0.20f},    {"magenta", 1.0f, 0.30f, 1.0f},
        {"white", 1.0f, 1.0f, 1.0f},
    };
    return p;
}

const std::vector<SettingRow>& setting_rows() {
    static const std::vector<SettingRow> rows = [] {
        auto r = make_rows();
        // Settings build_cockpit() reads: a change rebuilds the cockpit (gaze scene, controls), which
        // also drops locks. Every other rebuild row only regenerates the overlay objects.
        static constexpr std::string_view kCockpitKeys[] = {"scene_radius_m", "moving_parts_occlude",
                                                            "max_control_radius_m", "added_control_radius_m",
                                                            "concentric_primary"};
        for (auto& row : r)
            if (std::find(std::begin(kCockpitKeys), std::end(kCockpitKeys), row.key) != std::end(kCockpitKeys))
                row.cockpit = row.rebuild = true;
        return r;
    }();
    return rows;
}

const std::vector<std::string>& setting_groups() {
    static const std::vector<std::string> g = [] {
        std::vector<std::string> out;
        for (const auto& r : setting_rows())
            if (std::find(out.begin(), out.end(), r.group) == out.end()) out.push_back(r.group);
        return out;
    }();
    return g;
}

std::string row_value_text(const Settings& s, const SettingRow& row) {
    switch (row.kind) {
    case RowKind::Number: {
        const double v = row.get(s);
        if (row.key.ends_with(".index") && v < 0) return "off";
        return std::format("{:.{}f}", v, decimals(row.step));
    }
    case RowKind::Bool: return row.get(s) != 0 ? "on" : "off";
    case RowKind::Choice: { // VRKnob buttons with their number, as in the docs: "push (btn 1)"
        const std::string& c = row.choices[static_cast<std::size_t>(row.get(s))];
        static constexpr std::pair<std::string_view, std::string_view> buttons[] = {
            {"push", "push (btn 1)"}, {"pull", "pull (btn 2)"}, {"push_left", "push_left (btn 3)"},
            {"push_right", "push_right (btn 4)"}};
        for (const auto& [name, label] : buttons)
            if (c == name) return std::string(label);
        return c;
    }
    case RowKind::Color: {
        const int i = static_cast<int>(row.get(s));
        return i < 0 ? "custom" : color_presets()[static_cast<std::size_t>(i)].name;
    }
    case RowKind::Command: return {};
    }
    return {};
}

bool row_is_default(const Settings& s, const SettingRow& row) {
    if (row.kind == RowKind::Command) return true;
    return std::abs(row.get(s) - row.get(Settings{})) < 1e-9;
}

void adjust_row(Settings& s, const SettingRow& row, int dir) {
    switch (row.kind) {
    case RowKind::Number: {
        // Snap to the step grid so repeated clicks give round numbers.
        const double v = std::round((row.get(s) + dir * row.step) / row.step) * row.step;
        row.set(s, std::clamp(v, row.min, row.max));
        break;
    }
    case RowKind::Bool: row.set(s, row.get(s) != 0 ? 0 : 1); break;
    case RowKind::Choice: {
        const int n = static_cast<int>(row.choices.size());
        const int i = ((static_cast<int>(row.get(s)) + dir) % n + n) % n;
        if (row.key == "encoder_preset") apply_encoder_preset(s, i == 0 ? EncoderPreset::Default : EncoderPreset::TcaBoeing);
        else row.set(s, i);
        break;
    }
    case RowKind::Color: {
        const int n = static_cast<int>(color_presets().size());
        const int cur = static_cast<int>(row.get(s));
        const int i = cur < 0 ? (dir > 0 ? 0 : n - 1) : ((cur + dir) % n + n) % n;
        row.set(s, i);
        break;
    }
    case RowKind::Command: break;
    }
}

void reset_row(Settings& s, const SettingRow& row) {
    if (row.kind == RowKind::Command) return;
    if (row.key == "encoder_preset") {
        apply_encoder_preset(s, Settings{}.encoder_preset);
        return;
    }
    row.set(s, row.get(Settings{}));
}

// --- Layout

namespace {
constexpr int kTabTop = 6, kTabBottom = 34, kRowsTop = 44, kMargin = 10;
constexpr int kValueL = 330, kValueR = 520, kMinusL = 526, kMinusR = 562, kPlusL = 566, kPlusR = 602;
constexpr int kResetL = 610, kResetR = kSettingsWidth - kMargin;

int max_rows() {
    // Rows can be hidden (SettingRow::shown): try every look being edited, with its own look on, in
    // every highlight style, with every optional row shown.
    std::vector<Settings> probes;
    for (int edit = 0; edit < 4; ++edit)
        for (std::size_t st = 0; st < highlight_style_names().size(); ++st) {
            Settings s;
            s.highlight_edit = edit;
            s.gaze_highlight_own = s.xr_left_highlight_own = s.xr_right_highlight_own = true;
            s.highlight_blend = HighlightBlend::Glass; // its row shows only then
            for (HighlightLook* l : {&s.look, &s.gaze_look, &s.xr_left_look, &s.xr_right_look})
                l->style = static_cast<HighlightStyle>(st);
            probes.push_back(s);
        }
    int best = 0;
    for (const auto& g : setting_groups())
        for (const Settings& s : probes)
            best = std::max(best, static_cast<int>(std::count_if(
                                      setting_rows().begin(), setting_rows().end(), [&](const SettingRow& r) {
                                          return r.group == g && (!r.shown || r.shown(s));
                                      })));
    return best;
}
} // namespace

int settings_window_height() { return kRowsTop + max_rows() * kSettingsRowHeight + 34; }

std::string row_label(const SettingRow& row, const SettingsContext& ctx) {
    const bool left = row.key.starts_with("xr_left_"), right = row.key.starts_with("xr_right_");
    if (!left && !right) return row.label;
    const std::size_t hand = left ? 0 : 1;
    const std::uint32_t kind = ctx.controller[hand];
    if (kind == kXrKindNone) return row.label;
    const std::string_view role = std::string_view(row.key).substr(left ? 8 : 9);
    if (role == "buttons") return row.label + " (" + controller_name(kind) + ")";
    std::uint32_t input = kXrInputCount;
    if (role == "upper") input = kXrUpper;
    else if (role == "lower") input = kXrLower;
    else if (role == "stick_click") input = kXrStickClick;
    else if (role == "trigger") input = kXrTrigger;
    if (input == kXrInputCount) return row.label;
    if (kind == kXrKindVive && input != kXrTrigger) return row.label + " (Vive: see Vive tab)";
    const std::string name = controller_button(kind, hand, input);
    return name.empty() ? row.label + " (-)" : row.label + " (" + name + ")";
}

std::vector<UiItem> settings_page(const Settings& s, int group, int hover_row, const SettingsContext& ctx) {
    std::vector<UiItem> items;
    const auto& groups = setting_groups();
    group = std::clamp(group, 0, static_cast<int>(groups.size()) - 1);
    const int tab_w = (kSettingsWidth - 2 * kMargin) / static_cast<int>(groups.size());
    for (std::size_t g = 0; g < groups.size(); ++g) {
        UiItem t;
        t.kind = UiItem::Kind::Tab;
        const int l = kMargin + static_cast<int>(g) * tab_w;
        t.rect = {l + 2, kTabTop, l + tab_w - 2, kTabBottom};
        t.text = groups[g];
        t.group = static_cast<int>(g);
        t.active = static_cast<int>(g) == group;
        items.push_back(std::move(t));
    }
    const auto& rows = setting_rows();
    int y = kRowsTop;
    std::string help = "Changes apply at once and are saved to settings.json.";
    for (std::size_t i = 0; i < rows.size(); ++i) {
        const SettingRow& r = rows[i];
        if (r.group != groups[static_cast<std::size_t>(group)]) continue;
        if (r.shown && !r.shown(s)) continue;
        const int ri = static_cast<int>(i), b = y + kSettingsRowHeight - 3;
        if (ri == hover_row) help = r.help;
        const bool off = r.enabled && !r.enabled(s);
        UiItem lab{UiItem::Kind::Label, {kMargin, y, kValueL - 4, b}, row_label(r, ctx), ri};
        lab.disabled = off;
        items.push_back(std::move(lab));
        if (off) { // greyed out: the value only, no buttons
            UiItem v{UiItem::Kind::Value, {kValueL, y, kValueR, b}, row_value_text(s, r), ri};
            v.disabled = true;
            items.push_back(std::move(v));
        } else if (r.kind == RowKind::Command) {
            items.push_back({UiItem::Kind::Run, {kValueL, y, kPlusR, b}, "learn: click, then move the stick", ri});
        } else {
            UiItem v{UiItem::Kind::Value, {kValueL, y, kValueR, b}, row_value_text(s, r), ri};
            v.active = !row_is_default(s, r);
            items.push_back(std::move(v));
            if (r.kind == RowKind::Bool) {
                items.push_back({UiItem::Kind::Plus, {kMinusL, y, kPlusR, b}, "switch", ri});
            } else {
                const bool cycle = r.kind == RowKind::Choice || r.kind == RowKind::Color;
                items.push_back({UiItem::Kind::Minus, {kMinusL, y, kMinusR, b}, cycle ? "<" : "-", ri});
                items.push_back({UiItem::Kind::Plus, {kPlusL, y, kPlusR, b}, cycle ? ">" : "+", ri});
            }
            items.push_back({UiItem::Kind::Reset, {kResetL, y, kResetR, b}, "default", ri});
        }
        y += kSettingsRowHeight;
    }
    const int top = settings_window_height() - 28;
    items.push_back({UiItem::Kind::Help, {kMargin, top, kSettingsWidth - kMargin, top + 22}, help});
    return items;
}

int hit_item(const std::vector<UiItem>& items, int x, int y) {
    for (std::size_t i = 0; i < items.size(); ++i)
        if (items[i].clickable() && items[i].rect.contains(x, y)) return static_cast<int>(i);
    return -1;
}

ClickResult click_item(Settings& s, const UiItem& item) {
    ClickResult res;
    if (item.kind == UiItem::Kind::Tab) {
        res.group = item.group;
        return res;
    }
    if (item.row < 0 || item.row >= static_cast<int>(setting_rows().size())) return res;
    const SettingRow& r = setting_rows()[static_cast<std::size_t>(item.row)];
    if (item.kind == UiItem::Kind::Run) {
        res.command = r.command;
        return res;
    }
    const Settings before = s;
    if (item.kind == UiItem::Kind::Minus) adjust_row(s, r, -1);
    else if (item.kind == UiItem::Kind::Plus) adjust_row(s, r, +1);
    else if (item.kind == UiItem::Kind::Reset) reset_row(s, r);
    else return res;
    // Encoder presets change several fields; compare the row value plus a cheap full check.
    res.changed = std::abs(r.get(before) - r.get(s)) > 1e-12 || r.key == "encoder_preset";
    res.rebuild = res.changed && r.rebuild;
    res.cockpit = res.changed && r.cockpit;
    res.key = r.key;
    return res;
}

} // namespace vrknob
