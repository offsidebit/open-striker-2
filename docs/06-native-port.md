# Native port: architecture

Virtua Striker 2 runs on Linux as a native executable. The game's own code is
**statically recompiled** to C++ ahead of time (no emulator, no JIT); the
Dreamcast hardware it talks to is **replaced by native implementations**.

```
 your disc (.cdi) ──► build.sh ──► build/vs2
                         │
   1ST_READ.BIN (SH-4) ──┼─► tools/recomp/recomp.py    ─► gen/recomp/*.cpp   (game, ~6000 functions)
   SNDDRV.BIN  (ARM7) is not run: src/hw/sound_driver*.cpp is its native C++ replacement (docs/10)
                                                      + src/*            (hand-written runtime)
```

## Build

```bash
./build.sh "/path/to/Virtua Striker 2 (USA).cdi"     # ~3 minutes on 16 cores
build/vs2 "/path/to/Virtua Striker 2 (USA).cdi"
build/vs2 --help                               # scale, MSAA, fullscreen, texture dump, ...
```

Generated code is derived from Sega's binaries: it is produced on your machine
from your disc and must not be redistributed (`gen/` is git-ignored).
The program image is embedded in `vs2` (`gen/image/`); at run time the
disc only supplies the game's assets. See `docs/07-optimization.md` for the
fully-native criteria, the benchmark/oracle tools and measured optimizations.

## The recompilers

| | SH-4 game (`tools/recomp/recomp.py`) | (ARM7 sound driver: replaced by native code, no recompiler) |
|---|---|---|
| unit | one C++ function per game function | one block function per word address |
| control flow | structured `if`/`else`/`for(;;)`, `goto` only where needed | each block returns the next PC; tiny dispatch loop |
| registers | C locals `r0..r15`, synced with `SPILL`/`RELOAD` | `Arm` struct with mode banking |
| semantics | `tools/recomp/sem.py` (shared with the debug interpreter) | in the generator |

**Instruction semantics are written once** (`tools/recomp/sem.py`). The same table
generates the reference interpreter (`gen/interp/interp_gen.inc`), which exists
only in the development tools (`vs2_headless`, `vs2_interp`), never in `vs2`:
`VS2_CALLLOG` makes both record every call, and the recompiled build is checked
call-for-call against it. The recompiler emits single-precision FPU code only
(the game never enables double precision; `set_fpscr` enforces it).

**Function discovery** combines: static call targets, PC-relative literal
targets, pointer literals that decode as code, `bra;mov #k` stub tables,
masked `braf` jump tables, the boot trace, and `tools/recomp/vs2_flow.txt` (an
address-only knowledge file). The game executable contains no interpreter:
anything still missed at run time stops the game with `[rc] MISS`, and the
address is appended to `~/.local/share/vs2-native/seeds.txt`; the next
`./build.sh` compiles it.
Validation so far: ~300k frames (attract, menus, full matches, random-input
exploration) with zero misses.

**Readability.** Every generated statement carries the original SH-4 instruction:

```cpp
// task_sleep @ 0c0439ea: suspend the current task for N frames (native coroutine)
  if (c->t) {
    r0 = SX16(R16(0x0c043a6au));        // 0c0439fa  mov.w @(0x0c043a6a),r0
    r1 = R32(r14);                      // 0c0439fc  mov.l @r14,r1
    ...
  } else {
    r1 = R32(0x0c043a74u);              // 0c043a04  mov.l @(0x0c043a74),r1
  }
```

Function names come from `tools/recomp/names.txt` (`<address> <identifier>
<description>`); everything else is `sub_<address>`. Naming a function there
renames it everywhere on the next build, and the description becomes the
comment above the generated function.

How the table was built:

1. Katana SDK and compiler-runtime names from library signatures.
2. Functions reverse-engineered while porting (graphics library, camera,
   widescreen, stadium culling, goal scoring, replay, saves).
3. The functions that actually run (call counts from `VS2_CALLCOUNT=file`
   over boot, attract, menus, matches, goals and replays: 2422 of 6048) were
   reviewed per address range, subsystem by subsystem, from what the
   code does: subsystem prefix (`gfx_`, `player_`, `ai_`, `match_`, `hud_`, `snd_`,
   `vmu_`, ...) plus what the code demonstrably does.
4. Jump stubs are named `thunk_to_<target>`.

Confidence policy: a proposal becomes an identifier only when the evidence is
clear (high/medium). Uncertain guesses do **not** become names: the function
keeps `sub_<address>` and the guess is recorded in its description as
"tentative: <name> - ...", so a wrong guess never reads as fact in the code.
Promote a guess by giving it a real identifier once verified.

Tools: `tools/names_check.py` validates the table (identifiers, duplicates,
addresses that exist); `tools/names_merge.py` merges reviewed proposals
(`--dry-run` to preview).

**Native overrides.** `OVERRIDES` in `recomp.py` replaces a game function by a
hand-written one (the original stays available as `<name>_orig`). Used for the
port's own changes (`src/port/`): the engine's cooperative task scheduler,
which switched SH-4 stacks with setjmp/longjmp, runs each task on a host
coroutine (`src/port/tasks.cpp`); widescreen; idle waits. Hand-written
rewrites of game functions (`src/game/`) declare themselves with
`VS2_GAME_FUNCTION` and are found automatically - see
`docs/08-source-architecture.md`.

**Generated files.** The recompiled code is split by subsystem
(`gen/recomp/<subsystem>_NN.cpp`: sdk, startup, engine, math, gfx, sound,
input, save, match, player, camera, hud, stadium). A function
belongs to the subsystem of its name; unnamed functions follow the nearest
named one before them, because the linker keeps a source file's functions
together. The rules are data: `tools/recomp/subsystems.txt`.

## Runtime (`src/`, hand-written)

| file | replaces |
|---|---|
| `hw/mem.cpp` | memory map, SH-4 on-chip peripherals (timers, DMA, store queues) |
| `hw/holly.cpp` | Holly system bus: interrupts, DMA, video timing, Maple (pad + VMU) |
| `hw/bios.cpp`, `hw/boot.cpp` | Dreamcast BIOS syscalls, GD-ROM reads straight from the `.cdi`, flash settings, boot |
| `hw/ta.cpp`, `platform/display_list.cpp`, `platform/texture_cache.cpp`, `platform/gl_renderer.cpp` | PowerVR2 tile accelerator: TA command stream → triangles and batches, texture decoding and cache, OpenGL 3.3 drawing |
| `hw/registers.h` | named addresses of the Holly, PowerVR2, AICA and SH-4 peripheral registers |
| `hw/aica.cpp`, `hw/sound_driver*.cpp` | AICA sound chip: 64 voices, ADPCM, envelopes, LFO, DSP reverb; the native sound driver |
| `cpu/rc_runtime.cpp` | dispatch of indirect calls, interrupt delivery at safe points, idle points |
| `cpu/sh4core.cpp` | CPU services: fatal errors, interrupt acceptance, SLEEP, TRAPA |
| `port/tasks.cpp` | engine task scheduler (native coroutines) |
| `platform/main.cpp`, `platform/input.cpp`, `platform/diagnostics.cpp` | options, window, frame loop and pacing; keyboard/controller and scripted input; benchmark, frame-time log and sampling profiler |

## Timing

Emulated time drives everything that happens "by itself" on the console:
video interrupts, timers, DMA completion, the sound chip's sample clock.

* **Synchronous model** (the game). Game code runs in zero emulated time. Time passes only
  where the game waits: at idle points (`hw_idle()`: the render-done wait in
  `src/port/idle.cpp`, the video-status poll, SLEEP, and the loops listed in
  `tools/recomp/idle_loops.txt`) and by a fixed 64 cycles per access to
  hardware (anything outside main RAM), so polling loops progress.
  Interrupts are taken only inside a *window*, opened by an idle point or by
  a program-order change of the interrupt state (writes to SR, the interrupt
  masks or priorities: `irq_recheck()`). The output therefore does not depend
  on how many instructions a function executes: a hand-written rewrite with
  the same memory and hardware effects leaves images and audio byte-identical
  (verified: the `memset` rewrite changes the exact-timing oracle and leaves
  the sync oracle identical).
* **Instruction-count model** (retired for the game on 2026-11-20; still the
  clock of the reference interpreter in `vs2_headless` / `vs2_interp`). Time
  was the count of retired SH-4 instructions, charged per basic block by an
  `RC_COST(n)` line in every block of the generated code. Any change in
  instruction count shifted interrupts and with them the game's course, so no
  function could be rewritten under it. Switching models changes the
  scripted oracle run from frame 900 on (same game, different moments of
  interrupts); the new baseline is `work/out/oracle_sync/hashes.txt`.

A loop that waits for an interrupt but is not listed as an idle point would
spin forever in the sync model; a *spin valve* lets time pass after
`VS2_SPIN_LIMIT` (default 4M) back-edges without any time passing, and
reports it. `VS2_SPIN_LIMIT=20000 VS2_SPIN_TRACE=1` plus
`tools/spin_trace.py build/vs2 <log>` shows the host call chain of each wait,
which is how the two listed loops were found (texture DMA completion; the
memory-card scan whose index the maple service rewrites). With them listed,
no valve fires over 12,000 (seed 77) and 20,000 (seed 51) frames.

The display is the pacing clock: with vsync on a ~60 Hz screen one game frame
is shown per refresh (otherwise a precise 60 Hz timer); audio follows with
dynamic rate control (at most ±0.5% resampling) so it neither drifts nor
drops out. Real-time play under both models: mean frame interval 16.09 ms;
median CPU work per frame 1.8 ms (sync) / 3.4 ms (exact). Indirect calls use
an O(1) table. See `docs/07-optimization.md`; `VS2_PROFILE=file` records a
sampling profile.

## Beyond the original hardware

* internal resolution up to 8× (`--scale`), 4× MSAA by default (`--msaa`)
* 16:9 widescreen (`--widescreen`), true hor+: the game's own viewport,
  perspective, sprite, line and visibility code (`src/game/display.h`) projects, keeps
  (does not cull) and draws everything in the wider view; the 4:3 centre maps
  exactly as before. 2D (HUD, menus, sprites) keeps its 4:3 layout, centred;
  screen-space backdrops that overfill the view (the stadium sky) are extended
  to the wide edges with their texture mapping, showing more of the panorama;
  full-screen 2D layers (fades, pause dimming) are stretched to 16:9 by the
  renderer. Two engine spots assumed the viewport starts at x = 0 and are
  patched: the software line renderer that draws the translucent pitch
  markings (`gfx_emit_line`), and the per-player "on screen?" test (widened so
  players in the extra width are drawn instead of popping in). The camera's
  framing test keeps its 4:3 bound. The stand sections' visibility test
  (`0c0f9336`, same `|x| <= 320` form) is widened too, so the stands reach
  the screen edges.
* mipmaps + 16× anisotropic filtering on filtered textures
* fullscreen renders at the display's own resolution instead of stretching the
  640x480-derived target over it (`--native-res` does the same for a window)
* correct per-pixel translucency order (the PVR's auto-sort) and stencil shadows
* texture packs: `--dump-textures` writes every texture as `<hash>.png`;
  PNGs of any resolution in `~/.local/share/vs2-native/textures/` replace them
* boots straight to the SEGA logo: the memory-card screens are answered by the
  card autopilot while the window stays black and that phase runs unthrottled
  (~1 s after launch); `--card-ui` shows them
* memory card handled automatically (saves in `~/.local/share/vs2-native/vmu_a1.bin`;
  `--card-ui` shows the original screens)

## Development switches

Environment variables of `build/vs2` (`build/vs2_headless`, the interpreter
used by `build.sh`, has its own: `VS2_TRACE_OUT`, `VS2_PROF`, `VS2_BREAK`):

| variable | effect |
|---|---|
| `VS2_FAST=1` | unthrottled, deterministic clock (benchmarks, oracle) |
| `VS2_QUIT_FRAME=n` | exit after frame n |
| `VS2_SHOTS=f1,f2,...`, `VS2_SHOTDIR=dir` | PNG screenshots of the rendered frame |
| `VS2_WAV=file` | raw audio capture (s16 stereo 44.1 kHz) |
| `VS2_PRESS="frame:bit,..."`, `VS2_PRESS_P2` (same, plugs in and drives port B), `VS2_RANDOM_INPUT=seed`, `VS2_RANDOM_POOL=...` | scripted input |
| `VS2_BENCH=from:to,...` | CPU ms per frame over frame windows |
| `VS2_FRAMETIMES=file` | per frame: interval, work, texture uploads, disc reads, render time |
| `VS2_PROFILE=file` | sampling profile (`tools/prof_report.py`) |
| `VS2_CALLLOG=file` (`VS2_CALLLOG_FROM=frame`), `VS2_CALLCOUNT=file` | every call / calls per game function |
| `VS2_SPIN_LIMIT=n`, `VS2_SPIN_TRACE=1` | timing: find unlisted wait loops (above) |
| `VS2_CHECK_REWRITES=1` / `abort` | compare every hand-written rewrite with its original (`docs/08`) |
| `VS2_DISABLE_REWRITES=name,...` / `all` | run those functions' originals instead (bisection, `docs/08`) |
| `VS2_TRACE_HW_IN=name` | with the checker: log every hardware access of that rewrite's replays |
| `VS2_LOG=0..3` | log level |
| `VS2_VMU=file`, `VS2_SEEDS=file` | memory card image, recompiler-miss record (default: `~/.local/share/vs2-native/`) |
| `VS2_WINSIZE=WxH`, `VS2_LANG=n` | window size, game language (also `--lang`) |

`SDL_VIDEODRIVER=offscreen SDL_AUDIODRIVER=dummy` run it headless.
