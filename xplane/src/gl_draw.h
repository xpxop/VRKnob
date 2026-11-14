#pragma once
// Minimal immediate-mode OpenGL helpers for drawing overlays in X-Plane's local world frame
// from an xplm_Phase_Modern3D draw callback. Depth testing is off: overlays are always visible.

#include "vrknob/math.h"

#include <vector>

namespace vrknob::xp::gl {

struct Color {
    float r = 1, g = 1, b = 1, a = 1;
};

/// RAII scope: loads X-Plane's projection/modelview (from the draw-callback datarefs),
/// enables alpha blending, disables depth test and culling; restores everything on exit.
class WorldScope {
public:
    WorldScope(const float projection[16], const float modelview[16]);
    ~WorldScope();
    WorldScope(const WorldScope&) = delete;
    WorldScope& operator=(const WorldScope&) = delete;
};

/// Draws independent line segments (pts[0]-pts[1], pts[2]-pts[3], ...).
void lines(const std::vector<Vec3>& pts, Color c, float width);
void triangles(const std::vector<Triangle>& tris, Color c);
/// Circle in the plane spanned by `right` and `up`.
void circle(const Vec3& center, const Vec3& right, const Vec3& up, double radius, Color c,
            float width, int segments = 48);
/// Filled disc in the plane spanned by `right` and `up`.
void disc(const Vec3& center, const Vec3& right, const Vec3& up, double radius, Color c,
          int segments = 24);

} // namespace vrknob::xp::gl
