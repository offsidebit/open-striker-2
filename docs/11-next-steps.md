# 11. Status and next steps

Goal: the best picture quality for the fewest resources on the development machine (Radeon Vega integrated GPU), with
the game as native as possible: no translation layers and no Dreamcast abstractions.

## Working rules

- Work on `main` only, without worktrees. Every verified step is committed and pushed.
- Never commit `extract/` or `gen/` (they come from Sega's disc).
- A performance change stays only if the A/B run shows a gain; a neutral change keeps `tools/gate.sh` identical.
- Before every commit: build, then pass both gates (16:9 and `--4x3`). The full checker (`tools/check.sh`) runs once per
  milestone.

## Done

| Step | Status |
|---|---|
| Game functions that run, rewritten in readable C++ (`src/game`) | done |
| Generated SH-4 code (`gen/recomp`), recompiler, development interpreter | removed on 2026-12-23 |
| Sprites, models, volumes, lines and scene state sent natively to the renderer | done |
| Native sound driver; effects (reverb) processed in blocks, without a thread of their own | done |
| Native widescreen, launcher, two players | done |
| Model transforms on the GPU (`--gpu-transform`, docs/13) | experimental, still slower to draw |

## To do

1. **Draw lists.** Done (docs/09): the lists are C++ objects, with no bytes or markers in console RAM. What remains is the
   game's own byte count and the end-of-list interrupts, which go away with the timing model.
2. **Textures.** Done (docs/09): decoded when the game loads them; the emulated video memory is gone. The game still
   manages its addresses.
3. **Data in emulated memory** (docs/12): C++ structures instead of records in console RAM, and direct C++ calls instead
   of `call_game` (done at 8,458 of 9,654 call sites: `functions.h`, `tools/calls_check.py`).
4. **Timing model and Holly**: timing driven by the real vsync and audio. This changes frames and audio, so it needs a new
   baseline.
5. **Peripherals**: only the BIOS remains (system information, settings in flash). Controllers, memory card and disc were
   done on 2026-12-24.

## Tools

- `tools/gate.sh <cdi> [--widescreen|--4x3] [--rebase]`: hashes of 11,829 frames and of the audio against
  `work/out/baseline*`. Use `--rebase` only after checking the pixels.
- `tools/check.sh <cdi> [seed:frames ...]`: every rewritten function against the original, in played sessions.
- `tools/bench.sh ab|oracle|profile` with `VS2_BIN_A` and `VS2_BIN_B`.
- `tools/sh4/disasm.py <address>`: the original function.
- Sessions: `VS2_RANDOM_INPUT=<seed> VS2_QUIT_FRAME=<n> VS2_FAST=1 VS2_DRAW_ONLY_SHOTS=1`.
- A rewritten loop that waits for the hardware must call `wait_for_hardware()`, or it never ends.
- `work/` can be regenerated, except `work/out/{baseline,baseline_43,oracle_43,oracle_sync,xdg}` and `work/bench/`.
