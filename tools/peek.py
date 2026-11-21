#!/usr/bin/env python3
"""Read constants from the game's program image (work/build/1ST_READ.BIN).

usage: tools/peek.py <type> <address> [count]
  type: u8 s8 u16 s16 u32 s32 f32 str
"""
import struct
import sys

IMAGE, BASE = "work/build/1ST_READ.BIN", 0x0C010000
data = open(IMAGE, "rb").read()
kind, addr = sys.argv[1], int(sys.argv[2], 16) & 0x1FFFFFFF
count = int(sys.argv[3]) if len(sys.argv) > 3 else 1
fmt = {"u8": "<B", "s8": "<b", "u16": "<H", "s16": "<h", "u32": "<I", "s32": "<i", "f32": "<f"}
if kind == "str":
    end = data.index(b"\0", addr - BASE)
    print(data[addr - BASE:end].decode("latin-1"))
    sys.exit()
size = struct.calcsize(fmt[kind])
for i in range(count):
    a = addr + i * size
    (v,) = struct.unpack_from(fmt[kind], data, a - BASE)
    raw = struct.unpack_from("<" + {1: "B", 2: "H", 4: "I"}[size], data, a - BASE)[0]
    print(f"{a:08X} {v!r} (0x{raw:0{size * 2}X})")
