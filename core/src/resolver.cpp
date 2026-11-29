// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop

#include "vrknob/resolver.h"

#include "vrknob/frames.h"

#include <algorithm>
#include <cmath>

namespace vrknob {

Ray gaze_ray(const Vec3& head_cg, double head_psi_deg, double head_the_deg, const Vec3& cg_offset) {
    return {head_cg + cg_offset, dir_from_heading_pitch(head_psi_deg, head_the_deg)};
}

Ray pointer_ray(const Vec3& head_cg, double head_psi_deg, double head_the_deg, double head_phi_deg,
                const XrBridgePose& in_view, const Vec3& cg_offset) {
    const Mat4 head = head_rotation(head_psi_deg, head_the_deg, head_phi_deg);
    const Mat4 hand = quat_to_mat(in_view.qx, in_view.qy, in_view.qz, in_view.qw);
    const Vec3 offset = head.transform_dir({in_view.px, in_view.py, in_view.pz});
    return {head_cg + cg_offset + offset, normalize(head.transform_dir(hand.transform_dir({0, 0, -1})))};
}

double TargetResolver::angle_to(const Ray& ray, const Control& c) const {
    const Vec3 to = c.bounds.center - ray.origin;
    const double d = length(to);
    if (d <= c.bounds.radius) return 0.0;
    const double half = rad_to_deg(std::asin(std::min(1.0, c.bounds.radius / d)));
    return std::max(0.0, angle_between_deg(ray.dir, to) - half);
}

bool TargetResolver::occluded(const Vec3& origin, const Control& c) const {
    const Vec3 to = c.bounds.center - origin;
    const double d = length(to);
    if (d <= 0) return false;
    const Vec3 dir = to / d;
    // Anything visible between the near limit and the control's front (minus tolerance) blocks it.
    const double near = near_zone();
    const double limit = d - c.bounds.radius - settings_->occlusion_tolerance_m;
    return limit > near && cockpit_->scene.raycast(Ray{origin + dir * near, dir}, limit - near).has_value();
}

GazeResult TargetResolver::resolve(const Ray& ray) {
    GazeResult res;
    // Visible geometry right next to the head (own seat, armrest, HUD unit) is ignored: in VR one
    // looks past it by moving the head a little.
    const double near = near_zone();
    auto scene_hit = cockpit_->scene.raycast(Ray{ray.origin + ray.dir * near, ray.dir});
    if (scene_hit) scene_hit->t += near;
    auto hot_hit = cockpit_->hotspots.raycast(ray);
    // Moving / hideable parts: bounding-sphere test per part, then its triangles.
    for (const auto& [ci, pi] : cockpit_->dynamic_parts) {
        const auto& part = cockpit_->controls[static_cast<std::size_t>(ci)].parts[static_cast<std::size_t>(pi)];
        if (!part.visible) continue;
        const Vec3 oc = part.bounds.center - ray.origin;
        const double along = dot(oc, ray.dir);
        if (along < -part.bounds.radius) continue; // behind the eye
        if (dot(oc, oc) - along * along > part.bounds.radius * part.bounds.radius) continue; // misses
        for (const auto& tri : part.posed)
            if (const auto t = intersect(ray, tri); t && (!hot_hit || *t < hot_hit->t))
                hot_hit = RayHit{*t, encode_hotspot(static_cast<std::size_t>(ci), static_cast<std::size_t>(pi))};
    }

    if (scene_hit || hot_hit) {
        double t = scene_hit ? scene_hit->t : hot_hit->t;
        if (hot_hit && hot_hit->t < t) t = hot_hit->t;
        res.hit = ray.origin + ray.dir * t;
        res.hit_distance = t;
    }

    // 1. Direct hit on a hotspot that is not hidden behind visible geometry.
    if (hot_hit && (!scene_hit || hot_hit->t <= scene_hit->t + settings_->occlusion_tolerance_m)) {
        res.control = static_cast<int>(hotspot_control(hot_hit->id));
        res.part = static_cast<int>(hotspot_part(hot_hit->id));
        res.direct = true;
        focus_ = res.control;
        return res;
    }

    // 2. Cone fallback with hysteresis.
    const auto& controls = cockpit_->controls;
    int best = -1;
    double best_angle = settings_->cone_deg;
    for (std::size_t i = 0; i < controls.size(); ++i) {
        if (controls[i].config.ignore || !controls[i].visible) continue;
        const double a = angle_to(ray, controls[i]);
        if (a < best_angle && !occluded(ray.origin, controls[i])) {
            best = static_cast<int>(i);
            best_angle = a;
        }
    }
    if (focus_ >= 0 && focus_ < static_cast<int>(controls.size()) && best != focus_) {
        const Control& cur = controls[static_cast<std::size_t>(focus_)];
        const double a = angle_to(ray, cur);
        const bool cur_ok = cur.visible && a < settings_->cone_deg + settings_->hysteresis_deg &&
                            !occluded(ray.origin, cur);
        if (cur_ok && (best < 0 || best_angle > a - settings_->hysteresis_deg)) {
            best = focus_;
            best_angle = a;
        }
    }
    focus_ = best;
    res.control = best;
    res.angle_deg = best >= 0 ? best_angle : 0.0;
    return res;
}

GazeResult TargetResolver::touch(const Vec3& tip, double reach) {
    const auto& controls = cockpit_->controls;
    auto gap = [&](const Control& c) { return length(c.bounds.center - tip) - c.bounds.radius; };
    int best = -1;
    double best_gap = reach;
    for (std::size_t i = 0; i < controls.size(); ++i) {
        if (controls[i].config.ignore || !controls[i].visible) continue;
        if (const double d = gap(controls[i]); d <= best_gap) {
            best = static_cast<int>(i);
            best_gap = d;
        }
    }
    if (focus_ >= 0 && focus_ < static_cast<int>(controls.size()) && best != focus_) {
        const Control& cur = controls[static_cast<std::size_t>(focus_)];
        const double d = gap(cur);
        if (cur.visible && !cur.config.ignore && d <= 1.5 * reach && (best < 0 || best_gap > d - 0.5 * reach)) {
            best = focus_;
            best_gap = d;
        }
    }
    focus_ = best;
    GazeResult res;
    res.control = best;
    if (best < 0) return res;
    res.direct = true;
    res.hit = tip;
    res.hit_distance = 0;
    const Control& c = controls[static_cast<std::size_t>(best)];
    double part_gap = 1e9;
    for (std::size_t p = 0; p < c.parts.size(); ++p) {
        if (!c.parts[p].visible) continue;
        const double d = length(c.parts[p].bounds.center - tip) - c.parts[p].bounds.radius;
        if (d < part_gap) {
            part_gap = d;
            res.part = static_cast<int>(p);
        }
    }
    return res;
}

} // namespace vrknob
