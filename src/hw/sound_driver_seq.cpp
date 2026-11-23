// Native sound driver: the sequencer (track players), ARM range 0x68c8..0x75ac of SNDDRV.BIN.
//
// Sixteen track records at 0xe650 + i*0x30 play sequence streams found through the bank headers: the timer
// interrupt advances their 16.16 wait counters and fades (f_68c8), the main loop parses every track whose wait has
// run out (f_6990), and the SH-4 ring starts, stops, pauses and fades them (f_6e24). See ANALYSIS section 2.6.
//
// Register r3 in the parser holds the track's output-flag byte, and the MIDI-out push (f_2938) leaves it at 0xde00
// (its queue base) without restoring it; the code after such a push keeps using r3. That is reproduced through the
// `r3` variables passed by reference below. MIDI out never ran in the reference sessions.
#include "sound_driver_internal.h"

namespace vs2::snd {

void track_clock_resync();  // f_6970 (called from the MIDI-in parser at 0x0f1c); not declared in the header

namespace {

// track record fields (0xe650 + i*0x30)
constexpr uint32_t kTrFlags = 0x00;      // u8: 0x80 running, 0x01 paused, 0x20 waiting for sync, 0x02 fading, ...
constexpr uint32_t kTrOut = 0x01;        // u8: output flags (= header byte 0)
constexpr uint32_t kTrPort = 0x02;       // u8: port (bank index)
constexpr uint32_t kTrRunning = 0x03;    // u8: running status
constexpr uint32_t kTrStep = 0x04;       // u32: 16.16 step subtracted from the wait every timer period
constexpr uint32_t kTrStartId = 0x08;    // u32: ev & 0x0fffffff
constexpr uint32_t kTrSegBase = 0x0c;    // u32: segment base
constexpr uint32_t kTrSegList = 0x10;    // u32: segment-list pointer, 0xff000000 = none
constexpr uint32_t kTrWait = 0x14;       // u32: 16.16 wait
constexpr uint32_t kTrData = 0x18;       // u32: data pointer
constexpr uint32_t kTrLevel = 0x1c;      // u32: level 0..0x7f0000
constexpr uint32_t kTrFadeRate = 0x20;   // u32: added to the level every timer period while flag 0x02
constexpr uint32_t kTrLastLevel = 0x24;  // u32: last level sent
constexpr uint32_t kTrGroup = 0x28;      // u8
constexpr uint32_t kTrSync = 0x29;       // u8: sync threshold

constexpr uint32_t kNumTracks = 16;
constexpr uint32_t kTrackSize = 0x30;

// track globals (0xe950)
constexpr uint32_t kTgFadeInPort = kTrackGlobals + 0x0;  // u8: port of an armed fade-in
constexpr uint32_t kTgFadeInRate = kTrackGlobals + 0x4;  // u32: armed fade-in rate, 0 = none
constexpr uint32_t kTgSkip = kTrackGlobals + 0x8;        // s32: >0 skip timer periods, <0 run two passes
constexpr uint32_t kTgTicks = kTrackGlobals + 0xc;       // u32: timer periods counted

constexpr uint32_t kLevelEvent = 0xa01c0000;    // A0 1C level port: bank level byte +6 (literal at 0x6c80)
constexpr uint32_t kFadeRateTable = 0x7190;     // u16 x 128 in the driver image
constexpr uint32_t kStopIndexTable = 0x6ec4;    // u8 x 0x1a in the driver image: d2 -> stop handler, 0xff = none
constexpr uint32_t kEmptyStream = 0x75ac;       // 0xffffffff word in the driver image: an immediate segment end
constexpr uint32_t kGMetaWord = 0x1b0;          // G+0x1b0 (0xb3b0), written by the A0 24 meta event
constexpr uint32_t kSegListNone = 0xff000000;

// The output of one event, as at 0x6ae0..0x6b04 (also 0x6b98.., 0x6bec..; 0x69ec.. tests r5 instead): push it to the
// event queue when r3 & 0x40 and to MIDI out when r3 & 0x20. f_2938 returns with r3 = 0xde00.
void emit(uint32_t ev, uint32_t& r3) {
    if (r3 & 0x40) (void)event_push(ev);
    if (r3 & 0x20) {
        // UNVERIFIED: never ran in the reference sessions (MIDI out)
        (void)midi_out_push(ev);
        r3 = kMidiOutQueue;  // f_2938 clobbers r3
    }
}

// f_6dd8 track_kill_linked (r8 = t): clears every other track with flags 0x80 and 0x20 in the same group.
void track_kill_linked(uint32_t t) {
    const uint32_t group = rd8(t + kTrGroup);
    for (uint32_t i = 0; i < kNumTracks; ++i) {
        const uint32_t o = track_rec(i);
        if (o == t) continue;
        const uint32_t f = rd8(o + kTrFlags);
        if (!(f & 0x80) || !(f & 0x20)) continue;
        if (rd8(o + kTrGroup) != group) continue;
        wr8(o + kTrFlags, 0);
    }
}

// 0x6c3c..0x6c4c: f_6dd8, then this track's flags = 0.
void end_track(uint32_t t) {
    track_kill_linked(t);
    wr8(t + kTrFlags, 0);
}

// f_6c84 track_meta_A0 (r8 = t, r0 = ev, r3 = output flags): an A0 event met inside a stream or a segment list.
// Returns the Z flag inverted: true (NE, `movs sl,#1`) when a sync released another track, and the caller then
// clears this track without pushing the event. ev and r3 are modified in place, as the caller keeps using them.
bool track_meta_A0(uint32_t t, uint32_t& ev, uint32_t& r3) {
    ev |= 0x80;  // 0x6c84 orreq: both callers (0x6ad8, 0x6b90) enter with EQ from `cmp #0xa0`
    const uint32_t d1 = (ev >> 16) & 0x7f;
    if (d1 == 0) {
        // 0x6d5c: d2 = 0x0c/0x0d/0x0e ORs 0x40/0x20/0x60 into the output flags (jump table 0x6dcc)
        const int32_t sel = (int32_t)((ev >> 8) & 0x7f) - 0xc;
        if (sel < 0 || (uint32_t)sel >= 3) return false;
        // UNVERIFIED: never ran in the reference sessions (0x6d80 / 0x6d8c / 0x6d98)
        switch (sel) {
            case 0:  // 0x6d80
                r3 |= 0x40;
                break;
            case 1:  // 0x6d8c
                r3 |= 0x20;
                break;
            default:  // 0x6d98
                r3 |= 0x60;
                break;
        }
        wr8(t + kTrOut, r3);
        return false;
    }
    if (d1 == 0x24) {
        // 0x6da4: [0xb3b0] = d2 & 0x7f unless already set
        // UNVERIFIED: never ran in the reference sessions
        if (g32(kGMetaWord) == 0) sg32(kGMetaWord, (ev >> 8) & 0x7f);
        return false;
    }
    if (d1 != 0x20) return false;
    // 0x6ca4: sync. Release the waiting tracks of this group whose threshold is >= d2.
    const uint32_t need = (ev >> 8) & 0xff;
    if (need == 0) return false;
    // UNVERIFIED: never ran in the reference sessions (the loop 0x6cc0..0x6d58)
    const uint32_t group = rd8(t + kTrGroup);
    bool released = false;  // r3 bit 31, set at 0x6d38 and cleared again at 0x6d50
    for (uint32_t i = 0; i < kNumTracks; ++i) {
        const uint32_t o = track_rec(i);
        if (o == t) continue;
        const uint32_t f = rd8(o + kTrFlags);
        if (!(f & 0x80) || !(f & 0x20)) continue;
        if (rd8(o + kTrGroup) != group) continue;
        if (need > rd8(o + kTrSync)) continue;  // bhi: unsigned
        wr8(o + kTrFlags, f & ~0x20u);          // cleared before the matching below
        const uint32_t oout = rd8(o + kTrOut);
        if (r3 & 0x80) {
            // 0x6d20: direct streams match on the exclusive bits
            if (!(oout & 0x80)) continue;
            if ((oout & 0x1f) != (r3 & 0x1f)) continue;
        } else {
            if (oout & 0x80) continue;
            if (rd8(o + kTrPort) != rd8(t + kTrPort)) continue;
        }
        released = true;
    }
    return released;
}

// One track of f_6990 (r8 = t).
void parse_track(uint32_t t) {
    uint32_t r3 = rd8(t + kTrFlags);
    if (r3 == 0) return;
    if (r3 & 0x21) return;  // paused or waiting for sync
    if (r3 & 2) {
        // 0x69bc: fading; send the level when its integer part changed
        const uint32_t level = rd32(t + kTrLevel) & 0x7f0000;
        if (level != rd32(t + kTrLastLevel)) {
            wr32(t + kTrLastLevel, level);
            const uint32_t ev = kLevelEvent | (level >> 8) | rd8(t + kTrPort);
            const uint32_t out = rd8(t + kTrOut);  // r5
            if (out & 0x40) (void)event_push(ev);
            if (out & 0x20) {
                // UNVERIFIED: never ran in the reference sessions (MIDI out)
                (void)midi_out_push(ev);
                r3 = kMidiOutQueue;  // f_2938 clobbers r3: the store at 0x6a24 then writes flags = 0x00
            }
            if (level == 0) {  // 0x6a18
                end_track(t);
                return;
            }
            if (level == 0x7f0000) {  // 0x6a1c: fade-in complete
                r3 &= ~6u;
                wr8(t + kTrFlags, r3);
            }
        }
    }
    // 0x6a28
    if (g_trackHook) g_trackHook(16 + (t - kTracks) / kTrackSize);   // shadow oracle: before the wait is read
    r3 = rd8(t + kTrOut);
    if (((int32_t)rd32(t + kTrWait) >> 16) > 0) return;
    uint32_t p = rd32(t + kTrData);  // r4
    for (;;) {
        // 0x6a40
        uint32_t status = rd8(p);  // r5
        if (status == 0xff) {
            // 0x6b3c: segment end; walk the segment list
            uint32_t list = rd32(t + kTrSegList);  // r4
            if (list == kSegListNone) {
                end_track(t);
                return;
            }
            for (;;) {
                // 0x6b48
                const uint32_t w = rd32(list);
                list += 4;
                const uint32_t kind = w >> 24;
                const uint32_t off = w & 0xffffff;
                if (kind == 0) {
                    // next segment at base + off
                    wr32(t + kTrSegList, list);
                    p = off + rd32(t + kTrSegBase);
                    break;
                }
                if (kind == 0x80) {
                    // 0x6b74: emit (word << 8) | port
                    uint32_t ev = rd8(t + kTrPort) | (off << 8);
                    if ((ev >> 24) == 0xa0 && track_meta_A0(t, ev, r3)) {
                        wr8(t + kTrFlags, 0);  // 0x6c48
                        return;
                    }
                    // UNVERIFIED: never ran in the reference sessions for a non-A0 word (0x6b98)
                    emit(ev, r3);
                    // 0x6bc0: a pending level message (flags 0x08: fade-in from 0, flags 0x10: full level)
                    uint32_t f = rd8(t + kTrFlags);
                    if (f & 0x18) {
                        uint32_t lev = kLevelEvent;
                        if (f & 8) {
                            f ^= 0xa;  // UNVERIFIED: never ran in the reference sessions (fade-in)
                        } else {
                            f ^= 0x10;
                            lev |= 0x7f00;
                        }
                        wr8(t + kTrFlags, f);
                        lev |= rd8(t + kTrPort);
                        emit(lev, r3);
                    }
                    continue;
                }
                // 0x6c18
                list = rd32(t + kTrSegBase) + off;
                if (kind == 0x90) continue;  // jump (+0x10 is not updated)
                if (off == 0) {
                    end_track(t);
                    return;
                }
                // last segment
                wr32(t + kTrSegList, kSegListNone);
                p = list;
                break;
            }
            continue;  // 0x6a40
        }
        if (status & 0x80) {
            ++p;
            wr8(t + kTrRunning, status);
        } else {
            status = rd8(t + kTrRunning);
        }
        uint32_t ev = status << 24;  // r0
        uint32_t last = rd8(p++);    // r6: the last data byte read; bit 7 = next event at the same time
        ev |= (last & 0x7f) << 16;
        switch ((status & 0x70) >> 4) {  // jump table 0x6c60
            case 5:                      // 0x6a7c: Dx
                if (r3 & 0x80) {
                    // rewritten as a 9x note-on: the note byte is not masked, the third byte goes in at << 4
                    ev &= ~0x40000000u;
                    last = rd8(p++);
                    ev |= last << 8;
                    last = rd8(p++);
                    ev |= (last & 0x7f) << 4;
                }
                break;
            case 6:  // 0x6aa0: Ex, the data byte moves into d2
                ev &= ~0xff0000u;
                ev |= (last & 0x7f) << 8;
                break;
            case 1:  // 0x6ab0: 9x, Ax, Bx, Fx: a second data byte
            case 2:
            case 3:
            case 7:
                last = rd8(p++);
                ev |= (last & 0x7f) << 8;
                break;
            default:  // 0x6abc: 8x, Cx
                break;
        }
        // 0x6abc
        ev |= rd8(t + kTrPort);
        if ((ev >> 24) == 0xa0 && track_meta_A0(t, ev, r3)) {
            wr8(t + kTrFlags, 0);  // 0x6c48
            return;
        }
        emit(ev, r3);
        if (last & 0x80) continue;  // 0x6b08
        // 0x6b10: delta time, 1 byte, or 2 when b0 bit 7 (b1 bit 7 is not masked)
        uint32_t delta = rd8(p++);
        if (delta & 0x80) {
            const uint32_t b1 = rd8(p++);
            delta = (b1 | (delta << 7)) & ~0x4000u;
        }
        wr32(t + kTrWait, rd32(t + kTrWait) + (delta << 16));
        wr32(t + kTrData, p);
        return;
    }
}

// 0x68e8..0x6948: one pass of the timer over the tracks.
void timer_pass() {
    for (uint32_t i = 0; i < kNumTracks; ++i) {
        const uint32_t t = track_rec(i);
        const uint32_t f = rd8(t + kTrFlags);
        if (!(f & 0x80)) continue;
        if (f & 0x21) continue;
        wr32(t + kTrWait, rd32(t + kTrWait) - rd32(t + kTrStep));
        if (f & 2) {
            // 0x6924: fade, clamped to 0..0x7f0000 (movmi on the sign of the wrapped sum, then signed movgt)
            uint32_t level = rd32(t + kTrLevel) + rd32(t + kTrFadeRate);
            if ((int32_t)level < 0) level = 0;
            if ((int32_t)level > 0x7f0000) level = 0x7f0000;
            wr32(t + kTrLevel, level);
        }
    }
}

// 0x7034 / 0x70a8: the u16 entry (ev bits 9..14 select the word, ev bit 8 the half) of the rate table at 0x7190.
uint32_t fade_rate(uint32_t ev) {
    uint32_t w = rd32(kFadeRateTable + ((ev & 0x7e00) >> 7));
    if (!(ev & 0x100)) {
        w &= ~0xff000000u;
        w &= ~0xff0000u;
    } else {
        w >>= 16;
    }
    return w;
}

// f_6e80 track_stop_family: A0 d1 = 0, by d2 through the byte table 0x6ec4 and the jump table 0x6ee0.
// r6 = ev & 0xf (port); the Z flag on entry is !(ev & 0x80).
void track_stop_family(uint32_t ev) {
    if ((ev & 0xff00) > 0x1900) return;
    const uint32_t idx = rd8(kStopIndexTable + ((ev >> 8) & 0xff));
    if (idx == 0xff) return;
    const uint32_t port = ev & 0xf;
    const bool ne = (ev & 0x80) != 0;
    switch (idx) {
        case 0:  // 0x6f00 (d2 = 1)
            if (!ne) {
                // stop all: a word store of 0 at +0 (+0..+3)
                for (uint32_t i = 0; i < kNumTracks; ++i) wr32(track_rec(i) + kTrFlags, 0);
                return;
            }
            // 0x6f14: clear every track except the non-direct ones of this port
            // UNVERIFIED: never ran in the reference sessions
            for (uint32_t i = 0; i < kNumTracks; ++i) {
                const uint32_t t = track_rec(i);
                if (rd8(t + kTrPort) != port || (rd8(t + kTrOut) & 0x80)) wr8(t + kTrFlags, 0);
            }
            return;
        case 1:  // 0x6f38 (d2 = 2)
            // UNVERIFIED: never ran in the reference sessions
            if (!ne) {
                for (uint32_t i = 0; i < kNumTracks; ++i) {
                    const uint32_t t = track_rec(i);
                    if (!(rd8(t + kTrOut) & 0x80)) wr8(t + kTrFlags, 0);
                }
                return;
            }
            // 0x6f58
            for (uint32_t i = 0; i < kNumTracks; ++i) {
                const uint32_t t = track_rec(i);
                if (rd8(t + kTrOut) & 0x80) continue;
                if (rd8(t + kTrPort) != port) wr8(t + kTrFlags, 0);
            }
            return;
        case 2:  // 0x6f80 (d2 = 3): the entry flag is not tested
            // UNVERIFIED: never ran in the reference sessions
            for (uint32_t i = 0; i < kNumTracks; ++i) {
                const uint32_t t = track_rec(i);
                if (rd8(t + kTrOut) & 0x80) wr8(t + kTrFlags, 0);
            }
            return;
        case 3:  // 0x6f9c (d2 = 0x11)
            if (!ne) {
                for (uint32_t i = 0; i < kNumTracks; ++i) {
                    const uint32_t t = track_rec(i);
                    if (rd8(t + kTrPort) == port) wr8(t + kTrFlags, 0);
                }
                return;
            }
            // 0x6fbc
            // UNVERIFIED: never ran in the reference sessions
            for (uint32_t i = 0; i < kNumTracks; ++i) {
                const uint32_t t = track_rec(i);
                if (rd8(t + kTrPort) != port) continue;
                if (rd8(t + kTrOut) & 0x80) wr8(t + kTrFlags, 0);
            }
            return;
        case 4:  // 0x6fe4 (d2 = 0x12): with ev bit 7 set it does nothing
            if (ne) return;
            for (uint32_t i = 0; i < kNumTracks; ++i) {
                const uint32_t t = track_rec(i);
                if (rd8(t + kTrPort) == port && !(rd8(t + kTrOut) & 0x80)) wr8(t + kTrFlags, 0);
            }
            return;
        case 5:  // 0x700c (d2 = 0x13): the entry flag is not tested
            for (uint32_t i = 0; i < kNumTracks; ++i) {
                const uint32_t t = track_rec(i);
                if (rd8(t + kTrPort) != port) continue;
                // 0x7018 `ldr r5,[r8,#1]`: an unaligned word load whose low byte is +1
                if (rd32(t + kTrOut) & 0x80) wr8(t + kTrFlags, 0);
            }
            return;
        case 6:  // 0x718c (d2 = 0x18, 0x19): return
        case 7:
            // UNVERIFIED: never ran in the reference sessions
            return;
        default:
            // the image's table holds only 0..7 and 0xff; beyond the jump table the ARM would jump into code
            halt("direct_command: stop index out of the jump table (0x6ea0)");
            return;
    }
}

// f_7034 arm_fade_in (A0 d1 = 9): the next sequence started on this port fades in at this rate.
void arm_fade_in(uint32_t ev) {
    // UNVERIFIED: never ran in the reference sessions
    wr8(kTgFadeInPort, ev & 0xf);
    wr32(kTgFadeInRate, fade_rate(ev));
}

// f_706c track_fade_out (A0 d1 = 0xa): the first non-direct track of the port: flags |= 6, rate = -T.
void track_fade_out(uint32_t ev) {
    for (uint32_t i = 0; i < kNumTracks; ++i) {
        const uint32_t t = track_rec(i);
        const uint32_t f = rd8(t + kTrFlags);
        if (f == 0) continue;
        if (rd8(t + kTrOut) & 0x80) continue;
        if ((ev & 0xf) != rd8(t + kTrPort)) continue;
        wr8(t + kTrFlags, f | 6);
        wr32(t + kTrFadeRate, (fade_rate(ev) ^ 0xffffffffu) + 1);
        return;
    }
}

// f_70ec / f_713c track_pause / track_resume (A0 d1 = 2 / 3): the first non-direct track of the port.
void track_set_paused(uint32_t ev, bool pause) {
    // UNVERIFIED: never ran in the reference sessions
    for (uint32_t i = 0; i < kNumTracks; ++i) {
        const uint32_t t = track_rec(i);
        const uint32_t f = rd8(t + kTrFlags);
        if (f == 0) continue;
        if (rd8(t + kTrOut) & 0x80) continue;
        if ((ev & 0xf) != rd8(t + kTrPort)) continue;
        wr8(t + kTrFlags, pause ? (f | 1) : (f & ~1u));
        return;
    }
}

// f_7290 start_sequence (ring codes A8..AD, and any non-A0 word reaching f_6e24). Ends `b f_6990`.
void start_sequence(uint32_t ev) {
    // lookup: banks 0..11, seq = bank + [bank+0x2c]; seq[0] = count - 1, then words whose high half is ev >> 16
    uint32_t bank = 0;  // r7: becomes the port
    uint32_t seq = 0;   // r2
    uint32_t word = 0;  // r5
    for (;; ++bank) {
        if (bank == 12) return;  // 0x72e0: not found
        const uint32_t base = rd32(bank_rec(bank));
        if (base == 0) continue;
        seq = base + rd32(base + 0x2c);
        uint32_t q = seq;  // r3
        int32_t n = (int32_t)rd8(q);
        q += 4;
        bool found = false;
        do {
            word = rd32(q);
            q += 4;
            if ((word >> 16) == (ev >> 16)) {
                found = true;
                break;
            }
        } while (--n >= 0);  // subs / bpl
        if (found) break;
    }
    // 0x72e4
    const uint32_t sub = seq + (word & 0xffff);
    const uint32_t d2 = (ev >> 8) & 0xff;
    if (rd8(sub) < d2) return;  // blo
    const uint32_t hoff = rd32(sub + 4 + d2 * 4);
    if (hoff == 0) return;
    uint32_t hdr = seq + hoff;  // r1

    // track choice
    const uint32_t out = rd8(hdr);  // r4: header byte 0 = output flags
    uint32_t group = 0;             // r5
    uint32_t sync = 0;              // r6 (0x7320)
    uint32_t flags;                 // sl
    uint32_t seglist = 0;           // r8 (non-direct only)
    uint32_t chosen = 0;            // r2
    bool have = false;
    if (out & 0x80) {
        // direct stream
        flags = 0x80;
        group = rd8(++hdr);  // r1 = hdr + 1
        if (group & 0x80) {
            // 0x73dc: hdr[1] is the first status byte; group and threshold 0
            group = 0;
            if (out & 0x10) {
                // UNVERIFIED: never ran in the reference sessions (exclusive-id lookup 0x73e8)
                for (uint32_t i = 0; i < kNumTracks && !have; ++i) {
                    const uint32_t t = track_rec(i);
                    if (rd8(t + kTrFlags) != 0 && (rd8(t + kTrOut) & 0xf) == (out & 0xf)) {
                        chosen = t;
                        have = true;
                    }
                }
            }
        } else {
            // UNVERIFIED: never ran in the reference sessions (0x733c..0x73d8)
            if (!(out & 0x10)) {
                // 0x7344: wait for sync when a track of the same group plays
                for (uint32_t i = 0; i < kNumTracks; ++i) {
                    const uint32_t t = track_rec(i);
                    if (rd8(t + kTrFlags) != 0 && rd8(t + kTrGroup) == group) flags = 0xa0;
                }
            } else {
                // 0x7370: exclusive id
                const uint32_t excl = out & 0xf;
                for (uint32_t i = 0; i < kNumTracks; ++i) {
                    const uint32_t t = track_rec(i);
                    const uint32_t f = rd8(t + kTrFlags);
                    if (f == 0) continue;
                    const uint32_t g = rd8(t + kTrGroup);
                    const uint32_t o = rd8(t + kTrOut);
                    if ((o & 0x80) && (o & 0xf) == excl) {
                        if (group != g || (f & 0x20))
                            wr8(t + kTrFlags, 0);
                        else
                            flags = 0xa0;
                    } else if (group == g) {
                        flags = 0xa0;
                    }
                }
            }
            // 0x73d0
            ++hdr;
            sync = rd8(hdr++);  // r1 = hdr + 3
        }
    } else {
        // 0x7418: segmented sequence
        flags = 0x90;
        seglist = hdr + 1;
        group = rd8(seglist++);
        if (group == 0) {
            seglist += 2;  // hdr + 4
            // 0x7494: reuse a track of this port
            for (uint32_t i = 0; i < kNumTracks && !have; ++i) {
                const uint32_t t = track_rec(i);
                if (rd8(t + kTrFlags) != 0 && rd8(t + kTrPort) == bank) {
                    // UNVERIFIED: never ran in the reference sessions (every track was free at 0x7494)
                    chosen = t;
                    have = true;
                }
            }
        } else {
            // UNVERIFIED: never ran in the reference sessions (0x7430..0x7490)
            for (uint32_t i = 0; i < kNumTracks; ++i) {
                const uint32_t t = track_rec(i);
                const uint32_t f = rd8(t + kTrFlags);
                if (f == 0) continue;
                const uint32_t g = rd8(t + kTrGroup);
                if (bank == rd8(t + kTrPort) && !(rd8(t + kTrOut) & 0x80)) {
                    if (group != g || (f & 0x20))
                        wr8(t + kTrFlags, 0);
                    else
                        flags = 0xb0;
                } else if (group == g) {
                    flags = 0xb0;
                }
            }
            sync = rd8(seglist);
            seglist += 2;  // hdr + 4
        }
    }
    if (!have) {
        // 0x74b8: a free track
        for (uint32_t i = 0; i < kNumTracks && !have; ++i) {
            const uint32_t t = track_rec(i);
            if (rd8(t + kTrFlags) == 0) {
                chosen = t;
                have = true;
            }
        }
    }
    if (!have) {
        // 0x74dc: else the first direct track
        for (uint32_t i = 0; i < kNumTracks && !have; ++i) {
            const uint32_t t = track_rec(i);
            if (rd8(t + kTrOut) & 0x80) {
                chosen = t;
                have = true;
            }
        }
    }
    if (!have) {
        halt("start_sequence: no free track (0x7500)");
        return;
    }

    // 0x7504: initialisation
    const uint32_t t = chosen;
    wr8(t + kTrOut, out);
    wr8(t + kTrPort, bank);
    wr32(t + kTrStep, 0x10000);
    wr32(t + kTrStartId, ev & ~0xf0000000u);
    wr32(t + kTrWait, 0);
    wr8(t + kTrGroup, group);
    wr8(t + kTrSync, sync);
    wr8(t + kTrFlags, flags);
    if (out & 0x80) {
        // 0x759c: direct stream; +0x0c and the level fields are left as they were
        wr32(t + kTrSegList, kSegListNone);
        wr32(t + kTrData, hdr);
        track_parse();
        return;
    }
    wr32(t + kTrSegBase, hdr);
    wr32(t + kTrSegList, seglist);
    wr32(t + kTrData, kEmptyStream);
    const uint32_t rate = rd32(kTgFadeInRate);
    if (rate != 0 && rd8(kTgFadeInPort) == bank) {
        // 0x7568: the armed fade-in
        // UNVERIFIED: never ran in the reference sessions
        wr8(t + kTrFlags, rd8(t + kTrFlags) ^ 0x18);
        wr32(t + kTrFadeRate, rate);
        wr32(t + kTrLevel, 0);
        wr32(t + kTrLastLevel, 0);
        wr32(kTgFadeInRate, 0);
        track_parse();
        return;
    }
    // 0x758c
    wr32(t + kTrLevel, 0x7f0000);
    wr32(t + kTrLastLevel, 0x7f0000);
    track_parse();
}

}  // namespace

// f_68c8: timer interrupt, once per timer period.
void track_timer_tick() {
    wr32(kTgTicks, rd32(kTgTicks) + 1);
    int32_t skip = (int32_t)rd32(kTgSkip);  // r6
    if (skip > 0) {
        // 0x6964: skip this period
        // UNVERIFIED: never ran in the reference sessions
        wr32(kTgSkip, (uint32_t)(skip - 1));
        return;
    }
    for (;;) {
        timer_pass();
        if (skip == 0) return;
        // 0x6954: negative: a second pass this period
        // UNVERIFIED: never ran in the reference sessions
        wr32(kTgSkip, (uint32_t)(skip + 1));
        skip = 0;
    }
}

// f_6970: re-synchronise the timer to an external clock (MIDI in, 0x0f1c): skip = ticks - 250, ticks = 0.
void track_clock_resync() {
    // UNVERIFIED: never ran in the reference sessions
    wr32(kTgSkip, rd32(kTgTicks) - 0xfa);
    wr32(kTgTicks, 0);
}

// f_6990: once per main-loop pass.
void track_parse() {
    for (uint32_t i = 0; i < kNumTracks; ++i) {
        if (g_trackHook) g_trackHook(i);   // the shadow oracle replays a timer interrupt between two tracks
        parse_track(kTracks + i * kTrackSize);
    }
}

// f_6e24 (r0 = ev).
void direct_command(uint32_t ev) {
    if (ev == 0) return;
    if ((ev >> 24) != 0xa0) {
        start_sequence(ev);
        return;
    }
    const uint32_t d1 = (ev >> 16) & 0xff;
    if (d1 > 0xa) return;
    switch (d1) {  // jump table 0x6e54
        case 0x0: track_stop_family(ev); return;
        case 0x2:
            track_set_paused(ev, true);  // f_70ec
            return;
        case 0x3:
            track_set_paused(ev, false);  // f_713c
            return;
        case 0x9: arm_fade_in(ev); return;
        case 0xa: track_fade_out(ev); return;
        default:  // 1, 4, 5, 7, 8 -> 0x72e0; 6 -> 0x718c: return
            return;
    }
}

}  // namespace vs2::snd
