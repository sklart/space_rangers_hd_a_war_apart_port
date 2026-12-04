#pragma once
// On-demand host diagnostics. Excluded from the Switch presentation path.
#include <cstdio>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <chrono>
#include <filesystem>
#include <string>
#include <vector>

namespace srhd_awa::platform::host_frame_capture {
inline void Requested(const char* directory, unsigned screen, const void* pixels,
                      int pitch, int width, int height, unsigned depth, bool registered_owner,
                      int aux_width, int aux_height, std::uint64_t hash,
                      std::uint64_t frame = 0, int cursor_x = -1, int cursor_y = -1) {
  static unsigned completed{};
  char path[1200]{};
  std::snprintf(path, sizeof(path), "%s/frame-request.txt", directory);
  unsigned sequence{}, expected{};
  if (auto* input = std::fopen(path, "r")) {
    const auto count = std::fscanf(input, "%u %u", &sequence, &expected);
    std::fclose(input);
    if (count != 2) return;
  } else return;
  if (sequence <= completed || sequence > 256 || expected != screen) return;
  std::snprintf(path, sizeof(path), "%s/frame-%u.ppm", directory, sequence);
  bool ok = false;
  if (auto* output = std::fopen(path, "wb")) {
    ok = std::fprintf(output, "P6\n%d %d\n255\n", width, height) > 0;
    std::vector<unsigned char> row(static_cast<std::size_t>(width) * 3);
    for (int y = 0; y < height && ok; ++y) {
      const auto* source = reinterpret_cast<const std::uint16_t*>(
          static_cast<const unsigned char*>(pixels) + y * pitch);
      for (int x = 0; x < width; ++x) {
        row[x * 3] = ((source[x] >> 11) & 31) * 255 / 31;
        row[x * 3 + 1] = ((source[x] >> 5) & 63) * 255 / 63;
        row[x * 3 + 2] = (source[x] & 31) * 255 / 31;
      }
      ok = std::fwrite(row.data(), 1, row.size(), output) == row.size();
    }
    if (std::fclose(output)) ok = false;
  }
  char temporary[1200]{};
  std::snprintf(temporary, sizeof(temporary), "%s/frame-%u.json.tmp", directory, sequence);
  if (auto* output = std::fopen(temporary, "w")) {
    const bool written = std::fprintf(output,
        "{\"sequence\":%u,\"screen\":%u,\"width\":%d,\"height\":%d,\"pitch\":%d,"
        "\"depth\":%u,\"registered_owner\":%s,\"reason\":\"explicit-host-request\",\"aux_width\":%d,\"aux_height\":%d,"
        "\"rgb565_hash\":\"%016llx\",\"complete\":%s,\"frame\":%llu,\"cursor\":[%d,%d]}\n",
        sequence, screen, width, height, pitch, depth, registered_owner ? "true" : "false", aux_width, aux_height,
        static_cast<unsigned long long>(hash), ok ? "true" : "false",
        static_cast<unsigned long long>(frame), cursor_x, cursor_y) > 0;
    const bool closed = std::fclose(output) == 0;
    std::snprintf(path, sizeof(path), "%s/frame-%u.json", directory, sequence);
    if (written && closed && std::rename(temporary, path) == 0) completed = sequence;
  }
}

// Service requests from the host UI pump even when the game stops repainting.
// The retained bytes are the last completed game frame, without debugger UI.
struct LastFrame {
  std::vector<std::uint16_t> pixels;
  unsigned screen{}, depth{};
  int width{}, height{}, aux_width{}, aux_height{};
  int cursor_x{-1}, cursor_y{-1};
  bool registered_owner{};
  std::uint64_t hash{}, number{};
  std::chrono::steady_clock::time_point last_counter;

  void Remember(unsigned id, const void* source, int stride, int w, int h,
                unsigned stack_depth, bool registered, int aux_w, int aux_h, std::uint64_t rgb_hash,
                int x, int y) {
    screen = id;
    depth = stack_depth;
    registered_owner = registered;
    width = w;
    height = h;
    aux_width = aux_w;
    aux_height = aux_h;
    hash = rgb_hash;
    cursor_x = x;
    cursor_y = y;
    ++number;
    pixels.resize(static_cast<std::size_t>(w) * h);
    for (int y = 0; y < h; ++y)
      std::memcpy(pixels.data() + static_cast<std::size_t>(w) * y,
                  static_cast<const unsigned char*>(source) + static_cast<std::size_t>(stride) * y,
                  static_cast<std::size_t>(w) * sizeof(std::uint16_t));
  }

  void Service() {
    const auto* directory = std::getenv("SRHD_HOSTVIEW_FRAMES");
    if (directory && number)
      Requested(directory, screen, pixels.data(), width * 2, width, height, depth,
                registered_owner, aux_width, aux_height, hash, number, cursor_x, cursor_y);
    if (const auto* counter = std::getenv("SRHD_HOSTVIEW_FRAME_COUNTER")) {
      const auto now = std::chrono::steady_clock::now();
      if (now - last_counter < std::chrono::milliseconds(25)) return;
      last_counter = now;
      const auto temporary = std::string(counter) + ".tmp";
      if (auto* file = std::fopen(temporary.c_str(), "w")) {
        const bool ok = std::fprintf(file, "%llu\n", static_cast<unsigned long long>(number)) > 0;
        if (std::fclose(file) == 0 && ok) {
          std::error_code error;
          std::filesystem::rename(temporary, counter, error);
        }
      }
    }
  }
};

inline LastFrame last_frame;
}
