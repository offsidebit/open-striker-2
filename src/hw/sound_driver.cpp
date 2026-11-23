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
bool g_shadow = false;
void (*g_trackHook)(uint32_t track) = nullptr;
namespace {
// Shadow oracle hooks into a pass (null in the standalone driver): before service s; inside the track parse of
// service 9 and of a start_sequence in service 1 (g_trackHook points); in the ring reader before reading the word
// at ring offset 4k (point 2k) and before handling the word just taken from 4k (point 2k + 1).
struct PassHooks {
    void (*before)(int service);
    void (*track)(uint32_t point);
    void (*ringTrack)(uint32_t point);
    void (*ring)(uint32_t point);
};
PassHooks g_hooks{};
}  // namespace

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

bool fiq_pending() { return (rd32(kCommon + 0x9c) & rd32(kCommon + 0xa0)) != 0; }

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
    const uint32_t level = g_shadow ? 1 : rd8(kCommon + 0x500);   // the shadow replays timer interrupts only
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
            if (g_shadow || fiq_pending()) fiq_entry();   // (the shadow replays the ARM's, which always nests)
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
        if (g_hooks.ring) g_hooks.ring((rdo >> 2) * 2);
        if (g32(0x180) == 0x100) return;
        if (rd32(kRing + rdo) == 0) return;
        ++g_host.work;
        wr32(kMailbox + 0x08, rd32(kRing + rdo));
        wr32(kRing + rdo, 0);
        rdo += 4;
        if (rdo == 0x100) rdo = 0;
        wr32(kMailbox + 0x04, rdo);
        if (g_hooks.ring) g_hooks.ring((((rdo - 4) & 0xfc) >> 2) * 2 + 1);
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
        for (;;) {
            req += 0x60;
            if (req == kRing) break;
            if (rd8(req) & 0x80) {
                next = rd8(req + 0x18);
                break;
            }
        }
        sg8(0x112, next);
    }
    for (uint32_t ch = g8(0x111); ch < 64; ++ch) {
        if (rd8(vrec(ch)) & 0x80) {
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

// One main-loop pass (0x066c): the ten services in order. The shadow oracle replays the ARM's interrupts and the
// SH-4's sound RAM writes just before service s (index 10: after the last one) through `before`; the standalone
// driver takes interrupts between passes instead.
constexpr int kServices = 10;
void main_pass() {
    for (int s = g_sched.paused ? 4 : 0; s <= kServices; ++s) {
        if (g_hooks.before) g_hooks.before(s);
        switch (s) {
            case 0: drain_events(); break;
            case 1:
                g_trackHook = g_hooks.ringTrack;
                read_command_ring();
                g_trackHook = nullptr;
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
                g_trackHook = g_hooks.track;
                track_parse();
                g_trackHook = nullptr;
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
bool native_enabled() {
    static const bool on = [] {
        const char* e = std::getenv("VS2_NATIVE_SOUND");
        return e && e[0] == '1';
    }();
    return on;
}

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

// ---------------------------------------------------------------------------------------------------------------
// shadow oracle (VS2_NATIVE_SOUND=shadow)

namespace vs2 {
uint32_t aica_reg_read(uint32_t off, int size);
uint32_t aica_voice_status(int ch);   // SGC / EG level of a voice as 0x2810 reads it, without side effects
uint32_t aica_voice_ca(int ch);       // its play position as 0x2814 reads it
void aica_trace_log(uint32_t off, uint32_t v, int size, char who);
const uint8_t* aica_register_file();
}  // namespace vs2

namespace vs2::snd {
namespace {
uint8_t* g_shRam = nullptr;   // 2 MB
struct ShadowEvent {          // a timer interrupt or an SH-4 store, to replay at service `at` of the next pass
    uint8_t at, size;         // size 0: timer interrupt
    uint8_t track;            // at == 9 or 1: replayed at this point of the parse (see g_trackHook; 0xff: none)
    uint16_t ring;            // at == 1: replayed at this point of the ring reader (see PassHooks; 0xffff: none)
    mutable bool done;
    uint32_t off;
    uint8_t bytes[4];
};
std::vector<ShadowEvent> g_shEvents;
struct Readback {
    uint32_t off, ch, value;
};
std::vector<Readback> g_shReads;   // the ARM's in its current pass
size_t g_shReadPos = 0;
uint64_t g_shReadMisses = 0;
uint32_t replayed_read(uint32_t off, uint32_t ch, uint32_t live) {
    if (g_shReadPos < g_shReads.size() && g_shReads[g_shReadPos].off == off && g_shReads[g_shReadPos].ch == ch)
        return g_shReads[g_shReadPos++].value;
    ++g_shReadMisses;
    return live;
}
uint8_t g_shRegs[0x8000];
struct ShadowState {
    bool booted = false;
    int service = kServices;      // the ARM's main-loop service in progress
    uint64_t passes = 0, compares = 0, diffs = 0, reported = 0, sh4Writes = 0, ringOverruns = 0;
    uint64_t lastWork = 0;
};
ShadowState g_sh;
constexpr uint32_t kReturnPoints[kServices + 1] = {0x66c, 0x678, 0x684, 0x690, 0x69c, 0x6a8,
                                                   0x6b4, 0x6c0, 0x6cc, 0x6d8, 0x6e4};

// Where in the shadow's next pass an event the ARM sees now belongs: before the service the ARM is about to start,
// or after the one it is inside (nextPc = the next block the ARM runs).
uint8_t event_slot(uint32_t nextPc, bool ringWord = false);

void replay_one(const ShadowEvent& e);
void replay_events(int service) {
    if (service == 2)   // ring-reader events not reached (the reader stopped earlier)
        for (const ShadowEvent& e : g_shEvents)
            if (e.at == 1 && e.ring != 0xffff && !e.done) {
                e.done = true;
                replay_one(e);
            }
    if (service == kServices)   // track events not reached in the parse
        for (const ShadowEvent& e : g_shEvents)
            if (e.at == 9 && e.track != 0xff && !e.done) {
                e.done = true;
                replay_one(e);
            }
    for (const ShadowEvent& e : g_shEvents)
        if (e.at == service && e.track == 0xff && e.ring == 0xffff) replay_one(e);
}
uint32_t g_ringPoint = 0xffff;   // the ring word being handled
void replay_ring(uint32_t point) {
    if (point & 1) g_ringPoint = point;
    for (const ShadowEvent& e : g_shEvents)
        if (e.at == 1 && e.ring == point && e.track == 0xff && !e.done) {
            e.done = true;
            replay_one(e);
        }
}
void replay_ring_track(uint32_t point) {
    for (const ShadowEvent& e : g_shEvents)
        if (e.at == 1 && e.ring == g_ringPoint && e.track != 0xff && !e.done &&
            (e.track == point || (point < 16 && e.track >= 16 && e.track < 16 + point))) {
            e.done = true;
            replay_one(e);
        }
}
void replay_track(uint32_t point) {
    for (const ShadowEvent& e : g_shEvents)
        if (e.at == 9 && e.ring == 0xffff && e.track != 0xff && !e.done &&
            (e.track == point || (point < 16 && e.track >= 16 && e.track < 16 + point))) {
            e.done = true;   // (a track that ended before its wait was read leaves its events to the next point)
            replay_one(e);
        }
}
void replay_one(const ShadowEvent& e) {
    {
        if (e.size == 0) {
            fiq_entry();
            return;
        }
        if (e.off >= kRing && e.off < kSlotMirrorHigh) {
            uint32_t w;
            std::memcpy(&w, g_shRam + (e.off & ~3u), 4);
            if (w != 0 && ++g_sh.ringOverruns <= 10)
                std::fprintf(
                    stderr, "[shadow] ring overrun: SH-4 wrote ring slot 0x%x the native driver has not read\n", e.off);
        }
        std::memcpy(g_shRam + e.off, e.bytes, e.size);
    }
}

// VS2_SHADOW_DEBUG=<pass>: logs where the SH-4 stores and the interrupts around that pass are replayed.
bool debug_pass() {
    static const long dbg = std::getenv("VS2_SHADOW_DEBUG") ? std::atol(std::getenv("VS2_SHADOW_DEBUG")) : -1;
    return dbg >= 0 && (long)g_sh.passes + 1 >= dbg - 12 && (long)g_sh.passes + 1 <= dbg;
}

uint16_t sh_reg16(uint32_t o) { return (uint16_t)(g_shRegs[o] | (g_shRegs[o + 1] << 8)); }

const char* describe(uint32_t a, char* buf, size_t n) {
    if (a >= kTracks && a < kTrackGlobals)
        std::snprintf(buf, n, "track(%u)+0x%x", (a - kTracks) / 0x30, (a - kTracks) % 0x30);
    else if (a >= kIcs && a < kKeyOnQueue)
        std::snprintf(buf, n, "ics(%u)+0x%x", (a - kIcs) / 0x60, (a - kIcs) % 0x60);
    else if (a >= kVoices && a < kPartMaps)
        std::snprintf(buf, n, "vrec(%u)+0x%x", (a - kVoices) / 0x40, (a - kVoices) % 0x40);
    else if (a >= kParts && a < kVoices)
        std::snprintf(buf, n, "part(%u)+0x%x", (a - kParts) / 0x40, (a - kParts) % 0x40);
    else if (a >= kBankRecs && a < kMidiOutQueue)
        std::snprintf(buf, n, "bankrec(%u)+0x%x", (a - kBankRecs) / 0x20, (a - kBankRecs) % 0x20);
    else if (a >= kPartMaps && a < kBankRecs)
        std::snprintf(buf, n, "partmap(%u)+0x%x", (a - kPartMaps) / 0x40, (a - kPartMaps) % 0x40);
    else if (a >= kG && a < kEventQueue)
        std::snprintf(buf, n, "G+0x%x", a - kG);
    else if (a >= kEventQueue && a < kParts)
        std::snprintf(buf, n, "eventq+0x%x", a - kEventQueue);
    else
        std::snprintf(buf, n, "0x%x", a);
    return buf;
}

// Compares [lo, hi) of the shadow with the ARM's sound RAM; logs the first difference and resynchronises the range
// (so that a later, independent difference shows up too) unless VS2_SHADOW_NORESYNC is set.
// Not compared: the stacks (not reproduced) and the driver's statistics words 0xe8/0xec/0xf8 (the FIQ samples the
// event queue depth and the pass rate; they depend on where in a pass the interrupt landed).
bool ignored(uint32_t a) { return (a >= 0xb000 && a < 0xb200) || (a >= 0xe8 && a < 0xf0) || (a >= 0xf8 && a < 0xfc); }

void compare(uint32_t lo, uint32_t hi, const char* what) {
    ++g_sh.compares;
    for (uint32_t a = lo; a < hi; ++a) {
        if (g_shRam[a] == g_aram[a] || ignored(a)) continue;
        uint32_t last = a, count = 0;
        for (uint32_t b = a; b < hi; ++b)
            if (g_shRam[b] != g_aram[b] && !ignored(b)) {
                last = b;
                ++count;
            }
        // without resynchronisation the same difference persists: report it when its extent changes
        static uint32_t prevFirst = 0, prevCount = 0, prevLo = 0;
        const bool same = lo == prevLo && a == prevFirst && count == prevCount;
        prevLo = lo;
        prevFirst = a;
        prevCount = count;
        ++g_sh.diffs;
        if (!same && ++g_sh.reported <= 200) {
            char d1[48], d2[48];
            std::fprintf(
                stderr,
                "[shadow] %s differs after pass %llu: first %s (0x%x) native %02x arm %02x; %u bytes up to %s\n", what,
                (unsigned long long)g_sh.passes, describe(a, d1, sizeof d1), a, g_shRam[a], g_aram[a], count,
                describe(last, d2, sizeof d2));
        }
        if (!same && g_sh.reported <= 200 && std::getenv("VS2_SHADOW_VERBOSE")) {
            int shown = 0;
            for (uint32_t b = a; b < hi && shown < 80; ++b)
                if (g_shRam[b] != g_aram[b] && !ignored(b)) {
                    char d[48];
                    std::fprintf(stderr, "[shadow]    %-20s native %02x arm %02x\n", describe(b, d, sizeof d),
                                 g_shRam[b], g_aram[b]);
                    ++shown;
                }
        }
        static const bool noResync = std::getenv("VS2_SHADOW_NORESYNC") != nullptr;
        if (!noResync) std::memcpy(g_shRam + lo, g_aram + lo, hi - lo);
        return;
    }
}
}  // namespace

uint32_t shadow_rd(uint32_t a, int size) {
    if (a < 0x800000) {
        const uint32_t o = a & 0x1fffff;
        if (size == 1) return g_shRam[o];
        if (size == 2) return g_shRam[o & ~1u] | (g_shRam[(o & ~1u) + 1] << 8);
        uint32_t v;
        std::memcpy(&v, g_shRam + (o & ~3u), 4);
        return v;
    }
    const uint32_t off = a & 0x7fff;
    uint32_t v;
    switch (off & ~3u) {
        case 0x2810: {   // the shadow's MSLC voice; the value the ARM read in its pass
            const uint32_t ch = (sh_reg16(0x280c) >> 8) & 0x3f;
            v = replayed_read(0x2810, ch, aica_voice_status(ch));
            break;
        }
        case 0x2814: {
            const uint32_t ch = (sh_reg16(0x280c) >> 8) & 0x3f;
            v = replayed_read(0x2814, ch, aica_voice_ca(ch));
            break;
        }
        case 0x289c:
        case 0x28a0:
        case 0x28b4:
        case 0x28b8:
        case 0x2808: v = aica_reg_read(off & ~3u, 4); break;
        case 0x2d00: v = 1; break;
        default: v = sh_reg16(off & 0x7ffe);
    }
    if (size == 1) return (off & 1) ? (v >> 8) & 0xff : v & 0xff;
    return v & (size == 2 ? 0xffff : 0xffffffff);
}

void shadow_wr(uint32_t a, uint32_t v, int size) {
    if (a < 0x800000) {
        const uint32_t o = a & 0x1fffff;
        if (size == 1)
            g_shRam[o] = (uint8_t)v;
        else if (size == 2) {
            g_shRam[o & ~1u] = (uint8_t)v;
            g_shRam[(o & ~1u) + 1] = (uint8_t)(v >> 8);
        } else {
            std::memcpy(g_shRam + (o & ~3u), &v, 4);
        }
        return;
    }
    const uint32_t off = a & 0x7fff;
    aica_trace_log(off, v, size, 'N');
    const uint32_t ro = off & 0x7ffe;
    const uint16_t old = sh_reg16(ro);
    uint16_t nv;
    if (size == 1)
        nv = (off & 1) ? (uint16_t)((old & 0x00ff) | ((v & 0xff) << 8)) : (uint16_t)((old & 0xff00) | (v & 0xff));
    else
        nv = (uint16_t)v;
    if (ro < 0x2000 && (ro & 0x7f) == 0) nv &= 0x7fff;   // KYONEX is not stored
    g_shRegs[ro] = (uint8_t)nv;
    g_shRegs[ro + 1] = (uint8_t)(nv >> 8);
    if (ro != 0x2d04 && ro != 0x280c && ro != 0x2894 && ro != 0x28a4) ++g_host.work;
}

bool shadow_enabled() {
    static const bool on = [] {
        const char* e = std::getenv("VS2_NATIVE_SOUND");
        return e && std::string(e) == "shadow";
    }();
    return on;
}

void shadow_reset() {
    if (!g_shRam) g_shRam = new uint8_t[kAramSize];
    std::memcpy(g_shRam, g_aram, kAramSize);
    std::memcpy(g_shRegs, aica_register_file(), sizeof g_shRegs);
    g_sh = ShadowState{};
    g_sched = Sched{};
    g_host = HostState{};
    std::fprintf(stderr, "[shadow] ARM7 reset: native driver shadowing it\n");
}

void shadow_sh4_write(uint32_t off, int size, uint32_t armPc) {
    if (!g_shRam) return;
    if (g_sh.booted) {   // replayed where the ARM is in its pass
        ShadowEvent e{
            event_slot(armPc, off >= kRing && off < kSlotMirrorHigh), (uint8_t)size, 0xff, 0xffff, false, off, {}};
        std::memcpy(e.bytes, g_aram + off, size);
        if (debug_pass())
            std::fprintf(stderr, "[shadow] pass %llu: SH-4 store 0x%x size %d at service %d (ARM in %d, pc %x)\n",
                         (unsigned long long)g_sh.passes + 1, off, size, e.at, g_sh.service, armPc);
        g_shEvents.push_back(e);
        ++g_sh.sh4Writes;
        return;
    }
    ++g_sh.sh4Writes;
    std::memcpy(g_shRam + off, g_aram + off, size);
}

void shadow_arm_block(uint32_t pc, uint32_t interruptedPc, uint32_t interruptedR8) {
    if (!g_shRam) return;
    if (pc == 0xd60) {   // timer interrupt: the outer entry (G+3 == 0 before the handler sets it)
        if (g_aram[kG + 3] == 1) return;
        ShadowEvent e{event_slot(interruptedPc), 0, 0xff, 0xffff, false, 0, {}};
        // inside the ring reader: at the ring word the ARM was at (and inside the parse of a sequence it started)
        if (g_sh.service == 1 && interruptedPc != 0x83c && !(interruptedPc >= 0x770 && interruptedPc < 0x77c)) {
            const uint32_t rdArm = g_aram[kMailbox + 4];
            const uint32_t taken = (((rdArm - 4) & 0xfc) >> 2) * 2 + 1;   // handling the word before rdArm
            e.at = 1;
            if (interruptedPc >= 0x77c && interruptedPc < 0x7a0)
                e.ring = (uint16_t)((rdArm >> 2) * 2);
            else if (interruptedPc >= 0x7a0 && interruptedPc < 0x7b4)
                e.ring = (uint16_t)((rdArm >> 2) * 2 + 1);
            else if ((interruptedPc >= 0x7b4 && interruptedPc <= 0x814) ||
                     (interruptedPc >= 0x28a8 && interruptedPc < 0x2900) ||
                     (interruptedPc >= 0x6e24 && interruptedPc <= 0x7504))
                e.ring = (uint16_t)taken;   // before the word is handled (routing, the A0 push, the direct command)
            else if (interruptedPc > 0x7504 && interruptedPc < 0x75ac) {
                e.ring = (uint16_t)taken;   // start_sequence after the track is set up: before its parse
                e.track = 0;
            } else if (interruptedPc >= 0x6990 && interruptedPc < 0x6c60 && interruptedR8 >= kTracks &&
                       interruptedR8 < kTrackGlobals) {
                const uint32_t t = (interruptedR8 - kTracks) / 0x30;
                e.ring = (uint16_t)taken;
                if (interruptedPc <= 0x69bc)
                    e.track = (uint8_t)t;
                else if (interruptedPc <= 0x6a28)
                    e.track = (uint8_t)(16 + t);
                else if (t + 1 < 16)
                    e.track = (uint8_t)(t + 1);
                else
                    e.ring = (uint16_t)((rdArm >> 2) * 2);   // after the parse: before reading the next word
            } else {
                e.ring = (uint16_t)((rdArm >> 2) * 2);   // after handling the word: before reading the next
            }
        }
        // inside the track parse: between the track the ARM was at and the next one
        if (e.at == 10 && g_sh.service == 9 && interruptedR8 >= kTracks && interruptedR8 < kTrackGlobals) {
            // before the track the ARM was at if it had not read its level yet (0x69bc), between its level and its
            // wait if it had not read the wait (0x6a2c), else before the next track
            const uint32_t t = (interruptedR8 - kTracks) / 0x30;
            uint32_t point = t + 1;   // 16: after the last track, i.e. after the service
            if (interruptedPc >= 0x6990 && interruptedPc <= 0x69bc)
                point = t;
            else if (interruptedPc > 0x69bc && interruptedPc <= 0x6a28)
                point = 16 + t;
            else if (t + 1 >= 16)
                point = 0xff;
            if (point != 0xff) {
                e.at = 9;
                e.track = (uint8_t)point;
            }
        }
        if (debug_pass())
            std::fprintf(stderr, "[shadow] pass %llu: interrupt at service %d point %d ring %d (ARM in %d, pc %x)\n",
                         (unsigned long long)g_sh.passes + 1, e.at, e.track, e.ring, g_sh.service, interruptedPc);
        g_shEvents.push_back(e);
        return;
    }
    // The shadow boots when the ARM runs its last boot block (0x654: INIT and the FIQ unmask; it runs on into the
    // first pass without a block start at 0x66c), and runs its pass k when the ARM reaches 0x66c after its pass k.
    if (pc != 0x66c && pc != 0x654) {
        for (int s = 1; s <= kServices; ++s)
            if (pc == kReturnPoints[s]) g_sh.service = s;
        return;
    }
    g_shadow = true;
    if (pc == 0x654) {
        if (g_sh.booted) {
            g_shadow = false;
            return;
        }
        boot();
        g_sh.booted = true;
        compare(0x40, 0x5c, "sound RAM after boot");   // (the ARM stores INIT in the block that is about to run)
        compare(0x60, 0x10000, "sound RAM after boot");
    } else {
        ++g_sh.passes;
        g_hooks = PassHooks{replay_events, replay_track, replay_ring_track, replay_ring};
        main_pass();
        g_hooks = PassHooks{};
        if (debug_pass())
            std::fprintf(stderr, "[shadow] pass %llu done: events %zu; track0 flags %02x wait %08x (ARM %02x %08x)\n",
                         (unsigned long long)g_sh.passes, g_shEvents.size(), rd8(kTracks), rd32(kTracks + 0x14),
                         g_aram[kTracks], *(uint32_t*)(g_aram + kTracks + 0x14));
        static const bool every = std::getenv("VS2_SHADOW_EVERY") != nullptr;
        if (every || g_host.work != g_sh.lastWork || (g_sh.passes & 4095) == 0) {
            g_sh.lastWork = g_host.work;
            compare(0x40, 0x10000, "driver RAM");
        }
        if (g_host.banksChanged) {
            g_host.banksChanged = false;
            const uint32_t top = g32(0x84) - g32(0x90);
            if (top > 0x10000 && top <= kAramSize) compare(0x10000, top, "bank area");
        }
    }
    g_shadow = false;
    g_shEvents.clear();
    g_sh.service = 0;
    g_shReadMisses += g_shReads.size() - g_shReadPos;
    g_shReads.clear();
    g_shReadPos = 0;
}

void shadow_arm_readback(uint32_t off, uint32_t ch, uint32_t value) {
    if (g_sh.booted) g_shReads.push_back(Readback{off, ch, value & 0xffff});
}

namespace {
uint8_t event_slot(uint32_t nextPc, bool ringWord) {
    const int at = g_sh.service;
    // at the start of a service (its call block or its first block): before it; back at the next call block:
    // before the next one
    static constexpr uint32_t kEntries[kServices] = {0x6e8, 0x770,  0x898, 0x91c, 0x9d4,
                                                     0xa04, 0x29b0, 0xfd0, 0x734, 0x6990};
    if (nextPc == kReturnPoints[at] || (at < kServices && nextPc == kEntries[at])) return (uint8_t)at;
    if (at == kServices || nextPc == kReturnPoints[at + 1]) return (uint8_t)(at == kServices ? at : at + 1);
    // read_command_ring (service 1) re-checks the ring on every iteration: a word written while it runs is read in
    // this pass unless the ARM is already at its exit (0x83c)
    if (ringWord && at == 1 && nextPc != 0x83c) return 1;
    return (uint8_t)(at + 1);   // inside a service: after it
}
}  // namespace

void shadow_shutdown() {
    if (!g_shRam) return;
    std::fprintf(stderr,
                 "[shadow] %llu passes, %llu compares, %llu differences, %llu SH-4 writes mirrored, %llu ring "
                 "overruns, %llu voice readbacks not matched%s\n",
                 (unsigned long long)g_sh.passes, (unsigned long long)g_sh.compares, (unsigned long long)g_sh.diffs,
                 (unsigned long long)g_sh.sh4Writes, (unsigned long long)g_sh.ringOverruns,
                 (unsigned long long)g_shReadMisses, g_host.halted ? ", native driver halted" : "");
}

}  // namespace vs2::snd
