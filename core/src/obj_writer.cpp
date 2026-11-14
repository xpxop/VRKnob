#include "vrknob/obj_writer.h"

#include <array>
#include <format>

namespace vrknob {

std::string make_obj8(const std::vector<Triangle>& tris, const std::string& texture, UV uv) {
    std::string s = std::format("I\n800\nOBJ\n\nTEXTURE {}\nPOINT_COUNTS {} 0 0 {}\n\n", texture,
                                tris.size() * 3, tris.size() * 3);
    for (const auto& t : tris) {
        const Vec3 n = normalize(cross(t.b - t.a, t.c - t.a));
        for (const Vec3& p : {t.a, t.b, t.c})
            s += std::format("VT {:.6f} {:.6f} {:.6f} {:.4f} {:.4f} {:.4f} {:.4f} {:.4f}\n", p.x,
                             p.y, p.z, n.x, n.y, n.z, uv.s, uv.t);
    }
    s += "\n";
    const std::size_t n = tris.size() * 3;
    std::size_t i = 0;
    for (; i + 10 <= n; i += 10) {
        s += "IDX10";
        for (std::size_t k = i; k < i + 10; ++k) s += std::format(" {}", k);
        s += "\n";
    }
    for (; i < n; ++i) s += std::format("IDX {}\n", i);
    s += std::format("\nATTR_no_cull\nATTR_no_shadow\nTRIS 0 {}\n", n);
    return s;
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
