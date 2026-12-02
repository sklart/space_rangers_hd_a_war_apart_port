// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <algorithm>
#include <cstdint>
#include <span>

namespace srhd_awa::platform::hid_history {

// libnx returns the newest sample first. Consumers apply input transitions
// in chronological order.
template<class Sample, class Visit>
void VisitInChronologicalOrder(std::span<const Sample> samples, Visit&& visit) {
    for (auto sample = samples.rbegin(); sample != samples.rend(); ++sample)
        visit(*sample);
}

template<class Sample, class Visit>
void VisitNewSamples(std::span<const Sample> samples, std::uint64_t& previous,
                     bool& known, Visit visit) {
    VisitInChronologicalOrder(samples, [&](const Sample& sample) {
        if (known && sample.sampling_number <= previous) return;
        visit(sample);
        previous = sample.sampling_number;
        known = true;
    });
}

// Preserve the campaign's sort fallback if the producer returns a batch in
// an unexpected order. The normal case copies each large output record once.
template<class Sample, class Entry, class Convert>
void CopyChronological(std::span<const Sample> samples, std::span<Entry> output, Convert convert) {
    if (std::adjacent_find(samples.begin(), samples.end(), [](const Sample& a, const Sample& b) {
            return a.sampling_number <= b.sampling_number;
        }) == samples.end()) {
        auto entry = output.begin();
        VisitInChronologicalOrder(samples, [&](const Sample& sample) { *entry++ = convert(sample); });
    } else {
        std::transform(samples.begin(), samples.end(), output.begin(), convert);
        std::sort(output.begin(), output.begin() + samples.size(),
                  [](const Entry& a, const Entry& b) { return a.sequence < b.sequence; });
    }
}

}  // namespace srhd_awa::platform::hid_history
