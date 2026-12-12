// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop

#include "vrknob/settings_io.h"

#include <nlohmann/json.hpp>

#include <format>
#include <functional>
#include <map>

namespace vrknob {

using nlohmann::ordered_json;

namespace {

// One table drives both reading and writing so they can't drift apart.
struct Field {
    std::function<ordered_json(const Settings&)> get;
    std::function<std::string(const ordered_json&, Settings&)> set; ///< returns an error or ""
};

template <class T> Field plain(T Settings::* m) {
    return {[m](const Settings& s) { return ordered_json(s.*m); },
            [m](const ordered_json& j, Settings& s) -> std::string {
                if constexpr (std::is_same_v<T, bool>) {
                    if (!j.is_boolean()) return "must be true or false";
                } else {
                    if (!j.is_number()) return "must be a number";
                }
                s.*m = j.get<T>();
                return {};
            }};
}

Field color(Rgba Settings::* m) {
    return {[m](const Settings& s) {
                const Rgba& c = s.*m;
                return ordered_json::array({c.r, c.g, c.b, c.a});
            },
            [m](const ordered_json& j, Settings& s) -> std::string {
                if (!j.is_array() || j.size() != 4) return "must be [r, g, b, a] with values 0..1";
                for (const auto& v : j)
                    if (!v.is_number()) return "must be [r, g, b, a] with values 0..1";
                s.*m = {j[0].get<float>(), j[1].get<float>(), j[2].get<float>(), j[3].get<float>()};
                return {};
            }};
}

template <class E> Field choice(E Settings::* m, std::vector<std::pair<E, const char*>> names) {
    return {[m, names](const Settings& s) {
                for (const auto& [e, n] : names)
                    if (e == s.*m) return ordered_json(n);
                return ordered_json(nullptr);
            },
            [m, names](const ordered_json& j, Settings& s) -> std::string {
                std::string all;
                for (const auto& [e, n] : names) {
                    if (j.is_string() && j.get<std::string>() == n) {
                        s.*m = e;
                        return {};
                    }
                    all += std::string(all.empty() ? "" : ", ") + "\"" + n + "\"";
                }
                return "must be one of " + all;
            }};
}

Field hand_button(HandButton Settings::* m) {
    return choice(m, {{HandButton::None, "none"},
                      {HandButton::Push, "push"},
                      {HandButton::Pull, "pull"},
                      {HandButton::PushLeft, "push_left"},
                      {HandButton::PushRight, "push_right"},
                      {HandButton::Swap, "swap"}});
}

/// Keys of older versions -> their new names (read when the new key is missing; dropped on save).
constexpr std::pair<std::string_view, std::string_view> kRenamed[] = {
    {"xr_left_y", "xr_left_upper"},
    {"xr_left_x", "xr_left_lower"},
    {"xr_right_b", "xr_right_upper"},
    {"xr_right_a", "xr_right_lower"},
    {"glass_size", "light_dot_size"}, // 1.3.0 test builds
    {"glass_brightness", "light_dot_brightness"},
};

Field axis(AxisSettings Settings::* m) {
    return {[m](const Settings& s) {
                const AxisSettings& a = s.*m;
                ordered_json j;
                j["index"] = a.index;
                j["invert"] = a.invert;
                j["deadzone"] = a.deadzone;
                j["max_rate_hz"] = a.max_rate_hz;
                j["expo"] = a.expo;
                return j;
            },
            [m](const ordered_json& j, Settings& s) -> std::string {
                if (!j.is_object()) return "must be an object {index, invert, deadzone, max_rate_hz, expo}";
                AxisSettings& a = s.*m;
                for (const auto& [k, v] : j.items()) {
                    if (k == "index" && v.is_number_integer()) a.index = v.get<int>();
                    else if (k == "invert" && v.is_boolean()) a.invert = v.get<bool>();
                    else if (k == "deadzone" && v.is_number()) a.deadzone = v.get<double>();
                    else if (k == "max_rate_hz" && v.is_number()) a.max_rate_hz = v.get<double>();
                    else if (k == "expo" && v.is_number()) a.expo = v.get<double>();
                    else if (!k.starts_with("_")) return "unknown or wrong-typed key \"" + k + "\"";
                }
                return {};
            }};
}

/// A controller thumbstick direction: what it drives and its response.
Field stick(StickSettings Settings::* m) {
    static const std::vector<std::pair<StickAxis, const char*>> names{
        {StickAxis::None, "none"}, {StickAxis::Turn, "turn"}, {StickAxis::Turn2, "turn2"}};
    return {[m](const Settings& s) {
                const StickSettings& a = s.*m;
                ordered_json j;
                for (const auto& [e, n] : names)
                    if (e == a.drives) j["drives"] = n;
                j["invert"] = a.invert;
                j["deadzone"] = a.deadzone;
                j["max_rate_hz"] = a.max_rate_hz;
                j["expo"] = a.expo;
                return j;
            },
            [m](const ordered_json& j, Settings& s) -> std::string {
                if (!j.is_object()) return "must be an object {drives, invert, deadzone, max_rate_hz, expo}";
                StickSettings& a = s.*m;
                for (const auto& [k, v] : j.items()) {
                    if (k == "drives" && v.is_string()) {
                        bool found = false;
                        for (const auto& [e, n] : names)
                            if (v.get<std::string>() == n) a.drives = e, found = true;
                        if (!found) return "\"drives\" must be \"none\", \"turn\" or \"turn2\"";
                    } else if (k == "invert" && v.is_boolean()) a.invert = v.get<bool>();
                    else if (k == "deadzone" && v.is_number()) a.deadzone = v.get<double>();
                    else if (k == "max_rate_hz" && v.is_number()) a.max_rate_hz = v.get<double>();
                    else if (k == "expo" && v.is_number()) a.expo = v.get<double>();
                    else if (!k.starts_with("_")) return "unknown or wrong-typed key \"" + k + "\"";
                }
                return {};
            }};
}

// --- Highlight look: one table of sub-fields, used flat at the top level (the global look, keys as
// before 1.3.0: highlight_style, focus_color, ...) and as an object per source (gaze_look, ...).

/// Start of a setter's message for an old value that was converted (applied, not an error).
constexpr const char* kConverted = "converted: ";

struct LookField {
    const char* key;  ///< key inside a look object
    const char* flat; ///< top-level key of the global look
    std::function<ordered_json(const HighlightLook&)> get;
    std::function<std::string(const ordered_json&, HighlightLook&)> set;
};

template <class T> LookField look_plain(const char* key, const char* flat, T HighlightLook::* m) {
    return {key, flat, [m](const HighlightLook& l) { return ordered_json(l.*m); },
            [m](const ordered_json& j, HighlightLook& l) -> std::string {
                if (!j.is_number()) return "must be a number";
                l.*m = j.get<T>();
                return {};
            }};
}

LookField look_bool(const char* key, bool HighlightLook::* m) {
    return {key, key, [m](const HighlightLook& l) { return ordered_json(l.*m); },
            [m](const ordered_json& j, HighlightLook& l) -> std::string {
                if (!j.is_boolean()) return "must be true or false";
                l.*m = j.get<bool>();
                return {};
            }};
}

template <class E>
LookField look_enum(const char* key, E HighlightLook::* m, std::vector<std::pair<E, const char*>> names) {
    return {key, key,
            [m, names](const HighlightLook& l) {
                for (const auto& [e, n] : names)
                    if (e == l.*m) return ordered_json(n);
                return ordered_json(names.front().second);
            },
            [m, names](const ordered_json& j, HighlightLook& l) -> std::string {
                std::string all;
                for (const auto& [e, n] : names) {
                    if (j.is_string() && j.get<std::string>() == n) {
                        l.*m = e;
                        return {};
                    }
                    all += std::string(all.empty() ? "" : ", ") + "\"" + n + "\"";
                }
                return "must be one of " + all;
            }};
}

LookField look_color(const char* key, Rgba HighlightLook::* m) {
    return {key, key,
            [m](const HighlightLook& l) {
                const Rgba& c = l.*m;
                return ordered_json::array({c.r, c.g, c.b, c.a});
            },
            [m](const ordered_json& j, HighlightLook& l) -> std::string {
                if (!j.is_array() || j.size() != 4) return "must be [r, g, b, a] with values 0..1";
                for (const auto& v : j)
                    if (!v.is_number()) return "must be [r, g, b, a] with values 0..1";
                l.*m = {j[0].get<float>(), j[1].get<float>(), j[2].get<float>(), j[3].get<float>()};
                return {};
            }};
}

const std::vector<LookField>& look_fields() {
    static const std::vector<LookField> f{
        {"style", "highlight_style",
         [](const HighlightLook& l) { return ordered_json(highlight_style_names()[static_cast<std::size_t>(l.style)]); },
         [](const ordered_json& j, HighlightLook& l) -> std::string {
             const auto& n = highlight_style_names();
             for (std::size_t i = 0; i < n.size(); ++i)
                 if (j.is_string() && j.get<std::string>() == n[i]) {
                     l.style = static_cast<HighlightStyle>(i);
                     return {};
                 }
             // Styles of the 1.3.0 test builds that became switches (applied, reported once).
             if (j == "glow") {
                 l.style = HighlightStyle::Ring, l.glow = true;
                 return std::string(kConverted) + "\"glow\" is now style \"ring\" with \"glow\": true";
             }
             if (j == "glass" || j == "glass_shell") {
                 l.style = j == "glass" ? HighlightStyle::LightDot : HighlightStyle::DottedShell;
                 return std::string(kConverted) + "\"" + j.get<std::string>() + "\" is now \"" +
                        highlight_style_names()[static_cast<std::size_t>(l.style)] + "\"";
             }
             if (j == "spill") {
                 l.style = HighlightStyle::Ring, l.flashlight = true;
                 return std::string(kConverted) + "\"spill\" is now style \"ring\" with \"flashlight\": true";
             }
             std::string all;
             for (const char* x : n) all += std::string(all.empty() ? "" : ", ") + "\"" + x + "\"";
             return "must be one of " + all;
         }},
        look_color("focus_color", &HighlightLook::focus_color),
        look_color("locked_color", &HighlightLook::locked_color),
        look_enum("ring_size", &HighlightLook::ring_size, {{RingSize::Relative, "relative"}, {RingSize::Absolute, "absolute"}}),
        look_plain("ring_gap", "ring_gap", &HighlightLook::ring_gap),
        look_plain("ring_gap_min_mm", "ring_gap_min_mm", &HighlightLook::ring_gap_min_mm),
        look_plain("ring_diameter_mm", "ring_diameter_mm", &HighlightLook::ring_diameter_mm),
        look_plain("ring_width_mm", "ring_width_mm", &HighlightLook::ring_width_mm),
        look_plain("ring_locked_width", "ring_locked_width", &HighlightLook::ring_locked_width),
        look_plain("dither_cell_mm", "dither_cell_mm", &HighlightLook::dither_cell_mm),
        look_bool("glow", &HighlightLook::glow),
        look_plain("glow_luminance", "glow_luminance", &HighlightLook::glow_luminance),
        look_plain("halo_dots", "halo_dots", &HighlightLook::halo_dots),
        look_enum("light_falloff", &HighlightLook::light_falloff, {{LightFalloff::Soft, "soft"}, {LightFalloff::Flat, "flat"}}),
        look_plain("light_size", "light_size", &HighlightLook::light_size),
        look_plain("light_brightness", "light_brightness", &HighlightLook::light_brightness),
        look_plain("light_dot_size", "light_dot_size", &HighlightLook::light_dot_size),
        look_plain("light_dot_brightness", "light_dot_brightness", &HighlightLook::light_dot_brightness),
        look_plain("dot_size_mm", "dot_size_mm", &HighlightLook::dot_size_mm),
        look_plain("dot_brightness", "dot_brightness", &HighlightLook::dot_brightness),
        look_bool("flashlight", &HighlightLook::flashlight),
        look_plain("flashlight_size", "flashlight_size", &HighlightLook::flashlight_size),
        look_plain("flashlight_brightness", "flashlight_brightness", &HighlightLook::flashlight_brightness),
        look_plain("mesh_period_m", "mesh_period_m", &HighlightLook::mesh_period_m),
    };
    return f;
}

/// One sub-field of the global look as a top-level key.
Field flat_look(const LookField& lf) {
    return {[&lf](const Settings& s) { return lf.get(s.look); },
            [&lf](const ordered_json& j, Settings& s) { return lf.set(j, s.look); }};
}

/// A source's own look as an object {style, focus_color, ...}; missing keys keep their value.
Field look_object(HighlightLook Settings::* m) {
    return {[m](const Settings& s) {
                ordered_json j;
                for (const auto& lf : look_fields()) j[lf.key] = lf.get(s.*m);
                return j;
            },
            [m](const ordered_json& j, Settings& s) -> std::string {
                if (!j.is_object()) return "must be an object {style, focus_color, ...}";
                // Like the top level: a bad key is reported and skipped, the other keys still count
                // (else the next save would write their defaults over the user's values).
                std::string msg;
                auto add = [&msg](const std::string& m) { msg += (msg.empty() ? "" : "; ") + m; };
                for (const auto& [read_key, v] : j.items()) {
                    if (read_key.starts_with("_")) continue;
                    std::string k = read_key;
                    for (const auto& [old_key, new_key] : kRenamed)
                        if (k == old_key) k = j.contains(std::string(new_key)) ? std::string() : std::string(new_key);
                    if (k.empty()) continue;
                    const auto& f = look_fields();
                    const auto it = std::find_if(f.begin(), f.end(), [&](const LookField& lf) { return k == lf.key; });
                    if (it == f.end()) {
                        add("unknown key \"" + k + "\"");
                        continue;
                    }
                    if (auto err = it->set(v, s.*m); !err.empty()) add("\"" + k + "\" " + err);
                }
                return msg;
            }};
}

const std::vector<std::pair<const char*, Field>>& fields() {
    static const std::vector<std::pair<const char*, Field>> f = [] {
    std::vector<std::pair<const char*, Field>> f{
        {"enabled", plain(&Settings::enabled)},
        {"mode", choice(&Settings::mode, {{TargetingMode::Always, "always"},
                                          {TargetingMode::PushToLock, "push_to_lock"}})},
        {"lock_timeout_s", plain(&Settings::lock_timeout_s)},
        {"cone_deg", plain(&Settings::cone_deg)},
        {"hysteresis_deg", plain(&Settings::hysteresis_deg)},
        {"occlusion_tolerance_m", plain(&Settings::occlusion_tolerance_m)},
        {"occlusion_near_m", plain(&Settings::occlusion_near_m)},
        {"scene_radius_m", plain(&Settings::scene_radius_m)},
        {"moving_parts_occlude", plain(&Settings::moving_parts_occlude)},
        {"max_control_radius_m", plain(&Settings::max_control_radius_m)},
        {"added_control_radius_m", plain(&Settings::added_control_radius_m)},
        {"detent_steps", plain(&Settings::detent_steps)},
        {"turn_holds_switches", plain(&Settings::turn_holds_switches)},
        {"concentric_primary", choice(&Settings::concentric_primary,
                                      {{ConcentricPrimary::Outer, "outer"},
                                       {ConcentricPrimary::Inner, "inner"},
                                       {ConcentricPrimary::Gazed, "gazed"}})},
        {"encoder_preset", choice(&Settings::encoder_preset, {{EncoderPreset::Default, "default"},
                                                              {EncoderPreset::TcaBoeing, "tca_boeing"}})},
        {"bounce_max_s", plain(&Settings::bounce_max_s)},
        {"bounce_ratio", plain(&Settings::bounce_ratio)},
        {"reverse_window_s", plain(&Settings::reverse_window_s)},
        {"accel_cutoff1_hz", plain(&Settings::accel_cutoff1_hz)},
        {"accel_cutoff2_hz", plain(&Settings::accel_cutoff2_hz)},
        {"accel_rate1_hz", plain(&Settings::accel_rate1_hz)},
        {"accel_rate2_hz", plain(&Settings::accel_rate2_hz)},
        {"hold_fast_s", plain(&Settings::hold_fast_s)},
        {"hold_rate_hz", plain(&Settings::hold_rate_hz)},
        {"encoder_trace", plain(&Settings::encoder_trace)},
        {"axis_turn", axis(&Settings::axis_turn)},
        {"axis_turn2", axis(&Settings::axis_turn2)},
        {"highlight", plain(&Settings::highlight)},
        {"highlight_blend", choice(&Settings::highlight_blend, {{HighlightBlend::Glass, "glass"},
                                                                {HighlightBlend::Plain, "plain"}})},
        {"cross", plain(&Settings::cross)},
        {"cross_color", color(&Settings::cross_color)},
        {"info_window", plain(&Settings::info_window)},
        {"cross_surface_offset_m", plain(&Settings::cross_surface_offset_m)},
        {"cross_default_distance_m", plain(&Settings::cross_default_distance_m)},
        {"xr_layer", plain(&Settings::xr_layer)},
        {"xr_pointers", plain(&Settings::xr_pointers)},
        {"xr_cross", plain(&Settings::xr_cross)},
        {"xr_laser", plain(&Settings::xr_laser)},
        {"xr_show_on_grip", plain(&Settings::xr_show_on_grip)},
        {"xr_lock_timeout_s", plain(&Settings::xr_lock_timeout_s)},
        {"xr_grip_lock", choice(&Settings::xr_grip_lock, {{GripLock::Off, "off"}, {GripLock::Hold, "hold"},
                                                           {GripLock::Release, "release"}})},
        {"xr_verbose_log", plain(&Settings::xr_verbose_log)},
        {"xr_targeting", choice(&Settings::xr_targeting, {{HandTargeting::Laser, "laser"}, {HandTargeting::Touch, "touch"}})},
        {"xr_touch_reach_m", plain(&Settings::xr_touch_reach_m)},
        {"eye_tracking", plain(&Settings::eye_tracking)},
        {"eye_min_cutoff_hz", plain(&Settings::eye_min_cutoff_hz)},
        {"eye_beta", plain(&Settings::eye_beta)},
        {"eye_hold_s", plain(&Settings::eye_hold_s)},
        {"xr_haptic_lock", plain(&Settings::xr_haptic_lock)},
        {"xr_haptic_ticks", plain(&Settings::xr_haptic_ticks)},
        {"xr_haptic_strength", plain(&Settings::xr_haptic_strength)},
        {"xr_haptic_tick_ms", plain(&Settings::xr_haptic_tick_ms)},
        {"xr_haptic_lock_ms", plain(&Settings::xr_haptic_lock_ms)},
        {"xr_left_highlight", plain(&Settings::xr_left_highlight)},
        {"xr_left_buttons", plain(&Settings::xr_left_buttons)},
        {"xr_left_upper", hand_button(&Settings::xr_left_upper)},
        {"xr_left_lower", hand_button(&Settings::xr_left_lower)},
        {"xr_left_stick_click", hand_button(&Settings::xr_left_stick_click)},
        {"xr_left_trigger", hand_button(&Settings::xr_left_trigger)},
        {"xr_left_stick_lr", stick(&Settings::xr_left_stick_lr)},
        {"xr_left_stick_ud", stick(&Settings::xr_left_stick_ud)},
        {"xr_left_color", color(&Settings::xr_left_color)},
        {"xr_right_highlight", plain(&Settings::xr_right_highlight)},
        {"xr_right_buttons", plain(&Settings::xr_right_buttons)},
        {"xr_right_upper", hand_button(&Settings::xr_right_upper)},
        {"xr_right_lower", hand_button(&Settings::xr_right_lower)},
        {"xr_right_stick_click", hand_button(&Settings::xr_right_stick_click)},
        {"xr_right_trigger", hand_button(&Settings::xr_right_trigger)},
        {"xr_right_stick_lr", stick(&Settings::xr_right_stick_lr)},
        {"xr_right_stick_ud", stick(&Settings::xr_right_stick_ud)},
        {"xr_right_color", color(&Settings::xr_right_color)},
        {"xr_vive_pad", choice(&Settings::xr_vive_pad, {{VivePad::Stick, "stick"}, {VivePad::Circle, "circle"}})},
        {"xr_vive_circle_step_deg", plain(&Settings::xr_vive_circle_step_deg)},
        {"xr_vive_menu", hand_button(&Settings::xr_vive_menu)},
        {"xr_vive_pad_click", hand_button(&Settings::xr_vive_pad_click)},
        {"xr_vive_dpad", choice(&Settings::xr_vive_dpad, {{DpadWays::Four, "4"}, {DpadWays::Eight, "8"}})},
        {"xr_vive_dpad_center", plain(&Settings::xr_vive_dpad_center)},
        {"xr_vive_click_center", hand_button(&Settings::xr_vive_click_center)},
        {"xr_vive_click_up", hand_button(&Settings::xr_vive_click_up)},
        {"xr_vive_click_down", hand_button(&Settings::xr_vive_click_down)},
        {"xr_vive_click_left", hand_button(&Settings::xr_vive_click_left)},
        {"xr_vive_click_right", hand_button(&Settings::xr_vive_click_right)},
        {"xr_vive_click_up_left", hand_button(&Settings::xr_vive_click_up_left)},
        {"xr_vive_click_up_right", hand_button(&Settings::xr_vive_click_up_right)},
        {"xr_vive_click_down_left", hand_button(&Settings::xr_vive_click_down_left)},
        {"xr_vive_click_down_right", hand_button(&Settings::xr_vive_click_down_right)},
        {"gaze_highlight_own", plain(&Settings::gaze_highlight_own)},
        {"gaze_look", look_object(&Settings::gaze_look)},
        {"xr_left_highlight_own", plain(&Settings::xr_left_highlight_own)},
        {"xr_left_look", look_object(&Settings::xr_left_look)},
        {"xr_right_highlight_own", plain(&Settings::xr_right_highlight_own)},
        {"xr_right_look", look_object(&Settings::xr_right_look)},
    };
    // The global look's keys right after "highlight_blend" (where highlight_style etc. always were).
    auto at = std::find_if(f.begin(), f.end(), [](const auto& p) { return std::string_view(p.first) == "highlight_blend"; });
    std::vector<std::pair<const char*, Field>> flat;
    for (const auto& lf : look_fields()) flat.emplace_back(lf.flat, flat_look(lf));
    f.insert(at + 1, flat.begin(), flat.end());
    return f;
    }();
    return f;
}

} // namespace

const std::vector<const char*>& highlight_style_names() {
    static const std::vector<const char*> n{"ring", "brackets",    "dashed", "dither", "halo",
                                            "light_dot", "dotted_shell", "mesh", "shell"};
    return n;
}

void apply_encoder_preset(Settings& s, EncoderPreset preset) {
    const Settings d; // defaults = the "default" preset
    s.encoder_preset = preset;
    s.bounce_max_s = d.bounce_max_s;
    s.bounce_ratio = d.bounce_ratio;
    s.reverse_window_s = d.reverse_window_s;
    s.accel_cutoff1_hz = d.accel_cutoff1_hz;
    s.accel_cutoff2_hz = d.accel_cutoff2_hz;
    s.accel_rate1_hz = d.accel_rate1_hz;
    s.accel_rate2_hz = d.accel_rate2_hz;
    s.hold_fast_s = d.hold_fast_s;
    s.hold_rate_hz = d.hold_rate_hz;
    if (preset == EncoderPreset::TcaBoeing) {
        // From the 2026-11-15 trace: detent presses are 50-117 ms, bounces are extra
        // same-direction presses 67-117 ms after the previous one in slow sequences, fast turns
        // arrive as one press of 150-400 ms, and there are no reverse bounces.
        s.bounce_max_s = 0.15;
        s.bounce_ratio = 0.25;
        s.reverse_window_s = 0;
        s.hold_fast_s = 0.13;
        s.hold_rate_hz = 40;
    }
}

bool parse_settings(std::string_view text, Settings& s, std::vector<std::string>& warnings) {
    const ordered_json root = ordered_json::parse(text, nullptr, false, true);
    if (root.is_discarded() || !root.is_object()) {
        warnings.emplace_back("settings file is not a valid JSON object");
        return false;
    }
    // The preset sets the base values first; explicit keys below override them.
    if (root.contains("encoder_preset")) {
        Settings tmp;
        const auto& f = fields();
        const auto it = std::find_if(f.begin(), f.end(), [](const auto& p) { return std::string_view(p.first) == "encoder_preset"; });
        if (it->second.set(root["encoder_preset"], tmp).empty()) apply_encoder_preset(s, tmp.encoder_preset);
    }
    for (const auto& [read_key, v] : root.items()) {
        if (read_key.starts_with("_")) continue;
        std::string key = read_key;
        for (const auto& [old_key, new_key] : kRenamed)
            if (key == old_key) key = root.contains(std::string(new_key)) ? std::string() : std::string(new_key);
        if (key.empty()) continue; // old key next to its new one: the new one counts
        const auto& f = fields();
        const auto it = std::find_if(f.begin(), f.end(), [&](const auto& p) { return key == p.first; });
        if (it == f.end()) {
            warnings.push_back(std::format("settings: unknown key \"{}\"", key));
            continue;
        }
        if (auto err = it->second.set(v, s); !err.empty())
            warnings.push_back(std::format("settings \"{}\": {}", key, err));
    }
    return true;
}

std::string settings_json(const Settings& s) {
    ordered_json j;
    for (const auto& [key, f] : fields()) j[key] = f.get(s);
    return j.dump(2) + "\n";
}

std::string merge_settings_text(std::string_view text, const Settings& s) {
    ordered_json root = ordered_json::parse(text, nullptr, false, true);
    if (root.is_discarded() || !root.is_object()) return settings_json(s);
    for (const auto& [old_key, new_key] : kRenamed) root.erase(std::string(old_key));
    for (const auto& [key, f] : fields()) root[key] = f.get(s);
    return root.dump(2) + "\n";
}

std::optional<std::string> set_axis_index(std::string_view text, std::string_view key, int index) {
    ordered_json root = ordered_json::parse(text, nullptr, false, true);
    if (root.is_discarded() || !root.is_object()) return std::nullopt;
    auto& a = root[std::string(key)];
    if (!a.is_object()) a = ordered_json::object();
    a["index"] = index;
    return root.dump(2) + "\n";
}

} // namespace vrknob
