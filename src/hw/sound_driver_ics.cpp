// Native sound driver: the ICS engine ("interactive continuous sound"), ARM range 0x5c98..0x68c8 of SNDDRV.BIN.
//
// Sixteen records at 0xe000 + n*0x60 each bind an ICS definition of the ICS bank (G+0x1c, DTPK table +0x34). A
// definition is a list of layers; every layer covers a range of the record's 0..255 control value and owns one voice
// (two for a stereo sample) whose TL, pan, pitch, filter, send and Q follow piecewise-linear curves of that value.
// A5 events bind a definition and set the record offsets, A6 events set the control value. See ANALYSIS sections
// 1.9 and 2.9.
//
// ARM context registers of the original, passed explicitly here: fp = record, sl = control value (n in the A5
// cases), sb = layer data L, r8 = layer state (record +0x20 + 4k), lr = AICA registers of the layer's first voice.
// Layer-state bytes are re-read from RAM at every load point of the original: voice allocation can steal a voice of
// this very record (f_1c9c -> f_678c), which rewrites them.
#include "sound_driver_internal.h"

namespace vs2::snd {

namespace {

// ICS record fields (0xe000 + n*0x60)
constexpr uint32_t kIcFlags = 0x00;     // u8: bit 7 active
constexpr uint32_t kIcIndex = 0x02;     // u8: n
constexpr uint32_t kIcSlot = 0x03;      // u8: bank slot
constexpr uint32_t kIcDef = 0x04;       // u32: definition pointer, 0 = none
constexpr uint32_t kIcVolume = 0x08;    // u8
constexpr uint32_t kIcPan = 0x09;       // u8: pan offset (0x40 = none)
constexpr uint32_t kIcFilter = 0x0a;    // u8: filter offset
constexpr uint32_t kIcSend = 0x0b;      // u8: send offset
constexpr uint32_t kIcCoarse = 0x0c;    // u8: pitch coarse
constexpr uint32_t kIcIsel = 0x0d;      // u8: ISEL override, 0xff = none
constexpr uint32_t kIcFine = 0x0e;      // u8: pitch fine
constexpr uint32_t kIcControl = 0x0f;   // u8: control value
constexpr uint32_t kIcDefWord = 0x10;   // u32: definition word 0
constexpr uint32_t kIcHighEn = 0x11;    // u8: (byte 1 of the definition word) non-zero allows the +0x80 control bit
constexpr uint32_t kIcPriority = 0x13;  // u8: voice priority (byte 3 of the definition word)
constexpr uint32_t kIcQ = 0x14;         // u8: Q offset
constexpr uint32_t kIcLayers = 0x20;    // 16 x u32 layer state

// layer state (record +0x20 + 4k)
constexpr uint32_t kLsFlags = 0;   // u8: bit 7 on
constexpr uint32_t kLsLFlags = 1;  // u8: copy of L[0xa]
constexpr uint32_t kLsCh = 2;      // u8: first voice, 0xff = none
constexpr uint32_t kLsCh2 = 3;     // u8: second voice of a stereo pair, 0xff = none
constexpr uint32_t kLayerIdle = 0xffff0000;

// layer data L (definition + 8, then + L[0] for each next layer)
constexpr uint32_t kLSize = 0x0;    // u8: size of this layer
constexpr uint32_t kLIsel = 0x1;    // u8: ISEL / voice reg 0x20
constexpr uint32_t kLSample = 0x2;  // u16 (read with a rotating ldr): sample reference
constexpr uint32_t kLLow = 0x4;     // u8: control range low
constexpr uint32_t kLHigh = 0x5;    // u8: control range high
constexpr uint32_t kLAr = 0x6;      // u8
constexpr uint32_t kLRr = 0x7;      // u8
constexpr uint32_t kLDisdl = 0x8;   // u8
constexpr uint32_t kLMisc = 0x9;    // u8: bit 0 fixed Q
constexpr uint32_t kLMode = 0xa;    // u8: bit 1 alternate mode
constexpr uint32_t kLCurves = 0xc;  // 5 x {u8 npoints, u8 offset from L+0xc}: TL, pan, filter, send, pitch

enum Curve : uint32_t { kCurveTl = 0, kCurvePan = 1, kCurveFilter = 2, kCurveSend = 3, kCurvePitch = 4 };

constexpr uint32_t kNumIcs = 16;
constexpr uint32_t kNumLayers = 16;

// driver image (constant code/data addresses)
constexpr uint32_t kA5Table = 0x5c74;         // u16 case offsets from the table base
constexpr uint32_t kA7Table = 0x5c84;
constexpr uint32_t kVoiceTemplate = 0x6858;   // 18 words copied to the voice registers by f_6838
constexpr uint32_t kVoiceTemplateLen = 0x48;
constexpr uint32_t kFilterTable = 0x7650;     // u16 (read with a rotating ldr)
constexpr uint32_t kFnsTable = 0x77d4;        // u32 stride, low 16 bits

// globals G
constexpr uint32_t kGMasterVol = 0x05;   // u8
constexpr uint32_t kGIcsBank = 0x1c;     // u8: ICS bank id
constexpr uint32_t kGKeyOnCount = 0xa2;  // u8
constexpr uint32_t kGEvent = 0xe0;       // u32: event being dispatched
constexpr uint32_t kGSample = 0x120;     // u32: sample entry of the last f_40ec
constexpr uint32_t kGPairCh = 0x160;     // u8
constexpr uint32_t kGPairCh2 = 0x161;    // u8
constexpr uint32_t kGTl = 0x164;         // u8: TL ^ 0xff
constexpr uint32_t kGPan = 0x165;        // u8: DIPAN
constexpr uint32_t kGSendReg = 0x166;    // u8: voice reg 0x20 (IMXL << 4 | ISEL)
constexpr uint32_t kGQ = 0x167;          // u8
constexpr uint32_t kGPitch = 0x168;      // u32: OCT/FNS
constexpr uint32_t kGFilterLv = 0x16c;   // u32: FLV
constexpr uint32_t kGLayerSample = 0x170;  // u32: copy of G+0x120 made by f_6250

// f_661c ics_decode: n = (ev >> 16) & 0xf (sl), rec (fp), d2 = (ev >> 8) & 0xff (r0), rec flags (r1).
struct Decoded {
    uint32_t n;
    uint32_t rec;
    uint32_t d2;
    uint32_t flags;
};
Decoded decode(uint32_t ev) {
    Decoded d;
    d.n = (ev >> 16) & 0xf;
    d.rec = kIcs + d.n * 0x60;
    d.d2 = (ev >> 8) & 0xff;
    d.flags = rd8(d.rec + kIcFlags);
    return d;
}

// f_6690 ics_make_msg (r0 = ev, r1 = control value): the A6 word that sets the control value again.
uint32_t make_msg(uint32_t ev, uint32_t ctrl) {
    uint32_t w = 0xa6000000 | (ev & 0xf0000);
    if (ctrl > 0x7f) w |= 0x100000;
    return w | ((ctrl & 0x7f) << 8);
}

// f_6700 ics_curve(sel) (sb = L, sl = control value): y + ((slope * (v - segment start)) >> 8).
uint32_t curve(uint32_t layer, uint32_t ctrl, uint32_t sel) {
    uint32_t seg_start = rd8(layer + kLLow);  // r4
    const uint32_t desc = layer + kLCurves;   // r7
    uint32_t npoints = rd8(desc + sel * 2);   // r5
    uint32_t p = rd8(desc + sel * 2 + 1) + desc;  // r6
    for (;;) {
        const uint32_t x = rd8(p);
        if (ctrl <= x) break;  // bls: unsigned
        if (--npoints == 0) break;  // subs/beq: 0 points wraps around and walks on
        seg_start = x + 1;
        p += sel != kCurvePitch ? 4 : 6;
    }
    uint32_t y, slope;
    if (sel != kCurvePitch) {
        y = rd8(p + 1);
        slope = rd32(p + 2);
    } else {
        y = rd32(p + 2);
        slope = rd32(p + 4);
    }
    y &= 0xffff;
    const int32_t s = (int16_t)(slope & 0xffff);
    const uint32_t dx = ctrl - seg_start;
    return y + (uint32_t)((int32_t)((uint32_t)s * dx) >> 8);
}

// f_6390 ics_pitch: curve 4 plus the record's coarse/fine offsets (f_63bc), then OCT/FNS (f_66b4).
uint32_t pitch(uint32_t rec, uint32_t layer, uint32_t ctrl) {
    uint32_t x = curve(layer, ctrl, kCurvePitch);
    // f_63bc
    const uint32_t coarse = (rd8(rec + kIcCoarse) - 0x40) << 5;
    const uint32_t fine = (uint32_t)((int32_t)(rd8(rec + kIcFine) - 0x40) >> 1);
    x = x + coarse + fine;
    if ((int32_t)x < 0) x = 0;  // movmi
    if (x > 0x17ff) x = 0x17ff;  // movhi: unsigned
    // f_66b4
    uint32_t bound = 0x180;
    uint32_t oct = 0;
    while (x >= bound) {  // blo: unsigned
        bound += 0x180;
        ++oct;
    }
    oct = ((oct - 8) & 0xf) << 11;
    bound -= 0x180;
    x -= bound;
    return (rd32(kFnsTable + (x << 2)) & 0xffff) + oct;
}

// f_6324 ics_tl: curve 0 through the bank's volume curve 1 (f_6670 = f_2d5c), scaled by the record volume and G+5.
uint32_t tl(uint32_t rec, uint32_t layer, uint32_t ctrl) {
    const uint32_t table = bank_curve(bank_rec(rd8(rec + kIcSlot)), 1);  // r7
    const uint32_t c = curve(layer, ctrl, kCurveTl);
    uint32_t v = rd8(table + c);
    v = (rd8(rec + kIcVolume) << 1) * v;
    v >>= 8;  // lsrs
    if (v != 0) v += 1;
    v = (g8(kGMasterVol) << 1) * v;
    v >>= 8;  // lsrs: Z for the lsrne below (the eor does not set flags)
    if (v != 0) {
        v += 1;
        v ^= 0xff;
        v >>= 1;
    } else {
        v ^= 0xff;
    }
    return v;  // the original also leaves r1 = the first product (unused by its caller)
}

// f_63f4 ics_pan
uint32_t pan(uint32_t rec, uint32_t layer, uint32_t ctrl) {
    const uint32_t c = curve(layer, ctrl, kCurvePan);
    return pan_to_dipan(clamp_add(c, rd8(rec + kIcPan), 0x7c));
}

// f_6428 ics_filter
uint32_t filter(uint32_t rec, uint32_t layer, uint32_t ctrl) {
    const uint32_t c = curve(layer, ctrl, kCurveFilter) >> 1;  // lsr: logical
    const uint32_t i = clamp_add2(c, rd8(rec + kIcFilter), 0x7f);
    return rd32(kFilterTable + (i << 1)) & 0xffff;
}

// f_6468 ics_q
uint32_t q(uint32_t rec, uint32_t layer) {
    if (rd8(layer + kLMisc) & 1) return 0x20;
    // UNVERIFIED: never ran in the reference sessions (0x647c)
    return clamp_add(4, rd8(rec + kIcQ), 0x1f);
}

// f_6498 ics_dsp_send: IMXL from curve 3 and the send offset, ISEL from the record override or L[1].
uint32_t send(uint32_t rec, uint32_t layer, uint32_t ctrl) {
    const uint32_t c = curve(layer, ctrl, kCurveSend);
    const uint32_t imxl = clamp_add(c, (rd8(rec + kIcSend) >> 2) + 0x30, 0xf);
    uint32_t isel = rd8(rec + kIcIsel);
    if (isel == 0xff) isel = rd8(layer + kLIsel);
    return pack_nibbles(imxl, isel);
}

// f_618c ics_layer_write_regs (r8 = state, lr = vregs of the first voice): from G+0x164..0x16c.
void write_regs(uint32_t state, uint32_t vr) {
    const uint32_t ch2 = rd8(state + kLsCh2);
    if (ch2 != 0xff) {
        // UNVERIFIED: never ran in the reference sessions (stereo pair, 0x6198..0x61fc)
        const uint32_t vr2 = vregs(ch2);  // r7
        uint32_t left, right;
        pair_pan(g8(kGPan), g8(kGTl), left, right);
        const uint32_t pitch_w = g32(kGPitch);
        const uint32_t flv = g32(kGFilterLv);
        const uint32_t send_reg = g8(kGSendReg);
        const uint32_t q_reg = g8(kGQ);
        wr8(vr + 0x29, left);
        wr32(vr + 0x18, pitch_w);
        wr32(vr + 0x38, flv);
        wr32(vr + 0x3c, flv);
        wr32(vr + 0x20, send_reg);
        wr8(vr + 0x28, q_reg);
        wr8(vr2 + 0x29, right);
        wr32(vr2 + 0x18, pitch_w);
        wr32(vr2 + 0x38, flv);
        wr32(vr2 + 0x3c, flv);
        wr32(vr2 + 0x20, send_reg);
        wr8(vr2 + 0x28, q_reg);
        return;
    }
    // 0x6200
    wr8(vr + 0x24, g8(kGPan));
    wr8(vr + 0x29, g8(kGTl) ^ 0xff);
    const uint32_t pitch_w = g32(kGPitch);
    const uint32_t tl_reg = g8(kGTl) ^ 0xff;
    const uint32_t pan_reg = g8(kGPan);
    const uint32_t flv = g32(kGFilterLv);
    const uint32_t send_reg = g8(kGSendReg);
    const uint32_t q_reg = g8(kGQ);
    wr32(vr + 0x18, pitch_w);
    wr8(vr + 0x29, tl_reg);
    wr8(vr + 0x24, pan_reg);
    wr32(vr + 0x38, flv);
    wr32(vr + 0x3c, flv);
    wr32(vr + 0x20, send_reg);
    wr8(vr + 0x28, q_reg);
}

// 0x6050..0x60cc / 0x60e4..0x616c: evaluate every curve into G+0x164..0x16c, then f_618c.
void update_regs(uint32_t rec, uint32_t layer, uint32_t ctrl, uint32_t state, uint32_t vr) {
    sg32(kGPitch, pitch(rec, layer, ctrl));
    sg8(kGTl, tl(rec, layer, ctrl) ^ 0xff);
    sg8(kGPan, pan(rec, layer, ctrl));
    sg32(kGFilterLv, filter(rec, layer, ctrl));
    sg8(kGSendReg, send(rec, layer, ctrl));
    sg8(kGQ, q(rec, layer));
    write_regs(state, vr);
}

// f_6250 ics_voice_setup (r0 = ch, fp = rec, sb = L, sl = control value)
void voice_setup(uint32_t ch, uint32_t rec, uint32_t layer, uint32_t ctrl) {
    const uint32_t vr = vregs(ch);  // r7
    // f_6838: the register template of the driver image
    for (uint32_t i = 0; i != kVoiceTemplateLen; i += 4) wr32(vr + i, rd32(kVoiceTemplate + i));
    const uint32_t bank = rd32(bank_rec(rd8(rec + kIcSlot)));
    const SampleLoc loc = sample_lookup(bank, rd32(layer + kLSample) & 0xffff, 0);
    wr32(vr + 0x04, loc.addr_lo);
    wr32(vr + 0x00, loc.addr_hi);
    wr32(vr + 0x08, loc.lsa);
    wr32(vr + 0x0c, loc.lea);
    sg32(kGLayerSample, g32(kGSample));
    wr32(vr + 0x20, rd8(layer + kLIsel));
    wr8(vr + 0x25, rd8(layer + kLDisdl));
    wr32(vr + 0x10, (rd32(vr + 0x10) & 0xffe0) | rd8(layer + kLAr));
    wr32(vr + 0x14, (rd32(vr + 0x14) & 0xffe0) | rd8(layer + kLRr));
    if (rd8(layer + kLMisc) & 1) {
        wr8(vr + 0x28, 0x20);
        return;
    }
    // UNVERIFIED: never ran in the reference sessions (0x62f8..0x6314)
    const uint32_t flv = filter(rec, layer, ctrl);
    wr32(vr + 0x2c, flv);
    wr32(vr + 0x30, flv);
    wr32(vr + 0x34, flv);
    wr32(vr + 0x3c, flv);
}

// f_6648: key off a layer voice unless it is 0xff.
void key_off_ch(uint32_t ch) {
    if (ch == 0xff) return;
    voice_key_off(vregs(ch));
}

// 0x5f78: the layer comes on. st = the state byte read at 0x5ef4, lflags = L[0xa].
void start_layer(uint32_t rec, uint32_t layer, uint32_t ctrl, uint32_t state, uint32_t st, uint32_t lflags) {
    wr8(state + kLsFlags, st | 0x80);
    wr8(state + kLsLFlags, lflags);
    uint32_t vflags = 4;
    if (rd8(state + kLsLFlags) & 2) vflags |= 8;
    uint32_t ch;
    if (!voice_alloc_ics(vflags, rd8(rec + kIcPriority), rd8(rec + kIcIndex), ch)) return;
    wr32(vrec(ch) + 0x3c, state);  // r7 = vrec(ch) after f_1c9c
    wr8(state + kLsCh2, 0xff);
    wr8(state + kLsCh, ch);
    voice_setup(ch, rec, layer, ctrl);
    if (rd8(g32(kGLayerSample) + 8) & 0x80) {
        // UNVERIFIED: never ran in the reference sessions (stereo sample, 0x5fe0..0x600c)
        uint32_t vflags2 = 4;
        if (rd8(state + kLsLFlags) & 2) vflags2 |= 8;
        uint32_t ch2;
        if (voice_alloc_ics(vflags2, rd8(rec + kIcPriority), rd8(rec + kIcIndex), ch2)) wr8(state + kLsCh2, ch2);
    }
    // 0x6010
    sg8(kGKeyOnCount, 0);
    keyon_queue(rd8(state + kLsCh));
    sg8(kGPairCh, rd8(state + kLsCh));
    sg8(kGPairCh2, rd8(state + kLsCh2));
    sg8(kGPan, 0);
    sg8(kGTl, 0);
    copy_to_pair();
    update_regs(rec, layer, ctrl, state, vregs(rd8(state + kLsCh)));
    keyon_flush();
}

// 0x60e4: the layer is on; rewrite its registers.
void update_layer(uint32_t rec, uint32_t layer, uint32_t ctrl, uint32_t state) {
    const uint32_t ch = rd8(state + kLsCh);
    if (ch == 0xff) return;
    update_regs(rec, layer, ctrl, state, vregs(ch));
}

// f_5ee4 ics_layer_eval (fp = rec, sl = control value, sb = L, r8 = state)
void layer_eval(uint32_t rec, uint32_t ctrl, uint32_t layer, uint32_t state) {
    const uint32_t low = rd8(layer + kLLow);
    const uint32_t high = rd8(layer + kLHigh);
    const uint32_t lflags = rd8(layer + kLMode);
    const uint32_t st = rd8(state + kLsFlags);
    if (ctrl < low || ctrl > high) {  // blo / bhi: unsigned
        // UNVERIFIED: never ran in the reference sessions (0x5f28..0x5f74)
        if (lflags & 2) return;
        if (!(st & 0x80)) return;
        // 0x5f48: key off; the channel bytes stay
        wr8(state + kLsFlags, st & 0x7f);
        key_off_ch(rd8(state + kLsCh));
        key_off_ch(rd8(state + kLsCh2));
        return;
    }
    bool start;
    if (lflags & 2) {
        // UNVERIFIED: never ran in the reference sessions (alternate mode, 0x6178): A6 events restart the layer,
        // anything else (the A5 offsets re-entering 0x5e28) updates it
        start = (g32(kGEvent) >> 24) == 0xa6;
    } else {
        start = !(st & 0x80);
    }
    if (start)
        start_layer(rec, layer, ctrl, state, st, lflags);
    else
        update_layer(rec, layer, ctrl, state);
}

// f_5e28 ics_set_control (r0 = an A6 word): control value = d2 (+0x80 with ev bit 20 when rec+0x11 allows it).
// Returns to the dispatcher (0x44c8).
void set_control(uint32_t ev) {
    const Decoded d = decode(ev);
    uint32_t ctrl = d.d2;
    if (ev & 0x100000) {
        // UNVERIFIED: never ran in the reference sessions (0x5e40..0x5e4c)
        if (rd8(d.rec + kIcHighEn) == 0) return;
        ctrl += 0x80;
    }
    if (rd32(d.rec + kIcDef) == 0) return;
    wr8(d.rec + kIcControl, ctrl);
    if (d.flags & 0x80) {
        if (ctrl == 0) {
            // 0x5e88: off; f_65c4 keys off every layer
            wr8(d.rec + kIcFlags, d.flags & 0x7f);
            for (uint32_t k = 0; k < kNumLayers; ++k) {
                const uint32_t state = d.rec + kIcLayers + k * 4;
                if (!(rd8(state + kLsFlags) & 0x80)) continue;
                key_off_ch(rd8(state + kLsCh));
                key_off_ch(rd8(state + kLsCh2));
                wr32(state, kLayerIdle);
            }
            return;
        }
    } else if (ctrl == 0) {
        return;
    }
    // 0x5ea0: def[0] + 1 layers (subs/bpl), not bounded by the 16 state slots
    wr8(d.rec + kIcFlags, d.flags | 0x80);
    const uint32_t def = rd32(d.rec + kIcDef);
    int32_t count = (int32_t)rd8(def);
    uint32_t state = d.rec + kIcLayers;
    uint32_t layer = def + 8;
    do {
        layer_eval(d.rec, ctrl, layer, state);
        layer += rd8(layer + kLSize);
        state += 4;
    } while (--count >= 0);
}

// 0x5de4: A5 / A7 offsets: rec[off] = d2; an active record re-evaluates its control value (f_6690, then 0x5e28).
void set_field(uint32_t ev, uint32_t off) {
    const Decoded d = decode(ev);
    wr8(d.rec + off, d.d2);
    if (!(d.flags & 0x80)) return;
    set_control(make_msg(g32(kGEvent), rd8(d.rec + kIcControl)));
}

// f_5cbc ics_init (fp = rec, sl = n, r0 = definition index of the ICS bank G+0x1c)
void init(uint32_t rec, uint32_t n, uint32_t idx) {
    uint32_t table, slot;
    if (find_bank_table(g8(kGIcsBank), 0x11, table, slot)) {
        const uint32_t count = rd8(table);
        if (idx <= count) {  // bhi: unsigned
            const uint32_t off = rd32(table + 4 + (idx << 2));
            if (off != 0) {
                const uint32_t def = table + off;
                ics_clear(rec);
                wr8(rec + kIcIndex, n);
                wr8(rec + kIcSlot, slot);
                wr32(rec + kIcDef, def);
                wr8(rec + kIcPan, 0x40);
                wr8(rec + kIcFilter, 0x40);
                wr8(rec + kIcSend, 0x40);
                wr8(rec + kIcCoarse, 0x40);
                wr8(rec + kIcFine, 0x40);
                wr8(rec + kIcQ, 0x40);
                wr8(rec + kIcIsel, 0xff);
                wr8(rec + kIcVolume, rd8(def + 2));
                wr32(rec + kIcDefWord, rd32(def));
                return;
            }
        }
    }
    // UNVERIFIED: never ran in the reference sessions (0x5d54)
    ics_clear(rec);
}

// f_6584: free a layer voice unless it is 0xff.
void free_ch(uint32_t ch) {
    if (ch == 0xff) return;
    // UNVERIFIED: never ran in the reference sessions (f_6584)
    voice_free(ch);
}

// f_650c ics_stop(n)
void stop(uint32_t n) {
    const uint32_t rec = ics_rec(n);
    uint32_t state = rec + kIcLayers;  // sl
    uint32_t left = kNumLayers;        // sb
    const uint32_t f = rd8(rec + kIcFlags);
    if (f & 0x80) {
        wr8(rec + kIcFlags, f & 0x7f);
    } else {
        // beq 0x6570 lands on the loop increment: an inactive record skips layer 0 but still frees layers 1..15
        state += 4;
        --left;
    }
    for (; left != 0; --left, state += 4) {
        if (!(rd8(state + kLsFlags) & 0x80)) continue;
        // UNVERIFIED: never ran in the reference sessions (0x6548..0x656c)
        free_ch(rd8(state + kLsCh));
        free_ch(rd8(state + kLsCh2));
        wr32(state, kLayerIdle);
    }
}

}  // namespace

// A5 events: the case of table 0x5c74 on (ev >> 20) & 7 (0x436c: halfword offsets from the table base).
void ics_command_a5(uint32_t ev) {
    const uint32_t target = kA5Table + (rd32(kA5Table + ((ev >> 19) & 0xe)) & 0xffff);
    switch (target) {
        case 0x5c98: {  // ics_start: bind definition d2 unless the record is active
            const Decoded d = decode(ev);
            if (d.flags & 0x80) return;
            init(d.rec, d.n, d.d2);
            return;
        }
        case 0x5da8:  // volume
            set_field(ev, kIcVolume);
            return;
        case 0x5db0:  // UNVERIFIED: never ran in the reference sessions
            set_field(ev, kIcPan);
            return;
        case 0x5db8:  // UNVERIFIED: never ran in the reference sessions
            set_field(ev, kIcFilter);
            return;
        case 0x5dc0:  // UNVERIFIED: never ran in the reference sessions
            set_field(ev, kIcSend);
            return;
        case 0x5dc8:  // UNVERIFIED: never ran in the reference sessions
            set_field(ev, kIcIsel);
            return;
        case 0x5dd0:  // UNVERIFIED: never ran in the reference sessions
            set_field(ev, kIcQ);
            return;
        case 0x5e18:  // ICS bank id
            sg8(kGIcsBank, (ev >> 8) & 0xff);
            return;
        default: halt("ics_command_a5: unexpected case in table 0x5c74"); return;
    }
}

// A7 events: table 0x5c84. UNVERIFIED: never ran in the reference sessions.
void ics_command_a7(uint32_t ev) {
    const uint32_t target = kA7Table + (rd32(kA7Table + ((ev >> 19) & 0xe)) & 0xffff);
    switch (target) {
        case 0x5dd8:  // pitch coarse
            set_field(ev, kIcCoarse);
            return;
        case 0x5de0:  // pitch fine
            set_field(ev, kIcFine);
            return;
        case 0x5c94:  // b 0x44c8: nothing
            return;
        default: halt("ics_command_a7: unexpected case in table 0x5c84"); return;
    }
}

// A6 events (0x4384 b 0x5e28).
void ics_set_control(uint32_t ev) { set_control(ev); }

// f_64e0
void ics_stop_all() {
    for (uint32_t n = 0; n < kNumIcs; ++n) stop(n);
}

// f_5d68
void ics_clear(uint32_t rec) {
    memset32(rec, 0x20, 0);
    memset32(rec + kIcLayers, 0x40, kLayerIdle);
}

// f_678c (r0 = ch): a stolen ICS voice leaves its layer; the layer goes off when it has no voice left.
void ics_forget_voice(uint32_t ch) {
    const uint32_t v = vrec(ch);
    if (!(rd8(v) & 4)) return;
    const uint32_t rec = kIcs + rd8(v + 0x12) * 0x60;
    if (!(rd8(rec + kIcFlags) & 0x80)) return;
    // UNVERIFIED: never ran in the reference sessions (the layer loop 0x67cc..0x682c)
    for (uint32_t k = 0; k < kNumLayers; ++k) {
        const uint32_t state = rec + kIcLayers + k * 4;
        if (rd8(state + kLsCh) == ch) {
            wr8(state + kLsCh, 0xff);
        } else if (rd8(state + kLsCh2) == ch) {
            wr8(state + kLsCh2, 0xff);
        } else {
            continue;
        }
        // 0x67fc
        if ((rd32(state) & kLayerIdle) == kLayerIdle) wr8(state + kLsFlags, rd8(state + kLsFlags) & 0x7f);
        return;
    }
}

}  // namespace vs2::snd
