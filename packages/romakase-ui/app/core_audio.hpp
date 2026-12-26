#pragma once

#include "audio.hpp"
#include <SDL2/SDL.h>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <mutex>

namespace rk {

// Lock-free SPSC stereo audio resampler + Dynamic Rate Control (DRC) for libretro cores.
// Zero mutex locks and zero heap allocations in the emulation or SDL audio callback paths.
class CoreAudio {
public:
    CoreAudio() = default;
    ~CoreAudio();

    CoreAudio(const CoreAudio&) = delete;
    CoreAudio& operator=(const CoreAudio&) = delete;

    bool init(double core_sample_rate, int latency_ms, bool handheld);
    void shutdown();

    void set_core_rate(double core_sample_rate);
    void set_muted(bool muted);
    // Fill the buffer again at once if it runs empty.
    void set_rebuffer(bool on) { rebuffer_ = on; }
    void set_fast_forward(bool ff);
    void flush();
    void play_ui_sfx(SfxKind kind);

    // Called from libretro audio callbacks on the emulation thread.
    void push_sample(int16_t left, int16_t right);
    size_t push_batch(const int16_t* interleaved_s16, size_t frames);

    // Current audio buffer fill ratio relative to target latency (1.0 = on target).
    double fill_ratio() const;
    uint32_t queued_frames() const;
    uint32_t target_frames() const { return target_frames_; }
    uint64_t underrun_count() const { return underruns_.load(std::memory_order_relaxed); }

private:
    static constexpr uint32_t kRingFrames = 16384; // power of 2 (~341 ms at 48 kHz)
    static constexpr uint32_t kRingMask = kRingFrames - 1;

    static void sdl_callback(void* userdata, Uint8* stream, int len);
    void drain_to_device(float* out, uint32_t frames);
    void flush_single_buf();

    SDL_AudioDeviceID dev_ = 0;
    double in_rate_ = 44100.0;
    double out_rate_ = 48000.0;
    uint32_t target_frames_ = 2304; // 48 ms @ 48 kHz
    double drc_ema_ = 0.0;

    // 4-point cubic Hermite resampler state (emulation thread only)
    float hist_l_[4] = {0, 0, 0, 0};
    float hist_r_[4] = {0, 0, 0, 0};
    double frac_pos_ = 0.0;

    // Tiny stack batcher for retro_audio_sample() single-frame calls
    int16_t single_buf_[128] = {};
    size_t single_count_ = 0;

    // Lock-free SPSC ring buffer (cache-line separated indices)
    bool rebuffer_ = false;
    float ring_[kRingFrames * 2] = {};
    alignas(64) std::atomic<uint32_t> write_pos_{0};
    alignas(64) std::atomic<uint32_t> read_pos_{0};
    std::atomic<bool> muted_{false};
    std::atomic<bool> fast_forward_{false};
    std::atomic<uint64_t> underruns_{0};

    // Audio thread fade smoothing state (prevents pops on pause/underrun)
    float last_l_ = 0.0f;
    float last_r_ = 0.0f;
    float gain_ = 1.0f;

    // Lightweight pause-menu UI SFX voices (mixed even when game audio is muted)
    struct UiVoice {
        bool active = false;
        float phase = 0.0f;
        float f0 = 440.0f;
        float f1 = 440.0f;
        int pos = 0;
        int total = 1;
        float amp = 0.10f;
    };
    std::mutex sfx_mutex_;
    std::array<UiVoice, 4> sfx_voices_{};
    std::atomic<uint8_t> sfx_active_{0};
};

} // namespace rk
