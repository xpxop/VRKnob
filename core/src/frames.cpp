// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop

#include "vrknob/frames.h"

#include <algorithm>
#include <cmath>

namespace vrknob {

Vec3 dir_from_heading_pitch(double heading_deg, double pitch_deg) {
    const double h = deg_to_rad(heading_deg), p = deg_to_rad(pitch_deg);
    return {std::sin(h) * std::cos(p), std::sin(p), -std::cos(h) * std::cos(p)};
}

std::pair<double, double> heading_pitch(const Vec3& dir) {
    const double l = length(dir);
    if (l == 0) return {0.0, 0.0};
    const Vec3 d = dir / l;
    return {rad_to_deg(std::atan2(d.x, -d.z)), rad_to_deg(std::asin(std::clamp(d.y, -1.0, 1.0)))};
}

double angle_between_deg(const Vec3& a, const Vec3& b) {
    const double la = length(a), lb = length(b);
    if (la == 0 || lb == 0) return 0;
    const double c = std::clamp(dot(a, b) / (la * lb), -1.0, 1.0);
    return rad_to_deg(std::acos(c));
}

Mat4 aircraft_to_world(const AircraftPose& p) {
    return Mat4::translation(p.local) * Mat4::rotation({0, 1, 0}, -p.psi) *
           Mat4::rotation({1, 0, 0}, p.theta) * Mat4::rotation({0, 0, 1}, -p.phi);
}

Mat4 quat_to_mat(double x, double y, double z, double w) {
    const double n = std::sqrt(x * x + y * y + z * z + w * w);
    if (n <= 0) return Mat4::identity();
    x /= n, y /= n, z /= n, w /= n;
    Mat4 r;
    r.m[0] = 1 - 2 * (y * y + z * z);
    r.m[1] = 2 * (x * y + z * w);
    r.m[2] = 2 * (x * z - y * w);
    r.m[4] = 2 * (x * y - z * w);
    r.m[5] = 1 - 2 * (x * x + z * z);
    r.m[6] = 2 * (y * z + x * w);
    r.m[8] = 2 * (x * z + y * w);
    r.m[9] = 2 * (y * z - x * w);
    r.m[10] = 1 - 2 * (x * x + y * y);
    return r;
}

Mat4 head_rotation(double psi_deg, double the_deg, double phi_deg) {
    return Mat4::rotation({0, 1, 0}, -psi_deg) * Mat4::rotation({1, 0, 0}, the_deg) *
           Mat4::rotation({0, 0, 1}, -phi_deg);
}

Mat4 rigid_inverse(const Mat4& m) {
    // [R t]^-1 = [R^T  -R^T t]
    Mat4 r;
    for (int row = 0; row < 3; ++row)
        for (int col = 0; col < 3; ++col) r.m[col * 4 + row] = m.m[row * 4 + col];
    const Vec3 t{m.m[12], m.m[13], m.m[14]};
    const Vec3 rt = r.transform_dir(t);
    r.m[12] = -rt.x;
    r.m[13] = -rt.y;
    r.m[14] = -rt.z;
    return r;
}

Mat4 world_to_aircraft(const AircraftPose& p) { return rigid_inverse(aircraft_to_world(p)); }

CameraPose camera_from_modelview(const float m[16]) {
    Mat4 mv;
    for (int i = 0; i < 16; ++i) mv.m[i] = m[i];
    const Mat4 inv = rigid_inverse(mv);
    CameraPose c;
    c.position = inv.transform_point({0, 0, 0});
    c.forward = normalize(inv.transform_dir({0, 0, -1}));
    c.right = normalize(inv.transform_dir({1, 0, 0}));
    c.up = normalize(inv.transform_dir({0, 1, 0}));
    return c;
}

Vec3 head_center(const CameraPose& eye, int draw_call_type, double ipd) {
    if (ipd <= 0) return eye.position;
    if (draw_call_type == kDrawLeftEye) return eye.position + eye.right * (ipd / 2);
    if (draw_call_type == kDrawRightEye) return eye.position - eye.right * (ipd / 2);
    return eye.position;
}

} // namespace vrknob
