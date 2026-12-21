#include "arcade_polygon_batch.hpp"
#include <array>
#include <cassert>
#include <limits>

int main() {
    using namespace srhd_awa::platform::renderer_platform;
    const ArcadePolygonClip clip{10, 20, 200, 150};
    assert(ValidArcadeClip(clip, 320, 240, 672));
    assert(!ValidArcadeClip(clip, 320, 240, 639));
    assert(!ValidArcadeClip({-1, 0, 100, 100}, 320, 240, 640));
    const std::array<ArcadePolygonVertex, 9> triangles{{
        {30, 40, 0xffffffff}, {40, 70, 0xff00ff00}, {45, 50, 0x800000ff},
        {210,30,0xffffffff}, {300,50,0xffffffff}, {220,60,0xffffffff},
        {0,0,0}, {300,0,0}, {300,200,0}
    }};
    const auto bounds = ArcadePolygonBounds(triangles, clip);
    assert(bounds && bounds->left == 29 && bounds->top == 39 && bounds->right == 46 && bounds->bottom == 71);
    assert(!ArcadePolygonBounds(std::span(triangles).subspan(3), clip));
    const std::array<ArcadePolygonVertex, 3> huge{{
        {std::numeric_limits<int>::min(), 100, 0xffffffff},
        {std::numeric_limits<int>::max(), 100, 0xffffffff},
        {50, std::numeric_limits<int>::max(), 0xffffffff}
    }};
    const auto cropped = ArcadePolygonBounds(huge, clip);
    assert(cropped && cropped->left == clip.left && cropped->right == clip.right && cropped->bottom == clip.bottom);
}
