// Native AICA: sound-chip registers, timers, interrupts, 64-voice synthesis,
// driven by the native sound driver (sound_driver.cpp).
#include <array>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <ctime>
#include "simd.h"
#include <cstdlib>
#include <cmath>
#include <cstring>
#include "audio_queue.h"
#include "aica_dsp.h"
#include "dc.h"
#include "registers.h"
#include "sound_driver.h"

namespace vs2 {

// ---------------------------------------------------------------------------
// registers
static uint8_t g_regs[0x8000];
static inline uint16_t reg16(uint32_t o) {
    uint16_t v;
    std::memcpy(&v, g_regs + o, 2);
    return v;
}
static inline void set16(uint32_t o, uint16_t v) { std::memcpy(g_regs + o, &v, 2); }
static inline uint32_t chreg(int ch, uint32_t o) { return reg16(ch * 0x80 + o); }

static uint32_t SCIEB, SCIPD, MCIEB, MCIPD;
// VS2_AICA_TRACE=<file>: every write to the AICA registers, in order: sample number, who (A = the sound driver on the
// ARM7 (reference traces), N = the native sound driver, S = the SH-4), register offset, size, value. The reference a native sound driver is compared with.
static FILE* g_aicaTrace = nullptr;
static uint64_t g_traceSample = 0;
static void voices_sync();        // play the voices up to the sample that is due
static void voice_sync(int ch);   // ... one voice
static void dsp_sync();      // mix the samples that wait for the effects processor
static bool g_traceFromDriver = false;   // the write comes from the native sound driver
static bool g_armReleased = false;   // the SH-4 has released the sound CPU from reset
static uint32_t g_fiqLevel = 0;
static bool g_fiqLine = false;

static void update_irqs() {
    const uint32_t p = SCIEB & SCIPD;
    g_fiqLine = p != 0;
    g_fiqLevel = 0;
    if (p) {
        for (int i = 0; i < 11; ++i)
            if (p & (1u << i)) {
                const int b = i > 7 ? 7 : i;
                g_fiqLevel =
                    ((reg16(0x28A8) >> b) & 1) | (((reg16(0x28AC) >> b) & 1) << 1) | (((reg16(0x28B0) >> b) & 1) << 2);
                break;
            }
    }
    if (MCIEB & MCIPD)
        holly_raise_ext(1);
    else
        holly_clear_ext(1);
}

// The one by request (bit 5) is left out: only the SH-4 asks for it, the sound driver never does.
bool aica_interrupts() { return (MCIEB & ~0x20u) != 0; }

// ---------------------------------------------------------------------------
// voices
struct Voice {
    bool active = false;
    uint64_t posfp = 0;          // position in samples, 18 fractional bits
    uint32_t cur = 0;            // integer position last decoded
    int32_t adq = 0x7F, adp = 0; // ADPCM scale / predictor (the last decoded sample)
    int32_t adPrev = 0;          // the ADPCM sample before it
    int32_t adLoopStart = 0;     // the ADPCM sample at the loop start
    int32_t loopq = 0x7F, loopp = 0;
    bool loopSaved = false;
    int played = 0;              // of the samples that wait (g_waiting), the ones this voice is in
    int eg = 0x3FF;              // attenuation 0 (loud) .. 0x3FF (silent)
    int egState = 3;             // 0 attack, 1 decay1, 2 decay2, 3 release
    double egFrac = 0;
    bool lpFlag = false;
    float lfoPhase = 0;
    uint32_t noise = 1;
    // The channel's registers, decoded; rebuilt when one of them was written (g_regGen) since cfgGen.
    uint32_t cfgGen = 0xFFFFFFFFu;
    uint32_t r0 = 0, sa = 0, lsa = 0, lea = 0, lfo = 0, dl = 0;
    int fmt = 0, imxl = 0, mixIdx = 0, disdl = 0, dipan = 0, sendOff = 0, baseOff = 0, attOff = 0;
    uint64_t stepBase = 0;
    double perSample[4] = {0, 0, 0, 0};   // envelope step per sample in each envelope state
};
static Voice g_v[64];
static uint32_t g_regGen[64];      // bumped on every write to a channel's registers
static uint64_t g_activeMask = 0;  // bit ch set while g_v[ch].active

// Samples that are due but not in the output yet (see "The effects processor and the final mix").
struct WaitingSamples {
    int count = 0;
    alignas(16) int32_t l[dsp::kBlock];
    alignas(16) int32_t r[dsp::kBlock];
    int32_t sends[dsp::kBlock][16];
    alignas(16) float master[dsp::kBlock];
};
static WaitingSamples g_waiting;

static const int kAdpcmScale[8] = {0x0E6, 0x0E6, 0x0E6, 0x0E6, 0x133, 0x199, 0x200, 0x266};
static const double kAR[64] = {1e9,    1e9,    8100.0, 6900.0, 6000.0, 4800.0, 4000.0, 3400.0, 3000.0, 2400.0, 2000.0,
                               1700.0, 1500.0, 1200.0, 1000.0, 860.0,  760.0,  600.0,  500.0,  430.0,  380.0,  300.0,
                               250.0,  220.0,  190.0,  150.0,  130.0,  110.0,  95.0,   76.0,   63.0,   55.0,   47.0,
                               38.0,   31.0,   27.0,   24.0,   19.0,   15.0,   13.0,   12.0,   9.4,    7.9,    6.8,
                               6.0,    4.7,    3.8,    3.4,    3.0,    2.4,    2.0,    1.8,    1.6,    1.3,    1.1,
                               0.93,   0.85,   0.65,   0.53,   0.44,   0.40,   0.35,   0.0,    0.0};
static const double kDR[64] = {
    1e9,     1e9,     118200.0, 101300.0, 88600.0, 70900.0, 59100.0, 50700.0, 44300.0, 35500.0, 29600.0,
    25300.0, 22200.0, 17700.0,  14800.0,  12700.0, 11100.0, 8900.0,  7400.0,  6300.0,  5500.0,  4400.0,
    3700.0,  3200.0,  2800.0,   2200.0,   1800.0,  1600.0,  1400.0,  1100.0,  920.0,   790.0,   690.0,
    550.0,   460.0,   390.0,    340.0,    270.0,   230.0,   200.0,   170.0,   140.0,   110.0,   98.0,
    85.0,    68.0,    57.0,     49.0,     43.0,    34.0,    28.0,    25.0,    22.0,    18.0,    14.0,
    12.0,    11.0,    8.5,      7.1,      6.1,     5.4,     4.3,     3.6,     3.1};
// LFO frequencies (Hz) and depths
static const float kLfoHz[32] = {0.17f, 0.19f, 0.23f, 0.27f, 0.34f, 0.39f, 0.45f, 0.55f, 0.68f, 0.78f, 0.92f,
                                 1.10f, 1.39f, 1.60f, 1.87f, 2.27f, 2.87f, 3.31f, 3.92f, 4.79f, 6.07f, 7.13f,
                                 8.60f, 10.8f, 14.4f, 17.2f, 21.5f, 28.7f, 43.1f, 57.4f, 86.1f, 172.3f};
static const float kPlfoCents[8] = {0, 3.378f, 5.0646f, 6.7495f, 10.1143f, 20.2141f, 40.3816f, 80.6355f};
static const float kAlfoDb[8] = {0, 0.4f, 0.8f, 1.5f, 3.0f, 6.0f, 12.0f, 24.0f};
static float g_gain[0x2000];   // attenuation units (0.09375 dB) -> linear

static int eff_rate(int ch, int rate) {
    if (rate == 0) return 0;
    const int krs = (chreg(ch, 0x14) >> 10) & 0xF;
    int r = rate * 2;
    if (krs != 0xF) {
        const int oct = (int)(((chreg(ch, 0x18) >> 11) & 0xF) ^ 8) - 8;
        r += krs + oct * 2 + ((chreg(ch, 0x18) >> 9) & 1);
    }
    return r < 0 ? 0 : r > 63 ? 63 : r;
}

static void key_on(int ch) {
    Voice& v = g_v[ch];
    v.active = true;
    v.played = g_waiting.count;   // it starts with the next sample
    g_activeMask |= 1ull << ch;
    v.posfp = 0;
    v.cur = 0;
    v.adq = 0x7F;
    v.adp = v.adPrev = v.adLoopStart = 0;
    v.loopSaved = false;
    v.lpFlag = false;
    v.egState = 0;
    v.egFrac = 0;
    v.eg = 0x3FF;
    if (eff_rate(ch, chreg(ch, 0x10) & 0x1F) >= 62) {
        v.eg = 0;
        v.egState = 1;
    }
}
static void key_off(int ch) {
    if (!g_v[ch].active || g_v[ch].egState == 3) return;
    voice_sync(ch);
    g_v[ch].egState = 3;
}

uint64_t g_keyOns = 0, g_kyonex = 0;
static void kyonex() {
    ++g_kyonex;
    for (int ch = 0; ch < 64; ++ch) {
        const uint32_t r0 = chreg(ch, 0);
        if (r0 & 0x4000) {
            voice_sync(ch);   // it may have ended by now
            if (!g_v[ch].active || g_v[ch].egState == 3) {
                key_on(ch);
                ++g_keyOns;
            }
        } else
            key_off(ch);
    }
}

static int32_t fetch(Voice& v, uint32_t pos) {
    const uint32_t sa = v.sa;
    const int fmt = v.fmt;
    if (fmt == 0) {
        int16_t s;
        std::memcpy(&s, g_aram + ((sa + pos * 2) & 0x1FFFFE), 2);
        return s;
    }
    if (fmt == 1) return (int32_t)(int8_t)g_aram[(sa + pos) & 0x1FFFFF] << 8;
    // ADPCM: decode forward from the last decoded position
    while (v.cur <= pos) {
        const uint8_t byte = g_aram[(sa + (v.cur >> 1)) & 0x1FFFFF];
        const int nib = (v.cur & 1) ? byte >> 4 : byte & 15;
        const int d = nib & 7;
        v.adPrev = v.adp;
        int step = (d * 2 + 1) * v.adq / 8;
        v.adp += (nib & 8) ? -step : step;
        v.adp = v.adp < -32768 ? -32768 : v.adp > 32767 ? 32767 : v.adp;
        v.adq = v.adq * kAdpcmScale[d] / 256;
        v.adq = v.adq < 127 ? 127 : v.adq > 24576 ? 24576 : v.adq;
        const uint32_t lsa = v.lsa;
        if (v.cur == lsa) v.adLoopStart = v.adp;
        ++v.cur;
        if (v.cur == lsa && !v.loopSaved) {
            v.loopq = v.adq;
            v.loopp = v.adp;
            v.loopSaved = true;
        }
    }
    return v.adp;
}

// The sound at a position between two samples: a straight line from one to the next, as the chip does. Repeating the
// nearest sample instead adds a loud hiss, since most sounds are stored at much less than 44.1 kHz. `position` has 18
// fractional bits. After the last sample comes the loop start; a sound without a loop holds its last sample.
static int32_t sample_between(Voice& v, uint64_t position) {
    const uint32_t at = (uint32_t)(position >> 18);
    const int32_t fraction = (int32_t)(position >> 8) & 0x3FF;
    if (fraction == 0) return fetch(v, at);
    const bool adpcm = v.fmt >= 2, last = v.lea > 0 && at + 1 >= v.lea;
    int32_t here, next;
    if (last) {
        here = fetch(v, at);
        next = !(v.r0 & 0x200) ? here : adpcm ? v.adLoopStart : fetch(v, v.lsa);
    } else if (adpcm) {   // decoded in order: the next one first, which leaves this one in adPrev
        next = fetch(v, at + 1);
        here = v.adPrev;
    } else {
        here = fetch(v, at);
        next = fetch(v, at + 1);
    }
    return here + (((next - here) * fraction) >> 10);
}

static const std::array<double, 64> kPerAR = [] {
    std::array<double, 64> out{};
    for (int i = 0; i < 64; ++i) out[i] = kAR[i] <= 0 ? 1024.0 : 1024.0 / (kAR[i] * 44.1);
    return out;
}();
static const std::array<double, 64> kPerDR = [] {
    std::array<double, 64> out{};
    for (int i = 0; i < 64; ++i) out[i] = kDR[i] <= 0 ? 1024.0 : 1024.0 / (kDR[i] * 44.1);
    return out;
}();

static void voice_decode(int ch, Voice& v) {
    v.cfgGen = g_regGen[ch];
    v.r0 = chreg(ch, 0);
    v.fmt = (v.r0 >> 7) & 3;
    v.sa = ((v.r0 & 0x7F) << 16) | chreg(ch, 4);
    v.lsa = chreg(ch, 8);
    v.lea = chreg(ch, 0xC);
    const uint32_t rr = chreg(ch, 0x10), r14 = chreg(ch, 0x14);
    v.perSample[0] = kPerAR[eff_rate(ch, rr & 0x1F)];
    v.perSample[1] = kPerDR[eff_rate(ch, (rr >> 6) & 0x1F)];
    v.perSample[2] = kPerDR[eff_rate(ch, (rr >> 11) & 0x1F)];
    v.perSample[3] = kPerDR[eff_rate(ch, r14 & 0x1F)];
    v.dl = ((r14 >> 5) & 0x1F) << 5;
    const uint32_t pitch = chreg(ch, 0x18);
    const int oct = (int)(((pitch >> 11) & 0xF) ^ 8) - 8;
    v.stepBase = (uint64_t)(1024 + (pitch & 0x3FF)) << (oct + 8);
    v.lfo = chreg(ch, 0x1C);
    const uint32_t r24 = chreg(ch, 0x24), r28 = chreg(ch, 0x28), r20 = chreg(ch, 0x20);
    v.disdl = (r24 >> 8) & 0xF;
    v.dipan = r24 & 0x1F;
    v.baseOff = ((r28 >> 8) & 0xFF) * 4;
    v.imxl = (r20 >> 4) & 0xF;
    v.mixIdx = r20 & 0xF;
    v.sendOff = (15 - v.imxl) * 32;
    v.attOff = (15 - v.disdl) * 32;
}

// The wave of a low frequency oscillator, -1..1, by its shape.
static float lfo_wave(const Voice& v, uint32_t shape) {
    switch (shape) {
        case 0: return v.lfoPhase * 2.0f - 1.0f;
        case 1: return v.lfoPhase < 0.5f ? 1.0f : -1.0f;
        case 2: return v.lfoPhase < 0.5f ? v.lfoPhase * 4.0f - 1.0f : 3.0f - v.lfoPhase * 4.0f;
        default: return (float)((v.noise >> 16) & 0xFFFF) / 32768.0f - 1.0f;
    }
}

static void voice_end(int ch) {
    g_v[ch].active = false;
    g_activeMask &= ~(1ull << ch);
}

// Plays `count` samples of a voice into the sums outL, outR and, when it has an effect send, sends[..][mixIdx].
static void voice_run(int ch, int count, int32_t* outL, int32_t* outR, int32_t (*sends)[16]) {
    if (g_v[ch].cfgGen != g_regGen[ch]) voice_decode(ch, g_v[ch]);
    Voice& v = g_v[ch];
    const uint32_t lsa = v.lsa, lea = v.lea, lfo = v.lfo;
    const int fmt = v.fmt;
    const int panAtt = (v.dipan & 0xF) * 32;
    // Attenuation of each output before the envelope's and the oscillator's. DIPAN 0x01-0x0F leans left (right
    // attenuated), 0x11-0x1F leans right.
    const int sendOff = v.baseOff + v.sendOff;
    const int leftOff = v.baseOff + v.attOff + ((v.dipan & 0x10) ? panAtt : 0);
    const int rightOff = v.baseOff + v.attOff + ((v.dipan & 0x10) ? 0 : panAtt);
    const bool toSend = v.imxl != 0, toOutput = v.disdl != 0;
    const auto level = [](int32_t s, int attenuation) {
        return (int32_t)(s * g_gain[attenuation < 0x1FFF ? attenuation : 0x1FFF]);
    };
    for (int at = 0; at < count; ++at) {
        // envelope
        v.egFrac += v.perSample[v.egState];
        const int d = (int)v.egFrac;
        if (d != 0) {
            v.egFrac -= d;
            if (v.egState == 0) v.eg -= d;
            else v.eg += d;
        }
        if (v.egState == 0) {
            if (v.eg <= 0) {
                v.eg = 0;
                v.egState = 1;
            }
        } else {
            if (v.egState == 1 && v.eg >= (int)v.dl) v.egState = 2;
            if (v.eg >= 0x3FF) {
                v.eg = 0x3FF;
                if (v.egState == 3) return voice_end(ch);
            }
        }
        // sample + pitch
        const int32_t s = sample_between(v, v.posfp);
        uint64_t step = v.stepBase;
        int tremolo = 0;
        if (lfo & 0xE7) {
            if (lfo & 0x8000) v.lfoPhase = 0;
            v.lfoPhase += kLfoHz[(lfo >> 10) & 0x1F] / 44100.0f;
            if (v.lfoPhase >= 1.0f) {
                v.lfoPhase -= 1.0f;
                v.noise = v.noise * 1103515245u + 12345u;
            }
            const uint32_t plfos = (lfo >> 5) & 7, alfos = lfo & 7;
            if (plfos)
                step = (uint64_t)((double)step *
                                  std::pow(2.0, kPlfoCents[plfos] * lfo_wave(v, (lfo >> 8) & 3) / 1200.0));
            if (alfos) tremolo = (int)((lfo_wave(v, (lfo >> 3) & 3) + 1.0f) * 0.5f * kAlfoDb[alfos] / 0.09375f);
        }
        v.posfp += step;
        const uint32_t next = (uint32_t)(v.posfp >> 18);
        if (next >= lea && lea > 0) {
            v.lpFlag = true;
            if (!(v.r0 & 0x200)) {   // no loop
                v.eg = 0x3FF;
                return voice_end(ch);
            }
            const uint32_t looped = lsa + (next - lea) % (lea > lsa ? lea - lsa : 1);
            v.posfp = ((uint64_t)looped << 18) | (v.posfp & 0x3FFFF);
            if (fmt >= 2) {
                v.cur = lsa;
                if (v.loopSaved && fmt == 2) {
                    v.adq = v.loopq;
                    v.adp = v.loopp;
                }
            }
        }
        const int base = v.eg + tremolo;
        if (toSend) sends[at][v.mixIdx] += level(s, base + sendOff) << 4;   // effects processor input, 20 bits
        if (toOutput) {
            outL[at] += level(s, base + leftOff);
            outR[at] += level(s, base + rightOff);
        }
    }
}

// ---------------------------------------------------------------------------
// output queue (reader: the SDL audio callback in the frontend)
static AudioQueue g_output;
void audio_flush() { g_output.flush(); }
void audio_pull(int16_t* out, int frames) { g_output.pull(out, frames); }
uint64_t audio_stalls() { return g_output.stalls(); }
int audio_reserve_ms() { return (int)(g_output.reserve() / 44.1); }

// optional WAV capture for automated checks
static FILE* g_wav = nullptr;
static uint32_t g_wavFrames = 0;

static void push_samples(const int16_t* samples, int count) {   // left and right in turn
    if (g_wav) {
        std::fwrite(samples, 4, count, g_wav);
        g_wavFrames += count;
    }
    g_output.push(samples, count);
}

// ---------------------------------------------------------------------------
// The effects processor and the final mix.
//
// The sound driver runs at every sample, the voices behind it: the samples that are due without their voices wait until
// something would notice - its registers written, its state read, sound RAM written by the game (voice_sync;
// the driver's own writes go to its records, never to samples) - or there is a block of them, and then each voice plays
// them in one go. What is left - the effects processor over the voices' sends, its outputs' levels and pans, the master
// volume, the output - needs only that sample's sends and the registers and sound RAM the effects processor reads. So
// samples wait here until there is a block of them (aica_dsp.cpp is much faster at a block than at single samples), and
// every write to something it reads (dsp_sync, aica_aram_access) first mixes the ones that wait.
// The effect outputs with a nonzero level, with their left/right gains; rebuilt when 0x2000..0x20FF is written.
struct EffOut { int effect; float gL, gR; };
static EffOut g_effOut[16];
static int g_effCount = 0;
static bool g_effDirty = true;
static void eff_decode() {
    g_effCount = 0;
    for (int effect = 0; effect < 16; ++effect) {
        const uint32_t e = reg16(0x2000 + effect * 4);
        const int efsdl = (e >> 8) & 0xF, efpan = e & 0x1F;
        if (!efsdl) continue;
        const int att = (15 - efsdl) * 32, pa = (efpan & 0xF) * 32;
        const int aL = att + ((efpan & 0x10) ? pa : 0), aR = att + ((efpan & 0x10) ? 0 : pa);
        g_effOut[g_effCount++] = {effect, g_gain[aL], g_gain[aR]};
    }
    g_effDirty = false;
}

static void voice_sync(int ch) {
    WaitingSamples& w = g_waiting;
    const int from = g_v[ch].played, count = w.count - from;
    if (!g_v[ch].active || count == 0) return;
    g_v[ch].played = w.count;
    voice_run(ch, count, w.l + from, w.r + from, w.sends + from);
}
static void voices_sync() {
    for (uint64_t m = g_activeMask; m; m &= m - 1) voice_sync(__builtin_ctzll(m));
}

static void dsp_sync() {
    WaitingSamples& w = g_waiting;
    if (w.count == 0) return;
    voices_sync();
    alignas(32) static int32_t effects[16][dsp::kBlock];
    dsp::run_block(g_regs, g_aram, w.sends, w.count, effects);
    if (g_effDirty) eff_decode();
    for (int i = 0; i < g_effCount; ++i) {   // the effect outputs, each with its own level and pan
        const EffOut& e = g_effOut[i];
        const int32_t* const out = effects[e.effect];
        const __m128 left = _mm_set1_ps(e.gL), right = _mm_set1_ps(e.gR);
        for (int at = 0; at < w.count; at += 4) {   // (past the last sample there is room, and nobody looks)
            const __m128 value = _mm_cvtepi32_ps(_mm_load_si128((const __m128i*)&out[at]));
            __m128i* const l = (__m128i*)&w.l[at];
            __m128i* const r = (__m128i*)&w.r[at];
            _mm_store_si128(l, _mm_add_epi32(_mm_load_si128(l), _mm_cvttps_epi32(_mm_mul_ps(value, left))));
            _mm_store_si128(r, _mm_add_epi32(_mm_load_si128(r), _mm_cvttps_epi32(_mm_mul_ps(value, right))));
        }
    }
    alignas(16) int16_t mixed[2 * dsp::kBlock];
    for (int at = 0; at < w.count; at += 4) {
        const __m128 master = _mm_load_ps(&w.master[at]), half = _mm_set1_ps(0.5f);
        const auto scaled = [&](const int32_t* samples) {
            const __m128 value = _mm_cvtepi32_ps(_mm_load_si128((const __m128i*)&samples[at]));
            return _mm_cvttps_epi32(_mm_mul_ps(_mm_mul_ps(value, master), half));
        };
        const __m128i clipped = _mm_packs_epi32(scaled(w.l), scaled(w.r));   // four left, four right
        _mm_store_si128((__m128i*)&mixed[2 * at], _mm_unpacklo_epi16(clipped, _mm_srli_si128(clipped, 8)));
    }
    push_samples(mixed, w.count);
    w.count = 0;
    for (uint64_t m = g_activeMask; m; m &= m - 1) g_v[__builtin_ctzll(m)].played = 0;
}

// The part of sound RAM the DSP reads and writes: from RBP (the ring buffer register's pointer), as far as the
// microprogram's memory steps reach - the ring buffer's length, or 64K words for steps that address a table. Empty
// when no step touches memory. Recomputed when the ring buffer register or the microprogram changes (both wait for
// the DSP first). A sound RAM access by anything else that falls in it first mixes the samples that wait (the SH-4 loads
// the effect's memory through here).
// What the sound driver's inline sound RAM accessors (sound_driver_internal.h) test: an access outside this window
// goes straight to sound RAM; inside it, it takes aica_mem_* (which calls aica_aram_access).
uint32_t g_aramWinBase = 0, g_aramWinBytes = 0;

static void refresh_ring_window() {
    const uint32_t rbr = reg16(0x2804);
    const uint32_t ringWords = 8192u << ((rbr >> 13) & 3);
    bool ring = false, table = false;
    for (int step = 0; step < 128; ++step) {
        const uint16_t i2 = reg16(0x3400 + step * 16 + 8);
        if (i2 & 0x6000) (i2 & 0x8000 ? table : ring) = true;   // MWT or MRD, addressing a table or the ring
    }
    g_aramWinBase = (rbr & 0xFFFu) << 11;
    g_aramWinBytes = std::max(ring ? ringWords * 2 : 0u, table ? 0x20000u : 0u);
}

void aica_aram_access(uint32_t address) {
    if ((((address & 0x1FFFFF) - g_aramWinBase) & 0x1FFFFF) < g_aramWinBytes) dsp_sync();
}

void aica_aram_written(uint32_t address) {
    voices_sync();   // it may be a sample that is playing
    aica_aram_access(address);
}

// ---------------------------------------------------------------------------
// timers
static uint32_t g_timerDiv[3];

static void sample_tick() {
    for (int t = 0; t < 3; ++t) {
        const uint32_t off = 0x2890 + t * 4;
        uint16_t tv = reg16(off);
        const uint32_t pre = 1u << ((tv >> 8) & 7);
        if (++g_timerDiv[t] >= pre) {
            g_timerDiv[t] = 0;
            uint32_t cnt = (tv & 0xFF) + 1;
            if (cnt > 0xFF) {
                cnt = 0;
                SCIPD |= 0x40u << t;
                MCIPD |= 0x40u << t;
            }
            set16(off, (uint16_t)((tv & 0x700) | cnt));
        }
    }
    SCIPD |= 0x400;   // one-sample interval
    update_irqs();
}

// ---------------------------------------------------------------------------
// memory views
uint32_t aica_reg_read(uint32_t off, int size);
void aica_reg_write(uint32_t off, uint32_t v, int size);

uint32_t aica_mem_rd32(uint32_t a) {
    if (a < 0x800000) {
        aica_aram_access(a);
        uint32_t v;
        std::memcpy(&v, g_aram + (a & 0x1FFFFC), 4);
        return v;
    }
    return aica_reg_read(a & 0x7FFF, 4);
}
uint32_t aica_mem_rd16(uint32_t a) {
    if (a < 0x800000) {
        aica_aram_access(a);
        uint16_t v;
        std::memcpy(&v, g_aram + (a & 0x1FFFFE), 2);
        return v;
    }
    return aica_reg_read(a & 0x7FFF, 2);
}
uint32_t aica_mem_rd8(uint32_t a) {
    if (a < 0x800000) {
        aica_aram_access(a);
        return g_aram[a & 0x1FFFFF];
    }
    return aica_reg_read(a & 0x7FFF, 1);
}
void aica_mem_wr32(uint32_t a, uint32_t v) {
    if (a < 0x800000) {
        aica_aram_access(a);
        std::memcpy(g_aram + (a & 0x1FFFFC), &v, 4);
        return;
    }
    g_traceFromDriver = true;
    aica_reg_write(a & 0x7FFF, v, 4);
    g_traceFromDriver = false;
}
void aica_mem_wr16(uint32_t a, uint16_t v) {
    if (a < 0x800000) {
        aica_aram_access(a);
        std::memcpy(g_aram + (a & 0x1FFFFE), &v, 2);
        return;
    }
    g_traceFromDriver = true;
    aica_reg_write(a & 0x7FFF, v, 2);
    g_traceFromDriver = false;
}
void aica_mem_wr8(uint32_t a, uint8_t v) {
    if (a < 0x800000) {
        aica_aram_access(a);
        g_aram[a & 0x1FFFFF] = v;
        return;
    }
    g_traceFromDriver = true;
    aica_reg_write(a & 0x7FFF, v, 1);
    g_traceFromDriver = false;
}

// The sound driver's FIQ test: (SCIEB & SCIPD) != 0, what reading the two registers (0x80289C, 0x8028A0) gives.
bool aica_scu_pending() { return (SCIEB & SCIPD) != 0; }

uint32_t aica_reg_read(uint32_t off, int size) {
    uint32_t v;
    switch (off & ~3u) {
        case 0x2810: {
            const int s = (reg16(0x280C) >> 8) & 0x3F;
            voice_sync(s);
            Voice& vc = g_v[s];
            v = (vc.lpFlag ? 0x8000 : 0) | ((uint32_t)(vc.active ? vc.egState : 3) << 13) | (uint32_t)(vc.eg & 0x1FFF);
            vc.lpFlag = false;
            break;
        }
        case 0x2814:
            voice_sync((reg16(0x280C) >> 8) & 0x3F);
            v = (uint32_t)(g_v[(reg16(0x280C) >> 8) & 0x3F].posfp >> 18) & 0xFFFF;
            break;
        case 0x289C: v = SCIEB; break;
        case 0x28A0: v = SCIPD; break;
        case 0x28B4: v = MCIEB; break;
        case 0x28B8: v = MCIPD; break;
        case 0x2D00: v = g_fiqLevel; break;
        default: v = reg16(off & ~1u & 0x7FFE);
    }
    if (size == 1) return (off & 1) ? (v >> 8) & 0xFF : v & 0xFF;
    return v & (size == 2 ? 0xFFFF : 0xFFFFFFFF);
}

void aica_reg_write(uint32_t off, uint32_t v, int size) {
    if (g_aicaTrace)
        std::fprintf(g_aicaTrace, "%llu %c %04x %d %x\n", (unsigned long long)g_traceSample, g_traceFromDriver ? 'N' : 'S',
                     off & 0x7FFF, size, v);
    // assemble a 16-bit register value from byte writes
    const uint32_t ro = off & 0x7FFE;
    // The effects processor reads these as it mixes: the levels of its outputs, the ring buffer register, the
    // coefficients, address offsets and microprogram. A change takes effect after the samples before it.
    if ((ro >= 0x2000 && ro < 0x2100) || ro == 0x2804 || (ro >= 0x3000 && ro < 0x3C00)) dsp_sync();
    uint16_t old = reg16(ro), nv;
    if (size == 1)
        nv = (off & 1) ? (uint16_t)((old & 0x00FF) | ((v & 0xFF) << 8)) : (uint16_t)((old & 0xFF00) | (v & 0xFF));
    else
        nv = (uint16_t)v;
    if (ro < 0x2000) {                 // voice registers
        const bool first = (ro & 0x7F) == 0;   // with the bit that keys the voices on and off
        if (nv == old && !first) return;
        voice_sync(ro >> 7);
        ++g_regGen[ro >> 7];
        if (first) {
            set16(ro, nv & 0x7FFF);
            if (nv & 0x8000) kyonex();
        } else
            set16(ro, nv);
        return;
    }
    switch (ro) {
        case 0x289C:
            SCIEB = nv & 0x7FF;
            update_irqs();
            return;
        case 0x28A0:
            if (nv & 0x20) {
                SCIPD |= 0x20;
                update_irqs();
            }
            return;
        case 0x28A4:
            SCIPD &= ~(uint32_t)nv;
            update_irqs();
            return;
        case 0x28B4:
            MCIEB = nv & 0x7FF;
            update_irqs();
            return;
        case 0x28B8:
            if (nv & 0x20) {
                MCIPD |= 0x20;
                update_irqs();
            }
            return;
        case 0x28BC:
            MCIPD &= ~(uint32_t)nv;
            update_irqs();
            return;
        case 0x2890:
        case 0x2894:
        case 0x2898:
            set16(ro, nv & 0x7FF);
            g_timerDiv[(ro - 0x2890) / 4] = 0;
            return;
        case 0x2C00: {
            set16(ro, nv);
            const bool run = !(nv & 1);
            if (run && !g_armReleased) {
                g_armReleased = true;
                LOGI("[aica] sound CPU released from reset: native sound driver starts");
                snd::start();
            }
            if (!run) {
                g_armReleased = false;
                snd::stop();
            }
            return;
        }
        case 0x2D04: update_irqs(); return;   // INTClear
    }
    set16(ro, nv);
    if (ro >= 0x3000 && ro < 0x3C00) dsp::registers_changed();
    if (ro >= 0x2000 && ro < 0x2100) g_effDirty = true;   // effect output levels changed
    if (ro == 0x2804 || (ro >= 0x3400 && ro < 0x3C00)) refresh_ring_window();
    if (ro == 0x2804) dsp::registers_changed();
}

// The RTC counts emulated time from a base (Unix seconds at cycle 0, with a fraction): a fixed date in
// deterministic runs (VS2_FAST), VS2_RTC_BASE when given (input replays take the journal's), else the host clock
// at the first read. The game reads the clock every frame and its play depends on when the seconds turn, so
// counting emulated rather than host time is what makes a session reproducible from its input journal.
static double g_rtcBase = 0.0;
static bool g_rtcBaseSet = false;
double aica_rtc_base() {
    if (!g_rtcBaseSet) {
        g_rtcBaseSet = true;
        if (const char* b = getenv("VS2_RTC_BASE"))
            g_rtcBase = strtod(b, nullptr);
        else if (getenv("VS2_FAST"))
            g_rtcBase = 1700000000.0;
        else
            g_rtcBase = std::chrono::duration<double>(std::chrono::system_clock::now().time_since_epoch()).count() -
                        (double)g_cpu.cycles / kCpuHz;
    }
    return g_rtcBase;
}

// SH-4 view (0x00700000..)
uint32_t aica_read(uint32_t a, int size) {
    if (a >= reg::kAicaRtc && a < reg::kAicaRtcEnd) {   // RTC: seconds since 1950
        const uint64_t t = (uint64_t)std::floor(aica_rtc_base() + (double)g_cpu.cycles / kCpuHz) + 631152000ull;
        static const bool trace = getenv("VS2_RTC_TRACE") != nullptr;   // dev aid: when the game reads the clock
        if (trace) std::fprintf(stderr, "[rtc] frame %llu read %08x -> %llu\n", (unsigned long long)g_frames, a,
                                (unsigned long long)(t - 631152000ull));
        return (a & 4) ? (uint32_t)t & 0xFFFF : (uint32_t)(t >> 16) & 0xFFFF;
    }
    return aica_reg_read(a & 0x7FFF, size);
}
void aica_write(uint32_t a, uint32_t v, int size) {
    if (a >= reg::kAicaRtc) return;
    if (size == 4) {
        aica_reg_write(a & 0x7FFF, v & 0xFFFF, 2);
        return;
    }
    aica_reg_write(a & 0x7FFF, v, size);
}

// ---------------------------------------------------------------------------
// clocking: called from hw_advance with the SH-4 cycle counter
static uint64_t g_samplesDone = 0;
void aica_advance() {
    static bool init = false;
    static float masterGain[16];
    if (!init) {
        init = true;
        for (int i = 0; i < 16; ++i) masterGain[i] = (float)std::pow(2.0, -(15 - i) * 32 / 64.0);
        for (int i = 0; i < 0x2000; ++i) g_gain[i] = (float)std::pow(2.0, -i / 64.0);
        if (const char* w = getenv("VS2_WAV")) g_wav = std::fopen(w, "wb");
        if (const char* t = getenv("VS2_AICA_TRACE")) g_aicaTrace = std::fopen(t, "w");
    }
    const uint64_t target = g_cpu.cycles * 44100ull / kCpuHz;
    if (target <= g_samplesDone) return;
    uint64_t n = target - g_samplesDone;
    if (n > 4410) {
        g_samplesDone = target - 4410;
        n = 4410;
    }  // never batch more than 100 ms
    const float master = masterGain[reg16(0x2800) & 0xF];
    for (uint64_t i = 0; i < n; ++i) {
        ++g_traceSample;
        sample_tick();
        snd::step();
        WaitingSamples& w = g_waiting;
        const int at = w.count;
        w.l[at] = w.r[at] = 0;
        std::memset(w.sends[at], 0, sizeof w.sends[at]);
        w.master[at] = master;
        if (++w.count == dsp::kBlock) dsp_sync();
    }
    g_samplesDone = target;
    static uint64_t lastLog = 0;
    if (g_logLevel >= 1 && g_samplesDone - lastLog >= 44100 * 5) {
        lastLog = g_samplesDone;
        int act = 0;
        for (auto& v : g_v) act += v.active;
        uint32_t ringBusy = 0;
        for (uint32_t o = 0x400; o < 0x500; o += 4) {
            uint32_t w;
            std::memcpy(&w, g_aram + o, 4);
            ringBusy += w != 0;
        }
        std::fprintf(stderr,
                     "[aica] t=%llus kyonex=%llu keyons=%llu active=%d cmdq=%u scipd=%03x scieb=%03x\n",
                     (unsigned long long)(g_samplesDone / 44100), (unsigned long long)g_kyonex,
                     (unsigned long long)g_keyOns, act, ringBusy, SCIPD, SCIEB);
    }
}

void aica_shutdown() {
    dsp_sync();
    if (g_logLevel >= 1) {
        int mpro = 0, coef = 0, madrs = 0, efsdl = 0, isel = 0, filt = 0, lfo = 0;
        for (int i = 0; i < 128 * 8; i += 2) mpro += reg16(0x3400 + i) != 0;
        for (int i = 0; i < 128; ++i) coef += reg16(0x3000 + i * 4) != 0;
        for (int i = 0; i < 64; ++i) madrs += reg16(0x3200 + i * 4) != 0;
        for (int i = 0; i < 18; ++i) efsdl += (reg16(0x2000 + i * 4) >> 8) & 0xF;
        for (int c = 0; c < 64; ++c) {
            isel += (chreg(c, 0x20) >> 4) & 0xF;
            filt += !(chreg(c, 0x28) & 0x20);
            lfo += chreg(c, 0x1C) != 0;
        }
        std::fprintf(stderr,
                     "[aica] dsp: mpro=%d coef=%d madrs=%d efsdl_sum=%d imxl_sum=%d filter_on_voices=%d lfo_voices=%d "
                     "rbp=%04x\n",
                     mpro, coef, madrs, efsdl, isel, filt, lfo, reg16(0x2804));
    }
    if (g_aicaTrace) {
        std::fclose(g_aicaTrace);
        g_aicaTrace = nullptr;
    }
    if (g_wav) {
        // raw stereo s16 44100; header written by tools for inspection
        std::fclose(g_wav);
        g_wav = nullptr;
    }
}

}  // namespace vs2
