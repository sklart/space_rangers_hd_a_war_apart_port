#include "native_text.hpp"

#include <array>
#include <cassert>
#include <limits>
#include <stdexcept>

namespace text = srhd_awa::matrixgame::text_backend;

int main() {
    text::native::Data font;
    font.height = 1;
    font.map.resize(128, 65535);
    font.map['A'] = 0;
    font.glyphs.push_back({'A', 1, 2, 2, 1, 1, {std::byte{255}}});

    std::array<std::byte, 18> pixels{};
    pixels.front() = pixels.back() = std::byte{0x5a};
    auto output = std::span(pixels).subspan(1, 16);
    text::Rect bounds{0, 0, 2, 2};
    assert(text::native::Draw(font, L"A", 1, bounds, 0x120, 0xffffffffu, output, 2, 2, 8) == 1);
    assert(output[0] == std::byte{255} && output[3] == std::byte{255});
    assert(pixels.front() == std::byte{0x5a} && pixels.back() == std::byte{0x5a});

    const auto before = pixels;
    auto reject = [&](unsigned width, unsigned height, unsigned pitch, std::size_t bytes) {
        bool rejected = false;
        try {
            text::native::Draw(font, L"A", 1, bounds, 0x120, 0xffffffffu,
                               output.first(bytes), width, height, pitch);
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        assert(rejected && pixels == before);
    };
    reject(2, 2, 7, 16);
    reject(std::numeric_limits<unsigned>::max() / 4 + 1, 1, 4, 4);
    reject(0, 2, 8, 16);
    reject(2, 0, 8, 16);
    reject(2, 2, 8, 15);
}
