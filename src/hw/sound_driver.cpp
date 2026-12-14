// Native sound driver: start-up, main loop and its services, the timer interrupt, the SH-4 mailbox / command ring /
// bank handshake / block move, bank and part set-up, and the DSP effect load (ARM 0x0000..0x1c20, 0x2788..0x2ab4,
// 0x55fc, 0x57d4..0x5c98). The other modules hold the note engine, the sequencer and the ICS engine.
//
// Execution model. The ARM ran one cooperative main loop (ten services per pass) and a timer-B FIQ. Here the main
// loop runs one atomic pass every kSamplesPerPass samples (the original averaged 4.52 passes per 44-sample timer
// period) and the interrupt handler runs between samples whenever the AICA raises an enabled interrupt. That is a
// legal interleaving of the original, which masks the FIQ around every datum the two share. The original's timer
// handler re-enters itself once per period (it unmasks the FIQ before acknowledging timer B, and the emulator's FIQ
// is level-triggered); that nested entry is reproduced, so the tick counters advance by two per period as before.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "dc.h"
#include "sound_driver.h"
#include "sound_driver_internal.h"

namespace vs2::snd {

// defined in sound_driver_voice.cpp
bool free_ring_pop(uint32_t& ch);
bool part_alloc(uint32_t& index);
void part_free(uint32_t index);
void voices_init();
void all_voices_write_byte(uint32_t value, uint32_t off);
uint32_t resolve_program(uint32_t bankrec, uint32_t entry);
void part_reset_controllers(uint32_t part);
uint32_t part_bank_level(uint32_t bankrec, uint32_t part);
uint32_t apply_pitch_sweep(uint32_t vrec, uint32_t vregs, uint32_t r0);
// sound_driver_notes.cpp / sound_driver_seq.cpp
void dispatch_event(uint32_t ev);
void track_clock_resync();
// defined here, declared by the other modules
void select_combination(uint32_t slot, uint32_t index);
void dsp_effect_load(uint32_t bank_id, uint32_t preset);
void efx_set_level(uint32_t level, uint32_t slot);
void efx_set_pan(uint32_t pan, uint32_t slot);
void update_ram_layout();

HostState g_host;

void halt(const char* where) {
    if (!g_host.halted) std::fprintf(stderr, "[snd] driver halted: %s\n", where);
    g_host.halted = true;
}

namespace {
constexpr uint32_t kDtpk = 0x4b505444;   // 'DTPK'
constexpr uint32_t kInit = 0x54494e49;   // 'INIT'
constexpr uint32_t kSlotsNew = 0xb3c0, kSlotsCur = 0xb240;

// ---------------------------------------------------------------------------------------------------------------
// host scheduling
struct Sched {
    bool released = false;    // ARM7 out of reset
    uint32_t bootWait = 0;    // samples left until the boot code has run (the original took about 2,050)
    double passAcc = 0;
    bool paused = false;      // inside pause_poll's wait loop
};
Sched g_sched;

double env_double(const char* name, double def) {
    const char* e = std::getenv(name);
    return e && *e ? std::atof(e) : def;
}
const double kSamplesPerPass = env_double("VS2_SND_PASS", 44.0 / 4.516);
const uint32_t kBootSamples = (uint32_t)env_double("VS2_SND_BOOT", 2060);

bool fiq_pending() { return aica_scu_pending(); }   // (SCIEB & SCIPD) != 0: kCommon + 0x9c, + 0xa0

// ---------------------------------------------------------------------------------------------------------------
// queues
bool event_pop(uint32_t& ev) {   // f_2870
    const uint32_t n = g32(0x180);
    if (n == 0) return false;
    const uint32_t i = g32(0x14);
    ev = rd32(kEventQueue + i);
    sg32(0x180, n - 1);
    sg32(0x14, (i + 4) == 0x400 ? 0 : i + 4);
    return true;
}

bool midi_out_pop(uint32_t& w) {   // f_2a3c. UNVERIFIED: never ran in the reference sessions.
    const uint32_t n = g8(0xca);
    if (n == 0) return false;
    const uint32_t i = g8(0xc9);
    w = rd32(kMidiOutQueue + i);
    sg8(0xc9, i + 4);
    sg8(0xca, n - 4);
    return true;
}

// ---------------------------------------------------------------------------------------------------------------
// banks, slots and parts
void slots_snapshot_new() {   // f_0c14
    memcpy32(0x60, kSlotsNew, 0x20);
    memcpy32(0x500, kSlotsNew + 0x20, 0x20);
}
void slots_commit() {   // f_0c48: copies the live mirrors again (not the snapshot), as the original does
    memcpy32(0x60, kSlotsCur, 0x20);
    memcpy32(0x500, kSlotsCur + 0x20, 0x20);
}

uint32_t bank_chain_next(uint32_t bank) {   // f_1358 (sl)
    const uint32_t size = rd32(bank + 8);
    sg32(0x88, g32(0x88) + size);
    return bank + size;
}

void bankrec_clear(uint32_t rec) {   // f_1370
    wr32(rec + 0x00, 0);
    wr32(rec + 0x08, 0);
    wr32(rec + 0x0c, 0);
    wr32(rec + 0x10, 0);
    wr8(rec + 0x04, 0xff);
    wr8(rec + 0x14, 0xff);
    wr8(rec + 0x15, 0xff);
    wr8(rec + 0x06, 0xff);
}

// f_14f0 part_init (r4 = part, r5 = combination entry, r7 = bank record)
void part_init(uint32_t part, uint32_t entry, uint32_t bankrec) {
    memset32(part, 0x40, 0);
    wr32(part + 0x00, rd32(entry + 0x00));
    wr32(part + 0x08, rd32(entry + 0x08));
    wr32(part + 0x0c, rd32(entry + 0x0c));
    wr32(part + 0x1c, entry);
    wr8(part + 0x01, 0);
    wr32(part + 0x04, resolve_program(bankrec, entry));
    wr8(part + 0x10, part_bank_level(bankrec, part));
    part_reset_controllers(part);
    const uint32_t prog = rd32(part + 4);
    for (uint32_t i = 0; i < 4; ++i) wr8(part + 0x20 + i, rd8(prog + 2 + i));
}

// f_144c combination_alloc_parts (r8 = part map, sb = combination list, r7 = bank record). No bound on the 4 map
// bytes of a channel, and a full pool ends the whole function, as in the original.
void combination_alloc_parts(uint32_t map, uint32_t list, uint32_t bankrec) {
    if (list == 0) return;
    for (uint32_t ch = 0; ch < 16; ++ch, map += 4) {
        uint32_t slot = 0;
        while (rd8(map + slot) != 0xff) {
            if (++slot == 4) break;
        }
        if (slot == 4) continue;
        uint32_t entry = list + 8;
        int32_t left = (int32_t)rd8(list);
        if (left == 0xff) continue;
        do {
            if ((rd8(entry + 1) & 0xf) == ch) {
                uint32_t idx;
                if (!part_alloc(idx)) return;
                wr8(map + slot, idx);
                ++slot;
                part_init(part_rec(idx), entry, bankrec);
            }
            entry += 0x20;
        } while (--left >= 0);
    }
}

// f_1a30 slot_free_parts (r0 = slot, r1 = mode: 1 frees normal parts, 2 persistent ones (part flag bit 0))
void slot_free_parts(uint32_t slot, uint32_t mode) {
    uint32_t map = kPartMaps + slot * 0x40;
    const uint32_t end = map + 0x40;
    for (; map != end; map += 4) {
        for (uint32_t i = 0; i < 4; ++i) {
            const uint32_t idx = rd8(map + i);
            if (idx == 0xff) break;
            const bool persistent = rd8(part_rec(idx)) & 1;
            if (persistent ? (mode & 2) : (mode & 1)) {
                part_free(idx);
                wr8(map + i, 0xff);
            }
        }
    }
}

// f_1984 slot_kill_voices (r0 = 0, r8 = slot): stops the slot's tracks and frees its voices.
void slot_kill_voices(uint32_t slot) {
    direct_command(0xa0001100u | slot);
    // f_2788 for_voices_of_slot with callback 0x19bc
    for (uint32_t ch = 0; ch < 64; ++ch) {
        const uint32_t rec = vrec(ch);
        const uint32_t f = rd8(rec);
        if (!(f & 0x80) || (f & 0x14)) continue;
        if ((rd32(rec + 4) & 0xf) == slot) voice_free(ch);
    }
}

void slot_kill_ics(uint32_t slot) {   // f_19e4
    for (uint32_t rec = kIcs; rec != kKeyOnQueue; rec += 0x60) {
        if (rd32(rec + 4) != 0 && rd8(rec + 3) == slot) ics_clear(rec);
    }
}

// f_1594 banks_teardown_changed: from the first slot whose snapshot changed, every previously loaded slot loses
// its tracks, voices, parts and ICS records.
void banks_teardown_changed() {
    uint32_t slot = 0;
    while (rd32(kSlotsCur + slot * 4) == rd32(kSlotsNew + slot * 4)) {
        if (++slot == 16) return;
    }
    for (; slot < 16; ++slot) {
        if (rd32(kSlotsCur + slot * 4) == 0xffffffffu) continue;
        slot_kill_voices(slot);
        slot_free_parts(slot, 3);
        slot_kill_ics(slot);
    }
}

void dsp_ring_config() {   // f_1864 / f_189c
    const uint32_t e = 0x18d0 + ((((rd8(kMailbox + 0x11) & 2) << 1) + g8(0x1a)) << 4);
    const uint32_t top = rd32(e), rb = rd32(e + 4), bytes = rd32(e + 8);
    sg32(0x84, top);
    sg32(0x90, bytes);
    wr32(kCommon + 0x04, rb);
    wr32(kPauseDesc + 0x0c, bytes);
    wr32(kPauseDesc + 0x10, rb);
    update_ram_layout();
}

// f_11fc banks_rebuild: rebuilds the bank records from the first changed slot on (unchanged slots only advance the
// chain). A non-free slot without the 'DTPK' tag does not advance the chain, as in the original.
void banks_rebuild() {
    uint32_t bank = g32(0x80);
    sg32(0x88, 0);
    uint32_t slot = 0;
    for (;; ++slot) {
        if (slot == 16) return;   // nothing changed: no ring set-up, no commit
        const uint32_t nv = rd32(kSlotsNew + slot * 4);
        if (nv != rd32(kSlotsCur + slot * 4)) break;
        if (nv != 0xffffffffu) bank = bank_chain_next(bank);
    }
    for (; slot < 16; ++slot) {
        const uint32_t rec = bank_rec(slot);
        bankrec_clear(rec);
        if (rd32(kSlotsNew + slot * 4) == 0xffffffffu || rd32(bank) != kDtpk) continue;
        wr32(rec + 0x00, bank);
        wr32(rec + 0x10, kPartMaps + slot * 0x40);
        if (g8(0x1b) == 0xff) {
            sg8(0x1b, 0);
            sg8(0x1a, rd8(bank + 0x13));   // DSP ring size code, latched from the first bank for good
        }
        const uint32_t combo = rd32(bank + 0x20) + bank;
        const uint32_t def = rd32(combo + 2) & 0xffff;
        if (def != 0) {
            const uint32_t list = def + combo;
            wr32(rec + 0x0c, list);
            wr8(rec + 0x15, rd8(list + 1));
            combination_alloc_parts(rd32(rec + 0x10), rd32(rec + 0x0c), rec);
        }
        wr8(rec + 0x14, 0x7f);
        sg8(0x114, rd8(bank + 0x1a));
        bank = bank_chain_next(bank);
    }
    dsp_ring_config();
    slots_commit();
    sg8(0x00, 0);
}

// ---------------------------------------------------------------------------------------------------------------
// DSP
void dsp_set_outputs(uint32_t src) {   // f_5970: 16 EFSDL/EFPAN words from halfwords at src
    for (uint32_t i = 0; i < 16; ++i) wr32(0x802000 + i * 4, rd32(src + i * 2) & 0xffff);
}

void dsp_reset() {   // f_5928 (f_58f4)
    dsp_set_outputs(0x5908);
    memset32(0x803000, 0xc00, 0);
    memset32(0x804000, 0x5c8, 0);
    sg8(0x19, 0xff);
}

void dsp_ring_clear() { memset32(g32(0x84) - g32(0x90), g32(0x90), 0x60006000); }   // f_57d4

void ram_top_clear() {   // f_57f4
    const uint32_t top = (rd8(kMailbox + 0x11) & 2) ? 0x800000 : 0x200000;
    memset32(top - 0x20000, 0x20000, 0x60006000);
}

// ---------------------------------------------------------------------------------------------------------------
// start-up
void checksum() {   // f_0c7c
    uint32_t sum = 0;
    for (uint32_t a = 0x580; a != 0xa95c; a += 4) sum += rd32(a);
    wr32(kMailbox + 0x18, 0u - sum);
}

void aica_init() {   // f_1624
    wr8(kCommon + 0x00, 0x0f);
    wr32(kCommon + 0x80, 0);
    wr32(kCommon + 0x94, 0xd4);
    wr32(kCommon + 0x9c, 0x88);
    wr32(kCommon + 0xa8, 0x80);
    wr32(kCommon + 0xac, 0x08);
    wr32(kCommon + 0xb0, 0);
    wr32(kCommon + 0xb4, 0x20);
    wr32(kCommon + 0x504, 0);
    wr32(kCommon + 0xa4, 0x7ff);
    for (int i = 0; i < 4; ++i) wr8(kCommon + 0x504, 1);
    for (int i = 0; i < 4; ++i) (void)rd32(kCommon + 0x08);   // flush MIDI in
    wr8(kCommon + 0x0c, 0xff);
    voices_init();
    wr32(0x802040, 0x1f);   // f_16c0: EXTS0/1
    wr32(0x802044, 0x0f);
}

void tables_init() {   // f_16d8
    memcpy32(0x1aec, kG + 0x80, 0x20);
    memcpy32(0x1b0c, kG + 0x1a0, 0x20);
    memset32(kSlotsCur, 0x40, 0xffffffffu);
    memset32(kSlotsNew, 0x40, 0xffffffffu);
    memcpy32(0x1b2c, kVoiceFreeRing, 0x40);
    memcpy32(0x1b2c, kPartFreeRing, 0x40);
    memset32(kPartMaps, 0x400, 0xffffffffu);
    for (uint32_t ch = 0; ch < 64; ++ch) wr8(vrec(ch) + 0x16, ch);
    for (uint32_t s = 0; s < 16; ++s) {
        wr8(bank_rec(s) + 0x16, 0x40);
        wr8(bank_rec(s) + 0x17, 0x40);
    }
    for (uint32_t n = 0; n < 8; ++n) {
        wr8(kMonitorReq + n * 0x60 + 1, 0x40);
        wr8(kMonitorReq + n * 0x60 + 0x18, n);
    }
    sg8(0x18, 0);
    sg8(0x1c, 0);
    sg8(0x111, 0);
    sg8(0x19, 0xff);
    sg8(0x1b, 0xff);
    sg8(0x09, 0xff);
    sg8(0x114, 0x20);
    sg8(0x05, 0x7f);
    sg8(0x06, 0x20);
    sg8(0x30, 0x19);
    sg8(0x31, 0x0a);
    sg8(0x1a, 0);
    wr32(kPauseDesc + 0x00, 0);
    wr32(kPauseDesc + 0x04, 0x803000);
    wr32(kPauseDesc + 0x08, 0xc00);
    wr32(kPauseDesc + 0x0c, 0x20000);
    wr32(kPauseDesc + 0x10, 0x63c0);
}

void boot() {   // 0x0590..0x066c
    for (uint32_t a = 0xb000; a != 0x10000; a += 4) wr32(a, 0);
    checksum();
    dsp_reset();
    ram_top_clear();
    aica_init();
    tables_init();
    dsp_ring_config();
    slots_snapshot_new();
    banks_rebuild();
    wr32(kMailbox + 0x1c, kInit);   // the SH-4's ready flag
    g_host.booted = true;
    LOGI("[snd] native sound driver running");
}

// ---------------------------------------------------------------------------------------------------------------
// interrupt handler (0x0cfc)
void fiq_stats() {   // f_0dd8
    sg32(0x2c, g32(0x2c) + 1);
    if (g32(0x180) > rd32(kMailbox + 0xac)) wr32(kMailbox + 0xac, g32(0x180));
    const uint32_t d = (g8(0x26) - 1) & 0xff;
    sg8(0x26, d);
    if (d == 0) {
        sg8(0x26, 0x32);
        wr32(kMailbox + 0xa8, g32(0x28));
        wr32(kMailbox + 0xac, g32(0x180));
    }
}

// 0x0e20 MIDI in (level 2). UNVERIFIED: never ran in the reference sessions (the SH-4 masks MIDI-in after boot).
void midi_in() {
    for (;;) {
        uint32_t v = rd32(kCommon + 0x08);
        if (v & 0x100) break;   // input FIFO empty
        if (v & 0x400) {        // overflow: flush
            for (int i = 0; i < 4; ++i) v = rd32(kCommon + 0x08);
            sg32(0xc4, 0);
            continue;
        }
        const uint32_t full = v, hi = v & 0xf0, b = v & 0xff;
        wr8(kMailbox + 0xb0, b);
        if ((g8(0x01) & 2) && !(full & 0x1000)) wr8(kCommon + 0x0c, b);   // echo to MIDI out
        if (hi == 0xf0) {
            if (b == 0xf8) continue;
            if (b == 0xfe) {
                if (rd8(kMailbox + 0x78) == 2) track_clock_resync();
            } else if (b == 0xf2 || b == 0xf3 || b == 0xf7) {
                sg32(0xc4, 0);
            } else if (b == 0xf0) {
                sg32(0xc4, 4);
            }
            continue;
        }
        wr32(kMailbox + 0xbc, 0xffffffffu);
        if (b & 0x80) {   // status byte
            sg8(0xc3, b);
            sg32(0xc4, ((int32_t)hi < 0xc0 || hi == 0xe0) ? 2 : 1);
            continue;
        }
        auto emit = [] {   // 0x0fb4: status<<24 | d1<<16 | d2<<8 | port
            sg8(0xc0, g8(0x04));
            event_push(g32(0xc0));   // f_2900 (the unmasked copy of f_28a8)
        };
        switch (g32(0xc4)) {
            case 1:
                sg8(0xc2, b);
                sg8(0xc1, 0);
                emit();
                break;
            case 2:
                sg8(0xc2, b);
                sg32(0xc4, 3);
                break;
            case 3:
                sg8(0xc1, b);
                emit();
                sg32(0xc4, 2);
                break;
            default: break;
        }
    }
    wr32(kCommon + 0xa4, 8);
}

void fiq_entry() {
    if (g8(0x08) != 1) sg8(0x08, 1);   // first entry: the original sets up its FIQ stack
    const uint32_t level = rd8(kCommon + 0x500);
    if (level == 2) {
        midi_in();
    } else if (level == 1) {
        wr32(kCommon + 0x94, 0xd4);   // TIMB reload: next overflow in 44 samples
        sg32(0x20, g32(0x20) + 1);
        sg32(0x38, g32(0x38) + 1);
        if (g8(0x03) == 1) {
            wr32(kCommon + 0xa4, 0x80);   // nested entry: acknowledge only
        } else {
            sg8(0x03, 1);
            // 0x0d9c unmasks the FIQ before timer B is acknowledged: the interrupt is taken again at once
            if (fiq_pending()) fiq_entry();
            track_timer_tick();
            fiq_stats();
            sg8(0x03, 0);
            wr32(kCommon + 0xa4, 0x80);
        }
    }
    for (int i = 0; i < 4; ++i) wr8(kCommon + 0x504, 1);   // INTClear
}

// ---------------------------------------------------------------------------------------------------------------
// main-loop services
void drain_events() {   // f_06e8 (G+2 + 1 events at most per pass; G+2 is never written, so one)
    int32_t n = (int32_t)g8(0x02);
    do {
        uint32_t ev;
        if (!event_pop(ev)) return;
        ++g_host.work;
        dispatch_event(ev);
    } while (--n >= 0);
}

void echo_command() {   // f_0840. UNVERIFIED: never ran (G+1 is never 1).
    if (g8(0x01) != 1) return;
    const uint32_t status = rd8(kMailbox + 0x0f), port = rd8(kMailbox + 0x0c);
    if (status == 0xa0 && port != g8(0x09)) {
        sg8(0x09, port);
        midi_out_push(0xa01a0000u | (port << 8));
    }
    midi_out_push(rd32(kMailbox + 0x0c));
}

void read_command_ring() {   // f_0770
    uint32_t rdo = rd32(kMailbox + 0x04);
    for (;;) {
        if (g32(0x180) == 0x100) return;
        if (rd32(kRing + rdo) == 0) return;
        ++g_host.work;
        wr32(kMailbox + 0x08, rd32(kRing + rdo));
        wr32(kRing + rdo, 0);
        rdo += 4;
        if (rdo == 0x100) rdo = 0;
        wr32(kMailbox + 0x04, rdo);
        for (uint32_t i = 0; i < 4; ++i) wr8(kMailbox + 0x0f - i, rd8(kMailbox + 0x08 + i));   // byte swap
        const uint32_t ev = rd32(kMailbox + 0x0c);
        const uint32_t status = rd8(kMailbox + 0x0f);
        if (status == 0xa0) {
            event_push(ev | 0x40);
            direct_command(rd32(kMailbox + 0x0c));
        } else if (status >= 0xa8 && status <= 0xad) {
            direct_command(rd32(kMailbox + 0x0c));
        } else {
            event_push(ev);
        }
        echo_command();
        if (g_host.halted) return;
    }
}

void bank_rescan_poll() {   // f_0898: the bank transfer handshake
    const uint32_t state = g8(0x0a);
    if (state == 1) {
        if (rd32(kMailbox + 0x70) != 0) return;   // [0xb0]: the SH-4 is still busy
        slots_snapshot_new();
        banks_teardown_changed();
        wr32(kMailbox + 0x74, 1);   // [0xb4]: old banks torn down
        sg8(0x0a, 2);
    } else if (state == 2) {
        if (rd32(kMailbox + 0x70) == 0) return;   // wait for the SH-4's copy
        banks_rebuild();
        wr32(kMailbox + 0x74, 0);
        sg8(0x0a, 0);
        g_host.banksChanged = true;
    }
}

void block_move_poll() {   // f_091c: at most 0x400 bytes per pass
    const uint32_t state = g8(0x0b);
    if (state == 1) {
        uint32_t src = rd32(kMailbox + 0x50), dst = rd32(kMailbox + 0x54);
        const uint32_t len = rd32(kMailbox + 0x58) & ~3u;
        if (src <= dst) {   // overlapping upward move: copy backward from the last word
            src = src + len - 4;
            dst = dst + len - 4;
        }
        sg32(0x140, src);
        sg32(0x144, dst);
        sg32(0x148, len);
        sg8(0x0b, 2);
    } else if (state != 2) {
        return;
    }
    uint32_t src = g32(0x140), dst = g32(0x144);
    const uint32_t left = g32(0x148);
    if (left > 0x400) {
        memmove32(src, dst, 0x400);
        sg32(0x140, src);
        sg32(0x144, dst);
        sg32(0x148, left - 0x400);
        return;
    }
    memmove32(src, dst, left);
    wr32(kMailbox + 0x58, 0);   // [0x98] = 0: done
    sg8(0x0b, 0);
    g_host.banksChanged = true;
}

// f_09d4: while byte [0xdf00] != 0 the original acknowledges with 0xff at 0xdf01 and spins. Here the pass stops at
// this point and resumes from it on the next pass once the byte is clear. Returns false while paused.
// UNVERIFIED: never ran in the reference sessions.
bool pause_poll() {
    if (!g_sched.paused) {
        if (rd8(kPauseDesc) == 0) return true;
        wr8(kPauseDesc + 1, 0xff);
        g_sched.paused = true;
        return false;
    }
    if (rd8(kPauseDesc) != 0) return false;
    wr8(kPauseDesc + 1, 0);
    g_sched.paused = false;
    return true;
}

// f_0a04 voice_monitor: one voice per pass is looked at (with the MSLC selection made in the previous pass) and
// freed when its sample has ended or its release has decayed far enough; then the next active voice is selected.
void voice_monitor() {
    const uint32_t state = g8(0x110);
    if (state == 2) {
        const uint32_t ch = g8(0x111);
        const uint32_t regs = vregs(ch), rec = vrec(ch);
        enum { kNext, kFree, kEgCheck } act = kNext;
        if (rd32(regs) & 0x200) {   // looping sample
            if ((rd8(rec) & 8) && rd8(rec + 0x13) != 1) {
                const uint32_t ca = rd32(kCommon + 0x14);
                if (ca == 0) {
                    // UNVERIFIED: never ran in the reference sessions (0xb6c)
                    act = ((rd32(kCommon + 0x10) >> 13) & 3) ? kEgCheck : kNext;
                } else if (ca >= rd32(regs + 8)) {
                    voice_key_off(regs);   // key off at the loop start
                    wr8(rec + 0x13, 1);
                }
            } else {
                act = kEgCheck;
            }
        } else {   // one-shot: free once the play position wrapped to 0
            if ((rd32(kCommon + 0x14) & 0xffff) == 0 && ((rd32(kCommon + 0x10) >> 13) & 3) != 0) act = kFree;
        }
        if (act == kEgCheck) {
            const uint32_t eg = rd32(kCommon + 0x10);
            if (((eg >> 13) & 3) != 0 && (eg & 0x1fff) > (g8(0x06) << 4)) act = kFree;
        }
        if (act == kFree) voice_free(ch);
        sg8(0x111, (ch + 1) & 0x3f);
    } else if (state == 1) {
        // UNVERIFIED: never ran in the reference sessions (no monitor request was ever made)
        const uint32_t req = kMonitorReq + g8(0x112) * 0x60;
        wr32(req + 0x14, rd32(kCommon + 0x14) & 0xffff);
        goto scan_requests;
    }
    // state 0 (0x0a18)
    {
        const uint32_t req = kMonitorReq + g8(0x112) * 0x60;
        if (rd8(req) & 0x80) {
            // UNVERIFIED: never ran in the reference sessions
            wr8(kCommon + 0x0d, rd8(req + 2));
            sg8(0x110, 1);
            return;
        }
    }
scan_requests:
    {
        uint32_t req = kMonitorReq + g8(0x112) * 0x60, next = 0;
        const bool direct = aram_span_direct(kMonitorReq, kRing - kMonitorReq);
        for (;;) {
            req += 0x60;
            if (req == kRing) break;
            if ((direct ? (uint32_t)g_aram[req] : rd8(req)) & 0x80) {
                next = rd8(req + 0x18);
                break;
            }
        }
        sg8(0x112, next);
    }
    const bool directRecs = aram_span_direct(kVoices, 64 * 0x40);
    for (uint32_t ch = g8(0x111); ch < 64; ++ch) {
        if ((directRecs ? (uint32_t)g_aram[vrec(ch)] : rd8(vrec(ch))) & 0x80) {
            sg8(0x111, ch);
            wr8(kCommon + 0x0d, ch);   // MSLC: the voice to look at in the next pass
            sg8(0x110, 2);
            return;
        }
    }
    sg8(0x111, 0);
    sg8(0x110, 0);
}

void midi_out_service() {   // f_29b0
    if (!(rd32(kCommon + 0xa0) & 0x200)) return;
    // UNVERIFIED: never ran in the reference sessions (the emulator never raises MIDI-out empty)
    uint32_t w;
    if (!midi_out_pop(w)) return;
    wr32(kCommon + 0xa4, 0x200);
    const uint32_t s = w >> 24, d1 = (w >> 16) & 0xff, d2 = (w >> 8) & 0xff;
    if (s == 0xf1) {
        wr8(kCommon + 0x0c, d1);
    } else if ((s & 0xf0) == 0xf0) {
        wr8(kCommon + 0x0c, s);
    } else if ((s & 0xf0) == 0xc0 || (s & 0xf0) == 0xd0) {
        wr8(kCommon + 0x0c, s);
        wr8(kCommon + 0x0c, d1);
    } else {
        wr8(kCommon + 0x0c, s);
        wr8(kCommon + 0x0c, d1);
        wr8(kCommon + 0x0c, d2);
    }
}

// f_1160 / f_1194: pitch sweep of one voice (never active in the reference sessions: G+0xb8 was always 0)
void voice_tick_one(uint32_t ch) {
    const uint32_t rec = vrec(ch);
    if (!(rd8(rec) & 0x80)) return;
    const uint32_t part = part_rec(rd8(rec + 9));
    const uint32_t v = rd32(rec + 0x30);
    uint32_t n = v - rd32(part + 0x18);
    if ((n ^ v) & 0x80000000u) n = 0;
    wr32(rec + 0x30, n);
    apply_pitch_sweep(rec, vregs(ch), n);
}

void voice_service_tick() {   // f_0fd0
    const uint32_t pending = g32(0x20);
    if (pending == 0) return;
    sg32(0x20, pending - 1);
    const uint32_t g = g8(0x25);
    sg8(0x25, g + 8);
    for (uint32_t i = 0; i < 8; ++i) voice_tick_one((g & 0x3f) + i);
    if (rd8(kMailbox + 0x78) == 1) {   // active sensing. UNVERIFIED: never ran in the reference sessions
        const uint32_t c = (g8(0x24) - 1) & 0xff;
        sg8(0x24, c);
        if (c == 0) {
            sg8(0x24, 0xfa);
            midi_out_push(0xfe000000u);   // f_2980 (the unmasked copy of f_2938)
        }
    }
    const uint32_t d25 = (g8(0x30) - 1) & 0xff;
    sg8(0x30, d25);
    if (d25 != 0) return;
    sg8(0x30, 0x19);
    const uint32_t d10 = (g8(0x31) - 1) & 0xff;
    sg8(0x31, d10);
    if (d10 != 0) {
        if (g8(0x100) > g8(0x07)) sg8(0x07, g8(0x100));   // peak voices in use
        return;
    }
    sg8(0x31, 0x0a);
    wr32(kMailbox + 0xb8, g8(0x07));
    sg8(0x07, 0);
}

void pass_stats() {   // f_0734
    const uint32_t ticks = g32(0x2c);
    sg32(0x28, ticks);
    sg32(0x2c, 0);
    if (ticks > rd32(kMailbox + 0xa8)) wr32(kMailbox + 0xa8, ticks);
}

// One main-loop pass (0x066c): the ten services in order; interrupts are taken between passes.
constexpr int kServices = 10;
void main_pass() {
    for (int s = g_sched.paused ? 4 : 0; s <= kServices; ++s) {
        switch (s) {
            case 0: drain_events(); break;
            case 1:
                read_command_ring();
                break;
            case 2: bank_rescan_poll(); break;
            case 3: block_move_poll(); break;
            case 4:
                if (!pause_poll()) return;
                break;
            case 5: voice_monitor(); break;
            case 6: midi_out_service(); break;
            case 7: voice_service_tick(); break;
            case 8: pass_stats(); break;
            case 9:
                track_parse();
                break;
            default: break;
        }
        if (g_host.halted) return;
    }
}
}  // namespace

// ---------------------------------------------------------------------------------------------------------------
// shared helpers defined here
bool event_push(uint32_t ev) {   // f_28a8 (and its unmasked copy f_2900)
    const uint32_t n = g32(0x180);
    if (n == 0x100) return false;   // full: the event is dropped
    const uint32_t i = g32(0x10);
    wr32(kEventQueue + i, ev);
    sg32(0x180, n + 1);
    sg32(0x10, (i + 4) == 0x400 ? 0 : i + 4);
    return true;
}

bool midi_out_push(uint32_t w) {   // f_2938 / f_2980. UNVERIFIED: never ran in the reference sessions.
    const uint32_t i = g8(0xc8), n = g8(0xca);
    if (n == 0xfc) return false;
    wr32(kMidiOutQueue + i, w);
    sg8(0xca, n + 4);
    sg8(0xc8, i + 4);
    return true;
}

void update_ram_layout() {   // f_1950: [0x8c] free bank space, [0x88] bank space limit
    const uint32_t avail = g32(0x84) - g32(0x80) - g32(0x90);
    wr32(kMailbox + 0x4c, avail - g32(0x88));
    wr32(kMailbox + 0x48, avail - g32(0x8c));
}

// f_139c select_combination (fp = slot, sl = combination index)
void select_combination(uint32_t slot, uint32_t index) {
    const uint32_t rec = bank_rec(slot);
    const uint32_t bank = rd32(rec);
    if (bank == 0) return;
    const uint32_t combo = rd32(bank + 0x20) + bank;
    if (index >= rd8(combo)) return;
    const uint32_t off = rd32(combo + index * 2 + 4) & 0xffff;
    if (off == 0) return;
    const uint32_t list = off + combo;
    wr32(rec + 8, list);
    wr8(rec + 4, index);
    wr8(rec + 0x14, rd8(list + 1));
    slot_free_parts(slot, 1);
    // f_1ac8 combination_effect
    const uint32_t l = rd32(rec + 8);
    const uint32_t preset = rd8(l + 4);
    uint32_t id = rd8(l + 3);
    if (id == 0xff) id = rd8(rd32(rec) + 0x12);
    dsp_effect_load(id, preset);
    combination_alloc_parts(rd32(rec + 0x10), rd32(rec + 8), rec);
}

// f_5824 dsp_effect_load (r0 = effects bank id, r1 = preset). Mutes every voice's effect send first (+0x20 = 0).
void dsp_effect_load(uint32_t id, uint32_t preset) {
    if (preset == 0xff) return;
    if (preset == 0x7f) {   // UNVERIFIED: never ran in the reference sessions
        dsp_reset();
        return;
    }
    if (id == g8(0x18) && preset == g8(0x19)) return;
    uint32_t table, slot;
    if (!find_bank_table(id, 0x12, table, slot)) return;
    if (preset > rd32(table)) return;
    const uint32_t e = table + 4 + preset * 0xc24;
    all_voices_write_byte(0, 0x20);
    dsp_reset();
    dsp_ring_clear();
    memcpy32(e + 0x24, 0x803000, 0xc00);   // f_599c: COEF / MADRS / MPRO
    dsp_set_outputs(e);
    sg8(0x18, id);
    sg8(0x19, preset);
}

void efx_set_level(uint32_t level, uint32_t slot) { wr8(0x802000 + slot * 4 + 1, level); }   // f_59b4
void efx_set_pan(uint32_t pan, uint32_t slot) {   // f_59c8. UNVERIFIED: never ran in the reference sessions.
    wr8(0x802000 + slot * 4, pan_to_dipan(pan));
}

// ---------------------------------------------------------------------------------------------------------------
// public interface
void start() {
    g_sched = Sched{};
    g_sched.released = true;
    g_sched.bootWait = kBootSamples;
    g_host = HostState{};
}

void stop() {
    g_sched.released = false;
    g_host.booted = false;
}

void step() {
    if (!g_sched.released) return;
    if (!g_host.booted) {
        if (g_sched.bootWait > 0) {
            --g_sched.bootWait;
            return;
        }
        boot();
        return;
    }
    // The FIQ is level-triggered: it is taken as long as an enabled interrupt is pending.
    for (int guard = 0; guard < 4 && fiq_pending(); ++guard) fiq_entry();
    g_sched.passAcc += 1.0;
    while (g_sched.passAcc >= kSamplesPerPass) {
        g_sched.passAcc -= kSamplesPerPass;
        if (!g_host.halted) main_pass();
    }
}

}  // namespace vs2::snd
