#include "vorbis_decoder.hpp"
#include "pcm_samples.hpp"

#include <vorbis/vorbisfile.h>

#include <limits>
#include <memory>
#if defined(E2E5_HOST_SDL_WINDOW)
#include <atomic>
#include <cstdlib>
#include <new>
#endif
#if defined(_WIN32) && defined(E2E5_HOST_SDL_WINDOW)
#include "diagnostics.hpp"
#include "runtime_platform.hpp"
#endif

namespace srhd_awa::platform::vorbis_decoder {

struct Decoder {
    OggVorbis_File file{};
    void* source = nullptr;
    ReadSource read = nullptr;
    int channels = 0;
    std::uint32_t rate = 0;
    int validated_link = -1;
    bool opened = false;
    bool source_error = false;
#if defined(_WIN32) && defined(E2E5_HOST_SDL_WINDOW)
    bool reported_pcm = false;
#endif
};

namespace {
constexpr unsigned MaxConsecutiveHoles = 8;

std::size_t ReadCallback(void* bytes, std::size_t size,
                         std::size_t count, void* userdata) noexcept {
    auto* decoder = static_cast<Decoder*>(userdata);
    if (!decoder || !decoder->read || !bytes || size == 0 || count == 0)
        return 0;
    try {
        const auto elements = decoder->read(bytes, size, count, decoder->source);
        if (elements <= count) return elements;
    } catch (...) {
    }
    decoder->source_error = true;
    return 0;
}

} // namespace

OpenResult Open(void* source, ReadSource read) {
#if defined(E2E5_HOST_SDL_WINDOW)
    // Isolated host fault injection exercises the original worker boundary.
    if (const char* value = std::getenv("E2E5_HOST_FAIL_VORBIS_OPEN")) {
        static std::atomic<long> calls{0};
        const auto target = std::strtol(value, nullptr, 10);
        if (target > 0 && calls.fetch_add(1) + 1 == target) throw std::bad_alloc();
    }
#endif
    OpenResult result;
    if (!source || !read) {
        result.error = OV_EINVAL;
        return result;
    }
    auto decoder = std::make_unique<Decoder>();
    decoder->source = source;
    decoder->read = read;
    ov_callbacks callbacks{};
    callbacks.read_func = &ReadCallback;
    const int opened = ov_open_callbacks(decoder.get(), &decoder->file,
                                         nullptr, 0, callbacks);
    if (opened != 0 || decoder->source_error) {
        result.error = decoder->source_error ? OV_EREAD : opened;
        if (opened == 0) ov_clear(&decoder->file);
        return result;
    }
    decoder->opened = true;
    const auto* info = ov_info(&decoder->file, -1);
    if (!info || (info->channels != 1 && info->channels != 2) ||
        info->rate <= 0 || info->rate > pcm_samples::MaxRate) {
        result.error = OV_EBADHEADER;
        ov_clear(&decoder->file);
        return result;
    }
    decoder->channels = info->channels;
    decoder->rate = static_cast<std::uint32_t>(info->rate);
    result.channels = decoder->channels;
    result.rate = decoder->rate;
    result.decoder = decoder.release();
    return result;
}

vorbis_read::Result Read(Decoder* decoder, void* pcm, int bytes) {
    if (!decoder || !decoder->opened) return {.error = OV_EINVAL};
    if (decoder->source_error) return {.error = OV_EREAD};
    const auto result = vorbis_read::ReadBlocks<true>(pcm, bytes,
        [&](std::uint8_t* output, int capacity) {
            int link = -1;
            long decoded;
            unsigned holes = 0;
            do {
                decoded = ov_read(&decoder->file, reinterpret_cast<char*>(output),
                                  capacity, 0, 2, 1, &link);
                if (decoder->source_error) return OV_EREAD;
                // libvorbis can recover after a sync interruption. Bound the
                // retries so damaged input cannot keep the worker spinning.
            } while (decoded == OV_HOLE && ++holes <= MaxConsecutiveHoles);
            if (decoded < std::numeric_limits<int>::min() ||
                decoded > std::numeric_limits<int>::max()) return OV_EFAULT;
            if (decoded > 0 && link != decoder->validated_link) {
                const auto* info = ov_info(&decoder->file, link);
                if (!info || info->channels != decoder->channels ||
                    info->rate != decoder->rate) return OV_EBADLINK;
                decoder->validated_link = link;
            }
            return static_cast<int>(decoded);
        }, static_cast<int>(pcm_samples::FrameBytes(decoder->channels, 16)));
#if defined(_WIN32) && defined(E2E5_HOST_SDL_WINDOW)
    if (!decoder->reported_pcm && result.error == 0 && result.bytes > 0 &&
        runtime_platform::BackgroundWindow()) {
        decoder->reported_pcm = true;
        diagnostics::Eventf(diagnostics::Category::Audio, diagnostics::Level::Info,
                            "vorbis_pcm_decoded", "bytes=%d rate=%u channels=%d",
                            result.bytes, decoder->rate, decoder->channels);
    }
#endif
    return result;
}

void Close(Decoder* decoder) noexcept {
    if (!decoder) return;
    if (decoder->opened) ov_clear(&decoder->file);
    delete decoder;
}

} // namespace srhd_awa::platform::vorbis_decoder
