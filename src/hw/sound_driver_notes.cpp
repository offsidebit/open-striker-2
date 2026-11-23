// Native sound driver: the event dispatcher and the MIDI note engine, ARM ranges 0x1e14..0x2278, 0x2488..0x2788,
// 0x3364..0x3d9c, 0x3f2c..0x40ec, 0x427c..0x4ec0 and 0x56ec..0x57d4 of SNDDRV.BIN (plus the tail of the filter
// route f_4eb0, 0x4ec0..0x4f84, which only this module calls).
//
// dispatch_event (f_427c) runs once per queued event: G+0xe0 = ev, then a case by status (table 0x42a4): note off
// and note on, the Ax driver codes (A0 sub-tables 0x4388 / 0x4430, A4 table 0x56ec, A1..A3 / A5..A7 in other
// modules), Bx controllers (table 0x4984), program change and pitch bend. Every case ends `b 0x44c8` (return).
// Jump tables are read from the driver image in sound RAM at run time; the C++ switches on the target address.
//
// A note on (ANALYSIS 2.7) walks the 4 parts of the event's channel (f_2654 -> cb 0x3594), then up to 4 splits of
// each part's program (f_364c), picks a zone, allocates a voice (f_1d20) and programs it (f_37a4); keyon_flush keys
// the whole group on with one KYONEX write.
//
// ARM context registers of the original, passed explicitly here (NoteCtx): fp = part record, sb = split, r8 = zone,
// sl = bank record, lr = AICA registers of the voice. Iterator callbacks get what the iterator leaves in r0 / sl /
// fp / sb (VoiceArg, PartArg). The iterators store the callback's ARM address to G+0xe8 as the original did.
#include "sound_driver_internal.h"

namespace vs2::snd {

// ---- NEEDS (implemented in sound_driver_voice.cpp / sound_driver.cpp) ----
// f_1d20 voice_alloc: r0 = class (the part's flags byte; bit 0 = SE class), r1 = priority = zone[0x24] + 0x80,
// NOT byte-truncated (up to 0x17f; vrec+3 gets the truncated byte from the caller). SE class and
// G+0x108 >= G+0x114: steal_lowest_prio(r5 = r1) (EQ there fails the allocation). Otherwise free_ring_pop
// (f_2c58), else steal_released (f_1dc4; the stolen voice gets f_2b4c(vregs) and f_678c(ch)). True (NE) on success
// with ch = r6 (the original's r7 = vregs(ch)). Must leave fp / sb / sl / r8 alone (the caller's context).
bool voice_alloc(uint32_t cls, uint32_t priority, uint32_t& ch);
// f_2384 list_append (r6 = ch, r7 = list 0xb304 / 0xb308 / 0xb30c).
void list_append(uint32_t list, uint32_t ch);
// f_23f4 list_unlink (r6 = ch, r7 = list).
void list_unlink(uint32_t list, uint32_t ch);
// f_2278 voice_to_released (sl = vrec(ch), sb = ch): unless vrec flags & 0x40, moves ch from 0xb304 to 0xb30c.
void voice_to_released(uint32_t ch);
// f_232c apply_pitch_sweep (r6 = vrec, r7 = vregs, r0 = incoming value): if vrec+0x20 bit 0: r0 =
// f_3168((vrec+0x18 + vrec+0x30) & ~3), word vregs+0x18 = r0, and bit 0 cleared when vrec+0x30 == 0. Returns r0
// (unchanged when bit 0 is clear): cb 0x3d08 stores it to vregs+0x18 afterwards.
uint32_t apply_pitch_sweep(uint32_t vrec, uint32_t vregs, uint32_t r0);
// f_2b30: word vregs+0x14 |= 0x1f (32-bit read-modify-write: RR = 0x1f), then f_2b1c (key off) (r0 = vregs).
void voice_key_off_fast(uint32_t regs);
// f_2cbc (r0 = ev): returns r0 = (ev >> 8) & 0x7f; r4 = bankrec = 0xdc00 + (ev & 0xf) * 0x20.
uint32_t event_bank_level(uint32_t ev, uint32_t& bankrec);
// f_2ce0 (r0 = ev): returns r1 = 0xdc00 + (ev & 0xf) * 0x20 (r0 unchanged).
uint32_t event_bank_rec(uint32_t ev);
// f_2cf4 (r0 = ev): returns r1 = 0xd800 + (ev & 0xf) * 0x40 + ((ev >> 24) & 0xf) * 4 (the channel's 4 part
// indices; r0 unchanged).
uint32_t event_channel_map(uint32_t ev);
// f_2dac resolve_program (r0 = bankrec, r1 = part): returns r0 = program pointer, 0 = none.
uint32_t resolve_program(uint32_t bankrec, uint32_t part);
// f_2ef8 part_reset_controllers (r0 = part).
void part_reset_controllers(uint32_t part);
// f_2fb0 sdiv (r0 = signed dividend, r1 = divisor > 0 here): returns r0 = quotient truncated toward 0.
uint32_t sdiv(uint32_t num, uint32_t den);
// f_3014 (same contract as in sound_driver_a123.cpp): r0 = base, r1 = amount, r2 = depth, r3 = max -> r0.
uint32_t env_scale_add(uint32_t base, uint32_t amount, uint32_t depth, uint32_t max);
// f_3168 cents_to_octfns (r0 = signed cents, 1/256 semitone) -> r0 = OCT/FNS (same as sound_driver_a123.cpp).
uint32_t pitch_to_octfns(uint32_t offset);
// f_3210 part_bank_level (r0 = bankrec, r1 = part) -> r0.
uint32_t part_bank_level(uint32_t bankrec, uint32_t part);
// f_324c bend_cents (r0 = part+0x12, r1 = split+0x21, r2 = split+0x22) -> r0.
uint32_t bend_cents(uint32_t bend, uint32_t up, uint32_t down);
// f_3270 random_pitch (r0 = zone+0x1c, non-zero) -> r0 (advances G+0x3c). Must not touch r7.
uint32_t random_pitch(uint32_t depth);
// f_3d9c stereo_pair: context fp = part, r8 = zone (also sb = split, sl = bankrec, lr = vregs of the first voice,
// G+0x170 = sample entry). Second voice when the sample entry byte +8 has bit 7.
void stereo_pair(uint32_t part, uint32_t zone);
// f_139c select_combination (fp = bank slot, sl = combination index).
void select_combination(uint32_t slot, uint32_t index);
// f_5824 dsp_effect_load (r0 = effects bank id, r1 = preset).
void dsp_effect_load(uint32_t bank_id, uint32_t preset);
// f_59b4 / f_59c8 (same as sound_driver_a123.cpp): EFSDL / EFPAN byte of effect output slot.
void efx_set_level(uint32_t level, uint32_t slot);
void efx_set_pan(uint32_t pan, uint32_t slot);
// Events A1 / A2 / A3 (sound_driver_a123.cpp), entered from 0x432c / 0x4334 / 0x433c with r0 = ev,
// G+0xe0 = ev, fp = 0xffff; they do the 0x4340 lookup (tables 0x4fd4 / 0x4ff4 / 0x56cc) themselves.
void event_a1(uint32_t ev);
void event_a2(uint32_t ev);
void event_a3(uint32_t ev);

// ---- EXPORTS ----
// f_427c: called once per queued event by the main loop (0x720), r0 = ev.
void dispatch_event(uint32_t ev);
// f_1e14 (called from f_1d20 at 0x1d44): steals from the SE list 0xb308 (count G+0x108). Input r5 = priority
// threshold, the full 32-bit r1 of f_1d20 (compared unsigned with the vrec+3 bytes: above 0xff nothing qualifies). Walks the list from its head; the tail (next == 0xff) is never a candidate. A voice with priority
// (vrec+3) > threshold becomes the candidate and raises the threshold; one equal to the threshold is remembered.
// Takes the last raising candidate, else the last equal one, unlinks it from 0xb308 (f_23f4) and returns true (NE)
// with ch = r0 (also r6). False (EQ) when the list is empty or nothing qualifies. UNVERIFIED: never ran.
bool steal_lowest_prio(uint32_t priority, uint32_t& ch);

namespace {

// globals G
constexpr uint32_t kGFlags1 = 0x01;       // u8: bits 0, 1 set by A0 00 0a/0b/0f/10
constexpr uint32_t kGG2 = 0x02;           // u8: A0 30
constexpr uint32_t kGG4 = 0x04;           // u8: A0 1a
constexpr uint32_t kGMasterVol = 0x05;    // u8
constexpr uint32_t kGBankXfer = 0x0a;     // u8: start_bank_transfer
constexpr uint32_t kGBlockMove = 0x0b;    // u8: start_block_move
constexpr uint32_t kGFxBank = 0x18;       // u8: effects bank id
constexpr uint32_t kGNotePart = 0xa0;     // u8: part index of the note being started
constexpr uint32_t kGKeyOnCount = 0xa2;   // u8
constexpr uint32_t kGHookDone = 0xa3;     // u8: the mono / exclusive hook ran for this event
constexpr uint32_t kGBankBase = 0xa4;     // u32: DTPK base of the event's bank
constexpr uint32_t kGSplit = 0xa8;        // u32
constexpr uint32_t kGZone = 0xac;         // u32
constexpr uint32_t kGNewVrec = 0xb0;      // u32: record of the voice being started
constexpr uint32_t kGBankRec = 0xb4;      // u32: bank record of the event
constexpr uint32_t kGSweep = 0xb8;        // u32: portamento offset
constexpr uint32_t kGMonoMode = 0xbc;     // u8: 0 key off, 1 / 2 legato
constexpr uint32_t kGMonoResult = 0xbd;   // u8
constexpr uint32_t kGNoStackPush = 0xbe;  // u8
constexpr uint32_t kGEvent = 0xe0;        // u32: event being dispatched (e0 port, e1 d2, e2 d1, e3 status)
constexpr uint32_t kGEventPort = 0xe0;    // u8
constexpr uint32_t kGEventVel = 0xe1;     // u8: d2
constexpr uint32_t kGEventKey = 0xe2;     // u8: d1
constexpr uint32_t kGCallback = 0xe8;     // u32: iterator callback (ARM address)
constexpr uint32_t kGProgram = 0xec;      // u32: program pointer of a program change
constexpr uint32_t kGSeCount = 0x108;     // u8: count of list 0xb308
constexpr uint32_t kGSample = 0x120;      // u32: sample entry of the last f_40ec
constexpr uint32_t kGSaveR8 = 0x130;      // u32 x 4: r8, sb, sl, fp saved by f_1f00
constexpr uint32_t kGSaveSb = 0x134;
constexpr uint32_t kGSaveSl = 0x138;
constexpr uint32_t kGSaveFp = 0x13c;
constexpr uint32_t kGPairCh = 0x160;      // u8: ch of the voice being started
constexpr uint32_t kGTl = 0x164;          // u8: TL ^ 0xff
constexpr uint32_t kGPan = 0x165;         // u8
constexpr uint32_t kGPitch = 0x168;       // u32: cents
constexpr uint32_t kGLayerSample = 0x170; // u32: copy of G+0x120

// voice lists {u8 count, u8 head, u8 tail}
constexpr uint32_t kListMusic = 0xb304;
constexpr uint32_t kListSe = 0xb308;

// voice record (0xc800 + ch*0x40)
constexpr uint32_t kVrFlags = 0x00;     // u8
constexpr uint32_t kVrClass = 0x01;     // u8: zone[0x22] & 0x83
constexpr uint32_t kVrGroup = 0x02;     // u8: zone[0x23]
constexpr uint32_t kVrPrio = 0x03;      // u8
constexpr uint32_t kVrEvent = 0x04;     // u32: owner event (+5 velocity, +6 key, +7 status)
constexpr uint32_t kVrVel = 0x05;
constexpr uint32_t kVrKey = 0x06;
constexpr uint32_t kVrStatus = 0x07;
constexpr uint32_t kVrPart = 0x09;      // u8
constexpr uint32_t kVrZero0b = 0x0b;    // u8
constexpr uint32_t kVrSplit = 0x0c;     // u32
constexpr uint32_t kVrNext = 0x11;      // u8: list next
constexpr uint32_t kVrLoopKo = 0x13;    // u8
constexpr uint32_t kVrPan = 0x14;       // u8
constexpr uint32_t kVrLevel = 0x15;     // u8: ~TL
constexpr uint32_t kVrCh = 0x16;        // u8: own ch
constexpr uint32_t kVrPair = 0x17;      // u8: stereo partner, 0xff none, 0xfe no TL write
constexpr uint32_t kVrCents = 0x18;     // u32
constexpr uint32_t kVrZone = 0x1c;      // u32
constexpr uint32_t kVrSweepOn = 0x20;   // u8: bit 0
constexpr uint32_t kVrSweep = 0x30;     // u32
constexpr uint32_t kVrIcsLayer = 0x3c;  // u32

// part record (0xb800 + i*0x40)
constexpr uint32_t kPtFlags = 0x00;       // u8: bit 7 active, bit 0 SE
constexpr uint32_t kPtGate = 0x01;        // u8: bit 0 zero-level gate
constexpr uint32_t kPtBankSel = 0x02;     // u8: CC 0
constexpr uint32_t kPtProgram = 0x03;     // u8
constexpr uint32_t kPtProgPtr = 0x04;     // u32
constexpr uint32_t kPtIsel = 0x08;        // u8
constexpr uint32_t kPtDisdl = 0x09;       // u8
constexpr uint32_t kPtVolume = 0x0a;      // u8: CC 7
constexpr uint32_t kPtPan = 0x0b;         // u8: DIPAN
constexpr uint32_t kPtCoarse = 0x0c;      // u8: s7
constexpr uint32_t kPtFine = 0x0d;        // u8: s7
constexpr uint32_t kPtLevel = 0x10;       // u8: bank level
constexpr uint32_t kPtBend = 0x12;        // u8
constexpr uint32_t kPtHold = 0x13;        // u8: CC 0x40
constexpr uint32_t kPtMod1 = 0x14;        // u8: CC 1
constexpr uint32_t kPtMod2 = 0x15;        // u8: CC 2
constexpr uint32_t kPtSweepRate = 0x18;   // u32
constexpr uint32_t kPtEntry = 0x1c;       // u32: combination entry
constexpr uint32_t kPtMode = 0x20;        // u32: 0x8000 portamento, 0xc0c0 mono/legato
constexpr uint32_t kPtPortaTime = 0x22;   // u16 (read with a rotating ldr)
constexpr uint32_t kPtStackCount = 0x24;  // u8: note stack depth (mono)
constexpr uint32_t kPtStackKey = 0x25;    // u8: last key pushed
constexpr uint32_t kPtLastNote = 0x26;    // u8
constexpr uint32_t kPtStackVel = 0x27;    // u8
constexpr uint32_t kPtStack = 0x28;       // 4 x u8 note stack, newest first

// bank record (0xdc00 + s*0x20)
constexpr uint32_t kBkBase = 0x00;    // u32: DTPK base
constexpr uint32_t kBkCombo = 0x04;   // u8
constexpr uint32_t kBkLevel = 0x06;   // u8

// combination entry
constexpr uint32_t kCeKeyLow = 4, kCeKeyHigh = 5, kCeVelLow = 6, kCeVelHigh = 7;

// split (program + u16 offset)
constexpr uint32_t kSpCount = 0x00;      // u8 zones-1 (melodic) / u16 last index (indexed)
constexpr uint32_t kSpVelLow = 0x02, kSpVelHigh = 0x03;
constexpr uint32_t kSpCurve = 0x06;      // u8: velocity curve index
constexpr uint32_t kSpRoutes = 0x10;     // 4 x {u8 destination, u8 amount}
constexpr uint32_t kSpBendUp = 0x21, kSpBendDown = 0x22;
constexpr uint32_t kSpPanSeq = 0x28;     // u8: pan sequence (1-based), 0 none
constexpr uint32_t kSpPanPos = 0x2a;     // u8: position in it (written to the bank data)
constexpr uint32_t kSpZones = 0x40;

// zone (0x40 bytes)
constexpr uint32_t kZTop = 0x00;       // u8: top key (melodic)
constexpr uint32_t kZFlags = 0x01;     // u8: bit 7 -> voice flag 0x08
constexpr uint32_t kZSample = 0x02;    // u16
constexpr uint32_t kZSampleOff = 0x04; // u16
constexpr uint32_t kZPan = 0x06;       // u8: bit 7 = from the part
constexpr uint32_t kZDisdl = 0x07;     // u8: bit 7 = from the part
constexpr uint32_t kZGain = 0x08;      // u8
constexpr uint32_t kZCoarse = 0x0a, kZFine = 0x0b;
constexpr uint32_t kZEnv1 = 0x0c, kZEnv2 = 0x0e;  // u16 -> vregs +0x10 / +0x14
constexpr uint32_t kZFilter = 0x10;    // u16 x 5 FLV, bytes 0x11..0x19 FEG
constexpr uint32_t kZRandom = 0x1c;    // u8
constexpr uint32_t kZIselSel = 0x1e, kZIsel = 0x1f;
constexpr uint32_t kZVelLow = 0x20, kZVelHigh = 0x21;
constexpr uint32_t kZClass = 0x22, kZGroup = 0x23, kZPrio = 0x24;
constexpr uint32_t kZLfo = 0x30;       // u16 -> vregs +0x1c

// driver image (code / data addresses)
constexpr uint32_t kStatusTable = 0x42a4;   // 8 u32 case addresses
constexpr uint32_t kAxTable = 0x42e4;       // u16 offsets from the table base
constexpr uint32_t kA0Table = 0x4388;
constexpr uint32_t kA0ResetTable = 0x4430;
constexpr uint32_t kA4Table = 0x56ec;
constexpr uint32_t kBxTable = 0x4984;
constexpr uint32_t kRouteTable = 0x4d9c;
constexpr uint32_t kPanSeqs = 0x7750;       // u32 count-1, then 16-byte sequences

constexpr uint32_t kChanKeyPort = 0x0f7f00ff;  // ev mask: channel, key, port
constexpr uint32_t kChanPort = 0x0f00000f;     // ev mask: channel, port

uint32_t ev_d2(uint32_t ev) { return (ev >> 8) & 0xff; }
uint32_t ev_d1(uint32_t ev) { return (ev >> 16) & 0xff; }

// a halfword jump table entry (ldr r3, [r2, r1] rotates for an odd halfword; & 0xffff keeps the halfword)
uint32_t jump(uint32_t table, uint32_t byte_off) { return table + (rd32(table + byte_off) & 0xffff); }

// ---------------------------------------------------------------------------------------------------------------
// iterators (0x2488..0x2788)

struct VoiceArg {
    uint32_t r0;    // ev when the mask is non-zero, else the voice's flags byte
    uint32_t rec;   // sl
    uint32_t regs;  // fp
    uint32_t ch;    // sb
};

struct PartArg {
    uint32_t ev;     // r0
    uint32_t index;  // fp: part index from the map
    uint32_t bank;   // sl: bank record (bank walks only; the channel walks leave the caller's sl)
};

// f_271c for_voices(cb, mask): every active voice without flags 0x14 whose (vrec+4 & mask) == (ev & mask).
template <class F>
void for_voices(uint32_t cb_addr, uint32_t mask, F&& cb) {
    sg32(kGCallback, cb_addr);
    for (uint32_t ch = 0; ch < 64; ++ch) {
        const uint32_t rec = vrec(ch);
        uint32_t r0 = rd8(rec + kVrFlags);
        if (!(r0 & 0x80) || (r0 & 0x14)) continue;
        if (mask != 0) {
            r0 = g32(kGEvent);
            if ((rd32(rec + kVrEvent) & mask) != (r0 & mask)) continue;
        }
        cb(VoiceArg{r0, rec, vregs(ch), ch});
    }
}

// f_26f8: for_voices with mask 0xf (the event's port), 0 when the port nibble is 0xf.
template <class F>
void for_voices_of_port(uint32_t cb_addr, F&& cb) {
    for_voices(cb_addr, (g32(kGEvent) & 0xf) == 0xf ? 0 : 0xf, cb);
}

// 0x2594 / 0x25e0 inner loop: the 64 bytes of a part map in groups of 4, 0xff ends a group.
template <class F>
void walk_part_map(uint32_t map, uint32_t bank, F& cb) {
    for (uint32_t group = 0; group < 0x40; group += 4) {
        for (uint32_t i = group; i < group + 4; ++i) {
            const uint32_t index = rd8(map + i);
            if (index == 0xff) break;
            cb(PartArg{g32(kGEvent), index, bank});
        }
    }
}

// f_25e0: the parts of the event's bank.
template <class F>
void for_parts_of_one_bank(uint32_t cb_addr, F&& cb) {
    sg32(kGCallback, cb_addr);
    const uint32_t port = g32(kGEvent) & 0xf;
    walk_part_map(kPartMaps + port * 0x40, bank_rec(port), cb);
}

// f_254c: the parts of every loaded bank.
template <class F>
void for_parts_of_all_banks(uint32_t cb_addr, F&& cb) {
    sg32(kGCallback, cb_addr);
    for (uint32_t slot = 0; slot < 16; ++slot) {
        if (rd32(bank_rec(slot) + kBkBase) != 0) walk_part_map(kPartMaps + slot * 0x40, bank_rec(slot), cb);
    }
}

// f_251c for_parts_of_bank: port nibble 0xf = every bank.
template <class F>
void for_parts_of_bank(uint32_t cb_addr, F&& cb) {
    if ((g32(kGEvent) & 0xf) == 0xf) {
        for_parts_of_all_banks(cb_addr, cb);
    } else {
        for_parts_of_one_bank(cb_addr, cb);
    }
}

// 0x2670 / 0x26cc inner loop: 4 part indices, 0xff ends.
template <class F>
void walk_channel(uint32_t map, F& cb) {
    for (uint32_t i = 0; i < 4; ++i) {
        const uint32_t index = rd8(map + i);
        if (index == 0xff) return;
        cb(PartArg{g32(kGEvent), index, 0});
    }
}

// f_2654 for_parts_of_channel: the 4 parts of the event's channel (status low nibble).
template <class F>
void for_parts_of_channel(uint32_t cb_addr, F&& cb) {
    sg32(kGCallback, cb_addr);
    walk_channel(event_channel_map(g32(kGEvent)), cb);
}

// f_269c: the 4 parts of channel d2 & 0xf. UNVERIFIED: never ran in the reference sessions.
template <class F>
void for_parts_of_channel_d2(uint32_t cb_addr, F&& cb) {
    sg32(kGCallback, cb_addr);
    const uint32_t ev = g32(kGEvent);
    walk_channel(kPartMaps + (ev & 0xf) * 0x40 + (ev_d2(ev) & 0xf) * 4, cb);
}

// f_2488 for_bank_record: cb(ev, fp = bank record); port nibble 0xf = every loaded bank (f_24b8). G+0xe8 is not
// touched.
template <class F>
void for_bank_record(F&& cb) {
    if ((g32(kGEvent) & 0xf) == 0xf) {
        // UNVERIFIED: never ran in the reference sessions (0x24b8)
        for (uint32_t slot = 0; slot < 16; ++slot) {
            const uint32_t bank = bank_rec(slot);
            if (rd32(bank + kBkBase) != 0) cb(g32(kGEvent), bank);
        }
    } else {
        cb(g32(kGEvent), bank_rec(g32(kGEvent) & 0xf));  // f_24f0
    }
}

// ---------------------------------------------------------------------------------------------------------------
// note context and voice helpers

struct NoteCtx {
    uint32_t part;   // fp
    uint32_t split;  // sb
    uint32_t zone;   // r8
    uint32_t bank;   // sl: bank record
    uint32_t regs;   // lr: AICA registers of the voice
};

struct Pitch {
    uint32_t octfns;  // r0
    uint32_t cents;   // r1
};

// f_3d6c voice_context (sl = vrec): r8 = zone, sb = split, fp = part, sl = bank record. lr is the caller's.
NoteCtx voice_context(uint32_t rec, uint32_t regs) {
    NoteCtx c;
    c.zone = rd32(rec + kVrZone);
    c.split = rd32(rec + kVrSplit);
    c.part = part_rec(rd8(rec + kVrPart));
    c.bank = bank_rec(rd8(rec + kVrEvent) & 0xf);
    c.regs = regs;
    return c;
}

// one TL scaling step of f_3f2c: ((x * 2k) >> 8), +1 when that is non-zero (lsrs / addne)
uint32_t tl_step(uint32_t x, uint32_t k) {
    x = (k << 1) * x;
    x >>= 8;
    if (x != 0) x += 1;
    return x;
}

// f_3f2c compute_tl (r0 = curve index, r1 = velocity, r2 = zone gain; sl = bank record, fp = part).
uint32_t compute_tl(const NoteCtx& c, uint32_t curve_idx, uint32_t vel, uint32_t gain) {
    const uint32_t table = bank_curve(c.bank, curve_idx);  // r7
    const uint32_t master = g8(kGMasterVol);
    const uint32_t volume = rd8(c.part + kPtVolume);
    const uint32_t level = rd8(c.part + kPtLevel);
    const uint32_t bank_level = rd8(c.bank + kBkLevel);
    uint32_t x = rd8(table + vel);
    x = tl_step(x, gain);
    x = tl_step(x, volume);
    x = tl_step(x, level);
    x = tl_step(x, master);
    if (!(rd8(c.part + kPtFlags) & 1)) x = tl_step(x, bank_level & 0x7f);
    x ^= 0xff;
    if (x != 0xff) x >>= 1;
    return x;
}

// f_3fd0 compute_pitch (r0 = key; fp = part, r8 = zone, sb = split): r0 = OCT/FNS, r1 = cents.
Pitch compute_pitch(const NoteCtx& c, uint32_t key) {
    uint32_t r1 = 0;
    if (rd8(rd32(c.part + kPtProgPtr)) == 0) r1 = key - 0x3c;  // melodic: relative to C4
    uint32_t cents = r1 << 8;
    cents += (uint32_t)((int32_t)(rd8(c.part + kPtCoarse) << 25) >> 17);  // s7 * 256
    cents += (uint32_t)((int32_t)(rd8(c.zone + kZCoarse) << 24) >> 16);   // s8 * 256
    cents += (uint32_t)((int32_t)(rd8(c.part + kPtFine) << 25) >> 23);    // s7 * 4
    cents += (uint32_t)((int32_t)(rd8(c.zone + kZFine) << 24) >> 22);     // s8 * 4
    const uint32_t random = rd8(c.zone + kZRandom);
    if (random != 0) {
        // UNVERIFIED: never ran in the reference sessions (0x4038)
        cents += random_pitch(random);
    }
    cents += bend_cents(rd8(c.part + kPtBend), rd8(c.split + kSpBendUp), rd8(c.split + kSpBendDown));
    Pitch p;
    p.octfns = pitch_to_octfns(cents);
    p.cents = cents;
    return p;
}

// f_3d54 initial_pitch: vregs+0x18 = OCT/FNS of G+0xe2; returns r1 = cents.
uint32_t initial_pitch(const NoteCtx& c) {
    const Pitch p = compute_pitch(c, g8(kGEventKey));
    wr32(c.regs + 0x18, p.octfns);
    return p.cents;
}

// f_3c78 voice_initial_tl: vregs+0x29 = TL; returns r0 = TL ^ 0xff.
uint32_t initial_tl(const NoteCtx& c) {
    const uint32_t tl = compute_tl(c, rd8(c.split + kSpCurve), g8(kGEventVel), rd8(c.zone + kZGain) >> 1);
    wr8(c.regs + 0x29, tl);
    return tl ^ 0xff;
}

// 0x3cbc: TL of a stereo pair through f_30e4 (r1 = partner ch, not 0xff).
void write_pair_tl(uint32_t rec, uint32_t regs, uint32_t partner) {
    if (partner == 0xfe) return;
    // UNVERIFIED: never ran in the reference sessions (0x3cc4)
    const uint32_t regs2 = vregs(partner);  // r7
    uint32_t left, right;
    pair_pan(rd8(rec + kVrPan), rd8(rec + kVrLevel), left, right);
    wr8(regs + 0x29, left);
    wr8(regs2 + 0x29, right);
}

// f_3cb0 voice_write_tl (sl = vrec, fp = vregs, r0 = ~TL).
void voice_write_tl(uint32_t rec, uint32_t regs, uint32_t level) {
    const uint32_t partner = rd8(rec + kVrPair);
    if (partner == 0xff) {
        wr8(regs + 0x29, level ^ 0xff);
        return;
    }
    write_pair_tl(rec, regs, partner);
}

// f_3ca0 voice_write_pan (sl = vrec, fp = vregs, r0 = DIPAN); a stereo pair goes to the pair TL code (0x3cbc).
// UNVERIFIED: never ran in the reference sessions.
void voice_write_pan(uint32_t rec, uint32_t regs, uint32_t dipan) {
    const uint32_t partner = rd8(rec + kVrPair);
    if (partner == 0xff) {
        wr8(regs + 0x24, dipan);
        return;
    }
    write_pair_tl(rec, regs, partner);
}

// f_407c voice_pan (r8 = zone, sb = split, fp = part): DIPAN for the voice registers.
uint32_t voice_pan(const NoteCtx& c) {
    uint32_t pan = rd8(c.zone + kZPan);  // r4
    if (pan & 0x80) return rd8(c.part + kPtPan);
    pan &= 0x1f;
    uint32_t seq = rd8(c.split + kSpPanSeq) & 0x1f;  // r5
    if (seq == 0) return pan;
    // UNVERIFIED: pan sequences (0x4098..0x40dc) never ran in the reference sessions (ANALYSIS 2.7)
    seq -= 1;
    uint32_t pos = rd8(c.split + kSpPanPos);  // r6
    if (seq > rd32(kPanSeqs)) return pan;     // bhi: unsigned
    const uint32_t s = kPanSeqs + 4 + (seq << 4);
    pan = rd8(s + pos);
    pos += 1;
    if (pos == 0x10) {
        pos = 0;
    } else if (rd8(s + pos) == 0xff) {
        pos = 0;
    }
    wr8(c.split + kSpPanPos, pos);
    return pan;
}

// ---------------------------------------------------------------------------------------------------------------
// modulation routes (0x4d0c..0x4f84)

// f_4f50 (r0 = word, r6 = amount, r5 = controller, r4 = 0x11f7)
uint32_t route_flv_one(uint32_t word, uint32_t amount, uint32_t ctl) {
    int32_t x = (int32_t)((word & 0x7ff) << 2) - 0xe00;  // subs / movmi
    if (x < 0) x = 0;
    return env_scale_add((uint32_t)x, amount, ctl, 0x11f7);
}

// f_4eb0 (r8 = zone, r1 = amount, r2 = controller): FLV0..4 (r0..r4) from the zone's u16 +0x10..0x18 (rotating
// ldr: & 0x7ff keeps the halfword). UNVERIFIED: never ran in the reference sessions.
void route_flv(uint32_t zone, uint32_t amount, uint32_t ctl, uint32_t (&out)[5]) {
    for (uint32_t k = 0; k < 5; ++k) out[k] = route_flv_one(rd32(zone + kZFilter + k * 2), amount, ctl) + 0xe00;
}

// f_4e58: PLFOS (bits 5..7 of zone[0x30]) moved by the controller.
uint32_t route_plfos(uint32_t zone, uint32_t amount, uint32_t ctl) {
    const uint32_t lfo = rd8(zone + kZLfo);  // r4
    const uint32_t r0 = env_scale_add((lfo >> 5) & 7, amount, ctl, 7);
    return (lfo & 0x1f) | ((r0 & 7) << 5);
}

// f_4e88: ALFOS (bits 0..2 of zone[0x30]). UNVERIFIED: never ran in the reference sessions.
uint32_t route_alfos(uint32_t zone, uint32_t amount, uint32_t ctl) {
    const uint32_t lfo = rd8(zone + kZLfo);
    const uint32_t r0 = env_scale_add(lfo & 7, amount, ctl, 7);
    return (lfo & 0xf8) | (r0 & 7);
}

// f_4d70 route_dispatch (r0 = destination, r1 = amount, r2 = controller; r8 = zone, lr = vregs)
void route(const NoteCtx& c, uint32_t dest, uint32_t amount, uint32_t ctl) {
    dest &= 0x1f;
    if (dest == 0 || amount == 0) return;
    switch (jump(kRouteTable, dest << 1)) {
        case 0x4ddc: return;
        case 0x4de0: {
            // UNVERIFIED: never ran in the reference sessions (destination 10: filter levels)
            const uint32_t status = (g32(kGEvent) >> 24) & 0xf0;
            uint32_t flv[5];
            route_flv(c.zone, amount, ctl, flv);
            if (status == 0xb0) {  // a controller: FLV3 / FLV4 only
                wr32(c.regs + 0x38, flv[3]);
                wr32(c.regs + 0x3c, flv[4]);
            } else {
                wr32(c.regs + 0x2c, flv[0]);
                wr32(c.regs + 0x30, flv[1]);
                wr32(c.regs + 0x34, flv[2]);
                wr32(c.regs + 0x38, flv[3]);
                wr32(c.regs + 0x3c, flv[4]);
            }
            return;
        }
        case 0x4e30: wr8(c.regs + 0x1c, route_plfos(c.zone, amount, ctl)); return;
        case 0x4e44:
            // UNVERIFIED: never ran in the reference sessions (destination 16)
            wr8(c.regs + 0x1c, route_alfos(c.zone, amount, ctl));
            return;
        default: halt("route: unexpected case in table 0x4d9c"); return;
    }
}

// f_4d0c mod_routes (sb = split, fp = part, r8 = zone, lr = vregs)
void mod_routes(const NoteCtx& c) {
    route(c, rd8(c.split + kSpRoutes + 0), rd8(c.split + kSpRoutes + 1), rd8(c.part + kPtMod1));
    route(c, rd8(c.split + kSpRoutes + 2), rd8(c.split + kSpRoutes + 3), rd8(c.part + kPtMod1));
    route(c, rd8(c.split + kSpRoutes + 4), rd8(c.split + kSpRoutes + 5), rd8(c.part + kPtMod2));
    route(c, rd8(c.split + kSpRoutes + 6), rd8(c.split + kSpRoutes + 7), rd8(c.part + kPtMod2));
}

// ---------------------------------------------------------------------------------------------------------------
// voice callbacks

// cb 0x3c28 voice_relevel: recomputes the TL of a live voice.
void cb_relevel(const VoiceArg& v) {
    const uint32_t vel = rd8(v.rec + kVrVel);  // r7
    const NoteCtx c = voice_context(v.rec, v.regs);
    const uint32_t tl = compute_tl(c, rd8(c.split + kSpCurve), vel, rd8(c.zone + kZGain) >> 1);
    const uint32_t level = tl ^ 0xff;
    wr8(v.rec + kVrLevel, level);
    voice_write_tl(v.rec, v.regs, level);
}

// cb 0x3d08 voice_repitch
void cb_repitch(const VoiceArg& v) {
    const uint32_t key = rd8(v.rec + kVrKey);
    const NoteCtx c = voice_context(v.rec, v.regs);
    const Pitch p = compute_pitch(c, key);
    wr32(v.rec + kVrCents, p.cents);
    const uint32_t r0 = apply_pitch_sweep(v.rec, v.regs, p.octfns);
    wr32(v.regs + 0x18, r0);
}

// cb 0x4ce4: the modulation routes of a live voice (CC 1 / 2). UNVERIFIED: never ran in the reference sessions.
void cb_remod(const VoiceArg& v) { mod_routes(voice_context(v.rec, v.regs)); }

// cb 0x338c (note off)
void cb_release(const VoiceArg& v) {
    const uint32_t f = rd8(v.rec + kVrFlags);
    if (f & 0x08) return;
    if (f & 0x01) {  // hold: release pending
        wr8(v.rec + kVrFlags, f | 0x02);
        return;
    }
    if (f & 0x20) return;
    wr8(v.rec + kVrFlags, f | 0x20);
    voice_key_off(v.regs);
    voice_to_released(v.ch);
}

// cb 0x47e8: frees a voice not owned by ICS (flags 0x14)
void cb_free(const VoiceArg& v) {
    if (rd8(v.rec + kVrFlags) & 0x14) return;
    voice_free(v.ch);
}

// cb 0x47c8: frees a music voice (flag 0x40 clear)
void cb_free_music(const VoiceArg& v) {
    if (rd8(v.rec + kVrFlags) & 0x40) return;
    cb_free(v);
}

// cb 0x47d8: frees an SE voice (flag 0x40 set)
void cb_free_se(const VoiceArg& v) {
    if (!(rd8(v.rec + kVrFlags) & 0x40)) return;
    cb_free(v);
}

// cb 0x4bd0 (CC 0x40 hold): UNVERIFIED: never ran in the reference sessions.
void cb_hold(const VoiceArg& v) {
    uint32_t f = rd8(v.rec + kVrFlags) & 0xfe;
    const uint32_t d2 = ev_d2(v.r0);
    if (d2 != 0) f |= 1;
    wr8(v.rec + kVrFlags, f);
    if (d2 != 0) return;
    if (f & 0x02) voice_key_off(v.regs);  // the pending release (bit 1 stays set, no move to the released list)
}

// cb 0x4c08 (CC 0x78 all sound off): UNVERIFIED: never ran in the reference sessions.
void cb_sound_off(const VoiceArg& v) {
    if (((v.r0 >> 24) & 0xf) == (rd8(v.rec + kVrStatus) & 0xf)) voice_free(v.ch);
}

// ---------------------------------------------------------------------------------------------------------------
// part callbacks

// cb 0x4804: controllers reset, then pan / coarse / fine from the combination entry
void cb_part_reset(const PartArg& p) {
    const uint32_t part = part_rec(p.index);    // r7
    const uint32_t entry = rd32(part + kPtEntry);  // r6
    part_reset_controllers(part);
    wr8(part + 0xb, rd8(entry + 0xb));
    wr8(part + 0xc, rd8(entry + 0xc));
    wr8(part + 0xd, rd8(entry + 0xd));
}

// cb 0x4840: part+0x10 = f_3210(sl = bank record, part)
void cb_part_level(const PartArg& p) {
    const uint32_t part = part_rec(p.index);
    wr8(part + kPtLevel, part_bank_level(p.bank, part));
}

// cb 0x487c: coarse tune of a music part. UNVERIFIED: never ran in the reference sessions.
void cb_part_coarse(const PartArg& p) {
    const uint32_t part = part_rec(p.index);
    if (rd8(part + kPtFlags) & 1) return;
    wr8(part + kPtCoarse, ev_d2(p.ev) - 0x40);
}

// a part callback storing d2 at a part offset (0x3c08, 0x4c30, 0x4c4c, 0x4c68, 0x4c84, 0x4cc8)
template <uint32_t kOff>
void cb_part_set_d2(const PartArg& p) {
    wr8(part_rec(p.index) + kOff, ev_d2(p.ev));
}

// cb 0x4ca0: part pan (DIPAN of d2). UNVERIFIED: never ran in the reference sessions.
void cb_part_pan(const PartArg& p) { wr8(part_rec(p.index) + kPtPan, pan_to_dipan(ev_d2(p.ev))); }

// ---------------------------------------------------------------------------------------------------------------
// note off (0x3364) and the mono note stack

// f_34c4 (r0 = key, r1 = part): removes key from the note stack part+0x28..0x2b.
void note_stack_remove(uint32_t key, uint32_t part) {
    const uint32_t b0 = rd8(part + kPtStack + 0);
    const uint32_t b1 = rd8(part + kPtStack + 1);
    const uint32_t b2 = rd8(part + kPtStack + 2);
    const uint32_t b3 = rd8(part + kPtStack + 3);
    if (b3 == key) {
    } else if (b2 == key) {
        wr8(part + kPtStack + 2, b3);
    } else if (b1 == key) {
        wr8(part + kPtStack + 1, b2);
        wr8(part + kPtStack + 2, b3);
    } else if (b0 == key) {
        wr8(part + kPtStack + 0, b1);
        wr8(part + kPtStack + 1, b2);
        wr8(part + kPtStack + 2, b3);
    } else {
        return;
    }
    wr8(part + kPtStack + 3, 0xff);
    uint32_t n = rd8(part + kPtStackCount);
    if (n != 0) n -= 1;
    wr8(part + kPtStackCount, n);
}

// f_3418 mono_release (r0 = ev, r1 = part): when the released key was the sounding one and the stack still holds
// notes, queues an A0 00 38 (no stack push for the next note) and a note on of the previous key.
// UNVERIFIED: never ran in the reference sessions.
void mono_release(uint32_t ev, uint32_t part) {
    const uint32_t key = ev_d1(ev);  // r6
    note_stack_remove(key, part);
    if (rd8(part + kPtStackKey) != key) return;
    if (rd8(part + kPtStackCount) == 0) return;
    const uint32_t prev = rd8(part + kPtStack);  // f_34bc
    event_push(0xa0003800);
    event_push((ev & 0x0f0000ff) | 0x90000000 | (rd8(part + kPtStackVel) << 8) | (prev << 16));
}

// cb 0x33dc
void cb_note_off_part(const PartArg& p) {
    const uint32_t part = part_rec(p.index);  // r6
    if (rd32(part + kPtMode) & 0xc0c0) mono_release(p.ev, part);
}

// 0x3364: note off
void note_off() {
    for_voices(0x338c, kChanKeyPort, cb_release);
    for_parts_of_channel(0x33dc, cb_note_off_part);
}

// ---------------------------------------------------------------------------------------------------------------
// mono / exclusive hooks (0x1ec0..0x2278). UNVERIFIED beyond the first test of each: no part had mode bits 0xc0c0
// and no zone had a class (zone[0x22] & 0x83) in the reference sessions.

// f_2044 note_stack_push (r0 = ev, r1 = part)
void note_stack_push(uint32_t ev, uint32_t part) {
    const uint32_t skip = g8(kGNoStackPush);
    sg8(kGNoStackPush, 0);
    if (skip == 1) return;
    const uint32_t key = ev_d1(ev);
    wr8(part + kPtStackKey, key);
    wr8(part + kPtStackVel, ev_d2(ev));
    wr32(part + kPtStack, (rd32(part + kPtStack) << 8) | key);
    uint32_t n = rd8(part + kPtStackCount);
    if (n != 4) n += 1;
    wr8(part + kPtStackCount, n);
}

// f_1f00 mono_legato (r0 = part mode word; r8 / sb / sl / fp = the note context): returns r0 = G+0xbd.
uint32_t mono_legato(const NoteCtx& c, uint32_t mode) {
    sg32(kGSaveR8, c.zone);
    sg32(kGSaveSb, c.split);
    sg32(kGSaveSl, c.bank);
    sg32(kGSaveFp, c.part);
    uint32_t legato, result;
    if (mode & 0x40) {
        if (rd8(c.part + kPtStackCount) == 0) {
            sg8(kGMonoResult, 0);
            return g8(kGMonoResult);
        }
        legato = (mode & 0x8000) ? 2 : 1;
        result = 1;
    } else {
        legato = 0;
        result = 0;
    }
    sg8(kGMonoMode, legato);
    sg8(kGMonoResult, result);
    if (g8(kGHookDone) == 1) return g8(kGMonoResult);
    const uint32_t key = g32(kGEvent) & kChanPort;  // r8
    for (uint32_t ch = 0; ch < 64; ++ch) {
        const uint32_t rec = vrec(ch);    // sl
        const uint32_t regs = vregs(ch);  // lr
        if ((rd8(rec + kVrFlags) & 0x94) != 0x80) continue;
        if ((rd32(rec + kVrEvent) & kChanPort) != key) continue;
        if (g8(kGMonoMode) == 0) {
            voice_key_off_fast(vregs(rd8(rec + kVrCh)));  // 0x2004
            continue;
        }
        // legato: pitch and TL of the new note into the playing voice (lr), with the saved context
        NoteCtx saved;
        saved.zone = g32(kGSaveR8);
        saved.split = g32(kGSaveSb);
        saved.bank = g32(kGSaveSl);
        saved.part = g32(kGSaveFp);
        saved.regs = regs;
        sg32(kGPitch, initial_pitch(saved));
        sg8(kGTl, initial_tl(saved));
        wr8(rec + kVrKey, g8(kGEventKey));
    }
    sg8(kGHookDone, 1);
    return g8(kGMonoResult);
}

// f_1ec0 mono_hook (fp = part): true (NE) when the note must not start a voice.
bool mono_hook(const NoteCtx& c) {
    if ((rd32(c.part + kPtMode) & 0xc0c0) == 0) return false;
    // UNVERIFIED: never ran in the reference sessions (0x1ed0)
    const uint32_t r7 = mono_legato(c, rd32(c.part + kPtMode));
    note_stack_push(g32(kGEvent), c.part);
    return r7 != 0;
}

// f_2108 / f_2184: frees the voices of class 0x80 (same channel, key, port) / 0x81 (same channel, port, group).
// The voice is freed through its record +0x16 (sb, fp), the record itself being the loop's sl.
void exclusive_free(uint32_t pattern, uint32_t mask, bool by_group, uint32_t group) {
    const uint32_t key = g32(kGEvent) & mask;  // r8
    for (uint32_t ch = 0; ch < 64; ++ch) {
        const uint32_t rec = vrec(ch);
        if ((rd32(rec + kVrFlags) & 0x8380) != pattern) continue;
        if ((rd32(rec + kVrEvent) & mask) != key) continue;
        if (by_group && rd8(rec + kVrGroup) != group) continue;
        voice_free(rd8(rec + kVrCh));
    }
}

// f_2210: true (NE) when a class 0x82 voice of the same channel, port and group exists.
bool exclusive_busy(uint32_t group) {
    const uint32_t key = g32(kGEvent) & kChanPort;
    for (uint32_t ch = 0; ch < 64; ++ch) {
        const uint32_t rec = vrec(ch);
        if ((rd32(rec + kVrFlags) & 0x8380) != 0x8280) continue;
        if ((rd32(rec + kVrEvent) & kChanPort) != key) continue;
        if (rd8(rec + kVrGroup) != group) continue;
        return true;
    }
    return false;
}

// f_20a0 exclusive_hook (r8 = zone): true (NE) when the note must not start a voice. Clobbers r5..r7 (unused by
// the caller).
bool exclusive_hook(uint32_t zone) {
    if (g8(kGHookDone) == 1) return false;
    sg8(kGHookDone, 1);
    const uint32_t cls = rd8(zone + kZClass) & 0x83;
    if (cls == 0) return false;
    // UNVERIFIED: never ran in the reference sessions (0x20c4)
    if (cls == 0x80) {
        exclusive_free(0x8080, kChanKeyPort, false, 0);
        return false;
    }
    if (cls == 0x81) {
        exclusive_free(0x8180, kChanPort, true, rd8(zone + kZGroup));
        return false;
    }
    return exclusive_busy(rd8(zone + kZGroup));
}

// ---------------------------------------------------------------------------------------------------------------
// note on (0x3540)

// f_3a70 part_may_sound (fp = part): false (EQ) when the part's zero-level gate is on and a level is 0.
bool part_may_sound(uint32_t part) {
    if (!(rd8(part + kPtGate) & 1)) return true;
    // UNVERIFIED: never ran in the reference sessions (0x3a7c)
    if (g8(kGMasterVol) == 0) return false;
    if (rd8(part + kPtLevel) == 0) return false;
    if (rd8(part + kPtVolume) == 0) return false;
    if (g8(kGEventVel) == 0) return false;
    return true;
}

// f_3abc portamento_prep (fp = part)
void portamento_prep(uint32_t part) {
    sg32(kGSweep, 0);
    if (!(rd32(part + kPtMode) & 0x8000)) return;
    // UNVERIFIED: never ran in the reference sessions (0x3ad0)
    const uint32_t key = g8(kGEventKey);
    const uint32_t last = rd8(part + kPtLastNote);
    wr8(part + kPtLastNote, key);
    const uint32_t d = last - key;
    if (d == 0) return;
    uint32_t r0 = d << 8;
    sg32(kGSweep, r0);
    const uint32_t r4 = r0;
    const uint32_t steps = (rd32(part + kPtPortaTime) & 0xffff) >> 3;
    if (steps > 1) {
        r0 = sdiv(r0, steps);
        if (r0 == 0) r0 = (r4 & 0x80000000) ? 0xffffffff : 1;
    }
    wr32(part + kPtSweepRate, r0);
}

// f_37a4 voice_start (fp = part, r8 = zone, sb = split, sl = bank record)
void voice_start(NoteCtx c) {
    if (!part_may_sound(c.part)) return;
    uint32_t ch;
    if (!voice_alloc(rd8(c.part + kPtFlags), rd8(c.zone + kZPrio) + 0x80, ch)) return;
    c.regs = vregs(ch);  // lr = r7
    list_append((rd8(c.part + kPtFlags) & 1) ? kListSe : kListMusic, ch);
    sg8(kGPairCh, ch);
    uint32_t rec = vrec(ch);  // r6
    sg32(kGNewVrec, rec);
    wr32(rec + kVrEvent, g32(kGEvent));
    wr8(rec + kVrPart, g8(kGNotePart));
    wr32(rec + kVrZone, c.zone);
    wr32(rec + kVrSplit, c.split);
    uint32_t flags = 0x80;
    if (rd8(c.part + kPtFlags) & 1) flags |= 0x40;
    if (rd8(c.zone + kZFlags) & 0x80) flags |= 0x08;
    if (rd8(c.part + kPtHold) != 0) flags |= 0x01;
    wr8(rec + kVrFlags, flags);
    wr8(rec + kVrGroup, rd8(c.zone + kZGroup));
    wr8(rec + kVrPrio, rd8(c.zone + kZPrio) + 0x80);
    wr8(rec + kVrClass, rd8(c.zone + kZClass) & 0x83);
    const uint32_t sweep = g32(kGSweep);
    wr32(rec + kVrSweep, sweep);
    wr8(rec + kVrSweepOn, sweep != 0 ? 1 : 0);
    wr8(rec + kVrZero0b, 0);
    wr8(rec + kVrLoopKo, 0);
    wr32(rec + kVrIcsLayer, 0);

    // envelope and LFO (u16 fields read with rotating ldr)
    const uint32_t env1 = rd32(c.zone + kZEnv1) & 0xffff;
    const uint32_t env2 = rd32(c.zone + kZEnv2) & 0xffff;
    const uint32_t lfo = rd32(c.zone + kZLfo) & 0xffff;
    wr32(c.regs + 0x10, env1);
    wr32(c.regs + 0x14, env2);
    wr32(c.regs + 0x1c, lfo);
    const uint32_t flv0 = rd32(c.zone + kZFilter) & 0x7ff;
    if (flv0 == 0) {
        wr8(c.regs + 0x28, 0x20);  // LPOFF
    } else {
        // UNVERIFIED: never ran in the reference sessions (filter EG setup, 0x38dc..0x3968)
        wr32(c.regs + 0x2c, flv0 << 2);
        wr32(c.regs + 0x30, (rd32(c.zone + kZFilter + 2) & 0x7ff) << 2);
        wr32(c.regs + 0x34, (rd32(c.zone + kZFilter + 4) & 0x7ff) << 2);
        wr32(c.regs + 0x38, (rd32(c.zone + kZFilter + 6) & 0x7ff) << 2);
        wr32(c.regs + 0x3c, (rd32(c.zone + kZFilter + 8) & 0x7ff) << 2);
        wr32(c.regs + 0x40, ((rd8(c.zone + 0x11) << 5) | (rd8(c.zone + 0x13) >> 3)) & 0x1f1f);
        wr32(c.regs + 0x44, ((rd8(c.zone + 0x15) << 5) | (rd8(c.zone + 0x17) >> 3)) & 0x1f1f);
        wr8(c.regs + 0x28, rd8(c.zone + 0x19) >> 3);
    }

    // pan, direct level, DSP send
    const uint32_t pan = voice_pan(c);
    wr8(c.regs + 0x24, pan);
    sg8(kGPan, pan);
    uint32_t disdl = rd8(c.zone + kZDisdl);
    if (disdl & 0x80) disdl = rd8(c.part + kPtDisdl);
    wr8(c.regs + 0x25, disdl & 0xf);
    const uint32_t isel = (rd8(c.zone + kZIselSel) & 0x80) ? rd8(c.part + kPtIsel) : rd8(c.zone + kZIsel);
    wr8(c.regs + 0x20, isel);

    // sample
    const SampleLoc s =
        sample_lookup(g32(kGBankBase), rd32(c.zone + kZSample) & 0xffff, rd32(c.zone + kZSampleOff) & 0xffff);
    wr32(c.regs + 0x04, s.addr_lo);
    wr32(c.regs + 0x00, s.addr_hi);
    wr32(c.regs + 0x08, s.lsa);
    wr32(c.regs + 0x0c, s.lea);
    sg32(kGLayerSample, g32(kGSample));

    // pitch and level
    sg32(kGPitch, initial_pitch(c));
    sg8(kGTl, initial_tl(c));
    rec = g32(kGNewVrec);
    wr32(rec + kVrCents, g32(kGPitch));
    wr8(rec + kVrLevel, g8(kGTl));
    wr8(rec + kVrPan, g8(kGPan));
    wr8(rec + kVrPair, 0xff);

    mod_routes(c);
    apply_pitch_sweep(g32(kGNewVrec), c.regs, 0);  // r0 = what f_4d0c left: unused unless the sweep is on
    keyon_queue(g8(kGPairCh));
    stereo_pair(c.part, c.zone);
}

// f_364c split_select_zone (r0 = split offset word; fp = part, sl = program)
void split_select_zone(uint32_t part, uint32_t prog, uint32_t r0) {
    const uint32_t off = r0 & 0xffff;
    if (off == 0) return;
    NoteCtx c;
    c.part = part;
    c.split = prog + off;     // sb
    c.bank = g32(kGBankRec);  // sl
    c.zone = 0;
    c.regs = 0;
    sg32(kGSplit, c.split);
    const uint32_t type = rd8(rd32(part + kPtProgPtr));
    uint32_t zone;  // r8
    if (type == 1) {
        // drum map
        const uint32_t z0 = c.split + kSpZones;
        const uint32_t key = g8(kGEventKey);
        if (key > rd8(z0 + 1)) return;  // bhi
        const int32_t d = (int32_t)key - (int32_t)rd8(z0);
        if (d < 0) return;  // bmi
        const uint32_t zoff = rd32(z0 + (uint32_t)d * 2 + 2) & 0xffff;
        if (zoff == 0) return;
        zone = c.split + zoff;
        sg32(kGZone, zone);
    } else if (type == 2) {
        // indexed
        const uint32_t last = rd32(c.split + kSpCount) & 0xffff;  // r7
        const uint32_t idx = g8(kGEventKey) | ((g8(kGEventPort) & 0xf0) << 3);
        if (idx > last) return;
        zone = c.split + kSpZones + (idx << 6);
        sg32(kGZone, zone);
    } else {
        // melodic: the first zone whose top key is >= the key; G+0xac keeps the first zone
        const uint32_t vel = g8(kGEventVel);
        if (vel < rd8(c.split + kSpVelLow)) return;
        if (vel > rd8(c.split + kSpVelHigh)) return;
        zone = c.split + kSpZones;
        sg32(kGZone, zone);
        int32_t n = (int32_t)rd8(c.split + kSpCount);  // r7: subs / bpl
        for (;;) {
            if (g8(kGEventKey) <= rd8(zone + kZTop)) {
                c.zone = zone;
                if (mono_hook(c)) return;
                voice_start(c);
                return;
            }
            zone += 0x40;
            if (--n < 0) return;
        }
    }
    // 0x3764: drum and indexed zones check the velocity range of the zone
    const uint32_t vel = g8(kGEventVel);
    if (vel < rd8(zone + kZVelLow)) return;
    if (vel > rd8(zone + kZVelHigh)) return;
    c.zone = zone;
    if (exclusive_hook(zone)) return;
    voice_start(c);
}

// cb 0x3594 part_note_on (fp = part index)
void cb_part_note_on(const PartArg& p) {
    sg8(kGNotePart, p.index);
    const uint32_t part = part_rec(p.index);       // fp
    const uint32_t prog = rd32(part + kPtProgPtr);  // sl
    if (!(rd8(part + kPtFlags) & 0x80)) return;
    const uint32_t entry = rd32(part + kPtEntry);
    const uint32_t key = g8(kGEventKey);
    if (key < rd8(entry + kCeKeyLow)) return;
    if (key > rd8(entry + kCeKeyHigh)) return;
    const uint32_t vel = g8(kGEventVel);
    if (vel < rd8(entry + kCeVelLow)) return;
    if (vel > rd8(entry + kCeVelHigh)) return;
    portamento_prep(part);
    split_select_zone(part, prog, rd32(prog + 0x8));
    split_select_zone(part, prog, rd32(prog + 0xa));
    split_select_zone(part, prog, rd32(prog + 0xc));
    split_select_zone(part, prog, rd32(prog + 0xe));
}

// 0x3540: note on (velocity 0 is a note off)
void note_on(uint32_t ev) {
    if (ev_d2(ev) == 0) {
        note_off();
        return;
    }
    const uint32_t bank = bank_rec(ev & 0xf);
    sg32(kGBankBase, rd32(bank + kBkBase));
    sg32(kGBankRec, bank);
    sg8(kGKeyOnCount, 0);
    sg8(kGHookDone, 0);
    for_parts_of_channel(0x3594, cb_part_note_on);
    keyon_flush();
}

// ---------------------------------------------------------------------------------------------------------------
// program change (0x3b30), pitch bend (0x3be0)

// UNVERIFIED: never ran in the reference sessions.
void program_change() {
    for_parts_of_channel(0x3ba8, [](const PartArg& p) { wr8(part_rec(p.index) + kPtProgram, ev_d1(p.ev)); });
    const uint32_t bank = event_bank_rec(g32(kGEvent));  // r4
    const uint32_t map = event_channel_map(g32(kGEvent));
    const uint32_t first = rd8(map);
    if (first == 0xff) return;
    const uint32_t prog = resolve_program(bank, part_rec(first));
    if (prog == 0) return;
    sg32(kGProgram, prog);
    for_parts_of_channel(0x3bc4, [](const PartArg& p) { wr32(part_rec(p.index) + kPtProgPtr, g32(kGProgram)); });
}

void pitch_bend() {
    for_parts_of_channel(0x3c08, cb_part_set_d2<kPtBend>);
    for_voices(0x3d08, kChanPort, cb_repitch);
}

// ---------------------------------------------------------------------------------------------------------------
// Bx controllers (0x495c, table 0x4984)

void controller(uint32_t ev) {
    const uint32_t d1 = ev_d1(ev);
    if (d1 > 0x7f) return;
    switch (jump(kBxTable, d1 << 1)) {
        case 0x4a84:  // CC 0: bank select. UNVERIFIED: never ran in the reference sessions.
            for_parts_of_channel(0x4c30, cb_part_set_d2<kPtBankSel>);
            return;
        case 0x4a98:  // CC 1. UNVERIFIED: never ran in the reference sessions.
            for_parts_of_channel(0x4c4c, cb_part_set_d2<kPtMod1>);
            for_voices(0x4ce4, kChanPort, cb_remod);
            return;
        case 0x4aac:  // CC 2. UNVERIFIED: never ran in the reference sessions.
            for_parts_of_channel(0x4c68, cb_part_set_d2<kPtMod2>);
            for_voices(0x4ce4, kChanPort, cb_remod);
            return;
        case 0x4ad4:  // CC 7: volume
            for_parts_of_channel(0x4c84, cb_part_set_d2<kPtVolume>);
            for_voices(0x3c28, kChanPort, cb_relevel);
            return;
        case 0x4afc:  // CC 0x27. UNVERIFIED: never ran in the reference sessions.
            for_parts_of_channel(0x4c84, cb_part_set_d2<kPtVolume>);
            return;
        case 0x4b10: {  // CC 0xa: pan. UNVERIFIED: never ran in the reference sessions.
            for_parts_of_channel(0x4ca0, cb_part_pan);
            const uint32_t r4 = g8(kGEventVel);
            // cb 0x4b94: voices whose zone takes the part's pan
            for_voices(0x4b94, kChanPort, [r4](const VoiceArg& v) {
                const uint32_t zone = rd32(v.rec + kVrZone);
                if (!(rd8(zone + kZPan) & 0x80)) return;
                const uint32_t dipan = pan_to_dipan(r4);
                wr8(v.rec + kVrPan, dipan);
                voice_write_pan(v.rec, v.regs, dipan);
            });
            return;
        }
        case 0x4b3c:  // CC 0x2a. UNVERIFIED: never ran in the reference sessions.
            for_parts_of_channel(0x4ca0, cb_part_pan);
            return;
        case 0x4b50:  // CC 0x40: hold. UNVERIFIED: never ran in the reference sessions.
            for_parts_of_channel(0x4cc8, cb_part_set_d2<kPtHold>);
            for_voices(0x4bd0, kChanPort, cb_hold);
            return;
        case 0x4b78:  // CC 0x78: all sound off. UNVERIFIED: never ran in the reference sessions.
            for_voices(0x4c08, 0xf, cb_sound_off);
            return;
        case 0x4b90: return;
        default: halt("controller: unexpected case in table 0x4984"); return;
    }
}

// ---------------------------------------------------------------------------------------------------------------
// A0 events (0x4304) and A4 events (table 0x56ec)

// 0x44b0: an A0 event parsed from a sequence (port bit 6 clear) also runs the ring path.
void a0_from_track() {
    const uint32_t ev = g32(kGEvent);
    if (!(ev & 0x40)) direct_command(ev);
}

// A0 00 xx (0x4408, table 0x4430 on d2)
void a0_reset(uint32_t ev) {
    const uint32_t d2 = ev_d2(ev);
    if (d2 > 0x3f) return;
    switch (jump(kA0ResetTable, d2 << 1)) {
        case 0x44cc:  // 1: all_reset
            ics_stop_all();
            for_voices(0x47e8, 0, cb_free);
            for_parts_of_all_banks(0x4804, cb_part_reset);
            a0_from_track();
            return;
        case 0x44e4:  // 2. UNVERIFIED: never ran in the reference sessions.
            for_voices(0x47c8, 0, cb_free_music);
            for_parts_of_all_banks(0x4804, cb_part_reset);
            a0_from_track();
            return;
        case 0x44f0:  // 3. UNVERIFIED: never ran in the reference sessions.
            for_voices(0x47d8, 0, cb_free_se);
            a0_from_track();
            return;
        case 0x44fc:  // 0x11: the port's voices
            for_voices(0x47e8, 0xf, cb_free);
            for_parts_of_one_bank(0x4804, cb_part_reset);
            a0_from_track();
            return;
        case 0x4508:  // 0x12: the port's music voices
            for_voices(0x47c8, 0xf, cb_free_music);
            for_parts_of_one_bank(0x4804, cb_part_reset);
            a0_from_track();
            return;
        case 0x4514:  // 0x13: the port's SE voices
            for_voices(0x47d8, 0xf, cb_free_se);
            a0_from_track();
            return;
        case 0x4570:  // 4: ics_reset
            ics_stop_all();
            return;
        case 0x4580:  // 8: stereo
            wr8(kCommon + 1, (rd8(kMailbox + 0x11) & 0x7f) | 0);
            return;
        case 0x4588:  // 9: mono
            wr8(kCommon + 1, (rd8(kMailbox + 0x11) & 0x7f) | 0x80);
            return;
        case 0x45a8:  // 0xa. UNVERIFIED: never ran in the reference sessions.
            sg8(kGFlags1, g8(kGFlags1) | 2);
            return;
        case 0x45b4:  // 0xb. UNVERIFIED: never ran in the reference sessions.
            sg8(kGFlags1, g8(kGFlags1) & 0xfd);
            return;
        case 0x45c0:  // 0xf. UNVERIFIED: never ran in the reference sessions.
            sg8(kGFlags1, g8(kGFlags1) | 1);
            return;
        case 0x45cc:  // 0x10. UNVERIFIED: never ran in the reference sessions.
            sg8(kGFlags1, g8(kGFlags1) & 0xfe);
            return;
        case 0x45dc:  // 0x20: start_block_move
            sg8(kGBlockMove, 1);
            return;
        case 0x45e8:  // 0x38: the next mono note on does not push the note stack. UNVERIFIED: never ran.
            sg8(kGNoStackPush, 1);
            return;
        case 0x44b0: a0_from_track(); return;
        case 0x44c8: return;
        default: halt("a0_reset: unexpected case in table 0x4430"); return;
    }
}

// a bank record level byte (0x4630..0x4648): [bank + off] = d2 & 0x7f, then the part levels and the TLs
void a0_bank_level(uint32_t off) {
    for_bank_record([off](uint32_t ev, uint32_t bank) { wr8(bank + off, ev_d2(ev) & 0x7f); });  // cb 0x4868
    for_parts_of_bank(0x4840, cb_part_level);
    for_voices_of_port(0x3c28, cb_relevel);
}

// A0 d1 xx (0x4304, table 0x4388 on d1)
void event_a0(uint32_t ev) {
    const uint32_t d1 = ev_d1(ev);
    if (d1 > 0x3f) return;
    switch (jump(kA0Table, d1 << 1)) {
        case 0x4408: a0_reset(ev); return;
        case 0x45f4:  // 1: master volume. UNVERIFIED: never ran in the reference sessions.
            sg8(kGMasterVol, ev_d2(ev) & 0x7f);
            for_voices(0x3c28, 0, cb_relevel);
            return;
        case 0x461c:  // 2: the port's music voices. UNVERIFIED: never ran in the reference sessions.
            for_voices_of_port(0x47c8, cb_free_music);
            a0_from_track();
            return;
        case 0x4630: a0_bank_level(0x14); return;  // 4
        case 0x4638: a0_bank_level(0x16); return;  // 5
        case 0x4640: a0_bank_level(0x15); return;  // 0x10
        case 0x4648:  // 0x11. UNVERIFIED: never ran in the reference sessions.
            a0_bank_level(0x17);
            return;
        case 0x4680:  // 7: coarse tune. UNVERIFIED: never ran in the reference sessions.
            for_parts_of_bank(0x487c, cb_part_coarse);
            for_voices_of_port(0x3d08, cb_repitch);
            return;
        case 0x46a4:  // 0x18: start_bank_transfer
            sg8(kGBankXfer, 1);
            return;
        case 0x46b0:  // 0x19: select_combination(fp = port, sl = d2)
            select_combination(g32(kGEvent) & 0xf, ev_d2(g32(kGEvent)));
            return;
        case 0x46d0:  // 0x1a. UNVERIFIED: never ran in the reference sessions.
            sg8(kGG4, ev_d2(ev) & 0xf);
            return;
        case 0x46e4:  // 0x1b: byte 0x802800. UNVERIFIED: never ran in the reference sessions.
            wr8(kCommon, ev_d2(ev) & 0xf);
            return;
        case 0x46fc: {  // 0x1c: bank level byte +6, then the port's TLs
            uint32_t bank;
            const uint32_t level = event_bank_level(ev, bank);
            wr8(bank + kBkLevel, level);
            for_voices(0x3c28, 0xf, cb_relevel);
            return;
        }
        case 0x4724:  // 0x28: part gate on. UNVERIFIED: never ran in the reference sessions.
            for_parts_of_channel_d2(0x48a8, [](const PartArg& p) {
                const uint32_t part = part_rec(p.index);
                wr8(part + kPtGate, rd8(part + kPtGate) | 1);
            });
            return;
        case 0x4738:  // 0x29: part gate off. UNVERIFIED: never ran in the reference sessions.
            for_parts_of_channel_d2(0x48c4, [](const PartArg& p) {
                const uint32_t part = part_rec(p.index);
                wr8(part + kPtGate, rd8(part + kPtGate) & 0xfe);
            });
            return;
        case 0x474c:  // 0x30. UNVERIFIED: never ran in the reference sessions.
            sg8(kGG2, ev_d2(ev) & 0xf);
            return;
        case 0x4760: {  // 0x38: re-select the bank's combination. UNVERIFIED: never ran in the reference sessions.
            const uint32_t slot = ev_d2(ev) & 0xf;  // fp (and r8)
            const uint32_t bank = bank_rec(slot);   // sb
            const uint32_t index = rd8(bank + kBkCombo);  // sl
            if (index == 0xff) return;
            wr8(bank + kBkCombo, 0xff);
            select_combination(slot, index);
            return;
        }
        case 0x47a4:  // 0x39: MIDI out. UNVERIFIED: never ran in the reference sessions.
            midi_out_push(0xf1000000 | (ev_d2(ev) << 16));
            return;
        case 0x44b0: a0_from_track(); return;
        case 0x44c8: return;
        default: halt("event_a0: unexpected case in table 0x4388"); return;
    }
}

// A4 (table 0x56ec on (ev >> 20) & 7): DSP effects
void event_a4(uint32_t ev) {
    switch (jump(kA4Table, (ev >> 19) & 0xe)) {
        case 0x5758: dsp_effect_load(g8(kGFxBank), ev_d2(ev)); return;
        case 0x5774: efx_set_level(ev_d2(ev) & 0xf, ev_d1(ev) & 0xf); return;
        case 0x579c:  // UNVERIFIED: never ran in the reference sessions.
            efx_set_pan(ev_d2(ev) & 0x7f, ev_d1(ev) & 0xf);
            return;
        case 0x57c4: sg8(kGFxBank, ev_d2(ev)); return;
        case 0x56fc: return;  // 3..6: b 0x44c8
        default: halt("event_a4: unexpected case in table 0x56ec"); return;
    }
}

// Ax (0x42c4, table 0x42e4 on the status low nibble)
void event_driver(uint32_t ev) {
    switch (jump(kAxTable, ((ev >> 24) & 0xf) << 1)) {
        case 0x4304: event_a0(ev); return;
        case 0x432c: event_a1(ev); return;  // UNVERIFIED (sound_driver_a123.cpp)
        case 0x4334: event_a2(ev); return;
        case 0x433c: event_a3(ev); return;
        case 0x4358: event_a4(ev); return;
        case 0x4360: ics_command_a5(ev); return;
        case 0x4368: ics_command_a7(ev); return;  // UNVERIFIED
        case 0x4384: ics_set_control(ev); return;
        case 0x44b0: a0_from_track(); return;  // A8..AD from a sequence
        case 0x44c8: return;                   // AE, AF
        default: halt("event_driver: unexpected case in table 0x42e4"); return;
    }
}

}  // namespace

// f_427c dispatch_event
void dispatch_event(uint32_t ev) {
    sg32(kGEvent, ev);
    const uint32_t hi = ev >> 28;
    if (hi < 8) return;
    switch (rd32(kStatusTable + ((hi & 7) << 2))) {
        case 0x3364: note_off(); return;
        case 0x3540: note_on(ev); return;
        case 0x42c4: event_driver(ev); return;
        case 0x495c: controller(ev); return;
        case 0x3b30: program_change(); return;  // UNVERIFIED
        case 0x3bdc: return;                    // Dx
        case 0x3be0: pitch_bend(); return;
        case 0x3c24: return;  // Fx
        default: halt("dispatch_event: unexpected case in table 0x42a4"); return;
    }
}

// f_1e14 steal_lowest_prio (r5 = threshold). UNVERIFIED: never ran in the reference sessions.
bool steal_lowest_prio(uint32_t priority, uint32_t& ch) {
    if (g8(kGSeCount) == 0) return false;
    // f_1e50
    uint32_t threshold = priority;  // r5
    uint32_t above = 0xff;          // r6
    uint32_t equal = 0xff;          // r4
    uint32_t cur = rd8(kListSe + 1);  // head
    for (;;) {
        const uint32_t rec = vrec(cur);
        const uint32_t next = rd8(rec + kVrNext);
        const uint32_t prio = rd8(rec + kVrPrio);
        if (next == 0xff) break;
        if (prio > threshold) {
            above = cur;
            threshold = prio;
        } else if (prio == threshold) {
            equal = cur;
        }
        cur = next;
    }
    uint32_t pick;
    if (above != 0xff) {
        pick = above;
    } else if (equal != 0xff) {
        pick = equal;
    } else {
        return false;
    }
    list_unlink(kListSe, pick);
    ch = pick;
    return true;
}

}  // namespace vs2::snd
