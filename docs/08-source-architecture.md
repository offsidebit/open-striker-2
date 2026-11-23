# Source architecture and the readable rewrite

The game's code reaches us as 2.1 MB of SH-4 machine code. This document
describes how the source is organised, how that code becomes readable C++ in
two tiers, how every step is proven not to change the game, and how far the
work has come.

## Layout

```
src/cpu/        SH-4 context and helpers (sh4ctx.h), CPU services (sh4core.cpp),
                the runtime recompiled code runs on (rc_runtime.*), interpreter
src/hw/         Dreamcast hardware: memory map (mem.cpp), Holly system bus,
                video registers, maple, GD-ROM (holly.cpp), tile accelerator
                (ta.cpp), sound chip (aica.cpp), BIOS (bios.cpp), boot (boot.cpp)
src/platform/   the host: SDL main loop and pacing (main.cpp), input, diagnostics,
                display list -> triangles, texture cache,
                OpenGL renderer (gl_renderer.cpp), PNG
src/port/       what this port changes in the game: widescreen, idle waits,
                native coroutines for the game's task scheduler
src/game/       game functions rewritten by hand (tier 2), by subsystem;
                abi.h binds them to the game's calling convention, guest.h
                reads and writes game memory, libc/runtime.h holds the
                compiler's runtime helpers
  player/       the player record (player.h, fields.h, context.h), its state,
                resets and tables; ai/ (team AI decisions, ai/records.h),
                motion/ (movement, animation, actions and targets), ball/
                (ball, kicks, passes), team/ (team records, slots, pairs,
                ranking), zones/ (pitch zones, distances, contact), events/
  competition/  the competition around the matches: team selection, the
                group stage and bracket, the draws, the intro and rating
                screens
  engine/       start-up and the frame loop (main_loop.cpp), boot shims,
                interrupts, caches, tasks, files and assets, shared utilities
  libc/         the C library and the compiler's runtime: memory functions,
                setjmp, BSS clearing, the register-level helper bindings
  sdk/          Sega's Katana SDK as linked into the game: Kamui (graphics
                library memory, initialisation, rendering), GD file system,
                peripherals, flash and backup memory
  match/ hud/ camera/ stadium/ gfx/ math/ input/ save/ sound/
                one directory per game subsystem
src/devtools/   headless runner on the interpreter (boot trace for build.sh); fpscr_audit.cpp (VS2_FPSCR_AUDIT builds)
tools/recomp/   recompilers (recomp.py, armrecomp.py), instruction semantics
                (sem.py) and their data: names.txt, subsystems.txt,
                idle_loops.txt, notes.txt (why the remaining functions stay
                generated), vs2_flow.txt
gen/            generated from the user's disc, never committed
```

Dependencies point one way: `platform` → `hw`, `cpu`; `port`, `game` and the
generated code → `cpu` runtime (memory accessors, `Sh4Ctx`). Nothing in `hw`
knows about the game.

## Tier 1: generated code, organised and named

`tools/recomp/recomp.py` translates every function (6048, of which 2410 run
in play) into structured C++ - loops, if/else, register locals, the original
instruction as a comment on every line. It is organised for reading:

* **one file per subsystem**, `gen/recomp/<subsystem>_NN.cpp`, split by size
  for parallel compilation. Subsystems and the prefixes that select them are
  data (`tools/recomp/subsystems.txt`). Unnamed functions follow the nearest
  named function before them: the linker keeps a source file's functions
  together, so neighbours share a module. Sega's Katana SDK (`sdk`) is kept
  apart. The scan stops at the end of the code (`CODE_END`, 0C129B60): the
  data after it - starting with the SDK's version strings - was once decoded
  as 844 bogus functions;
* **names** for functions from `tools/recomp/names.txt` (2687 real names;
  1 is still `sub_` with a tentative description; `docs/06`);
* a header comment per function with its name, address and description, and
  for the functions that stay generated a note saying why and what they do
  (`tools/recomp/notes.txt`: exception vectors, position-independent boot code,
  hand-written assembly with private register protocols, idle loops);
* the **value of every literal-pool constant** next to the instruction that
  loads it (`mova @(0x0c02704c),r0  ; = @ 6.28318501f (0x40C90FDA)`), with the
  name of the global or function when the constant is an address
  (`tools/recomp/globals.txt`), and a note on the words `--widescreen`
  patches at boot.

## Tier 2: hand-written rewrites

A rewrite is ordinary typed C++ in `src/game/<subsystem>/`:

```cpp
// src/game/math/trig.cpp
float sin(BinaryAngle angle) {
    // Write angle = 2 * (t + n * pi/2) with |t| <= pi/4; then
    // sin(angle) = (-1)^n * sin(2t) and sin(2t) = 2 tan t / (1 + tan^2 t).
    const float half = to_radians(angle) / 2.0f;
    ...
}

VS2_GAME_FUNCTION(0x0C0276B0, math_sin_u16, game::math::sin)
```

The last line is all the plumbing: the generator finds it, emits the
original as `math_sin_u16_orig`, and routes every call of 0C0276B0 - direct,
indirect, or a branch into the function from another one - to the rewrite.
`call_native<>` (`src/game/abi.h`) reads the arguments from the SH-4
registers by C++ type (integers and pointers r4..r7, floats fr4..fr11) and
stores the result in r0 or fr0. Two other signatures cover what the C
convention cannot: a rewrite taking the whole register file
(`void fn(Sh4Ctx& cpu)`) is for originals with a private register protocol -
the compiler's runtime helpers, boot shims, `setjmp` - and the checker then
compares every register, not only the result; one returning `NeverReturns`
(the main loop) is never compared with its original, which would never give
control back, and is covered by the oracle. A binding may name the mirror the
code runs from (`0xAC004268` for a boot shim in the uncached P2 area): that is
where its entry safe point resumes. Guest pointers are 32-bit SH-4 addresses;
memory is accessed through `R8..R32` / `W8..W32` and typed helpers
(`load_vec3`, ...).

Shared building blocks, one copy each:

* `src/game/abi.h` - calling the game back (`call_game`, `tail_call_game`),
  stack depth (`GuestFrame`, `PushedWords` for arguments beyond r4..r7), the
  match context (`ContextPointer`, r14, and `context_angle`, its direction
  routine at word +0) and the multiplications that leave
  their product in MACL (`multiply_s16`, `multiply_u16`, `multiply_32`,
  `SavedMacl`), the interrupt mask (`interrupt_mask`, `set_interrupt_mask`),
  `trap` (trapa), the loop safe point (`loop_back_edge`) and `LentRegister`
  (a value lent to a callee-saved register a callee reads as a hidden input);
* `src/game/guest.h` - typed loads and stores, `GuestRecord` views,
  `signed_index` for byte table indices, `float_bits`;
* `src/game/math/heading.h` - `heading_gap`, the distance between two binary
  angles the short way round;
* `src/game/player/zones/planar.h` - `planar_distance`, the player code's
  distance with its tiny-square cut-off;
* `src/game/gfx/sprite_layout.h` - the sprite layout table (6-byte entry per
  sprite frame, width and height bytes) that the HUD and menu drawers read;
* `src/game/gfx/vector_unit.h` - the SH-4 matrix bank (XMTRX) and the
  `ftrv` / `fipr` products in the hardware's summation order
  (`planar_length_squared` for the game's `fipr` distance test); the math code's
  `math/current_matrix.h` is a thin layer over it;
* `src/game/libc/runtime.h` - the compiler's runtime helpers whose register
  conventions `call_game` cannot express, computed natively bit for bit:
  `game_div` / `game_mod` (through single floats, like math_div_int and
  math_mod_int), `logical_shift` (shld), the bitfield extracts and store;
  `libc/runtime_calls.cpp` binds the helpers themselves at register level.

All hand-written code (`src/`) builds warning-free with `-Wall -Wextra`; the
generated files opt out with `-w`, and `tools/rewrite_syntax.sh` treats
warnings as errors, so an unused helper is caught when it is written. Dead
code is found with a `-O0 -fno-inline -ffunction-sections` build linked with
`--gc-sections --print-gc-sections`: a function the linker drops that is also
absent from the final binary (`nm`) is unreferenced everywhere.

Rules that keep a rewrite exact:

1. **Same floating-point operations in the same order.** Single precision,
   no reassociation; `a * b + c` stays two roundings (as on the SH-4 `fmac`
   emulation) - the build compiles game code with `-ffp-contract=off` so no
   compiler or target can fuse it into an FMA. Constants bit-exact: the game's 2π is `0x40C90FDA`, one ulp
   below the nearest float, written as the hex literal `0x1.921FB4p+2f`.
2. **Same memory effects**, in an order that is equivalent for aliasing
   arguments (e.g. `scale_to_length(out, v, ...)` with `out == v`).
3. **Same hardware accesses** (registers, store queues) and the same changes
   to the interrupt state - in the sync timing model these are what time and
   interrupts depend on.
4. Data tables stay in game memory (`R16(kArctanTable + 2 * i)`), so the
   rewrite reads exactly what the original reads.

## Proof that nothing changes

* **Timing model.** Under the default *sync* timing (`docs/06`, "Timing"),
  emulated time does not depend on instruction counts, so a rewrite with the
  same effects cannot shift interrupts. This was tested before anything was
  rewritten: the first rewrite (`memset`) changed the exact-timing oracle and
  left the sync oracle byte-identical.
* **Differential check.** `VS2_CHECK_REWRITES=1` (or `=abort`) runs, for
  sampled calls of every rewrite (the first 64, then one in 4096), the
  original and the rewrite on the same saved state - main memory, the store
  queues and the CPU - and compares memory byte for byte (except the dead
  stack below the caller's stack pointer), the result register, the
  callee-saved registers, MACH/MACL, the matrix bank (XMTRX), FPU mode,
  emulated time, hardware-access count and interrupt window. (Video and
  sound memory are written only through the hardware path, so a function
  that writes them is never replayed.) A deliberately broken `memset` is reported at its 9th
  call with the first wrong byte. Functions whose original touches hardware
  cannot be replayed; they are reported and covered by the oracle. A rewrite
  called from inside another one's replay is checked as well, with its own
  snapshots (up to four levels): round 7's relocation of the asset table ran
  only inside the checked loader, so until then it was never compared.
* **Bisection.** Sampling can miss a rare divergent call; the oracle then
  differs. `VS2_DISABLE_REWRITES=name,name,...` (or `all`) runs those
  functions' originals at run time, so the oracle alone (3 minutes, four in
  parallel) bisects to the culprit without rebuilding. Round 2 found two
  rewrites this way (a branch wrongly judged dead; a callee reading registers
  the original left set) and sent them back.
* **Locating a mismatch.** A "hardware accesses" mismatch means the rewrite touched memory outside main RAM where
  the original did not (the original's replay touches none, or it is not replayed): `VS2_TRACE_HW_IN=<name>` with
  the checker logs those accesses - round 7's last defect read address 0x64 through a missing dereference.
* **What the checker cannot see.** It compares the registers a caller may
  rely on (result, callee-saved, MACL, SR, FPU mode), not the scratch
  registers a function leaves behind. Generated code that reads a scratch
  value an earlier callee left is covered by the oracle only - which is why
  the compiler's own helpers (whose scratch leftovers generated code may
  read) stay generated, and why such callers are left generated too.
* **Static review aids** catch the two most common defects before a run:
  `tools/reg_liveness.py <address>` lists the registers a callee reads
  without writing first (a rewrite must set them as the original left them),
  and `tools/frame_lint.py [files]` compares the stack depth of each
  rewrite at its first game call with the original's (pushes and stack
  arguments). Both list candidates, not proof: frames that differ but whose
  callees never read stale stack words pass the checker and the oracle.
* **One command** runs all of it for a batch: `tools/verify_rewrites.sh <cdi>`
  merges verified names, regenerates, builds, runs the differential check over
  four full sessions and the oracle, and summarises. Seeds 77 and 51 are the
  short sessions; seeds 303 and 13 run 40,000 frames, long enough to finish
  matches and reach the result and tournament screens
  (`VS2_VERIFY_SESSIONS="77:12001"` for a quick check).
* **Static aids.** `tools/reg_liveness.py <address>` lists a function's
  register inputs (it follows `frchg` / `fschg`, so XMTRX reads are not
  mistaken for front-bank reads); `tools/rewrite_draft.py <address>` prints
  a structured, unverified draft of a function - frame layout, resolved
  constants, loops and switches, typed loads and stores - to start a
  rewrite from.
* **Oracle.** `tools/bench.sh oracle` - eight screenshots across boot, menus
  and a match plus the raw audio of a 12,000-frame scripted run - must stay
  byte-identical to `work/out/oracle_sync/hashes.txt`.

## Progress

`tools/rewrite_progress.py <callcount file> --markdown` (call counts from
`VS2_CALLCOUNT` runs):

| subsystem | functions | run in play | named | rewritten |
|---|---:|---:|---:|---:|
| camera | 50 | 23 | 50 | 26 |
| engine | 505 | 229 | 505 | 228 |
| gfx | 1141 | 383 | 1141 | 367 |
| hud | 342 | 210 | 342 | 211 |
| input | 190 | 69 | 190 | 72 |
| match | 887 | 466 | 887 | 466 |
| math | 167 | 59 | 167 | 63 |
| player | 1391 | 880 | 1391 | 880 |
| save | 291 | 121 | 291 | 120 |
| sdk | 98 | 29 | 98 | 30 |
| sound | 83 | 56 | 83 | 56 |
| stadium | 55 | 30 | 55 | 30 |
| startup | 4 | 3 | 4 | 3 |
| total | 5204 | 2558 | 5204 | 2552 |

("rewritten" counts every bound function, live or not; "named" counts the
generated functions with a real name.) Of the 2558 functions that run in play,
2526 are rewritten and the other 32 stay generated, each with the reason in
`tools/recomp/notes.txt`: position-independent boot code that runs from the
P2 mirror, the exception dispatcher and the task context switch, the start-up
chain that reaches `c_setjmp` (which saves its caller's return address), the
stages of the hand-written model drawer and modifier-volume emitter (private
register protocols, FPU pair moves), idle loops the timing model needs, and a
few routines that jump into code shared with their neighbours with a frame
still open. Every function has a real name and a one-line description, including the
2511 that the recorded sessions never reach: those stay generated (the
differential check cannot prove a rewrite of code that never runs), and their
names and descriptions, made from their code, callees and callers, appear as
comments above the generated functions. Names of copies and alternate entries
say so (`_duplicate`, `_entry_plus_<n>_bytes`).

Two longer scripted sessions (seeds 7 and 145, 60,000 frames each) reach ten functions the
recorded sessions above never do. Six of them are rewritten and verified; four stages of the model
sub-drawer stay generated, with notes. The same sessions found two bugs in older rewrites
(`ai_check_facing`, `util_clear_slot_table`), now fixed. Verify a large change with them too:
`VS2_VERIFY_SESSIONS="7:60001 145:60001 77:12001 51:20001 303:40001 13:40001 17:40001"` (about 2.5 hours
with all seven in parallel; raise `VS2_CHECK_TIMEOUT` above its 9000 seconds if the machine is busy).

Rewritten so far:

* `src/game/libc/memory.cpp`: `memset`;
* `src/game/math/trig.cpp`: sine, cosine, tangent (continued fractions on the
  reduced angle) and the table-driven arctangent on binary angles;
* `src/game/math/vector.cpp`: inverse square root, vector length,
  scale-to-length;
* `src/game/gfx/matrix.cpp`: the graphics library's current matrix (the
  SH-4's XMTRX register bank) and matrix stack - push, pop, multiply,
  transpose, rigid inverse, translate, transform point / direction. These
  were hand-written assembly using paired FPU moves; the native versions
  state the precondition (FPSCR.SZ = 0) and fail loudly if it is broken;
* the first parallel round (integrated and verified as one batch): about 240 leaf functions of the player,
  match, HUD, camera, engine, input, memory-card, sound, graphics and math
  code (`src/game/<subsystem>/`), with record views (`player/player.h`) and
  named constants. The checker caught three defects on integration - an
  argument read from the wrong register and two constants one ulp away from
  the game's (`0.3` stored as `0x3E999999`) - all fixed before acceptance;
* rounds 2 to 4 (~900 functions, leaf and non-leaf): the per-
  frame player, AI and ball code, match flow, event rings, replays, HUD
  panels, camera follow, texture and tile-accelerator management, sound
  command rings, memory-card directory, asset groups, maple input.
  Non-leaf rewrites call game functions with `call_game` at the original's
  stack depth (`GuestFrame`) and make tail jumps with `tail_call_game` so
  callees see the original return address (task creation records it).

Every round was validated by the differential check over full scripted
sessions (seed 77, 12,000 frames; seed 51, 20,000 frames: about 136,000
compared calls in round 4, zero mismatches) and an identical sync oracle.
Integration found and sent back eleven defects over the four rounds (wrong
argument register, constants one ulp off, a field offset off by four, a
branch judged dead, callees reading registers the original left set, tail
calls seeing the wrong return address); five functions that could not be
made exact were returned to the generated code with the reason recorded.

Later rounds (5 to 23) took the rest of the live set: the remaining player,
AI, match, HUD and save code, then the harder cases - non-leaf functions with
stack arguments, the Katana SDK wrappers the game calls (`sdk/`), the
compiler's private runtime helpers bound at register level
(`libc/runtime_calls.cpp`), the start-up code that runs from the P2 mirror
(`engine/boot_helpers.cpp`, `libc/startup.cpp`), `setjmp`, and the frame loop
itself (`engine/main_loop.cpp`, bound as `NeverReturns`). The last pass split
the grab-bag files into topical ones, replaced the remaining placeholder
names, and applied `clang-format` over `src/game`. The final full check: five
scripted sessions (seeds 77, 51, 303, 13, 17), about 762,000 compared calls,
zero mismatches, and an identical sync oracle.

## Plan and finish line

Order of work, by value: math → graphics library (matrices, transforms,
camera projection) → camera → goal scoring → the hottest player, AI and match
functions → the rest of the live set by subsystem. Each step: read the
generated code, write the typed rewrite, run the differential check over a
full scripted session with zero mismatches, and keep the sync oracle
identical.

The work is finished when (1) every function that runs in play is either
rewritten in `src/game` or deliberately left generated with a reason
(Sega's SDK, compiler runtime helpers with private calling conventions,
machine-specific code such as the store-queue vertex streamers), (2) every
remaining generated function has a real name, and (3) both proofs above
hold.
