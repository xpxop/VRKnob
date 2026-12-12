// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop

#include "vrknob/obj_writer.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <map>

namespace vrknob {

std::string make_obj8_variants(const std::vector<ObjVariant>& variants, const std::string& texture,
                               const std::string& dataref, const std::string& header, const std::string& attrs,
                               double uv_period) {
    // Shared vertices: rings and arcs reuse each corner several times.
    std::string vts;
    std::vector<std::size_t> idx;
    std::map<std::string, std::size_t> seen;
    for (const auto& v : variants)
        for (const auto& t : v.tris) {
            const Vec3 nrm = normalize(cross(t.b - t.a, t.c - t.a));
            // Near-zero values as 0 (no "-0.0000"), so equal vertices print equally.
            auto z = [](double x, double eps) { return std::abs(x) < eps ? 0.0 : x; };
            for (const Vec3& p : {t.a, t.b, t.c}) {
                const UV uv = uv_period > 0 ? UV{p.x / uv_period, p.y / uv_period} : v.uv;
                std::string line = std::format("VT {:.6f} {:.6f} {:.6f} {:.4f} {:.4f} {:.4f} {:.4f} {:.4f}\n",
                                               z(p.x, 5e-7), z(p.y, 5e-7), z(p.z, 5e-7), z(nrm.x, 1e-3),
                                               z(nrm.y, 1e-3), z(nrm.z, 1e-3), z(uv.s, 5e-5), z(uv.t, 5e-5));
                auto [it, fresh] = seen.try_emplace(line, seen.size());
                if (fresh) vts += line;
                idx.push_back(it->second);
            }
        }
    const std::size_t n = idx.size();
    std::string s = std::format("I\n800\nOBJ\n\nTEXTURE {}\n{}POINT_COUNTS {} 0 0 {}\n\n", texture, header,
                                seen.size(), n);
    s += vts;
    s += "\n";
    std::size_t i = 0;
    for (; i + 10 <= n; i += 10) {
        s += "IDX10";
        for (std::size_t k = i; k < i + 10; ++k) s += std::format(" {}", idx[k]);
        s += "\n";
    }
    for (; i < n; ++i) s += std::format("IDX {}\n", idx[i]);
    s += "\nATTR_no_cull\nATTR_no_shadow\n" + attrs;

    std::size_t offset = 0;
    for (std::size_t k = 0; k < variants.size(); ++k) {
        const std::size_t count = variants[k].tris.size() * 3;
        if (count == 0) continue;
        if (dataref.empty()) {
            s += std::format("TRIS {} {}\n", offset, count);
        } else {
            const double v = static_cast<double>(k);
            s += std::format("ANIM_begin\nANIM_hide -100000 {:.2f} {}\nANIM_hide {:.2f} 100000 {}\n"
                             "TRIS {} {}\nANIM_end\n",
                             v - 0.5, dataref, v + 0.5, dataref, offset, count);
        }
        offset += count;
    }
    return s;
}

/// Number for OBJ text: fixed-point, never exponent notation (X-Plane's parser doesn't read
/// "8e-04"; seen on the Zibo 737 right wiper, whose pivot x is -0.0008). Trailing zeros trimmed.
static std::string num(double v) {
    std::string s = std::format("{:.6f}", v);
    while (s.ends_with('0')) s.pop_back();
    if (s.ends_with('.')) s.pop_back();
    if (s == "-0") s = "0";
    return s;
}

std::string anim_op_text(const AnimOp& op) {
    const std::string ref = op.dataref.empty() ? "none" : op.dataref.to_string();
    std::string s;
    const bool table = op.key_values.size() != 2 || op.loop.has_value();
    switch (op.kind) {
    case AnimKind::Translate:
        if (!table && op.key_offsets.size() == 2) {
            const Vec3 &a = op.key_offsets[0], &b = op.key_offsets[1];
            s = std::format("ANIM_trans {} {} {} {} {} {} {} {} {}\n", num(a.x), num(a.y), num(a.z), num(b.x), num(b.y),
                            num(b.z), num(op.key_values[0]), num(op.key_values[1]), ref);
        } else {
            s = std::format("ANIM_trans_begin {}\n", ref);
            for (std::size_t i = 0; i < op.key_values.size() && i < op.key_offsets.size(); ++i)
                s += std::format("ANIM_trans_key {} {} {} {}\n", num(op.key_values[i]), num(op.key_offsets[i].x),
                                 num(op.key_offsets[i].y), num(op.key_offsets[i].z));
            if (op.loop) s += std::format("ANIM_keyframe_loop {}\n", num(*op.loop));
            s += "ANIM_trans_end\n";
        }
        break;
    case AnimKind::Rotate:
        if (!table && op.key_angles.size() == 2) {
            s = std::format("ANIM_rotate {} {} {} {} {} {} {} {}\n", num(op.axis.x), num(op.axis.y), num(op.axis.z),
                            num(op.key_angles[0]), num(op.key_angles[1]), num(op.key_values[0]),
                            num(op.key_values[1]), ref);
        } else {
            s = std::format("ANIM_rotate_begin {} {} {} {}\n", num(op.axis.x), num(op.axis.y), num(op.axis.z), ref);
            for (std::size_t i = 0; i < op.key_values.size() && i < op.key_angles.size(); ++i)
                s += std::format("ANIM_rotate_key {} {}\n", num(op.key_values[i]), num(op.key_angles[i]));
            if (op.loop) s += std::format("ANIM_keyframe_loop {}\n", num(*op.loop));
            s += "ANIM_rotate_end\n";
        }
        break;
    case AnimKind::Hide:
    case AnimKind::Show:
        s = std::format("{} {} {} {}\n", op.kind == AnimKind::Hide ? "ANIM_hide" : "ANIM_show", num(op.range_lo),
                        num(op.range_hi), ref);
        break;
    }
    return s;
}

std::string make_obj8_animated(const std::vector<AnimatedGroup>& groups, const std::vector<UV>& uvs,
                               const std::string& texture, const std::string& variant_dataref,
                               const ObjStyle& style) {
    const std::string& header = style.header;
    std::size_t per_variant = 0;
    for (const auto& g : groups) per_variant += g.tris.size() * 3;
    const std::size_t n = per_variant * uvs.size();
    std::string s = std::format("I\n800\nOBJ\n\nTEXTURE {}\n{}POINT_COUNTS {} 0 0 {}\n\n", texture, header, n, n);
    for (const UV& uv : uvs)
        for (const auto& g : groups)
            for (const auto& t : g.tris) {
                const Vec3 nrm = normalize(cross(t.b - t.a, t.c - t.a));
                // Grid textures: project on the triangle's dominant plane (triplanar mapping).
                const double ax = std::abs(nrm.x), ay = std::abs(nrm.y), az = std::abs(nrm.z);
                for (const Vec3& p : {t.a, t.b, t.c}) {
                    UV q = uv;
                    if (style.uv_period > 0) {
                        const double k = 1.0 / style.uv_period;
                        q = ax >= ay && ax >= az ? UV{p.y * k, p.z * k}
                            : ay >= az           ? UV{p.x * k, p.z * k}
                                                 : UV{p.x * k, p.y * k};
                    }
                    s += std::format("VT {:.6f} {:.6f} {:.6f} {:.4f} {:.4f} {:.4f} {:.4f} {:.4f}\n", p.x, p.y,
                                     p.z, nrm.x, nrm.y, nrm.z, q.s, q.t);
                }
            }
    s += "\n";
    std::size_t i = 0;
    for (; i + 10 <= n; i += 10) {
        s += "IDX10";
        for (std::size_t k = i; k < i + 10; ++k) s += std::format(" {}", k);
        s += "\n";
    }
    for (; i < n; ++i) s += std::format("IDX {}\n", i);
    s += "\nATTR_no_cull\nATTR_no_shadow\n" + style.attrs;

    std::size_t offset = 0;
    for (std::size_t v = 0; v < uvs.size(); ++v) {
        const bool variants = !variant_dataref.empty();
        if (variants)
            s += std::format("ANIM_begin\nANIM_hide -100000 {:.2f} {}\nANIM_hide {:.2f} 100000 {}\n",
                             static_cast<double>(v) - 0.5, variant_dataref, static_cast<double>(v) + 0.5,
                             variant_dataref);
        for (const auto& g : groups) {
            const std::size_t count = g.tris.size() * 3;
            if (count == 0) continue;
            if (!g.chain.empty()) {
                s += "ANIM_begin\n";
                for (const auto& op : g.chain) s += anim_op_text(op);
            }
            s += std::format("TRIS {} {}\n", offset, count);
            if (!g.chain.empty()) s += "ANIM_end\n";
            offset += count;
        }
        if (variants) s += "ANIM_end\n";
    }
    return s;
}

std::string make_obj8(const std::vector<Triangle>& tris, const std::string& texture, UV uv) {
    return make_obj8_variants({{tris, uv}}, texture, "");
}

std::vector<Triangle> inflate(const std::vector<Triangle>& tris, const Vec3& center, double factor,
                              double extra) {
    auto push = [&](const Vec3& p) {
        const Vec3 d = (p - center) * factor;
        return center + d + normalize(d) * extra;
    };
    std::vector<Triangle> out;
    out.reserve(tris.size());
    for (const auto& t : tris) out.push_back({push(t.a), push(t.b), push(t.c)});
    return out;
}

std::vector<Triangle> make_reticle(double arm, double gap, double thickness) {
    std::vector<Triangle> out;
    auto quad = [&](double x0, double y0, double x1, double y1) {
        out.push_back({{x0, y0, 0}, {x1, y0, 0}, {x1, y1, 0}});
        out.push_back({{x0, y0, 0}, {x1, y1, 0}, {x0, y1, 0}});
    };
    const double h = thickness / 2;
    quad(gap, -h, arm, h);    // right
    quad(-arm, -h, -gap, h);  // left
    quad(-h, gap, h, arm);    // up
    quad(-h, -arm, h, -gap);  // down
    quad(-h, -h, h, h);       // centre dot
    return out;
}

namespace {

std::uint32_t crc32(const std::uint8_t* data, std::size_t len, std::uint32_t crc = 0) {
    static const auto table = [] {
        std::array<std::uint32_t, 256> t{};
        for (std::uint32_t i = 0; i < 256; ++i) {
            std::uint32_t c = i;
            for (int k = 0; k < 8; ++k) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            t[i] = c;
        }
        return t;
    }();
    crc = ~crc;
    for (std::size_t i = 0; i < len; ++i) crc = table[(crc ^ data[i]) & 0xFF] ^ (crc >> 8);
    return ~crc;
}

void put_u32(std::vector<std::uint8_t>& v, std::uint32_t x) {
    for (int s = 24; s >= 0; s -= 8) v.push_back(static_cast<std::uint8_t>(x >> s));
}

void chunk(std::vector<std::uint8_t>& out, const char* type, const std::vector<std::uint8_t>& data) {
    put_u32(out, static_cast<std::uint32_t>(data.size()));
    std::vector<std::uint8_t> td(type, type + 4);
    td.insert(td.end(), data.begin(), data.end());
    out.insert(out.end(), td.begin(), td.end());
    put_u32(out, crc32(td.data(), td.size()));
}

} // namespace

std::vector<std::uint8_t> encode_png_rgba(int width, int height,
                                          const std::vector<std::uint8_t>& rgba) {
    std::vector<std::uint8_t> out{0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};

    std::vector<std::uint8_t> ihdr;
    put_u32(ihdr, static_cast<std::uint32_t>(width));
    put_u32(ihdr, static_cast<std::uint32_t>(height));
    ihdr.insert(ihdr.end(), {8, 6, 0, 0, 0}); // 8-bit RGBA, no interlace
    chunk(out, "IHDR", ihdr);

    // Raw scanlines with filter byte 0, wrapped in zlib "stored" deflate blocks.
    std::vector<std::uint8_t> raw;
    const auto row = static_cast<std::size_t>(width) * 4;
    for (int y = 0; y < height; ++y) {
        raw.push_back(0);
        const auto* p = rgba.data() + static_cast<std::size_t>(y) * row;
        raw.insert(raw.end(), p, p + row);
    }
    std::vector<std::uint8_t> z{0x78, 0x01};
    std::size_t pos = 0;
    do {
        const std::size_t len = std::min<std::size_t>(65535, raw.size() - pos);
        const bool last = pos + len == raw.size();
        z.push_back(last ? 1 : 0);
        z.push_back(static_cast<std::uint8_t>(len & 0xFF));
        z.push_back(static_cast<std::uint8_t>(len >> 8));
        z.push_back(static_cast<std::uint8_t>(~len & 0xFF));
        z.push_back(static_cast<std::uint8_t>((~len >> 8) & 0xFF));
        z.insert(z.end(), raw.begin() + static_cast<std::ptrdiff_t>(pos),
                 raw.begin() + static_cast<std::ptrdiff_t>(pos + len));
        pos += len;
    } while (pos < raw.size());
    std::uint32_t a = 1, b = 0;
    for (auto c : raw) {
        a = (a + c) % 65521;
        b = (b + a) % 65521;
    }
    put_u32(z, (b << 16) | a);
    chunk(out, "IDAT", z);
    chunk(out, "IEND", {});
    return out;
}

std::vector<std::uint8_t> palette_png(const std::vector<Rgba>& colors) {
    constexpr int n = 16, cell = 4;
    std::vector<std::uint8_t> rgba(static_cast<std::size_t>(n * n * 4), 0);
    auto byte = [](float f) { return static_cast<std::uint8_t>(std::clamp(f, 0.0f, 1.0f) * 255.0f + 0.5f); };
    for (std::size_t i = 0; i < colors.size() && i < 16; ++i) {
        const int col = static_cast<int>(i % 4), row = static_cast<int>(i / 4); // row 0 = top
        const std::array<std::uint8_t, 4> c{byte(colors[i].r), byte(colors[i].g), byte(colors[i].b),
                                            byte(colors[i].a)};
        for (int y = row * cell; y < (row + 1) * cell; ++y)
            for (int x = col * cell; x < (col + 1) * cell; ++x)
                std::copy(c.begin(), c.end(), rgba.begin() + (y * n + x) * 4);
    }
    return encode_png_rgba(n, n, rgba);
}

std::vector<Triangle> make_ring(double inner, double outer, int segments) {
    std::vector<Triangle> out;
    for (int i = 0; i < segments; ++i) {
        const double a0 = 2 * kPi * i / segments, a1 = 2 * kPi * ((i + 1) % segments) / segments; // closes exactly
        const Vec3 i0{inner * std::cos(a0), inner * std::sin(a0), 0}, i1{inner * std::cos(a1), inner * std::sin(a1), 0};
        const Vec3 o0{outer * std::cos(a0), outer * std::sin(a0), 0}, o1{outer * std::cos(a1), outer * std::sin(a1), 0};
        out.push_back({i0, o0, o1});
        out.push_back({i0, o1, i1});
    }
    return out;
}

std::vector<Triangle> make_beam(double length, double width) {
    const double h = width / 2, z = -length;
    return {{{-h, 0, 0}, {h, 0, 0}, {h, 0, z}}, {{-h, 0, 0}, {h, 0, z}, {-h, 0, z}},  // horizontal
            {{0, -h, 0}, {0, h, 0}, {0, h, z}}, {{0, -h, 0}, {0, h, z}, {0, -h, z}}}; // vertical
}

int LaserSizes::variant(double len) {
    if (len <= kMinLength) return 0;
    const int k = static_cast<int>(std::floor(std::log(len / kMinLength) / std::log(kStep) + 1e-9));
    return std::clamp(k, 0, kCount - 1); // round down: the beam never pokes through the surface
}

double LaserSizes::length(int k) { return kMinLength * std::pow(kStep, k); }

std::vector<ObjVariant> LaserSizes::make(UV uv) {
    std::vector<ObjVariant> v;
    for (int k = 0; k < kCount; ++k) v.push_back({make_beam(length(k), kWidth), uv});
    return v;
}

std::vector<std::uint8_t> mesh_png(Rgba color, int line_px) {
    constexpr int n = 64;
    std::vector<std::uint8_t> rgba(static_cast<std::size_t>(n * n * 4), 0);
    auto byte = [](float f) { return static_cast<std::uint8_t>(std::clamp(f, 0.0f, 1.0f) * 255.0f + 0.5f); };
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x) {
            if (x >= line_px && y >= line_px) continue; // transparent cell interior
            auto* px = &rgba[static_cast<std::size_t>((y * n + x) * 4)];
            px[0] = byte(color.r);
            px[1] = byte(color.g);
            px[2] = byte(color.b);
            px[3] = 255;
        }
    return encode_png_rgba(n, n, rgba);
}

UV palette_uv(std::size_t i) {
    const double col = static_cast<double>(i % 4), row = static_cast<double>(i / 4);
    return {(col + 0.5) / 4.0, 1.0 - (row + 0.5) / 4.0}; // t is measured from the bottom
}

int CrossSizes::variant(double d) {
    if (d <= kMinDistance) return 0;
    const int k = static_cast<int>(std::lround(std::log(d / kMinDistance) / std::log(kStep)));
    return std::clamp(k, 0, kCount - 1);
}

double CrossSizes::distance(int k) { return kMinDistance * std::pow(kStep, k); }

std::vector<ObjVariant> CrossSizes::make(UV uv) {
    std::vector<ObjVariant> v;
    for (int k = 0; k < kCount; ++k) {
        const double d = distance(k);
        auto len = [&](double deg) { return d * std::tan(deg_to_rad(deg)); };
        v.push_back({make_reticle(len(kArmDeg), len(kGapDeg), len(kThicknessDeg)), uv});
    }
    return v;
}

std::vector<std::uint8_t> Palette::png() {
    constexpr int n = kSize, h = n / 2;
    std::vector<std::uint8_t> rgba(static_cast<std::size_t>(n * n * 4));
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x) {
            // Image rows are top-first; texture t=1 is the top row.
            std::array<std::uint8_t, 4> c{};
            if (y < h && x < h) c = {40, 255, 40, 255};        // green (reticle)
            else if (y < h) c = {255, 230, 20, 200};           // yellow
            else if (x < h) c = {255, 40, 255, 200};           // magenta
            else c = {255, 255, 255, 255};                     // white
            std::copy(c.begin(), c.end(), rgba.begin() + (y * n + x) * 4);
        }
    return encode_png_rgba(n, n, rgba);
}

} // namespace vrknob
