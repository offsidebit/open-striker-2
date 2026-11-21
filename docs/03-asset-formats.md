# Asset formats (first pass)

All numbers below are verified across the whole file set; field *semantics*
that are still inferred are marked **(inferred)**.

## Overview

| Ext | Files (asset table) | Bytes | Content |
|---|---|---|---|
| `.BIN` | 253 | 191 MB | 138 of them are `DTPK` audio banks; rest = data tables, voice banks, replay |
| `.POL` | 155 | 36 MB | polygon models, 16 headers + geometry streams |
| `.TEX` | 145 | 15 MB | raw 16-bit texel banks |
| `.TX1` | 76 | 16 MB | raw 16-bit texel banks (variant 1) |
| `.TX2` | 76 | 16 MB | raw 16-bit texel banks (variant 2) |
| `.PVR` | 1 (`0GDTEX.PVR`) | 131 KB | PowerVR texture, `GBIX`+`PVRT` |

`TX1`/`TX2` always come in **same-name, same-size pairs** (76 pairs, byte
content differs) — two versions of the same texture set, most likely
opaque/mirrored or different CLUT/mip variants.

## `.POL` — polygon models

Little-endian. Verified on all 155 files:

| Offset | Type | Value |
|---|---|---|
| `0x00` | u32 | `0x00000200` (constant, all 155) |
| `0x04` | u32 | build date, `YYYYMMDD` BCD-decimal, e.g. `0x19991110` (1999-11-10) |
| `0x08` | u32 | varies — likely section offset/count |
| `0x0C` | u32 | varies — frequently `0x001A0064`, `0x00060024` (two packed u16s) |
| `0x10` | u32 | `0x00000030` = 48 (constant) — header size |
| `0x14` | u32 | varies (`0x1C0`, `0x38`, `0xC0`, …) **(inferred: entry count or data start)** |
| `0x18` | u32 | **file size** (matches on all 155) |
| `0x1C` | u32 | varies (`0x4800`, `0x3580`, `0x23800`, …) **(inferred: offset/length of a section)** |
| `0x20`–`0x2C` | 4×u32 | zero in all files |
| `0x30`… | u32[] | ascending offsets into the file (e.g. `0x281, 0xD29, 0x17D1, 0x2279` for `COMMON1.POL`) |

The `0x30` array is the entry point for parsing: each element points at a
per-object block. Typical first entries are ~2.7 KB apart
(`COMMON1.POL`), which matches a per-model record.

**Decoding this format is best done from the loader in the binary**, not by
guessing: see the method at the end of this document.

## `.TEX` / `.TX1` / `.TX2` — textures (decoded)

No header: the files are raw 16-bit texels in the PowerVR2 native
**ARGB1555** format (`1 bit alpha, 5:5:5`), stored **Morton (Z-order)
twiddled** — the same layout PowerVR2 uses for `.PVR`.

Verification chain:

1. `0GDTEX.PVR` (131,104 bytes = 32-byte header + 256×256×2) decoded with
   Morton de-twiddling yields the **GD-ROM disc label artwork**; decoding it
   linearly yields horizontal streaks. That proves the twiddle order.
2. `STAR.TEX` (2,048 bytes = 1024 texels) decoded as a twiddled 32×32
   ARGB1555 image is a clean pink star sprite with a transparent background.

```bash
python3 tools/tex_decode.py extract/B/STAR.TEX out/tex/STAR.png        # twiddled
python3 tools/tex_decode.py extract/B/STAR.TEX out.png --linear        # scrambled
```

### Dimensions

* Power-of-two texel counts: `width = height = sqrt(texels)`; 2,048 bytes →
  32×32 (`STAR.TEX`, verified).
* Larger files (13,696 / 18,432 / 271,072 bytes …) are **banks of several
  textures**. Their sizes are not in the file — the engine gets them from the
  model that references the bank (see the texture descriptor below).

Bank splitting was attempted empirically and is **not solved**: searching the
binary for static `{w,h,format}` tables found none, and trying every
dimension/format/layout on `FLAG_ARG.TEX` produced only noise-level coherence
scores. Splitting into twiddled chunks is ambiguous because mostly-transparent
textures score low regardless of correctness. **295 of 297 texture files are in
this state**; only `STAR.TEX` and `0GDTEX.PVR` decode end-to-end.

### Texture descriptor

A texture descriptor is `{ s16 width, s16 height, u32 format, … }`. The engine
keeps one 0x3C-byte slot per texture id, fills it from the descriptor, and hands
the payload to `_kmLoadTexture`. Recovering the bank directory is the next step
for the multi-texture files.

`tools/tex_decode.py` decodes `STAR.TEX` (32×32) and `0GDTEX.PVR` (256×256). The
multi-texture banks still need sizes supplied by the models.

### `0GDTEX.PVR`

Standard PowerVR container: a `GBIX` global-index chunk followed by a `PVRT`
texture chunk, 32-byte header, then 256×256 twin. This is the disc-label image
the BIOS shows and is the cleanest end-to-end validation of the twiddle order.

## `DTPK` — sound banks (decoded)

138 `.BIN` files (191 MB) are AM2 **DTPK** sound banks — the format the AICA
sound processor plays. Layout confirmed against the
[AM2 DTPK SND specification](https://github.com/Preppy/dtpkdump)
(Sappharad / Vincent / Preppy) and verified on all 138 banks.

### Header

| Offset | Type | Meaning |
|---|---|---|
| `0x00` | char[4] | `DTPK` |
| `0x04` | u32 | bank id |
| `0x08` | u32 | file size (validated) |
| `0x20` | u32 | Combination table |
| `0x24` | u32 | Program definitions table |
| `0x28` | u32 | Unknown table |
| `0x2C` | u32 | Sequencer table |
| `0x30` | u32 | Sample playback info table |
| `0x34` | u32 | ICS table |
| `0x38` | u32 | Effects table |
| `0x3C` | u32 | **Sample table** |

Tables are optional and may be 0. For `BGM01.BIN`:
combination `0x60`, program `0x258`, sequencer `0xDFC`, effects `0x2CA8`,
sample `0x38D0`; spi and ics absent.

### Sample table

```
u32 lastIndex                      (count = lastIndex + 1)
entries of 0x10 bytes:
   u32 location   bits  0-22 sample offset (absolute, file-relative)
                         bit  23      quality (0 = 16-bit, 1 = 8-bit)
                         bit  24      format  (0 = PCM, 1 = 4-bit ADPCM)
                         bit  25      unknown
   u16 loopStart, u16 loopEnd      in samples
   u32 stereo (0 = mono, 0x80 = stereo)
   u32 length (bytes)
```

Verification: offsets are **contiguous** (each sample's `offset + length` equals
the next sample's `offset`), and `loopEnd` matches the decoded sample count
(`length*2` for ADPCM, `length` for 8-bit PCM). Sample 0 of `BGM01`: 19,836
ADPCM bytes → 39,672 samples, `loopEnd` 39,668.

### Extraction

```bash
python3 tools/dtpk.py extract/B/BGM01.BIN --list
python3 tools/dtpk.py extract/B/BGM01.BIN --extract out/wav
```

The AICA 4-bit ADPCM decoder (Yamaha step adaptation, scale table
`0E6 0E6 0E6 0E6 133 199 200 266`) is implemented in
`tools/dtpk.py`, which parses all 138 banks.

Corpus result: **49,137,667 frames ≈ 18.6 minutes** of audio at 44.1 kHz.

## `0GDTEX.PVR`

Standard PowerVR container: a `GBIX` global-index block followed by a `PVRT`
texture block; header length `0x08` in the `GBIX` chunk. This is the only asset
in a documented, tool-supported format (PVR viewers exist), and it is the
easiest end-to-end validation target for the native renderer.

---

# `.POL` — decoded geometry layout (updated)

## Header (verified on all 155 files)

| Offset | Type | Meaning |
|---|---|---|
| `0x00` | u32 | `0x00000200` magic |
| `0x04` | u32 | build date `YYYYMMDD` (e.g. `0x19991023`) |
| `0x08` | u32 | varies (flags/counts) |
| `0x0C` | u32 | varies (two packed u16s) |
| `0x10` | u32 | `0x30` — header size |
| `0x14` | u32 | **data start = `0x30 + 4*sectionCount`** |
| `0x18` | u32 | **file size** (validated: equals actual size on all 155) |
| `0x1C` | u32 | varies |
| `0x20`–`0x2C` | 4×u32 | zero |
| `0x30` | u32[] | `sectionCount` offsets into the file |

`sectionCount = (hdr[0x14] - 0x30) / 4` — verified exactly:
`COMMON1` 144, `COMMON2` 24, `DC1_OPL` 12.

## Geometry: triangle strips, not indexed triangles

The engine calls `_kmStartVertexStrip` / `_kmSetVertex`, and the data matches:
geometry is stored as **explicit strips**, each introduced by a vertex count:

```
u32 count
count × 32-byte vertex:
    float32 x, y, z      position
    float32 nx, ny, nz   normal (unit length — verified |n| = 1.0000)
    float32 u, v         texcoord
```

Evidence: across all 155 `.POL` files there are 40,583 detected vertex runs and
**28,497 are immediately preceded by a u32 equal to their vertex count**.

## What the models are

| File | Strips | Verts | Bounding box | Interpretation |
|---|---|---|---|---|
| `ST01.POL` | 2,575 | 12,491 | x[-128,125] y[-3,28] z[-119,123] | **stadium**, world-space |
| `COMMON1.POL` | 523 | 3,998 | x[-0.37,0.02] y[0,1.25] z[-0.16,0.13] | unit-scale figure (~1.25 units tall) |
| `ROBU_JPN.POL` | 1,114 | 5,883 | x[-0.5,0.6] y[-0.15,0.22] z[-0.24,0.27] | unit-scale figure |
| `DC1_OPL.POL` | 50 | 232 | x[-86,-2] y[1,19] z[-66,66] | world-space object |

So there are two conventions: **pre-positioned world geometry** (stadiums,
objects) and **unit-normalised models** (players) that must be transformed by
the caller.

## Tooling

```bash
python3 tools/pol_dump.py extract/B/ST01.POL out/obj/ST01.obj
```

`tools/pol_dump.py` walks the strip lists (validating every vertex: unit
normal, bounded position, sane UV), emits OBJ with per-strip triangle fans, and
reports coverage.

The OBJ of `ST01.POL` shows the stadium bowl: pitch outline, stands and roof.

## Strip header (verified)

Every strip is introduced by **8 bytes**:

| Field | Type | Meaning |
|---|---|---|
| `attribute` | u32 | strip bitfield (see below) |
| `vertexCount` | u32 | number of 32-byte vertices that follow |

Verified by walking the whole corpus: **111,666 strips / 543,038 vertices**
recovered across the 155 files, median coverage 43.8% (best 80.9%).

### `attribute` bitfield

Only **24 distinct values** occur, which is why it is a bitfield and not an id:

```
0x0a 0x12 0x13 0x16 0x2a 0x32 0x33 0x4a 0x52 0x53 0x56 0x6a
0x72 0x73 0x92 0x93 0x96 0xb2 0xb3 0xd2 0xd3 0xd6 0xf2 0xf3
```

The low nibble takes only `2, 3, 6, a` and the high nibble takes
`0,1,2,3,4,5,6,7,9,b,d,f`. Player models use only four values
(`0x72 0xf2 0x73 0xf3`) — i.e. two independent bits — while the stadium uses
all of them. This is consistent with the strip-mode argument of
`_kmStartVertexStrip` (primitive/UV mode in the low bits, material or texture
page in the high nibble), but the exact bit meanings are **not yet confirmed**.

## Coverage of the current parser

| Metric | Value |
|---|---|
| Files | 155 |
| Strips recovered | 111,666 |
| Vertices recovered | 543,038 |
| Median per-file coverage | 43.8% |
| Best | 80.9% (`ST_OP4_R.POL`) |

## Still unknown

* **A second record layout** exists: some strips carry an extra 8 bytes before
  each 32-byte vertex (observed in `ST01` around `0x950`, where a 7-vertex
  strip has `60 ff ff 5f 50 ff ff ff` before the first vertex). These 8 bytes
  are not floats and are probably packed colour/UV data. Handling it would lift
  coverage on the remaining files.
* Per-section transforms, texture references and material tables.
* `COMMON2.POL` only reaches 10% — it likely uses the alternate layout
  throughout.
* Backface/winding rules (needed for correct rendering) live in `attribute`.
* `RESCUP.POL` has **0%** strip coverage and uses a third layout: its section
  data contains u16 index runs (`e6ff d600 ca00 d000 cb00 …`, values ~0xC0–0xD7)
  next to vertices, i.e. *indexed* rather than strip geometry. It is 1 file of
  155, so the strip model covers the game's geometry except this outlier.

---

## The remaining data files (115 assets)

No format decoder covers 115 of the `.BIN` assets.
Spot-checking the named ones shows three distinct classes:

| File | Size | Structure |
|---|---|---|
| `MOTDAT.BIN` | 2,709,616 | **motion database**: u32 offset table (2,787 entries, ascending), `table[0]/4` entries, then records of 20–70 bytes |
| `REPLAY1/2.BIN` | 20,736 | replay streams — 32-bit words (`fe6f0042`, `3accfe03`) that look like recorded input frames |
| `NAME0.BIN`, `ADV.BIN`, `BESTG.BIN` | 2,097,152 / 524,288 / 327,680 | uniform fill (`0x070F`, `0x0CCC`) — cleared buffers rather than meaningful data |

`MOTDAT` records are bit-packed animation keyframes (the first record is
`08 00 10 51 55 55 55 40 …`); decoding them needs the interpolation routine in
the game code, so this is left as an open item alongside the texture banks.
