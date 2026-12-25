# SNDDRV.BIN: analysis of the live ARM7 sound driver

The game's AICA sound driver ("AM2/AICAsoundDrv991008/Ver1.76vs", 59,776 bytes, `extract/B/SNDDRV.BIN`) is read here
statically, using the 700 live block starts in `tools/recomp/arm_live.txt` and the block counts of the four play sessions
in `work/out/armcount_{77,303,7,145}.txt`. This document is meant to be enough to write a native C++ replacement from.

How to read the claims:
- Everything is cited by ARM address. "Inferred" marks a claim drawn from the shape of the code, or from code that
  never ran, rather than from a value seen or a path that executed.
- Counts are **block-entry counts summed over the 4 sessions**. Cite only the count of a block start (the entry of a
  function or case).
  - The recompiler (`tools/recomp/armrecomp.py`) continues a block past conditional branches, for up to 24
    instructions. An instruction inside a block may therefore have run fewer times than the block's count.
  - An FIQ return resumes at an arbitrary PC, which adds a few spurious block starts in the middle of code.
- "Dead" means no block start in the range ever ran in the four sessions.

Notation:
- `G` is the driver's global block at 0xb200. Register `ip` (r12) holds 0xb200 at all times; it is set at 0x5d8 and
  again in the FIQ handler at 0xd04. `G+x` means 0xb200+x.
- `MB` is the mailbox base 0x40. The code addresses it as `[r7/fp/sl/r8 = 0x40, #off]`; this document always gives the
  absolute sound RAM address.
- `vregs(ch)` = 0x800000 + ch*0x80 (AICA voice registers). `COMMON` = 0x802800.
- `vrec(ch)` = 0xc800 + ch*0x40 (driver voice record).

> **Note on `work/arm/live_listing.txt`.** `tools/arm_listing.py` stops printing a block at any mnemonic that starts
> with "b", which includes `bic` and every conditional branch, so many live instructions are missing from that listing
> (for example 0x668 and 0x788..0x7cc). The live set is therefore larger than 3,044 instructions. Counted under the
> recompiler's block rule it is about 4,400 instructions. The analysis aids used for this document are a full
> disassembly with literal values, a live listing with block-start counts, and a memory-access cross-reference. They
> were generated in a session scratchpad, and the scripts are easy to rebuild from capstone.

---

## 0. Summary

**Overall structure.** The driver is a classic cooperative design: one main loop with ten polling services, plus one
timer FIQ at ~1 kHz.
- Mailbox, command ring and bank data are shared with the SH-4 in sound RAM, at fixed addresses.
- The music engine is MIDI-like:
  - Commands from the SH-4 ring, and events from up to 16 sequence players ("tracks"), become 32-bit events
    `status<<24 | d1<<16 | d2<<8 | port`.
  - Events go through a 256-entry queue and are dispatched by status nibble: note off/on, controller, pitch bend, and
    the A0/A4/A5/A6 driver commands.
- Notes are rendered by resolving the DTPK bank's tables and programming one AICA voice per zone. A bank is resolved
  through combination → part → program → split → zone → sample.
- A second engine, "ICS", drives continuous sounds from a 0..255 control value through piecewise-linear curves. Its
  data is the DTPK +0x34 table and its records are at 0xe000.

**What the hot loops are:**

| block | count | what it is |
|---|---|---|
| 0x0a94 | 210,594,554 | Inner loop of the voice-status monitor (f_0a04 state 0). It scans the 64 voice records for the next active one, about 17 iterations per main-loop pass. **It is not the main loop.** |
| 0x6c50 / 0x699c | 193,166,357 / 181,097,548 | Per-track loop of f_6990 (the track parser), 16 tracks per main-loop pass. |
| 0x0a64 | 84,480,997 | Same monitor: scans the 8 monitor-request records at 0x100 (none was ever requested). |
| 0x1160 | 42,755,272 | Per-voice service: 8 voices per pending timer tick (portamento/pitch sweep only). |
| 0x6940 / 0x68f4 | 42,697,120 / 40,083,089 | f_68c8 (FIQ) loop over the 16 tracks: wait countdown and fades. |
| 0x1190 | 38,438,935 | f_1160's return for an inactive voice. |
| 0x066c | 12,068,714 | **The main loop** (0x66c..0x6e4, ten calls per pass). |
| 0x001c | 5,344,414 | FIQ vector; every entry is level 1 (timer B). |

**Interrupts.**
- The only live interrupt is AICA timer B, FIQ level 1, reloaded with 0xd4 at prescale field 0 (÷1). It overflows
  every 44 samples, i.e. at 1002.27 Hz.
- MIDI-in (SCIPD bit 3, level 2) is enabled by the driver but masked off by the SH-4 right after boot.
- No other source is enabled. The 1-sample interrupt (bit 10) is pending at all times but never enabled.

**Biggest risks.** Section 6 gives the full list. The main ones:
- The timing is defined relative to the emulator's 128 ARM instructions per sample and its level-triggered FIQ. Every
  timer period produces **two** FIQ entries (one nested), so "exact" can only mean exact relative to that model.
- Voice freeing depends on reading back the AICA's EG state, EG level and play position.
- Many reachable features never ran in the sessions: the filter EG, mono/legato, portamento, program change, MIDI
  in/out, and the pause descriptor.

---

## 1. Function map

**Calling convention.**
- **Call:** `stmdb sp!,{pc}` (the ARM7 stores the instruction address + 12), then `mov r0,r0`, then `b target`. The
  return address is the instruction after the `b`.
- **Return:** `ldm sp!,{pc}`.
- **Indirect calls:** the same push, then `mov pc,rX` or `ldr pc,[rX]`.
- **Arguments:** in r0..r3 and also in "context" registers chosen by the caller (r6..fp). Typical contexts:
  `sl`/`sb` = vrec, `fp`/`r7`/`r8` = vregs, `sb` = channel.
- **Results:** in r0, often also in the Z flag (a success return uses `cmp sp,#0`, giving NE) and in r4..r7 as side
  outputs (f_0bcc, f_0be8, f_1c9c, f_1d20, f_2cbc).
- **Callbacks:** iterators take a function pointer stored at G+0xe8 and call it once per matching item.

Each row gives the entry address, the end of the range, a proposed name, what the function does, its callers, and the
entry-block count summed over the 4 sessions.

### 1.1 Reset, vectors, init

| entry | end | name | does | callers | count |
|---|---|---|---|---|---|
| 0x0000 | | `vec_reset` | `b 0x590`. | reset | 4 |
| 0x0004..0x0018 | | `vec_other` | All `b 0x11cc` (undefined, SWI, aborts, IRQ). | — | 0 |
| 0x001c | | `vec_fiq` | `b 0xcfc`. | FIQ | 5,344,414 |
| 0x11cc | 0x11e4 | `halt` | Masks IRQ and FIQ and spins. | vectors | 0 |
| 0x0590 | 0x066c | `boot` | Masks IRQ/FIQ and zeroes r0..lr. ip = 0xb200, sp = 0xb100 (main stack 0xb000..0xb0ff). Clears 0xb000..0xffff (20,476 words; the image is all zero beyond 0xa95b). Then calls f_0c7c, f_5928, f_57f4, f_1624, f_16d8, f_1864, f_0c14, f_11fc. Stores 'INIT' (0x54494e49) to **0x5c**, the SH-4's ready flag, and unmasks IRQ/FIQ at 0x668. | reset | 4 |
| 0x0c7c | 0x0cac | `checksum` | Sums the words 0x580..0xa958 and stores the negated sum at **0x58**. | boot | 4 |
| 0x5928 | 0x5970 | `dsp_reset` | Sets the 16 EFSDL/EFPAN words (0x802000+4i) from table 0x5908 (all 0x0010). Zeroes 0x803000..0x803bff (COEF/MADRS/MPRO) and 0x804000..0x8045c7 (TEMP/MEMS/MIXS/EFREG/EXTS). G+0x19 = 0xff. Uses f_58f4 and f_5970. | boot, f_5824 | 130 |
| 0x57f4 | 0x5824 | `ram_top_clear` | memset(top−0x20000, 0x20000, 0x60006000); top = 2 or 8 MB from [0x51] bit 1. | boot | 4 |
| 0x1624 | 0x16c0 | `aica_init` | Writes the common registers (section 4.1), calls f_2bd8 (voice init) and f_16c0 (EXTS). | boot | 4 |
| 0x16c0 | 0x16d8 | `exts_init` | 0x802040 = 0x1f, 0x802044 = 0x0f (EXTS0/1 pan only, level 0). | f_1624 | 4 |
| 0x2bd8 / 0x2bfc | 0x2c58 | `voices_init` / `voice_regs_init` | For ch 0..63: +0x00 = 0x8000, +0x28 = 0xff04, +0x2c..0x3c = 0x1ff7, every other register 0. | f_1624 | 4 / 256 |
| 0x16d8 | 0x1864 | `tables_init` | See the list after this table. | boot | 4 |
| 0x1864 | 0x189c | `dsp_ring_config` | Looks up (top, RBL/RBP, bytes) with f_189c. Sets G+0x84 = top, G+0x90 = bytes, **0x802804** = RBL/RBP, 0xdf0c/0xdf10 = bytes / RBL-RBP. Then calls f_1950. | boot, f_11fc | 494 |
| 0x189c | 0x18d0 | `ring_config_lookup` | 16-byte entries of table 0x18d0, index = 4*(8 MB ? 1 : 0) + G+0x1a. The 2 MB entries are {0x200000, 0x3f8/0x23f0/0x43e0/0x63c0, 16/32/64/128 KB}. | f_1864 | 494 |
| 0x1950 | 0x1984 | `publish_free_space` | avail = G+0x84 − G+0x80 − G+0x90. [**0x88**] = avail − G+0x8c (G+0x8c is always 0); [**0x8c**] = avail − G+0x88. | f_1864 | 494 |

**What `tables_init` (f_16d8) sets up:**
- **Copies:** 0x1aec → G+0x80 (0x20 bytes: {0x10000 bank base, 0x200000 top, 0, 0, 0x4000 ring bytes, …}). 0x1b0c →
  0xb3a0 (pointer table {0xdc00, 0xd800, 0xb800, 0xe650}, apparently for the host).
- **Slot snapshots:** 0xb240 and 0xb3c0 are set to −1.
- **Free rings:** 0xdfc0 and 0xdf80 are filled with 0..63.
- **Part maps:** 0xd800..0xdbff = 0xff.
- **Voice and bank records:**
  - vrec(n)+0x16 = n.
  - Each 0xdc00 record gets +0x16/+0x17 = 0x40.
  - The 8 records at 0x100 + n*0x60 get +1 = 0x40 and +0x18 = n.
- **Globals:**

  | field | value | meaning |
  |---|---|---|
  | G+0x18 | 0 | |
  | G+0x1c | 0 | |
  | G+0x111 | 0 | |
  | G+0x19 | 0xff | |
  | G+0x1b | 0xff | |
  | G+9 | 0xff | |
  | G+0x114 | 0x20 | |
  | G+5 | 0x7f | master level |
  | G+6 | 0x20 | |
  | G+0x30 | 0x19 | |
  | G+0x31 | 0xa | |
  | G+0x1a | 0 | |

- **0xdf00 descriptor:** {0, 0x803000, 0xc00, 0x20000, 0x63c0}.

### 1.2 Main loop and its services (called once per pass, in this order)

| entry | end | name | does | count |
|---|---|---|---|---|
| 0x066c | 0x06e8 | `main_loop` | Calls 6e8, 770, 898, 91c, 9d4, a04, 29b0, fd0, 734, 6990, then `b 0x66c`. | 12,068,714 |
| 0x06e8 | 0x0734 | `drain_events` | With FIQ masked: f_2870 pops one event. If there is one, calls f_427c. Loops `while (--n >= 0)` with n = G+2, which is never written (0), so it dispatches **at most one event per pass**. | 12,068,714 (86,134 events) |
| 0x0770 | 0x083c | `read_command_ring` | Section 2.3. Drains the whole ring each pass unless the event queue is full. | 12,068,714 (67,312 ring words) |
| 0x0840 | 0x0898 | `echo_command` | Debug echo of A0 commands to MIDI out when G+1 == 1. G+1 is never set, so it never fires. | 67,312 |
| 0x0898 | 0x091c | `bank_rescan_poll` | State machine on G+0xa (the bank-transfer handshake, section 2.4). | 12,068,714 |
| 0x091c | 0x09d4 | `block_move_poll` | State machine on G+0xb. Copies at most 0x400 bytes per pass from [0x90] to [0x94]. | 12,068,714 |
| 0x09d4 | 0x0a04 | `pause_poll` | While byte [0xdf00] != 0: writes 0xff to 0xdf01 and spins; then writes 0. Inferred: the host can freeze the driver while it rewrites DSP state. The SH-4 code never uses it. | 12,068,714 |
| 0x0a04 | 0x0bcc | `voice_monitor` | Section 3.3. Frees voices whose sample or envelope has ended, using MSLC/SGC/EG/CA readback. | 12,068,714 |
| 0x0bcc | 0x0be8 | `monitor_req_ptr` | r8 = 0x100 + G[0x112]*0x60 (via f_55fc), r7 = COMMON. | 12,068,714 |
| 0x0be8 | 0x0c14 | `monitor_voice_ptrs` | ch = G[0x111]; r6 = vregs(ch), r7 = COMMON, sb = ch, sl = vrec(ch). | 21,023,224 |
| 0x55fc | 0x5610 | `monitor_req_addr` | Returns 0x100 + r0*0x60. | 12,068,714 |
| 0x29b0 | 0x2a3c | `midi_out_service` | If SCIPD bit 9 (MIDI output) is set: pops a word from the MIDI-out queue (f_2a3c) and writes 1..3 bytes to MOBUF 0x80280c, depending on the status. The emulator never sets bit 9, so only the SCIPD read runs. | 12,068,712 |
| 0x2a3c | 0x2a84 | `midi_out_pop` | Queue at 0xde00: read index G+0xc9, count G+0xca. | 0 |
| 0x2938 | 0x2980 | `midi_out_push` | Write index G+0xc8, count G+0xca, 63 words. | 0 |
| 0x0fd0 | 0x115c | `voice_service_tick` | With FIQ masked: if G+0x20 (pending ticks) != 0, decrements it; otherwise returns. Then group g = G[0x25] & 0x3f, G[0x25] += 8, and f_1160 runs on voices g..g+7. Then the dividers (section 3.2). | 12,068,712 (5,344,409 with a tick) |
| 0x0734 | 0x0770 | `pass_stats` | With FIQ masked: G+0x28 = G+0x2c (FIQ ticks since the last pass), G+0x2c = 0. [0xe8] = max([0xe8], that value). | 12,068,712 |
| 0x6990 | 0x6c5c | `track_parse` | For each of the 16 tracks at 0xe650: while the wait is <= 0, parses the event stream and pushes events (section 2.6). | 12,073,171 (incl. 4,459 tail jumps from f_6e24) |

### 1.3 Interrupt handler

| entry | end | name | does | count |
|---|---|---|---|---|
| 0x0cfc | 0x0dd8 | `fiq_handler` | sl = MB, fp = COMMON, ip = G. On the first entry ever (G+8 != 1), sets the FIQ sp = 0xb200 (FIQ stack 0xb100..0xb1ff) and G+8 = 1. Pushes r0..r8 and lr, with the SPSR in r8. Branches on the interrupt level byte **0x802d00**: 1 → 0xd60, 2 → 0xe20, otherwise straight to the exit at 0xd3c. | 5,344,414 |
| 0x0d60 | | `fiq_timer` | TIMB (**0x802894**) = 0xd4; G+0x20++ (pending ticks), G+0x38++ (tick count). If G+3 (busy latch) == 1, goes to 0xdcc. Otherwise G+3 = 1, unmasks FIQ/IRQ (0xd9c), calls f_68c8 and f_0dd8, masks again and clears G+3. At 0xdcc: SCIRE (**0x8028a4**) = 0x80 (acknowledge timer B), then the exit. | 5,344,414 (outer half 2,672,207) |
| 0x0d3c | | `fiq_exit` | Writes byte 1 to **0x802d04** four times (INTClear), pops, restores the SPSR, returns with `subs pc, lr, #4`. | 5,344,412 |
| 0x0e20 | 0x0fd0 | `midi_in_handler` (level 2) | Reads MIBUF 0x802808 and parses MIDI input with running status into G+0xc0..0xc4, with system messages at 0xed0 (inferred: it then feeds the event path). SCIRE = 8 at 0xe88. | 0 |
| 0x68c8 | 0x696c | `track_timer_tick` | [0xe95c]++. For each of the 16 tracks with flags & 0x80 and not (flags & 0x21): wait −= step (+0x14 −= +0x04). If flags & 2 (fading): level +0x1c = clamp(+0x1c + rate +0x20, 0, 0x7f0000). [0xe958] is a tick skip/catch-up adjust (dead paths at 0x6964 and 0x6970). | 2,672,207 (0x6940: 42,697,120 = 16 per call) |
| 0x0dd8 | 0x0e1c | `fiq_stats` | G+0x2c++. [0xec] = max([0xec], G+0x180 queue depth). Every 50 calls (G+0x26): [0xe8] = G+0x28, [0xec] = G+0x180. | 2,672,205 |

### 1.4 Command ring, event queue, event dispatcher

| entry | end | name | does | callers | count |
|---|---|---|---|---|---|
| 0x2870 | 0x28a8 | `event_pop` | Queue 0xb400..0xb7ff; read index G+0x14 (bytes, wraps at 0x400); count G+0x180. Z = 1 when empty. | 6e8 | 12,068,714 |
| 0x28a8 | 0x2900 | `event_push(r0)` | Masks FIQ. If the count is < 0x100, stores the event at 0xb400 + G+0x10 and advances the index. **When full, the event is dropped silently.** | 770, 6990 | 86,134 |
| 0x6e24 | 0x75a8 | `direct_command(ev)` | Handles ring words with status 0xA0 (sub-code d1 through table 0x6e54) and 0xA8..0xAD (start sequence), synchronously from the ring reader. Section 2.3. | 770, 1984, 44bc | 43,046 |
| 0x427c | 0x44cc | `dispatch_event(ev)` | G+0xe0 = ev (bytes e0 = port, e1 = d2, e2 = d1, e3 = status). Status < 0x80 is ignored. Otherwise table 0x42a4 on (status>>4)&7: 8 → 3364, 9 → 3540, A → 42c4, B → 495c, C → 3b30, D → 3bdc, E → 3be0, F → 3c24. Every case ends `b 0x44c8` (return). | 6e8 | 86,134 |

The event cases (all reached through f_427c):

| entry | event | does | count |
|---|---|---|---|
| 0x3364 | 8x note off | Every voice with (vrec+4 & 0x0f7f00ff) == (ev & mask), i.e. same channel, key and port, gets callback 0x338c. Then the channel's parts get callback 0x33dc. | 7,673 |
| 0x338c | cb | Voice flag 0x08: nothing. 0x01 (hold): set 0x02 (pending). Otherwise, if 0x20 is clear: set 0x20, key off with f_2b1c, move to the released list with f_2278. | 23,412 |
| 0x33dc | cb | If part+0x20 & 0xc0c0 (mono/legato): f_3418 (dead). | 7,673 |
| 0x3540 | 9x note on | Velocity 0 is a note-off. Otherwise G+0xa4 = bank base, G+0xb4 = bank record, G+0xa2 = G+0xa3 = 0; callback 0x3594 over the channel's parts (f_2654); then f_22b0 (group key-on). Section 2.7. | 12,232 |
| 0x42c4 | Ax driver | Halfword table 0x42e4 on the low nibble: A0 → 4304, A4 → 4358, A5 → 4360, A6 → 4384, A8..AD → 44b0; A1/2/3/7 dead; AE/AF ignored. | 65,226 |
| 0x495c | Bx CC | Table 0x4984 on d1 ≤ 0x7f. Only d1 = 7 ran (0x4ad4): part+0xa = d2 (callback 0x4c84) for the parts, then callback 0x3c28 (TL refresh) for the voices of (port, channel). Entries for d1 = 0, 1, 2, 0xa, 0x27, 0x2a exist but are dead. | 848 |
| 0x3be0 | Ex bend | part+0x12 = d2 (callback 0x3c08; in a sequence stream the Ex data byte is placed in d2); callback 0x3d08 re-pitches the voices of (port, channel). | 718 |
| 0x3b30 | Cx program | Would set part+3 and part+4 (program pointer through f_2ce0/f_2cf4/f_2dac). | 0 |
| 0x3bdc / 0x3c24 | Dx / Fx | No-op. | 0 |

The A0 event cases (status A0 with port bit 6 set, i.e. the queued copy of a ring A0 word; d1 through table 0x4388,
and d2 through table 0x4430 when d1 = 0):

| entry | A0 code | does | count |
|---|---|---|---|
| 0x44cc | d1=0, d2=1 | `all_reset`: f_64e0 (ICS stop all); every voice gets callback 0x47e8 (release); every bank's parts get callback 0x4804. | 4 |
| 0x4570 | d2=4 | `ics_reset`: f_64e0. | 421 |
| 0x4580 / 0x4588 | d2=8 / 9 | Byte 0x802801 = ([0x51]&0x7f) \| 0 or \| 0x80 (MONO bit). | 8 / 1 |
| 0x44fc / 0x4508 / 0x4514 | d2=0x11 / 0x12 / 0x13 | Release the voices of the port (all / those without flag 0x40 / those with flag 0x40) through callbacks 0x47e8 / 0x47c8 / 0x47d8 → f_1c20. 0x11 and 0x12 then reset the parts (callback 0x4804); 0x13 continues to 44b0. | 1,342 / 723 / 3,637 |
| 0x45dc | d2=0x20 | `start_block_move`: G+0xb = 1. | 222 |
| 0x4630 / 0x4638 / 0x4640 | d1=4 / 5 / 0x10 | bankrec+0x14 / +0x16 / +0x15 = d2&0x7f (callback 0x4868 via f_2488). Each part +0x10 = f_3210 (callback 0x4840). The port's voices get callback 0x3c28 (TL refresh). | 188 / 184 / 30,191 |
| 0x46a4 | d1=0x18 | `start_bank_transfer`: G+0xa = 1 (handshake, section 2.4). | 490 |
| 0x46b0 | d1=0x19 | `select_combination`: f_139c(port, d2). | 85 |
| 0x46fc | d1=0x1c | bankrec+6 = d2 (f_2cbc), then a TL refresh of the port's voices. This is also the target of the sequencer's level fades. | 2,225 |
| 0x44b0 | A0 from a track | If port bit 6 is clear (the event came from a sequence), calls f_6e24(ev). | 6,299 |

The A4/A5/A6 event cases:

| entry | event | does | count |
|---|---|---|---|
| 0x5758 | A4, d1 bits 4-6 = 0 | f_5824(G+0x18, d2): load DSP effect preset d2. | 156 |
| 0x57c4 | A4, bits 4-6 = 7 | G+0x18 = d2 (effects bank id). | 156 |
| 0x5774 | A4, bits 4-6 = 1 | f_59b4(d2&0xf, d1&0xf): EFSDL byte of DSP output d1&0xf = d2. | 894 |
| 0x5e18 | A5, bits 4-6 = 7 | G+0x1c = d2 (ICS bank id). | 70 |
| 0x5c98 | A5, bits 4-6 = 0 | `ics_start`: f_661c; if not active, f_5cbc(d2). | 70 |
| 0x5da8 | A5, bits 4-6 = 1 | ICS rec+8 = d2 (volume). If active, rebuilds an A6 word (f_6690) and goes to 5e28. 0x5db0..0x5dd0 (bits 4-6 = 2..5 → rec+9..0xe) are dead. | 11,783 |
| 0x5e28 | A6 | `ics_set_control`: value = d2 (+0x80 if bit 20 is set and rec+0x11 != 0); rec+0xf = value. 0 → key off the layers (f_65c4). Otherwise every layer runs f_5ee4. | 23,362 |

Callbacks and iterators of the event cases:

| entry | role | does | count |
|---|---|---|---|
| 0x47c8 / 0x47d8 / 0x47e8 | cb | Skip a voice with flags & 0x14; otherwise f_1c20. 47c8 requires flag 0x40 clear, 47d8 requires it set. | 1,015 / 729 / 1,795 |
| 0x4804 | cb | f_2ef8(part), then copy prog+0xb..0xd to part+0xb..0xd. | 8,094 |
| 0x4840 | cb | part+0x10 = f_3210. | 34,339 |
| 0x4868 | cb | [bankrec + r4] = d2&0x7f. | 30,563 |
| 0x4c84 / 0x3c08 | cb | part+0xa = d2 / part+0x12 = d2 (0x3c08: `(ev>>8)&0xff` stored to part+0x12). | 848 / 718 |
| 0x2488 / 0x24f0 / 0x24b8 | iter | `for_bank_record(cb)`: fp = 0xdc00 + port*0x20, then cb. Port nibble 0xf means every bank (0x24b8, dead). | 30,563 |
| 0x251c / 0x254c / 0x25e0 | iter | `for_parts_of_bank(cb)`: walks the 64 bytes of map 0xd800 + port*0x40 (0xff skips the rest of a group of 4) and calls cb with fp = 0xb800 + idx*0x40. Port 0xf → every bank (0x254c). | 30,563 / 4 / 32,628 |
| 0x2654 / 0x2cf4 | iter | `for_parts_of_channel(cb)`: the 4 bytes at 0xd800 + port*0x40 + ch*4. | 20,908 |
| 0x26f8 / 0x271c | iter | `for_voices(cb, mask)`: every active voice without flags 0x14 whose (vrec+4 & mask) == (ev & mask). Mask 0xf = the port; 0 when the port is 0xf. Context: sl = vrec, fp = vregs, sb = ch. | 30,563 / 47,733 |
| 0x2788 | iter | `for_voices_of_slot(cb)` (used by f_1984). | 561 |
| 0x2cbc | helper | r4 = 0xdc00 + port*0x20; returns d2&0x7f. | 2,225 |

### 1.5 Sequencer (tracks)

| entry | end | name | does | count |
|---|---|---|---|---|
| 0x6990 | 0x6c5c | `track_parse` | Section 2.6. Table 0x6c60 on the status high nibble gives the data-byte count: 6abc (8x, Cx: 1 byte), 6ab0 (9x, Ax, Bx, Fx: 2 bytes), 6a7c (Dx: rewritten as a 9x note-on when track+1 bit 7 is set), 6aa0 (Ex: one byte into d2). | 12,073,171 |
| 0x6c84 | 0x6dc8 | `track_meta_A0` | An A0 event inside a stream, by d1: 0 → mode bits from table 0x6dcc (dead); 0x20 → sync (dead); 0x24 → [0xb3b0] (dead). | 170 |
| 0x6dd8 | 0x6e20 | `track_kill_linked` | At a track end: clears every other track with flags 0x80\|0x20 and the same group (+0x28). | 4,362 |
| 0x7290 | 0x75a8 | `start_sequence` | Ring code A8..AD (inside f_6e24). Section 2.6. Ends `b f_6990`. | 4,481 |
| 0x6e80 | | `track_stop_family` | A0 d1 = 0, by d2 through byte table 0x6ec4 and word table 0x6ee0: 1 → 6f00 stop all (4); 0x11 → 6f9c stop the tracks of the port (1,903); 0x12 → 6fe4 port, track+1 bit 7 clear (723); 0x13 → 700c port, bit 7 set (3,637). 2/3 dead. | 6,919 |
| 0x706c | | `track_fade_out` | A0 d1 = 0xa: first matching track: flags \|= 6, +0x20 = −T, with T from u16 table 0x7190. | 593 |
| 0x70ec / 0x713c / 0x7034 | | `pause` / `resume` / `arm_fade_in` | A0 d1 = 2 / 3 / 9. | 0 |

### 1.6 Notes: part → zone → voice (MIDI note engine)

| entry | end | name | does | count |
|---|---|---|---|---|
| 0x3594 | | `part_note_on` (cb) | G+0xa0 = part index. Requires part[0] bit 7 and note/velocity inside the combination entry's ranges (entry+4..5, +6..7). Then f_3abc, then f_364c for each split offset at prog+8/+a/+c/+e. | 11,669 |
| 0x364c | 0x37a4 | `split_select_zone` | Picks the zone by program type: 0 = melodic (top key), 1 = drum map, 2 = indexed. Calls f_1ec0 or f_20a0 (mono / exclusive hooks, effectively inactive), then f_37a4. | 46,676 |
| 0x37a4 | 0x3a70 | `voice_start` | Allocates a voice (f_1d20), fills vrec, programs the voice registers (section 2.7), queues the voice for key-on (f_236c). | 11,669 |
| 0x3a70 | | `part_may_sound` | If part[1] bit 0, Z (no sound) when G+5, part+0x10, part+0xa or the velocity is 0. | 11,669 |
| 0x3abc | | `portamento_prep` | G+0xb8 = 0; part+0x20 bit 15 → delta from the last note (never taken). | 11,669 |
| 0x3c78 / 0x3f2c | | `voice_initial_tl` / `compute_tl` | TL formula, section 2.7. | 11,669 / 77,064 |
| 0x3c28 / 0x3cb0 / 0x3d6c | | `voice_relevel` (cb) / `voice_write_tl` / `voice_context` | Recomputes the TL of a live voice: vregs+0x29 = ~vrec+0x15; f_30e4 for stereo pairs (dead). | 65,395 / 65,395 / 66,631 |
| 0x3d54 / 0x3fd0 / 0x324c / 0x3168 | | `initial_pitch` / `compute_pitch` / `bend_cents` / `cents_to_octfns` | Pitch, section 2.7. | 11,669 / 12,905 / 12,905 / 12,905 |
| 0x3d08 | | `voice_repitch` (cb) | vrec+0x18 = f_3fd0; vregs+0x18 = f_232c(…). | 1,236 |
| 0x407c | | `voice_pan` | DIPAN, section 2.7. | 11,669 |
| 0x40ec / 0x41d4 | | `sample_lookup` / `bank_alias` | SA/LSA/LEA from the DTPK sample table. The alias path (G+0 == 1) is dead. | 12,583 |
| 0x4d0c / 0x4d70 / 0x4e58 / 0x3014 | | `mod_routes` / `route_dispatch` / `lfo_depth_mod` / `scale_add_clamp` | 4 modulation routes per split; table 0x4d9c; only destination 15 (PLFOS into vregs+0x1c) ran. | 11,669 / 46,676 / 7,697 / 7,697 |
| 0x3d9c / 0x3df8 / 0x30e4 | | `stereo_pair` / `copy_to_pair` / `pair_pan` | Second voice for stereo samples (G+0x161 is always 0xff, so dead). | 11,669 / 914 / 0 |
| 0x2ef8 / 0x2f90 | | `part_reset_controllers` | part[0x13..0x16] = 0, [0x24] = 0, [0x25] = 0xff, word [0x28] = −1, [0x12] = 0x40, [0x26] = 60. **Also zeroes bytes +0x2a/+0x2b of every split, inside the bank data in sound RAM.** | 10,180 / 27,260 |
| 0x3210 | | `part_bank_level` | clamp(bank+0x14 + 2*(bank+0x16 − 0x40), 0, 0x7f), or +0x15/+0x17 when part[0] bit 0. | 36,425 |
| 0x31e8 / 0x3204 | | `clamp_add` / `clamp_add2` | clamp(a + b − 0x40, 0, max) / clamp(a + 2b − 0x80, 0, max). | 91,096 / 81,973 |
| 0x30a0 / 0x30b4 | | `pack_nibbles` / `pan7_to_dipan` | (a&15)<<4 \| (b&15); DIPAN = byte table 0x30c4[x>>2]. | 45,548 each |
| dead | | | 0x3418 (mono release), 0x1f00/0x2210 (mono and exclusive), 0x2fb0 (sdiv32), 0x3270 (random pitch; uses 0x810004 and code bytes as its source, inferred), 0x38dc..0x396c (filter EG setup), 0x4de0 (route destination 10), 0x41a8. | 0 |

### 1.7 Voice allocation and voice registers

| entry | end | name | does | count |
|---|---|---|---|---|
| 0x1d20 | 0x1dc0 | `voice_alloc` | If r0 bit 0 (SE class) and G+0x108 ≥ G+0x114: f_1e14 steals the lowest-priority SE voice (dead). Otherwise f_2c58 pops the free ring. If that fails, f_1dc4 steals the head of the released list; the stolen voice gets f_2b4c and f_678c. Returns NE on success, r6 = ch, r7 = vregs. | 12,583 (steals 758) |
| 0x1c9c | 0x1d1c | `voice_alloc_ics` | f_1d20(1); memset(vrec, 0, 0x40); append to list 0xb308; vrec[0] = flags \| 0xc0; +0x16 = ch; +3 = priority; +0x12 = ICS record index. | 914 |
| 0x1c20 | 0x1c98 | `voice_free` | If vrec flags & 0xc == 0xc and vrec+0x3c != 0: *(vrec+0x3c) = 0xffff0000 (detaches the ICS layer). Then f_2b4c (silence), f_23f4 (unlink from list f_2d80), vrec[0] = 0, f_2c94 (back to the free ring). | 11,799 |
| 0x1dc4 / 0x1e14 | | `steal_released` / `steal_lowest_prio` | Head of 0xb30c / lowest priority (+3) in list 0xb308 (dead). | 758 / 0 |
| 0x2c58 / 0x2c94 | | `free_ring_pop` / `free_ring_push` | Ring 0xdfc0[64]; G+0x100 in use (64 = full), G+0x102 read index, G+0x101 write index. | 12,583 / 11,799 |
| 0x2384 / 0x23f4 / 0x2d80 | | `list_append` / `list_unlink` / `list_of_voice` | Lists {u8 count, head, tail} at 0xb304 (music), 0xb308 (SE class, flag 0x40) and 0xb30c (released, flag 0x20). Links: vrec+0x10 prev, +0x11 next, 0xff = nil. | 18,045 / 18,019 / 11,799 |
| 0x2278 | | `voice_to_released` | Unless flags & 0x40: moves the voice from 0xb304 to 0xb30c. | 5,709 |
| 0x236c / 0x22b0 | | `keyon_queue` / `keyon_flush` | Section 2.7 step 11. | 12,583 / 12,583 |
| 0x2b1c | | `voice_key_off(vregs)` | Byte +1 = (byte & 7) \| 0x80: KYONEX = 1, KYONB = 0. | 10,849 |
| 0x2b4c | | `voice_silence` | Writes, in order: +0x29 = 0xff, +0x28 = 0x20, +0x40 = +0x44 = 0x1f1f, +0x14 = 0x3c1f, byte +1 = 0x80, then 32-bit 0 to +0x00, 04, 08, 0c, 18, 1c, 20, 24. | 12,557 |
| 0x1160 / 0x1194 / 0x232c | | `voice_tick_one` / `pitch_sweep_step` / `apply_pitch_sweep` | v = vrec+0x30; n = v − part+0x18; n = 0 if the sign changed; vrec+0x30 = n. If vrec+0x20 bit 0: vregs+0x18 = f_3168((vrec+0x18 + n) & ~3); bit 0 is cleared at 0. The sweep never became active in the sessions (G+0xb8 was always 0). | 42,755,272 / 4,316,337 / 4,329,242 |
| 0x678c | | `ics_forget_voice` | On a steal: clears the stolen ch from its ICS layer. | 758 |
| 0x2bbc | | `all_voices_write_byte(v, off)` | Used by f_5824 to zero ISEL/IMXL (+0x20) on all 64 voices. | 126 |
| 0x6838 | | `voice_regs_template` | Copies 0x48 bytes from 0x6858 to vregs+0x00..0x44 (ICS voice setup). | 914 |

### 1.8 Banks, slots, parts, block move, DSP

| entry | end | name | does | count |
|---|---|---|---|---|
| 0x0c14 / 0x0c48 | | `slots_snapshot_new` / `slots_commit` | memcpy mirrors 0x60..0x7f → 0xb3c0 and 0x500..0x51f → 0xb3e0 / → 0xb240, 0xb260. Note that commit copies the **live** mirrors again, not the 0xb3c0 snapshot. | 494 / 490 |
| 0x11fc | 0x1358 | `banks_rebuild` | Section 2.4. | 494 |
| 0x1358 / 0x1370 | | `bank_chain_next` / `bankrec_clear` | G+0x88 += bank[8]; sl += bank[8] / rec +0/8/c/10 = 0, bytes +4/6/0x14/0x15 = 0xff. | 2,925 / 4,000 |
| 0x1594 | 0x1624 | `banks_teardown_changed` | From the first slot whose old value differs from the new: every old slot != −1 gets f_1984(0) (kill voices and tracks), f_1a30(slot, 3) (free parts) and f_19e4 (kill ICS). | 490 |
| 0x1984 / 0x19bc | | `slot_kill_voices` / cb | f_6e24(0xa0001100\|slot) (stop tracks), then f_2788 with cb 0x19bc → f_1c20 on every voice of the slot. | 561 / 2,678 |
| 0x19e4 | | `slot_kill_ics` | ICS records with rec[3] == slot → f_5d68. | 561 |
| 0x139c | 0x1448 | `select_combination(slot, idx)` | bankrec+8 = combination list idx, +4 = idx, +0x14 = list[1]; f_1a30(slot, 1); f_1ac8 + f_5824 (DSP effect); f_144c (parts). | 85 |
| 0x144c | 0x14ec | `combination_alloc_parts` | For MIDI channels 0..15: for each list entry with (e[1]&0xf) == ch, takes a part index (f_2a84) into the channel's next free map byte and calls f_14f0. **No bound check on the 4 map bytes (0x14b0).** A full pool aborts the whole function (0x14a8). | 690 |
| 0x14f0 | 0x1590 | `part_init` | memset 0x40; copies entry words +0/+8/+0xc; +0x1c = entry; +4 = f_2dac (program); +0x10 = f_3210; f_2ef8; +0x20..0x23 = prog[2..5]. | 2,086 |
| 0x2dac | 0x2e4c | `resolve_program(bankrec, entry)` | e[0] & 2 → bank + [bank+0x30] (SPI table). Otherwise a two-level u16 table at bank + [bank+0x24], indexed by e[2] then e[3]. Returns 0 on a miss. | 2,086 |
| 0x1a30 / 0x2a84 / 0x2ab4 | | `slot_free_parts` / `part_alloc` / `part_free` | Pool ring 0xdf80[64]; G+0xc in use, G+0xe read index, G+0xf write index. | 646 / 2,086 / 1,984 |
| 0x1ac8 | | `combination_effect` | r0 = list[3] (0xff → bank[0x12]), r1 = list[4]. | 85 |
| 0x2e4c | 0x2eb8 | `find_bank_table(id, field)` | Walks the bank chain for bank[field] == id. Returns the slot and bank + [0x38] (field 0x12, effects) or bank + [0x34] (field 0x11, ICS). | 196 |
| 0x2d5c | | `bank_table28_entry(rec, idx)` | bank + [bank+0x28] + 4 + idx*0x80 (velocity/level curves). | 122,612 |
| 0x2818 / 0x2848 / 0x59ec | | `memcpy32` / `memset32(dst, n, v)` / `memmove32(src, dst, n)` | 59ec is unrolled by 32 words and goes backward when src < dst (the pointers then point at the last word). | 2,110 / 3,570 / 97,250 |
| 0x5824 | 0x58f0 | `dsp_effect_load(id, preset)` | Section 2.8. | 241 (126 loads) |
| 0x57d4 / 0x5970 / 0x599c / 0x59b4 | | `dsp_ring_clear` / `dsp_set_outputs` / `dsp_load_program` / `dsp_set_out_level` | | 126 / 256 / 126 / 894 |

### 1.9 ICS engine (0xe000 records, DTPK +0x34)

| entry | name | does | count |
|---|---|---|---|
| 0x661c | `ics_decode(ev)` | sl = n = (ev>>16)&0xf; fp = 0xe000 + n*0x60; r0 = d2; r1 = rec[0]. | 35,215 |
| 0x5cbc / 0x5d68 | `ics_init` / `ics_clear` | Bind ICS definition idx of bank G+0x1c to the record (section 2.9). | 70 / 84 |
| 0x5ee4 | `ics_layer_eval` | Per layer: if the control value is inside [L4, L5]: on the first time, allocate a voice (f_1c9c), set it up (f_6250) and queue the key-on (f_236c, f_22b0). Then recompute and write TL/pan/pitch/filter/Q/send (f_618c). | 45,548 |
| 0x618c | `ics_layer_write_regs` | vregs +0x18 (32-bit), +0x29, +0x24, +0x38, +0x3c, +0x20, +0x28 from G+0x164..0x16c. | 45,548 |
| 0x6250 | `ics_voice_setup` | Template (f_6838); sample (f_40ec); +0x20 = L[1]; +0x25 = L[8]; AR/RR low 5 bits from L[6]/L[7]; +0x28 = 0x20. | 914 |
| 0x6324, 0x6390/0x63bc/0x66b4, 0x63f4, 0x6428, 0x6468, 0x6498 | `ics_tl`, `ics_pitch`, `ics_pan`, `ics_filter`, `ics_q`, `ics_dsp_send` | Each evaluates one curve (f_6700) and combines it with the record offsets (section 2.9). | 45,548 each |
| 0x6700 | `ics_curve(sel)` | Piecewise-linear curve. | 227,740 |
| 0x64e0 / 0x650c / 0x6584 | `ics_stop_all` / `ics_stop` / (dead) | | 425 / 6,800 / 0 |
| 0x65c4 / 0x6648 | `ics_keyoff_layers` | f_2b1c on each layer's voice; state = 0xffff0000. | 454 / 1,816 |
| 0x6670 / 0x6690 | `ics_vol_table` / `ics_make_msg` | f_2d5c(bankrec, 1) / 0xa6000000 \| (ev&0xf0000) \| (v>0x7f)<<20 \| (v&0x7f)<<8. | 45,548 / 11,579 |

---

## 2. Data: sound RAM map, records and protocols

### 2.1 Sound RAM map

| range | size | contents |
|---|---|---|
| 0x0000-0x001f | 32 | Vectors: reset → 0x590, FIQ → 0xcfc, everything else → 0x11cc (halt). |
| 0x0020-0x003f | 32 | ID string `AM2/AICAsoundDrv991008/Ver1.76vs`. |
| 0x0040-0x00ff | | **Mailbox** (section 2.2), overlapping the image header the SH-4 reads before it copies the image. |
| 0x0100-0x03ff | 8×0x60 | **Monitor request records** (f_0a04 state 0/1): +0 bit 7 = request, +1 = 0x40, +2 = ch, +0x14 = CA written back, +0x18 = index. They are scanned on every pass and were never requested. Inferred: a host-visible "position query". |
| 0x0400-0x04ff | 64×4 | **Command ring**, SH-4 → driver. |
| 0x0500-0x051f | 8×4 | Slot mirrors 8..15. The SH-4 uses 8..11; the driver reads all 16. |
| 0x0520-0x057f | | Image filler (0xff), not used. |
| 0x0580-0xa95b | | Code and constant tables (checksummed by f_0c7c). Tables: 0x18d0 ring configurations; 0x1aec/0x1b0c/0x1b2c init data; 0x30c4 pan map; 0x42a4/0x42e4/0x4388/0x4430/0x4984/0x4d9c/0x56ec/0x5c74/0x6c60/0x6dcc/0x6e54/0x6ec4/0x6ee0 dispatch tables; 0x5908 default EFSDL/EFPAN; 0x6858 voice template; 0x7190 fade rates; 0x7650 FLV table; 0x7750 pan sequences; 0x77d4 FNS table; 0x7ddc built-in sample entries with sample data from 0x888c (inferred; used only for sample index < 0x100, never live). |
| 0xa95c-0xafff | | Unused (zero). |
| 0xb000-0xb0ff | 256 | Main stack (sp = 0xb100, full descending). |
| 0xb100-0xb1ff | 256 | FIQ stack (FIQ sp = 0xb200). |
| 0xb200-0xb3ff | 512 | **Globals G** (section 2.5). Includes the slot snapshots 0xb240 (current) and 0xb3c0 (new), the bank-chain words 0xb280..0xb293, the voice lists 0xb304..0xb30e, the host pointer table 0xb3a0, and 0xb3b0 (meta 0x24 target, dead). |
| 0xb400-0xb7ff | 256×4 | **Event queue.** |
| 0xb800-0xc7ff | 64×0x40 | **Part records** ("instances": one per MIDI part of the selected combination). |
| 0xc800-0xd7ff | 64×0x40 | **Voice records** (one per AICA channel). |
| 0xd800-0xdbff | 16×0x40 | **Part maps**: per bank slot, 16 MIDI channels × 4 part indices (0xff = none). |
| 0xdc00-0xddff | 16×0x20 | **Bank records** (one per slot). |
| 0xde00-0xdefb | 63×4 | MIDI-out queue (dead). |
| 0xdf00-0xdf13 | | Pause / DSP descriptor: {u8 pause, u8 ack, …, +4 0x803000, +8 0xc00, +0xc ring bytes, +0x10 RBL/RBP}. Its address is image header word 0xc0. |
| 0xdf80-0xdfbf | 64 | Part-index free ring. |
| 0xdfc0-0xdfff | 64 | Voice (channel) free ring. |
| 0xe000-0xe5ff | 16×0x60 | **ICS records.** |
| 0xe600-0xe64f | | Key-on group queue (channel numbers, 0xff terminated). |
| 0xe650-0xe94f | 16×0x30 | **Track records** (sequence players). |
| 0xe950-0xe95f | | Track globals: +0 fade-in port, +4 fade-in rate, +8 tick adjust, +0xc tick counter. |
| 0xe960-0xffff | | Cleared at boot, not used. |
| 0x10000-… | | **Bank chain**: DTPK banks packed in slot order. The driver finds bank n by walking from 0x10000 with bank[+8] (file size), skipping slots whose snapshot word is −1. |
| top−ring..top | 16..128 KB | DSP ring (RBL/RBP from table 0x18d0). Filled with 0x60006000 at boot and at every effect load. |

### 2.2 Mailbox (shared with the SH-4)

| addr | width | writer | meaning | SH-4 side (src/game/sound) |
|---|---|---|---|---|
| 0x44 | u32 | ARM | Ring read offset (0..0xfc). | — |
| 0x48 | u32 | ARM | Last ring word, raw. | — |
| 0x4c-0x4f | 4×u8 | ARM | The same word byte-swapped (0x4c = byte 3 … 0x4f = byte 0). | — |
| 0x50 | u32 | SH-4 | RAM mode (0 or 0x200). The driver reads byte 0x51: bit 1 = 8 MB; the low 7 bits are rewritten into 0x802801 together with MONO. | `kDriverMode` |
| 0x54 | u32 | image | Code bytes, 0xe980. | `kImageCodeBytes` |
| 0x58 | u32 | ARM | −sum(words 0x580..0xa958). | — |
| 0x5c | u32 | ARM | 'INIT' once boot is done. | `kDriverReady` |
| 0x60-0x7f | 8×u32 | SH-4 | Slot values 0..7 (−1 = free). | `kSlotMirrorLow` |
| 0x80 / 0x84 | u32 | image | 0xb280 / 0x10000 (bank chain base = SH-4 default position). | `kImageCommandOffset` / `kImageTableOffset` |
| 0x88 | u32 | ARM | Bank space limit = RAM top − 0x10000 − ring bytes (− G+0x8c). | `kLimitWord` (slots.cpp) |
| 0x8c | u32 | ARM | Free bank space = that − the sum of the loaded bank sizes. | — |
| 0x90 / 0x94 | u32 | SH-4 | Block move source / destination (ARM addresses). | `kMoveSource` / `kMoveDestination` |
| 0x98 | u32 | both | Move length; the ARM writes 0 when done. | `kMoveLength` / `kBusyWord` |
| 0xb0 | u32 | SH-4 | Transfer request (1 while the SH-4 copies banks). | `kTransferRequest` |
| 0xb4 | u32 | ARM | Transfer answer (1 = old banks torn down, 0 = rebuilt). | `kTransferAnswer` |
| 0xb8 | u8 | ? | "Active sensing" enable: when 1, f_0fd0 counts G+0x24 down from 250 and would post 0xfe000000 (dead). | — |
| 0xc0 / 0xc4 / 0xc8 | u32 | image | 0xdf00 (pause descriptor) / 0x6e0 (1760 = image size check) / 0xb3a0 (pointer table). | header +196/+200 |
| 0xe8 | u32 | ARM | Stats: FIQ ticks per main-loop pass (peak via f_0734; overwritten every 50 ticks by f_0dd8). | — |
| 0xec | u32 | ARM | Stats: event queue depth (peak, and every 50 ticks). | — |
| 0xf8 | u32 | ARM | Stats: peak voices in use, published every 250 voice-service ticks (f_0fd0 at 0x1150). | — |

### 2.3 Command ring and command words

**Ring layout.** The ring is 64 u32 words at 0x400..0x4ff. The SH-4 producer is `queue_command` in slots.cpp: the slot
must be 0, the command must have bit 7 set, and the write pointer wraps at 0x500.

**Draining (f_0770).** On each pass, while the event queue count G+0x180 != 0x100 and ring[rd] != 0, the driver:
1. stores [0x48] = word and zeroes ring[rd];
2. sets rd = (rd + 4) & 0xff, kept in [0x44];
3. byte-swaps the word.

**Event word.** A ring word with bytes b0..b3 (b0 = bits 0-7) becomes **ev = b0<<24 | b1<<16 | b2<<8 | b3**:

| byte | name | meaning |
|---|---|---|
| b0 | status | the code |
| b1 | d1 | in the SH-4 encoders, bits 8-15 of the command |
| b2 | d2 | bits 16-23 |
| b3 | port | bits 24-31; the low nibble is the bank slot (the SH-4's "voice" argument), port bit 6 marks a ring A0 copy |

The same layout is used by every event, including those parsed from sequences, where port = track+2 (the bank slot).
In G+0xe0..0xe3 the bytes are stored little-endian: e0 = port, e1 = d2, e2 = d1, e3 = status. For notes, d1 is the key
and d2 the velocity.

**Routing by status b0:**
- **0xA0:** `event_push(ev | 0x40)` and then `direct_command(ev)`. The queued copy has port bit 6 set, so f_427c's
  0x44b0 does not run f_6e24 a second time.
- **0xA8..0xAD:** `direct_command(ev)` only (start a sequence).
- **Anything else:** `event_push(ev)`.
- Then, for every word, `echo_command` (inactive).

Observed counts: 37,919 A0, 4,481 A8..AD, and 24,912 others (A4 1,206, A5 11,923, A6 11,783). A7 and B0..FF never came
from the ring.

**A0 command words (`voice_command(voice, code, value)` = voice<<24 | value<<16 | code):**

| SH-4 word | ev | direct path (f_6e24) | event path (f_427c → 42c4 → 4304) |
|---|---|---|---|
| 0x0001_00A0 + v<<24 | A0 00 01 v | stop all tracks | all_reset (voices, parts, ICS) |
| 0x0004_00A0 | A0 00 04 | — | ics_reset |
| 0x0008_00A0 / 0x0009_00A0 | A0 00 08/09 | — | stereo / mono |
| 0x0011_00A0 / 0x0012_00A0 / 0x0013_00A0 | A0 00 11/12/13 v | stop the port's tracks: all / track+1 bit 7 clear / set | release the port's voices: all / without flag 0x40 / with it |
| 0x0020_00A0 | A0 00 20 | — | start block move (`kMoveCommand`) |
| 0x0xx0_04A0 / 05A0 / 10A0 | A0 04/05/10 xx v | — | bank level +0x14 / +0x16 / +0x15 = xx&0x7f, then a TL refresh |
| 0x0000_18A0 | A0 18 00 | — | start bank transfer (`kTransferCommand`) |
| 0x0xx0_19A0 | A0 19 xx v | — | select combination xx |
| 0x0xx0_1CA0 | A0 1C xx v | — | bank level byte +6 = xx (also used by sequence fades) |
| 0x0xx0_02A0 / 03A0 / 09A0 / 0AA0 | A0 02/03/09/0A | pause / resume / arm fade-in / fade-out the port's track (0x7190 rate table) | — |

The direct path leaves d1 = 1, 4..8 and > 0xa without action. Table 0x4388 has dead entries for
d1 = 1, 2, 7, 0x11, 0x1a, 0x1b, 0x28, 0x29, 0x30, 0x38, 0x39.

**A4/A5/A6/A7 (`global_command` / `channel_command`, commands.cpp).** The case is selected by d1 bits 4-6, i.e. ring
bits 12-14, through halfword tables 0x56ec (A4) and 0x5c74 (A5):

| code | first word | second / other words | effect |
|---|---|---|---|
| global 0xA4(v) | `0x70A4 \| (v&0x7f00)<<8`: d1 = 0x70 → 57c4, G+0x18 = v>>8 (effects bank id) | `0xA4 \| (v&0x7f)<<16`: d1 = 0 → 5758, f_5824(G+0x18, v&0x7f) (effect preset) | |
| global 0x10A4(ch, v) | d1 = 0x10\|ch → 5774 | | EFSDL of DSP output ch = v&0xf |
| global 0x20A4 | d1 = 0x20\|ch → entry 2 of 0x56ec | | not run |
| channel 0xA5 pair | d1 = 0x70 → 5e18, ICS bank id | d1 = ch → 5c98, ics_start(definition) | |
| 0x10A5 | 5da8 | | ICS volume |
| 0x20A5..0x50A5 | dead | | ICS rec+9..0xe |
| 0xA6 | 5e28 | | ICS control value (bit 7 of the value goes to ring bit 12 → ev bit 20) |
| 0xA7 / 0x10A7 | 0x4368 (table 0x5c84) | | dead |

The SH-4 encoders and the ARM decoder agree on all of these. (This was re-derived byte by byte: for the second 0xA4 word,
ring bits 16-23 become d2, not d1.) The ICS channel is d1 & 0xf (ring bits 8-11), read by f_661c as (ev>>16) & 0xf.

**A8..AD (start sequence):** see section 2.6.

### 2.4 Bank / slot protocol

The flow matches `slot_upload` / `slot_unload` in sound_ram.cpp:
1. The SH-4 edits its slot table and mirrors (0x60.., 0x500..), then queues **0x18A0**. The 0x46a4 case sets G+0xa = 1.
2. **`bank_rescan_poll` state 1** (f_0898 at 0x8b0, 490 times) waits for [0xb0] == 0. Then it runs f_0c14 (new
   snapshot into 0xb3c0) and f_1594, which tears down every bank from the first changed slot on: tracks stopped, voices
   freed, parts freed, ICS cleared. Then **[0xb4] = 1** and state 2.
3. If later banks must move, the SH-4 sets 0x90/0x94/0x98 and queues **0x002000A0**. The 0x45dc case sets G+0xb = 1.
   - `block_move_poll` state 1 latches src, dst and len&~3 into G+0x140..0x148. When src ≤ dst, both pointers are moved
     to end − 4 and the copy runs backward.
   - State 2 copies at most 0x400 bytes per main-loop pass (f_59ec, 97,028 chunks). The last chunk writes
     **[0x98] = 0**. The SH-4 polls `snd_poll_busy` until then.
4. The SH-4 copies the new bank data itself, then sets **[0xb0] = 1**.
5. **`bank_rescan_poll` state 2** (0x8ec, 113,981 waits) runs `banks_rebuild` (f_11fc), writes **[0xb4] = 0**, and
   returns to state 0. f_11fc does the following:
   - Sets sl = G+0x80 (0x10000) and G+0x88 = 0.
   - Unchanged slots only advance the chain. From the first changed slot on, every slot is rebuilt: the record is
     cleared (f_1370).
   - If the slot value is not −1 and [sl] == 'DTPK':
     - rec+0 = sl (bank base) and rec+0x10 = 0xd800 + slot*0x40.
     - On the first bank ever (G+0x1b == 0xff): G+0x1b = 0 and G+0x1a = bank[0x13], the DSP ring size code, which is
       latched for good.
     - The default combination is set up: entry u16 at combo+2 → rec+0xc, rec+0x15 = entry[1], then f_144c
       allocates the parts.
     - rec+0x14 = 0x7f; G+0x114 = bank[0x1a] (the SE voice limit).
     - f_1358 advances the chain.
   - **A non-free slot without the 'DTPK' tag does not advance the chain** (0x1288), so later banks are looked for at
     the wrong address.
   - Finally f_1864 (ring configuration and free space 0x88/0x8c), f_0c48 (commit the mirrors to 0xb240) and G+0 = 0.

The DTPK fields the driver uses (docs/03; more detail from this code):

| offset | width | meaning |
|---|---|---|
| +0x00 | char[4] | 'DTPK' |
| +0x08 | u32 | size, used for the chain walk |
| +0x11 | u8 | ICS bank id |
| +0x12 | u8 | effects bank id |
| +0x13 | u8 | DSP ring size code 0..3 |
| +0x1a | u8 | SE voice limit |
| +0x20 | u32 | Combination table: u8 count; u16 default offset at +2; u16 offsets at +4+2i. A list has u8 lastIndex, [1] level, [3] effect id (0xff → bank[0x12]), [4] effect preset, then 0x20-byte entries from +8. An entry has [0] flags (bit 0 = SE part / persistent, bit 1 = use the SPI table), [1] low nibble = MIDI channel, [2] program, [3] split selector, +4..7 key and velocity ranges, words +8 and +0xc copied into the part. |
| +0x24 | u32 | Program table: two levels of {u8 count, u16 offsets}. A program has +0 type (0/1/2), [2..5] mode bytes (→ part+0x20), +0xb..0xd defaults, +8/+a/+c/+e u16 split offsets. |
| +0x28 | u32 | Curve table: u32 last index, then 128-byte curves. Used as velocity → level curves (f_3f2c) and as ICS volume curves. |
| +0x2c | u32 | Sequencer table (section 2.6). |
| +0x30 | u32 | SPI table (used when entry[0] bit 1). |
| +0x34 | u32 | ICS table: u8 count, u32 offsets at +4. |
| +0x38 | u32 | Effects table: u32 last index, then entries of 0xc24 bytes. |
| +0x3c | u32 | Sample table: entries of 16 bytes; zone sample index − 0x100 selects an entry. |
| +0x50 / +0x54 | | Bank alias (dead). |

### 2.5 Globals G (0xb200..0xb3ff)

Every field below was seen read or written in a memory-access cross-reference of the live code.

**Bytes G+0x00..0x0f: flags, latches, state machines**

| field | meaning |
|---|---|
| +0x00 | Bank-alias enable (only cleared). |
| +0x01 | Echo mode (never 1). |
| +0x02 | Events per pass − 1 (0). |
| +0x03 | FIQ busy latch. |
| +0x05 | Master level (0x7f). |
| +0x06 | EG free threshold ×16 (0x20). |
| +0x07 | Peak voice count. |
| +0x08 | FIQ stack initialised. |
| +0x09 | Echo last value. |
| +0x0a | Bank rescan state. |
| +0x0b | Block move state. |
| +0x0c / 0x0e / 0x0f | Part pool: count / read / write. |

**G+0x10..0x3f: event queue, DSP ids, tick counters**

| field | meaning |
|---|---|
| +0x10 / 0x14 | Event queue write / read byte offsets. |
| +0x18 / 0x19 | Current effects bank id / preset (0xff = none). |
| +0x1a | DSP ring size code. |
| +0x1b | "First bank" latch. |
| +0x1c | ICS bank id. |
| +0x20 | Pending timer ticks (FIQ ++, voice service −−). |
| +0x24 | Active-sensing countdown (250). |
| +0x25 | Voice-service group cursor (+8 per tick). |
| +0x26 | /50 divider for fiq_stats. |
| +0x28 / 0x2c | FIQ ticks per pass (last / accumulating). |
| +0x30 / 0x31 | /25 and /10 dividers. |
| +0x38 | FIQ entry count. |

**G+0x40..0xff: slot snapshot, bank chain, current event, note-on scratch**

| field | meaning |
|---|---|
| +0x40..0x7f (0xb240) | Current slot snapshot, 16 words. |
| +0x80 | Bank chain base 0x10000. |
| +0x84 | RAM top. |
| +0x88 | Bytes of loaded banks. |
| +0x8c | 0. |
| +0x90 | DSP ring bytes. |
| +0xa0 | Note-on: current part index. |
| +0xa2 | Key-on queue length. |
| +0xa3 | Exclusive / mono latch. |
| +0xa4 | Note-on: bank base. |
| +0xa8 / 0xac / 0xb0 | Note-on scratch (zone, split, program; inferred). |
| +0xb4 | Note-on: bank record. |
| +0xb8 | Portamento start offset. |
| +0xc0..0xc4 | MIDI-in parser state (dead). |
| +0xc8 / 0xc9 / 0xca | MIDI-out queue write / read / count. |
| +0xe0..0xe3 | Current event. |
| +0xe8 | Iterator callback. |

**G+0x100..0x1ff: voice pool and lists, monitor, move, ICS scratch, queue count**

| field | meaning |
|---|---|
| +0x100 / 0x101 / 0x102 | Voices in use / free-ring write / read. |
| +0x104 (0xb304) | List {count, head, tail}: music voices. |
| +0x108 (0xb308) | List: SE-class voices (count used against the limit). |
| +0x10c (0xb30c) | List: released voices. |
| +0x110 / 0x111 / 0x112 | Monitor state / voice / request index. |
| +0x114 | SE voice limit (0x20, or bank[0x1a]). |
| +0x120 | Sample-lookup scratch. |
| +0x140 / 0x144 / 0x148 | Move src / dst / bytes left. |
| +0x160..0x170 | ICS and pair scratch (pitch, TL, pan, FLV, send, Q for f_618c; +0x161 pair voice = 0xff). |
| +0x180 | Event queue count. |
| +0x1a0 (0xb3a0) | Host pointer table. |
| +0x1c0..0x1ff (0xb3c0) | New slot snapshot. |

### 2.6 Tracks (sequence players), 0xe650 + i*0x30, i < 16

**Record layout**

| off | meaning |
|---|---|
| +0x00 | Flags: 0x80 running, 0x01 paused, 0x20 waiting for sync / linked (0x21 is skipped by the timer), 0x02 fading, 0x04 set with 0x02 by fade-out, 0x08/0x10 pending level messages, 0x90/0xa0/0xb0 start variants. |
| +0x01 | Output flags (= header byte 0): bit 7 direct stream / Dx-as-note-on, 0x40 push events to the queue, 0x20 push to MIDI out, 0x10 exclusive, low nibble = exclusive id. |
| +0x02 | Port (bank slot), ORed into every event. |
| +0x03 | Running status. |
| +0x04 | Step (16.16), 0x10000; never changed live. |
| +0x08 | Start id (ev & 0x0fffffff). |
| +0x0c | Segment base. |
| +0x10 | Segment-list pointer, 0xff000000 = none. |
| +0x14 | Wait (16.16): the FIQ subtracts +0x04 every timer period; the parser runs while the integer part is ≤ 0. |
| +0x18 | Data pointer. |
| +0x1c | Level 0..0x7f0000. |
| +0x20 | Fade rate. |
| +0x24 | Last level sent. |
| +0x28 | Group. |
| +0x29 | Sync threshold. |

**Start (ring A8..AD, f_6e24 0x7290):**
- **Lookup:**
  - For banks 0..11: seq = bank + [bank+0x2c], with seq[0] = count − 1 followed by words. A word whose high half
    equals (ev>>16) (= status<<8 | d1) matches.
  - sub = seq + (word & 0xffff). d2 must be ≤ sub[0]; hdr = seq + word[sub+4+4*d2].
  - Not found, or a zero word: no-op (372 times).
- **Track choice:** a track with the same exclusive id or bank, else a free track, else the first track with +1 bit 7.
  **If none qualifies, it spins forever at 0x7500.**
- **Initialisation:** level = 0x7f0000, unless a fade-in was armed through [0xe950]/[0xe954]. Then `b f_6990`.

**Stream format (f_6990):**
- **Events:** a status byte (bit 7) or running status, then 1 or 2 data bytes (table 0x6c60).
- **Delta time:**
  - Bit 7 of the last data byte means "next event at the same time".
  - Otherwise a delta follows: 1 byte, or 2 bytes when b0 bit 7 is set, giving ((b0<<7)|b1) & ~0x4000. b1 bit 7 is not
    masked.
  - The delta is added to +0x14 as delta<<16.
- **Segment end:** byte 0xff.
- **Segment-list words:** 0x00xxxxxx = next segment at base + off; 0x80xxxxxx = emit (word<<8)|port (A0 words go to
  meta); 0x90 = jump; other = last segment; 0xff000000 = track end (f_6dd8, flags = 0).
- **Level changes** are sent as the event `A0 1C level port` → bank+6. Level 0 stops the track.
- **Output:** each event is pushed (+1 & 0x40) or sent to MIDI out (+1 & 0x20).

### 2.7 Note-on (status 9) to key-on, step by step

This path is f_3540 → f_2654 → cb 0x3594 → f_364c → f_37a4 → f_22b0.

1. **Parts.** f_2cf4 gives the 4 part indices of the channel: 0xd800 + port*0x40 + (status&0xf)*4.
2. **Part check.** Each part must be active (bit 7), the key and velocity must be inside the combination entry's
   ranges, and f_3a70 must not gate it.
3. **Split and zone.**
   - Split = program + u16 split offset (up to 4 splits layer). The program type at prog[0] picks the zone:

     | type | kind | how the zone is found |
     |---|---|---|
     | 0 | melodic | velocity inside split[2..3]; first zone (0x40 bytes from split+0x40, split[0]+1 zones) whose top key zone[0] ≥ note |
     | 1 | drum | z0[0] ≤ note ≤ z0[1]; zone = split + u16 at z0+2+2*(note − z0[0]); velocity check on zone[0x20..0x21] |
     | 2 | indexed | idx = note \| (port & 0xf0)<<3 ≤ u16 split[0]; zone = split + 0x40 + idx*0x40 |

4. **Allocation (f_1d20).** In order: free ring; else steal the head of the released list (key off by f_2b4c);
   else drop the note. The priority (zone[0x24] + 0x80) is stored but used only by the dead f_1e14.
5. **Voice record.**
   - +0 = 0x80 \| 0x40 (SE part) \| 0x08 (zone[1] bit 7) \| 0x01 (part hold); +1 = zone[0x22]&0x83; +2 = zone[0x23];
     +3 = priority.
   - +4 = ev; +9 = part; +0xc = split; +0x1c = zone.
   - +0x30 = G+0xb8; +0x0b = +0x13 = +0x3c = 0.
   - The voice is appended to list 0xb308 (SE) or 0xb304.
6. **Registers (vregs).**
   - +0x10 = zone u16 +0xc (AR/D1R/D2R); +0x14 = zone u16 +0xe (RR/DL/KRS/LPSLNK); +0x1c = zone u16 +0x30 (LFO).
   - If zone u16 +0x10 & 0x7ff == 0: byte +0x28 = 0x20. Otherwise the filter setup at 0x38dc runs (never ran).
   - Byte +0x24 = DIPAN (f_407c: zone[6] bit 7 ? part[0xb] : zone[6]&0x1f; pan sequences are dead).
   - Byte +0x25 = DISDL: (zone[7] bit 7 ? part[9] : zone[7]) & 0xf.
   - Byte +0x20 = zone[0x1e] bit 7 ? part[8] : zone[0x1f] (ISEL/IMXL).
7. **Sample (f_40ec).**
   - entry = bank + [bank+0x3c] + 4 + 16*(zone u16 +2 − 0x100); loc = entry word 0 + bank.
   - +0x04 = loc & 0xffff.
   - +0x00 = (loc>>16) & 0x7ff: SA[22:16] plus PCMS/LPCTL/SSCTL from DTPK bits 23..26; KYONB = 0.
   - +0x08 = entry u16 +4 (LSA); +0x0c = entry u16 +6 (LEA).
8. **Pitch (f_3fd0, f_3168).**
   - cents (1/256 semitone) = (type 0 ? (note − 60)*256 : 0) + s7(part[0xc])*256 + s8(zone[0xa])*256
     + s7(part[0xd])*4 + s8(zone[0xb])*4 + bend.
   - bend (f_324c): d = part[0x12] − 0x40; d > 0 gives ((d+1)*(split[0x21]<<8))>>6, d < 0 gives
     (d*(split[0x22]<<8)) asr 6.
   - f_3168: oct = floor(cents/0xc00); FNS = u16 table 0x77d4[(cents mod 0xc00)/4]. The table has 768 entries,
     round(1024*(2^(i/768) − 1)), and a 0x0800 sentinel at 0x7dd4 that carries into OCT for exact negative octaves.
   - +0x18 = ((oct&15)<<11) + FNS; vrec+0x18 = cents.
9. **Level (f_3f2c).**
   - c = curve[velocity], with curve = bank + [bank+0x28] + 4 + split[6]*128.
   - c is scaled successively by m(x,k) = ((x*2k)>>8) + (result != 0 ? 1 : 0) for k = zone[8]>>1, part[0xa],
     part[0x10], G+5, and bank+6 (that last one only for non-SE parts).
   - TL = c^0xff, then TL >>= 1 unless it is 0xff.
   - Byte +0x29 = TL; vrec+0x15 = ~TL, +0x14 = pan, +0x17 = 0xff.
10. **Modulation (f_4d0c).** 4 routes: split[0x10+2k] destination and split[0x11+2k] amount, with controller part[0x14]
    (k = 0, 1) or part[0x15] (k = 2, 3). Destination 15 sets PLFOS: byte +0x1c = PLFOS<<5 \| zone[0x30]&0x1f,
    clamped to 7.
11. **Key-on.** f_236c queues ch at 0xe600[G+0xa2++]. After all parts, f_22b0 (keyon_flush) runs:
    - each queued voice gets vrec+8 = the next ch, byte +1 \|= 0x40 (KYONB), and LFORE (+0x1d bit 7) cleared;
    - the last one gets byte +1 \|= 0xc0, i.e. **one KYONEX write keys on the whole group**.

**Note-off:** see 0x3364 / 0x338c. The release is the RR envelope; the voice record is freed later, by the monitor.

### 2.8 DSP effects (f_5824)

1. **Early exit.** Nothing happens if the preset is 0xff or (id, preset) == (G+0x18, G+0x19). Preset 0x7f takes a
   path that never ran.
2. **Find the effect entry.** tbl = f_2e4c(id, 0x12); the preset must be ≤ tbl[0]; e = tbl + 4 + preset*0xc24.
3. **Load, in this order:**
   1. Byte +0x20 (ISEL/IMXL) = 0 on all 64 voices (**it mutes the sends of voices that are still playing**).
   2. f_5928: outputs set to 0x0010, COEF..MPRO and TEMP..EXTS zeroed.
   3. Ring cleared to 0x60006000.
   4. 0xc00 bytes from e+0x24 → 0x803000.
   5. 16 u16 from e+0 → 0x802000+4i (EFSDL/EFPAN). Bytes e+0x20..0x23 are unused.
4. **Finish.** G+0x18/0x19 = id/preset.
5. **Ring.** RBL/RBP comes only from the first bank's +0x13 code (2 MB code 3 → 0x63c0, 128 KB).

### 2.9 ICS records, 0xe000 + n*0x60, n < 16

**Record layout**

| off | meaning |
|---|---|
| +0 | Bit 7 active. |
| +2 | n. |
| +3 | Bank slot. |
| +4 | Definition pointer. |
| +8 | Volume. |
| +9 | Pan offset. |
| +0xa | Filter offset. |
| +0xb | Send offset. |
| +0xc | Pitch coarse. |
| +0xd | ISEL override (0xff = none). |
| +0xe | Pitch fine. |
| +0xf | Control value. |
| +0x10 | Definition word 0. |
| +0x11 | +0x80 enable. |
| +0x13 | Voice priority. |
| +0x14 | Q offset. |
| +0x20+4k | Layer state {flags (bit 7 on), layer flags, voice ch, ch2}; idle = 0xffff0000. |

**Layer data L** starts at def+8; L[0] is the layer size.

| off | meaning |
|---|---|
| [1] | ISEL / reg 0x20 value. |
| +2 | u16 sample reference. |
| [4..5] | Control range. |
| [6] | AR. |
| [7] | RR. |
| [8] | DISDL. |
| [9] | Bit 0: fixed Q. |
| [0xa] | Bit 1: alternate mode (never ran). |
| +0xc | 5 curve descriptors {u8 npoints, u8 offset}, in the order TL, pan, filter, send, pitch. |

**Curve points** are {x, u8 y, s16 slope} (4 bytes), or 6 bytes for the pitch curve. The value is
y + ((slope*(v − seg_start))>>8).

**Combining the curves with the record offsets:**

| output | formula |
|---|---|
| TL | Like f_3f2c, with record volume and G+5. |
| pitch | x = curve4 + (rec[0xc] − 0x40)*32 + asr(rec[0xe] − 0x40, 1), clamped to 0..0x17ff; oct = x/0x180 − 8; FNS = table 0x77d4[(x%0x180)*4]. |
| pan | Table 0x30c4[clamp(curve1 + rec[9] − 0x40, 0, 0x7c) >> 2]. |
| FLV3/FLV4 | Table 0x7650[clamp(curve2/2 + 2*(rec[0xa] − 0x40), 0, 0x7f)], where 0x7650[i] = 0x0e00 + 36*i. |
| Q | L[9]&1 ? 0x20 : clamp(4 + rec[0x14] − 0x40, 0, 0x1f). |
| IMXL | clamp(curve3 + (rec[0xb]>>2) + 0x30 − 0x40, 0, 0xf). |
| ISEL | rec[0xd] if it is not 0xff, else L[1]. |

### 2.10 Voice record 0xc800 + ch*0x40 and part record 0xb800 + i*0x40

**Voice record**

| off | meaning |
|---|---|
| +0x00 | Flags: 0x80 active; 0x40 SE class (list 0xb308: an ICS layer or an SE part); 0x20 released (list 0xb30c); 0x10 (unknown; with 0x04 it excludes the voice from broadcasts, mask 0x14); 0x08 key off at the loop start / no release on note-off; 0x04 owned by an ICS record; 0x02 release pending; 0x01 hold. |
| +0x01 | zone[0x22]&0x83. |
| +0x02 | zone[0x23]. |
| +0x03 | Priority. |
| +0x04..0x07 | Owner event (port, velocity, key, status/channel). |
| +0x08 | Next ch in the key-on group. |
| +0x09 | Part index. |
| +0x0b | 0. |
| +0x0c | Split pointer. |
| +0x10 / 0x11 | List prev / next. |
| +0x12 | ICS index. |
| +0x13 | "Loop key-off sent". |
| +0x14 | Pan. |
| +0x15 | ~TL. |
| +0x16 | Own ch. |
| +0x17 | Stereo partner (0xff none). |
| +0x18 | Cents. |
| +0x1c | Zone pointer. |
| +0x20 | Bit 0: pitch sweep active. |
| +0x30 | Sweep offset. |
| +0x3c | Back pointer to the ICS layer state. |

**Part record**

| off | meaning |
|---|---|
| +0 | Flags (bit 7 active, bit 0 SE / persistent). |
| +1 | Bit 0: zero-level gate. |
| +3 | Program number. |
| +4 | Program pointer. |
| +8 | ISEL/IMXL. |
| +9 | DISDL. |
| +0xa | CC7 volume. |
| +0xb | Pan. |
| +0xc | Coarse (s7). |
| +0xd | Fine (s7, 1/64 semitone). |
| +0x10 | Bank level. |
| +0x12 | Bend (0x40 = centre). |
| +0x13 | Hold. |
| +0x14 / 0x15 | Modulation controllers. |
| +0x18 | Pitch sweep rate. |
| +0x1c | Combination entry. |
| +0x20 | u32 mode (0x8000 portamento, 0xc0c0 mono/legato); u16 +0x22 portamento time. |
| +0x24 | Runtime. |
| +0x25 | 0xff. |
| +0x26 | Last note (60). |
| +0x28 | −1. |

**Bank record 0xdc00 + s*0x20**

| off | meaning |
|---|---|
| +0 | DTPK base. |
| +4 | Combination index (0xff). |
| +6 | Level byte (the 0x1CA0 command and sequence fades). |
| +8 | Combination list. |
| +0xc | Default list. |
| +0x10 | → part map. |
| +0x14 / 0x15 | Levels (normal / SE parts). |
| +0x16 / 0x17 | Level adjusts (0x40 = neutral). |

---

## 3. Interrupts and timing

### 3.1 Interrupt sources

**Configuration at boot (f_1624):**
- SCIEB = 0x88: timer B (bit 7) and MIDI in (bit 3).
- SCILV0/1/2 = 0x80 / 0x08 / 0x00, so timer B → level 1 and MIDI in → level 2.
- MCIEB = 0x20.
- SCIRE = 0x7ff, then INTClear ×4.
- TIMB = 0xd4 with prescale field 0 (÷1), so the counter runs 0xd4..0xff and **overflows every 44 samples
  (1002.27 Hz)**.
- Timers A and C are never programmed or enabled.
- The 1-sample interval (SCIPD bit 10) is set by the emulator on every sample but is not enabled.

**After boot:** the SH-4 rewrites SCIEB & 0x7f7 (sound_ram.cpp), which clears bit 3. From then on **timer B is the only
interrupt**, which is why every one of the 5,344,414 FIQs took the level-1 path.

**Interrupts toward the SH-4:** the driver never writes MCIPD/MCIRE, so it never raises an SH-4 interrupt (MCIEB bit 5
= "SCPU" stays unused). All communication is by polling.

### 3.2 What runs when

| rate | what |
|---|---|
| FIQ entry (2 per timer period, see below) | TIMB reload, G+0x20++ (pending voice-service ticks), G+0x38++, SCIRE 0x80, INTClear ×4. |
| Timer period, outer entry only (1002.27 Hz; 2,672,207 times) | f_68c8: every running track's wait −= step, fades advance. f_0dd8: stats. |
| Main-loop pass (12,068,714; ≈ 4.52 per timer period, ≈ 1,250 ARM instructions per pass on average, derived from 44×128 / 4.52) | One queued event dispatched. The whole ring drained (direct A0/A8 handling is immediate). Bank handshake state step. One ≤ 1 KB block-move chunk. Pause check. Monitor: one voice checked, or a scan to the next active voice. SCIPD bit 9 check. At most one pending tick consumed: 8 voices serviced. Pass stats. Track parsing for all 16 tracks. |
| Per voice-service tick (G+0x20 consumed) | f_1160 on 8 voices (pitch sweep / portamento only; never active in the sessions). G+0x30 /25 divider: peak voices sampled. G+0x31 /10: published to [0xf8]. Active-sensing countdown when [0xb8] == 1 (dead). |

**The double FIQ entry** (measured: block 0xdcc = 2,672,207 = f_68c8 calls = half of the 5,344,414 entries):
1. The outer handler unmasks FIQ at 0xd9c before it acknowledges timer B (SCIRE at 0xdd0).
2. The emulator's FIQ line is level-triggered (SCIEB & SCIPD) and is checked before every recompiled block, so a second
   FIQ is taken at the very next block (0x68c8).
3. In the nested entry G+3 == 1, so it only reloads TIMB, increments the counters, acknowledges and returns.

As a result G+0x20 and G+0x38 advance by 2 per timer period, and the voice service runs at 2× the track timer. Whether
real hardware re-enters is not established. A native port has to state which model it reproduces.

**Shared state and masking.** Every main-loop access to data the FIQ also writes is done with IRQ/FIQ masked: the
event queue (6e8, 28a8), G+0x20 (fd0), G+0x2c (734) and track wait/level. The masking is done through `mrs/orr #0xc0/msr`.

### 3.3 The voice monitor (f_0a04, the 0xa94 loop)

The state is G+0x110, the current voice G+0x111, the current request G+0x112.

**State 0** (code at 0xa18, fall-through after state 2):
1. If monitor request record G+0x112 has bit 7 set: MSLC = rec[2], state 1. This was never taken.
2. Otherwise, scan the 8 request records (0xa64 loop, about 7 iterations per pass), then scan the voice records from
   G+0x111 for the next one with bit 7 set (**0xa94 loop**, about 17 iterations per pass).
   - Found: G+0x111 = ch, byte **0x80280d** = ch (MSLC, AFSET = 0), state 2.
   - Not found: G+0x111 = 0, state 0.

**State 2** (8,954,511 times; the MSLC written in the previous pass is now valid) looks at the voice:
- **Not looping** (vregs+0 & 0x200 == 0):
  - If CA (0x802814) & 0xffff == 0 and SGC (0x802810 bits 13-14) != 0: free the voice (f_1c20).
  - Inferred: this treats "played to the end" as CA wrapping to 0, which a sample whose length is a multiple of
    65,536 would trigger too early.
- **Looping, voice flag 0x08 set, +0x13 != 1:**
  - When CA ≥ LSA (vregs+8): key off (f_2b1c) and set +0x13 = 1.
  - The CA == 0 path at 0xb6c is dead.
- **Otherwise:** free the voice when SGC != 0 and EG level (0x2810 & 0x1fff) > G+6*16 (0x200), i.e. a release that has
  decayed far enough.
- In every case it then moves on: G+0x111 = (ch + 1) & 63 and the state-0 code runs again.

### 3.4 Timing dependencies on the emulator

How much ARM-side work happens between two samples depends on the ARM instruction count:
- `arm_run(128)` per sample.
- `budget -= n` per recompiled block, where n is the block's full static length even when a conditional branch leaves
  it early.

As a consequence, the following timings are defined only relative to that model:
- the main-loop pass rate;
- the point at which an FIQ interrupts the main loop;
- the latency from a ring word to its AICA writes;
- block-move throughput (1 KB per pass);
- the monitor's free timing.

The audio-visible timing is:
- **Sequencer tempo:** one wait decrement per timer period. This is independent of the main-loop rate, except that the
  parse happens on the next pass.
- **Command and event latency:** at most a pass or two, with one event per pass.
- **Voice frees:** these change which channel the next note gets.

---

## 4. AICA registers used

### 4.1 Common registers (0x802800 + off)

| reg | access | where | what |
|---|---|---|---|
| 0x2800 | W8 | f_1624 | byte 0 = 0x0f (MVOL = 15). |
| 0x2801 | W8 | 0x4580/0x4588 | ([0x51]&0x7f) \| (0 / 0x80): MONO, keeping MEM8MB/DAC18B. |
| 0x2804 | W32 | f_1864 | RBL/RBP of the DSP ring (table 0x18d0). |
| 0x2808 | R32 | f_1624 (×4), 0xe20.. | MIBUF / MIDI-in flags (flush at boot; level-2 handler, dead). |
| 0x280c | W8 | f_1624, f_29b0 | MOBUF: 0xff at boot (inferred: MIDI-out reset byte); MIDI-out bytes (dead). |
| 0x280d | W8 | f_0a04 | MSLC = ch, AFSET = 0 (12 M writes). |
| 0x2810 | R32 | f_0a04 | SGC (bits 13-14) and EG level (0-12) of the MSLC voice. The emulator clears the LP flag on read; the driver ignores LP. |
| 0x2814 | R32 | f_0a04 | CA of the MSLC voice. |
| 0x2880 | W32 | f_1624 | 0 (DMEA high / TSCD / T / MRWINH). |
| 0x2894 | W32 | f_1624, each FIQ entry | TIMB = 0xd4. |
| 0x289c | W32 | f_1624 | SCIEB = 0x88. |
| 0x28a0 | R32 | f_29b0, every pass | SCIPD bit 9 (MIDI out). |
| 0x28a4 | W32 | f_1624, FIQ | SCIRE = 0x7ff (boot), 0x80 (timer B), 0x08 / 0x200 (dead MIDI paths). |
| 0x28a8 / ac / b0 | W32 | f_1624 | SCILV0/1/2 = 0x80 / 0x08 / 0. |
| 0x28b4 | W32 | f_1624 | MCIEB = 0x20. |
| 0x2d00 | R8 | FIQ | Interrupt level L. |
| 0x2d04 | W32/W8 | f_1624, FIQ exit | 0, then byte 1 ×4 (INTClear) at boot; byte 1 ×4 at every FIQ exit. |

### 4.2 DSP registers

| reg | where | what |
|---|---|---|
| 0x2000+4i, i < 16 (EFSDL/EFPAN) | f_5928 (0x0010), f_5970 (effect entry +0), f_59b4 (byte +1 = EFSDL) | Effect output mix. |
| 0x2040 / 0x2044 (EXTS0/1) | f_16c0 | 0x1f / 0x0f. |
| 0x3000-0x3bff (COEF, MADRS, MPRO) | f_5928 zero, f_599c (0xc00 raw bytes from effect entry +0x24) | DSP program. |
| 0x4000-0x45c7 (TEMP, MEMS, MIXS, EFREG, EXTS) | f_5928 zero | DSP state. |

### 4.3 Voice registers (0x800000 + ch*0x80 + off)

| off | field | writers (count of the writing function's entry) |
|---|---|---|
| +0x00 | KYONEX 15, KYONB 14, SSCTL 10, LPCTL 9, PCMS 7-8, SA 22:16 | note-on/ICS f_40ec W32 = (loc>>16)&0x7ff (12,583); f_22b0 byte +1 \|= 0x40 / 0xc0 (key-on, RMW); f_2b1c byte +1 = (b&7)\|0x80 (key-off, RMW, 10,849); f_2b4c byte +1 = 0x80 then W32 0; boot 0x8000. Read: f_0a04 (bit 9 LPCTL). |
| +0x04 / +0x08 / +0x0c | SA 15:0 / LSA / LEA | f_40ec; f_2b4c 0. Read: f_0a04 +0x08. |
| +0x10 | D2R/D1R/AR | note-on zone u16 +0xc; ICS low 5 bits = L[6]. |
| +0x14 | LPSLNK/KRS/DL/RR | note-on zone u16 +0xe; ICS low 5 bits = L[7]; f_2b4c 0x3c1f. |
| +0x18 | OCT/FNS | f_3d54 (note-on), f_3d08 (bend), f_232c (sweep, not live), f_618c (ICS 32-bit), f_2b4c 0. |
| +0x1c / +0x1d | LFO: LFORE (15), LFOF, PLFOWS, PLFOS, ALFOWS, ALFOS | note-on zone u16 +0x30; f_4e58 byte +0x1c (PLFOS route, RMW); f_22b0 clears +0x1d bit 7 (LFORE) at key-on; f_2b4c 0. |
| +0x20 | ISEL/IMXL | note-on byte; ICS (f_6250 32-bit, f_618c); f_2bbc 0 on all voices at an effect load; f_2b4c 0. |
| +0x24 / +0x25 | DIPAN / DISDL bytes | note-on (f_407c, zone/part); ICS +0x24 and +0x25 = L[8]; f_2b4c 0. |
| +0x28 | low byte: Q / LPOFF (0x20 = LPOFF, inferred from the flycast layout) | note-on 0x20 when no filter; ICS f_6468 (Q); f_2b4c 0x20; boot 0xff04. |
| +0x29 | TL | f_3c78 / f_3cb0 (note-on and refresh, 65,395); ICS f_618c; f_2b4c 0xff. |
| +0x2c..0x3c | FLV0..FLV4 | boot 0x1ff7; ICS f_618c +0x38/+0x3c (FLV3/4 from table 0x7650); note-on filter setup 0x38dc (dead). |
| +0x40 / +0x44 | FEG rates | f_2b4c and the template, 0x1f1f. |

**Read-modify-write and global effects that the native voice model must reproduce:**
- Byte stores to +0x01 (KYONEX = bit 15) trigger a key-on/off of **every** voice according to its KYONB, as
  aica.cpp's `kyonex()` does.
- RMW reads of +0x01, +0x1c and +0x1d return the stored register value.

---

## 5. Proposed native decomposition

**Goal.** Remove the ARM core and the 33 MB of generated block code while keeping:
- the SH-4 interface: sound RAM words and the ring;
- the AICA register writes, in the same order;
- the same sound RAM side effects, which the SH-4 reads (0x88/0x8c, 0x98, 0xb4, 0x5c, 0x58, stats) and which live
  inside the bank data (f_2f90).

**Step 1: keep the data in sound RAM.**
- Implement the driver as C++ over typed views of the same addresses: `struct Track` overlaid at 0xe650, and so on.
  The state stays byte-identical to the ARM's, so a lockstep oracle can compare memory.
- Move to host-owned structs only once the oracle is retired.

```cpp
namespace vs2::snd {

// sound RAM views (offsets as in section 2; all little-endian, packed)
struct Mailbox;        // 0x40..0xff: ring rd, swapped word, mode, ready, slot mirrors, 0x88/0x8c, move, handshake, stats
struct Globals;        // 0xb200..0xb3ff (section 2.5)
struct VoiceRec;       // 0xc800 + ch*0x40   (64)
struct PartRec;        // 0xb800 + i*0x40    (64)
struct BankRec;        // 0xdc00 + s*0x20    (16)
struct PartMap;        // 0xd800 + s*0x40    (16 x [16][4] u8)
struct Track;          // 0xe650 + i*0x30    (16) + TrackGlobals at 0xe950
struct IcsRec;         // 0xe000 + n*0x60    (16)
struct MonitorReq;     // 0x100 + i*0x60     (8)
using Event = uint32_t;// status<<24 | d1<<16 | d2<<8 | port

// AICA access with the exact semantics of aica.cpp (byte/halfword/word, KYONEX side effect, readback)
struct Aica {
    void w8(uint32_t reg, uint8_t), w16(uint32_t, uint16_t), w32(uint32_t, uint32_t);
    uint32_t r8(uint32_t), r32(uint32_t);
    VoiceRegs voice(int ch);        // 0x800000 + ch*0x80
};

class Driver {
public:
    void boot();                    // 0x590..0x668: checksum, dsp_reset, ram_top_clear, aica_init, tables_init,
                                    // dsp_ring_config, slots_snapshot_new, banks_rebuild, ready = 'INIT'
    void main_pass();               // one iteration of 0x66c (the ten services, same order)
    void fiq();                     // 0xcfc (timer B entry; models the nested entry explicitly, see 3.2)
private:
    // main-loop services
    void drain_events();            // f_06e8  (one event)
    void read_command_ring();       // f_0770
    void bank_rescan_poll();        // f_0898
    void block_move_poll();         // f_091c
    void pause_poll();              // f_09d4
    void voice_monitor();           // f_0a04
    void midi_out_service();        // f_29b0
    void voice_service_tick();      // f_0fd0 / f_1160 / f_1194 / f_232c
    void pass_stats();              // f_0734
    void track_parse();             // f_6990 (+6c84, 6dd8)
    // timer
    void track_timer_tick();        // f_68c8
    void fiq_stats();               // f_0dd8
    // commands and events
    void direct_command(Event);     // f_6e24 (+ start_sequence 0x7290, track stop/fade/pause)
    void dispatch_event(Event);     // f_427c + cases (sections 1.4, 2.3)
    bool event_push(Event); bool event_pop(Event&);
    // iterators (replace the G+0xe8 callbacks with templates/lambdas; keep the iteration order and filters)
    template<class F> void for_voices(Event, uint32_t mask, F);           // f_271c / f_26f8
    template<class F> void for_parts_of_channel(Event, F);                // f_2654
    template<class F> void for_parts_of_bank(Event, F);                   // f_251c / f_25e0 / f_254c
    // notes
    void note_on(Event); void note_off(Event); void pitch_bend(Event); void control_change(Event);
    void part_note_on(PartRec&); void split_select_zone(...); void voice_start(...);   // f_3594/364c/37a4
    uint16_t cents_to_octfns(int32_t cents);                              // f_3168 (table 0x77d4)
    int32_t compute_pitch(const VoiceRec&); uint8_t compute_tl(...); uint8_t voice_pan(...);
    void sample_lookup(VoiceRegs, BankRec&, uint16_t sample);             // f_40ec
    void mod_routes(...);                                                 // f_4d0c / 4d70 / 4e58
    // voices
    bool voice_alloc(bool se, int& ch);                                   // f_1d20 (+1dc4 steal, 1e14)
    void voice_free(int ch);                                              // f_1c20
    void key_off(int ch); void silence(int ch);                           // f_2b1c / f_2b4c
    void keyon_queue(int ch); void keyon_flush();                         // f_236c / f_22b0
    // banks and parts
    void slots_snapshot_new(); void slots_commit();                       // f_0c14 / f_0c48
    void banks_teardown_changed(); void banks_rebuild();                  // f_1594 / f_11fc
    void select_combination(int slot, int idx);                           // f_139c
    void combination_alloc_parts(BankRec&, PartMap&, const uint8_t* list);// f_144c (keep the missing bound check)
    void part_init(...);                                                  // f_14f0 / f_2dac / f_2ef8 / f_3210
    // DSP
    void dsp_reset(); void dsp_effect_load(int id, int preset);           // f_5928 / f_5824
    void dsp_ring_config(); void publish_free_space();                    // f_1864 / f_1950
    // ICS
    void ics_start(Event); void ics_set_control(Event); void ics_layer_eval(IcsRec&, int layer);  // 5c98/5e28/5ee4
    int ics_curve(const uint8_t* layer, int sel, int v);                  // f_6700
};
}  // namespace vs2::snd
```

**Unaligned rotated loads.** These live in shared helpers with the ARM semantics, `rd32(a & ~3) ror 8*(a&3)`, masked by
the caller. Most uses are halfword reads at 2-aligned addresses, so they reduce to plain u16 reads, but each use must be
checked:
- f_11fc 0x12c8; f_139c 0x13d8; f_2dac; f_5970;
- tables 0x42e4 / 0x4388 / 0x4430 / 0x56ec / 0x5c74 / 0x4984 / 0x4d9c;
- f_6700 0x6754 / 0x675c;
- 0x7018 (`ldr r5,[r8,#1]` used as a byte load).

**Execution model.**
1. **First (functional equivalence).** Call `Driver::fiq()` when timer B overflows (between samples) and
   `Driver::main_pass()` a fixed number of times per sample period. A good first value is the measured ≈ 4.5 passes per
   44 samples, or simply one pass per 10 samples. Treat each pass as atomic.
   - This is a legal interleaving of the ARM code, because the driver masks FIQ around every shared datum.
   - The sequencing, the commands and the register *values* are reproduced. The sample at which each write lands is
     not.
2. **Then, if bit-exact audio is required:** charge each native code path the static length of every recompiler block
   the ARM would have entered, and deliver the FIQ at the same block boundaries. This is the only way to match the
   current audio hash, and it ties the native code to the recompiler's cost model (section 3.4).
   - Recommended instead: accept a new audio baseline after step 1 is verified, and keep the cost model only as a
     diagnostic.

**Verification (oracle).** Keep the recompiled ARM in a debug build and run both implementations in lockstep:
1. At each main-loop pass boundary (ARM PC = 0x66c with no FIQ active), snapshot sound RAM 0x40..0xffff and the AICA
   register file.
2. Run `main_pass()` natively on a copy, and let the ARM run to its next 0x66c.
3. Compare the two memory images and the ordered list of AICA register writes.
4. FIQs that land inside the ARM pass are replayed into the native copy before the pass starts, in the same order;
   start by comparing only passes with no FIQ inside.

The order to bring functions up in:
1. ring and dispatch;
2. tracks;
3. note on/off;
4. voice monitor;
5. banks;
6. ICS;
7. DSP.

---

## 6. Risks and least-understood parts

1. **Timing model (high).**
   - Section 3.2 / 3.4: the double FIQ entry, the main-loop rate tied to 128 instructions per sample, one event per
     pass, and the 1 KB per pass block move.
   - Exact equivalence with today's audio hash requires the instruction cost model.
   - Real-hardware behaviour of the nested FIQ is unknown.
2. **AICA readback (high).**
   - The monitor frees voices from SGC, EG level and CA, with one pass of MSLC latency.
   - Key-on and key-off are read-modify-writes of +0x01, and KYONEX is global.
   - Native voices must expose identical SGC/EG/CA semantics, or voice frees, and therefore channel assignment, change.
3. **Code that never ran (medium: semantics from the code only, no oracle coverage):**
   - filter EG setup (0x38dc);
   - mono/legato (f_1f00, f_3418) and portamento/pitch sweep (f_3abc, f_2fb0, f_232c write);
   - program change (0x3b30) and Bx CCs other than 7;
   - modulation destination 10;
   - exclusive groups (f_2210) and stereo pairs (f_3d9c, f_30e4);
   - SE-limit stealing (f_1e14);
   - pan sequences, random pitch (f_3270) and built-in samples;
   - MIDI in/out (0xe20, f_29b0, f_2938);
   - pause descriptor 0xdf00, monitor requests (0x100), tempo change (track +4) and active sensing;
   - A0 d1 = 2/3/9, the 0x20A4 and 0x20A5..0x50A5 cases;
   - ICS range stop (0x5f28) and second voice (0x61bc).

   Write them from the code and flag them as unverified.
4. **Quirks to copy bit-exactly:**
   - the event queue silently drops events when full;
   - `start_sequence` hangs if all tracks are busy (0x7500);
   - f_144c has no bound on the 4 map bytes and aborts on a full pool;
   - f_11fc's chain does not advance on a non-DTPK slot;
   - f_0c48 commits the live mirrors rather than the snapshot;
   - the Dx → note-on velocity is unmasked (0x6a7c);
   - the 2-byte delta does not mask b1 bit 7;
   - the TL "+1 if nonzero" steps and the final >>1;
   - the 0x7dd4 octave sentinel;
   - negative octaves wrap to OCT 15/14;
   - the effect load mutes all voice sends;
   - the ring size is latched from the first bank.
5. **State in the bank data.** f_2f90 writes split +0x2a/+0x2b inside DTPK data in sound RAM, and banks are moved in
   sound RAM by the SH-4-requested block move. The native driver must read banks from sound RAM, not from host copies,
   until the SH-4 side is native too.
6. **Inferred meanings (low impact on behaviour, high on naming):**
   - voice flag 0x10;
   - combination entry flag bits 0/1;
   - bank +0x14..0x17 roles;
   - the 0x60006000 ring fill;
   - 0x280c = 0xff at boot;
   - the 0xdf00 pause protocol;
   - the monitor request records;
   - "SE" versus "music" as the meaning of flag 0x40 and track +1 bit 7. The 0x1200A0/0x1300A0 pair stops one class
     or the other.
7. **Listing tool.** `tools/arm_listing.py` truncates blocks at `bic` and at conditional branches (see the note at the
   top). Fix it before relying on it for further work: blocks end only at unconditional control transfers or after 24
   instructions.
==================== END work/arm/ANALYSIS.md ====================