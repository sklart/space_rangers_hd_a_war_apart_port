// SPDX-License-Identifier: GPL-2.0-or-later
#include "hid_history.hpp"

#include <array>
#include <cassert>
#include <vector>

namespace history = srhd_awa::platform::hid_history;

struct Sample {
    std::uint64_t sampling_number;
    unsigned buttons;
};

struct Entry {
    std::uint64_t sequence;
    unsigned buttons;
    bool operator==(const Entry&) const = default;
};

constexpr auto Convert = [](const Sample& sample) {
    return Entry{sample.sampling_number, sample.buttons};
};

void CompareCampaignOrder(std::span<const Sample> samples) {
    std::vector<Entry> expected(samples.size());
    std::transform(samples.begin(), samples.end(), expected.begin(), Convert);
    std::sort(expected.begin(), expected.end(),
              [](const auto& a, const auto& b) { return a.sequence < b.sequence; });
    std::vector<Entry> actual(samples.size());
    history::CopyChronological(samples, std::span<Entry>{actual}, Convert);
    assert(actual == expected);
}

int main() {
    const std::array<Sample, 5> latest{{{5,0},{4,1},{3,0},{2,1},{1,0}}};
    CompareCampaignOrder(latest);
    CompareCampaignOrder(std::span{latest}.first(1));
    CompareCampaignOrder({});
    const std::array<Sample, 6> out_of_order{{{3,1},{2,1},{0,1},{4,2},{2,0},{1,3}}};
    CompareCampaignOrder(out_of_order);

    std::uint64_t previous = 0;
    bool known = false;
    std::vector<Entry> applied;
    const auto visit = [&](const Sample& sample) { applied.push_back(Convert(sample)); };
    const std::span<const Sample> recent{latest};
    history::VisitNewSamples(recent.subspan(2), previous, known, visit);
    assert(known && previous == 3 && applied.size() == 3);
    history::VisitNewSamples(recent, previous, known, visit);
    history::VisitNewSamples(recent, previous, known, visit);
    history::VisitNewSamples(recent.first(0), previous, known, visit);
    assert(previous == 5 && (applied == std::vector<Entry>{{1,0},{2,1},{3,0},{4,1},{5,0}}));
}
