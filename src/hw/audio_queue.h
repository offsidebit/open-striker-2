#pragma once
// The queue between the game, which produces 44,100 samples per emulated second, and the sound card, which takes them
// on its own thread and clock.
//
// The frame rate follows the display, so the two clocks drift: the reader keeps the queue near its target by consuming
// up to 0.5% faster or slower (linear interpolation), a pitch change far below what can be heard.
//
// When the game stalls and the queue runs dry, the sound fades out and stays silent until there is a reserve again.
// Playing every sample as it arrives instead leaves a hole in block after block, heard as crackle: 4 to 7 clicks over
// 0.1 to 0.3 s for each stall, because a display-paced game does not make up for the frames it missed.
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>

namespace vs2 {

class AudioQueue {
public:
    // Game thread. A full queue drops the sample.
    void push(int16_t left, int16_t right) {
        const uint32_t wr = wr_.load(std::memory_order_relaxed);
        if (wr - rd_.load(std::memory_order_acquire) >= kSize) return;
        ring_[(wr & (kSize - 1)) * 2] = left;
        ring_[(wr & (kSize - 1)) * 2 + 1] = right;
        wr_.store(wr + 1, std::memory_order_release);
    }

    // Any thread: drop everything queued (done by the reader).
    void flush() { flush_.store(true); }

    // Sound card's thread.
    void pull(int16_t* out, int frames) {
        if (flush_.exchange(false)) {
            rd_.store(wr_.load(std::memory_order_acquire), std::memory_order_release);
            waiting_ = true;
        }
        uint32_t rd = rd_.load(std::memory_order_relaxed);
        const uint32_t wr = wr_.load(std::memory_order_acquire);
        const double fill = wr - rd;
        if (waiting_ && fill >= kResume) waiting_ = false;
        const double step = 1.0 + 0.005 * std::clamp((fill - kTarget) / kTarget, -1.0, 1.0);
        for (int i = 0; i < frames; ++i) {
            if (!waiting_ && wr - rd < 2) {
                waiting_ = true;
                ++stalls_;
            }
            if (waiting_) {
                gain_ = 0.0f;
                last_[0] *= kDecay;
                last_[1] *= kDecay;
            } else {
                gain_ = std::min(1.0f, gain_ + kFadeIn);
                const int16_t* a = &ring_[(rd & (kSize - 1)) * 2];
                const int16_t* b = &ring_[((rd + 1) & (kSize - 1)) * 2];
                for (int c = 0; c < 2; ++c) last_[c] = (float)(a[c] + (b[c] - a[c]) * frac_) * gain_;
                frac_ += step;
                const int whole = (int)frac_;
                frac_ -= whole;
                rd += whole;
            }
            out[i * 2] = (int16_t)std::lround(last_[0]);
            out[i * 2 + 1] = (int16_t)std::lround(last_[1]);
        }
        rd_.store(rd, std::memory_order_release);
    }

    uint64_t stalls() const { return stalls_; }   // times the queue ran dry while playing

private:
    static constexpr uint32_t kSize = 1u << 15;
    static constexpr double kTarget = 2048.0;     // samples queued (~46 ms)
    static constexpr double kResume = 1536.0;     // reserve before the sound starts: two blocks of the card and a frame's jitter
    static constexpr float kDecay = 0.97f;        // fade out in ~3 ms
    static constexpr float kFadeIn = 1.0f / 256;  // ~6 ms

    int16_t ring_[kSize * 2] = {};
    std::atomic<uint32_t> wr_{0}, rd_{0};
    std::atomic<bool> flush_{false};
    // the reader's own
    double frac_ = 0.0;
    float last_[2] = {0.0f, 0.0f};
    float gain_ = 0.0f;
    bool waiting_ = true;
    uint64_t stalls_ = 0;
};

}  // namespace vs2
