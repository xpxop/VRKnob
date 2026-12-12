// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop

#pragma once
// "Facing" highlights (styles Ring ... Spill, see HighlightStyle): one shared object per look,
// placed every frame at the front of the control's bounding sphere and turned to the eye (local -z
// points from the eye to the control, +z back to the eye). Variant 2k = focus, 2k+1 = locked, for
// ring radius FacingSizes::radius(k); the plugin picks the variant with facing_variant().
//
// X-Plane 12 draws plugin instances solid (no alpha blending, no "glass lighting", see the status
// log 2026-11-15), so less intrusive looks come from less geometry (brackets, dashed), screen-door
// patterns (dither), self-lit surfaces (glow: TEXTURE_LIT on a black base, not lit by the sun) or
// light billboards / spill lights (halo, spill), which X-Plane blends itself.

#include "vrknob/math.h"
#include "vrknob/obj8.h"
#include "vrknob/obj_writer.h"
#include "vrknob/settings.h"

#include <cstdint>
#include <string>
#include <vector>

namespace vrknob {

/// Ring radii of the facing object's variants: kMinRadius * kStep^k, about 6 mm to 15 cm.
struct FacingSizes {
    static constexpr double kMinRadius = 0.006;
    static constexpr double kStep = 1.05;
    static constexpr int kCount = 67;
    /// Smallest size whose radius is >= r (the ring never cuts into the control).
    static int size(double r);
    static double radius(int size);
};

/// Inner radius of the ring around a control of radius `control_radius` (m): radius * (1 +
/// ring_gap), at least ring_gap_min_mm more than the radius.
double ring_radius(const HighlightLook& look, double control_radius);
/// Variant of the facing object for a control of radius `control_radius`.
int facing_variant(const HighlightLook& look, double control_radius, bool locked);

/// Texture files a facing object refers to (written next to it by the plugin).
struct FacingFiles {
    std::string palette = "palette.png"; ///< colour cells (focus / locked UVs point here)
    std::string lit = "palette_lit.png"; ///< the palette with alpha 1: glow's light colour
    std::string black = "black.png";     ///< black_png(): glow's base colour
    std::string halo = "halo.png";       ///< halo_png(): halo's light billboard
    std::string dither;                  ///< dither_png() of the colour (dither: one object per colour)
};

/// Dither cells per texture tile side (dither_png).
inline constexpr int kDitherCellsPerTile = 8;

/// OBJ8 text of the facing object of `look` (a facing style). Dither: the texture is
/// `files.dither` (one colour), so the plugin writes one object per colour (focus, locked). `focus` / `locked` = palette cells of
/// the two colours; `variant_ref` = instance dataref selecting the variant; `light_ref` = a
/// float-array dataref for the lights' parameters (VRKnob's pass-through, see controller.cpp).
std::string make_facing_object(const HighlightLook& look, UV focus, UV locked, const FacingFiles& files,
                               const std::string& variant_ref, const std::string& light_ref);

/// Ring arcs: `count` arcs of `duty` (0..1) of their 360/count degrees each, centred on
/// start_deg + k * 360/count, between `inner` and `outer`, in the XY plane.
std::vector<Triangle> make_arcs(double inner, double outer, int count, double duty, double start_deg);

/// 64x64 checkerboard of kDitherCellsPerTile cells per side: `color` (opaque) and transparent;
/// drawn with ATTR_no_blend (alpha test), it repeats seamlessly.
std::vector<std::uint8_t> dither_png(Rgba color);
/// 4x4 opaque black PNG.
std::vector<std::uint8_t> black_png();
/// 64x64 white PNG with a soft round alpha falloff (light billboard).
std::vector<std::uint8_t> halo_png();

} // namespace vrknob
