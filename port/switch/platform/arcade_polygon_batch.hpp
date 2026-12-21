// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "rgb565_presentation.hpp"
#include <algorithm>
#include <optional>
#include <span>

namespace srhd_awa::platform::renderer_platform {

inline bool ValidArcadeClip(ArcadePolygonClip clip, int width, int height, int pitch) noexcept {
    return width > 0 && height > 0 && width <= 8192 && height <= 8192 && pitch >= width * 2 &&
        clip.left >= 0 && clip.top >= 0 && clip.right <= width && clip.bottom <= height &&
        clip.right > clip.left && clip.bottom > clip.top;
}

// Bounds of the visible triangle batches, with a pixel margin for hardware
// raster coverage. Preserve order and leave all other CPU canvas pixels alone.
inline std::optional<ArcadePolygonClip> ArcadePolygonBounds(
    std::span<const ArcadePolygonVertex> vertices, ArcadePolygonClip clip) noexcept {
    if (vertices.size() % 3) return std::nullopt;
    ArcadePolygonClip bounds{clip.right, clip.bottom, clip.left, clip.top};
    for (std::size_t i = 0; i < vertices.size(); i += 3) {
        const auto a = vertices[i], b = vertices[i + 1], c = vertices[i + 2];
        if (!((a.argb | b.argb | c.argb) & 0xff000000u)) continue;
        const auto left = std::min({a.x, b.x, c.x});
        const auto top = std::min({a.y, b.y, c.y});
        const auto right = std::max({a.x, b.x, c.x});
        const auto bottom = std::max({a.y, b.y, c.y});
        if (right < clip.left || bottom < clip.top || left > clip.right || top > clip.bottom) continue;
        bounds.left = std::min(bounds.left, std::max(clip.left, std::clamp(left, clip.left, clip.right) - 1));
        bounds.top = std::min(bounds.top, std::max(clip.top, std::clamp(top, clip.top, clip.bottom) - 1));
        bounds.right = std::max(bounds.right, std::min(clip.right, std::clamp(right, clip.left, clip.right) + 1));
        bounds.bottom = std::max(bounds.bottom, std::min(clip.bottom, std::clamp(bottom, clip.top, clip.bottom) + 1));
    }
    if (bounds.left >= bounds.right || bounds.top >= bounds.bottom) return std::nullopt;
    return bounds;
}

} // namespace srhd_awa::platform::renderer_platform
