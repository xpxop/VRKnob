// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop

#include "vrknob/eye_gaze.h"

#include "vrknob/frames.h"
#include "vrknob/resolver.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace vrknob {

namespace {

/// Smoothing factor of an exponential low-pass with cutoff `fc` for a step of `dt`.
double alpha(double dt, double fc) {
    const double tau = 1.0 / (2.0 * std::numbers::pi * std::max(fc, 1e-3));
    return 1.0 / (1.0 + tau / dt);
}

} // namespace

double OneEuroFilter::filter(double x, double t, double min_cutoff_hz, double beta, double d_cutoff_hz) {
    if (!init_) {
        init_ = true;
        x_ = x;
        dx_ = 0;
        t_ = t;
        return x;
    }
    const double dt = t - t_;
    if (dt <= 0) return x_;
    t_ = t;
    const double dx = (x - x_) / dt;
    dx_ += alpha(dt, d_cutoff_hz) * (dx - dx_);
    const double cutoff = min_cutoff_hz + std::max(0.0, beta) * std::abs(dx_);
    x_ += alpha(dt, cutoff) * (x - x_);
    return x_;
}

bool eye_sample_usable(const XrBridgeState& s, double max_age_s) {
    if (!(s.flags & kXrEyeGazeReady)) return false;
    const std::uint32_t need = kXrLocOrientationValid | kXrLocOrientationTracked;
    if ((s.eye_flags & need) != need) return false;
    if (s.eye_time_ns > 0 && s.display_time_ns > 0 &&
        static_cast<double>(s.display_time_ns - s.eye_time_ns) * 1e-9 > max_age_s)
        return false;
    return true;
}

void EyeGaze::reset() {
    for (auto& f : filter_) f.reset();
    last_.reset();
    source_ = GazeSource::Head;
}

Ray EyeGaze::update(const Settings& s, double now, const std::optional<XrBridgePose>& eye, const HeadPose& head,
                    const Vec3& cg_offset) {
    if (!s.eye_tracking) {
        if (source_ != GazeSource::Head || last_) reset();
        return gaze_ray(head.pos, head.psi, head.the, cg_offset);
    }
    if (eye) {
        last_ = *eye;
        last_t_ = now;
        const Vec3 d = quat_to_mat(eye->qx, eye->qy, eye->qz, eye->qw).transform_dir({0, 0, -1});
        yaw_ = rad_to_deg(std::atan2(d.x, -d.z));
        pitch_ = rad_to_deg(std::asin(std::clamp(d.y, -1.0, 1.0)));
    }
    const bool held = !eye && last_ && now - last_t_ <= s.eye_hold_s;
    if (!eye && !held) {
        if (source_ != GazeSource::Head) {
            for (auto& f : filter_) f.reset();
            source_ = GazeSource::Head;
        }
        return gaze_ray(head.pos, head.psi, head.the, cg_offset);
    }
    if (source_ == GazeSource::Head) // the eyes (are back): start the filter there, not at the head direction
        for (auto& f : filter_) f.reset();
    source_ = eye ? GazeSource::Eye : GazeSource::EyeHeld;
    Ray r = pointer_ray(head.pos, head.psi, head.the, head.phi, *last_, cg_offset);
    const Vec3 f{filter_[0].filter(r.dir.x, now, s.eye_min_cutoff_hz, s.eye_beta),
                 filter_[1].filter(r.dir.y, now, s.eye_min_cutoff_hz, s.eye_beta),
                 filter_[2].filter(r.dir.z, now, s.eye_min_cutoff_hz, s.eye_beta)};
    if (length(f) > 1e-6) r.dir = normalize(f);
    return r;
}

} // namespace vrknob
