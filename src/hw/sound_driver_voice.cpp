// Native sound driver: voice allocation and lists, key-on/off, part pool, bank helpers, pitch / level arithmetic and
// sample lookup (ARM 0x1c20..0x1e14, 0x2278..0x2488, 0x2788..0x3364, 0x3d9c..0x3f2c, 0x40ec..0x4224).
// The original's 0x2adc..0x2b18, 0x2ba0, 0x2d18 and 0x2d30 are never referenced by the image and are not reproduced.
#include <initializer_list>

#include "sound_driver_internal.h"

namespace vs2::snd {

// declared by the note engine / A1..A3 modules (see their NEEDS blocks); defined here
bool voice_alloc(uint32_t cls, uint32_t priority, uint32_t& ch);
void list_append(uint32_t list, uint32_t ch);
void list_unlink(uint32_t list, uint32_t ch);
void voice_to_released(uint32_t ch);
uint32_t apply_pitch_sweep(uint32_t vrec, uint32_t vregs, uint32_t r0);
void voice_key_off_fast(uint32_t regs);
uint32_t event_bank_level(uint32_t ev, uint32_t& bankrec);
uint32_t event_bank_rec(uint32_t ev);
uint32_t event_channel_map(uint32_t ev);
uint32_t resolve_program(uint32_t bankrec, uint32_t part);
void part_reset_controllers(uint32_t part);
uint32_t sdiv(uint32_t num, uint32_t den);
uint32_t env_scale_add(uint32_t base, uint32_t amount, uint32_t depth, uint32_t max);
uint32_t cutoff_to_flv(uint32_t x);
uint32_t level_to_tl(uint32_t x);
uint32_t pitch_to_octfns(uint32_t offset);
uint32_t octfns_add(uint32_t octfns, uint32_t base);
uint32_t part_bank_level(uint32_t bankrec, uint32_t part);
uint32_t bend_cents(uint32_t bend, uint32_t up, uint32_t down);
uint32_t random_pitch(uint32_t depth);
void stereo_pair(uint32_t part, uint32_t zone);
bool steal_lowest_prio(uint32_t priority, uint32_t& ch);   // sound_driver_notes.cpp (f_1e14)
// used by the core
bool free_ring_pop(uint32_t& ch);
void free_ring_push(uint32_t ch);
bool part_alloc(uint32_t& index);
void part_free(uint32_t index);
void voices_init();
void all_voices_write_byte(uint32_t value, uint32_t off);

namespace {
constexpr uint32_t kListMusic = 0xb304;      // {u8 count, u8 head, u8 tail}
constexpr uint32_t kListSe = 0xb308;
constexpr uint32_t kListReleased = 0xb30c;
constexpr uint32_t kNil = 0xff;

// voice record fields
constexpr uint32_t kVFlags = 0x00;
constexpr uint32_t kVNextInGroup = 0x08;
constexpr uint32_t kVPrev = 0x10;
constexpr uint32_t kVNext = 0x11;
constexpr uint32_t kVIcs = 0x12;
constexpr uint32_t kVPan = 0x14;
constexpr uint32_t kVCh = 0x16;
constexpr uint32_t kVPartner = 0x17;
constexpr uint32_t kVCents = 0x18;
constexpr uint32_t kVSweepOn = 0x20;
constexpr uint32_t kVSweep = 0x30;
constexpr uint32_t kVIcsLayer = 0x3c;

// f_2d80 list_of_voice (r0 = vrec): the list a voice is on, from its flags.
uint32_t list_of_voice(uint32_t rec) {
    const uint32_t f = rd8(rec + kVFlags);
    if (f & 0x40) return kListSe;
    if (!(f & 0x20)) return kListMusic;
    return kListReleased;
}

// f_1dc4 steal_released: the head of the released list, else the head of the music list (unlinked from it).
bool steal_released(uint32_t& ch) {
    if (g8(0x10c) != 0) {
        ch = g8(0x10d);
        list_unlink(kListReleased, ch);
        return true;
    }
    if (g8(0x104) != 0) {
        ch = g8(0x105);
        list_unlink(kListMusic, ch);
        return true;
    }
    return false;
}

// f_3110: two bytes of the pan pair table 0x3128 (image).
void pair_pan_table(uint32_t pan, uint32_t& a, uint32_t& b) {
    const uint32_t p = 0x3128 + pan * 2;
    a = rd8(p);
    b = rd8(p + 1);
}

// f_41d4 bank_alias (r0 = bank base): bank +0x50 bit 31 names another bank (by its +4 word) to take the samples from.
// UNVERIFIED: never ran in the reference sessions (bit 31 was always clear, so the bank itself is returned).
uint32_t bank_alias(uint32_t bank) {
    const uint32_t a = rd32(bank + 0x50);
    if (!(a & 0x80000000u)) return bank;
    if (g8(0x00) == 1) return rd32(bank + 0x54);
    // f_2eb8: first bank record whose bank's word +4 equals the alias id
    const uint32_t id = a & 0x7fffffffu;
    uint32_t found = bank;
    for (uint32_t s = 0; s < 16; ++s) {
        const uint32_t base = rd32(bank_rec(s));
        if (base != 0 && rd32(base + 4) == id) {
            found = rd32(bank_rec(s));
            break;
        }
    }
    wr32(bank + 0x54, found);
    sg8(0x00, 1);
    return found;
}

// f_41a8: the loop / end adjustment for a start offset, scaled by the sample format (DTPK bits 23..24).
// UNVERIFIED: never ran in the reference sessions.
uint32_t offset_scale(uint32_t loc, uint32_t offset) {
    const uint32_t fmt = (loc & 0x1800000u) >> 23;
    if (fmt == 0) return offset << 1;
    if (fmt == 1) return offset;
    return offset >> 1;
}
}  // namespace

// ---------------------------------------------------------------------------------------------------------------
// memory helpers
void memcpy32(uint32_t src, uint32_t dst, uint32_t n) {   // f_2818
    if (n & 3) {
        do {
            wr8(dst++, rd8(src++));
        } while (--n != 0);
        return;
    }
    do {
        wr32(dst, rd32(src));
        src += 4;
        dst += 4;
    } while ((n -= 4) != 0);
}

void memset32(uint32_t dst, uint32_t n, uint32_t v) {   // f_2848
    if (n & 3) {
        do {
            wr8(dst++, v);
        } while (--n != 0);
        return;
    }
    do {
        wr32(dst, v);
        dst += 4;
    } while ((n -= 4) != 0);
}

void memmove32(uint32_t& src, uint32_t& dst, uint32_t n) {   // f_59ec (unrolled by 32 words in the original)
    const bool back = src < dst;
    while (n != 0) {
        const uint32_t chunk = n >= 0x80 ? 0x80 : n;
        for (uint32_t i = 0; i < chunk; i += 4) {
            wr32(dst, rd32(src));
            if (back) {
                src -= 4;
                dst -= 4;
            } else {
                src += 4;
                dst += 4;
            }
        }
        n -= chunk;
    }
}

// ---------------------------------------------------------------------------------------------------------------
// voice pool
bool free_ring_pop(uint32_t& ch) {   // f_2c58
    const uint32_t used = g8(0x100);
    if (used == 0x40) return false;
    sg8(0x100, used + 1);
    const uint32_t rdi = g8(0x102);
    ch = rd8(kVoiceFreeRing + rdi);
    wr8(kVoiceFreeRing + rdi, 0xff);
    sg8(0x102, (rdi + 1) & 0x3f);
    return true;
}

void free_ring_push(uint32_t ch) {   // f_2c94
    const uint32_t wri = g8(0x101);
    wr8(kVoiceFreeRing + wri, ch);
    sg8(0x101, (wri + 1) & 0x3f);
    sg8(0x100, g8(0x100) - 1);
}

bool part_alloc(uint32_t& index) {   // f_2a84 (returns the ring byte even when the pool is full, as r0)
    const uint32_t used = g8(0x0c), rdi = g8(0x0e);
    index = rd8(kPartFreeRing + rdi);
    if (used == 0x40) return false;
    sg8(0x0e, (rdi + 1) & 0x3f);
    sg8(0x0c, used + 1);
    return true;
}

void part_free(uint32_t index) {   // f_2ab4
    const uint32_t used = g8(0x0c), wri = g8(0x0f);
    wr8(kPartFreeRing + wri, index);
    sg8(0x0f, (wri + 1) & 0x3f);
    sg8(0x0c, used - 1);
}

// f_2384 list_append (r6 = ch, r7 = list)
void list_append(uint32_t list, uint32_t ch) {
    const uint32_t rec = vrec(ch);
    const uint32_t count = rd8(list);
    wr8(list, count + 1);
    if (count != 0) {
        const uint32_t tail = rd8(list + 2);
        wr8(rec + kVNext, kNil);
        wr8(rec + kVPrev, tail);
        wr8(vrec(tail) + kVNext, ch);
        wr8(list + 2, ch);
    } else {
        wr8(rec + kVPrev, kNil);
        wr8(rec + kVNext, kNil);
        wr8(list + 1, ch);
        wr8(list + 2, ch);
    }
}

// f_23f4 list_unlink (r6 = ch, r7 = list). The last voice leaves head / tail as they were.
void list_unlink(uint32_t list, uint32_t ch) {
    const uint32_t count = (rd8(list) - 1) & 0xff;
    wr8(list, count);
    if (count == 0) return;
    const uint32_t rec = vrec(ch);
    const uint32_t prev = rd8(rec + kVPrev), next = rd8(rec + kVNext);
    const uint32_t prevRec = vrec(prev), nextRec = vrec(next);
    if (rd8(list + 1) == ch) {
        wr8(nextRec + kVPrev, kNil);
        wr8(list + 1, next);
    } else if (rd8(list + 2) == ch) {
        wr8(prevRec + kVNext, kNil);
        wr8(list + 2, prev);
    } else {
        wr8(prevRec + kVNext, next);
        wr8(nextRec + kVPrev, prev);
    }
}

// f_2278 voice_to_released (sl = vrec, sb = ch)
void voice_to_released(uint32_t ch) {
    if (rd8(vrec(ch) + kVFlags) & 0x40) return;
    list_unlink(kListMusic, ch);
    list_append(kListReleased, ch);
}

// f_1d20 voice_alloc (r0 = class, r1 = priority): see the note engine's contract.
bool voice_alloc(uint32_t cls, uint32_t priority, uint32_t& ch) {
    bool stolen;
    if ((cls & 1) && g8(0x108) >= g8(0x114)) {
        if (!steal_lowest_prio(priority, ch)) return false;   // UNVERIFIED: never ran in the reference sessions
        stolen = true;
    } else if (free_ring_pop(ch)) {
        return true;
    } else {
        if (!steal_released(ch)) return false;
        stolen = true;
    }
    if (stolen) {
        voice_silence(vregs(ch));
        ics_forget_voice(ch);
    }
    return true;
}

bool voice_alloc_ics(uint32_t flags, uint32_t priority, uint32_t ics_index, uint32_t& ch) {   // f_1c9c
    if (!voice_alloc(1, priority, ch)) return false;
    const uint32_t rec = vrec(ch);
    memset32(rec, 0x40, 0);
    list_append(kListSe, ch);
    wr8(rec + kVFlags, flags | 0xc0);
    wr8(rec + kVCh, ch);
    wr8(rec + 3, priority);
    wr8(rec + kVIcs, ics_index);
    return true;
}

void voice_free(uint32_t ch) {   // f_1c20
    const uint32_t rec = vrec(ch);
    const uint32_t f = rd8(rec + kVFlags);
    if (!(f & 0x80)) return;
    if ((f & 0xc) == 0xc) {
        const uint32_t layer = rd32(rec + kVIcsLayer);
        if (layer != 0) wr32(layer, 0xffff0000u);   // detach the ICS layer
    }
    voice_silence(vregs(ch));
    list_unlink(list_of_voice(rec), ch);
    wr8(rec + kVFlags, 0);
    free_ring_push(ch);
}

// ---------------------------------------------------------------------------------------------------------------
// AICA voice registers
void voice_key_off(uint32_t regs) { wr8(regs + 1, (rd8(regs + 1) & 7) | 0x80); }   // f_2b1c

void voice_key_off_fast(uint32_t regs) {   // f_2b30: RR = 0x1f, then key off
    wr32(regs + 0x14, rd32(regs + 0x14) | 0x1f);
    voice_key_off(regs);
}

void voice_silence(uint32_t regs) {   // f_2b4c
    wr8(regs + 0x29, 0xff);
    wr8(regs + 0x28, 0x20);
    wr32(regs + 0x40, 0x1f1f);
    wr32(regs + 0x44, 0x1f1f);
    wr32(regs + 0x14, 0x3c1f);
    wr8(regs + 1, 0x80);
    for (uint32_t off : {0x00u, 0x04u, 0x08u, 0x0cu, 0x18u, 0x1cu, 0x20u, 0x24u}) wr32(regs + off, 0);
}

void all_voices_write_byte(uint32_t value, uint32_t off) {   // f_2bbc
    for (uint32_t ch = 0; ch < 64; ++ch) wr8(vregs(ch) + off, value);
}

void voices_init() {   // f_2bd8 / f_2bfc
    for (uint32_t ch = 0; ch < 64; ++ch) {
        const uint32_t r = vregs(ch);
        wr32(r + 0x00, 0x8000);
        wr32(r + 0x28, 0xff04);
        for (uint32_t off = 0x2c; off <= 0x3c; off += 4) wr32(r + off, 0x1ff7);
        for (uint32_t off : {0x04u, 0x08u, 0x0cu, 0x18u, 0x1cu, 0x20u, 0x24u, 0x40u, 0x44u, 0x10u, 0x14u})
            wr32(r + off, 0);
    }
}

void keyon_queue(uint32_t ch) {   // f_236c
    const uint32_t n = g8(0xa2);
    wr8(kKeyOnQueue + n, ch);
    sg8(0xa2, n + 1);
}

// f_22b0: links the queued voices (+8 = next ch), sets KYONB on each and clears LFORE, then one KYONEX on the last.
void keyon_flush() {
    const uint32_t n = g8(0xa2);
    if (n == 0) return;
    wr8(kKeyOnQueue + n, 0xff);
    uint32_t q = kKeyOnQueue, regs = 0;
    for (;;) {
        const uint32_t ch = rd8(q++);
        if (ch == 0xff) break;
        regs = vregs(ch);
        wr8(vrec(ch) + kVNextInGroup, rd8(q));
        wr8(regs + 1, rd8(regs + 1) | 0x40);
        const uint32_t lfo = rd8(regs + 0x1d);
        if (lfo & 0x80) wr8(regs + 0x1d, lfo & 0x7f);
    }
    wr8(regs + 1, rd8(regs + 1) | 0xc0);
}

// f_232c (r6 = vrec, r7 = vregs)
uint32_t apply_pitch_sweep(uint32_t rec, uint32_t regs, uint32_t r0) {
    const uint32_t on = rd8(rec + kVSweepOn);
    if (!(on & 1)) return r0;
    r0 = pitch_to_octfns((rd32(rec + kVCents) + rd32(rec + kVSweep)) & ~3u);
    wr32(regs + 0x18, r0);
    if (rd32(rec + kVSweep) == 0) wr8(rec + kVSweepOn, on & 0xfe);
    return r0;
}

// ---------------------------------------------------------------------------------------------------------------
// banks and parts
uint32_t event_bank_level(uint32_t ev, uint32_t& bankrec) {   // f_2cbc
    bankrec = kBankRecs + (ev & 0xf) * 0x20;
    return (ev >> 8) & 0x7f;
}
uint32_t event_bank_rec(uint32_t ev) { return kBankRecs + (ev & 0xf) * 0x20; }   // f_2ce0
uint32_t event_channel_map(uint32_t ev) {                                         // f_2cf4
    return kPartMaps + (ev & 0xf) * 0x40 + ((ev >> 24) & 0xf) * 4;
}

uint32_t bank_curve(uint32_t bankrec, uint32_t idx) {   // f_2d5c
    const uint32_t bank = rd32(bankrec);
    uint32_t t = rd32(bank + 0x28) + bank;
    const uint32_t last = rd32(t);
    t += 4;
    if (idx > last) idx = 0;
    return (idx << 7) + t;
}

// f_2dac resolve_program (r0 = bankrec, r1 = combination entry)
uint32_t resolve_program(uint32_t bankrec, uint32_t entry) {
    if (rd8(entry) & 2) {
        const uint32_t bank = rd32(bankrec);
        const uint32_t off = rd32(bank + 0x30);
        return off == 0 ? 0 : off + bank;
    }
    const uint32_t bank = rd32(bankrec);
    uint32_t t = rd32(bank + 0x24) + bank;
    uint32_t i = rd8(entry + 2);
    if (i > rd8(t)) return 0;
    uint32_t off = rd32(t + i * 2 + 2) & 0xffff;
    if (off == 0) return 0;
    t += off;
    i = rd8(entry + 3);
    if (i > rd8(t)) return 0;
    off = rd32(t + i * 2 + 2) & 0xffff;
    if (off == 0) return 0;
    return off + t;
}

bool find_bank_table(uint32_t id, uint32_t field, uint32_t& table, uint32_t& slot) {   // f_2e4c
    uint32_t bank = g32(0x80);
    for (uint32_t s = 0; s < 16; ++s) {
        if (rd32(kG + 0x40 + s * 4) == 0xffffffffu) continue;
        if (rd8(bank + field) == id) {
            const uint32_t off = rd32(bank + (field == 0x12 ? 0x38 : 0x34));
            if (off == 0) return false;
            table = bank + off;
            slot = s;
            return true;
        }
        bank += rd32(bank + 8);
    }
    return false;
}

// f_2ef8 part_reset_controllers; f_2f90 zeroes bytes +0x2a/+0x2b of each split inside the bank data.
void part_reset_controllers(uint32_t part) {
    for (uint32_t off : {0x13u, 0x14u, 0x15u, 0x16u, 0x24u, 0x26u}) wr8(part + off, 0);
    wr8(part + 0x25, 0xff);
    wr32(part + 0x28, 0xffffffffu);
    wr8(part + 0x12, 0x40);
    wr8(part + 0x26, 0x3c);
    const uint32_t prog = rd32(part + 4);
    if (prog == 0) return;
    for (uint32_t off : {8u, 0xau, 0xcu, 0xeu}) {
        const uint32_t s = rd32(prog + off) & 0xffff;
        if (s != 0) {
            wr8(prog + s + 0x2a, 0);
            wr8(prog + s + 0x2b, 0);
        }
    }
}

uint32_t part_bank_level(uint32_t bankrec, uint32_t part) {   // f_3210
    uint32_t a = rd8(bankrec + 0x14), b = rd8(bankrec + 0x16);
    if (rd8(part) & 1) {
        a = rd8(bankrec + 0x15);
        b = rd8(bankrec + 0x17);
    }
    return clamp_add2(a, b, 0x7f);
}

// ---------------------------------------------------------------------------------------------------------------
// arithmetic
// f_2fb0: signed quotient (the divisor is used unsigned). UNVERIFIED: never ran in the reference sessions.
uint32_t sdiv(uint32_t num, uint32_t den) {
    if (!(num & 0x80000000u)) return den ? num / den : 0xffffffffu;
    const uint32_t q = den ? (0u - num) / den : 0xffffffffu;
    return ~(q - 1);
}

uint32_t env_scale_add(uint32_t base, uint32_t amount, uint32_t depth, uint32_t max) {   // f_3014
    if (depth) depth += 1;
    if (!(amount & 0x80)) {
        if (amount) amount += 1;
        uint32_t r = (max * amount) >> 7;
        r = (depth * r) >> 7;
        base += r;
        return base > max ? max : base;
    }
    int32_t a = (int8_t)(amount & 0xff);
    a = (int32_t)(max * (uint32_t)a) >> 7;
    a = (int32_t)(depth * (uint32_t)a) >> 7;
    const int32_t r = (int32_t)(base + (uint32_t)a);
    return r < 0 ? 0 : (uint32_t)r;
}

uint32_t cutoff_to_flv(uint32_t x) {   // f_3070. UNVERIFIED: never ran in the reference sessions.
    uint32_t r = (x * 0x11f7) >> 7;
    if (r > 0x11f7) r = 0x11f7;
    return r + 0xe00;
}

uint32_t level_to_tl(uint32_t x) { return rd8(0x75d0 + x) ^ 0xff; }   // f_3090. UNVERIFIED (never ran)

// f_30e4 pair_pan. UNVERIFIED: never ran in the reference sessions.
void pair_pan(uint32_t pan, uint32_t level, uint32_t& left, uint32_t& right) {
    uint32_t a, b;
    pair_pan_table(pan, a, b);
    left = ((level * a) >> 8) ^ 0xff;
    right = ((level * b) >> 8) ^ 0xff;
}

// f_3168 cents_to_octfns. The FNS table 0x77d4 is read with a rotating word load at cents/2 (an odd address for
// cents % 4 >= 2, as in the original); negative values index back from 0x7dd4, whose 0x0800 sentinel carries into OCT.
uint32_t pitch_to_octfns(uint32_t x) {
    uint32_t oct = 0, table;
    if ((int32_t)x < 0) {
        oct = 0xffffffffu;
        int32_t v = (int32_t)x;
        for (;;) {
            const bool le = v <= -0xc00, lt = v < -0xc00;
            if (le) {
                v += 0xc00;
                oct -= 1;
            }
            if (!lt) break;
        }
        x = (uint32_t)(v >> 1);
        table = 0x7dd4;
    } else {
        for (;;) {
            const bool hs = x >= 0xc00, hi = x > 0xc00;
            if (hs) {
                x -= 0xc00;
                oct += 1;
            }
            if (!hi) break;
        }
        x >>= 1;
        table = 0x77d4;
    }
    return (rd32(table + x) & 0xffff) + ((oct & 0xf) << 11);
}

uint32_t octfns_add(uint32_t octfns, uint32_t base) {   // f_31d0. UNVERIFIED: never ran in the reference sessions.
    uint32_t r = octfns + base;
    if (r & 0x400) r = (r + 0x800) & 0x7bff;
    return r;
}

uint32_t clamp_add(uint32_t a, uint32_t b, uint32_t max) {   // f_31e8 (f_31ec)
    uint32_t r = a + (b - 0x40);
    if ((int32_t)r < 0) r = 0;
    return r > max ? max : r;
}
uint32_t clamp_add2(uint32_t a, uint32_t b, uint32_t max) {   // f_3204
    uint32_t r = a + ((b << 1) - 0x80);
    if ((int32_t)r < 0) r = 0;
    return r > max ? max : r;
}

uint32_t bend_cents(uint32_t bend, uint32_t up, uint32_t down) {   // f_324c
    int32_t d = (int32_t)(bend - 0x40);
    if (d == 0) return 0;
    uint32_t range;
    if (d > 0) {
        d += 1;
        range = up << 8;
    } else {
        range = down << 8;
    }
    return (uint32_t)((int32_t)(range * (uint32_t)d) >> 6);
}

// f_3270 random pitch: depth * (a pseudo-random byte) from the image code bytes at 0x510 + G+0x3c and the voice 0
// register at 0x810004 (read through the AICA mirror). UNVERIFIED: never ran in the reference sessions.
uint32_t random_pitch(uint32_t depth) {
    const int32_t scaled = (int32_t)(depth * 0x600) >> 8;
    // f_32a8
    uint32_t idx = g32(0x3c);
    const uint32_t w = rd32(idx + 0x510);
    idx += 4;
    if (idx == 0x4000) idx = 0;
    sg32(0x3c, idx);
    uint32_t a = (w >> 16) & 0xff, b = (w >> 8) & 0xff, c = w & 0xff;
    if (a == 0) a = 0x27;
    if (b == 0) b = 0x11;
    if (c == 0) c = 0x2f;
    const uint32_t m = rd32(0x810004) & 0xff;
    uint32_t r = c * a;
    r = b * r;
    r = m * r;
    const int32_t rnd = (int32_t)(((r >> 12) & 0xff) << 24) >> 24;
    return (uint32_t)((int32_t)((uint32_t)rnd * (uint32_t)scaled) >> 7) & ~3u;
}

// ---------------------------------------------------------------------------------------------------------------
// stereo pairs (G+0x161 is 0xff for every sample of the reference sessions, so the second voice never existed)

// f_3d9c stereo_pair (fp = part, r8 = zone; G+0x170 = sample entry)
void stereo_pair(uint32_t part, uint32_t zone) {
    const uint32_t entry = g32(0x170);
    if (!(rd8(entry + 8) & 0x80)) return;
    // UNVERIFIED: never ran in the reference sessions.
    uint32_t ch;
    if (!voice_alloc(rd8(part), rd8(zone + 0x24) + 0x80, ch)) return;
    sg8(0x161, ch);
    list_append((rd8(part) & 1) ? kListSe : kListMusic, ch);
    copy_to_pair();
}

void copy_to_pair() {   // f_3df8
    const uint32_t ch1 = g8(0x160), ch2 = g8(0x161);
    if (ch2 == 0xff) return;
    // UNVERIFIED: never ran in the reference sessions.
    const uint32_t rec1 = vrec(ch1), regs1 = vregs(ch1), rec2 = vrec(ch2), regs2 = vregs(ch2);
    const uint32_t entry = g32(0x170);
    const uint32_t prev = rd8(rec2 + kVPrev), next = rd8(rec2 + kVNext);
    memcpy32(rec1, rec2, 0x40);
    wr8(rec2 + kVPrev, prev);
    wr8(rec2 + kVNext, next);
    memcpy32(regs1, regs2, 0x48);
    wr8(rec1 + kVPartner, g8(0x161));
    wr8(rec2 + kVPartner, 0xfe);
    wr8(rec2 + kVCh, g8(0x161));
    // f_3f0c: the second sample starts entry+0xc bytes after the first
    const uint32_t lo = rd32(regs1 + 4), hi = rd32(regs1 + 0), delta = rd32(entry + 0xc);
    const uint32_t loc = ((hi << 16) | lo) + delta;
    wr32(regs2 + 4, loc & 0xffff);
    wr32(regs2 + 0, loc >> 16);
    wr8(regs1 + 0x24, 0x1f);
    wr8(regs2 + 0x24, 0x0f);
    uint32_t l, r;
    pair_pan(g8(0x165), g8(0x164), l, r);
    wr8(regs1 + 0x29, l);
    wr8(regs2 + 0x29, r);
    keyon_queue(g8(0x161));
}

// ---------------------------------------------------------------------------------------------------------------
// f_40ec sample_lookup (r0 = bank base, r1 = sample reference, r2 = start offset)
SampleLoc sample_lookup(uint32_t bank, uint32_t ref, uint32_t offset) {
    bank = bank_alias(bank);
    const uint32_t table = rd32(bank + 0x3c) + bank;
    uint32_t entry, loc;
    if (ref < 0x100) {   // built-in samples of the image. UNVERIFIED: never ran in the reference sessions.
        entry = 0x7ddc + (ref << 4);
        loc = rd32(entry);
    } else {
        entry = ((ref - 0x100) << 4) + 4 + table;
        loc = rd32(entry) + bank;
    }
    sg32(0x120, entry);
    uint32_t lsa = rd32(entry + 4) & 0xffff;
    uint32_t lea = rd32(entry + 6) & 0xffff;
    if (offset != 0) {   // UNVERIFIED: never ran in the reference sessions.
        loc += offset_scale(loc, offset);
        if (loc & 0x2000000u) {
            if (lsa != 0) {
                lsa -= offset;
                lea -= offset;
            }
        } else {
            lea -= offset;
        }
    }
    return {loc & 0xffff, (loc >> 16) & 0x7ff, lsa, lea};
}

}  // namespace vs2::snd
