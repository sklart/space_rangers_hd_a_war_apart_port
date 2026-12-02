#include "sdl_audio_output.hpp"
#include "clock.hpp"
#include "diagnostics.hpp"
#include "stage_log.hpp"

#include <SDL2/SDL.h>

#include <cstring>
#include <exception>
#include <cmath>
#include <algorithm>
#include <utility>

namespace srhd_awa::platform::audio {

bool SdlOutput::Open(std::string* error) {
    if (IsOpen()) return true;
    if ((SDL_WasInit(SDL_INIT_AUDIO) & SDL_INIT_AUDIO) == 0) {
        if (SDL_InitSubSystem(SDL_INIT_AUDIO) != 0) {
            if (error) *error = SDL_GetError();
            diagnostics::Eventf(diagnostics::Category::Audio, diagnostics::Level::Error,
                                "audio_subsystem_failed", "reason=%s", SDL_GetError());
            return false;
        }
        owns_audio_subsystem_ = true;
    }
    SDL_AudioSpec requested{};
    requested.freq = 44100;
    requested.format = AUDIO_S16SYS;
    requested.channels = 2;
#if defined(__SWITCH__)
    // Hardware logs show callback gaps above 24 ms; 512 frames last only
    // 11.6 ms at 44.1 kHz. Keep more PCM queued through render spikes.
    requested.samples = 2048;
#else
    requested.samples = 512;
#endif
    requested.callback = &SdlOutput::AudioCallback;
    requested.userdata = this;
    SDL_AudioSpec obtained{};
    device_ = SDL_OpenAudioDevice(nullptr, 0, &requested, &obtained,
                                  SDL_AUDIO_ALLOW_FREQUENCY_CHANGE);
    if (device_ == 0 || obtained.freq <= 0 || obtained.format != AUDIO_S16SYS ||
        obtained.channels != 2) {
        if (error) *error = device_ ? "SDL audio format is not stereo S16" : SDL_GetError();
        diagnostics::Eventf(diagnostics::Category::Audio, diagnostics::Level::Error,
                            "audio_device_failed", "reason=%s",
                            device_ ? "SDL audio format is not stereo S16" : SDL_GetError());
        Close();
        return false;
    }
    output_rate_ = static_cast<std::uint32_t>(obtained.freq);
    callback_timing_ = {};
    char format_line[160]{};
    std::snprintf(format_line, sizeof(format_line),
        "audio obtained rate=%d format=%u channels=%u samples=%u",
        obtained.freq, static_cast<unsigned>(obtained.format),
        static_cast<unsigned>(obtained.channels), static_cast<unsigned>(obtained.samples));
    srhd_awa::platform::stage_log::Log(format_line);
#if defined(E2E5_HOST_SDL_WINDOW)
    SDL_Log("E2E AUDIO obtained freq=%d format=%u channels=%u samples=%u driver=%s",
            obtained.freq, static_cast<unsigned>(obtained.format),
            static_cast<unsigned>(obtained.channels),
            static_cast<unsigned>(obtained.samples), SDL_GetCurrentAudioDriver());
#endif
    try {
        mixer_ = std::make_unique<Mixer>(output_rate_);
        mix_buffer_.resize(std::max<std::size_t>(1, obtained.samples) * 2);
    } catch (const std::exception& failure) {
        if (error) *error = failure.what();
        diagnostics::Eventf(diagnostics::Category::Audio, diagnostics::Level::Error,
                            "audio_buffers_failed", "reason=%s", failure.what());
        Close();
        return false;
    }
    SDL_PauseAudioDevice(device_, 0);
    diagnostics::Eventf(diagnostics::Category::Audio, diagnostics::Level::Info,
                        "audio_device_opened", "rate=%d format=%u channels=%u samples=%u",
                        obtained.freq, static_cast<unsigned>(obtained.format),
                        static_cast<unsigned>(obtained.channels), static_cast<unsigned>(obtained.samples));
    return true;
}

void SdlOutput::Close() {
    const bool output_started = device_ && !mix_buffer_.empty();
    if (device_) {
        SDL_CloseAudioDevice(device_); // Joins the callback before PCM release.
        device_ = 0;
    }
    mixer_.reset();
    mix_buffer_.clear();
    for (auto& slot : streams_) {
        slot.ring.reset();
        slot.completion_pending.store(false, std::memory_order_relaxed);
    }
    output_rate_ = 0;
    if (owns_audio_subsystem_) {
        SDL_QuitSubSystem(SDL_INIT_AUDIO);
        owns_audio_subsystem_ = false;
    }
    if (output_started)
        diagnostics::Event(diagnostics::Category::Audio, diagnostics::Level::Info, "audio_device_closed");
}

std::uint64_t SdlOutput::Add(std::shared_ptr<const Pcm> pcm, Bus bus, bool loop,
                            float gain, float pan, std::uint64_t replace) {
    if (!device_) return 0;
    SDL_LockAudioDevice(device_);
    if (replace) mixer_->Stop(replace);
    mixer_->CollectFinished();
    const auto handle = mixer_->Add(std::move(pcm), bus, loop, gain, pan);
    SDL_UnlockAudioDevice(device_);
    return handle;
}

bool SdlOutput::Stop(std::uint64_t handle) {
    if (!device_) return false;
    SDL_LockAudioDevice(device_);
    const bool stopped = mixer_->Stop(handle);
    mixer_->CollectFinished();
    SDL_UnlockAudioDevice(device_);
    return stopped;
}

bool SdlOutput::IsPlaying(std::uint64_t handle) {
    if (!device_) return false;
    SDL_LockAudioDevice(device_);
    const bool playing = mixer_->IsPlaying(handle);
    SDL_UnlockAudioDevice(device_);
    return playing;
}

bool SdlOutput::SetGain(std::uint64_t handle, float gain, std::uint32_t fade_frames) {
    if (!device_) return false;
    SDL_LockAudioDevice(device_);
    const bool changed = mixer_->SetGain(handle, gain, fade_frames);
    SDL_UnlockAudioDevice(device_);
    return changed;
}

bool SdlOutput::SetPan(std::uint64_t handle, float pan) {
    if (!device_) return false;
    SDL_LockAudioDevice(device_);
    const bool changed = mixer_->SetPan(handle, pan);
    SDL_UnlockAudioDevice(device_);
    return changed;
}

void SdlOutput::SetMaster(Bus bus, float gain) {
    if (!device_) return;
    SDL_LockAudioDevice(device_);
    mixer_->SetMaster(bus, gain);
    SDL_UnlockAudioDevice(device_);
}

std::size_t SdlOutput::ActiveVoices() {
    if (!device_) return 0;
    SDL_LockAudioDevice(device_);
    const auto count = mixer_->ActiveVoices();
    SDL_UnlockAudioDevice(device_);
    return count;
}

void SdlOutput::CollectFinished() {
    if (!device_) return;
    SDL_LockAudioDevice(device_);
    mixer_->CollectFinished();
    SDL_UnlockAudioDevice(device_);
}

SdlOutput::StreamSlot* SdlOutput::FindStream(std::uint64_t handle) {
    const auto index = static_cast<std::uint32_t>(handle) - 1;
    if (index >= streams_.size()) return nullptr;
    auto& slot = streams_[index];
    return slot.ring && slot.generation == handle >> 32 ? &slot : nullptr;
}

std::uint64_t SdlOutput::CreateStream(std::size_t chunk_bytes,
                                      std::uint32_t source_rate,
                                      std::uint8_t channels, std::uint8_t bits) {
    if (!device_) return 0;
    auto ring = std::make_unique<StreamRing>();
    if (!ring->Initialize(chunk_bytes, source_rate, output_rate_, channels, bits))
        return 0;
    SDL_LockAudioDevice(device_);
    std::uint64_t handle = 0;
    for (std::size_t i = 0; i < streams_.size(); ++i) {
        auto& slot = streams_[i];
        if (slot.ring) continue;
        ++slot.generation;
        if (!slot.generation) ++slot.generation;
        slot.ring = std::move(ring);
        slot.gain = 1.0f;
        handle = (static_cast<std::uint64_t>(slot.generation) << 32) | (i + 1);
        break;
    }
    SDL_UnlockAudioDevice(device_);
    return handle;
}

bool SdlOutput::WriteStreamChunk(std::uint64_t handle, std::size_t chunk,
                                 const void* data, std::size_t bytes) {
    if (!device_) return false;
    SDL_LockAudioDevice(device_);
    auto* slot = FindStream(handle);
    const bool written = slot && slot->ring->WriteChunk(chunk, data, bytes);
    SDL_UnlockAudioDevice(device_);
    return written;
}

StreamWriteResult SdlOutput::WritePlayingStreamChunk(std::uint64_t handle, std::size_t chunk,
                                                       const void* data, std::size_t bytes) {
    if (!device_) return StreamWriteResult::Unavailable;
    SDL_LockAudioDevice(device_);
    auto* slot = FindStream(handle);
    auto result = StreamWriteResult::Unavailable;
    if (slot && slot->ring->IsPlaying())
        result = slot->ring->WriteChunk(chunk, data, bytes) ?
            StreamWriteResult::Written : StreamWriteResult::Rejected;
    SDL_UnlockAudioDevice(device_);
    return result;
}

bool SdlOutput::StartStream(std::uint64_t handle, std::optional<float> gain) {
    if (!device_) return false;
    SDL_LockAudioDevice(device_);
    auto* slot = FindStream(handle);
    if (slot && gain) slot->gain = pcm_samples::UnitGain(*gain);
    const bool started = slot && slot->ring->Start();
    if (started) slot->completion_pending.store(false, std::memory_order_relaxed);
    SDL_UnlockAudioDevice(device_);
    return started;
}

bool SdlOutput::StopStream(std::uint64_t handle) {
    if (!device_) return false;
    SDL_LockAudioDevice(device_);
    auto* slot = FindStream(handle);
    if (slot) slot->ring->Stop();
    SDL_UnlockAudioDevice(device_);
    return slot != nullptr;
}

bool SdlOutput::IsStreamPlaying(std::uint64_t handle) {
    if (!device_) return false;
    SDL_LockAudioDevice(device_);
    auto* slot = FindStream(handle);
    const bool playing = slot && slot->ring->IsPlaying();
    SDL_UnlockAudioDevice(device_);
    return playing;
}

bool SdlOutput::IsStreamPrimed(std::uint64_t handle) {
    if (!device_) return false;
    SDL_LockAudioDevice(device_);
    auto* slot = FindStream(handle);
    const bool primed = slot && slot->ring->IsPrimed();
    SDL_UnlockAudioDevice(device_);
    return primed;
}

bool SdlOutput::SetStreamGain(std::uint64_t handle, float gain) {
    if (!device_) return false;
    SDL_LockAudioDevice(device_);
    auto* slot = FindStream(handle);
    if (slot) slot->gain = pcm_samples::UnitGain(gain);
    SDL_UnlockAudioDevice(device_);
    return slot != nullptr;
}

std::array<std::uint32_t, StreamRing::kChunks> SdlOutput::DrainStreamCompleted(
    std::uint64_t handle) {
    if (!device_) return {};
    const auto index = static_cast<std::uint32_t>(handle) - 1;
    // The hint only skips empty polls. The device lock still protects the
    // counters and the handle check. A completion racing this load stays queued.
    if (index >= streams_.size() ||
        !streams_[index].completion_pending.load(std::memory_order_relaxed)) return {};
    SDL_LockAudioDevice(device_);
    auto* slot = FindStream(handle);
    const auto completed = slot ? slot->ring->DrainCompleted() :
        std::array<std::uint32_t, StreamRing::kChunks>{};
    if (slot) slot->completion_pending.store(false, std::memory_order_relaxed);
    SDL_UnlockAudioDevice(device_);
    return completed;
}

StreamStats SdlOutput::GetStreamStats(std::uint64_t handle) {
    if (!device_) return {};
    SDL_LockAudioDevice(device_);
    auto* slot = FindStream(handle);
    StreamStats stats = slot ? StreamStats{true, slot->ring->PlayedFrames(),
        slot->ring->UnderrunFrames(), slot->ring->RejectedWrites()} : StreamStats{};
    if (slot) stats.ready_chunks = slot->ring->ReadyChunks();
    const auto timing = callback_timing_;
    SDL_UnlockAudioDevice(device_);
    if (stats.valid) {
        stats.callback_count = timing.count;
        stats.callback_max_us = clock::CounterToMicroseconds(timing.max_ticks);
        stats.callback_gap_max_us = clock::CounterToMicroseconds(timing.max_gap_ticks);
    }
    return stats;
}

void SdlOutput::CloseStream(std::uint64_t handle) {
    if (!device_) return;
    SDL_LockAudioDevice(device_);
    auto* slot = FindStream(handle);
    std::unique_ptr<StreamRing> old;
    if (slot) {
        old = std::move(slot->ring);
        slot->completion_pending.store(false, std::memory_order_relaxed);
    }
    SDL_UnlockAudioDevice(device_);
}

void SdlOutput::AudioCallback(void* userdata, std::uint8_t* stream, int bytes) {
    const auto started = clock::Counter();
    if (bytes <= 0 || stream == nullptr) return;
    std::memset(stream, 0, static_cast<std::size_t>(bytes));
    auto* self = static_cast<SdlOutput*>(userdata);
    if (self == nullptr || !self->mixer_ || self->mix_buffer_.empty()) return;
    auto& timing = self->callback_timing_;
    if (timing.count) timing.max_gap_ticks = std::max(timing.max_gap_ticks, started - timing.last_start);
    ++timing.count;
    timing.last_start = started;
    auto* samples = reinterpret_cast<std::int16_t*>(stream);
    const std::size_t frames = static_cast<std::size_t>(bytes) /
        (2 * sizeof(std::int16_t));
    const std::size_t capacity = self->mix_buffer_.size() / 2;
    for (std::size_t offset = 0; offset < frames;) {
        const auto count = std::min(capacity, frames - offset);
        auto* mixed = self->mix_buffer_.data();
        std::fill_n(mixed, count * 2, 0.0f);
        self->mixer_->MixFloat(mixed, count);
        for (auto& slot : self->streams_) {
            if (slot.ring && slot.ring->RenderAddFloat(mixed, count, slot.gain))
                slot.completion_pending.store(true, std::memory_order_relaxed);
        }
        for (std::size_t i = 0; i < count * 2; ++i)
            samples[offset * 2 + i] = pcm_samples::ToS16(mixed[i]);
        offset += count;
    }
    timing.max_ticks = std::max(timing.max_ticks, clock::Counter() - started);
}

} // namespace srhd_awa::platform::audio
