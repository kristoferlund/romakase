#include "core_audio.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace rk {

namespace {

inline float hermite4(float y0, float y1, float y2, float y3, float t) {
    float c0 = y1;
    float c1 = 0.5f * (y2 - y0);
    float c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3;
    float c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
    return ((c3 * t + c2) * t + c1) * t + c0;
}

} // namespace

CoreAudio::~CoreAudio() {
    shutdown();
}

bool CoreAudio::init(double core_sample_rate, int latency_ms, bool handheld) {
    shutdown();

    in_rate_ = (core_sample_rate > 1000.0) ? core_sample_rate : 44100.0;

    if ((SDL_WasInit(SDL_INIT_AUDIO) & SDL_INIT_AUDIO) == 0) {
        if (SDL_InitSubSystem(SDL_INIT_AUDIO) != 0) {
            std::fprintf(stderr, "romakase-play: SDL_InitSubSystem(AUDIO) failed: %s\n", SDL_GetError());
            return false;
        }
    }

    SDL_AudioSpec want{};
    want.freq = 48000;
    want.format = AUDIO_F32SYS;
    want.channels = 2;
    want.samples = handheld ? 512 : 256;
    want.callback = &CoreAudio::sdl_callback;
    want.userdata = this;

    SDL_AudioSpec have{};
    dev_ = SDL_OpenAudioDevice(nullptr, 0, &want, &have, SDL_AUDIO_ALLOW_FREQUENCY_CHANGE);
    if (dev_ == 0) {
        std::fprintf(stderr, "romakase-play: SDL_OpenAudioDevice failed: %s\n", SDL_GetError());
        return false;
    }

    out_rate_ = static_cast<double>(have.freq > 0 ? have.freq : 48000);
    int clamped_ms = std::clamp(latency_ms, 16, 200);
    target_frames_ = std::clamp(
        static_cast<uint32_t>(std::lround(out_rate_ * clamped_ms / 1000.0)),
        512u, kRingFrames / 2u);

    flush();
    SDL_PauseAudioDevice(dev_, 0);
    return true;
}

void CoreAudio::shutdown() {
    if (dev_ != 0) {
        SDL_CloseAudioDevice(dev_);
        dev_ = 0;
    }
    flush();
}

void CoreAudio::set_core_rate(double core_sample_rate) {
    if (core_sample_rate > 1000.0) {
        in_rate_ = core_sample_rate;
    }
}

void CoreAudio::set_muted(bool muted) {
    muted_.store(muted, std::memory_order_relaxed);
}

void CoreAudio::set_fast_forward(bool ff) {
    fast_forward_.store(ff, std::memory_order_relaxed);
}

void CoreAudio::play_ui_sfx(SfxKind kind) {
    if (dev_ == 0) return;
    UiVoice v;
    v.active = true;
    v.pos = 0;
    const float sr = static_cast<float>(std::max(8000.0, out_rate_));
    switch (kind) {
        case SfxKind::Move:
            v.f0 = 420.0f; v.f1 = 520.0f; v.total = static_cast<int>(sr * 0.032f); v.amp = 0.09f;
            break;
        case SfxKind::Accept:
            v.f0 = 523.25f; v.f1 = 783.99f; v.total = static_cast<int>(sr * 0.085f); v.amp = 0.13f;
            break;
        case SfxKind::Back:
            v.f0 = 440.0f; v.f1 = 311.13f; v.total = static_cast<int>(sr * 0.068f); v.amp = 0.11f;
            break;
        case SfxKind::Favorite:
            v.f0 = 659.25f; v.f1 = 1046.50f; v.total = static_cast<int>(sr * 0.110f); v.amp = 0.13f;
            break;
    }
    std::lock_guard<std::mutex> lock(sfx_mutex_);
    bool placed = false;
    for (auto& slot : sfx_voices_) {
        if (!slot.active) { slot = v; placed = true; break; }
    }
    if (!placed) sfx_voices_[0] = v;
    uint8_t active = 0;
    for (const auto& slot : sfx_voices_) {
        if (slot.active) ++active;
    }
    sfx_active_.store(active, std::memory_order_release);
}

void CoreAudio::flush() {
    std::memset(ring_, 0, sizeof(ring_));
    // Pre-fill target_frames_ of silence so playback starts centered in the DRC window with 0 startup underruns.
    read_pos_.store(0, std::memory_order_release);
    write_pos_.store(target_frames_, std::memory_order_release);
    single_count_ = 0;
    frac_pos_ = 0.0;
    drc_ema_ = 0.0;
    for (int i = 0; i < 4; ++i) { hist_l_[i] = 0.0f; hist_r_[i] = 0.0f; }
}

uint32_t CoreAudio::queued_frames() const {
    uint32_t w = write_pos_.load(std::memory_order_acquire);
    uint32_t r = read_pos_.load(std::memory_order_acquire);
    return w - r;
}

double CoreAudio::fill_ratio() const {
    return static_cast<double>(queued_frames()) / static_cast<double>(std::max(1u, target_frames_));
}

void CoreAudio::push_sample(int16_t left, int16_t right) {
    single_buf_[single_count_ * 2 + 0] = left;
    single_buf_[single_count_ * 2 + 1] = right;
    ++single_count_;
    if (single_count_ >= 64) {
        flush_single_buf();
    }
}

void CoreAudio::flush_single_buf() {
    if (single_count_ > 0) {
        size_t n = single_count_;
        single_count_ = 0;
        push_batch(single_buf_, n);
    }
}

size_t CoreAudio::push_batch(const int16_t* interleaved_s16, size_t frames) {
    if (!interleaved_s16 || frames == 0 || dev_ == 0) return frames;
    if (single_count_ > 0) flush_single_buf();

    const bool ff = fast_forward_.load(std::memory_order_relaxed);
    const uint32_t w_start = write_pos_.load(std::memory_order_relaxed);
    const uint32_t r_cur = read_pos_.load(std::memory_order_acquire);
    const uint32_t queued = w_start - r_cur;

    // During fast-forward, avoid backing up the ring buffer; keep latency low.
    if (ff && queued > target_frames_) {
        return frames;
    }

    // Dynamic Rate Control (DRC): smoothly skew resampling ratio by up to +/-0.8%
    // so non-60.00 Hz cores (59.73 Hz GBA, 60.10 Hz SNES/NES) lock 1:1 to VSync cleanly.
    const double fill_err = (static_cast<double>(target_frames_) - static_cast<double>(queued)) /
                            static_cast<double>(std::max(1u, target_frames_));
    drc_ema_ = drc_ema_ * 0.90 + std::clamp(fill_err, -1.0, 1.0) * 0.10;
    const double drc_skew = std::clamp(drc_ema_, -1.0, 1.0) * 0.008;
    const double step = (in_rate_ / out_rate_) * (1.0 - drc_skew);

    constexpr float kScale = 1.0f / 32768.0f;
    uint32_t w = w_start;
    const uint32_t max_w = r_cur + (kRingFrames - 64);

    // The rate control needs many seconds to fill an empty buffer, with a gap every few milliseconds until then.
    // One longer gap is better.
    if (rebuffer_ && queued == 0 && !ff && !muted_.load(std::memory_order_relaxed)) {
        for (; w - w_start < target_frames_; ++w) {
            const uint32_t slot = (w & kRingMask) * 2u;
            ring_[slot + 0] = ring_[slot + 1] = 0.0f;
        }
        drc_ema_ = 0.0;
    }

    float hl0 = hist_l_[0], hl1 = hist_l_[1], hl2 = hist_l_[2], hl3 = hist_l_[3];
    float hr0 = hist_r_[0], hr1 = hist_r_[1], hr2 = hist_r_[2], hr3 = hist_r_[3];
    double fp = frac_pos_;

    for (size_t i = 0; i < frames; ++i) {
        hl0 = hl1; hl1 = hl2; hl2 = hl3;
        hl3 = static_cast<float>(interleaved_s16[i * 2 + 0]) * kScale;

        hr0 = hr1; hr1 = hr2; hr2 = hr3;
        hr3 = static_cast<float>(interleaved_s16[i * 2 + 1]) * kScale;

        while (fp < 1.0) {
            if (w < max_w) {
                float t = static_cast<float>(fp);
                float ol = hermite4(hl0, hl1, hl2, hl3, t);
                float or_ = hermite4(hr0, hr1, hr2, hr3, t);
                uint32_t slot = (w & kRingMask) * 2u;
                ring_[slot + 0] = std::clamp(ol, -1.0f, 1.0f);
                ring_[slot + 1] = std::clamp(or_, -1.0f, 1.0f);
                ++w;
            }
            fp += step;
        }
        fp -= 1.0;
    }

    hist_l_[0] = hl0; hist_l_[1] = hl1; hist_l_[2] = hl2; hist_l_[3] = hl3;
    hist_r_[0] = hr0; hist_r_[1] = hr1; hist_r_[2] = hr2; hist_r_[3] = hr3;
    frac_pos_ = fp;

    write_pos_.store(w, std::memory_order_release);
    return frames;
}

void CoreAudio::sdl_callback(void* userdata, Uint8* stream, int len) {
    auto* self = static_cast<CoreAudio*>(userdata);
    float* out = reinterpret_cast<float*>(stream);
    uint32_t frames = static_cast<uint32_t>(len) / (2u * sizeof(float));
    self->drain_to_device(out, frames);
}

void CoreAudio::drain_to_device(float* out, uint32_t frames) {
    const bool muted = muted_.load(std::memory_order_relaxed);
    const uint32_t w = write_pos_.load(std::memory_order_acquire);
    uint32_t r = read_pos_.load(std::memory_order_relaxed);
    const uint32_t avail = w - r;

    if (muted) {
        // Consume queued samples silently so buffer does not stall, fading cleanly to 0.
        uint32_t skip = std::min(avail, frames);
        read_pos_.store(r + skip, std::memory_order_release);
        if (gain_ <= 0.0f && std::abs(last_l_) < 1e-6f && std::abs(last_r_) < 1e-6f) {
            std::memset(out, 0, static_cast<size_t>(frames) * 2u * sizeof(float));
        } else {
            for (uint32_t i = 0; i < frames; ++i) {
                gain_ = std::max(0.0f, gain_ - (1.0f / 64.0f));
                last_l_ *= 0.96f;
                last_r_ *= 0.96f;
                out[i * 2 + 0] = last_l_ * gain_;
                out[i * 2 + 1] = last_r_ * gain_;
            }
        }
    } else {
        const uint32_t to_copy = std::min(avail, frames);
        if (to_copy > 0) {
            if (gain_ >= 1.0f) {
                // Steady-state fast path: contiguous memcpy around ring wrap.
                const uint32_t start = r & kRingMask;
                const uint32_t first = std::min(to_copy, kRingFrames - start);
                std::memcpy(out, &ring_[start * 2u], static_cast<size_t>(first) * 2u * sizeof(float));
                if (to_copy > first) {
                    std::memcpy(out + first * 2u, ring_, static_cast<size_t>(to_copy - first) * 2u * sizeof(float));
                }
                last_l_ = out[(to_copy - 1u) * 2u + 0];
                last_r_ = out[(to_copy - 1u) * 2u + 1];
            } else {
                for (uint32_t i = 0; i < to_copy; ++i) {
                    uint32_t slot = ((r + i) & kRingMask) * 2u;
                    gain_ = std::min(1.0f, gain_ + (1.0f / 64.0f));
                    last_l_ = ring_[slot + 0];
                    last_r_ = ring_[slot + 1];
                    out[i * 2 + 0] = last_l_ * gain_;
                    out[i * 2 + 1] = last_r_ * gain_;
                }
            }
            read_pos_.store(r + to_copy, std::memory_order_release);
        }

        if (to_copy < frames) {
            underruns_.fetch_add(1, std::memory_order_relaxed);
            // Smooth decay to silence instead of hard step (zero audible click on underrun).
            for (uint32_t i = to_copy; i < frames; ++i) {
                last_l_ *= 0.94f;
                last_r_ *= 0.94f;
                out[i * 2 + 0] = last_l_;
                out[i * 2 + 1] = last_r_;
            }
        }
    }

    // Mix UI SFX (atomic zero check avoids mutex traffic completely during gameplay).
    if (sfx_active_.load(std::memory_order_acquire) != 0 && sfx_mutex_.try_lock()) {
        const float inv_sr = 1.0f / static_cast<float>(std::max(8000.0, out_rate_));
        uint8_t remaining = 0;
        for (auto& v : sfx_voices_) {
            if (!v.active) continue;
            for (uint32_t f = 0; f < frames; ++f) {
                if (v.pos >= v.total) { v.active = false; break; }
                float p = static_cast<float>(v.pos) / static_cast<float>(v.total);
                float freq = v.f0 + (v.f1 - v.f0) * (p > 0.45f ? 1.0f : 0.0f);
                v.phase += freq * inv_sr;
                if (v.phase >= 1.0f) v.phase -= 1.0f;
                float tri = 1.0f - 4.0f * std::abs(v.phase - 0.5f);
                float env = (1.0f - p) * (1.0f - p);
                float sample = tri * env * v.amp;
                out[f * 2 + 0] = std::clamp(out[f * 2 + 0] + sample, -0.98f, 0.98f);
                out[f * 2 + 1] = std::clamp(out[f * 2 + 1] + sample, -0.98f, 0.98f);
                ++v.pos;
            }
            if (v.active) ++remaining;
        }
        sfx_active_.store(remaining, std::memory_order_release);
        sfx_mutex_.unlock();
    }
}

} // namespace rk
