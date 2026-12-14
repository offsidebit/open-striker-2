// Native AICA: sound-chip registers, timers, interrupts, 64-voice synthesis,
// driven by the native sound driver (sound_driver.cpp).
#include <array>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <ctime>
#include <cstdlib>
#include <cmath>
#include <cstring>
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
static void dsp_sync();   // wait until the effects processor has mixed every sample handed to it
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

// ---------------------------------------------------------------------------
// voices
struct Voice {
    bool active = false;
    uint64_t posfp = 0;          // position in samples, 18 fractional bits
    uint32_t cur = 0;            // integer position last decoded
    int32_t sample = 0, prev = 0;
    int32_t adq = 0x7F, adp = 0; // ADPCM scale / predictor
    int32_t loopq = 0x7F, loopp = 0;
    bool loopSaved = false;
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
    g_activeMask |= 1ull << ch;
    v.posfp = 0;
    v.cur = 0;
    v.sample = v.prev = 0;
    v.adq = 0x7F;
    v.adp = 0;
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
    if (g_v[ch].active) g_v[ch].egState = 3;
}

uint64_t g_keyOns = 0, g_kyonex = 0;
static void kyonex() {
    ++g_kyonex;
    for (int ch = 0; ch < 64; ++ch) {
        const uint32_t r0 = chreg(ch, 0);
        if (r0 & 0x4000) {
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
        int step = (d * 2 + 1) * v.adq / 8;
        v.adp += (nib & 8) ? -step : step;
        v.adp = v.adp < -32768 ? -32768 : v.adp > 32767 ? 32767 : v.adp;
        v.adq = v.adq * kAdpcmScale[d] / 256;
        v.adq = v.adq < 127 ? 127 : v.adq > 24576 ? 24576 : v.adq;
        ++v.cur;
        const uint32_t lsa = v.lsa;
        if (v.cur == lsa && !v.loopSaved) {
            v.loopq = v.adq;
            v.loopp = v.adp;
            v.loopSaved = true;
        }
    }
    return v.adp;
}

extern int32_t g_mixsFwd[16];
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

static void voice_step(int ch, int32_t& outL, int32_t& outR) {
    Voice& v = g_v[ch];
    if (v.cfgGen != g_regGen[ch]) voice_decode(ch, v);
    const uint32_t r0 = v.r0;
    const int fmt = v.fmt;
    const uint32_t lsa = v.lsa, lea = v.lea;
    // envelope
    v.egFrac += v.perSample[v.egState];
    const int d = (int)v.egFrac;
    v.egFrac -= d;
    if (v.egState == 0) {
        v.eg -= d;
        if (v.eg <= 0) {
            v.eg = 0;
            v.egState = 1;
        }
    } else {
        v.eg += d;
        if (v.egState == 1 && v.eg >= (int)v.dl) v.egState = 2;
        if (v.eg >= 0x3FF) {
            v.eg = 0x3FF;
            if (v.egState == 3) {
                v.active = false;
                g_activeMask &= ~(1ull << ch);
                return;
            }
        }
    }
    // sample + pitch
    const uint32_t pos = (uint32_t)(v.posfp >> 18);
    int32_t s = fetch(v, pos);
    uint64_t step = v.stepBase;
    // LFO
    const uint32_t lfo = v.lfo;
    float lfoBi = 0, lfoUni = 0;
    if (lfo & 0xE7) {
        if (lfo & 0x8000) v.lfoPhase = 0;
        v.lfoPhase += kLfoHz[(lfo >> 10) & 0x1F] / 44100.0f;
        if (v.lfoPhase >= 1.0f) {
            v.lfoPhase -= 1.0f;
            v.noise = v.noise * 1103515245u + 12345u;
        }
        auto wave = [&](int ws) -> float {   // bipolar -1..1
            switch (ws) {
                case 0: return v.lfoPhase * 2.0f - 1.0f;
                case 1: return v.lfoPhase < 0.5f ? 1.0f : -1.0f;
                case 2: return v.lfoPhase < 0.5f ? v.lfoPhase * 4.0f - 1.0f : 3.0f - v.lfoPhase * 4.0f;
                default: return (float)((v.noise >> 16) & 0xFFFF) / 32768.0f - 1.0f;
            }
        };
        const int plfos = (lfo >> 5) & 7, alfos = lfo & 7;
        if (plfos) step = (uint64_t)((double)step * std::pow(2.0, kPlfoCents[plfos] * wave((lfo >> 8) & 3) / 1200.0));
        if (alfos) lfoUni = (wave((lfo >> 3) & 3) + 1.0f) * 0.5f * kAlfoDb[alfos] / 0.09375f;
        (void)lfoBi;
    }
    v.posfp += step;
    uint32_t np = (uint32_t)(v.posfp >> 18);
    if (np >= lea && lea > 0) {
        v.lpFlag = true;
        if (r0 & 0x200) {   // loop
            np = lsa + (np - lea) % (lea > lsa ? lea - lsa : 1);
            v.posfp = ((uint64_t)np << 18) | (v.posfp & 0x3FFFF);
            if (fmt >= 2) {
                v.cur = lsa;
                if (v.loopSaved && fmt == 2) {
                    v.adq = v.loopq;
                    v.adp = v.loopp;
                }
            }
        } else {
            v.active = false;
            g_activeMask &= ~(1ull << ch);
            v.eg = 0x3FF;
            return;
        }
    }
    // levels
    const int disdl = v.disdl, dipan = v.dipan;
    const int base = v.eg + v.baseOff + (int)lfoUni;
    // effect send (DSP MIXS input, 20-bit)
    if (v.imxl) {
        const int ea = base + v.sendOff;
        g_mixsFwd[v.mixIdx] += (int32_t)(s * g_gain[ea < 0x1FFF ? ea : 0x1FFF]) << 4;
    }
    if (disdl == 0) return;
    const int att = base + v.attOff;
    const int panAtt = (dipan & 0xF) * 32;
    // DIPAN 0x01-0x0F leans left (right attenuated), 0x11-0x1F leans right.
    const int attL = att + ((dipan & 0x10) ? panAtt : 0);
    const int attR = att + ((dipan & 0x10) ? 0 : panAtt);
    outL += (int32_t)(s * g_gain[attL < 0x1FFF ? attL : 0x1FFF]);
    outR += (int32_t)(s * g_gain[attR < 0x1FFF ? attR : 0x1FFF]);
}

// ---------------------------------------------------------------------------
// DSP (effects processor): 128-step microprogram, run once per sample.
int32_t g_mixsFwd[16];   // the voices' effect sends of the sample being mixed (main thread)
static int32_t g_dspIn[16];   // the DSP's copy of them (the DSP may run on its own thread)
static int32_t* const g_mixs = g_dspIn;
static int32_t g_efreg[16], g_temp[129], g_in[64];   // g_temp[128] is a sink for steps that do not write
static uint32_t g_dec = 0;

static uint16_t dsp_pack(int32_t val) {
    const int sign = (val >> 23) & 1;
    uint32_t temp = (uint32_t)(val ^ (val << 1)) & 0xFFFFFF;
    // leading zeros of the 24-bit value, capped at 12 (normalization shift)
    const int exponent = temp ? std::min(12, __builtin_clz(temp) - 8) : 12;
    if (exponent < 12)
        val = (val << exponent) & 0x3FFFFF;
    else
        val <<= 11;
    val >>= 11;
    val &= 0x7FF;
    val |= sign << 15;
    val |= exponent << 11;
    return (uint16_t)val;
}
static int32_t dsp_unpack(uint16_t val) {
    const int sign = (val >> 15) & 1;
    int exponent = (val >> 11) & 0xF;
    const int mantissa = val & 0x7FF;
    int32_t uval = mantissa << 11;
    if (exponent > 11) {
        exponent = 11;
        uval |= sign << 22;
    } else
        uval |= (sign ^ 1) << 22;
    uval |= sign << 23;
    uval = (uval << 8) >> 8;
    return uval >> exponent;
}
static inline int32_t sx24(int32_t v) { return (v << 8) >> 8; }

// The DSP microprogram (128 steps at 0x3400) is rewritten only when the sound
// driver loads an effect; decode it once and keep the list of non-empty steps.
struct DspOp {
    uint8_t step, TRA, TWT, TWA, XSEL, YSEL, IRA, IWT, IWA, TABLE, MWT, MRD, EWT, EWA;
    uint8_t ADRL, FRCL, SHIFT, YRL, NEGB, ZERO, BSEL, NOFL, MASA, ADREB, NXADR;
    uint16_t kind;     // YSEL | SHIFT << 2 | needs-SHIFTED << 4 | FRCL << 5 | (MRD | MWT) << 6 | IWT << 7
    int32_t mIwHit, mBsel, mNotZero, mNeg, mX, mYRL, mEwt;   // all-ones/zero selects
    int32_t coef;      // YSEL==1: (int16)COEF >> 3, cached (the coefficient registers wait for the DSP when written)
    uint32_t madr;     // MRD/MWT: MADRS register of MASA, cached
};
static DspOp g_dspOps[128];
static int g_dspCount = 0;
static bool g_dspDirty = true;

static void dsp_decode() {
    g_dspCount = 0;
    for (int step = 0; step < 128; ++step) {
        const uint32_t base = 0x3400 + step * 16;
        const uint16_t i0 = reg16(base), i1 = reg16(base + 4), i2 = reg16(base + 8), i3 = reg16(base + 12);
        if (!(i0 | i1 | i2 | i3)) continue;
        DspOp& o = g_dspOps[g_dspCount++];
        o.step = (uint8_t)step;
        o.TRA = (i0 >> 9) & 0x7F;
        o.TWT = (i0 >> 8) & 1;
        o.TWA = (i0 >> 1) & 0x7F;
        o.XSEL = (i1 >> 15) & 1;
        o.YSEL = (i1 >> 13) & 3;
        o.IRA = (i1 >> 7) & 0x3F;
        o.IWT = (i1 >> 6) & 1;
        o.IWA = (i1 >> 1) & 0x1F;
        o.TABLE = (i2 >> 15) & 1;
        o.MWT = (i2 >> 14) & 1;
        o.MRD = (i2 >> 13) & 1;
        o.EWT = (i2 >> 12) & 1;
        o.EWA = (i2 >> 8) & 0xF;
        o.ADRL = (i2 >> 7) & 1;
        o.FRCL = (i2 >> 6) & 1;
        o.SHIFT = (i2 >> 4) & 3;
        o.YRL = (i2 >> 3) & 1;
        o.NEGB = (i2 >> 2) & 1;
        o.ZERO = (i2 >> 1) & 1;
        o.BSEL = i2 & 1;
        o.NOFL = (i3 >> 15) & 1;
        o.MASA = (i3 >> 9) & 0x1F;
        o.ADREB = (i3 >> 8) & 1;
        o.NXADR = (i3 >> 7) & 1;
        const int needS = o.TWT | o.EWT | o.MWT | o.ADRL | o.FRCL;   // SHIFTED is dead otherwise
        o.kind = (uint16_t)(o.YSEL | o.SHIFT << 2 | needS << 4 | o.FRCL << 5 | (o.MRD | o.MWT) << 6 | o.IWT << 7);
        o.mIwHit = -(int32_t)(o.IWT && o.IRA == o.IWA);
        o.mBsel = -(int32_t)o.BSEL;
        o.mNotZero = -(int32_t)!o.ZERO;
        o.mNeg = -(int32_t)o.NEGB;
        o.mX = -(int32_t)o.XSEL;
        o.mYRL = -(int32_t)o.YRL;
        o.mEwt = -(int32_t)o.EWT;
        o.coef = (int16_t)reg16(0x3000 + step * 4) >> 3;
        o.madr = reg16(0x3200 + o.MASA * 4);
    }
    g_dspDirty = false;
}

struct DspSt {
    int32_t ACC, MEMVAL, FRC_REG, Y_REG;
    uint32_t ADRS_REG;
};

// One step of the microprogram. The selects that decide the dependency chain (Y source, shift mode, whether FRC_REG
// is loaded, whether sound RAM is touched) are template parameters, so each step runs a straight line of code; the
// rest are all-ones/zero masks decoded in advance.
template <int YS, int SH, int NS, int FR, int MEM, int IW>
static inline __attribute__((always_inline)) void dsp_op(const DspOp& o, DspSt& s, uint32_t dec, uint32_t RBL,
                                                          uint32_t RBP) {
    const int32_t T = sx24(g_temp[(o.TRA + dec) & 0x7F]);
    int32_t INPUTS = sx24(g_in[o.IRA]);
    if (IW) {
        g_in[o.IWA] = s.MEMVAL;
        INPUTS = (s.MEMVAL & o.mIwHit) | (INPUTS & ~o.mIwHit);
    }
    int32_t B = (s.ACC & o.mBsel) | (T & ~o.mBsel);
    B = (int32_t)((((uint32_t)B & (uint32_t)o.mNotZero) ^ (uint32_t)o.mNeg) - (uint32_t)o.mNeg);
    const int32_t X = (INPUTS & o.mX) | (T & ~o.mX);
    int32_t Y;
    if (YS == 0) Y = s.FRC_REG;
    else if (YS == 1) Y = o.coef;
    else if (YS == 2) Y = (s.Y_REG >> 11) & 0x1FFF;
    else Y = (s.Y_REG >> 4) & 0x0FFF;
    s.Y_REG = (INPUTS & o.mYRL) | (s.Y_REG & ~o.mYRL);
    int32_t SHIFTED = 0;
    if (NS) {
        if (SH == 0) SHIFTED = std::max<int32_t>(std::min<int32_t>(s.ACC, 0x7FFFFF), -0x800000);
        else if (SH == 1) SHIFTED = std::max<int32_t>(std::min<int32_t>(s.ACC * 2, 0x7FFFFF), -0x800000);
        else if (SH == 2) SHIFTED = sx24(s.ACC * 2);
        else SHIFTED = sx24(s.ACC);
    }
    Y = (Y << 19) >> 19;
    s.ACC = (int32_t)(((int64_t)X * (int64_t)Y) >> 12) + B;
    if (NS) g_temp[o.TWT ? ((o.TWA + dec) & 0x7F) : 128] = SHIFTED;
    if (FR) s.FRC_REG = SH == 3 ? (SHIFTED & 0xFFF) : ((SHIFTED >> 11) & 0x1FFF);
    if (MEM) {
        uint32_t ADDR = o.madr;
        if (!o.TABLE) ADDR += dec;
        if (o.ADREB) ADDR += s.ADRS_REG & 0xFFF;
        if (o.NXADR) ADDR++;
        ADDR &= o.TABLE ? 0xFFFFu : RBL - 1;
        ADDR += RBP << 10;
        uint8_t* m = g_aram + ((ADDR * 2) & 0x1FFFFE);
        if (o.MRD) {
            uint16_t w;
            std::memcpy(&w, m, 2);
            s.MEMVAL = o.NOFL ? (int32_t)(int16_t)w << 8 : dsp_unpack(w);
        }
        if (o.MWT) {
            uint16_t w = o.NOFL ? (uint16_t)(SHIFTED >> 8) : dsp_pack(SHIFTED);
            std::memcpy(m, &w, 2);
        }
    }
    if (NS) {
        const uint32_t adrv = SH == 3 ? (uint32_t)(SHIFTED >> 12) & 0xFFF : (uint32_t)(INPUTS >> 16);
        s.ADRS_REG = o.ADRL ? adrv : s.ADRS_REG;
        g_efreg[o.EWA] += (SHIFTED >> 8) & o.mEwt;
    }
}

#define DSP_K(K) case K: dsp_op<(K) & 3, ((K) >> 2) & 3, ((K) >> 4) & 1, ((K) >> 5) & 1, ((K) >> 6) & 1, ((K) >> 7) & 1>(o, s, dec, RBL, RBP); break;
#define DSP_K4(K) DSP_K(K) DSP_K(K + 1) DSP_K(K + 2) DSP_K(K + 3)
#define DSP_K16(K) DSP_K4(K) DSP_K4(K + 4) DSP_K4(K + 8) DSP_K4(K + 12)
#define DSP_K64(K) DSP_K16(K) DSP_K16(K + 16) DSP_K16(K + 32) DSP_K16(K + 48)

static void dsp_step() {
    if (g_dspDirty) dsp_decode();
    std::memset(g_efreg, 0, sizeof g_efreg);
    // g_in: 0..31 the MEMS registers (persist), 32..47 the voices' effect sends << 4, 48..63 zero
    for (int i = 0; i < 16; ++i) g_in[32 + i] = g_mixs[i] << 4;
    DspSt s{};
    const uint32_t rbr = reg16(0x2804);
    const uint32_t RBL = 8192u << ((rbr >> 13) & 3), RBP = rbr & 0xFFF;
    const uint32_t dec = g_dec;
    for (int k = 0; k < g_dspCount; ++k) {
        const DspOp& o = g_dspOps[k];
        switch (o.kind) {
            DSP_K64(0) DSP_K64(64) DSP_K64(128) DSP_K64(192)
        }
    }
    --g_dec;
}

// ---------------------------------------------------------------------------
// output ring (consumer: SDL audio callback in the frontend)
constexpr uint32_t kRing = 1u << 15;
static int16_t g_ring[kRing * 2];
static std::atomic<uint32_t> g_wr{0}, g_rd{0};
bool g_audioDrop = false;   // unthrottled mode: don't block / queue

uint64_t g_audioUnderruns = 0;
// Output side of the ring (SDL audio thread). The game produces exactly 44 100
// samples per emulated second, but the frame rate now follows the display and
// the sound card has its own clock. Dynamic rate control keeps the queue near
// its target by consuming up to 0.5% faster or slower (linear interpolation),
// a pitch change far below what can be heard.
static constexpr double kAudioTarget = 2048.0;   // samples queued (~46 ms)
static double g_rdFrac = 0.0;
static std::atomic<bool> g_flushReq{false};
void audio_flush() { g_flushReq.store(true); }   // drop everything queued (done by the audio thread)
void audio_pull(int16_t* out, int frames) {
    if (g_flushReq.exchange(false)) g_rd.store(g_wr.load(std::memory_order_acquire), std::memory_order_release);
    uint32_t rd = g_rd.load(std::memory_order_relaxed);
    const uint32_t wr = g_wr.load(std::memory_order_acquire);
    const double fill = (double)(wr - rd);
    double step = 1.0 + 0.005 * std::max(-1.0, std::min(1.0, (fill - kAudioTarget) / kAudioTarget));
    for (int i = 0; i < frames; ++i) {
        if (wr - rd < 2) {
            out[i * 2] = out[i * 2 + 1] = 0;
            ++g_audioUnderruns;
            continue;
        }
        const int16_t* a = &g_ring[(rd & (kRing - 1)) * 2];
        const int16_t* b = &g_ring[((rd + 1) & (kRing - 1)) * 2];
        const double f = g_rdFrac;
        out[i * 2] = (int16_t)std::lround(a[0] + (b[0] - a[0]) * f);
        out[i * 2 + 1] = (int16_t)std::lround(a[1] + (b[1] - a[1]) * f);
        g_rdFrac += step;
        const int adv = (int)g_rdFrac;
        g_rdFrac -= adv;
        rd += adv;
    }
    g_rd.store(rd, std::memory_order_release);
}

// optional WAV capture for automated checks
static FILE* g_wav = nullptr;
static uint32_t g_wavFrames = 0;

static void push_sample(int32_t l, int32_t r) {
    l = l < -32768 ? -32768 : l > 32767 ? 32767 : l;
    r = r < -32768 ? -32768 : r > 32767 ? 32767 : r;
    if (g_wav) {
        int16_t s[2] = {(int16_t)l, (int16_t)r};
        std::fwrite(s, 2, 2, g_wav);
        ++g_wavFrames;
    }
    const uint32_t wr = g_wr.load(std::memory_order_relaxed);
    if (wr - g_rd.load(std::memory_order_acquire) >= kRing) return;   // full: drop
    g_ring[(wr & (kRing - 1)) * 2] = (int16_t)l;
    g_ring[(wr & (kRing - 1)) * 2 + 1] = (int16_t)r;
    g_wr.store(wr + 1, std::memory_order_release);
}

// ---------------------------------------------------------------------------
// The effects processor and the final mix, per sample, on a thread of their own.
//
// A sample's voices are mixed on the emulation thread (their envelope and position state is what the sound driver
// reads); what is left - the DSP microprogram over the voices' effect sends, its outputs' levels and pans, the master
// volume, the output - needs only that sample's sends and the registers the DSP reads. Samples are handed over in
// order, and every write to something the thread reads (dsp_sync, aica_aram_access) waits until the samples queued so
// far are done, so the audio is exactly what a single thread would produce.
struct DspJob {
    int32_t l, r;
    int32_t sends[16];
    float master;
};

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

static void mix_sample(const DspJob& job) {
    std::memcpy(g_dspIn, job.sends, sizeof g_dspIn);
    dsp_step();
    int32_t l = job.l, r = job.r;
    if (g_effDirty) eff_decode();
    for (int i = 0; i < g_effCount; ++i) {   // the DSP's effect outputs, each with its own level and pan
        const EffOut& e = g_effOut[i];
        const int32_t v = g_efreg[e.effect];
        if (!v) continue;
        l += (int32_t)(v * e.gL);
        r += (int32_t)(v * e.gR);
    }
    push_sample((int32_t)(l * job.master * 0.5f), (int32_t)(r * job.master * 0.5f));
}

namespace {

constexpr uint32_t kJobs = 1u << 13;

class DspThread {
public:
    // Hands over a sample (the queue is single-producer, single-consumer).
    void submit(const DspJob& job) {
        const uint64_t wr = produced_.load(std::memory_order_relaxed);
        while (wr - consumed_.load(std::memory_order_acquire) >= kJobs) {   // full: let the thread catch up
            wake();
            std::this_thread::yield();
        }
        jobs_[wr & (kJobs - 1)] = job;
        produced_.store(wr + 1, std::memory_order_release);
    }
    // Lets the thread start on what has been submitted.
    void wake() {
        std::atomic_thread_fence(std::memory_order_seq_cst);   // pairs with the fence in run(): no lost wake-up
        if (!sleeping_.load(std::memory_order_relaxed)) return;   // it is working: it sees the new jobs itself
        std::lock_guard<std::mutex> lock(mutex_);
        work_.notify_one();
    }
    // Wakes it only once a batch has queued up: one wake-up per batch instead of one per hardware step.
    void wake_if_backlog(uint64_t jobs) {
        if (produced_.load(std::memory_order_relaxed) - consumed_.load(std::memory_order_acquire) >= jobs) wake();
    }
    bool idle() const { return consumed_.load(std::memory_order_acquire) == produced_.load(std::memory_order_acquire); }
    void drain() {
        if (idle()) return;
        wake();
        std::unique_lock<std::mutex> lock(mutex_);
        done_.wait(lock, [this] { return idle(); });
    }
    void start() {
        thread_ = std::thread([this] { run(); });
    }
    void stop() {
        if (!thread_.joinable()) return;
        drain();
        {
            std::lock_guard<std::mutex> lock(mutex_);
            stop_ = true;
            work_.notify_one();
        }
        thread_.join();
    }
    bool running() const { return thread_.joinable(); }

private:
    void run() {
        for (;;) {
            {
                std::unique_lock<std::mutex> lock(mutex_);
                sleeping_.store(true, std::memory_order_relaxed);
                std::atomic_thread_fence(std::memory_order_seq_cst);
                work_.wait(lock, [this] { return stop_ || !idle(); });
                sleeping_.store(false, std::memory_order_relaxed);
                if (stop_ && idle()) return;
            }
            uint64_t done = consumed_.load(std::memory_order_relaxed);
            while (done < produced_.load(std::memory_order_acquire)) {
                mix_sample(jobs_[done & (kJobs - 1)]);
                consumed_.store(++done, std::memory_order_release);
            }
            std::lock_guard<std::mutex> lock(mutex_);
            done_.notify_all();
        }
    }

    std::thread thread_;
    std::mutex mutex_;
    std::condition_variable work_, done_;
    bool stop_ = false;
    std::atomic<uint64_t> produced_{0}, consumed_{0};
    std::atomic<bool> sleeping_{false};
    DspJob jobs_[kJobs];
};

DspThread g_dspThread;
bool g_dspThreaded = false;

}  // namespace

static void dsp_sync() {
    if (g_dspThreaded) g_dspThread.drain();
}

// The part of sound RAM the DSP reads and writes: from RBP (the ring buffer register's pointer), as far as the
// microprogram's memory steps reach - the ring buffer's length, or 64K words for steps that address a table. Empty
// when no step touches memory. Recomputed when the ring buffer register or the microprogram changes (both wait for
// the DSP first). Sound RAM accesses by anything else that fall in it wait for the samples queued (the SH-4 loads
// the effect's memory through here; the sound driver's own accesses elsewhere do not wait).
static uint32_t g_ringBase = 0, g_ringBytes = 0;
// What the sound driver's inline sound RAM accessors (sound_driver_internal.h) test: an access outside this window
// goes straight to sound RAM; inside it, it takes aica_mem_* (which waits for the DSP). The window is empty while the
// DSP is not on its own thread.
uint32_t g_aramWinBase = 0, g_aramWinBytes = 0;
static void aram_window_update() {
    g_aramWinBase = g_ringBase;
    g_aramWinBytes = g_dspThreaded ? g_ringBytes : 0;
}

static void refresh_ring_window() {
    const uint32_t rbr = reg16(0x2804);
    const uint32_t ringWords = 8192u << ((rbr >> 13) & 3);
    bool ring = false, table = false;
    for (int step = 0; step < 128; ++step) {
        const uint16_t i2 = reg16(0x3400 + step * 16 + 8);
        if (i2 & 0x6000) (i2 & 0x8000 ? table : ring) = true;   // MWT or MRD, addressing a table or the ring
    }
    g_ringBase = (rbr & 0xFFFu) << 11;
    g_ringBytes = std::max(ring ? ringWords * 2 : 0u, table ? 0x20000u : 0u);
    aram_window_update();
}

void aica_aram_access(uint32_t address) {
    if (g_ringBytes == 0 || !g_dspThreaded) return;
    if ((((address & 0x1FFFFF) - g_ringBase) & 0x1FFFFF) < g_ringBytes) g_dspThread.drain();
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
            Voice& vc = g_v[s];
            v = (vc.lpFlag ? 0x8000 : 0) | ((uint32_t)(vc.active ? vc.egState : 3) << 13) | (uint32_t)(vc.eg & 0x1FFF);
            vc.lpFlag = false;
            break;
        }
        case 0x2814: v = (uint32_t)(g_v[(reg16(0x280C) >> 8) & 0x3F].posfp >> 18) & 0xFFFF; break;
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
    // coefficients, address offsets and microprogram. A change takes effect after the samples already queued.
    if ((ro >= 0x2000 && ro < 0x2100) || ro == 0x2804 || (ro >= 0x3000 && ro < 0x3C00)) dsp_sync();
    uint16_t old = reg16(ro), nv;
    if (size == 1)
        nv = (off & 1) ? (uint16_t)((old & 0x00FF) | ((v & 0xFF) << 8)) : (uint16_t)((old & 0xFF00) | (v & 0xFF));
    else
        nv = (uint16_t)v;
    if (ro < 0x2000) {                 // voice registers
        ++g_regGen[ro >> 7];
        if ((ro & 0x7F) == 0) {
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
    if (ro >= 0x3000 && ro < 0x3C00) g_dspDirty = true;   // DSP microprogram, coefficients or address offsets changed
    if (ro >= 0x2000 && ro < 0x2100) g_effDirty = true;   // effect output levels changed
    if (ro == 0x2804 || (ro >= 0x3400 && ro < 0x3C00)) refresh_ring_window();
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
    if (!init) {
        init = true;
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
    const int mvol = reg16(0x2800) & 0xF;
    const float master = (float)std::pow(2.0, -(15 - mvol) * 32 / 64.0);
    static const bool threaded = [] {
        const char* e = std::getenv("VS2_AUDIO_THREAD");
        return !(e && e[0] == '0') && std::thread::hardware_concurrency() > 1;
    }();
    if (threaded && !g_dspThreaded) {
        g_dspThread.start();
        g_dspThreaded = true;
        aram_window_update();
    }
    for (uint64_t i = 0; i < n; ++i) {
        ++g_traceSample;
        sample_tick();
        snd::step();
        int32_t l = 0, r = 0;
        for (uint64_t m = g_activeMask; m; m &= m - 1) voice_step(__builtin_ctzll(m), l, r);
        DspJob job;
        job.l = l;
        job.r = r;
        std::memcpy(job.sends, g_mixsFwd, sizeof job.sends);
        std::memset(g_mixsFwd, 0, sizeof g_mixsFwd);
        job.master = master;
        if (g_dspThreaded)
            g_dspThread.submit(job);
        else
            mix_sample(job);
    }
    if (g_dspThreaded) g_dspThread.wake_if_backlog(64);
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
    if (g_dspThreaded) {
        g_dspThread.stop();
        g_dspThreaded = false;
        aram_window_update();
    }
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
