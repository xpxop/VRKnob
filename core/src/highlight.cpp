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

/// Billboard size for a light covering about `radius` metres. LIGHT_CUSTOM sizes are X-Plane's
/// own units; 5 x radius matched the control in the halo test (2026-12-12).
double billboard_size(double radius) { return radius * 5; }

std::string custom_light(const Vec3& p, Rgba c, double alpha, double size, const std::string& light_ref) {
    return std::format("LIGHT_CUSTOM {} {} {} {} {} {} {} {} 0 0 1 1 {}\n", num(p.x), num(p.y), num(p.z), num(c.r),
                       num(c.g), num(c.b), num(std::clamp(alpha, 0.0, 1.0)), num(size), light_ref);
}

/// Lights of the light styles (halo, glass) for ring radius r.
std::string light_lines(const HighlightLook& look, double r, bool locked, const std::string& light_ref) {
    const Rgba& c = locked ? look.locked_color : look.focus_color;
    std::string s;
    if (look.style == HighlightStyle::Glass) {
        const double a = look.glass_brightness * (locked ? 1.3 : 1.0);
        return custom_light({}, c, a, look.glass_size * billboard_size(r), light_ref);
    }
    const int n = std::max(1, look.halo_dots);
    const double grow = locked ? 1.3 : 1.0;
    if (n == 1) return custom_light({}, c, look.light_brightness, look.light_size * billboard_size(r) * grow, light_ref);
    const double rr = r + width_m(look, false) / 2;
    for (int k = 0; k < n; ++k) {
        const double ang = 2 * kPi * k / n;
        s += custom_light({rr * std::cos(ang), rr * std::sin(ang), 0}, c, look.light_brightness,
                          look.light_size * 0.05 * grow, light_ref);
    }
    return s;
}

/// One ANIM block per facing variant (X-Plane hides lights with ANIM_hide like geometry).
std::string variant_block(int v, const std::string& variant_ref, const std::string& body) {
    return std::format("ANIM_begin\nANIM_hide -100000 {:.2f} {}\nANIM_hide {:.2f} 100000 {}\n", v - 0.5, variant_ref,
                       v + 0.5, variant_ref) +
           body + "ANIM_end\n";
}

} // namespace

int FacingSizes::size(double r) {
    if (r <= kMinRadius) return 0;
    const int k = static_cast<int>(std::ceil(std::log(r / kMinRadius) / std::log(kStep) - 1e-9));
    return std::clamp(k, 0, kCount - 1);
}

double FacingSizes::radius(int k) { return kMinRadius * std::pow(kStep, k); }

double ring_radius(const HighlightLook& look, double control_radius) {
    if (look.ring_size == RingSize::Absolute) return std::max(0.0, look.ring_diameter_mm) * 0.0005;
    if (look.ring_gap < 0) return control_radius * (1 + std::max(-0.95, look.ring_gap));
    return std::max(control_radius * (1 + look.ring_gap), control_radius + std::max(0.0, look.ring_gap_min_mm) * 0.001);
}

int facing_variant(const HighlightLook& look, double control_radius, bool locked) {
    return FacingSizes::size(ring_radius(look, control_radius)) * 2 + (locked ? 1 : 0);
}

int flashlight_variant(double control_radius, bool locked) {
    return FacingSizes::size(control_radius) * 2 + (locked ? 1 : 0);
}

std::string glow_header(const HighlightLook& look, const std::string& lit) {
    if (!look.glow || is_light(look.style)) return {};
    std::string h = std::format("TEXTURE_LIT {}\n", lit);
    if (look.glow_luminance > 0) h += std::format("GLOBAL_luminance {}\n", num(look.glow_luminance));
    return h;
}

std::string make_flashlight_object(const HighlightLook& look, const std::string& texture,
                                   const std::string& variant_ref, const std::string& light_ref) {
    std::string s = std::format("I\n800\nOBJ\n\nTEXTURE {}\nTEXTURE_LIT {}\nPOINT_COUNTS 0 0 0 0\n\n", texture, texture);
    for (int k = 0; k < FacingSizes::kCount; ++k)
        for (int l = 0; l < 2; ++l) {
            // A spot between the eye and the control (radius r), aimed at it (-z).
            const double r = FacingSizes::radius(k);
            const bool locked = l == 1;
            const Rgba& c = locked ? look.locked_color : look.focus_color;
            const double d = 2 * r + 0.02;
            const double reach = std::max(0.1, look.flashlight_size) * (d + 2 * r) * (locked ? 1.2 : 1.0);
            const double semi = std::cos(std::atan(1.5 * r / d) * (locked ? 1.2 : 1.0));
            s += variant_block(2 * k + l, variant_ref,
                               std::format("LIGHT_SPILL_CUSTOM 0 0 {} {} {} {} {} {} 0 0 -1 {} {}\n", num(d),
                                           num(c.r), num(c.g), num(c.b),
                                           num(std::clamp(look.flashlight_brightness, 0.0, 1.0)), num(reach),
                                           num(semi), light_ref));
        }
    return s;
}

std::vector<Vec3> spread_points(const std::vector<Triangle>& tris, int max_points, double& spacing) {
    double area = 0;
    for (const auto& t : tris) area += 0.5 * length(cross(t.b - t.a, t.c - t.a));
    max_points = std::max(1, max_points);
    // Disc packing covers about 0.9 of the area; a little wider keeps us under max_points.
    spacing = std::max(0.002, std::sqrt(area / max_points) * 1.1);
    // Candidates: a barycentric grid per triangle, about spacing / 3 apart (capped).
    std::vector<Vec3> cand;
    for (const auto& t : tris) {
        const double edge = std::max({length(t.b - t.a), length(t.c - t.b), length(t.a - t.c)});
        const int n = std::clamp(static_cast<int>(std::ceil(edge / (spacing / 3))), 1, 30);
        for (int i = 0; i <= n; ++i)
            for (int j = 0; i + j <= n; ++j) {
                const double u = static_cast<double>(i) / n, v = static_cast<double>(j) / n;
                cand.push_back(t.a + (t.b - t.a) * u + (t.c - t.a) * v);
            }
        if (cand.size() > 60000) break;
    }
    std::vector<Vec3> out;
    for (const Vec3& p : cand) {
        if (static_cast<int>(out.size()) >= max_points) break;
        if (std::none_of(out.begin(), out.end(), [&](const Vec3& q) { return length(p - q) < spacing; }))
            out.push_back(p);
    }
    return out;
}

std::string make_glass_shell_object(const std::vector<AnimatedGroup>& groups, const HighlightLook& look,
                                    Rgba color, const std::string& texture, const std::string& light_ref) {
    auto area_of = [](const std::vector<Triangle>& tris) {
        double a = 0;
        for (const auto& t : tris) a += 0.5 * length(cross(t.b - t.a, t.c - t.a));
        return a;
    };
    double all_area = 0;
    for (const auto& g : groups) all_area += area_of(g.tris);
    // Billboards about as far apart as kGlassShellLights spread over the whole control, each a
    // little wider than half that distance so neighbours overlap.
    const double spacing = std::max(0.002, std::sqrt(all_area / kGlassShellLights) * 1.1);
    const double size = look.glass_size * billboard_size(spacing * 0.75);
    std::string s = std::format("I\n800\nOBJ\n\nTEXTURE {}\nTEXTURE_LIT {}\nPOINT_COUNTS 0 0 0 0\n\n", texture, texture);
    for (const auto& g : groups) {
        const double share_f = kGlassShellLights * area_of(g.tris) / std::max(1e-12, all_area);
        const int share = std::max(1, static_cast<int>(std::lround(share_f)));
        double gs = 0;
        const auto pts = spread_points(g.tris, share, gs);
        if (pts.empty()) continue;
        if (!g.chain.empty()) {
            s += "ANIM_begin\n";
            for (const auto& op : g.chain) s += anim_op_text(op);
        }
        for (const Vec3& p : pts) s += custom_light(p, color, look.glass_brightness, size, light_ref);
        if (!g.chain.empty()) s += "ANIM_end\n";
    }
    return s;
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
        const bool flat = look.style == HighlightStyle::Glass || look.light_falloff == LightFalloff::Flat;
        const std::string& tex = flat ? files.glass : files.halo;
        std::string s = std::format("I\n800\nOBJ\n\nTEXTURE {}\nTEXTURE_LIT {}\nPOINT_COUNTS 0 0 0 0\n\n", tex, tex);
        for (int k = 0; k < FacingSizes::kCount; ++k)
            for (int l = 0; l < 2; ++l)
                s += variant_block(2 * k + l, variant_ref, light_lines(look, FacingSizes::radius(k), l == 1, light_ref));
        return s;
    }
    std::vector<ObjVariant> v;
    for (int k = 0; k < FacingSizes::kCount; ++k) {
        const double r = FacingSizes::radius(k);
        v.push_back({shape(look, r, false), focus});
        v.push_back({shape(look, r, true), locked});
    }
    if (look.style == HighlightStyle::Dither) {
        const double period = std::max(0.0001, look.dither_cell_mm * 0.001) * kDitherCellsPerTile;
        return make_obj8_variants(v, files.dither, variant_ref, glow_header(look, files.dither), "ATTR_no_blend 0.5\n",
                                  period);
    }
    return make_obj8_variants(v, files.palette, variant_ref, glow_header(look, files.lit));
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

std::vector<std::uint8_t> glass_png() {
    constexpr int n = 64;
    std::vector<std::uint8_t> rgba(static_cast<std::size_t>(n * n * 4), 255);
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x) {
            const double dx = (x + 0.5) / n * 2 - 1, dy = (y + 0.5) / n * 2 - 1;
            const double d = std::sqrt(dx * dx + dy * dy);
            // Even up to 0.6 of the radius, then a smooth edge to 0.
            const double e = std::clamp((1 - d) / 0.4, 0.0, 1.0);
            const double a = e * e * (3 - 2 * e);
            rgba[static_cast<std::size_t>((y * n + x) * 4 + 3)] = static_cast<std::uint8_t>(a * 255 + 0.5);
        }
    return encode_png_rgba(n, n, rgba);
}

} // namespace vrknob
