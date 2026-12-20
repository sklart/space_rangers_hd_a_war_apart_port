#include "surface_draw_order.hpp"
#include <cassert>
#include <vector>

int main() {
    using srhd_awa::matrixgame::SurfaceDrawOrder;
    SurfaceDrawOrder order;
    std::vector<int> surfaces(256);
    for (int i = 0; i < int(surfaces.size()); ++i)
        surfaces[i] = (i * 17 + 3) % 13 - 1;
    int reads = 0;
    assert(order.Build(12, int(surfaces.size()), [&](int i) {
        ++reads;
        return surfaces[i];
    }));
    assert(reads == int(surfaces.size()));
    for (int surface = 0; surface < 12; ++surface) {
        std::vector<int> original, grouped;
        for (int i = 0; i < int(surfaces.size()); ++i)
            if (surfaces[i] == surface) original.push_back(i);
        for (int i = order.First(surface); i >= 0; i = order.Next(i))
            grouped.push_back(i);
        assert(original == grouped);
    }
    const auto unreachable = [](int) { assert(false); return 0; };
    assert(!order.Build(2, 256, unreachable));
    assert(!order.Build(129, 256, unreachable));
    assert(!order.Build(12, 513, unreachable));
}
