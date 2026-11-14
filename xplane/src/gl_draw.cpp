#include "gl_draw.h"

#if IBM
#include <windows.h>
#endif
#include <GL/gl.h>

#include <XPLMGraphics.h>

#include <cmath>

namespace vrknob::xp::gl {

WorldScope::WorldScope(const float projection[16], const float modelview[16]) {
    // fog, textures, lighting, alpha test off; alpha blending on; depth test and write off.
    XPLMSetGraphicsState(0, 0, 0, 0, 1, 0, 0);
    glPushAttrib(GL_ENABLE_BIT | GL_LINE_BIT | GL_CURRENT_BIT | GL_COLOR_BUFFER_BIT);
    glDisable(GL_CULL_FACE);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glMatrixMode(GL_PROJECTION);
    glPushMatrix();
    glLoadMatrixf(projection);
    glMatrixMode(GL_MODELVIEW);
    glPushMatrix();
    glLoadMatrixf(modelview);
}

WorldScope::~WorldScope() {
    glMatrixMode(GL_PROJECTION);
    glPopMatrix();
    glMatrixMode(GL_MODELVIEW);
    glPopMatrix();
    glPopAttrib();
}

namespace {
void color(Color c) { glColor4f(c.r, c.g, c.b, c.a); }
void vertex(const Vec3& v) { glVertex3d(v.x, v.y, v.z); }
} // namespace

void lines(const std::vector<Vec3>& pts, Color c, float width) {
    glLineWidth(width);
    color(c);
    glBegin(GL_LINES);
    for (const auto& p : pts) vertex(p);
    glEnd();
}

void triangles(const std::vector<Triangle>& tris, Color c) {
    color(c);
    glBegin(GL_TRIANGLES);
    for (const auto& t : tris) {
        vertex(t.a);
        vertex(t.b);
        vertex(t.c);
    }
    glEnd();
}

void circle(const Vec3& center, const Vec3& right, const Vec3& up, double radius, Color c,
            float width, int segments) {
    glLineWidth(width);
    color(c);
    glBegin(GL_LINE_LOOP);
    for (int i = 0; i < segments; ++i) {
        const double a = 2 * kPi * i / segments;
        vertex(center + right * (std::cos(a) * radius) + up * (std::sin(a) * radius));
    }
    glEnd();
}

void disc(const Vec3& center, const Vec3& right, const Vec3& up, double radius, Color c,
          int segments) {
    color(c);
    glBegin(GL_TRIANGLE_FAN);
    vertex(center);
    for (int i = 0; i <= segments; ++i) {
        const double a = 2 * kPi * i / segments;
        vertex(center + right * (std::cos(a) * radius) + up * (std::sin(a) * radius));
    }
    glEnd();
}

} // namespace vrknob::xp::gl
