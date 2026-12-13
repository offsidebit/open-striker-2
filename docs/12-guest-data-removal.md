# Removing the guest memory and gen/ (measured 2026-12-13)

State: the backlog of generated functions that may run (`tools/recomp/migration_keep.txt`) is empty. Three played
sessions of 30,001 frames (seeds 7, 145, 301, `VS2_MIGRATE_STRICT=1`) ran no generated function outside it. `gen/` is
still built whole (5222 functions): `--prune` was tried twice and reverted, because a pruned function can be reached
through a dispatch table that the gate does not exercise (a53bf34). Pruning waits for many played sessions.

## What ties the native code to the console

| area            | guest loads/stores (`load<`/`store<`) | notes |
|-----------------|--------------------------------------:|-------|
| game/player     | 16,879 | |
| game/match      |  5,491 | |
| game/gfx        |  4,042 | |
| game/hud        |  1,819 | |
| game/save       |  1,463 | |
| game/engine     |  1,363 | |
| other game/*    |  3,564 | camera, competition, input, libc, math, sdk, sound, stadium |
| **total**       | **34,621** in 1,223 files (133k lines) | plus 9,293 `call_game` bridges |

`src/render`, `src/port`, `src/hw` and `src/platform` have no guest loads/stores.

## Order that removes layers without a flag day

1. Pick one subsystem whose data is self-contained (e.g. camera, 595 accesses), give its records host structs, keep a
   bridge that mirrors them to guest memory for the generated code that still reads them.
2. Gate-identical per subsystem; delete the bridge when no generated function reads that record.
3. `call_game` bridges disappear as their callee subsystem is converted (9,293 today).
4. When no live code reads guest RAM: delete `gen/`, `Sh4Ctx`, `rc_call`, then the TA byte path and the timing model.

A/B every step (`tools/bench.sh ab`), oracle and gate identical; keep a step only if it is not slower.

## Native code -> generated code (measured 2026-12-13)

Of the 527 generated functions that are not rewritten, only 24 have their address named anywhere in `src/`
(0C039AA0, 0C03A680, 0C04391E task_exit, 0C043892 task_destroy, 0C045B60, the leaf tables 0C046BF4..0C0477C0 and the
faded leaves 0C047B58..0C047F48 of the model emitter, 0C052610, 0C055500, 0C09A95C, 0C0AB93E, 0C0AB9F2, 0C0BDC28,
0C1202AE). Most are DATA tables the emitter points at or addresses in comments; none ran in the three 30,001-frame
strict sessions. The boundary between the native code and the generated tree is therefore small; what keeps the rest of
gen/ alive is only the dispatch tables and indirect jumps that `--prune` cannot prove unused (a53bf34).

## Checker findings on new seeds (2026-12-13)

Seeds 12, 16 and 17 (20,001 frames, 64 calls per function compared) found:
- `ai_code_allowed` (0C05C99E): the kind table at context +56 is a pointer, not an inline table; the rewrite read the
  wrong kind record (sometimes address 0x11). Fixed; seed 12 now has 0 mismatches.
- `hud_draw_pad_status` / `_thunk` (0C10E17E, 0C10F58E): differences in the locals of the parent's frame, which these
  pieces release on exit. They run only when the generated original of `hud_options_rows_draw` runs (under the
  checker); the game runs the native loop. Open: write the loop state back to the frame where the original keeps it.
