#pragma once
// The queue between the game, which produces 44,100 samples per emulated second, and the sound card, which takes them
// on its own thread and clock.
//
// The frame rate follows the display, so the two clocks drift: the reader keeps the queue near its target by consuming
// up to 0.5% faster or slower (linear interpolation), a pitch change far below what can be heard.
//
// Some sound cards ask for a lot at once: a Bluetooth adapter on PulseAudio takes 60 to 170 ms in one burst and then
// nothing for as long, and a reserve smaller than that runs dry at every burst. So the reader measures how far the
// card's requests swing around a steady 44,100 per second and keeps a reserve of that size: ~46 ms on a card with small
// requests, more only where it is needed.
//
// Such a card's sound server already holds a burst of its own, so a reserve for the whole burst delays every sound twice.
// When the requests come in large bursts, the reader therefore answers them a little above the playing speed instead
// of at once: the server's buffer is full again before its next burst, and the queue here can stay short.
//
// Sound that piles up beyond the reserve (the card started late, or paused) is dropped, or it would delay every sound for
// minutes.
//
// When the game stalls and the queue runs dry, the sound fades out and stays silent until there is a reserve again.
// Playing every sample as it arrives instead leaves a hole in block after block, heard as crackle: 4 to 7 clicks over
// 0.1 to 0.3 s for each stall, because a display-paced game does not make up for the frames it missed.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <thread>

namespace vs2 {

class AudioQueue {
public:
    // Game thread: `count` samples, left and right in turn. A full queue drops the ones that do not fit.
    void push(const int16_t* samples, uint32_t count) {
        const uint32_t wr = wr_.load(std::memory_order_relaxed);
        count = std::min(count, kSize - (wr - rd_.load(std::memory_order_acquire)));
        const uint32_t at = wr & (kSize - 1), first = std::min(count, kSize - at);
        std::memcpy(&ring_[at * 2], samples, first * 4);
        std::memcpy(&ring_[0], samples + first * 2, (count - first) * 4);
        wr_.store(wr + count, std::memory_order_release);
    }

    // Any thread: drop everything queued (done by the reader).
    void flush() { flush_.store(true); }

    // Sound card's thread.
    void pull(int16_t* out, int frames) {
        pace(frames);
        if (flush_.exchange(false)) {
            rd_.store(wr_.load(std::memory_order_acquire), std::memory_order_release);
            waiting_ = true;
        }
        uint32_t rd = rd_.load(std::memory_order_relaxed);
        const uint32_t wr = wr_.load(std::memory_order_acquire);
        const double ahead = measure(frames);
        // Sound queued while the card was late or stopped would delay everything after it, and the speed correction takes
        // minutes to work it off: it is dropped before playing starts, and later when there is much of it.
        const double most = frames + reserve_;
        double fill = wr - rd;
        if (fill > most + (waiting_ ? 0.0 : kExcess)) {
            rd = wr - (uint32_t)most;
            fill = wr - rd;
            gain_ = 0.0f;
        }
        if (waiting_ && fill >= frames + std::max(0.0, reserve_ - ahead)) waiting_ = false;
        const double level = fill + ahead - frames;   // the queue as it would be with the card asking steadily
        const double step = 1.0 + 0.005 * std::clamp((level - reserve_) / kReserve, -1.0, 1.0);
        for (int i = 0; i < frames; ++i) {
            if (!waiting_ && wr - rd < 2) {
                waiting_ = true;
                ++stalls_;
                margin_ = std::min(margin_ + kFrameJitter, 4.0 * kFrameJitter);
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

    double reserve() const { return reserve_; }   // samples kept queued
    uint64_t stalls() const { return stalls_; }   // times the queue ran dry while playing

private:
    // Holds a burst's requests back to kPace times the playing speed. A late request may be made up for at once.
    void pace(int frames) {
        if (!paced_) return;
        const auto now = Clock::now();
        due_ = std::max(due_, now - kCatchUp);
        if (due_ > now) std::this_thread::sleep_until(due_);
        due_ += std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(frames / (44100.0 * kPace)));
    }

    // Follows how far the card's requests run ahead of a steady 44,100 samples per second. The largest swing of the last
    // kSpans * kSpanSeconds, with a frame's jitter, is the reserve to keep. Returns how much of it this request and the
    // ones just before it have used.
    double measure(int frames) {
        const auto now = Clock::now();
        const double seconds = std::chrono::duration<double>(now - lastPull_).count();
        lastPull_ = now;
        if (seconds > 1.0) {   // the first request, or the card was stopped: it fills its own buffers now
            paced_ = false;
            restart_measure();
            return 0.0;
        }
        position_ -= seconds * 44100.0;
        const double before = position_;
        position_ += frames;
        settle_ -= seconds;
        if (settle_ > 0.0) return 0.0;

        spanSeconds_ += seconds;
        if (spanSeconds_ > kSpanSeconds) {
            spanSeconds_ = 0.0;
            margin_ = std::max(kFrameJitter, margin_ * 0.8);
            for (int i = kSpans - 1; i > 0; --i) spans_[i] = spans_[i - 1];
            spans_[0] = Span{};
        }
        spans_[0].low = std::min(spans_[0].low, before);
        spans_[0].high = std::max(spans_[0].high, position_);
        if (!paced_ && spans_[0].high - spans_[0].low > kLargeBurst) {
            paced_ = true;
            margin_ = kFrameJitter;
            due_ = now;
            restart_measure();
            return 0.0;
        }
        // Each span by itself: the card's clock and this one differ a little, which adds up over a minute.
        double swing = 0.0;
        for (const Span& s : spans_) swing = std::max(swing, s.high - s.low);
        reserve_ = std::clamp(swing + margin_, kReserve, kMaxReserve);
        return position_ - std::min(spans_[0].low, spans_[1].low);
    }

    void restart_measure() {
        settle_ = 1.0;
        position_ = spanSeconds_ = 0.0;
        for (Span& s : spans_) s = Span{};
        reserve_ = kReserve;
    }

    using Clock = std::chrono::steady_clock;
    static constexpr double kLargeBurst = 2646.0;    // 60 ms
    static constexpr double kPace = 1.15;
    static constexpr double kExcess = 2646.0;        // 60 ms
    static constexpr std::chrono::milliseconds kCatchUp{10};
    static constexpr uint32_t kSize = 1u << 15;
    static constexpr double kReserve = 2048.0;       // samples queued (~46 ms) for a card with small requests
    static constexpr double kMaxReserve = 11025.0;   // 250 ms
    static constexpr double kFrameJitter = 1100.0;   // a frame and a half of the game
    static constexpr int kSpans = 12;
    static constexpr double kSpanSeconds = 5.0;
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
    bool paced_ = false;
    Clock::time_point lastPull_{}, due_{};
    struct Span {
        double low = 1e18, high = -1e18;   // of position_
    };
    Span spans_[kSpans];
    double spanSeconds_ = 0.0, settle_ = 0.0;
    double margin_ = kFrameJitter;   // grows when the queue runs dry in spite of the reserve, then shrinks again
    double position_ = 0.0;   // samples asked for, less those due by the clock
    double reserve_ = kReserve;
    uint64_t stalls_ = 0;
};

}  // namespace vs2
