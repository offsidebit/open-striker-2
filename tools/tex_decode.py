#!/usr/bin/env python3
"""Decode Virtua Striker 2 .TEX/.TX1/.TX2 textures.

The files carry no header: they are raw 16-bit texel arrays in the PowerVR2
native format (ARGB1555), stored in **Morton (Z-order) twiddled** form - the
same layout used by .PVR (verified by decoding 0GDTEX.PVR, which yields the
GD-ROM label artwork).

For power-of-two textures the dimensions are sqrt(texels) and the image
de-twiddles exactly.  Larger files are banks of several textures; those still
need the sizes from the model that references them.

Usage:
    python3 tex_decode.py file.TEX out.png [--width W] [--linear]
"""
import sys, zlib, struct
import numpy as np


def argb1555_to_rgb(tex):
    a = (tex >> 15) & 1
    r = (tex >> 10) & 0x1F
    g = (tex >> 5) & 0x1F
    b = tex & 0x1F
    def exp5(v):
        return (v << 3) | (v >> 2)
    rgb = np.stack([exp5(r), exp5(g), exp5(b)], axis=-1).astype(np.uint8)
    rgb[a == 0] = 0
    return rgb


def score(arr):
    """Mean absolute neighbour difference; lower = more image-like."""
    if arr.shape[0] < 2 or arr.shape[1] < 2:
        return 1e9
    gx = np.abs(np.diff(arr.astype(np.int32), axis=1)).mean()
    gy = np.abs(np.diff(arr.astype(np.int32), axis=0)).mean()
    return gx + gy


def candidates(n_texels):
    out = []
    for w in range(8, 1025, 8):
        if n_texels % w == 0:
            h = n_texels // w
            if 8 <= h <= 1024:
                out.append((w, h))
    return out


def morton(x, y):
    r = 0
    for b in range(10):
        r |= ((x >> b) & 1) << (2 * b)
        r |= ((y >> b) & 1) << (2 * b + 1)
    return r


def detwiddle(flat, w, h):
    """Rearrange a Morton-order texel stream into a w x h image."""
    out = np.empty((h, w), dtype=flat.dtype)
    for y in range(h):
        for x in range(w):
            i = morton(x, y)
            if i < len(flat):
                out[y, x] = flat[i]
    return out


def decode(path, width=None, twiddled=True):
    d = np.frombuffer(open(path, "rb").read(), dtype="<u2")
    n = len(d)
    if width:
        w, h = width, n // width
    elif n & (n - 1) == 0:                      # power of two: square texture
        w = h = int(round(n ** 0.5))
    else:
        best = min(candidates(n), key=lambda wh: score(d[: (n // wh[0]) * wh[0]].reshape(wh[1], wh[0])))
        w, h = best
    if twiddled and w & (w - 1) == 0 and h & (h - 1) == 0:
        tex = detwiddle(d, w, h)
    else:
        tex = d[: (n // w) * w].reshape(h, w)
    return argb1555_to_rgb(tex), w, h


def write_png(path, img, scale=4):
    img = np.repeat(np.repeat(img, scale, axis=0), scale, axis=1)
    h, w, _ = img.shape
    raw = b"".join(b"\x00" + img[y].tobytes() for y in range(h))
    def chunk(t, data):
        c = t + data
        return struct.pack(">I", len(data)) + c + struct.pack(">I", zlib.crc32(c) & 0xFFFFFFFF)
    png = (b"\x89PNG\r\n\x1a\n"
           + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
           + chunk(b"IDAT", zlib.compress(raw, 6)) + chunk(b"IEND", b""))
    open(path, "wb").write(png)


if __name__ == "__main__":
    if len(sys.argv) < 3:
        print(__doc__); sys.exit(1)
    width = None
    if "--width" in sys.argv:
        width = int(sys.argv[sys.argv.index("--width") + 1])
    img, w, h = decode(sys.argv[1], width, twiddled="--linear" not in sys.argv)
    write_png(sys.argv[2], img)
    print(f"{sys.argv[1]}: {w}x{h} -> {sys.argv[2]}")
