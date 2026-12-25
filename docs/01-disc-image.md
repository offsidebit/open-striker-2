# Disc image analysis

## Source

| Property | Value |
|---|---|
| File | `Virtua Striker 2 (USA).cdi` |
| Size | 811,515,694 bytes |
| MD5 | `7d854ef8016adadaa700a786efc46c1c` |
| SHA-256 | `eeea54083c65b9b7d2cfa7520626d4d7573835e52a82cc323db45b211652e4bc` |

Despite the `.cdi` extension the file has **no `DiscJuggler` header** at offset 0.
The first 8 bytes are `00 00 20 00 00 00 20 00`, followed by zeros.

## Sector geometry

Decoded empirically (see `tools/extract_cdi.py`):

* **2336-byte sectors**, with the 2048 bytes of user data at **offset 0** of each
  sector (the remaining 288 bytes are the EDC/ECC area).
* **8-byte container header** at the top of the file.
* **150-sector pregap** (2 s) before the first session.
* Two ISO9660 sessions (GD-ROM): low-density and high-density.

Verification: the ISO Primary Volume Descriptor's `CD001` signature and the
Volume Descriptor Set Terminator are exactly 2336 bytes apart, and the PVD
sits at sector 16 of each session's track.

## Sessions

| | Session A (low density) | Session B (high density) |
|---|---|---|
| File base | `0x558C8` | `0x4B85988` |
| LBA base | 0 | 45000 |
| Sectors | 17,274 | 313,495 |
| Volume ID | `VS2DC` | `VS2DC` |
| Root directory LBA | 23 | 45023 |
| Files | 25 | 707 |
| File bytes | 38.4 MB | 234.9 MB |

Session A holds a set of ~1.5 MB `.BIN` files (`GAME.BIN`, `TITLE.BIN`,
`LRES.BIN`, `RNK*.BIN`, …); session B holds the game itself
(`1ST_READ.BIN`, 155 `.POL` models, 297 texture files, 138 `DTPK` audio banks).

Note: the declared volume size (313,495 sectors ≈ 732 MB) is much larger than
the sum of the contained files (235 MB): the GD-ROM mastering leaves large
unused gaps between extents.

## IP.BIN (boot sector, session B)

```
hardware  : SEGA SEGAKATANA
maker     : SEGA ENTERPRISES
media     : BC05 GD-ROM1/1
region    : JUE
version   : V1.002   19991213
boot file : 1ST_READ.BIN
product   : MK-51028
title     : VIRTUA STRIKER 2 VER.2000.1
```

`MK-51028` is the retail product code; `19991213` is the build date.
The game is a Dreamcast port of the Naomi title *Virtua Striker 2 ver. 2000.1*
and, as documented in `02-executable-and-engine.md`, it retains the Naomi
memory layout (RAM addressed at physical `0x0C000000`).

## Reproduction

```bash
python3 tools/extract_cdi.py "/path/to/Virtua Striker 2 (USA).cdi" extract
# -> extract/A/... extract/B/... extract/manifest.json
```

`manifest.json` records per file: session, path, LBA, size, MD5, SHA-1.
