// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop

#pragma once
// All user-tunable behaviour in one place. Defaults only for now; a settings file and UI follow in
// Milestone 5, so code must read these values instead of hard-coding them.

#include <vector>

namespace vrknob {

struct Rgba {
    float r = 1, g = 1, b = 1, a = 1;
    bool operator==(const Rgba&) const = default;
};

/// Encoder tuning presets; explicit keys in settings.json override the preset's values.
enum class EncoderPreset {
    Default,   ///< clean encoders and plain buttons
    TcaBoeing, ///< Thrustmaster TCA Quadrant Boeing AP knob (bounces; fast turns = long press)
};

/// What the highlight of the focused / locked control looks like.
/// Ring to LightDot are "facing" styles: one shared object around the control, turned to the eye
/// and placed every frame. DottedShell, Mesh and Shell copy the control's own geometry and animation.
/// (1.3.0 test builds also had "glow" and "spill", now the glow and flashlight switches, and
/// "glass" / "glass_shell", now light_dot / dotted_shell.)
enum class HighlightStyle {
    Ring,       ///< thin ring around the control, facing the viewer (locked = thicker)
    Brackets,   ///< the ring's four corners only (4 arcs)
    Dashed,     ///< dashed ring (12 dashes)
    Dither,     ///< ring as a fine checkerboard (screen-door see-through)
    Halo,       ///< light billboards (LIGHT_CUSTOM) around the control: blended glow
    LightDot,    ///< one flat light billboard over the control (a faint tinted dot)
    DottedShell, ///< light dots of a fixed size spread over the control's surface (follows its animation)
    Mesh,       ///< see-through grid shell that follows the control's animation
    Shell,      ///< solid shell that follows the control's animation (XP12 can't make it translucent)
};
/// settings.json names of HighlightStyle, in enum order.
const std::vector<const char*>& highlight_style_names();
[[nodiscard]] constexpr bool is_facing(HighlightStyle s) {
    return s != HighlightStyle::Mesh && s != HighlightStyle::Shell && s != HighlightStyle::DottedShell;
}
/// Styles made of lights (billboards X-Plane blends itself; the glow switch doesn't apply).
[[nodiscard]] constexpr bool is_light(HighlightStyle s) {
    return s == HighlightStyle::Halo || s == HighlightStyle::LightDot || s == HighlightStyle::DottedShell;
}
/// Facing styles drawn as lines (ring width applies).
[[nodiscard]] constexpr bool is_lined(HighlightStyle s) { return is_facing(s) && !is_light(s); }

/// Facing styles' size: relative to the control (gap) or one absolute diameter for every control.
enum class RingSize { Relative, Absolute };
/// Profile of the halo light billboards (light dots are always flat).
enum class LightFalloff {
    Soft, ///< bright centre fading to the edge
    Flat, ///< even disc with a soft edge (no hot centre)
};

/// How a highlight looks. One global look (Settings::look); the gaze and each controller can have
/// their own (Settings::gaze_highlight_own + gaze_look, ...), started as a copy of the global one.
struct HighlightLook {
    HighlightStyle style = HighlightStyle::Ring;
    // Faint "blue glass" (user request 2026-11-15): the knob and its animation must stay easy to
    // see. The shell is double-sided, so the eye looks through two layers: alpha a appears as
    // about 1 - (1 - a)^2 (0.15 -> ~28 %, 0.22 -> ~39 %). XP12 draws plugin objects solid, so alpha
    // only darkens; lights (halo, light dot, dotted shell, flashlight) use only the colour.
    Rgba focus_color{0.55f, 0.80f, 1.0f, 0.15f};  ///< faint light blue
    Rgba locked_color{0.70f, 0.90f, 1.0f, 0.22f}; ///< a little brighter and whiter than focus
    // Facing styles, relative: the ring's inner radius = control radius * (1 + ring_gap), at least
    // ring_gap_min_mm more than the control's radius while ring_gap >= 0 (a negative gap shrinks
    // the ring into the control's click area). Absolute: inner diameter ring_diameter_mm.
    RingSize ring_size = RingSize::Relative;
    double ring_gap = 0.10;
    double ring_gap_min_mm = 2.0;
    double ring_diameter_mm = 12.0;
    double ring_width_mm = 1.5;      ///< line width, the same for every control
    double ring_locked_width = 2.0;  ///< the locked ring's width = ring_width_mm * this
    double dither_cell_mm = 0.8;     ///< dither: checkerboard cell size
    /// Lines / mesh / shell also light themselves (TEXTURE_LIT): unchanged by day, glowing at night.
    bool glow = false;
    double glow_luminance = 0;       ///< glow: GLOBAL_luminance in nits (0 = X-Plane's default)
    int halo_dots = 8;               ///< halo: lights around the ring (1 = one glow at the centre)
    LightFalloff light_falloff = LightFalloff::Soft; ///< halo: billboard profile
    double light_size = 1.0;         ///< halo: size factor
    double light_brightness = 1.0;   ///< halo: alpha of the lights (0..1)
    double light_dot_size = 1.0;        ///< light dot: size factor (1 = about the control's size)
    double light_dot_brightness = 0.35; ///< light dot: alpha (0..1)
    double dot_size_mm = 3.0;           ///< dotted shell: diameter of each dot, the same everywhere
    double dot_brightness = 0.35;       ///< dotted shell: alpha of the dots (0..1)
    /// A small spot light (LIGHT_SPILL_CUSTOM) in front of the control, shining on it; any style.
    /// Lights only what is dark: visible at night, hardly by day.
    bool flashlight = false;
    double flashlight_size = 1.0;       ///< reach factor
    double flashlight_brightness = 1.0; ///< alpha of the light (0..1)
    double mesh_period_m = 0.006;    ///< mesh: grid spacing
    bool operator==(const HighlightLook&) const = default;
};

/// How highlight objects are drawn.
enum class HighlightBlend {
    Glass, ///< BLEND_GLASS + no specular. No effect for plugin instances in XP12 (they can't get
           ///< "glass lighting", which comes from the .acf object flags): kept for experiments.
    Plain, ///< ordinary object (X-Plane 12 draws it solid; alpha only darkens it)
};

/// A joystick axis driving cw/ccw (see core/include/vrknob/axis.h).
struct AxisSettings {
    int index = -1;            ///< index into sim/joystick/joystick_axis_values, -1 = off
    bool invert = false;
    double deadzone = 0.1;     ///< fraction of half the travel around the centre
    double max_rate_hz = 50.0; ///< click rate at full deflection
    double expo = 0.0;         ///< 0 = linear, 1 = cubic (finer near the centre)
};

/// What a VR controller button does: VRKnob's buttons 1-4 (vrknob/push, pull, push_left, push_right).
/// What a VR controller button does: a VRKnob button (push, pull, push_left, push_right), or Swap:
/// that hand's turn inputs drive the other knob of a concentric pair (outer <-> inner) until the
/// grip is released.
enum class HandButton { None, Push, Pull, PushLeft, PushRight, Swap };
/// HTC Vive wand trackpad (no thumbstick): like a stick (finger position = direction and speed) or
/// a scroll wheel (circle the thumb around the pad; clicks are a d-pad).
enum class VivePad { Stick, Circle };
/// Vive trackpad d-pad: 4 directions (90 deg each) or 8 (with diagonals), plus the centre.
enum class DpadWays { Four, Eight };
/// What a thumbstick direction drives (left/right, up/down).
enum class StickAxis { None, Turn, Turn2 };
/// A thumbstick direction (left/right or up/down) of a VR controller: what it drives and how.
struct StickSettings {
    StickAxis drives = StickAxis::Turn;
    bool invert = false;       ///< right / up = cw unless inverted
    double deadzone = 0.1;     ///< fraction of the travel around the centre
    double max_rate_hz = 50.0; ///< steps per second at full deflection
    double expo = 0.0;         ///< 0 = linear, 1 = cubic (finer near the centre)
};
/// Controller lock vs. the grip (the grip selects VRKnob's inputs, see xr_left_buttons).
enum class GripLock {
    Off,     ///< the lock times out as usual (xr_lock_timeout_s)
    Hold,    ///< no timeout while the grip is held; releasing it unlocks
    Release, ///< the lock times out as usual; releasing the grip unlocks
};

/// How a VR controller picks its control.
enum class HandTargeting {
    Laser, ///< what its laser points at
    Touch, ///< what its tip touches (reach out to the control)
};

enum class TargetingMode {
    Always,     ///< gaze targeting runs whenever the feature is enabled
    PushToLock, ///< targeting only while vrknob/hold is held; release locks the focused control
};

/// Which knob of a concentric pair the primary commands (vrknob/cw, ccw) act on.
enum class ConcentricPrimary {
    Outer, ///< outer (larger) knob = primary, inner = secondary (vrknob/cw2, ccw2)
    Inner, ///< inner knob = primary, outer = secondary
    Gazed, ///< primary = the knob the gaze ray actually hits; secondary = the other one
};

struct Settings {
    bool enabled = true;
    TargetingMode mode = TargetingMode::Always;
    double lock_timeout_s = 1.5;

    // Target resolution
    double cone_deg = 2.0;       ///< fallback when the gaze ray hits no hotspot
    double hysteresis_deg = 0.5; ///< a cone candidate must beat the focused control by this much
    /// A hotspot counts as visible if visible cockpit geometry is at most this much closer.
    /// Invisible hotspots often sit behind the front face of the visible knob.
    double occlusion_tolerance_m = 0.04;
    /// Visible geometry closer than this to the eye neither blocks the gaze nor catches the cross
    /// (own seat / armrest / HUD projector; in VR one looks past it). Zibo 737: armrest at 0.26 m.
    double occlusion_near_m = 0.35;
    /// Visible geometry farther than this from the pilot eye is ignored for gaze hits/occlusion.
    double scene_radius_m = 2.5;
    /// Whether moving geometry (yoke, levers, needles: anything rotated/translated by a dataref)
    /// blocks the gaze and catches the cross. Off by default: tested in the C172 (2026-11-14),
    /// gazing "through" the yoke at the panel works very well. When on, moving parts are frozen
    /// in the pose they had when the aircraft loaded (live re-posing is Milestone 2).
    bool moving_parts_occlude = false;
    /// Hotspots larger than this (radius) are not gaze targets, e.g. the C172's invisible
    /// "hide/show the yokes" area (r = 0.28 m) that would swallow the panel behind it.
    double max_control_radius_m = 0.15;
    /// Default radius of added controls (profile "add", vrknob/add_control): about the size of
    /// an airliner pushbutton.
    double added_control_radius_m = 0.012;
    ConcentricPrimary concentric_primary = ConcentricPrimary::Outer;
    /// Levers with detents (ATTR_axis_detent_range, e.g. flaps) move from detent to detent per click.
    bool detent_steps = true;
    /// Switches on cw/ccw: hold the command while the turn input is pressed (spring-loaded switches
    /// react to encoder pulses then). Off: single clicks; use the push/pull/left/right buttons.
    bool turn_holds_switches = false;
    AxisSettings axis_turn;  ///< drives cw / ccw
    AxisSettings axis_turn2; ///< drives cw2 / ccw2

    // Encoder handling for turn inputs (see core/include/vrknob/encoder.h)
    EncoderPreset encoder_preset = EncoderPreset::Default;
    double bounce_max_s = 0.0;       ///< bounce filter: max gap to the previous press (0 = off)
    double bounce_ratio = 0.25;      ///< bounce filter: max fraction of the last accepted interval
    double reverse_window_s = 0.05;  ///< drop a reverse click this soon after a click (0 = off)
    double accel_cutoff1_hz = 8.0;   ///< click rate from which the knob is driven at rate 1 (0 = off)
    double accel_cutoff2_hz = 15.0;  ///< click rate from which the knob is driven at rate 2
    double accel_rate1_hz = 20.0;    ///< steps per second at acceleration level 1
    double accel_rate2_hz = 40.0;    ///< steps per second at acceleration level 2
    double hold_fast_s = 0.4;        ///< a turn press held longer than this drives the knob
    double hold_rate_hz = 40.0;      ///< steps per second while driven by a hold (0 = off)
    bool encoder_trace = false;      ///< log every turn command press/release with timestamps

    // Visual feedback
    bool highlight = true; ///< gaze highlight (controllers: xr_left_highlight / xr_right_highlight)
    HighlightBlend highlight_blend = HighlightBlend::Plain; ///< mesh / shell
    HighlightLook look; ///< global highlight look (settings.json: flat keys highlight_style, focus_color, ...)
    /// Own look per source instead of the global one (gaze, left, right controller).
    bool gaze_highlight_own = false, xr_left_highlight_own = false, xr_right_highlight_own = false;
    HighlightLook gaze_look, xr_left_look, xr_right_look;
    /// Settings window only (not saved): whose look the Highlight page edits, 0 global, 1 gaze,
    /// 2 left, 3 right controller.
    int highlight_edit = 0;
    bool cross = true;
    Rgba cross_color{0.16f, 1.0f, 0.16f, 1.0f}; ///< gaze cross
    bool info_window = false; ///< label / value / lock countdown window (moves into VR)
    double cross_surface_offset_m = 0.01; ///< cross hovers this far in front of the hit surface
    double cross_default_distance_m = 0.7;

    // VR controllers (OpenXR layer VRKnob_xr.dll, see xrlayer/)
    /// Load VRKnob's OpenXR layer for controller poses (read at X-Plane start only: the plugin sets
    /// the OpenXR loader's environment before X-Plane creates its OpenXR instance).
    bool xr_layer = true;
    /// Controller targeting: each VR controller works the control it points at (with its buttons
    /// and thumbstick while the grip is held, see xr_left_buttons).
    bool xr_pointers = true;
    /// A cross where each controller's laser meets the cockpit (X-Plane draws its own laser dot).
    bool xr_cross = false;
    bool xr_laser = true;         ///< VRKnob's own laser from each controller to where it points
    bool xr_show_on_grip = true;  ///< crosses and lasers only while that controller's grip is held
    double xr_lock_timeout_s = 1.5; ///< lock timeout of the controllers (the gaze: lock_timeout_s)
    /// Releasing the grip ends a lock at once, after any press still held (GripLock).
    GripLock xr_grip_lock = GripLock::Hold;
    /// More detail in Log.txt (controller focus) and openxr/VRKnob_xr.log (X-Plane's actions and
    /// bindings, every claim); the layer part takes effect at the next X-Plane start.
    bool xr_verbose_log = false;
    HandTargeting xr_targeting = HandTargeting::Laser;
    double xr_touch_reach_m = 0.02; ///< touch mode: the tip may be this far outside a control
    // Eye tracking (VR; XR_EXT_eye_gaze_interaction through the OpenXR layer, see vrknob/eye_gaze.h)
    /// The gaze follows the eyes when the headset delivers eye gaze, else the head. Asking the
    /// runtime for eye gaze (layer) happens at X-Plane start; switching it off works at once.
    bool eye_tracking = true;
    double eye_min_cutoff_hz = 1.0; ///< 1€ filter: cutoff while the eyes rest (lower = steadier, more lag)
    double eye_beta = 2.0;          ///< 1€ filter: cutoff rise per rad/s of eye speed (higher = less lag)
    double eye_hold_s = 0.3;        ///< blinks: the last eye direction is kept this long, then the head's
    // Vibration of the controller that works a control (OpenXR layer).
    bool xr_haptic_lock = true;      ///< when it locks a control
    bool xr_haptic_ticks = true;     ///< on every step of a turn, like a detent
    double xr_haptic_strength = 0.5; ///< amplitude 0..1
    double xr_haptic_tick_ms = 10;
    double xr_haptic_lock_ms = 40;
    // Per controller: highlight of its control, cross/laser colour, VRKnob's own laser (from the
    // controller to where it points), thumbstick axes (same defaults as the joystick axes).
    bool xr_left_highlight = false, xr_right_highlight = false;
    /// The controller's own buttons and thumbstick (OpenXR layer): while the grip is held, the mapped
    /// inputs work VRKnob and X-Plane doesn't see them (nor the grip); otherwise they're X-Plane's.
    bool xr_left_buttons = true, xr_right_buttons = true;
    /// Buttons by role (vrknob/xr_bridge.h): upper = B/Y (Touch, HP), B (Index), menu (WMR);
    /// lower = A/X, A, trackpad click (WMR). The Vive wand has its own settings (xr_vive_*).
    HandButton xr_left_upper = HandButton::Push, xr_left_lower = HandButton::Pull;
    HandButton xr_right_upper = HandButton::Push, xr_right_lower = HandButton::Pull;
    HandButton xr_left_stick_click = HandButton::PushLeft, xr_right_stick_click = HandButton::PushLeft;
    HandButton xr_left_trigger = HandButton::PushRight, xr_right_trigger = HandButton::PushRight;
    StickSettings xr_left_stick_lr{}, xr_right_stick_lr{};
    StickSettings xr_left_stick_ud{.drives = StickAxis::Turn2}, xr_right_stick_ud{.drives = StickAxis::Turn2};
    Rgba xr_left_color{0.55f, 0.80f, 1.0f, 1.0f}, xr_right_color{0.55f, 0.80f, 1.0f, 1.0f}; ///< light blue
    // HTC Vive wands (both hands; trigger and grip as for every controller). Stick mode: the trackpad
    // works like the thumbstick (xr_<hand>_stick_lr / _ud). Circle mode: circling the thumb turns
    // (one step per xr_vive_circle_step_deg), and a click is a d-pad by where the thumb is.
    VivePad xr_vive_pad = VivePad::Circle;
    double xr_vive_circle_step_deg = 20;
    HandButton xr_vive_menu = HandButton::Pull;
    HandButton xr_vive_pad_click = HandButton::Push; ///< stick mode
    DpadWays xr_vive_dpad = DpadWays::Four;          ///< circle mode
    double xr_vive_dpad_center = 0.35;               ///< centre zone radius (pad radius = 1)
    HandButton xr_vive_click_center = HandButton::Swap, xr_vive_click_up = HandButton::Push,
               xr_vive_click_down = HandButton::Pull, xr_vive_click_left = HandButton::PushLeft,
               xr_vive_click_right = HandButton::PushRight, xr_vive_click_up_left = HandButton::None,
               xr_vive_click_up_right = HandButton::None, xr_vive_click_down_left = HandButton::None,
               xr_vive_click_down_right = HandButton::None;
};

/// The look of source `source` (0 gaze, 1 left, 2 right controller): its own or the global one.
[[nodiscard]] inline const HighlightLook& source_look(const Settings& s, int source) {
    switch (source) {
    case 0: return s.gaze_highlight_own ? s.gaze_look : s.look;
    case 1: return s.xr_left_highlight_own ? s.xr_left_look : s.look;
    case 2: return s.xr_right_highlight_own ? s.xr_right_look : s.look;
    default: return s.look;
    }
}

/// Sets the encoder fields of `s` to the preset's values (and records the preset).
void apply_encoder_preset(Settings& s, EncoderPreset preset);

} // namespace vrknob
