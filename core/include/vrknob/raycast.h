// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop

#pragma once
// Ray/triangle intersection and a bounding volume hierarchy for gaze ray casts against
// cockpit geometry (tens of thousands of triangles, one or a few rays per frame).

#include "vrknob/math.h"

#include <cstdint>
#include <functional>
#include <limits>
#include <optional>
#include <vector>

namespace vrknob {

/// Distance along `ray` to `tri` (double-sided, Moeller-Trumbore), or nullopt for a miss or a
/// hit behind the origin. `ray.dir` must be normalised.
std::optional<double> intersect(const Ray& ray, const Triangle& tri);

struct RayHit {
    double t = 0;           ///< distance along the ray
    std::uint32_t id = 0;   ///< payload of the triangle that was hit
    std::uint32_t tri = 0;  ///< index into triangles() of the triangle that was hit
};

/// Static BVH over triangles, each carrying a caller-defined 32-bit payload.
class TriangleBvh {
public:
    TriangleBvh() = default;
    /// `ids` must be empty (payload = triangle index) or have one entry per triangle.
    explicit TriangleBvh(std::vector<Triangle> tris, std::vector<std::uint32_t> ids = {});

    /// Nearest hit closer than `max_t`. With `accept`, triangles whose payload it refuses are
    /// transparent.
    [[nodiscard]] std::optional<RayHit>
    raycast(const Ray& ray, double max_t = std::numeric_limits<double>::infinity(),
            const std::function<bool(std::uint32_t)>& accept = {}) const;

    [[nodiscard]] std::size_t size() const { return tris_.size(); }
    [[nodiscard]] bool empty() const { return tris_.empty(); }
    [[nodiscard]] const std::vector<Triangle>& triangles() const { return tris_; }
    [[nodiscard]] const std::vector<std::uint32_t>& ids() const { return ids_; }

private:
    struct Node {
        Vec3 lo, hi;
        std::uint32_t first = 0; ///< leaf: first triangle; inner: index of the left child
        std::uint32_t count = 0; ///< leaf: triangle count; inner: 0 (right child = first + 1)
    };
    void build(std::uint32_t node, std::uint32_t first, std::uint32_t count,
               std::vector<Vec3>& centroids);

    std::vector<Node> nodes_;
    std::vector<Triangle> tris_;
    std::vector<std::uint32_t> ids_;
};

} // namespace vrknob
