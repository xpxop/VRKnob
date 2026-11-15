#include "vrknob/resolver.h"

#include "vrknob/frames.h"

#include <algorithm>
#include <cmath>

namespace vrknob {

Ray gaze_ray(const Vec3& head_cg, double head_psi_deg, double head_the_deg, const Vec3& cg_offset) {
    return {head_cg + cg_offset, dir_from_heading_pitch(head_psi_deg, head_the_deg)};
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
    const Ray r{origin, to / d};
    // Anything visible before the control's front (minus tolerance) blocks it.
    const double limit = d - c.bounds.radius - settings_->occlusion_tolerance_m;
    return limit > 0 && cockpit_->scene.raycast(r, limit).has_value();
}

GazeResult TargetResolver::resolve(const Ray& ray) {
    GazeResult res;
    const auto scene_hit = cockpit_->scene.raycast(ray);
    auto hot_hit = cockpit_->hotspots.raycast(ray);
    // Moving / hideable parts: a small list, tested directly.
    const auto& dyn = cockpit_->dynamic_tris;
    for (std::size_t i = 0; i < dyn.size(); ++i)
        if (const auto t = intersect(ray, dyn[i]); t && (!hot_hit || *t < hot_hit->t))
            hot_hit = RayHit{*t, cockpit_->dynamic_ids[i]};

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

} // namespace vrknob
