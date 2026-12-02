// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop

#pragma once
// Coordinate-frame helpers between X-Plane's local OpenGL world frame and the aircraft frame.
//
// Conventions (X-Plane / OpenGL): +x east/right, +y up, -z north/forward, metres.
// Headings are clockwise from -z, pitch positive nose-up, roll positive right-wing-down.

#include "vrknob/math.h"

#include <utility>

namespace vrknob {

/// Unit view direction for a heading/pitch (degrees) in an OpenGL-style frame.
Vec3 dir_from_heading_pitch(double heading_deg, double pitch_deg);

/// Heading and pitch (degrees) of a direction: the inverse of dir_from_heading_pitch.
std::pair<double, double> heading_pitch(const Vec3& dir);

/// Angle between two vectors in degrees (0 if either is zero).
double angle_between_deg(const Vec3& a, const Vec3& b);

/// Aircraft attitude + position in the local world frame.
struct AircraftPose {
    Vec3 local;          ///< sim/flightmodel/position/local_x/y/z
    double psi = 0;      ///< true heading, degrees
    double theta = 0;    ///< pitch, degrees
    double phi = 0;      ///< roll, degrees
};

/// Aircraft frame -> local world frame: T(local) * Ry(-psi) * Rx(theta) * Rz(-phi).
Mat4 aircraft_to_world(const AircraftPose& p);
/// Local world frame -> aircraft frame (inverse of aircraft_to_world).
Mat4 world_to_aircraft(const AircraftPose& p);

/// Camera pose recovered from an OpenGL modelview matrix (column-major, world -> eye).
struct CameraPose {
    Vec3 position; ///< eye position in the modelview's world frame
    Vec3 forward;  ///< unit view direction (-z of the eye) in that frame
    Vec3 right;    ///< unit +x of the eye in that frame
    Vec3 up;       ///< unit +y of the eye in that frame
};
CameraPose camera_from_modelview(const float m[16]);

/// X-Plane draw_call_type values for VR stereo rendering.
inline constexpr int kDrawMono = 1;
inline constexpr int kDrawLeftEye = 3;
inline constexpr int kDrawRightEye = 4;

/// Centre between the eyes, given one eye's pose, which eye it is and the IPD (metres).
/// For mono rendering (or ipd <= 0) the eye position itself is returned.
Vec3 head_center(const CameraPose& eye, int draw_call_type, double ipd);

/// Rotation of a unit quaternion (x, y, z, w); normalised first, identity for a zero quaternion.
Mat4 quat_to_mat(double x, double y, double z, double w);

/// Head orientation in the aircraft frame from sim/graphics/view/pilots_head_psi/the/phi (degrees),
/// same convention as the aircraft attitude: Ry(-psi) * Rx(the) * Rz(-phi). Its -z column is the
/// gaze direction (dir_from_heading_pitch).
Mat4 head_rotation(double psi_deg, double the_deg, double phi_deg);

/// Inverse of a rigid (rotation + translation) transform.
Mat4 rigid_inverse(const Mat4& m);

} // namespace vrknob
