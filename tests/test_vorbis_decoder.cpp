#include "vorbis_decoder.hpp"
#include <ogg/ogg.h>
#include <vorbis/vorbisfile.h>

#include <algorithm>
#include <array>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <vector>

using srhd_awa::platform::vorbis_decoder::Close;
using srhd_awa::platform::vorbis_decoder::Open;
using srhd_awa::platform::vorbis_decoder::Read;

struct Source {
    std::vector<std::uint8_t> data;
    std::size_t position = 0;
    int calls = 0;
    std::size_t max_elements = SIZE_MAX;
    bool fail = false;
};

std::size_t ReadElements(void* output, std::size_t size,
                         std::size_t count, void* opaque) {
    auto& source = *static_cast<Source*>(opaque);
    ++source.calls;
    if (source.fail) throw 1;
    if (size == 0 || size > source.data.size() - source.position) return 0;
    const auto elements = std::min({count, source.max_elements, (source.data.size() - source.position) / size});
    const auto bytes = elements * size;
    std::memcpy(output, source.data.data() + source.position, bytes);
    source.position += bytes;
    return elements;
}

std::size_t BadRead(void*, std::size_t, std::size_t count, void*) {
    return count + 1;
}

static Source ChainedSource(const Source& original, bool change_rate) {
    auto second = original.data;
    for (std::size_t offset = 0; offset < second.size();) {
        assert(second.size() - offset >= 27);
        auto* const header = second.data() + offset;
        assert(std::memcmp(header, "OggS", 4) == 0);
        const auto header_bytes = 27u + header[26];
        assert(second.size() - offset >= header_bytes);
        std::size_t body_bytes = 0;
        for (auto index = 27u; index < header_bytes; ++index) body_bytes += header[index];
        assert(second.size() - offset - header_bytes >= body_bytes);
        auto* const body = header + header_bytes;
        header[17] ^= 0x80; // Give the second logical stream a distinct serial.
        if (offset == 0 && change_rate) {
            assert(body_bytes >= 16 && std::memcmp(body, "\x01vorbis", 7) == 0);
            constexpr std::uint32_t rate = 24000;
            for (unsigned byte = 0; byte < 4; ++byte)
                body[12 + byte] = static_cast<std::uint8_t>(rate >> (8 * byte));
        }
        ogg_page page{header, static_cast<long>(header_bytes), body, static_cast<long>(body_bytes)};
        ogg_page_checksum_set(&page);
        offset += header_bytes + body_bytes;
    }
    Source source{original.data};
    source.data.insert(source.data.end(), second.begin(), second.end());
    return source;
}

int main(int argc, char** argv) {
    assert(argc == 2);
    std::ifstream file(argv[1], std::ios::binary);
    assert(file.good());
    Source source;
    source.data.assign(std::istreambuf_iterator<char>(file),
                       std::istreambuf_iterator<char>());
    assert(!source.data.empty());
    const auto opened = Open(&source, &ReadElements);
    assert(opened && opened.error == 0);
    assert(opened.channels == 2 && opened.rate == 22050);
    assert(source.calls > 0);

    std::array<std::uint8_t, 4096 + 16> guarded{};
    guarded.fill(0xa5);
    std::size_t total = 0;
    bool heard_signal = false;
    bool reached_eof = false;
    for (int i = 0; i < 20; ++i) {
        const auto result = Read(opened.decoder, guarded.data() + 8, 4096);
        assert(result.error == 0 && result.bytes >= 0 && result.bytes <= 4096);
        assert(result.bytes % 4 == 0);
        assert(guarded[0] == 0xa5 && guarded[4096 + 8] == 0xa5);
        for (int j = 0; j < result.bytes; ++j)
            heard_signal |= guarded[8 + j] != 0;
        total += static_cast<std::size_t>(result.bytes);
        if (result.end_of_stream) {
            reached_eof = true;
            break;
        }
    }
    assert(reached_eof && heard_signal && total > 16000 && total < 40000);
    assert(Read(opened.decoder, guarded.data() + 8, 3).error != 0);
    Close(opened.decoder);

    source.position = 0;
    const auto reopened = Open(&source, &ReadElements);
    assert(reopened);
    Close(reopened.decoder);

    source.position = 0;
    source.max_elements = 17;
    const auto short_source = Open(&source, &ReadElements);
    assert(short_source && short_source.rate == 22050);
    const auto partial_input = Read(short_source.decoder, guarded.data() + 9, 4096);
    assert(partial_input.bytes == 4096 && partial_input.error == 0 && !partial_input.end_of_stream);
    Close(short_source.decoder);

    source.position = 0;
    const auto faulty_source = Open(&source, &ReadElements);
    assert(faulty_source);
    source.fail = true;
    std::vector<std::uint8_t> large(65536);
    const auto failed = Read(faulty_source.decoder, large.data(), static_cast<int>(large.size()));
    assert(failed.error == OV_EREAD && !failed.end_of_stream);
    const auto failed_calls = source.calls;
    const auto repeated = Read(faulty_source.decoder, large.data(), 4096);
    assert(repeated.error == OV_EREAD && repeated.bytes == 0 && !repeated.end_of_stream);
    assert(source.calls == failed_calls);
    Close(faulty_source.decoder);
    source.fail = false;

    Source damaged;
    damaged.data.assign(source.data.begin(), source.data.begin() + 16);
    const auto invalid = Open(&damaged, &ReadElements);
    assert(!invalid && invalid.error != 0);
    const auto io_error = Open(&source, &BadRead);
    assert(!io_error && io_error.error != 0);

    for (const bool change_rate : {false, true}) {
        auto chain = ChainedSource(source, change_rate);
        const auto links = Open(&chain, &ReadElements);
        assert(links && links.channels == 2 && links.rate == 22050);
        const auto decoded = Read(links.decoder, large.data(), static_cast<int>(large.size()));
        std::fprintf(stderr, "chain change_rate=%d error=%d eof=%d bytes=%d first_link=%zu\n",
            int(change_rate), decoded.error, int(decoded.end_of_stream), decoded.bytes, total);
        if (!change_rate)
            assert(decoded.error == 0 && decoded.end_of_stream && decoded.bytes == static_cast<int>(2 * total));
        else
            assert(decoded.error == OV_EBADLINK && !decoded.end_of_stream && decoded.bytes == static_cast<int>(total));
        Close(links.decoder);
    }
}
