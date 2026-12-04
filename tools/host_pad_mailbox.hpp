#pragma once

#include "input_platform.hpp"
#include "host_atomic_file.hpp"
#include <chrono>
#include <filesystem>
#include <fstream>
#include <optional>

namespace srhd_awa::hostview::mailbox {
struct Sample {
    std::uint64_t sequence{}, mask{};
    platform::input_platform::RawInput raw;
};

inline std::optional<Sample> Read(const std::filesystem::path& directory, std::uint64_t previous) {
    std::ifstream file(directory / "pad-input.txt");
    Sample sample;
    if (!(file >> sample.sequence >> sample.mask) || sample.sequence <= previous ||
        sample.mask >= (1u << 19)) return {};
    const auto set = [mask = sample.mask](unsigned bit) { return (mask & (1u << bit)) != 0; };
    auto& raw = sample.raw;
    raw.a = set(0); raw.b = set(1); raw.dpad_up = set(2); raw.dpad_down = set(3);
    raw.dpad_left = set(4); raw.dpad_right = set(5); raw.r3 = set(6); raw.l3 = set(7);
    raw.x = set(8); raw.plus = set(9); raw.l = set(11); raw.r = set(12);
    raw.y = set(13); raw.minus = set(14); raw.zr = set(16); raw.zl = set(17);
    if (set(10)) {
        if (!(file >> raw.touch_x >> raw.touch_y) || raw.touch_x < 0 || raw.touch_x >= 1280 ||
            raw.touch_y < 0 || raw.touch_y >= 720) return {};
        raw.touch = true;
    }
    const auto stick = [&file](int& x, int& y) {
        return (file >> x >> y) && x >= -32767 && x <= 32767 && y >= -32767 && y <= 32767;
    };
    if (set(15) && !stick(raw.stick_x, raw.stick_y)) return {};
    if (set(18) && !stick(raw.right_stick_x, raw.right_stick_y)) return {};
    return sample;
}

inline bool Acknowledge(const std::filesystem::path& directory, const Sample& sample,
                        std::chrono::milliseconds share_retry = {}) {
    const auto temporary = directory / "pad-ack.tmp";
    std::ofstream file(temporary);
    file << sample.sequence << ' ' << sample.mask << '\n';
    file.close();
    if (!file) return false;
    return platform::host_atomic_file::Publish(temporary, directory / "pad-ack.txt", share_retry);
}
}
