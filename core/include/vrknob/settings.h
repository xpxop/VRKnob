#pragma once
// All user-tunable behaviour in one place. Defaults only for now; a settings file and UI follow in
// Milestone 5, so code must read these values instead of hard-coding them.

namespace vrknob {

struct Rgba {
    float r = 1, g = 1, b = 1, a = 1;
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
    ConcentricPrimary concentric_primary = ConcentricPrimary::Outer;

    // Encoder handling for turn inputs (see core/include/vrknob/encoder.h)
    double debounce_s = 0.0;         ///< drop same-direction clicks closer than this (0 = off)
    double reverse_window_s = 0.05;  ///< drop a reverse click this soon after a click (0 = off)
    double accel_cutoff1_hz = 8.0;   ///< click rate from which the knob is driven at rate 1 (0 = off)
    double accel_cutoff2_hz = 15.0;  ///< click rate from which the knob is driven at rate 2
    double accel_rate1_hz = 20.0;    ///< steps per second at acceleration level 1
    double accel_rate2_hz = 40.0;    ///< steps per second at acceleration level 2
    double repeat_delay_s = 0.4;     ///< held turn button: delay before auto-repeat
    double repeat_hz = 40.0;         ///< held turn button: steps per second (0 = off)
    bool encoder_trace = false;      ///< log every turn command press/release with timestamps

    // Visual feedback
    bool highlight = true;
    Rgba focus_color{0.55f, 0.80f, 1.0f, 0.5f};  ///< light blue, 50 %
    Rgba locked_color{0.55f, 0.80f, 1.0f, 0.8f}; ///< same blue, stronger
    bool cross = true;
    bool info_window = true; ///< label / value / lock countdown window (moves into VR)
    double cross_surface_offset_m = 0.01; ///< cross hovers this far in front of the hit surface
    double cross_default_distance_m = 0.7;
};

} // namespace vrknob
