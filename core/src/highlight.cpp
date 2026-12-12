// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop

#include "vrknob/highlight.h"

#include <algorithm>
#include <cmath>
#include <format>

namespace vrknob {

namespace {

/// Number for OBJ text: fixed-point, never exponent notation (X-Plane doesn't parse "8e-04").
std::string num(double v) {
    std::string s = std::format("{:.6f}", v);
    while (s.ends_with('0')) s.pop_back();
    if (s.ends_with('.')) s.pop_back();
    if (s == "-0") s = "0";
    return s;
}

/// Segments of a full circle of radius r: enough to look round, few for small rings.
int segments_for(double r) { return std::clamp(static_cast<int>(std::lround(r / 0.0012)), 24, 64); }

/// Quad of a ring sector between angles a0..a1 (radians) and radii r0..r1.
void sector(std::vector<Triangle>& out, double r0, double r1, double a0, double a1) {
    const Vec3 i0{r0 * std::cos(a0), r0 * std::sin(a0), 0}, i1{r0 * std::cos(a1), r0 * std::sin(a1), 0};
    const Vec3 o0{r1 * std::cos(a0), r1 * std::sin(a0), 0}, o1{r1 * std::cos(a1), r1 * std::sin(a1), 0};
    out.push_back({i0, o0, o1});
    out.push_back({i0, o1, i1});
}

double width_m(const HighlightLook& look, bool locked) {
    const double w = std::max(0.0001, look.ring_width_mm * 0.001);
    return locked ? w * std::max(1.0, look.ring_locked_width) : w;
}

std::vector<Triangle> shape(const HighlightLook& look, double r, bool locked) {
    const double w = width_m(look, locked);
    switch (look.style) {
    case HighlightStyle::Brackets: return make_arcs(r, r + w, 4, 0.4, 45);
    case HighlightStyle::Dashed: return make_arcs(r, r + w, 12, 0.5, 0);
    default: return make_ring(r, r + w, segments_for(r));
    }
}

std::string light_lines(const HighlightLook& look, double r, bool locked, const std::string& light_ref) {
    const Rgba& c = locked ? look.locked_color : look.focus_color;
    const double a = std::clamp(look.light_brightness, 0.0, 1.0);
    std::string s;
    if (look.style == HighlightStyle::Halo) {
        // Billboards; their size is in X-Plane's own units (not metres), hence the factor.
        const int n = std::max(1, look.halo_dots);
        const double grow = locked ? 1.3 : 1.0;
        if (n == 1) {
            s += std::format("LIGHT_CUSTOM 0 0 0 {} {} {} {} {} 0 0 1 1 {}\n", num(c.r), num(c.g), num(c.b), num(a),
                             num(look.light_size * r * 5 * grow), light_ref);
        } else {
            const double rr = r + width_m(look, false) / 2;
            for (int k = 0; k < n; ++k) {
                const double ang = 2 * kPi * k / n;
                s += std::format("LIGHT_CUSTOM {} {} 0 {} {} {} {} {} 0 0 1 1 {}\n", num(rr * std::cos(ang)),
                                 num(rr * std::sin(ang)), num(c.r), num(c.g), num(c.b), num(a),
                                 num(look.light_size * 0.05 * grow), light_ref);
            }
        }
    } else { // Spill: a spot between the eye and the control, aimed at it.
        const double d = 2 * r + 0.02;
        const double reach = look.light_size * (d + 2 * r) * (locked ? 1.2 : 1.0);
        const double semi = std::cos(std::atan(1.5 * r / d));
        s += std::format("LIGHT_SPILL_CUSTOM 0 0 {} {} {} {} {} {} 0 0 -1 {} {}\n", num(d), num(c.r), num(c.g),
                         num(c.b), num(a), num(reach), num(semi), light_ref);
    }
    return s;
}

} // namespace

int FacingSizes::size(double r) {
    if (r <= kMinRadius) return 0;
    const int k = static_cast<int>(std::ceil(std::log(r / kMinRadius) / std::log(kStep) - 1e-9));
    return std::clamp(k, 0, kCount - 1);
}

double FacingSizes::radius(int k) { return kMinRadius * std::pow(kStep, k); }

double ring_radius(const HighlightLook& look, double control_radius) {
    return std::max(control_radius * (1 + std::max(0.0, look.ring_gap)),
                    control_radius + std::max(0.0, look.ring_gap_min_mm) * 0.001);
}

int facing_variant(const HighlightLook& look, double control_radius, bool locked) {
    return FacingSizes::size(ring_radius(look, control_radius)) * 2 + (locked ? 1 : 0);
}

std::vector<Triangle> make_arcs(double inner, double outer, int count, double duty, double start_deg) {
    std::vector<Triangle> out;
    count = std::max(1, count);
    const double period = 2 * kPi / count, span = period * std::clamp(duty, 0.01, 1.0);
    const int seg = std::max(2, segments_for(inner) / count);
    for (int k = 0; k < count; ++k) {
        const double mid = deg_to_rad(start_deg) + k * period;
        for (int i = 0; i < seg; ++i)
            sector(out, inner, outer, mid - span / 2 + span * i / seg, mid - span / 2 + span * (i + 1) / seg);
    }
    return out;
}

std::string make_facing_object(const HighlightLook& look, UV focus, UV locked, const FacingFiles& files,
                               const std::string& variant_ref, const std::string& light_ref) {
    if (is_light(look.style)) {
        // Lights only, one ANIM block per variant (X-Plane hides lights with ANIM_hide like geometry).
        const std::string tex = look.style == HighlightStyle::Halo ? files.halo : files.palette;
        std::string s = std::format("I\n800\nOBJ\n\nTEXTURE {}\nTEXTURE_LIT {}\nPOINT_COUNTS 0 0 0 0\n\n", tex, tex);
        for (int k = 0; k < FacingSizes::kCount; ++k)
            for (int l = 0; l < 2; ++l) {
                const double v = 2 * k + l;
                s += std::format("ANIM_begin\nANIM_hide -100000 {:.2f} {}\nANIM_hide {:.2f} 100000 {}\n", v - 0.5,
                                 variant_ref, v + 0.5, variant_ref);
                s += light_lines(look, FacingSizes::radius(k), l == 1, light_ref);
                s += "ANIM_end\n";
            }
        return s;
    }
    std::vector<ObjVariant> v;
    for (int k = 0; k < FacingSizes::kCount; ++k) {
        const double r = FacingSizes::radius(k);
        v.push_back({shape(look, r, false), focus});
        v.push_back({shape(look, r, true), locked});
    }
    if (look.style == HighlightStyle::Glow) {
        // Black base (the sun lights nothing), the colour comes from the lit texture only.
        std::string header = std::format("TEXTURE_LIT {}\n", files.lit);
        if (look.glow_luminance > 0) header += std::format("GLOBAL_luminance {}\n", num(look.glow_luminance));
        return make_obj8_variants(v, files.black, variant_ref, header);
    }
    if (look.style == HighlightStyle::Dither) {
        const double period = std::max(0.0001, look.dither_cell_mm * 0.001) * kDitherCellsPerTile;
        return make_obj8_variants(v, files.dither, variant_ref, {}, "ATTR_no_blend 0.5\n", period);
    }
    return make_obj8_variants(v, files.palette, variant_ref);
}

std::vector<std::uint8_t> dither_png(Rgba color) {
    constexpr int n = 64, cell = n / kDitherCellsPerTile;
    std::vector<std::uint8_t> rgba(static_cast<std::size_t>(n * n * 4), 0);
    auto byte = [](float f) { return static_cast<std::uint8_t>(std::clamp(f, 0.0f, 1.0f) * 255.0f + 0.5f); };
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x) {
            if ((x / cell + y / cell) % 2) continue; // transparent cell
            auto* p = &rgba[static_cast<std::size_t>((y * n + x) * 4)];
            p[0] = byte(color.r), p[1] = byte(color.g), p[2] = byte(color.b), p[3] = 255;
        }
    return encode_png_rgba(n, n, rgba);
}

std::vector<std::uint8_t> black_png() {
    std::vector<std::uint8_t> rgba(4 * 4 * 4, 0);
    for (std::size_t i = 3; i < rgba.size(); i += 4) rgba[i] = 255;
    return encode_png_rgba(4, 4, rgba);
}

std::vector<std::uint8_t> halo_png() {
    constexpr int n = 64;
    std::vector<std::uint8_t> rgba(static_cast<std::size_t>(n * n * 4), 255);
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x) {
            const double dx = (x + 0.5) / n * 2 - 1, dy = (y + 0.5) / n * 2 - 1;
            const double d = std::min(1.0, std::sqrt(dx * dx + dy * dy));
            const double a = std::pow(1 - d, 2); // soft falloff to the edge
            rgba[static_cast<std::size_t>((y * n + x) * 4 + 3)] = static_cast<std::uint8_t>(a * 255 + 0.5);
        }
    return encode_png_rgba(n, n, rgba);
}

} // namespace vrknob
