# Executable & engine architecture

## 1. The main binary

| Property | Value |
|---|---|
| File | `extract/B/1ST_READ.BIN` |
| Size | 2,162,688 bytes (`0x210000`) |
| Architecture | Hitachi SH-4, little-endian, 32-bit |
| Scrambled? | **No** — plain SH-4 code |
| Link base | `0x0C010000` (physical RAM) |
| Resident range | `0x0C010000` – `0x0C220000` |
| Functions | ~4,019 |

The file is *not* scrambled: it contains 5,189 `RTS` (`0x000B`), 2,703
`STS.L PR,@-R15` (`0x4F22`) and 19,304 `NOP` (`0x0009`) instructions, and every
prologue is 2-byte aligned. A scrambled image shows none of that structure.

## 2. Address spaces and the load-address trap

The Dreamcast SH-4 maps main RAM three times:

| Alias | Meaning |
|---|---|
| `0x0C000000` | physical (P0) |
| `0x8C000000` | cached virtual (P1) |
| `0xAC000000` | uncached virtual (P2) |

The BIOS loads `1ST_READ.BIN` at **`0x8C010000`**, but the game is linked for
**`0x0C010000`**. Proof: of 20,157 pointer constants in the image that target
`0x0C0xxxxx`, **17,227 fall inside `0x0C010000–0x0C220000`** (jump tables,
vtables, data structures). Any tool that reads the program must place it at
`0x0C010000`, or those 17k references point nowhere.

This also explains the residual Dreamcast→Naomi lineage: the code is an arcade
build whose memory map uses the physical base.

## 3. Boot path

The file starts with a small position-independent relocator. It copies 0x3F00 bytes from `0x0C010100` to **`0x0C004000`** and jumps there.
That region (file `0x100–0x4000`) is a **stage-2 hardware initialiser**: it
programs `CCR` (`0xFF00001C`), `MMUCR` (`0xFF000010`), the FPU and the
interrupt controller, all through the SH-4 MMIO page.

Entry points of interest:

| Address | Role |
|---|---|
| `0x0C004000` | stage-2 hardware init (runs from relocated copy) |
| `0x0C10D56C` | large system/game init; registers the asset table |
| `0x0C122F6C` | generic asset loader (see §5) |
| `0x0C0CDA30` | references `"VIRTUA STRIKER2"` / `"VS2_DATA_R"` — title screen |
| `0x0C122F40` | `set_asset_table(ptr, 0x2C1, …)` |

## 4. Statically linked SDK

The binary embeds the Sega **Katana** SDK rather than importing it:
`libninja.a` (PVR graphics), `libshinobi.a` (system/HW), `libsh4nlfzn.a`
(C runtime, Renesas toolchain), `libprofiler.a`.

91 functions were identified by matching their byte sequences
against signatures of known SDK functions (not part of this repository):

```
_gdFsGetLE4  _gdFsClose  _gdFsWaitCompleteReq       GD-ROM file system
_kmLoadTexture _kmiTXalloc _kmiFBalloc _kmiInitializeTA
_kmStartVertexStrip _kmSetVertex _kmiFBSortQueue     PVR / Tile Accelerator
_kmiInitializeHardware  _kmSetVSyncCallback
_mpdrv_*                                             Maple bus (controllers)
_vmsfs_*                                             VMU file system
_syTmrInit _syTmrCountToMicro  _syHwFinish           timers / HW sync
_memcpy _memcmp _setjmp __mult64 __bfsbu ...         C runtime
```

## 5. Asset system

The game addresses assets **by integer id**, not by name at the call site:

* `0x0C19F5F0` — `const char *asset_names[705]`, one pointer per asset.
* `0x0C122F40` — `set_asset_table(names, count=0x2C1, arg)`; stores the three
  values in `0x0C36232C/30/34`.
* `0x0C122F6C` — `assetLoad(id, dest)`:

```c
name = asset_names[id];
fd   = gdFsOpen(name);
size = gdFsGetSize(fd);
buf  = memalign(size + pad, 0x80);
read(fd, size >> 11, dest); // (2048-byte sectors)
gdFsWaitCompleteReq(fd);            // async GD-ROM read
gdFsClose(fd);
```

25 functions call `assetLoad`, one per asset family (models, textures, audio,
replay data, …). Twenty of them *take the loader's address* as a function
pointer, which is why the loaders are wired through a dispatch table.

**This is the single most valuable seam for a native port**: replacing
`assetLoad` with a `read()` from the extracted directory removes the entire
GD-ROM/GFS layer without touching game code.

## 6. Subsystem map (first pass)

| Subsystem | Evidence |
|---|---|
| Rendering | 7,328 constants pointing into `0xA0000000` (VRAM), PVR/Ninja calls, Tile Accelerator init |
| Sound | 263 constants pointing at `0xA0800000` (AICA); sound-mode config in `libshinobi` |
| Input | `_kdDevGetControllerInfo`, `_kdDevGetFD`, `_mpdrv_*` |
| Storage | `_gdFs*` (GD-ROM), `_vmsfs_*` (VMU) |
| Timing | `_syTmr*`, `_syHwFinish` |

## 7. Code layout

### Function distribution (4,019 functions)

| Range | Functions | Contents |
|---|---|---|
| `0x0C004000–0x0C008000` | 28 | stage-2 hardware init |
| `0x0C010000–0x0C020000` | 28 | CRT0 / libc entry |
| `0x0C020000–0x0C060000` | 1,508 | Katana SDK (GFS, Maple, Ninja, C runtime) |
| `0x0C060000–0x0C120000` | 2,331 | **game code** |
| `0x0C120000–0x0C1A0000` | 124 | game code / UI (asset table, menu) |
| `0x0C1A0000+` | — | data (strings, tables, name pointers) |

### Hub functions

| Address | Callers | Likely role |
|---|---|---|
| `0x0C122400` | 132 | float division helper (soft-float/FPU-mode dispatch) |
| `0x0C122420` | 124 | float division helper |
| `0x0C10AA1C` | 88 | RNG (`state * 0xAB0123 + 1`, xorshift-style) |
| `0x0C122798` | 87 | scalar/float conversion helper |
| `0x0C11603E` | 79 | 2-call wrapper around `0x0C124964` |
| `0x0C0ECE54` | 73 | resource/array update |
| `0x0C0EC33C` | 52 | **asset-family loader** (`assetLoad` + 0x14-stride descriptor walk) |

`0x0C10AA1C` is the RNG: it loads a state word from `[[r14+0x34]+0x40]`, multiplies
by `0xAB0123`, adds 1 and folds the result — a classic `rand()`. This is a good
first candidate for a native replacement.

### ABI notes

* **`r14` is a live-in context register.** Many game functions dereference
  `[r14+0x4c]`, `[r14+0xc4]`, `[[r14+0x34]+0x40]` without ever setting `r14`
  in their prologue (e.g. `0x0C0C9896` starts `mov.l r13,@-r15; mov r14,r3`).
  It carries a "current object / work pointer" supplied by the caller. Most
  call sites are indirect (`jsr @rN`), so its value cannot be proven statically.
  **Port implication:** the r14 base has to be resolved per call site; it is
  not a fixed global.
* **Hardware FPU is used** — `fmov.s`, `fmul`, `fadd` appear throughout
  (the game is *not* soft-float; the `sh4nlfzn` library is only the
  floating-point *support* library).
