// Texture upscaling at decode time (see texture_upscale.h). Written for this project; Catmull-Rom is the standard
// cubic convolution kernel (Keys 1981 with a = -1/2), the rest is a small edge rule of our own.
#include "texture_upscale.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <emmintrin.h>
#include <mutex>
#include <sys/resource.h>
#include <thread>
#include <unistd.h>
#include <unordered_map>

namespace vs2 {
int g_texUpscale = 1;
extern uint64_t g_frames;
}

namespace vs2::render {
namespace {

constexpr int kMinSide = 4;                 // smaller textures (solid colours, 1-texel gradients) stay as they are
constexpr int kMaxOutSide = 1024;           // larger textures get a smaller factor (or none): memory stays modest
constexpr float kFlatEqualShare = 0.55f;    // share of equal neighbour pairs that makes a texture flat-colour
constexpr float kEdgeContrast = 0.2f;       // channel spread (0..1) of a 2 x 2 block that counts as an edge
constexpr size_t kCacheBytes = 96u << 20;   // upscaled textures kept for reuse (taken ones are dropped first)

// Upscaled textures by content (and a job for each one not made yet), shared with the worker threads.
struct Cached {
    std::vector<uint32_t> source;   // while queued
    UpscaledTexels result;          // when done
    int w = 0, h = 0, factor = 1;
    bool done = false, taken = false;
};
std::mutex g_lock;
std::condition_variable g_wake;
std::unordered_map<uint64_t, Cached> g_cache;
std::deque<uint64_t> g_queue;
size_t g_cacheBytes = 0;
UpscaleStats g_stats;
std::unordered_map<uint64_t, double> g_msByFrame;   // VS2_TEX_STATS: render-thread time per frame

struct StatsAtExit {
    ~StatsAtExit() {
        if (g_texUpscale <= 1 || !std::getenv("VS2_TEX_STATS")) return;
        std::fprintf(stderr,
                     "[tex-upscale] x%d upscaled=%llu (flat=%llu cutout=%llu) cached=%llu skipped=%llu "
                     "texels %llu -> %llu, %.1f ms\n",
                     g_texUpscale, (unsigned long long)g_stats.upscaled, (unsigned long long)g_stats.flat,
                     (unsigned long long)g_stats.cutout, (unsigned long long)g_stats.cached,
                     (unsigned long long)g_stats.skipped, (unsigned long long)g_stats.texelsIn,
                     (unsigned long long)g_stats.texelsOut, g_stats.ms);
        std::vector<std::pair<double, uint64_t>> worst;
        for (auto [frame, ms] : g_msByFrame) worst.push_back({ms, frame});
        std::sort(worst.rbegin(), worst.rend());
        size_t over = 0;
        for (auto& [ms, frame] : worst) over += ms > 4.0;
        std::fprintf(stderr, "[tex-upscale] render thread: %zu frames spent time on upscaling, %zu of them more than 4 ms; worst:",
                     worst.size(), over);
        for (size_t i = 0; i < worst.size() && i < 8; ++i)
            std::fprintf(stderr, " %.1f ms @%llu", worst[i].first, (unsigned long long)worst[i].second);
        std::fprintf(stderr, "\n");
    }
} g_statsAtExit;

// FNV-1a style over 64-bit words in four independent lanes (four times the speed of one chain).
uint64_t content_hash(const std::vector<uint32_t>& px, int w, int h, int s) {
    constexpr uint64_t kPrime = 1099511628211ull;
    uint64_t lane[4] = {1469598103934665603ull ^ ((uint64_t)w << 40 | (uint64_t)h << 8 | (uint64_t)s),
                        0x9E3779B97F4A7C15ull, 0xC2B2AE3D27D4EB4Full, 0x165667B19E3779F9ull};
    const size_t words = px.size() / 2;
    size_t i = 0;
    for (; i + 4 <= words; i += 4)
        for (int k = 0; k < 4; ++k) {
            uint64_t word;
            std::memcpy(&word, &px[(i + k) * 2], 8);
            lane[k] = (lane[k] ^ word) * kPrime;
        }
    for (size_t j = i * 2; j < px.size(); ++j) lane[0] = (lane[0] ^ px[j]) * kPrime;
    return ((lane[0] * kPrime ^ lane[1]) * kPrime ^ lane[2]) * kPrime ^ lane[3];
}

void catmull_rom(float t, float out[4]) {
    const float t2 = t * t, t3 = t2 * t;
    out[0] = 0.5f * (-t3 + 2.0f * t2 - t);
    out[1] = 0.5f * (3.0f * t3 - 5.0f * t2 + 2.0f);
    out[2] = 0.5f * (-3.0f * t3 + 4.0f * t2 + t);
    out[3] = 0.5f * (t3 - t2);
}

// Per output column (or row) of an axis upscaled `s` times from `n` texels: the four source taps and their weights,
// and the first texel of the 2-texel block it lies in.
struct Taps {
    int index[4];
    float weight[4];
    int block0, block1;
};
std::vector<Taps> axis_taps(int n, int s) {
    std::vector<Taps> taps(size_t(n) * s);
    for (int o = 0; o < n * s; ++o) {
        const float u = (o + 0.5f) / s - 0.5f;
        const int i = (int)std::floor(u);
        Taps& t = taps[o];
        catmull_rom(u - i, t.weight);
        for (int k = 0; k < 4; ++k) t.index[k] = std::clamp(i - 1 + k, 0, n - 1);
        t.block0 = std::clamp(i, 0, n - 1);
        t.block1 = std::clamp(i + 1, 0, n - 1);
    }
    return taps;
}

// Runs body(first, last) over [0, n) rows, split across threads for large images.
thread_local bool t_serial = false;   // worker threads run their jobs on one thread each
template <typename Body>
void parallel_rows(int n, size_t work, Body body) {
    static const int kThreads = (int)std::clamp(std::thread::hardware_concurrency(), 1u, 8u);
    const int threads = t_serial || work < (1u << 16) ? 1 : std::min(kThreads, n);
    if (threads <= 1) {
        body(0, n);
        return;
    }
    std::vector<std::thread> pool;
    for (int t = 1; t < threads; ++t) pool.emplace_back(body, n * t / threads, n * (t + 1) / threads);
    body(0, n / threads);
    for (std::thread& t : pool) t.join();
}

// Four channels at once (SSE2, part of every x86-64 CPU).
// Buffers of __m128 (std::vector<__m128> would drop the type's alignment attribute: -Wignored-attributes).
struct V4 {
    __m128 m;
};
inline __m128 load_texel(uint32_t c) {
    return _mm_mul_ps(_mm_cvtepi32_ps(_mm_unpacklo_epi16(_mm_unpacklo_epi8(_mm_cvtsi32_si128((int)c), _mm_setzero_si128()),
                                                         _mm_setzero_si128())),
                      _mm_set1_ps(1.0f / 255.0f));
}
inline uint32_t store_texel(__m128 v) {   // 0..1 per channel to bytes, rounded to nearest
    const __m128i i = _mm_cvtps_epi32(_mm_mul_ps(v, _mm_set1_ps(255.0f)));
    return (uint32_t)_mm_cvtsi128_si32(_mm_packus_epi16(_mm_packs_epi32(i, i), _mm_setzero_si128()));
}
inline float lane3(__m128 v) { return _mm_cvtss_f32(_mm_shuffle_ps(v, v, _MM_SHUFFLE(3, 3, 3, 3))); }
inline __m128 weigh(const Taps& t, __m128 a, __m128 b, __m128 c, __m128 d) {
    return _mm_add_ps(_mm_add_ps(_mm_mul_ps(_mm_set1_ps(t.weight[0]), a), _mm_mul_ps(_mm_set1_ps(t.weight[1]), b)),
                      _mm_add_ps(_mm_mul_ps(_mm_set1_ps(t.weight[2]), c), _mm_mul_ps(_mm_set1_ps(t.weight[3]), d)));
}

void upscale(const std::vector<uint32_t>& src, int w, int h, int s, std::vector<uint32_t>& dst) {
    const int W = w * s, H = h * s;
    // Classify.
    bool cutout = true, anyClear = false;
    size_t equal = 0;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const uint32_t c = src[size_t(y) * w + x];
            const uint32_t a = c >> 24;
            if (a != 0 && a != 255) cutout = false;
            if (a == 0) anyClear = true;
            if (x + 1 < w && src[size_t(y) * w + x + 1] == c) ++equal;
            if (y + 1 < h && src[size_t(y + 1) * w + x] == c) ++equal;
        }
    cutout = cutout && anyClear;
    const size_t pairs = size_t(w - 1) * h + size_t(h - 1) * w;
    const bool flat = equal >= kFlatEqualShare * pairs;
    {
        std::lock_guard<std::mutex> hold(g_lock);
        g_stats.flat += flat;
        g_stats.cutout += cutout;
    }

    // Premultiplied source (alpha in lane 3).
    const __m128 alphaLane = _mm_castsi128_ps(_mm_set_epi32(-1, 0, 0, 0));
    const size_t texels = size_t(w) * h;
    std::vector<V4> pBuffer(texels);
    __m128* const p = &pBuffer[0].m;
    for (size_t i = 0; i < texels; ++i) {
        const __m128 c = load_texel(src[i]);
        const __m128 a = _mm_shuffle_ps(c, c, _MM_SHUFFLE(3, 3, 3, 3));
        p[i] = _mm_or_ps(_mm_and_ps(alphaLane, c), _mm_andnot_ps(alphaLane, _mm_mul_ps(c, a)));
    }
    const std::vector<Taps> tx = axis_taps(w, s), ty = axis_taps(h, s);

    // Horizontal pass: W x h.
    std::vector<V4> rowBuffer(size_t(W) * h);
    __m128* const row = &rowBuffer[0].m;
    parallel_rows(h, size_t(W) * h, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            const __m128* in = &p[size_t(y) * w];
            __m128* out = &row[size_t(y) * W];
            for (int X = 0; X < W; ++X) {
                const Taps& t = tx[X];
                out[X] = weigh(t, in[t.index[0]], in[t.index[1]], in[t.index[2]], in[t.index[3]]);
            }
        }
    });

    // Per source texel: the range of each channel over the 2 x 2 block it starts (clamped at the borders).
    std::vector<V4> loBuffer(texels), hiBuffer(texels);
    __m128* const lo = &loBuffer[0].m;
    __m128* const hi = &hiBuffer[0].m;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const int x1 = std::min(x + 1, w - 1), y1 = std::min(y + 1, h - 1);
            const __m128 a = p[size_t(y) * w + x], b = p[size_t(y) * w + x1];
            const __m128 c = p[size_t(y1) * w + x], d = p[size_t(y1) * w + x1];
            lo[size_t(y) * w + x] = _mm_min_ps(_mm_min_ps(a, b), _mm_min_ps(c, d));
            hi[size_t(y) * w + x] = _mm_max_ps(_mm_max_ps(a, b), _mm_max_ps(c, d));
        }

    // Vertical pass, clamp to the 2 x 2 block, edge rule, back to straight RGBA.
    const __m128 edge = _mm_set1_ps(kEdgeContrast);
    dst.resize(size_t(W) * H);
    parallel_rows(H, size_t(W) * H, [&](int Y0, int Y1) {
        for (int Y = Y0; Y < Y1; ++Y) {
            const Taps& t = ty[Y];
            const __m128* r0 = &row[size_t(t.index[0]) * W];
            const __m128* r1 = &row[size_t(t.index[1]) * W];
            const __m128* r2 = &row[size_t(t.index[2]) * W];
            const __m128* r3 = &row[size_t(t.index[3]) * W];
            const int ny = std::min(Y / s, h - 1);
            for (int X = 0; X < W; ++X) {
                const Taps& u = tx[X];
                const size_t cell = size_t(t.block0) * w + u.block0;
                const __m128 v = _mm_min_ps(_mm_max_ps(weigh(t, r0[X], r1[X], r2[X], r3[X]), lo[cell]), hi[cell]);
                uint32_t outPx;
                if (flat && _mm_movemask_ps(_mm_cmpgt_ps(_mm_sub_ps(hi[cell], lo[cell]), edge))) {
                    // An edge in flat-colour art: the source texel of the block closest to the interpolated colour.
                    const size_t b[4] = {cell, size_t(t.block0) * w + u.block1, size_t(t.block1) * w + u.block0,
                                         size_t(t.block1) * w + u.block1};
                    size_t best = b[0];
                    float bestD = 1e9f;
                    for (size_t c : b) {
                        __m128 d = _mm_sub_ps(p[c], v);
                        d = _mm_mul_ps(d, d);
                        d = _mm_add_ps(d, _mm_movehl_ps(d, d));
                        const float dist = _mm_cvtss_f32(_mm_add_ss(d, _mm_shuffle_ps(d, d, 1)));
                        if (dist < bestD) bestD = dist, best = c;
                    }
                    outPx = src[best];
                } else {
                    const float a = lane3(v);
                    const uint32_t alpha = cutout ? (a >= 0.5f ? 255u : 0u) : store_texel(_mm_set1_ps(a)) & 0xFF;
                    if (a * 255.0f < 0.5f) {   // no colour left: the colour of the texel it lies in
                        outPx = (src[size_t(ny) * w + std::min(X / s, w - 1)] & 0x00FFFFFFu) | alpha << 24;
                    } else {
                        outPx = (store_texel(_mm_mul_ps(v, _mm_set1_ps(1.0f / a))) & 0x00FFFFFFu) | alpha << 24;
                    }
                }
                dst[size_t(Y) * W + X] = outPx;
            }
        }
    });
}

}  // namespace

namespace {

int factor_for(int w, int h) {
    int s = g_texUpscale;
    while (s > 1 && std::max(w, h) * s > kMaxOutSide) --s;
    return std::min(w, h) < kMinSide ? 1 : s;
}

// Makes the upscaled texture of a cache entry (lock not held); returns the CPU time.
double make(Cached& entry) {
    const auto start = std::chrono::steady_clock::now();
    auto out = std::make_shared<std::vector<uint32_t>>();
    upscale(entry.source, entry.w, entry.h, entry.factor, *out);
    entry.result = std::move(out);
    entry.source = {};
    entry.w *= entry.factor;
    entry.h *= entry.factor;
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
}

void account(const Cached& entry, double ms, size_t texelsIn) {   // lock held
    g_stats.ms += ms;
    ++g_stats.upscaled;
    g_stats.texelsIn += texelsIn;
    g_stats.texelsOut += entry.result->size();
    g_cacheBytes += entry.result->size() * 4;
    if (g_cacheBytes <= kCacheBytes) return;
    for (auto it = g_cache.begin(); it != g_cache.end() && g_cacheBytes > kCacheBytes / 2;) {   // drop taken ones
        if (it->second.done && it->second.taken) {
            g_cacheBytes -= it->second.result->size() * 4;
            it = g_cache.erase(it);
        } else {
            ++it;
        }
    }
}

// Background workers, at a lower CPU priority than the game: they take queued textures one at a time.
struct Workers {
    std::vector<std::thread> threads;
    bool stop = false;
    Workers() {
        const int n = (int)std::clamp(std::thread::hardware_concurrency() / 4, 1u, 4u);
        for (int i = 0; i < n; ++i) threads.emplace_back([this] { run(); });
    }
    ~Workers() {
        {
            std::lock_guard<std::mutex> hold(g_lock);
            stop = true;
        }
        g_wake.notify_all();
        for (std::thread& t : threads) t.join();
    }
    void run() {
        t_serial = true;
        setpriority(PRIO_PROCESS, (id_t)gettid(), 10);
        std::unique_lock<std::mutex> hold(g_lock);
        for (;;) {
            g_wake.wait(hold, [this] { return stop || !g_queue.empty(); });
            if (stop) return;
            const uint64_t key = g_queue.front();
            g_queue.pop_front();
            Cached job = std::move(g_cache[key]);   // the entry stays (not done) while it is made
            hold.unlock();
            const size_t texelsIn = job.source.size();
            const double ms = make(job);
            hold.lock();
            job.done = true;
            Cached& entry = g_cache[key];
            entry = std::move(job);
            account(entry, ms, texelsIn);
        }
    }
};

bool synchronous() {
    static const bool sync = std::getenv("VS2_TEX_UPSCALE_SYNC") != nullptr;
    return sync;
}

UpscaledTexels take(Cached& entry, int& w, int& h) {   // lock held
    w = entry.w;
    h = entry.h;
    entry.taken = true;
    return entry.result;
}

}  // namespace

UpscaleStats& texture_upscale_stats() { return g_stats; }

UpscaledTexels texture_upscale(const std::vector<uint32_t>& px, int& w, int& h, uint64_t& pending) {
    pending = 0;
    if (g_texUpscale <= 1) return nullptr;
    const int s = factor_for(w, h);
    if (s <= 1 || px.size() != size_t(w) * h) {
        ++g_stats.skipped;
        return nullptr;
    }
    const auto start = std::chrono::steady_clock::now();
    const uint64_t key = content_hash(px, w, h, s) | 1;   // never 0
    UpscaledTexels made;
    {
        std::unique_lock<std::mutex> hold(g_lock);
        auto it = g_cache.find(key);
        if (it != g_cache.end() && it->second.done) {
            ++g_stats.cached;
            made = take(it->second, w, h);
        } else if (it != g_cache.end()) {
            pending = key;
        } else if (synchronous()) {
            hold.unlock();
            Cached entry{px, nullptr, w, h, s};
            const double ms = make(entry);
            hold.lock();
            entry.done = true;
            Cached& stored = g_cache[key];
            stored = std::move(entry);
            account(stored, ms, px.size());
            made = take(stored, w, h);
        } else {
            static Workers workers;
            g_cache[key] = Cached{px, nullptr, w, h, s};
            g_queue.push_back(key);
            g_wake.notify_one();
            pending = key;
        }
        g_msByFrame[g_frames] += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    }
    return made;
}

UpscaledTexels texture_upscale_ready(uint64_t key, int& w, int& h, bool& gone) {
    std::lock_guard<std::mutex> hold(g_lock);
    auto it = g_cache.find(key);
    gone = it == g_cache.end();
    if (gone || !it->second.done) return nullptr;
    return take(it->second, w, h);
}

}  // namespace vs2::render
