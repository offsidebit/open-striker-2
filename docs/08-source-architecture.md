# Source architecture and the readable rewrite

The game's code reaches us as 2.1 MB of SH-4 machine code. This document describes how the source that replaces it is
organised, how a rewrite is written, and how each one is proven not to change the game.

## Layout

```
src/cpu/        SH-4 context and helpers (sh4ctx.h), CPU services (sh4core.cpp),
                calls by address and interrupts (rc_runtime.*), the runner for
                original code (original.cpp, sh4_instructions.inc; only in vs2-check)
src/hw/         Dreamcast hardware: memory map (mem.cpp), Holly system bus,
                video registers (holly.cpp), memory card (memory_card.cpp), tile accelerator
                (ta.cpp), sound chip (aica.cpp, aica_dsp.cpp), BIOS (bios.cpp), boot (boot.cpp)
src/platform/   the host: SDL main loop and pacing (main.cpp), input, diagnostics,
                display list -> triangles, texture cache,
                OpenGL renderer (gl_renderer.cpp), PNG
src/port/       the layer over the operating system (host.h) and what this
                port changes in the game: widescreen, idle waits,
                native coroutines for the game's task scheduler
src/game/       game functions rewritten by hand, by subsystem;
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
tools/sh4/      disassembler (disasm.py) and what is known about the original:
                names.txt, globals.txt, notes.txt
```

Dependencies point one way: `platform` → `hw`, `cpu`; `port` and `game` → `cpu` runtime (memory accessors, `Sh4Ctx`). Nothing in `hw`
knows about the game.

## Rewrites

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

The last line is all the plumbing: it binds the address, and every call of 0C0276B0 reaches the rewrite.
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

* `src/game/<subsystem>/functions.h` - the functions of that subsystem the rest of the game calls, by name:
  `call::hud_hide_side_markers(slot)`, or `call::sprite_layer_alloc.tail(...)` for a tail jump. The arguments are
  typed and the native function is called directly (`GameFunction` in `abi.h`): a plain C++ call, which leaves the
  SH-4 registers alone except for the context (r14). A function that needs a value its original found in some register
  takes it as a parameter. `tools/calls_check.py` checks the headers against the bindings, and a build with
  `-DVS2_POISON_REGISTERS` fills the registers with garbage around every such call, so that code still reading one
  shows up in the gate;
* `src/game/last_float.h` - the one hidden value that could not become a parameter: the rate of the actions of kind 24;
* `src/game/abi.h` - calling the game back by address (`call_game`, `tail_call_game`: function pointers in the game's
  data, and routines that work on the registers themselves),
  stack space for locals whose address a callee gets (`GuestFrame`; arguments past the registers are ordinary parameters), the
  match context (`ContextPointer`, r14, and `context_angle`, its direction
  routine at word +0) and the multiplications that leave
  their product in MACL (`multiply_s16`, `multiply_u16`, `multiply_32`,
  `SavedMacl`), the interrupt mask (`interrupt_mask`, `set_interrupt_mask`),
  `trap` (trapa), the waits (`wait_for_hardware`) and `LentRegister`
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

All code builds warning-free with `-Wall -Wextra -Wshadow`. Dead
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
* **Scripted calls.** Some functions run only in a rare stadium or on a screen
  a session hardly ever shows. `VS2_CHECK_CALLS=<file>` with the checker calls
  them in the middle of a match with chosen arguments and pokes, compares, and
  puts everything back; the file's format is described in
  `src/game/rewrite_check.cpp`.
* **Fuzzed calls.** `tools/fuzz_signatures.py > list` and `VS2_CHECK_FUZZ=list` with the checker call every rewrite
  every few frames, with arguments seen in play and small changes in the structures they point to, and compare each
  call with the original (`src/game/rewrite_fuzz.cpp`). `VS2_CHECK_FIRST=0` leaves only these comparisons. A reported
  difference needs reading: values the game never passes (80 players from a list of 12, an address inside a device)
  make the original overrun its own variables, where the rewrite does not.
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
  the compiler's own helpers are bound at register level, where every
  register is compared.
* **One command:** `tools/check.sh <cdi>` runs the checker over five long sessions in parallel and summarises
  (`tools/check.sh <cdi> 77:12001` for a quick look). The checking is done by
  `vs2-check`, which the script builds.
* **Reading an original:** `python3 tools/sh4/disasm.py <address>`; `tools/reg_liveness.py <address>` lists its register
  inputs (it follows `frchg` / `fschg`, so XMTRX reads are not mistaken for front-bank reads).
* **Oracle.** `tools/bench.sh oracle` - eight screenshots across boot, menus
  and a match plus the raw audio of a 12,000-frame scripted run - must stay
  byte-identical to `work/out/oracle_sync/hashes.txt`.

## Progress

Every function that runs in any recorded session is rewritten (about 2,580). The other functions of the program were
never seen running; if one is ever called it runs from the original code and is reported (docs/06). `tools/sh4/notes.txt`
explains the originals with unusual control flow.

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
  command rings, memory-card directory, asset groups, controller input.
  Non-leaf rewrites called game functions at the original's
  stack depth (`GuestFrame`, no longer needed since 2026-12-23) and make tail jumps with `tail` so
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
