// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop

#include "vrknob/raycast.h"

#include <algorithm>
#include <array>
#include <numeric>

namespace vrknob {

std::optional<double> intersect(const Ray& ray, const Triangle& tri) {
    constexpr double kEps = 1e-12;
    const Vec3 e1 = tri.b - tri.a;
    const Vec3 e2 = tri.c - tri.a;
    const Vec3 p = cross(ray.dir, e2);
    const double det = dot(e1, p);
    if (std::abs(det) < kEps) return std::nullopt; // parallel or degenerate
    const double inv = 1.0 / det;
    const Vec3 s = ray.origin - tri.a;
    const double u = dot(s, p) * inv;
    if (u < 0.0 || u > 1.0) return std::nullopt;
    const Vec3 q = cross(s, e1);
    const double v = dot(ray.dir, q) * inv;
    if (v < 0.0 || u + v > 1.0) return std::nullopt;
    const double t = dot(e2, q) * inv;
    if (t <= 1e-9) return std::nullopt;
    return t;
}

namespace {

constexpr std::uint32_t kLeafSize = 4;

double axis(const Vec3& v, int a) { return a == 0 ? v.x : (a == 1 ? v.y : v.z); }

Vec3 vmin(const Vec3& a, const Vec3& b) {
    return {std::min(a.x, b.x), std::min(a.y, b.y), std::min(a.z, b.z)};
}
Vec3 vmax(const Vec3& a, const Vec3& b) {
    return {std::max(a.x, b.x), std::max(a.y, b.y), std::max(a.z, b.z)};
}

/// Slab test; returns the entry distance if the ray enters the box before `max_t`.
bool hit_box(const Vec3& lo, const Vec3& hi, const Vec3& origin, const Vec3& inv, double max_t,
             double& t_enter) {
    double t0 = 0.0, t1 = max_t;
    for (int a = 0; a < 3; ++a) {
        const double o = axis(origin, a), id = axis(inv, a);
        double ta = (axis(lo, a) - o) * id;
        double tb = (axis(hi, a) - o) * id;
        if (ta > tb) std::swap(ta, tb);
        // NaN (0 * inf, ray in the slab plane) compares false and leaves t0/t1 unchanged.
        if (ta > t0) t0 = ta;
        if (tb < t1) t1 = tb;
        if (t0 > t1) return false;
    }
    t_enter = t0;
    return true;
}

} // namespace

TriangleBvh::TriangleBvh(std::vector<Triangle> tris, std::vector<std::uint32_t> ids)
    : tris_(std::move(tris)), ids_(std::move(ids)) {
    if (ids_.size() != tris_.size()) {
        ids_.resize(tris_.size());
        std::iota(ids_.begin(), ids_.end(), 0u);
    }
    if (tris_.empty()) return;
    std::vector<Vec3> centroids(tris_.size());
    for (std::size_t i = 0; i < tris_.size(); ++i)
        centroids[i] = (tris_[i].a + tris_[i].b + tris_[i].c) / 3.0;
    nodes_.reserve(2 * tris_.size() / kLeafSize + 2);
    nodes_.emplace_back();
    build(0, 0, static_cast<std::uint32_t>(tris_.size()), centroids);
}

void TriangleBvh::build(std::uint32_t node, std::uint32_t first, std::uint32_t count,
                        std::vector<Vec3>& centroids) {
    constexpr double kInf = std::numeric_limits<double>::infinity();
    Vec3 lo{kInf, kInf, kInf}, hi{-kInf, -kInf, -kInf};
    Vec3 clo = lo, chi = hi;
    for (std::uint32_t i = first; i < first + count; ++i) {
        for (const Vec3& p : {tris_[i].a, tris_[i].b, tris_[i].c}) {
            lo = vmin(lo, p);
            hi = vmax(hi, p);
        }
        clo = vmin(clo, centroids[i]);
        chi = vmax(chi, centroids[i]);
    }
    nodes_[node].lo = lo;
    nodes_[node].hi = hi;

    const Vec3 ext = chi - clo;
    const int split = ext.x >= ext.y && ext.x >= ext.z ? 0 : (ext.y >= ext.z ? 1 : 2);
    if (count <= kLeafSize || axis(ext, split) <= 0.0) {
        nodes_[node].first = first;
        nodes_[node].count = count;
        return;
    }

    // Median split along the widest centroid axis (sort a permutation, then apply it).
    std::vector<std::uint32_t> order(count);
    std::iota(order.begin(), order.end(), first);
    const std::uint32_t half = count / 2;
    std::nth_element(order.begin(), order.begin() + half, order.end(),
                     [&](std::uint32_t a, std::uint32_t b) {
                         return axis(centroids[a], split) < axis(centroids[b], split);
                     });
    std::vector<Triangle> t(count);
    std::vector<std::uint32_t> id(count);
    std::vector<Vec3> c(count);
    for (std::uint32_t k = 0; k < count; ++k) {
        t[k] = tris_[order[k]];
        id[k] = ids_[order[k]];
        c[k] = centroids[order[k]];
    }
    std::copy(t.begin(), t.end(), tris_.begin() + first);
    std::copy(id.begin(), id.end(), ids_.begin() + first);
    std::copy(c.begin(), c.end(), centroids.begin() + first);

    const auto left = static_cast<std::uint32_t>(nodes_.size());
    nodes_.emplace_back();
    nodes_.emplace_back();
    nodes_[node].first = left;
    nodes_[node].count = 0;
    build(left, first, half, centroids);
    build(left + 1, first + half, count - half, centroids);
}

std::optional<RayHit> TriangleBvh::raycast(const Ray& ray, double max_t,
                                           const std::function<bool(std::uint32_t)>& accept) const {
    if (nodes_.empty()) return std::nullopt;
    const Vec3 inv{1.0 / ray.dir.x, 1.0 / ray.dir.y, 1.0 / ray.dir.z};
    std::optional<RayHit> best;
    double best_t = max_t;

    std::array<std::uint32_t, 64> stack{};
    std::size_t sp = 0;
    stack[sp++] = 0;
    while (sp > 0) {
        const Node& n = nodes_[stack[--sp]];
        double t_enter = 0;
        if (!hit_box(n.lo, n.hi, ray.origin, inv, best_t, t_enter)) continue;
        if (n.count > 0) {
            for (std::uint32_t i = n.first; i < n.first + n.count; ++i) {
                const auto t = intersect(ray, tris_[i]);
                if (t && *t < best_t && (!accept || accept(ids_[i]))) {
                    best_t = *t;
                    best = RayHit{*t, ids_[i], static_cast<std::uint32_t>(i)};
                }
            }
        } else if (sp + 2 <= stack.size()) {
            stack[sp++] = n.first + 1;
            stack[sp++] = n.first;
        }
    }
    return best;
}

} // namespace vrknob
