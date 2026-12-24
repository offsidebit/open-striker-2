# Migration to a native game: starting with the renderer

## 0. The goal

Today the game is *recompiled but still runs on a console*: the recompiled and
hand-rewritten SH-4 code executes against an emulated memory map, writes
PowerVR registers, builds tile-accelerator parameter blocks, pushes them
through store queues, and is driven by an interrupt clock that charges 64
cycles per hardware access.

The destination is the opposite: **the game expresses its own concepts** —
models, materials, voices, buttons, files — and the Dreamcast disappears from
the path, remaining at most as a shim for the code that has not been rewritten
yet.

The renderer is the first seam because it is already abstracted
(`render::Frame`) and because it is the largest remaining concentration of
console-shaped code.

| | today | destination |
|---|---|---|
| geometry | TA parameter blocks, 15 vertex formats | strips of `render::Vertex` |
| materials | ISP/TSP/TCW bit words | `render::Material` |
| frame setup | PVR registers read at START_RENDER | native frame state |
| timing | 64 cycles per hardware access, interrupts | frame clock |
| audio | AICA/ARM7 emulation | native mixer fed by the game's voices |
| input, files | Maple bus, GD-ROM GFS | SDL, `stdio` |

## 1. Where the renderer stands

```
game code (2,562 native rewrites + recompiled remainder)
  │  builds 32/64-byte TA blocks in guest memory, writes PVR registers,
  │  pushes lists with store queues / DMA
  ▼
hw/ta.cpp (99 lines)            FIFO block tracking, list-end interrupts
  ▼
platform/ta_decoder.cpp (350)   PCW → 15 vertex formats; ISP/TSP/TCW → Material
  ▼
platform/pvr_render.cpp (78)    PVR registers → FrameSetup
  ▼
render/gl_renderer.cpp (479)    native OpenGL 3.3
```

The renderer itself is native already. The *scene description* is not: it is
recovered by decoding the console's command stream.

Already in place and reused: `render/frame.h` (`Vertex`, `Material`, `Draw`,
`Pass`, `FrameSetup`, `Frame`, `sort_translucent`), `render/frame_builder.h`
(strips, sprites, shadow triangles, culling, gouraud), `render/renderer.h`.

## 2. Invariants during the migration, and what we deliberately drop

Kept as the safety net, stage by stage:

1. **Pixels and audio identical** — `tools/bench.sh oracle` (8 screenshots and
   the raw audio, hashed).
2. **Frame identity** — a new frame hash over vertices, materials and draw
   order: stronger than screenshots, because it catches ordering and material
   changes that a still image can hide.
3. **Pass rules** — lists 0/2/4 are drawn, 1/3 are modifier volumes; within a
   pass submission order is kept; the translucent pass auto-sorts unless
   `ISP_FEED_CFG` bit 0 disables it.
4. **Texture identity** — the same decode for the same texture, palette and VQ
   state.

Deliberately dropped **at the end**, not before:

* the 64-cycle hardware-access charge (`hw/mem.cpp:340`) — replaced by a frame
  clock once the game no longer needs console timing;
* the TA parameter formats and the ISP/TSP/TCW words — they exist only to
  describe a frame to a decoder we are deleting;
* PVR register state as the renderer's input.

Note: the game *does* still touch PVR registers — `FOG_TABLE` ×13,
`SHADOW_SCALE` ×8, `FOG_DENSITY` ×4, `ISP_FEED_CFG` ×2, `PARAM_BASE` ×2
references in `src/game`, and reads `SPG_STATUS` back in `pvr_vblank.cpp`. Those
calls are the seam too: each one becomes a native state field.

## 3. Stages

Every stage ends with the oracle byte-identical and the frame hashes unchanged.

### Stage 0 — instrumentation (done)

* `VS2_FRAME_HASH`: hashes `FrameSetup`, every `Draw`'s material fields and
  every `Vertex` (bit-exact) and logs one `[framehash]` line per render call
  (`src/render/frame_hash.cpp`, hooked in `pvr_start_render`).
* `VS2_FRAME_DUMP=<file>`: text form for diffing.
* `tools/frame_diff.py a.txt b.txt` reports the first diverging render call.

Baseline at `78f8244`: 8 screenshots + audio in `work/out/baseline/hashes.txt`,
11,693 render hashes in `work/out/baseline/framehashes.txt`.

**The old baseline was stale.** `work/out/oracle_sync/hashes.txt` is from 20
November; HEAD is from 23 November and includes `c8a1a30` ("store-queue flushes
no longer count as hardware accesses"), which changes emulated time and
therefore the game's course by design. The recorded baseline had to be
re-taken; the current build is deterministic (two runs hash identically) and
frame 900 renders the correct title screen.

### Development speed

Verifying a stage used to cost 19 minutes, which is too slow to iterate on.
Three levers, all measured on a run to frame 900:

| setting | time | notes |
|---|---|---|
| default (`--scale 2`, MSAA 4) | 40.7 s | the oracle's settings |
| `--scale 1 --msaa 1` | 9.6 s | frame hashes are resolution-independent |
| `VS2_DRAW_ONLY_SHOTS=1` (plus the above) | 3.9 s | skips rasterisation, keeps simulation |
| the same, one screenshot captured | 8.4 s | the captured frame is drawn |

`VS2_DRAW_ONLY_SHOTS` is **verified neutral**: over the full 12,001-frame
oracle the frame hashes are identical, and all eight screenshots and the raw
audio are byte-identical to the fully-drawn run — while the run drops from
18 m 48 s to 1 m 45 s. `tools/bench.sh oracle` now uses it by default.

Iteration therefore uses `--scale 1 --msaa 1` + the gate and diffs frame
hashes; the pixel oracle (now ~2 min) is for stage boundaries.

### Stage 1 — materials

`src/game/gfx/polygon_header.cpp` (270 lines) already maps a vertex context's
fields onto the ISP/TSP/TCW bits. Build `render::Material` from the same fields
there, and in debug mode assert `material_from_pvr(packed) == built`.

*Exit:* zero mismatches over a full session.

### Stage 2 — model geometry (the bulk)

`model_draw.cpp`, `model_drawer.cpp`,
`vertex_normals.cpp`, `triangle_normal_offset.cpp`, `model_part_matrix.cpp`.

These compute the final position, colour and UV in registers, then scatter them
into blocks. Route them into a `gfx::DrawSink` instead.

*Exit:* identical frame hashes; then delete the scattering.

**Read first:** `work/rewrite/round21/withdrawn.txt` — binding
`model_draw_routine_default` (`0C037720`) natively changed the oracle's audio
and hit a hardware-reading path the checker cannot replay. This is stage 2's
first file. An uncommitted attempt on disk at the time of writing did not
compile (missing `_orig` symbol) and has been reverted; the tree builds.

### Stage 3 — sprites, text, lines, 2D

`sprite_quad.cpp`, `sprite_draw.cpp`, `sprite_layer*`, `text_sprites.cpp`,
`text_glyphs.cpp`, `bitmap_blit.cpp`, `bitmap_expand.cpp`, `line_emit.cpp`,
`line_draw.cpp`; carries `fullScreen2d` and the widescreen 4:3-centring rules.

### Stage 4 — modifier volumes

`modifier_volume.cpp` (843 lines) emits 64-byte modifier parameters through
store queues. Feed `FrameBuilder::shadow_triangle`; keep the
opaque-list-volumes-only rule.

### Stage 5 — frame state

Replace `pvr_render.cpp::frame_setup` (clear colour from the background
polygon, fog table, fog density and colours, punch-through reference, shadow
scale, presort) with native state set by the rewrites that currently write
those registers (`fog_table.cpp`, `display_config.cpp`,
`ta_scene_defaults.cpp`). The register writes can then go.

### Stage 6 — delete the console renderer

* `START_RENDER` draws the sink's frame; `ta_decoder.cpp` is deleted.
* `hw/ta.cpp` shrinks to list-end interrupts, or those move into the sink's
  `end_list`.
* Any remaining generated code that still writes TA blocks runs through a
  compatibility shim until it is rewritten (see `docs/08` for the remaining
  set).

*Exit:* oracle identical; PVR registers no longer read by the renderer.

## 4. After the renderer: the rest of the console

The same pattern applies to the other subsystems, in this order (value per
unit of risk):

1. **Timing** — replace the 64-cycle access charge and interrupt delivery with
   a frame clock: the game advances one frame per `present()`. This is the
   change that makes it a game rather than a console; it must come after the
   renderer because the renderer is what defines a frame.
2. **Audio** — `hw/aica.cpp` + ARM7 emulation gives way to a native mixer fed
   by the same voice calls; `DTPK` banks are already decoded (`docs/03`).
3. **Input** — Maple bus → SDL events (done 2026-12-24: `game/input/device_bus.cpp`).
4. **Files/saves** — GD-ROM GFS → `game/engine/disc_files.cpp`; VMU → a file (both done 2026-12-24).
5. **Memory map** — once only rewritten code remains, guest memory becomes
   plain game data structures.

## 5. Verification

| check | command | proves |
|---|---|---|
| pixel + audio oracle | `tools/bench.sh oracle <cdi> <out>` | nothing visible or audible changed |
| frame hash (new) | `VS2_FRAME_HASH=1` | same vertices, materials, order |
| rewrite checker | `VS2_TRACE_HW*` | a rewritten function reaches the hardware identically |
| bench | `tools/bench.sh bench <cdi>` | no performance regression |

During stages 0–6 the oracle is the contract. Once the timing model changes
(section 4.1) the oracle can no longer be bit-exact by construction; from then
on the contract becomes "same frames, same audio content", and the oracle is
re-baselined deliberately and documented.

## 6. Risks

1. **Time drift** — removing TA writes removes hardware accesses and can shift
   interrupts. Keep the writes through stages 1–5; make the timing change a
   single, deliberate stage.
2. **Ordering** — translucent auto-sort and per-pass order; frame hashes catch
   what screenshots do not.
3. **Texture identity** — TCW-derived keys must resolve to the same decode
   (palettes, VQ).
4. **Widescreen** — `fullScreen2d` and the 4:3-centring rules must survive the
   seam.
5. **Not-yet-rewritten code** — the compatibility shim must stay until
   `docs/08`'s remaining set is empty.

## 7. Definition of done

* No TA parameter decoding; `ta_decoder.cpp` deleted.
* The renderer is fed only by `gfx::DrawSink`.
* The game's render state is native data, not PVR registers.
* Oracle (or the deliberately re-baselined equivalent) green; frame hashes
  green; rewrite checker clean.
* Follow-on subsystems (timing, audio, input, files) carry the same pattern.

## 8. Rough effort

Stage 0: half a day. 1: two days. 2: about a week. 3: three days. 4: four days.
5: two days. 6: two days. The timing change (4.1) is a further week and is the
real boundary between "native renderer" and "native game".


## Progress (2026-11-23)

Development loop: `tools/gate.sh` (34 s: bit-exact hash of every decoded frame + audio), `tools/check.sh <cdi> 77:12001`
(about 10 min: build, gate, one checked session), `tools/bench.sh oracle` (about 45 s, pixels) at stage boundaries,
the full `tools/check.sh` once per commit batch.

### Native submission (done for the model drawer and sprites)

Producers hand the decoder values instead of parameter bytes (`src/hw/ta.h`): `TaSprite`, `TaHeader`, `TaVertex`.
Three destinations, chosen from the list address the game keeps:

* **List to the TA FIFO (list 0, direct):** applied at once (`ta_native_*_direct`); the TA's list-type and
  parameter-size tracking is told as if the blocks had passed (a list-end interrupt needs the list type).
* **List built in RAM, sent by ch2 DMA at vblank (lists 1-3):** each is an object of its own (`RamList` in `hw/ta.cpp`),
  see "Lists as objects" below.
* **Under the rewrite checker:** the producers write the bytes as before, so the
  checker still compares the TA writes of the rewrite with the original's, and the frame-hash gate verifies the
  native path against it.

The game keeps advancing its list pointers by the bytes a parameter would have taken, so list bookkeeping, overflow
checks and emulated time are unchanged. The offset colour is zeroed in the frame where the material does not use it
(the sprite header takes it from a stale store-queue word).

`VS2_TA_STATS=1` prints the coverage. Scripted session (12001 frames): 141.9 M vertices, 9.6 M headers, 5.76 M
modifier-volume triangles and 353k sprites are native (0 before); what is still decoded from bytes is the list
framing (end-of-list, user clip, the dummy sprite header and padding that close a list: `ta_list_flush_via_sq`, the
list-start dummies, `ta_dma_start_next`, the generated `pvr_flip_wait`) and 24k vertices of the generated
texture-id sub-drawers.

### Remaining

1. The texture-id sub-drawers (0C03FB80 and 0C0406E0 with their stages): still generated code writing queue bytes.
2. ~~List framing~~: done 2026-12-14, see "List framing as values" below (`region_array.cpp` writes the region array
   to texture memory, not TA parameters: it was never part of the byte path).
3. Textures without VRAM decoding (stage 5, the frame state, is done: see below), then deleting the byte decoder and `hw/ta.cpp`'s parsing (the checker only needs the originals'
   bytes in the write log, not a decoder).
4. Timing stage, then audio (`aica_advance` is the largest single cost: 22% of the profile), input, files.

### Stage 5 — frame state (done)

`render::SceneState` (`src/render/scene_state.h`) holds fog (table, density, colours), the punch-through reference,
the shadow shade and the presort flag, set in `pvr_write_reg` where the game configures the display; the clear colour
is recorded per TA context when the game places the background polygon (`ta_place_background_polygon`). The renderer
reads only this. `VS2_CHECK_SCENE=1` compares it with the registers (until 2026-12-24 also with the background plane):
no difference over seeds 77, 303 and 7. The renderer still selects the context from PARAM_BASE and TA_ISP_BASE.

### Texture-id sub-drawers: the common path is native

Meshes with a colour in every vertex (texture id -3) are drawn by `ModelDrawer` itself (`send_colour_block_header`,
`emit_colour_vertices`): a 32-byte header and 64-byte vertices (`TaVertex64`), with the original's order of float
operations. Seed 7 (60,001 frames): 873,154 such vertices, the frame hash of each of the 58,987 renders and the audio
identical to the generated sub-drawer's (`work/native_render/seed_hash_compare.sh <seed> <frames>` runs both).

Still generated, through `hand_over_to_sub_drawer`: a mesh whose first block crosses the near plane (the clip stage
0C040000 with its helpers 0C040260, 0C040320..0C040420; 3,542 calls in that session; a state machine over eight
patterns of vertices behind the plane, not isomorphic to the lit one), its triangle variant 0C0404E0 (never reached in
any recorded session), the texture-id -2 sub-drawer 0C0406E0 (never reached), and the checker and
`VS2_NO_NATIVE_SUBMIT`, which keep the generated sub-drawer so that the rewrite is compared with the original.

### List framing as values (done 2026-12-14)

Every framing block now reaches the decoder as a value, through the same three destinations as the other parameters
(FIFO: applied at once; RAM list: part of a run; checker / `VS2_NO_NATIVE_SUBMIT`: bytes as before):

| Producer | Blocks | Native form |
|---|---|---|
| `ta_queue_frame_lists` `close_list` | end of list of each RAM list | `ta_native_list_end_of_list` |
| `ta_queue_frame_lists`, direct mode | empty direct list's header to the FIFO | `ta_native_header_direct` |
| `pvr_flip_wait`, store-queue mode | end of the direct list | `ta_native_end_of_list_direct` |
| `ta_list_flush_via_sq` | even lists: sprite header + two off-screen sprite vertices; odd lists: volume header + two triangles; user tile clip | `TaSprite` + `ta_native_*_sprite_vertex`; `TaHeader` + `TaTriangle`; `ta_native_*_user_clip` |
| `gfx_begin_lines` | the line batch's polygon header (808C0002 / 828C0002) | `ta_native_*header*` (the flush call's interrupt safe point kept) |
| `kmiCopyDummyGlobalData` | the list-start header (81/82/83000000), written once, sent with every frame | `ta_native_static_header` |

Scripted session (seed 77, 12,001 frames), blocks decoded from bytes: before 217,390 (by parameter type: end of
list 47,320, user clip 49,528, polygon/volume headers 50,520 of which 35,562 list-start and 13,710 line headers, sprite
headers 41,514, vertices and triangles 28,508), after **0**. 109,857 framing parameters and 35,490 list-start headers are
applied as values. Frame hashes and audio identical in 16:9 and 4:3, and with `VS2_NO_NATIVE_SUBMIT=1`.

### The byte decoder is gone (2026-12-24)

The decoder has no `block()` any more: headers, vertices, shadow-volume triangles and sprites are converted from the
game's values straight into the frame, without being laid out as the console's words first. `VS2_NO_NATIVE_SUBMIT` went
with it. `ta_write_block` remains for the checker's runs of the originals: it follows the lists (their ends raise
interrupts) and draws nothing.

Before removing it, blocks decoded from bytes were counted in three long sessions: none in two random ones (60,001 and
30,001 frames), 68 in a recorded session of a person playing (78,000 frames); twelve of those are the markers of an old
list sent again in one frame. With the decoder gone, the 77,587 pictures of that session are identical.

### Lists as objects (2026-12-24)

A list the game builds in its own memory used to be recorded as runs of parameters, each behind a marker block in that
memory; the DMA walked the memory 32 bytes at a time, found the markers and replayed the parameters. Now each list is an
object that turns its geometry into triangles at once: the vertices go straight into the frame being built, the indices,
draws and shadow triangles stay with the list and are appended to the frame when the game sends it. Nothing is written
to the console's memory; the game's addresses only say which list a parameter belongs to. If the frame starts over
between building and sending, the list takes copies of its vertices (`FrameBuilder::own_vertices`).

The game takes parameters back in two cases, both in the shadow volumes, and now says so: the last triangle of a volume
that is closed with a cap, and a volume header nothing followed (`ta_native_list_drop_triangle`, `_drop_header`). The
second one was not handled before: the runs lost up to 84 shadow vertices in two pictures of a recorded session.

Checked against the pictures drawn from the console's own bytes (the last version that could, 9b3b6d2 with
`VS2_NO_NATIVE_SUBMIT=1`): all 77,587 pictures of a recorded session of a person playing are identical. That comparison
also found the scoreboard's scrolling band, whose write to its model was not announced (docs/12, `VS2_MESH_CHECK`): it
stood still for 40 pictures once per session. Main thread -3.8%, process -2.5%.

Under the checker (`VS2_CHECK_REWRITES`, `VS2_DISABLE_REWRITES`) every list is written as bytes and nothing is drawn.

### No texture memory (2026-12-24)

Textures were already decoded when the game loads them (`render/texture_uploads.h`); the console's 8 MB of texture memory
were still written, and a second decoder could read them. Both are gone, with the page counters that watched the memory.
Writes there are ignored and reads give 0. The game still allocates and compacts that memory and its loads still take
their time on the DMA queue, so nothing it decides changes. A texture that was never loaded would be drawn white and named
in the log.

Checked before the removal (`VS2_CHECK_TEXTURES=1`, four long sessions): 5,720 textures decoded both ways, none
different; 70 million lookups, none missed. After it: 1,184 rendered pictures of those sessions identical.

## Main objective: as native as possible (restated 2026-11-23)

The goal of the migration is a game that runs as a native program: no translation layer and no Dreamcast
abstraction between the game's code and the host. Speed follows from that, it is not the aim. What still stands
between the game and the host, roughly from the most tractable to the most work:

1. **Render submission shim** (done 2026-12-24): lists are objects, geometry is never bytes. The game still counts the
   bytes its lists would take, and the end of each list still raises the console's interrupt (time model, below).
2. **Textures** (done 2026-12-24): decoded when the game loads them; the texture memory is gone. They are still named by the
   place they would have in it.
3. **Sound**: the AICA register file, an ARM7 interpreter and the game's own sound-driver image (ARM code) run per
   sample. Native: a mixer that takes the game's commands directly (the command queue in sound RAM is the interface),
   no ARM7. The DSP and the final mix already run on a thread of their own (`VS2_AUDIO_THREAD=0` turns it off).
4. **Timing and Holly**: a cycle counter, 64 emulated cycles per hardware access, idle points, interrupt windows,
   SB/PVR register files. Native: frame pacing and events from the host clock and vsync; the game's waits become
   native waits. This is the boundary between "native renderer" and "native game" (docs/09, stage 4.1).
5. **Peripherals**: the BIOS HLE (system information, flash settings). The Maple bus, the memory card's and the disc's
   file systems are gone since 2026-12-24.
6. **The SH-4 itself**: `gen/` (647k instructions of recompiled code; 2,552 of the 2,558 live functions are rewritten,
   the rest are the exception vectors, boot shims, `c_setjmp`, idle loops and the sub-drawer leftovers), the register
   file (`Sh4Ctx`), the 16 MB guest memory with its address routing (`is_ram`, store-queue areas) and the
   `call_game` / `rc_call` bridges between rewritten and generated code. Removing it means turning the game's data
   (records at fixed guest addresses) into host structures: the last and largest step.

### Sound: what removing the ARM7 involves (measured 2026-11-23)

`SNDDRV.BIN` (58 KB of ARM7 code, the game's own sound driver) is recompiled by `tools/recomp/armrecomp.py` one basic
block per word-aligned address (33 MB of generated C++, `gen/arm`), with no function boundaries, names or notes: the
driver's logic is not known. The ARM costs about 1.5% of the run time; the point of removing it is the layer. The
SH-4 side already speaks to it through readable code (`src/game/sound`: command ring, commands, slots, track and time
cues, bank requests; 1,955 lines), and the driver answers by programming AICA voices, so the interface is known from
both ends. The work is the SH-4 campaign again, on ARM: find the functions (entry points, calling convention, the
command dispatcher), name them, rewrite them in C++ against the voice engine, check each against the recompiled
block code (AICA register writes and sound RAM identical, then the audio hash), and finally drop the ARM core and the
register file in favour of a native mixer that takes the commands directly. Everything the mixer needs from the
driver (envelope programs, pitch tables, sequencing) lives in that code.

#### Sound driver, measured and analysed (2026-11-23; `work/arm/ANALYSIS.md`, not committed)

`VS2_ARMCOUNT` shows that 700 blocks (about 4,400 instructions) of `SNDDRV.BIN` ever run, in four 20,000 to
60,000 frame sessions. The driver is a cooperative MIDI-like engine: one main loop (0x66c, ten polling services per
pass, 12 M passes in a session) and one timer FIQ (timer B, every 44 samples). The SH-4's ring words become
`status<<24 | d1<<16 | d2<<8 | port` events in a 256-entry queue, dispatched one per pass; notes resolve DTPK
combination -> part -> program -> split -> zone -> sample, one AICA voice per zone; 16 sequence tracks; an "ICS"
engine for continuous sounds. Most of the execution count is polling (voice-status monitor, track parser).

Deciding point for a native replacement: the audio is what the ARM's instruction budget (128 per sample) and the
level-triggered FIQ (two entries per timer period) make of the driver's polling. A native driver that handles
commands when they arrive does the same work, but not at the same samples, so the audio hash would differ slightly
(sub-millisecond note timing). Keeping the hash exact means keeping a model of the ARM's passes.
