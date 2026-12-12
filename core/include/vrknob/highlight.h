// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop

#pragma once
// "Facing" highlights (styles Ring ... LightDot, see HighlightStyle): one shared object per look,
// placed every frame at the front of the control's bounding sphere and turned to the eye (local -z
// points from the eye to the control, +z back to the eye). Variant 2k = focus, 2k+1 = locked, for
// ring radius FacingSizes::radius(k); the plugin picks the variant with facing_variant().
//
// X-Plane 12 draws plugin instances solid (no alpha blending, no "glass lighting", see the status
// log 2026-11-15), so less intrusive looks come from less geometry (brackets, dashed), screen-door
// patterns (dither), self-lit textures (the glow switch: TEXTURE_LIT, shows at night) or light
// billboards / spill lights (halo, light dot, dotted shell, the flashlight), which X-Plane blends itself.

#include "vrknob/math.h"
#include "vrknob/obj8.h"
#include "vrknob/obj_writer.h"
#include "vrknob/settings.h"

#include <cstdint>
#include <string>
#include <vector>

namespace vrknob {

/// Ring radii of the facing object's variants: kMinRadius * kStep^k, about 1.5 mm to 15 cm.
struct FacingSizes {
    static constexpr double kMinRadius = 0.0015;
    static constexpr double kStep = 1.05;
    static constexpr int kCount = 96;
    /// Smallest size whose radius is >= r (the ring never cuts into the control).
    static int size(double r);
    static double radius(int size);
};

/// Inner radius of the ring around a control of radius `control_radius` (m). Relative: radius *
/// (1 + ring_gap), at least ring_gap_min_mm more than the radius while ring_gap >= 0. Absolute:
/// ring_diameter_mm / 2 for every control.
double ring_radius(const HighlightLook& look, double control_radius);
/// Variant of the facing object for a control of radius `control_radius`.
int facing_variant(const HighlightLook& look, double control_radius, bool locked);
/// Variant of the flashlight object (make_flashlight_object) for a control of radius `control_radius`.
int flashlight_variant(double control_radius, bool locked);

/// Texture files a facing object refers to (written next to it by the plugin).
struct FacingFiles {
    std::string palette = "palette.png"; ///< colour cells (focus / locked UVs point here)
    std::string lit = "palette_lit.png"; ///< the palette with alpha 1: the glow's light colour
    std::string halo = "halo.png";       ///< halo_png(): soft light billboard
    std::string glass = "glass.png";     ///< glass_png(): flat light billboard
    std::string dither;                  ///< dither_png() of the colour (dither: one object per colour)
};

/// LIGHT_CUSTOM size of a billboard covering about `radius` metres (X-Plane's own units; calibrated
/// with the 1-light halo, 2026-12-12).
double billboard_size(double radius);

/// Header lines of the glow switch (TEXTURE_LIT `lit`, GLOBAL_luminance); "" while it is off or the
/// style is made of lights.
std::string glow_header(const HighlightLook& look, const std::string& lit);

/// Dither cells per texture tile side (dither_png).
inline constexpr int kDitherCellsPerTile = 8;

/// OBJ8 text of the facing object of `look` (a facing style). Dither: the texture is
/// `files.dither` (one colour), so the plugin writes one object per colour (focus, locked). `focus` / `locked` = palette cells of
/// the two colours; `variant_ref` = instance dataref selecting the variant; `light_ref` = a
/// float-array dataref for the lights' parameters (VRKnob's pass-through, see controller.cpp).
std::string make_facing_object(const HighlightLook& look, UV focus, UV locked, const FacingFiles& files,
                               const std::string& variant_ref, const std::string& light_ref);

/// The flashlight: a spot light (LIGHT_SPILL_CUSTOM) in front of the control, aimed at it; placed
/// like a facing object (variant = flashlight_variant()). Lights only, `texture` is a formality.
std::string make_flashlight_object(const HighlightLook& look, const std::string& texture,
                                   const std::string& variant_ref, const std::string& light_ref);

/// Dots of a dotted shell per control, shared out by area (at least one per animated part, so a
/// control of many small parts can have a few more).
inline constexpr int kDottedShellLights = 40;
/// Billboard positions spread evenly over `tris` (at most `max_points`, about equally spaced);
/// `spacing` gets their distance.
std::vector<Vec3> spread_points(const std::vector<Triangle>& tris, int max_points, double& spacing);
/// Dotted shell of one control in one colour: flat light dots of dot_size_mm spread over the surface
/// of each group (inside its animation chain, so they follow the control), alpha dot_brightness;
/// about kDottedShellLights in all.
std::string make_dotted_shell_object(const std::vector<AnimatedGroup>& groups, const HighlightLook& look,
                                    Rgba color, const std::string& texture, const std::string& light_ref);

/// Ring arcs: `count` arcs of `duty` (0..1) of their 360/count degrees each, centred on
/// start_deg + k * 360/count, between `inner` and `outer`, in the XY plane.
std::vector<Triangle> make_arcs(double inner, double outer, int count, double duty, double start_deg);

/// 64x64 checkerboard of kDitherCellsPerTile cells per side: `color` (opaque) and transparent;
/// drawn with ATTR_no_blend (alpha test), it repeats seamlessly.
std::vector<std::uint8_t> dither_png(Rgba color);
/// 64x64 white PNG with a soft round alpha falloff (light billboard).
std::vector<std::uint8_t> halo_png();
/// 64x64 white PNG: an even disc with a soft edge (flat light billboard, no hot centre).
std::vector<std::uint8_t> glass_png();

} // namespace vrknob
