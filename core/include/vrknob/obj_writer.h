// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop

#pragma once
// Generates small OBJ8 files and a PNG palette at runtime, used for overlays drawn with
// XPLMInstance (the head-probe reticle and target highlights; later the MVP marker).

#include "vrknob/math.h"
#include "vrknob/obj8.h"
#include "vrknob/settings.h"

#include <cstdint>
#include <string>
#include <vector>

namespace vrknob {

/// Texture coordinate (0..1).
struct UV {
    double s = 0.5, t = 0.5;
};

/// OBJ8 text for `tris`, all mapped to one texture coordinate (a palette cell).
/// Faces are drawn double-sided (ATTR_no_cull) and cast no shadows.
std::string make_obj8(const std::vector<Triangle>& tris, const std::string& texture, UV uv);

/// One geometry variant of a multi-variant object.
struct ObjVariant {
    std::vector<Triangle> tris;
    UV uv;
};

/// OBJ8 text whose variant k is visible only while `dataref` is k (|value - k| < 0.5). Used with
/// XPLMInstance: the dataref is listed at XPLMCreateInstance and set per instance, so one object
/// can switch colour (focus/locked) or size without destroying the instance.
/// With an empty `dataref` all variants are drawn.
std::string make_obj8_variants(const std::vector<ObjVariant>& variants, const std::string& texture,
                               const std::string& dataref);

/// One animated group of a generated object: an animation chain (outermost first) around triangles.
/// OBJ8 text for animated groups, duplicated
/// once per entry of `uvs`; copy k is visible only while `variant_dataref` is k. Used for highlights
/// that follow the aircraft's own animations.
struct AnimatedGroup {
    std::vector<AnimOp> chain;
    std::vector<Triangle> tris;
};
/// Optional look of an animated object.
struct ObjStyle {
    std::string header;   ///< extra header lines after TEXTURE (e.g. kGlassHeader)
    std::string attrs;    ///< extra attribute lines before the geometry (e.g. "ATTR_no_blend 0.5\n")
    double uv_period = 0; ///< > 0: texture repeats every uv_period metres, projected per triangle
                          ///< on its dominant plane (grid textures); 0: every vertex uses uvs[k]
};
std::string make_obj8_animated(const std::vector<AnimatedGroup>& groups, const std::vector<UV>& uvs,
                               const std::string& texture, const std::string& variant_dataref,
                               const ObjStyle& style = {});

/// Header for see-through overlays. X-Plane 12 draws objects as solid surfaces unless they are
/// marked like Laminar's cockpit glass (BLEND_GLASS); no specular so sunlight doesn't turn them white.
inline constexpr const char* kGlassHeader = "BLEND_GLASS\nGLOBAL_specular 0\n";

/// The OBJ8 lines for one animation op (ANIM_trans/rotate[_begin/_key/_end], ANIM_hide/show).
std::string anim_op_text(const AnimOp& op);

/// Scales triangles about `center` by `factor`, then pushes vertices `extra` metres further out,
/// giving a slightly larger shell around the original geometry.
std::vector<Triangle> inflate(const std::vector<Triangle>& tris, const Vec3& center, double factor,
                              double extra);

/// A flat cross in the object's XY plane (facing -z), centred on the origin: four arms from
/// `gap` to `arm` metres, `thickness` metres wide, plus a centre square of `thickness`.
std::vector<Triangle> make_reticle(double arm, double gap, double thickness);

/// Encodes an RGBA8 image (row-major, top row first) as an uncompressed PNG.
std::vector<std::uint8_t> encode_png_rgba(int width, int height,
                                          const std::vector<std::uint8_t>& rgba);

/// Palette of up to 16 colours: a 16x16 PNG with a 4x4 grid of 4x4-pixel cells.
std::vector<std::uint8_t> palette_png(const std::vector<Rgba>& colors);
/// Texture coordinate of the centre of palette cell `i`.
UV palette_uv(std::size_t i);

/// Head-locked cross drawn at the gaze hit point. Its size is chosen per distance so it always
/// covers about the same angle; variant k is made for distance kMinDistance * kStep^k.
struct CrossSizes {
    static constexpr double kMinDistance = 0.25;
    static constexpr double kStep = 1.15;
    static constexpr int kCount = 20; ///< up to about 3.5 m
    static constexpr double kArmDeg = 0.95, kGapDeg = 0.3, kThicknessDeg = 0.11;
    static int variant(double distance);
    static double distance(int variant);
    static std::vector<ObjVariant> make(UV uv);
};

/// A flat ring (annulus) in the object's XY plane, facing -z, centred on the origin.
std::vector<Triangle> make_ring(double inner, double outer, int segments = 48);

/// Highlight ring around a control, one size per variant pair: variant 2k = focus, 2k+1 = locked
/// (thicker) for radius kMinRadius * kStep^k.
struct RingSizes {
    static constexpr double kMinRadius = 0.006;
    static constexpr double kStep = 1.15;
    static constexpr int kCount = 24; ///< up to about 0.15 m
    static int size(double radius);
    static double radius(int size);
    static std::vector<ObjVariant> make(UV focus, UV locked);
};

/// A thin beam along -z from the origin to z = -length: two crossed quads (visible from any side).
std::vector<Triangle> make_beam(double length, double width);

/// Laser of a VR controller, one length per variant: kMinLength * kStep^k. The instance sits at
/// the controller, its -z axis along the pointing ray; `variant()` picks the longest beam that
/// doesn't reach past `length`, so it ends at (just before) the surface the laser hits.
struct LaserSizes {
    static constexpr double kMinLength = 0.05;
    static constexpr double kStep = 1.04;
    static constexpr int kCount = 105; ///< up to about 3 m
    static constexpr double kWidth = 0.002;
    static int variant(double length);
    static double length(int variant);
    static std::vector<ObjVariant> make(UV uv);
};

/// Grid texture for see-through "mesh" highlights: 64x64, opaque lines of `color` (its alpha is
/// ignored) along the top and left edge, transparent elsewhere; repeats seamlessly.
std::vector<std::uint8_t> mesh_png(Rgba color, int line_px = 12);

/// Overlay palette: a 2x2 grid of 8x8 colour cells.
struct Palette {
    static constexpr int kSize = 16;
    static constexpr UV kGreen{0.25, 0.75};   ///< top-left (t measured from the bottom)
    static constexpr UV kYellow{0.75, 0.75};  ///< top-right
    static constexpr UV kMagenta{0.25, 0.25}; ///< bottom-left
    static constexpr UV kWhite{0.75, 0.25};   ///< bottom-right
    static std::vector<std::uint8_t> png();
};

} // namespace vrknob
