# Fully native build and optimization

## What "fully native" means here

| criterion | status |
|---|---|
| All game code runs as compiled C++ | done: rewritten by hand in `src/game`; a function no session has reached would run from the original program image and be reported (docs/06) |
| The disc supplies only assets | done: the boot block (`IP.BIN`) and the program image (`1ST_READ.BIN`) are embedded in `vs2` at build time (`tools/embed_image.py` → `gen/image/`). The sound driver is native code; the game still uploads `SNDDRV.BIN` from the disc into sound RAM like any other data file, and the runtime starts the native driver once that upload matches the built-in copy |
| Hardware the game talks to is native code | done: video (TA → OpenGL), sound chip and its DSP, BIOS, GD-ROM, controller/VMU are hand-written C++ |
| No generated code | everything that runs is C++ in `src/`; `src/cpu/original.cpp` runs original code only for the checker and for functions no session has reached |

The code still reads the program's own data (tables, constants,
initial values) from the program image in RAM, exactly as on the Dreamcast —
that is data, not code being executed.

## Measuring

`tools/bench.sh` runs the game unthrottled from fixed save data with scripted
random input, so runs are deterministic:

```
tools/bench.sh bench   <cdi>          # ms/frame in a menu window and a match window
tools/bench.sh ab      <cdi>          # A/B two binaries (VS2_BIN_A/B) or env sets (VS2_A/B), best of N
tools/bench.sh oracle  <cdi> <dir>    # screenshots + raw audio, sha256 in <dir>/hashes.txt
tools/bench.sh profile <cdi>          # sampling profile (tools/prof_report.py)
tools/ab_frames.sh     <cdi> <rounds> <ref> <new>...   # least CPU time of every frame over the rounds
```

Every optimization below that must not change behaviour was checked against
the oracle: identical screenshot and audio hashes, byte for byte (16:9 by
default; 4:3 and `--original` were also compared for the renderer changes via
`VS2_ORACLE_ARGS`). The machine
used for development has other load, so comparisons are A/B best-of-4 runs.

Headless runs (`SDL_VIDEODRIVER=offscreen`) render on the GPU: SDL's offscreen
driver opens EGL device 0, which is the Radeon (radeonsi) on this machine, not
Mesa's software rasteriser (`SDL_HINT_EGL_DEVICE=1` selects llvmpipe). The
gates (`tools/gate.sh`) are unaffected, since they compare decoded-frame hashes
and audio, not pixels. The screenshot baseline was rasterised by llvmpipe, so
`tools/bench.sh oracle` pins EGL device 1 (override with
`VS2_ORACLE_EGL_DEVICE=0`). Timings taken on llvmpipe are not representative:
in a match it spent ~1 s of CPU per frame across all cores against ~20 ms on
the GPU path. Under heavy machine load this laptop caps CPU and iGPU clocks
(1.4 GHz cores, 200 MHz GPU), so compare builds with `tools/ab_frames.sh`: frame N is
the same work in every run, and counts with the least time it took. A build against
itself came out within 0.2% (main thread) on a machine where whole runs scattered by 50%.

## Changes and measured effect

Main-thread CPU per frame during a match (unthrottled, 16:9, MSAA off):

| change | where | effect |
|---|---|---|
| render-done wait no longer spins: the clock jumps to the next scanline/event | `src/port/idle.cpp`, `hw_idle()` | real-time CPU 42% → 30% of one core |
| DSP (reverb) microprogram decoded once, re-decoded only when rewritten | `src/hw/aica.cpp` | menus −17% |
| effects processor run a block of 64 samples at a time, step by step instead of sample by sample; no thread of its own any more (2026-12-23) | `src/hw/aica_dsp.cpp` | 5x faster than the per-sample interpreter |
| envelope rates from precomputed tables instead of a division per voice per sample | `src/hw/aica.cpp` | small |
| store-queue writes and `pref` inline (vertex data path to the TA) | `src/cpu/sh4ctx.h`, `src/hw/mem.cpp` | `write_any` 5% → 0 |
| texture cache validated by a global VRAM/palette epoch | `src/platform/gl_renderer.cpp`, `src/hw/mem.cpp` | ~1% |
| environment lookups hoisted out of per-batch / per-interrupt paths | renderer, interrupt path | −3% |
| GL: sampler objects instead of 5 texture-parameter calls per batch; redundant-state filter | `src/platform/gl_renderer.cpp` | −2.6% (plus driver-thread time) |
| the wait for the renderer jumps to the vertical blank instead of stepping through the scanlines: 501 steps per frame → 6 (2026-12-23) | `src/hw/holly.cpp`, `src/port/idle.cpp` | about −3.5% of the main thread |
| game memory in static, 2 MB aligned arrays: constant addresses instead of a pointer load (2026-12-23) | `src/hw/mem.cpp`, `src/cpu/sh4ctx.h` | about −3% |
| latest answers of the texture store in a small direct table (2026-12-23) | `src/render/texture_uploads.cpp` | about −1.5% |
| model vertices computed in the display list that keeps them, instead of copied there; a run stores its order in groups, not one byte per vertex (2026-12-24) | `src/hw/ta.cpp`, `src/game/gfx/model_drawer.cpp` | −2.2% (process −2.6%) |
| flat shaded strips of one colour (nine in ten) share their vertices like the Gouraud ones (2026-12-24) | `src/render/frame_builder.cpp` | −3.0% (process −3.2%) |
| model meshes kept in the port's own form: each vertex once (29% are repeated), four at a time, with a triangle list, instead of read from the disc's records every frame (2026-12-24) | `src/game/gfx/native_mesh.cpp`, `model_drawer.cpp`, `src/render/frame_builder.cpp` | −2.7% and −2.2% (seeds 77, 303; process −2.4%, −2.6%) |
| each of those meshes in one piece of memory, in large pages, found through the mesh drawn before it (the order repeats from frame to frame) and fetched ahead (2026-12-24) | `src/game/gfx/native_mesh.cpp` | −2.7% and −2.1% (seeds 77, 303; process −1.2%, −2.3%; control −0.6%) |
| sine and cosine of the game's 16-bit angles from a polynomial around the nearest quarter turn instead of two calls to the C library; `tools/fsca_check.cpp` finds all 65536 angles identical, and the results no longer depend on the C library's version (2026-12-24) | `src/cpu/sh4ctx.h` | −2.9% and −1.8% (seeds 77, 303, 5 rounds; process −2.7%, −2.9%; control +0.1%, +0.5%) |
| game data read and written straight in memory: `load` and `store` no longer test the address, device addresses are `bus::load` / `bus::store` (2026-12-24). Every access could call the slow path, so the compiler kept nothing in registers across it; `-DVS2_ADDRESS_CHECK=ON` lists wrong uses, none in 420,000 frames | `src/game/guest.h` | −20% and −18% main thread, −14% and −13% process; the program is 23% smaller |
| `./build.sh <disc> --tuned`: link-time optimization and a profile of the game playing itself (2026-12-24). Alone: LTO −3%, profile −9%, `-march=native` −1% (not used), `-O2` +17% | `CMakeLists.txt`, `build.sh` | −12% and −11% main thread, −9% and −7% process |
| lists built in RAM as objects that make their triangles at once, instead of recorded parameters replayed by the DMA (2026-12-24) | -3.8% main, -2.5% process (docs/09) |
| mesh triangles tested against the camera four at a time (2026-12-24) | `src/render/frame_builder.cpp` | −2.6% main, −1.4% process |
| a register write brings only its own voice up to date, and one that changes nothing is skipped: the voices are mixed 35 samples at a time on average instead of 10 (2026-12-24) | `src/hw/aica.cpp` | −0.7% main |
| interrupts looked for only where the game waits, not at the end of every loop and before every call (2026-12-24, docs/06) | `src/game/abi.h`, 374 loops | −3.1% and −3.5% main, −2.3% and −2.7% process (seeds 77, 303); 0.56 MB less code |

**Real-time play** (60 fps, 16:9, 4x MSAA, 40 s from boot into a match):
CPU time went from 16.8 s (42% of one core) to 9.2 s (23%), with identical
images and audio. A full `./build.sh` from a clean tree takes ~7 minutes on 16
cores and reproduces the oracle exactly.

Tried, measured, reverted (each slower, so not kept):

| experiment | result |
|---|---|
| the next mesh's header fetched while a mesh is drawn (2026-12-24) | −0.5% and +0.2% (seeds 77, 303): within the noise |
| model vertices built and strips culled a block at a time (2026-12-23) | +2.4% main thread, +4% process: strips are short, about three to a block |
| frames built directly in memory the GPU reads (five or ten persistently mapped buffers with fences, 2026-12-23) | main thread +0.8% at 60 fps, −1.0% to +1.2% unthrottled; process +3% to +5%, although the copy it saves is 4% of the main thread's samples. Unthrottled, about half of the frames or more find no free buffer and are copied as before |
| opaque draws of one material submitted together (`glMultiDrawElements`; 463 opaque draws, 105 materials per frame, 2026-12-23) | at 60 fps: main +2.7%, process −2.2% (same binary twice: within 0.4%); unthrottled: main +0.1%, process −5.2%. It also changes which of two surfaces at the same depth wins (single pixels in 3 of 30 screenshots) |
| each voice mixed from a local copy of its state instead of the global one (2026-12-24) | +1.0% main and process, same binary twice +0.3%/+0.5%: no gain. A first run said −20%: the machine's load had dropped halfway, so its two halves disagreed (2.16 and 2.75 ms). Look at the halves and always include a control |
| voices mixed with vector instructions (2026-12-24) | +0.6% (and −0.2% with the per-voice update above, against −0.7% without it) |
| flat shading in the fragment shader (`flat` varyings), so that every flat shaded strip shares its vertices (2026-12-24) | unthrottled: main −2.3%; at 60 fps: −0.8% and −0.4% beyond the control, GPU +1%. Sharing only the strips of one colour needs no shader change and gains more |
| driver threads off (`mesa_glthread=false`, `GALLIUM_THREAD=0`, 2026-12-23) | at 60 fps: no GL thread, main +7.3%, process −1.1%; neither thread, main +23%, process +3.4%: left at the driver's defaults |
| branch-free DSP (selects instead of branches) | +2.6%: the branch predictor handles the fixed 88-step program well |
| per-function specialization of the five model drawers (entry mode SZ=0 known: FPU registers in locals, mode branches resolved at compile time, generic copy behind a guard) | −1%, within noise: confirms the drawers are bound by their ~18 memory accesses per vertex, not by FPU emulation; not kept |

## What the picture options cost (2026-12-24)

On the Vega iGPU, 16:9, frames 4500 to 7500 of seed 77 unthrottled (`VS2_GPU_TIME=1`), in ms per frame of the
16.7 available. The reference is the default preset, `--scale 2 --msaa 4`.

| options | GPU | main thread |
|---|---|---|
| default preset | 2.30 | 2.38 |
| without anisotropic filtering | 2.06 | 2.29 |
| `--alpha-coverage` | 2.27 | 2.40 |
| `--alpha-mips` | 2.31 | 2.41 |
| `--tex-upscale 2` | 2.68 | 2.53 |
| high preset (the three above) | 2.64 | 2.48 |
| `--scale 1` | 1.17 | 1.60 |
| `--scale 3` | 4.14 | 2.85 |
| `--msaa 1` | 1.44 | 2.04 |
| `--msaa 8` | 3.10 | 2.65 |

No option of the high preset is heavy since supersampling left it.

## Smoothness (frame pacing)

Average speed was never the problem; even spacing was. Paced by the audio
callback (1024-sample chunks), frames were shown in bursts: intervals from
0.5 to 34 ms (σ 9 ms) at an average of 60 fps. Now the display is the clock
(vsync on ~60 Hz screens, a sleep+spin timer otherwise) and audio follows with
dynamic rate control. Measured over 8400 frames on a 60 Hz screen: σ 0.06–0.3 ms.

Scene changes upload 50–100 textures in one frame; that frame went from 20.8 ms
to 12 ms (inside the 16.7 ms budget) via a table-driven twiddle, per-texture
palette conversion and immutable texture storage (identical pixels).

## Finish line

Optimization is considered complete when (1) every remaining hot spot has
been measured and either optimized or shown to be inherent work, and (2) the
game holds an even 60 fps with headroom. Both hold:

* main-thread CPU in a match: **4.2 ms per 16.7 ms frame** (unthrottled
  benchmark, was 7.4 ms); real-time play uses ~1.5% of the 16-thread CPU;
* frame pacing σ < 0.3 ms over 8400 frames; scene changes stay inside budget;
* every remaining item below was attacked and measured.

Final measurement (2026-11-20, this build, machine load average ~3):
`tools/bench.sh bench` (16:9, 4x MSAA, unthrottled) menus 5.7 ms / match 6.5 ms
of main-thread CPU per frame (7.3 / 7.6 ms at the start of the optimization
work); real-time play on the 60 Hz display over 8700 frames: mean interval
16.665 ms, σ 0.31 ms, 6 intervals over 18 ms (all from frames delayed by
other processes: median frame work 5.4 ms, p99 11 ms).

## Where the remaining time goes, and why it stays

| share | what | attempts and result |
|---|---|---|
| ~20% | sound chip: 64 voices + reverb DSP (88 steps × 44,100 samples/s) | microprogram pre-decoded, clz normalization, table envelopes (kept); branch-free DSP slower. What remains is the arithmetic itself; going further means a different (non-exact) sound |
| ~11% | model transform (`0c037b00` and siblings): game code streaming vertices to the TA | specialization removing all FPU-emulation overhead gained 1%: the cost is the data movement the game itself does |
| ~12% | display list → GPU vertex conversion | linear passes; redundant second vertex upload per frame removed; GL state changes filtered; textures cached by epoch |
| ~9% | OpenGL driver | sampler objects, state filter, immutable texture storage |


## Validating the FPU-mode assumption

`cmake -DCMAKE_CXX_FLAGS=-DVS2_FPSCR_AUDIT` builds an audit binary (src/devtools/fpscr_audit.cpp) that records
the FPU mode every function is entered with. Over 2 × 30,000 frames: PR was
never set (so single precision is exact), SZ varies between callers (so it
stays dynamic, mirrored in a local).

## Development-speed switches (not shipped behaviour)

* `VS2_DRAW_ONLY_SHOTS=1` — rasterise only the frames named in `VS2_SHOTS`.
  The simulation, the decoded frames and their hashes are unchanged (verified
  byte-identical over the 12,001-frame oracle, screenshots and audio included);
  it exists because Mesa's software rasteriser was redrawing ~11,700 frames
  nobody looks at. `tools/bench.sh oracle` uses it: 18m48s -> 1m45s.
* `--scale 1 --msaa 1` — the frame hash is resolution-independent, so
  iteration runs use the cheapest raster settings.

### Mesh notices, the palette and the store queues' target (2026-12-25)

- `native_meshes_written` looked at every mesh in the 256 KB before the bytes written, the largest size allowed; it now
  goes back as far as the largest mesh there has been (16 KB): 4.5 steps a call instead of 15.
- The game sends its 1,024 palette words again and again. They are compared and copied in one go, and the renderer
  hears of it only when a colour changed. The other video registers are written without the generic device path.
- QACR0/1, where the store queues lead, is a plain variable to `W32`: the drawers set it at every change of list.

Together: main thread -2.7% and -2.8% (seeds 77 and 303, 6 paired rounds each), process -2.0% in both. Gates, 235,917
pictures of five sessions and the complete check are unchanged.
- The final sound mix (effect outputs, master volume, clipping, output queue) works on four samples at a time, and the
  queue takes a block at once: main thread -1.4% (seed 77) and -0.8% (303), sound identical in both gates.
- Tried and dropped: a table of ready-made materials for the polygon headers (about 750 a frame, only 7% like the one
  before): +0.5% and +1.2%. Skipping reloads of textures already stored: only 2 to 3% of the loaded bytes repeat (3 to 7% of the loads).

The tuned build of `82d7279` against the one made at 20:34 on 2026-12-24 (5 paired rounds): main thread -14.2% and
-15.9%, process -11.8% and -12.4% (seeds 77 and 303). At normal speed, scale 3 with 4x MSAA, off screen: 17.3% of one
core instead of 18.5% (one run each).
