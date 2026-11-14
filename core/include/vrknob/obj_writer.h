#pragma once
// Generates small OBJ8 files and a PNG palette at runtime, used for overlays drawn with
// XPLMInstance (the head-probe reticle and target highlights; later the MVP marker).

#include "vrknob/math.h"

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
