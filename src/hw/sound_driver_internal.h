// Shared definitions of the native sound driver (sound_driver*.cpp). The driver keeps all of its state in sound RAM
// at the addresses the ARM7 driver used (globals G at 0xb200, event queue, part / voice / bank / ICS / track
// records, free rings), so its memory stays byte-comparable with the original and the SH-4 sees the same words.
// Constant tables are read from the driver image in sound RAM (the SH-4 copies it there before releasing the ARM),
// as the original did; nothing from the disc is compiled in.
//
// Every access goes through the AICA memory views (aica_mem_rd8/16/32, aica_mem_wr8/16/32) at the width the original
// instruction used: AICA registers keep 16 bits per 32-bit slot, a byte store to voice +0x01 fires KYONEX, reading
// 0x2810 clears the loop flag, and the VS2_AICA_TRACE log records the width.
//
// Names follow docs/10-sound-driver.md; each function names the ARM address it reproduces (f_xxxx). Code that never ran
// in the four reference sessions (ANALYSIS section 6.3) is marked UNVERIFIED.
#pragma once
#include <cstdint>

namespace vs2::snd {

// ---------------------------------------------------------------------------------------------------------------
// memory: sound RAM (below 0x800000) and the AICA registers (aica.cpp), at the width the original's instruction used
}  // namespace vs2::snd
namespace vs2 {
bool aica_scu_pending();
uint32_t aica_mem_rd32(uint32_t a);
uint32_t aica_mem_rd16(uint32_t a);
uint32_t aica_mem_rd8(uint32_t a);
void aica_mem_wr32(uint32_t a, uint32_t v);
void aica_mem_wr16(uint32_t a, uint16_t v);
void aica_mem_wr8(uint32_t a, uint8_t v);
}  // namespace vs2
namespace vs2::snd {
}  // namespace vs2::snd
namespace vs2 {
extern uint8_t* g_aram;
extern uint32_t g_aramWinBase, g_aramWinBytes;
// Sound RAM outside the window the DSP thread works in needs no synchronisation: access it directly (what
// aica_mem_* does after aica_aram_access finds nothing to wait for).
inline bool aram_direct(uint32_t a) {
    return a < 0x800000 && (((a & 0x1FFFFF) - g_aramWinBase) & 0x1FFFFF) >= g_aramWinBytes;
}
// True when [a, a + len) is sound RAM entirely outside the DSP window (so it may be read through g_aram directly).
inline bool aram_span_direct(uint32_t a, uint32_t len) {
    if (a + len > 0x200000) return false;
    return g_aramWinBytes == 0 || ((g_aramWinBase - a) & 0x1FFFFF) >= len && ((a - g_aramWinBase) & 0x1FFFFF) >= g_aramWinBytes;
}
}  // namespace vs2
namespace vs2::snd {
inline uint32_t rd8(uint32_t a) { return aram_direct(a) ? g_aram[a & 0x1FFFFF] : aica_mem_rd8(a); }
inline uint32_t rd16(uint32_t a) {   // LDRH: low bit ignored
    if (aram_direct(a)) {
        uint16_t v;
        __builtin_memcpy(&v, g_aram + (a & 0x1FFFFE), 2);
        return v;
    }
    return aica_mem_rd16(a);
}
inline uint32_t rd32w(uint32_t a) {   // aligned word
    if (aram_direct(a)) {
        uint32_t v;
        __builtin_memcpy(&v, g_aram + (a & 0x1FFFFC), 4);
        return v;
    }
    return aica_mem_rd32(a);
}
inline uint32_t rd32(uint32_t a) {   // LDR: an unaligned address rotates the word
    const uint32_t v = rd32w(a & ~3u), s = (a & 3) * 8;
    return s ? (v >> s) | (v << (32 - s)) : v;
}
inline int32_t rds8(uint32_t a) { return (int8_t)rd8(a); }
inline int32_t rds16(uint32_t a) { return (int16_t)rd16(a); }
inline void wr8(uint32_t a, uint32_t v) {
    if (aram_direct(a)) g_aram[a & 0x1FFFFF] = (uint8_t)v;
    else aica_mem_wr8(a, (uint8_t)v);
}
inline void wr16(uint32_t a, uint32_t v) {
    if (aram_direct(a)) {
        const uint16_t w = (uint16_t)v;
        __builtin_memcpy(g_aram + (a & 0x1FFFFE), &w, 2);
    } else
        aica_mem_wr16(a, (uint16_t)v);
}
inline void wr32(uint32_t a, uint32_t v) {
    if (aram_direct(a)) __builtin_memcpy(g_aram + (a & 0x1FFFFC), &v, 4);
    else aica_mem_wr32(a, v);
}   // STR: the low two address bits are ignored

// ---------------------------------------------------------------------------------------------------------------
// fixed addresses (ANALYSIS section 2.1)
constexpr uint32_t kMailbox = 0x40;
constexpr uint32_t kMonitorReq = 0x100;    // 8 x 0x60
constexpr uint32_t kRing = 0x400;          // 64 words, SH-4 -> driver
constexpr uint32_t kSlotMirrorHigh = 0x500;
constexpr uint32_t kG = 0xb200;            // globals
constexpr uint32_t kEventQueue = 0xb400;   // 256 words
constexpr uint32_t kParts = 0xb800;        // 64 x 0x40
constexpr uint32_t kVoices = 0xc800;       // 64 x 0x40
constexpr uint32_t kPartMaps = 0xd800;     // 16 x 0x40
constexpr uint32_t kBankRecs = 0xdc00;     // 16 x 0x20
constexpr uint32_t kMidiOutQueue = 0xde00;
constexpr uint32_t kPauseDesc = 0xdf00;
constexpr uint32_t kPartFreeRing = 0xdf80;
constexpr uint32_t kVoiceFreeRing = 0xdfc0;
constexpr uint32_t kIcs = 0xe000;          // 16 x 0x60
constexpr uint32_t kKeyOnQueue = 0xe600;
constexpr uint32_t kTracks = 0xe650;       // 16 x 0x30
constexpr uint32_t kTrackGlobals = 0xe950;
constexpr uint32_t kAicaVoice = 0x800000;  // + ch * 0x80
constexpr uint32_t kCommon = 0x802800;

inline uint32_t vregs(uint32_t ch) { return kAicaVoice + ch * 0x80; }
inline uint32_t vrec(uint32_t ch) { return kVoices + ch * 0x40; }
inline uint32_t part_rec(uint32_t i) { return kParts + i * 0x40; }
inline uint32_t bank_rec(uint32_t slot) { return kBankRecs + slot * 0x20; }
inline uint32_t track_rec(uint32_t i) { return kTracks + i * 0x30; }
inline uint32_t ics_rec(uint32_t n) { return kIcs + n * 0x60; }

// globals G (0xb200 + off)
inline uint32_t g8(uint32_t off) { return rd8(kG + off); }
inline uint32_t g16(uint32_t off) { return rd16(kG + off); }
inline uint32_t g32(uint32_t off) { return rd32(kG + off); }
inline void sg8(uint32_t off, uint32_t v) { wr8(kG + off, v); }
inline void sg16(uint32_t off, uint32_t v) { wr16(kG + off, v); }
inline void sg32(uint32_t off, uint32_t v) { wr32(kG + off, v); }

// ---------------------------------------------------------------------------------------------------------------
// host-side state (not in sound RAM)
struct HostState {
    bool booted = false;
    bool halted = false;   // the original would spin forever here (start_sequence with no free track, 0x7500)
    uint64_t work = 0;           // events, ring words and register writes
    bool banksChanged = false;   // a bank rebuild or block move finished
};
extern HostState g_host;
void halt(const char* where);

// ---------------------------------------------------------------------------------------------------------------
// sound_driver.cpp: core
bool event_push(uint32_t ev);      // f_28a8: false (and the event dropped) when the queue is full
bool midi_out_push(uint32_t w);    // f_2938: false when the MIDI-out queue is full (UNVERIFIED)

// memory helpers. They are word loops like the originals: memcpy32/memset32 copy bytes when the length is not a
// multiple of 4, and loop (practically) forever on a length of 0, which no caller passes.
void memcpy32(uint32_t src, uint32_t dst, uint32_t n);    // f_2818
void memset32(uint32_t dst, uint32_t n, uint32_t v);       // f_2848
void memmove32(uint32_t& src, uint32_t& dst, uint32_t n);  // f_59ec: backward when src < dst; advances both pointers

// sound_driver_voice.cpp: voices, parts, banks (callable from every module)
// f_1c9c: allocates a voice for an ICS layer (voice_alloc with the SE class): clears its record (64 bytes), appends it
// to the SE list 0xb308, record +0 = flags | 0xc0, +0x16 = ch, +3 = priority, +0x12 = ics_index. Returns false (the
// original's EQ) when no voice could be had; on success ch is set (the original's r6; its r5 = r7 = vrec(ch)).
bool voice_alloc_ics(uint32_t flags, uint32_t priority, uint32_t ics_index, uint32_t& ch);
void voice_free(uint32_t ch);           // f_1c20 (the original's context: sl = vrec(ch), fp = vregs(ch), sb = ch)
void voice_key_off(uint32_t regs);      // f_2b1c: byte regs+1 = (byte & 7) | 0x80 (r0 = vregs(ch))
void voice_silence(uint32_t regs);      // f_2b4c
void keyon_queue(uint32_t ch);          // f_236c: 0xe600[G+0xa2++] = ch
void keyon_flush();                     // f_22b0: one KYONEX for every queued voice (does not reset G+0xa2)
void copy_to_pair();                    // f_3df8: second voice of a stereo pair from G+0x160/0x161 (no-op while
                                        // G+0x161 == 0xff, which is always in the reference sessions)
struct SampleLoc {
    uint32_t addr_lo;   // r0: sample address bits 0..15
    uint32_t addr_hi;   // r1: (location >> 16) & 0x7ff (SA high bits plus the DTPK format bits)
    uint32_t lsa;       // r2
    uint32_t lea;       // r3
};
SampleLoc sample_lookup(uint32_t bank, uint32_t ref, uint32_t offset);  // f_40ec (r0 = bank base, r1, r2)
uint32_t clamp_add(uint32_t a, uint32_t b, uint32_t max);  // f_31e8: clamp(a + b - 0x40, 0 (signed), max (unsigned))
uint32_t clamp_add2(uint32_t a, uint32_t b, uint32_t max);  // f_3204: clamp(a + 2b - 0x80, 0, max)
inline uint32_t pack_nibbles(uint32_t a, uint32_t b) { return ((a & 15) << 4) | (b & 15); }  // f_30a0
inline uint32_t pan_to_dipan(uint32_t x) { return rd8(0x30c4 + (x >> 2)); }  // f_30b4 (image table)
void pair_pan(uint32_t pan, uint32_t level, uint32_t& left, uint32_t& right);  // f_30e4 (r0, r1 -> r0, r1)
// f_2e4c: walks the bank chain for the first loaded bank whose byte [field] == id (field 0x12: effects, table
// bank+[0x38]; 0x11: ICS, table bank+[0x34]). True (NE) with table = bank + offset and slot set; false (EQ) when no
// bank matches or the matching bank's table offset is 0.
bool find_bank_table(uint32_t id, uint32_t field, uint32_t& table, uint32_t& slot);
uint32_t bank_curve(uint32_t bankrec, uint32_t idx);  // f_2d5c: bank + [bank+0x28] + 4 + (idx > last ? 0 : idx)*128

// sound_driver_ics.cpp: ICS engine (0xe000 records)
void ics_command_a5(uint32_t ev);  // A5 events: table 0x5c74 on (ev >> 20) & 7 (0x5c98 .. 0x5e24)
void ics_command_a7(uint32_t ev);  // A7 events: table 0x5c84 (UNVERIFIED)
void ics_set_control(uint32_t ev);  // A6 events, f_5e28
void ics_stop_all();  // f_64e0
void ics_clear(uint32_t rec);  // f_5d68 (r0 = record address)
void ics_forget_voice(uint32_t ch);  // f_678c (a stolen voice leaves its ICS layer)

// sound_driver_seq.cpp: sequencer
void direct_command(uint32_t ev);  // f_6e24 (A0 ring words, A8..AD start sequence; may end in track_parse)
void track_parse();  // f_6990
void track_timer_tick();  // f_68c8 (timer interrupt, once per timer period)

}  // namespace vs2::snd
