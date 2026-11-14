#pragma once
// Coordinate-frame helpers between X-Plane's local OpenGL world frame and the aircraft frame.
//
// Conventions (X-Plane / OpenGL): +x east/right, +y up, -z north/forward, metres.
// Headings are clockwise from -z, pitch positive nose-up, roll positive right-wing-down.

#include "vrknob/math.h"

namespace vrknob {

/// Unit view direction for a heading/pitch (degrees) in an OpenGL-style frame.
Vec3 dir_from_heading_pitch(double heading_deg, double pitch_deg);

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
};
CameraPose camera_from_modelview(const float m[16]);

/// Inverse of a rigid (rotation + translation) transform.
Mat4 rigid_inverse(const Mat4& m);

} // namespace vrknob
