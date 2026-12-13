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
