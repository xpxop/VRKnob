// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop

#pragma once
// The gaze source's ray: the eyes (eye tracking through VRKnob's OpenXR layer) or the head.
//
// Eye samples jitter during a fixation (about 0.5-1 deg) and jump in saccades. A 1€ filter on the
// gaze direction smooths the jitter and lets saccades through with little lag. It filters in the
// aircraft frame, not relative to the head: while the eyes hold a knob and the head moves, the
// direction there stays still, so the filter adds no lag. Blinks: the last eye direction (relative
// to the head) is kept for eye_hold_s; after that the head direction takes over until the eyes are back.

#include "vrknob/math.h"
#include "vrknob/settings.h"
#include "vrknob/xr_bridge.h"

#include <array>
#include <optional>

namespace vrknob {

/// 1€ filter (Casiez, Roussel, Vogel, CHI 2012) for one value: a low-pass whose cutoff rises with
/// the speed of the signal, so slow jitter is smoothed and fast moves pass with little lag.
class OneEuroFilter {
public:
    /// Filters sample `x` taken at time `t` (seconds). `beta` raises the cutoff per unit/s of speed.
    double filter(double x, double t, double min_cutoff_hz, double beta, double d_cutoff_hz = 1.0);
    void reset() { init_ = false; }

private:
    bool init_ = false;
    double x_ = 0, dx_ = 0, t_ = 0;
};

/// X-Plane's head pose: sim/graphics/view/pilots_head_x/y/z (CG-relative aircraft frame) and psi/the/phi.
struct HeadPose {
    Vec3 pos;
    double psi = 0, the = 0, phi = 0;
};

enum class GazeSource {
    Head,    ///< head direction (no eye tracking, or the eyes are lost)
    Eye,     ///< the eyes, this frame
    EyeHeld, ///< the last eye direction (blink), relative to the current head
};

/// True if the layer's eye gaze sample of this frame can be used: orientation valid and tracked,
/// and no older than `max_age_s` against the frame's display time (when the runtime gives a time).
bool eye_sample_usable(const XrBridgeState& s, double max_age_s = 0.1);

class EyeGaze {
public:
    /// The gaze ray in the OBJ frame. `eye`: this frame's eye gaze pose in VIEW space, if usable.
    Ray update(const Settings& s, double now, const std::optional<XrBridgePose>& eye, const HeadPose& head,
               const Vec3& cg_offset);
    [[nodiscard]] GazeSource source() const { return source_; }
    [[nodiscard]] bool eyes() const { return source_ != GazeSource::Head; }
    /// Direction of the last eye sample relative to the head (degrees; + = right / up).
    [[nodiscard]] double eye_yaw_deg() const { return yaw_; }
    [[nodiscard]] double eye_pitch_deg() const { return pitch_; }
    void reset();

private:
    std::array<OneEuroFilter, 3> filter_;
    std::optional<XrBridgePose> last_;
    double last_t_ = 0;
    GazeSource source_ = GazeSource::Head;
    double yaw_ = 0, pitch_ = 0;
};

} // namespace vrknob
