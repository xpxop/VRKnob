// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop

#pragma once
// Picks the control the user is looking at from a gaze ray in the OBJ frame.
//
//  1. Direct hit: the front-most hotspot triangle on the ray (like X-Plane's mouse picking),
//     unless visible cockpit geometry is clearly in front of it (occluded).
//  2. Otherwise the control with the smallest angle between the ray and its bounding sphere,
//     within the cone, if the line of sight to it is not occluded. Hysteresis keeps the current
//     focus against slightly better cone candidates.
//
// Controls that don't respond to this kind of source (profile: "gaze", "hands", "ignore",
// "gaze_only_selected"; see responds()) are transparent. A control's "gaze_size" / "hand_size" widens
// the cone for it; among several candidates the nearest one relative to its cone wins.

#include "vrknob/cockpit.h"
#include "vrknob/xr_bridge.h"

#include <optional>

namespace vrknob {

/// Gaze ray in the OBJ frame from sim/graphics/view/pilots_head_* (CG-relative aircraft frame).
Ray gaze_ray(const Vec3& head_cg, double head_psi_deg, double head_the_deg, const Vec3& cg_offset);

/// Pointing ray of a VR controller in the OBJ frame: its aim pose relative to the HMD (OpenXR VIEW
/// space, from the VRKnob OpenXR layer) attached to X-Plane's head pose (pilots_head_*, with roll).
Ray pointer_ray(const Vec3& head_cg, double head_psi_deg, double head_the_deg, double head_phi_deg,
                const XrBridgePose& in_view, const Vec3& cg_offset);

struct GazeResult {
    int control = -1;            ///< index into Cockpit::controls, -1 = nothing in focus
    int part = -1;               ///< part hit by the ray (direct hit), -1 for cone picks
    bool direct = false;         ///< true for a hotspot hit, false for a cone pick
    double angle_deg = 0;        ///< 0 for direct hits
    std::optional<Vec3> hit;     ///< where the ray meets hotspot or scene geometry (OBJ frame)
    double hit_distance = 0;     ///< metres along the ray, valid when `hit` is set
};

/// Where rays start: at the eye (geometry within `occlusion_near_m` is ignored: own seat,
/// armrest) or at a VR controller (no near zone: the hand can be close to the panel).
enum class RayOrigin { Eye, Controller };

class TargetResolver {
public:
    TargetResolver(const Cockpit& cockpit, const Settings& settings, RayOrigin origin = RayOrigin::Eye)
        : cockpit_(&cockpit), settings_(&settings), origin_(origin) {}

    /// Resolves one gaze sample and updates the hysteresis state.
    GazeResult resolve(const Ray& ray);
    /// Touch targeting: the control whose bounds the point `tip` touches (within `reach` metres),
    /// nearest first; the current focus is kept up to 1.5 x reach. Part = the part nearest the tip.
    GazeResult touch(const Vec3& tip, double reach);
    /// The control on the ray whether it responds or not (only "ignore" is skipped), with normal
    /// sizes: what the pilot means when editing. -1 = none. Doesn't change the focus.
    [[nodiscard]] int looked_at(const Ray& ray) const;
    /// Radius around the control, at its distance from `origin`, within which a ray picks it.
    [[nodiscard]] double area_radius(const Vec3& origin, const Control& c) const;
    /// Forgets the current focus (e.g. after the feature was switched off).
    void reset() { focus_ = -1; }
    [[nodiscard]] int focus() const { return focus_; }

    /// Angle between the ray and the control's bounding sphere (0 if the ray passes through it).
    [[nodiscard]] double angle_to(const Ray& ray, const Control& c) const;
    /// True if visible geometry blocks the line of sight from `origin` to the control.
    [[nodiscard]] bool occluded(const Vec3& origin, const Control& c) const;

private:
    [[nodiscard]] GazeResult pick(const Ray& ray, int focus, bool everything) const;
    [[nodiscard]] bool responds_here(const Control& c) const;
    [[nodiscard]] double size_of(const Control& c) const;
    /// Largest angle outside the control's bounding sphere that still picks it.
    [[nodiscard]] double cone_of(const Vec3& origin, const Control& c) const;
    [[nodiscard]] double near_zone() const { return origin_ == RayOrigin::Eye ? settings_->occlusion_near_m : 0.0; }

    const Cockpit* cockpit_;
    const Settings* settings_;
    RayOrigin origin_;
    int focus_ = -1;
};

} // namespace vrknob
