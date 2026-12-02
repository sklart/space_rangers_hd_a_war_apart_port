#include "sdl_audio_output.hpp"
#include "rangers_audio_bridge.hpp"

#include <SDL2/SDL.h>

#include <cassert>
#include <chrono>
#include <cstdint>
#include <string>
#include <thread>
#include <vector>

using srhd_awa::platform::audio::SdlOutput;

int main() {
    SDL_setenv("SDL_AUDIODRIVER", "dummy", 1);
    SdlOutput output;
    std::string error;
    assert(output.Open(&error) && error.empty());
    assert(output.OutputRate() > 0);
    constexpr std::uint8_t sample[4]{0, 64, 0, 64};
    const auto stream = output.CreateStream(4, 44100, 2, 16);
    assert(stream != 0);
    assert(!output.StartStream(stream));
    namespace audio = srhd_awa::platform::audio;
    assert(output.WritePlayingStreamChunk(stream, 0, sample, sizeof(sample)) ==
        audio::StreamWriteResult::Unavailable);
    for (std::size_t chunk = 0; chunk < 3; ++chunk)
        assert(output.WriteStreamChunk(stream, chunk, sample, sizeof(sample)));
    assert(output.StartStream(stream, 0.5f));
    assert(output.WritePlayingStreamChunk(stream, 3, sample, sizeof(sample)) ==
        audio::StreamWriteResult::Rejected);
    bool advanced = false;
    for (int attempt = 0; attempt < 100; ++attempt) {
        const auto completed = output.DrainStreamCompleted(stream);
        if (completed[0] && completed[1] && completed[2]) {
            advanced = true;
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    assert(advanced);
    const auto stream_stats = output.GetStreamStats(stream);
    assert(stream_stats.valid && stream_stats.played_frames > 0);
    assert(stream_stats.underrun_frames > 0); // No worker refilled the 1-frame chunks.
    assert(stream_stats.callback_count > 0);
    auto later_stats = stream_stats;
    for (int attempt = 0; attempt < 100 && later_stats.callback_count < 2; ++attempt) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        later_stats = output.GetStreamStats(stream);
    }
    assert(later_stats.callback_count >= 2 && later_stats.callback_gap_max_us > 0);
    assert(later_stats.callback_max_us >= stream_stats.callback_max_us);
    assert(output.StopStream(stream));
    output.DrainStreamCompleted(stream);
    const std::array<std::uint32_t, 3> empty{};
    assert(output.DrainStreamCompleted(stream) == empty);
    output.CloseStream(stream);
    assert(!output.StartStream(stream));
    const auto reused = output.CreateStream(4, 44100, 2, 16);
    assert(reused && reused != stream && output.DrainStreamCompleted(stream) == empty);
    assert(output.DrainStreamCompleted(reused) == empty);
    output.CloseStream(reused);
    auto pcm = std::make_shared<audio::Pcm>();
    pcm->rate = 44100;
    pcm->channels = 2;
    pcm->bits = 16;
    pcm->bytes.assign(sample, sample + sizeof(sample));
    const auto voice = output.Add(pcm, audio::Bus::effects, true);
    assert(voice && output.ActiveVoices() == 1);
    const auto replay = output.Add(pcm, audio::Bus::effects, true, 0.5f, 0.0f, voice);
    assert(replay && replay != voice && !output.IsPlaying(voice));
    assert(output.IsPlaying(replay) && output.ActiveVoices() == 1);
    output.Close();

    namespace bridge = srhd_awa::platform::rangers_audio;
    assert(bridge::Open(&error));
    const bridge::Format format{1, 2, 44100, 176400, 4, 16};
    std::vector<std::uint8_t> effect(176400, 0);
    int effect_owner = 0;
    assert(bridge::PrepareEffect(&effect_owner, effect.data(), effect.size(), format));
    bridge::SetPan(&effect_owner, -0.5f);
    assert(bridge::Play(&effect_owner, false, 0.5f));
    assert(bridge::IsPlaying(&effect_owner));
    bridge::Stop(&effect_owner);
    bridge::Clear(&effect_owner);

    int music_owner = 0;
    assert(bridge::PrepareStream(&music_owner, 4, format));
    for (std::size_t chunk = 0; chunk < 3; ++chunk)
        assert(bridge::WriteStreamChunk(&music_owner, chunk, sample, sizeof(sample)));
    assert(bridge::Play(&music_owner, true, 1.0f));
    // Exercise the real bridge with both buses live, then change gain while
    // the music worker and SDL callback are active.
    int overlapping_effect_owner = 0;
    assert(bridge::PrepareEffect(&overlapping_effect_owner, effect.data(), effect.size(), format));
    assert(bridge::Play(&overlapping_effect_owner, false, 0.5f));
    assert(bridge::IsPlaying(&overlapping_effect_owner));
    bridge::SetGain(&music_owner, 0.25f);
    bridge::SetGain(&overlapping_effect_owner, 0.75f);
    std::this_thread::sleep_for(std::chrono::milliseconds(25));
    assert(bridge::IsPlaying(&overlapping_effect_owner));
    bridge::Stop(&overlapping_effect_owner);
    bridge::Clear(&overlapping_effect_owner);
    int first_event = -1;
    for (int attempt = 0; attempt < 100 && first_event < 0; ++attempt) {
        first_event = bridge::PollCompletion(&music_owner);
        if (first_event < 0)
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    assert(first_event == 1); // Original event 1 follows completed chunk 0.
    const auto bridge_stats = bridge::GetStreamStats(&music_owner);
    assert(bridge_stats.valid && bridge_stats.played_frames > 0);
    bridge::Clear(&music_owner);

    int deferred_owner = 0;
    constexpr std::size_t slow_chunk_bytes = 176400; // One second at stereo S16/44.1 kHz.
    std::vector<std::uint8_t> slow_chunk(slow_chunk_bytes, 0);
    assert(bridge::PrepareStream(&deferred_owner, slow_chunk_bytes, format));
    for (std::size_t chunk = 0; chunk < 3; ++chunk)
        assert(bridge::WriteStreamChunk(&deferred_owner, chunk, slow_chunk.data(), slow_chunk.size()));
    assert(bridge::Play(&deferred_owner, true, 1.0f));
    assert(!bridge::WriteStreamChunk(&deferred_owner, 0, slow_chunk.data(), slow_chunk.size()));
    assert(bridge::DeferStreamChunk(&deferred_owner, 0, slow_chunk.data(), slow_chunk.size()));
    assert(bridge::RetryDeferredStreamChunk(&deferred_owner) == bridge::DeferredWriteResult::Pending);
    auto retry = bridge::DeferredWriteResult::Pending;
    for (int attempt = 0; attempt < 150 && retry == bridge::DeferredWriteResult::Pending; ++attempt) {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        retry = bridge::RetryDeferredStreamChunk(&deferred_owner);
    }
    assert(retry == bridge::DeferredWriteResult::Written);
    assert(bridge::RetryDeferredStreamChunk(&deferred_owner) == bridge::DeferredWriteResult::None);
    assert(bridge::PollCompletion(&deferred_owner) == 1);
    assert(bridge::DeferStreamChunk(&deferred_owner, 1, slow_chunk.data(), slow_chunk.size()));
    bridge::Stop(&deferred_owner);
    for (std::size_t chunk = 0; chunk < 3; ++chunk)
        assert(bridge::WriteStreamChunk(&deferred_owner, chunk, slow_chunk.data(), slow_chunk.size()));
    assert(bridge::Play(&deferred_owner, true, 1.0f));
    assert(bridge::RetryDeferredStreamChunk(&deferred_owner) == bridge::DeferredWriteResult::None);
    int restarted_event = -1;
    for (int attempt = 0; attempt < 150 && restarted_event < 0; ++attempt) {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        restarted_event = bridge::PollCompletion(&deferred_owner);
    }
    assert(restarted_event == 1);
    bridge::Clear(&deferred_owner);
    bridge::Close();
}
