// Native sound driver: events A1, A2 and A3, ARM range 0x4ec0..0x56ec of SNDDRV.BIN (plus the A3 cases
// 0x56fc..0x5757, which follow the A4 table 0x56ec).
//
// A1 and A2 drive the 8 "monitor request" records at 0x100 + n*0x60 (n = (ev >> 20) & 7): a record describes a
// looping voice (or a stereo pair) that plays a buffer the host fills, with the buffer size taken from the mailbox
// (MB+0x60/0x64/0x68). A1 sets the buffer size, starts and stops the record's voices and sets pitch, filter cutoff,
// Q and level; A2 sets TL, DIPAN, IMXL and ISEL of the first (cases 0..3) or second (cases 8..11) voice. A3 sets
// EFSDL / EFPAN of the effect outputs 16 and 17 (the CD-DA inputs).
//
// Dispatch (0x432c / 0x4334 / 0x433c -> 0x4340, not the 0x436c used by A4..A7): the case is table +
// (rd32(table + ((ev >> 15) & 0x1f)) & 0xffff), a *byte* offset that is odd when ev bit 15 is set; the rotated load
// then gives a target outside every case (0xa3d4, 0x12fd6, ...), which halts here.
//
// ARM context registers of the original, passed explicitly here: fp = request record, r8 / sb = AICA registers of
// its first / second voice (0 = none), sl = the voice being set up, lr = a record / register offset.
//
// UNVERIFIED: never ran in the reference sessions. No block of 0x4ec0..0x56ec (or of the A3 cases) has a count;
// the only one that ran is monitor_req_addr (0x55fc, called from 0x0bd8), which is not translated here: its result
// 0x100 + r0*0x60 is computed inline.
#include "sound_driver_internal.h"

namespace vs2::snd {

// ---- NEEDS (implemented elsewhere) ----
// f_3014: r0 = base, r1 = amount, r2 = depth, r3 = max; d = depth + (depth != 0). Amount bit 7 clear: returns
// min(base + ((((max * (amount + (amount != 0))) >> 7) * d) >> 7), max) (unsigned). Bit 7 set: a = (int8)amount,
// returns max(base + (((max * a) asr 7) * d) asr 7, 0) (signed, no upper clamp). r4..r6 are preserved.
uint32_t env_scale_add(uint32_t base, uint32_t amount, uint32_t depth, uint32_t max);
// f_3070: r0 = x. Returns r0 = min((x * 0x11f7) >> 7, 0x11f7) + 0xe00 (a FLV value from a 0..0x7f cutoff).
uint32_t cutoff_to_flv(uint32_t x);
// f_3090: r0 = x. Returns r0 = rd8(0x75d0 + x) ^ 0xff (TL from a level).
uint32_t level_to_tl(uint32_t x);
// f_3168: r0 = signed pitch offset in 1/256 semitone (0xc00 per octave). Returns r0 = OCT/FNS word (OCT in bits
// 11..14, FNS from table 0x77d4 / 0x7dd4).
uint32_t pitch_to_octfns(uint32_t offset);
// f_31d0: r0 = OCT/FNS, r1 = base. Returns r0 = r0 + r1; if (r0 & 0x400) r0 = (r0 + 0x800) & 0x7bff.
uint32_t octfns_add(uint32_t octfns, uint32_t base);
// f_1950: recomputes the sound RAM layout words MB+0x4c / MB+0x48 from G+0x80..0x90 (called after G+0x8c changes).
void update_ram_layout();
// f_59b4: r0 = level, r1 = effect output slot. Byte 0x802000 + slot*4 + 1 = level (EFSDL).
void efx_set_level(uint32_t level, uint32_t slot);
// f_59c8: r0 = pan, r1 = effect output slot. Byte 0x802000 + slot*4 = pan_to_dipan(pan) (EFPAN).
void efx_set_pan(uint32_t pan, uint32_t slot);

namespace {

// dispatch tables (halfword offsets from the table base), read from the driver image
constexpr uint32_t kA1Table = 0x4fd4;
constexpr uint32_t kA2Table = 0x4ff4;
constexpr uint32_t kA3Table = 0x56cc;

// monitor request record (0x100 + n*0x60)
constexpr uint32_t kMrFlags = 0x00;      // u8: bit 7 started
constexpr uint32_t kMrLevel = 0x01;      // u8: level added to both TLs (0x40 = none)
constexpr uint32_t kMrCh = 0x02;         // u8: first voice
constexpr uint32_t kMrCh2 = 0x03;        // u8: second voice, 0xff = none
constexpr uint32_t kMrRegs = 0x04;       // u32: vregs(ch) - 0x100000, 0 = none
constexpr uint32_t kMrRegs2 = 0x08;      // u32: vregs(ch2) - 0x100000, 0 = none
constexpr uint32_t kMrSample = 0x0c;     // u32: sample address of the first voice (SA, bits 16.. go to reg +0)
constexpr uint32_t kMrSample2 = 0x10;    // u32: sample address of the second voice
constexpr uint32_t kMrCleared = 0x14;    // u32: zeroed by stop
constexpr uint32_t kMrIcsIndex = 0x18;   // u8: voice record +0x12 (initialised to n)
constexpr uint32_t kMrFormat = 0x28;     // u8: bits 0..1 PCMS
constexpr uint32_t kMrStereo = 0x29;     // u8: bits 0..1 == 1: stereo pair
constexpr uint32_t kMrPriority = 0x2b;   // u8: voice priority
constexpr uint32_t kMrFlv = 0x30;        // 5 x u16: FLV0..FLV4 (regs +0x2c..0x3c)
constexpr uint32_t kMrCutoff = 0x36;     // u16: FLV3, set by the cutoff case
constexpr uint32_t kMrFeg = 0x3a;        // 2 x u16: regs +0x40 / +0x44 (FAR/FD1R, FD2R/FRR)
constexpr uint32_t kMrQ = 0x3e;          // u8: Q
constexpr uint32_t kMrFilterOff = 0x3f;  // u8: bit 0 set: LPOFF
constexpr uint32_t kMrCoarse = 0x40;     // s8: pitch coarse (value - 0x40)
constexpr uint32_t kMrFine = 0x41;       // s8: pitch fine (value - 0x40)
constexpr uint32_t kMrBasePitch = 0x42;  // u16: base OCT/FNS
constexpr uint32_t kMrAeg = 0x44;        // 2 x u16: regs +0x10 / +0x14
constexpr uint32_t kMrDisdl = 0x50;      // u8 x 4 for the first voice: DISDL, TL, DIPAN, IMXL<<4 | ISEL
constexpr uint32_t kMrTl = 0x51;
constexpr uint32_t kMrDipan = 0x52;
constexpr uint32_t kMrSend = 0x53;
constexpr uint32_t kMrSecond = 0x04;     // the second voice's DISDL..ISEL bytes follow at +0x54..0x57

constexpr uint32_t kRegsBias = 0x100000;  // record +4 / +8 hold the voice registers' address minus this

// AICA voice registers (offsets)
constexpr uint32_t kVrKey = 0x01;   // byte: KYONEX 0x80, KYONB 0x40
constexpr uint32_t kVrSend = 0x20;  // byte: IMXL / ISEL
constexpr uint32_t kVrDipan = 0x24;
constexpr uint32_t kVrDisdl = 0x25;
constexpr uint32_t kVrQ = 0x28;     // byte: LPOFF 0x20 | Q
constexpr uint32_t kVrTl = 0x29;
constexpr uint32_t kVrPitch = 0x18;
constexpr uint32_t kVrFlv3 = 0x38;

// 0x5678 (f_55fc inlined): fp = request record (ev >> 20) & 7. UNVERIFIED: never ran in the reference sessions.
uint32_t request_rec(uint32_t ev) { return kMonitorReq + ((ev >> 20) & 7) * 0x60; }

// 0x53e4: fp = record, r8 / sb = its voices' AICA registers (0 when none), r0 = (ev >> 8) & 0xff.
// UNVERIFIED: never ran in the reference sessions.
struct Param {
    uint32_t rec;
    uint32_t regs;   // r8
    uint32_t regs2;  // sb
    uint32_t value;  // r0
};
Param param(uint32_t ev) {
    Param p;
    p.rec = request_rec(ev);
    p.regs = rd32(p.rec + kMrRegs);
    if (p.regs != 0) p.regs += kRegsBias;
    p.regs2 = rd32(p.rec + kMrRegs2);
    if (p.regs2 != 0) p.regs2 += kRegsBias;
    p.value = (ev >> 8) & 0xff;
    return p;
}

// 0x5288 (strb) / 0x529c (str): the value to register off of each voice the record has.
// UNVERIFIED: never ran in the reference sessions.
void store8_both(const Param& p, uint32_t off, uint32_t v) {
    if (p.regs != 0) wr8(p.regs + off, v);
    if (p.regs2 != 0) wr8(p.regs2 + off, v);
}
void store32_both(const Param& p, uint32_t off, uint32_t v) {
    if (p.regs != 0) wr32(p.regs + off, v);
    if (p.regs2 != 0) wr32(p.regs2 + off, v);
}

// 0x5610: TL of a voice from its TL byte and the record level. UNVERIFIED: never ran in the reference sessions.
uint32_t voice_tl(uint32_t rec, uint32_t tl) { return level_to_tl(clamp_add(tl, rd8(rec + kMrLevel), 0x7f)); }

// 0x5634: OCT/FNS from coarse (s8 * 256) + fine (s8 * 4) and the base pitch.
// UNVERIFIED: never ran in the reference sessions.
uint32_t voice_pitch(uint32_t rec) {
    const int32_t coarse = (int8_t)rd8(rec + kMrCoarse);
    const int32_t fine = (int8_t)rd8(rec + kMrFine);
    const uint32_t offset = (uint32_t)(coarse * 256 + fine * 4);
    return octfns_add(pitch_to_octfns(offset), rd32(rec + kMrBasePitch) & 0xffff);
}

// 0x5694: LEA from the buffer length MB+0x68 for PCMS fmt. UNVERIFIED: never ran in the reference sessions.
uint32_t loop_end(uint32_t fmt) {
    const uint32_t len = rd32(kMailbox + 0x68) - 0x40;
    if (fmt == 1) return len;
    if (fmt == 0) return len >> 1;
    return len << 1;
}

// 0x5470 (fp = rec, sl = regs, sb = sample): programs one voice of the record and sets KYONB.
// UNVERIFIED: never ran in the reference sessions.
void setup_voice(uint32_t rec, uint32_t regs, uint32_t sample) {
    const uint32_t fmt = rd8(rec + kMrFormat) & 3;
    const uint32_t start = sample | (fmt << 23) | 0x2000000;  // LPCTL = 1
    wr32(regs + 0x04, start & 0xffff);
    wr32(regs + 0x00, start >> 16);
    wr32(regs + 0x08, 0);
    wr32(regs + 0x0c, loop_end(fmt));
    wr32(regs + kVrPitch, voice_pitch(rec));
    wr32(regs + 0x10, rd32(rec + kMrAeg) & 0xffff);
    wr32(regs + 0x14, rd32(rec + kMrAeg + 2) & 0xffff);
    wr32(regs + 0x40, rd32(rec + kMrFeg) & 0xffff);
    wr32(regs + 0x44, rd32(rec + kMrFeg + 2) & 0xffff);
    if (!(rd8(rec + kMrFilterOff) & 1)) {
        for (uint32_t k = 0; k < 5; ++k) wr32(regs + 0x2c + k * 4, rd32(rec + kMrFlv + k * 2) & 0xffff);
        wr8(regs + kVrQ, rd8(rec + kMrQ));
    } else {
        wr8(regs + kVrQ, 0x20);
    }
    wr8(regs + kVrDisdl, rd8(rec + kMrDisdl));
    wr8(regs + kVrDipan, rd8(rec + kMrDipan));
    wr8(regs + kVrSend, rd8(rec + kMrSend));
    wr8(regs + kVrTl, voice_tl(rec, rd8(rec + kMrTl)));
    wr8(regs + kVrKey, rd8(regs + kVrKey) | 0x40);
}

// 0x5594: the second voice's DISDL, DIPAN, IMXL/ISEL and TL (r7 = record +8 + 0x100000, unconditionally).
// UNVERIFIED: never ran in the reference sessions.
void setup_second_sends(uint32_t rec) {
    const uint32_t regs = rd32(rec + kMrRegs2) + kRegsBias;
    wr8(regs + kVrDisdl, rd8(rec + kMrDisdl + kMrSecond));
    wr8(regs + kVrDipan, rd8(rec + kMrDipan + kMrSecond));
    wr8(regs + kVrSend, rd8(rec + kMrSend + kMrSecond));
    wr8(regs + kVrTl, voice_tl(rec, rd8(rec + kMrTl + kMrSecond)));
}

// 0x5174: frees voice ch unless it is 0xff. UNVERIFIED: never ran in the reference sessions.
void free_voice_if_any(uint32_t ch) {
    if (ch == 0xff) return;
    voice_free(ch);
}

// A1 case 0 (0x5018 -> 0x55cc): G+0x8c = (MB+0x60 + MB+0x64 * 2) * MB+0x68, then the RAM layout.
// UNVERIFIED: never ran in the reference sessions.
void set_buffer_size() {
    const uint32_t size = (rd32(kMailbox + 0x60) + rd32(kMailbox + 0x64) * 2) * rd32(kMailbox + 0x68);
    sg32(0x8c, size);
    update_ram_layout();
}

// A1 case 1 (0x5028): starts the record's voice (and the second one of a stereo pair) unless already started.
// A failed allocation leaves bit 7 set; a failed second allocation leaves the first voice set up but not keyed on.
// UNVERIFIED: never ran in the reference sessions.
void start(uint32_t ev) {
    const uint32_t rec = request_rec(ev);
    const uint32_t flags = rd8(rec + kMrFlags);
    if (flags & 0x80) return;
    wr8(rec + kMrFlags, flags | 0x80);
    uint32_t ch;
    if (!voice_alloc_ics(0x10, rd8(rec + kMrPriority), rd8(rec + kMrIcsIndex), ch)) return;
    wr8(rec + kMrCh, ch);
    uint32_t regs = vregs(ch);  // sl: the voice keyed on at the end
    wr32(rec + kMrRegs, regs - kRegsBias);
    setup_voice(rec, regs, rd32(rec + kMrSample));
    if ((rd8(rec + kMrStereo) & 3) != 1) {
        wr8(rec + kMrCh2, 0xff);
        wr32(rec + kMrRegs2, 0);
    } else {
        if (!voice_alloc_ics(0x10, rd8(rec + kMrPriority), rd8(rec + kMrIcsIndex), ch)) return;
        wr8(rec + kMrCh2, ch);
        regs = vregs(ch);
        wr32(rec + kMrRegs2, regs - kRegsBias);
        setup_voice(rec, regs, rd32(rec + kMrSample2));
        setup_second_sends(rec);
    }
    wr8(regs + kVrKey, rd8(regs + kVrKey) | 0xc0);  // KYONEX
}

// A1 case 2 (0x5118): stops a started record: frees its voices and zeroes the voice fields (channels become 0).
// UNVERIFIED: never ran in the reference sessions.
void stop(uint32_t ev) {
    const uint32_t rec = request_rec(ev);
    const uint32_t flags = rd8(rec + kMrFlags);
    if (!(flags & 0x80)) return;
    wr8(rec + kMrFlags, flags & 0x7f);
    free_voice_if_any(rd8(rec + kMrCh));
    free_voice_if_any(rd8(rec + kMrCh2));
    wr32(rec + kMrRegs, 0);
    wr32(rec + kMrRegs2, 0);
    wr32(rec + kMrCleared, 0);
    wr8(rec + kMrCh, 0);
    wr8(rec + kMrCh2, 0);
}

// A1 cases 8 / 9 (0x51b4 / 0x51e8, then 0x51c8): pitch coarse / fine. UNVERIFIED: never ran in the reference sessions.
void set_pitch(uint32_t ev, uint32_t field) {
    const Param p = param(ev);
    wr8(p.rec + field, p.value - 0x40);
    store32_both(p, kVrPitch, voice_pitch(p.rec));
}

// 0x5268: byte +0x28 = Q | (filter off ? LPOFF : 0) on both voices. UNVERIFIED: never ran in the reference sessions.
void write_q(const Param& p, uint32_t q) {
    if (rd8(p.rec + kMrFilterOff) & 1) q |= 0x20;
    store8_both(p, kVrQ, q);
}

// A1 case 10 (0x5200): cutoff; 0 turns the filter off. UNVERIFIED: never ran in the reference sessions.
void set_cutoff(uint32_t ev) {
    const Param p = param(ev);
    uint32_t off = rd8(p.rec + kMrFilterOff);
    off = p.value == 0 ? (off | 1) : (off & 0xfe);
    wr8(p.rec + kMrFilterOff, off);
    const uint32_t flv = cutoff_to_flv(p.value);
    wr8(p.rec + kMrCutoff, flv);
    wr8(p.rec + kMrCutoff + 1, flv >> 8);
    store32_both(p, kVrFlv3, flv);
    write_q(p, rd8(p.rec + kMrQ));
}

// A1 case 11 (0x5254): Q. UNVERIFIED: never ran in the reference sessions.
void set_q(uint32_t ev) {
    const Param p = param(ev);
    const uint32_t q = p.value & 0x1f;
    wr8(p.rec + kMrQ, q);
    write_q(p, q);
}

// A1 case 12 (0x52b0): record level; recomputes both TLs. UNVERIFIED: never ran in the reference sessions.
void set_level(uint32_t ev) {
    const Param p = param(ev);
    wr8(p.rec + kMrLevel, p.value);
    if (p.regs == 0) return;
    wr8(p.regs + kVrTl, voice_tl(p.rec, rd8(p.rec + kMrTl)));
    if (p.regs2 == 0) return;
    wr8(p.regs2 + kVrTl, voice_tl(p.rec, rd8(p.rec + kMrTl + kMrSecond)));
}

// A2 cases 0 / 8 (0x52fc / 0x5370): TL of the first / second voice (second = 0 or kMrSecond).
// UNVERIFIED: never ran in the reference sessions.
void set_tl(uint32_t ev, uint32_t second) {
    const Param p = param(ev);
    wr8(p.rec + kMrTl + second, p.value);
    const uint32_t tl = voice_tl(p.rec, p.value);
    const uint32_t regs = second ? p.regs2 : p.regs;
    if (regs != 0) wr8(regs + kVrTl, tl);
}

// A2 cases 1 / 9 (0x5328 / 0x539c): DIPAN of the first / second voice. UNVERIFIED: never ran in the reference sessions.
void set_dipan(uint32_t ev, uint32_t second) {
    const Param p = param(ev);
    wr8(p.rec + kMrDipan + second, p.value);
    const uint32_t regs = second ? p.regs2 : p.regs;
    if (regs != 0) wr8(regs + kVrDipan, p.value);
}

// A2 cases 2 / 10 (0x5340 / 0x53b4, 0x5418: IMXL) and 3 / 11 (0x5358 / 0x53cc, 0x5440: ISEL): one nibble of the
// first / second voice's send byte (lr = 0x53 / 0x57), then register +0x20 (lr = 0x20).
// UNVERIFIED: never ran in the reference sessions.
void set_send_nibble(uint32_t ev, uint32_t second, bool high) {
    const Param p = param(ev);
    const uint32_t field = p.rec + kMrSend + second;
    const uint32_t old = rd8(field);
    const uint32_t send = high ? pack_nibbles(p.value, old & 0xf) : pack_nibbles((old >> 4) & 0xf, p.value);
    wr8(field, send);
    const uint32_t regs = second ? p.regs2 : p.regs;
    if (regs != 0) wr8(regs + kVrSend, send);
}

// 0x4340: the case address of an A1 / A2 / A3 event. UNVERIFIED: never ran in the reference sessions.
uint32_t case_target(uint32_t table, uint32_t ev) { return table + (rd32(table + ((ev >> 15) & 0x1f)) & 0xffff); }

// f_4f50 (r0 = word, r6 = amount, r5 = depth, r4 = 0x11f7). UNVERIFIED: never ran in the reference sessions.
uint32_t scaled_flv(uint32_t word, uint32_t amount, uint32_t depth) {
    int32_t base = (int32_t)((word & 0x7ff) << 2) - 0xe00;
    if (base < 0) base = 0;
    return env_scale_add((uint32_t)base, amount, depth, 0x11f7);
}

}  // namespace

// f_4eb0 (r8 = rec, r1 = amount, r2 = depth): five FLV values from the halfwords at rec +0x10..0x18 (read with
// rotating ldr), each ((h & 0x7ff) * 4 - 0xe00, at least 0) scaled by f_3014 against 0x11f7, plus 0xe00. Returns
// them in r0..r4 (out[0..4]); on exit r5 = 0xe00 and r6 = amount. Called from 0x4dfc / 0x4e20 (B-event code), not
// from A1..A3. UNVERIFIED: never ran in the reference sessions.
void flv_from_record(uint32_t rec, uint32_t amount, uint32_t depth, uint32_t (&out)[5]) {
    for (uint32_t k = 0; k < 5; ++k) out[k] = scaled_flv(rd32(rec + 0x10 + k * 2), amount, depth) + 0xe00;
}

// A1 events (0x432c). UNVERIFIED: never ran in the reference sessions.
void event_a1(uint32_t ev) {
    switch (case_target(kA1Table, ev)) {
        case 0x5018: set_buffer_size(); return;
        case 0x5028: start(ev); return;
        case 0x5118: stop(ev); return;
        case 0x51b4: set_pitch(ev, kMrCoarse); return;
        case 0x51e8: set_pitch(ev, kMrFine); return;
        case 0x5200: set_cutoff(ev); return;
        case 0x5254: set_q(ev); return;
        case 0x52b0: set_level(ev); return;
        case 0x5014: return;  // b 0x44c8: nothing (cases 3..7, 13..15)
        default: halt("event_a1: unexpected case in table 0x4fd4"); return;
    }
}

// A2 events (0x4334). UNVERIFIED: never ran in the reference sessions.
void event_a2(uint32_t ev) {
    switch (case_target(kA2Table, ev)) {
        case 0x52fc: set_tl(ev, 0); return;
        case 0x5328: set_dipan(ev, 0); return;
        case 0x5340: set_send_nibble(ev, 0, true); return;
        case 0x5358: set_send_nibble(ev, 0, false); return;
        case 0x5370: set_tl(ev, kMrSecond); return;
        case 0x539c: set_dipan(ev, kMrSecond); return;
        case 0x53b4: set_send_nibble(ev, kMrSecond, true); return;
        case 0x53cc: set_send_nibble(ev, kMrSecond, false); return;
        case 0x5014: return;  // b 0x44c8: nothing (cases 4..7, 12..15)
        default: halt("event_a2: unexpected case in table 0x4ff4"); return;
    }
}

// A3 events (0x433c): EFSDL (0x5720, level = (ev >> 8) & 0xf) and EFPAN (0x573c, pan = (ev >> 8) & 0x7f) of the
// effect outputs 16 / 17. UNVERIFIED: never ran in the reference sessions.
void event_a3(uint32_t ev) {
    switch (case_target(kA3Table, ev)) {
        case 0x5700: efx_set_level((ev >> 8) & 0xf, 0x10); return;
        case 0x5708: efx_set_level((ev >> 8) & 0xf, 0x11); return;
        case 0x5710: efx_set_pan((ev >> 8) & 0x7f, 0x10); return;
        case 0x5718: efx_set_pan((ev >> 8) & 0x7f, 0x11); return;
        case 0x56fc: return;  // b 0x44c8: nothing (cases 4..15)
        default: halt("event_a3: unexpected case in table 0x56cc"); return;
    }
}

}  // namespace vs2::snd
