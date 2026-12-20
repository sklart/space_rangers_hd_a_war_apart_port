// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <algorithm>
#include <array>

namespace srhd_awa::matrixgame {

// Keep the original surface-first order, including union order within a
// surface. For nontrivial models this replaces repeated scans of every union
// on every material pass with one bounded, allocation-free grouping pass.
class SurfaceDrawOrder {
public:
    template<class SurfaceAt>
    bool Build(int surfaces, int unions, SurfaceAt surface_at) {
        if (surfaces < 4 || unions < 16 || surfaces > int(heads_.size()) ||
            unions > int(links_.size())) return false;
        std::fill_n(heads_.begin(), surfaces, -1);
        for (int i = unions - 1; i >= 0; --i) {
            const int surface = surface_at(i);
            if (surface < 0 || surface >= surfaces) continue;
            links_[i] = heads_[surface];
            heads_[surface] = i;
        }
        return true;
    }

    int First(int surface) const noexcept { return heads_[surface]; }
    int Next(int index) const noexcept { return links_[index]; }

private:
    std::array<int, 128> heads_;
    std::array<int, 512> links_;
};

} // namespace srhd_awa::matrixgame
