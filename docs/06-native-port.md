# Native port: architecture

Virtua Striker 2 runs on Linux, Windows and macOS as a native executable. (Paths below are those of Linux; `src/port/host.h`
is the layer over the operating system, with the data folder of each.) The game's own code is
**rewritten by hand in C++** (`src/game`, docs/08); the Dreamcast hardware it
talks to is **replaced by native implementations**.

```
 src/ ──► build.sh ──► build/vs2 ◄── your disc (.cdi), when the game starts
                                       1ST_READ.BIN  the original program: its data tables are read from RAM
                                       models, textures, sounds, motions
                                       SNDDRV.BIN    not run: src/hw/sound_driver*.cpp replaces it (docs/10)
```

## Build

```bash
./build.sh                                     # needs no game files; a few minutes on 16 cores
build/vs2 "/path/to/Virtua Striker 2 (USA).cdi"
build/vs2 --help                               # scale, MSAA, fullscreen, texture dump, ...
```

A build contains no game files. When the game starts, `src/hw/boot.cpp` reads the boot block and the program image from
the disc, checks that they are the supported release, and copies them to the emulated RAM, where the code reads its tables
and initial values. See `docs/07-optimization.md` for the fully-native criteria, the benchmark tools and the measured
optimizations.

## Code that is not rewritten

Until 2026-12-23 every function was also recompiled statically from SH-4 to C++ (73 MB of generated source), as the
original the rewrites were checked against and the fallback for functions nobody had rewritten. That is gone. The
program image is in memory anyway, and `src/cpu/original.cpp` runs a function of it instruction by instruction
(`run_original`). It is used in two cases only:

* a function without a rewrite is called. No recorded session does that any more; if one does, the game goes on,
  slower for that call, and the address is reported once and appended to `~/.local/share/vs2-native/not_migrated.txt`
  (`VS2_MIGRATE_STRICT=1` stops instead);
* the rewrite checker and `VS2_DISABLE_REWRITES` run the original of a function that has a rewrite.

With `VS2_DISABLE_REWRITES=all` the whole game runs from the original code: slowly, with the same audio, sample for
sample, over the 12,001 frames of the gate session. To read an original: `python3 tools/sh4/disasm.py <address>`.

Function names come from `tools/sh4/names.txt` (`<address> <identifier>
<description>`); everything else is `sub_<address>`. The
disassembler (`tools/sh4/disasm.py`) shows them.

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

`tools/names_check.py` validates the table (identifiers, duplicates).

**Functions the port changes** (`src/port/`): the engine's cooperative task scheduler, which switched SH-4 stacks with
setjmp/longjmp, runs each task on a host coroutine (`tasks.cpp`), and the wait for the end of a render lets time pass
(`idle.cpp`). They are bound to their addresses with `VS2_NATIVE_ENTRY`; the rewrites of `src/game` with
`VS2_GAME_FUNCTION`, which adds the checker (`docs/08-source-architecture.md`).

## Runtime (`src/`, hand-written)

| file | replaces |
|---|---|
| `hw/mem.cpp` | memory map, SH-4 on-chip peripherals (timers, DMA, store queues) |
| `hw/holly.cpp` | Holly system bus: interrupts, DMA, video timing |
| `hw/memory_card.cpp`, `game/input/device_bus.cpp` | the memory card's file; controllers and cards answered natively, no Maple bus |
| `hw/bios.cpp`, `hw/boot.cpp` | Dreamcast BIOS syscalls (system information, flash settings), sectors of the `.cdi`, boot |
| `game/engine/disc_files.cpp` | the game's files: opened by name, read straight into its memory |
| `hw/ta.cpp`, `platform/display_list.cpp`, `platform/texture_cache.cpp`, `platform/gl_renderer.cpp` | PowerVR2 tile accelerator: TA command stream → triangles and batches, texture decoding and cache, OpenGL 3.3 drawing |
| `hw/registers.h` | named addresses of the Holly, PowerVR2, AICA and SH-4 peripheral registers |
| `hw/aica.cpp`, `hw/aica_dsp.cpp`, `hw/sound_driver*.cpp` | AICA sound chip: 64 voices, ADPCM, envelopes, LFO; its effects processor (reverb), a block of samples at a time; the native sound driver |
| `cpu/rc_runtime.cpp`, `cpu/original.cpp` | calls by address, the runner for original code, interrupt delivery at safe points, idle points |
| `cpu/sh4core.cpp` | CPU services: fatal errors, interrupt acceptance, SLEEP, TRAPA |
| `port/tasks.cpp` | engine task scheduler (native coroutines) |
| `platform/main.cpp`, `platform/input.cpp`, `platform/diagnostics.cpp` | options, window, frame loop and pacing; keyboard/controller and scripted input; benchmark, frame-time log and sampling profiler |

## Timing

Emulated time drives everything that happens "by itself" on the console:
video interrupts, timers, DMA completion, the sound chip's sample clock.

* **The game takes no time** (since 2026-12-24). Time passes only where the game waits: `wait_for_hardware()`
  (`game/abi.h`) and the port's own waits (`hw_idle()`: the render-done wait in `src/port/idle.cpp`, which only an
  interrupt ends and so goes on to the vertical blank, the video-status poll, SLEEP) go to the next scanline or scheduled
  event and take the interrupts that became due. The only other place where an interrupt is taken is where the game stops
  masking it (`set_interrupt_mask`, `set_status`; the original code: its `ldc sr`). So neither the number of instructions nor the number of hardware
  accesses of a function matters: a rewrite, or the removal of a device the game talked to, leaves images and sound
  byte-identical.
  Until then every access to hardware took 64 cycles and every loop looked for due interrupts at its end
  (`loop_back_edge`, 374 places). Without the access cost loading takes fewer frames (20 to 90 in a session of 40,000),
  so sessions are compared by picture, with the scripted input tied to pictures (`VS2_INPUT_PER_PICTURE=1`). Of 235,000
  pictures in five sessions about 20 differ, all in fades, plus 122 in a row in one session: the stadium's big board
  shows the console's time of day, and the minute (08:24 to 08:25) turns 122 pictures earlier. A tournament draw is seeded by the clock's seconds, so
  it changes with the loading time. Sounds: 1,621 against 1,622 started in one session and 1,531 against 1,532 in
  another, 87 to 92% of them in the same picture and the rest one picture away.
* **The original code** (`src/cpu/original.cpp`, only under the checker) still waits in loops that look at the hardware a
  limited number of times: there an access takes 64 cycles.
* **Instruction-count model** (retired for the game on 2026-11-20; removed
  since). Time
  was the count of retired SH-4 instructions, charged per basic block by an
  `RC_COST(n)` line in every block of the recompiled code of that time. Any change in
  instruction count shifted interrupts and with them the game's course, so no
  function could be rewritten under it. Switching models changes the
  scripted oracle run from frame 900 on (same game, different moments of
  interrupts); the new baseline is `work/out/oracle_sync/hashes.txt`.

A loop of the original code that waits for an interrupt but is not listed as an idle point would spin forever; a *spin
valve* lets time pass after `VS2_SPIN_LIMIT` (default 4M) back-edges without any, and reports it. `VS2_SPIN_TRACE=1` plus
`tools/spin_trace.py build/vs2 <log>` shows the host call chain of each wait. A rewrite has no such valve: a loop that waits
must call `wait_for_hardware()`.

The display is the pacing clock: with vsync on a ~60 Hz screen one game frame
is shown per refresh (otherwise a precise 60 Hz timer); audio follows with
dynamic rate control (at most ±0.5% resampling) so it neither drifts nor
drops out. Real-time play under both models: mean frame interval 16.09 ms;
median CPU work per frame 1.8 ms (sync) / 3.4 ms (exact). Indirect calls use
an O(1) table. See `docs/07-optimization.md`; `VS2_PROFILE=file` records a
sampling profile.

The AICA voices interpolate linearly between samples, like the chip. Most sounds are stored below 44.1 kHz, and repeating
the nearest sample added a hiss: interpolation lowers the match sound by 8 to 13 dB from 9 to 16 kHz and leaves the part
below 3 kHz as it was.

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

Environment variables of `build/vs2` :

| variable | effect |
|---|---|
| `VS2_FAST=1` | unthrottled, deterministic clock (benchmarks, oracle) |
| `VS2_QUIT_FRAME=n` | exit after frame n |
| `VS2_SHOTS=f1,f2,...`, `VS2_SHOTDIR=dir` | PNG screenshots of the rendered frame |
| `VS2_WAV=file` | raw audio capture (s16 stereo 44.1 kHz) |
| `VS2_PRESS="frame:bit,..."`, `VS2_PRESS_P2` (same, plugs in and drives port B), `VS2_RANDOM_INPUT=seed` from frame 1500 or `VS2_RANDOM_FROM`, `VS2_RANDOM_POOL=...` | scripted input; `VS2_INPUT_PER_PICTURE=1`: the frame numbers count pictures drawn, so that builds that load faster or slower play the same game |
| `VS2_CHEAT_WIN=1` | four goals every 30 seconds and a fast match clock: automated sessions win, up to the ending and the credits (random input with `VS2_RANDOM_POOL=2,2,2,2,6,7`); `=2`: only the clock, for ties, golden goals and shoot-outs |
| `VS2_BENCH=from:to,...` | CPU ms per frame over frame windows |
| `VS2_GPU_TIME=1` | adds the GPU time per frame (a timer query) to the `VS2_BENCH` lines |
| `VS2_SHADER_DEPTH=1` | depth written by the fragment shader as a logarithm, as on drivers without OpenGL 4.5, instead of by the rasteriser |
| `VS2_FRAMETIMES=file` | per frame: interval, work, texture uploads, disc reads, render time |
| `VS2_PROFILE=file`, `VS2_PROFILE_FROM=frame` | sampling profile, from that frame on (`tools/prof_report.py`: by thread, library and function; `tools/prof_hot.py`: by instruction) |
| `VS2_CALLLOG=file` (`VS2_CALLLOG_FROM=frame`), `VS2_CALLCOUNT=file` | every call / calls per game function |
| `VS2_SPIN_LIMIT=n`, `VS2_SPIN_TRACE=1` | timing: find unlisted wait loops (above) |
| `VS2_CHECK_REWRITES=1` / `abort` | compare every hand-written rewrite with its original (`docs/08`) |
| `VS2_DISABLE_REWRITES=name,...` / `all` | run those functions' originals instead (bisection, `docs/08`) |
| `VS2_CHECK_CALLS=file` | with the checker: also check these calls, made in the middle of play (`docs/08`) |
| `VS2_CHECK_FUZZ=file` (`VS2_FUZZ_ONLY`, `_SEED`, `_EVERY`, `_CALLS`) | with the checker: call every function with varied arguments and compare (`docs/08`) |
| `VS2_TRACE_HW_IN=name` | with the checker: log every hardware access of that rewrite's replays |
| `VS2_LOG=0..3` | log level |
| `VS2_VMU=file`, `VS2_MIGRATE_LOG=file` | memory card image, record of functions without a rewrite that ran (default: `~/.local/share/vs2-native/`) |
| `VS2_WINSIZE=WxH`, `VS2_LANG=n` | window size, game language (also `--lang`) |

The competitions are not reached by the plain random sessions. These presses choose them, with
`VS2_RANDOM_FROM=2900` (the default start, frame 1500, disturbs the menu) and `VS2_RANDOM_POOL=2,2,2,3,7,5`:

| Mode | `VS2_PRESS` after `1600:3,1800:3,2100:5,2150:5,` | Seed used |
|---|---|---|
| Tournament | `2200:2,2500:2` | 411 |
| League | `2200:2,2400:5,2500:2` | 412 |
| Ranking | `2200:2,2350:5,2420:5,2500:2` | 413 |
| PK match | `2200:5,2250:2,2450:5,2550:2` | 414 |

`VS2_CHECK_FROM=2850` up to frame 4300 checks the selection, the roster and the kick-off; with
`VS2_CHEAT_WIN=1`, frames 8800 to 9650 of the tournament check the stored winner and the next round.

A played session leaves `session_last.txt` in the data directory: frames shown, late ones, the longest wait, and how
many times the sound queue ran dry and the reserve it kept (`src/hw/audio_queue.h`). Together with `input_last.jnl` (`VS2_REPLAY_INPUT`) it
tells what the player's display and sound card did.

`SDL_VIDEODRIVER=offscreen SDL_AUDIODRIVER=dummy` run it headless.
