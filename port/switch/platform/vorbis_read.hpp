#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>

namespace srhd_awa::platform::vorbis_read {

inline constexpr int kScratchBytes = 4096;
inline constexpr int kFrameBytes = 4; // Original output: stereo signed 16-bit.

struct Result {
    int bytes = 0;
    int error = 0;
    bool end_of_stream = false;
};

// Readers that respect the bound may write directly into aligned PCM.
// Other readers and unaligned destinations use an aligned scratch block.
template <bool Direct = false, class Reader>
Result ReadBlocks(void* output, int wanted, Reader&& reader, int frame_bytes = kFrameBytes) {
    Result result;
    if (output == nullptr || wanted < 0 || frame_bytes <= 0 ||
        kScratchBytes % frame_bytes != 0 || wanted % frame_bytes != 0) {
        result.error = -1;
        return result;
    }
    auto* destination = static_cast<std::uint8_t*>(output);
    const bool direct = Direct && frame_bytes % alignof(std::int16_t) == 0 &&
        reinterpret_cast<std::uintptr_t>(destination) % alignof(std::int16_t) == 0;
    alignas(std::int16_t) std::array<std::uint8_t, kScratchBytes> scratch;
    while (result.bytes < wanted) {
        const int ask = std::min(kScratchBytes, wanted - result.bytes);
        auto* const block = destination + result.bytes;
        const int count = reader(direct ? block : scratch.data(), ask);
        if (count < 0) {
            result.error = count;
            break;
        }
        if (count == 0) {
            result.end_of_stream = true;
            break;
        }
        if (count > ask || count % frame_bytes != 0) {
            result.error = -1;
            break;
        }
        if (!direct) std::memcpy(block, scratch.data(), static_cast<std::size_t>(count));
        result.bytes += count;
    }
    return result;
}

} // namespace srhd_awa::platform::vorbis_read
