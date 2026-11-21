#!/usr/bin/env python3
"""Minimal OBJ rasteriser (numpy, no external deps) to preview extracted models.

Usage: python3 render_obj.py model.obj out.png [size] [yaw_deg]
"""
import sys, zlib, struct
import numpy as np

def load_obj(path):
    V, F = [], []
    for line in open(path):
        if line.startswith("v "):
            V.append([float(x) for x in line.split()[1:4]])
        elif line.startswith("f "):
            idx = [int(p.split("/")[0]) - 1 for p in line.split()[1:]]
            for i in range(1, len(idx) - 1):
                F.append([idx[0], idx[i], idx[i + 1]])
    return np.array(V, dtype=np.float64), np.array(F, dtype=np.int32)

def write_png(path, img):
    h, w, _ = img.shape
    raw = b"".join(b"\x00" + img[y].tobytes() for y in range(h))
    def chunk(t, d):
        c = t + d
        return struct.pack(">I", len(d)) + c + struct.pack(">I", zlib.crc32(c) & 0xffffffff)
    png = (b"\x89PNG\r\n\x1a\n"
           + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
           + chunk(b"IDAT", zlib.compress(raw, 6))
           + chunk(b"IEND", b""))
    open(path, "wb").write(png)

def render(V, F, size=640, yaw=35.0, pitch=-15.0):
    if len(F) == 0:
        raise SystemExit("no faces")
    c = (V.max(0) + V.min(0)) / 2
    P = V - c
    s = np.abs(P).max() or 1.0
    P = P / s * 1.05
    # kill degenerate geometry
    P = np.nan_to_num(P, nan=0.0, posinf=0.0, neginf=0.0)
    ry, rp = np.radians(yaw), np.radians(pitch)
    Ry = np.array([[np.cos(ry), 0, np.sin(ry)], [0, 1, 0], [-np.sin(ry), 0, np.cos(ry)]])
    Rx = np.array([[1, 0, 0], [0, np.cos(rp), -np.sin(rp)], [0, np.sin(rp), np.cos(rp)]])
    P = P @ Ry.T @ Rx.T
    P[:, 2] += 3.0                      # camera distance
    X = P[:, 0] / P[:, 2]
    Y = P[:, 1] / P[:, 2]
    px = (X * 0.5 + 0.5) * size
    py = (0.5 - Y * 0.5) * size
    # per-face normal in view space
    A, B, C = P[F[:, 0]], P[F[:, 1]], P[F[:, 2]]
    n = np.cross(B - A, C - A)
    ln = np.linalg.norm(n, axis=1)
    ln[ln == 0] = 1
    n = n / ln[:, None]
    light = np.array([0.35, 0.55, 0.75]); light /= np.linalg.norm(light)
    shade = np.clip(np.abs(n @ light), 0.12, 1.0)
    img = np.full((size, size, 3), 18, dtype=np.uint8)
    z = np.full((size, size), 1e9)
    for k in range(len(F)):
        x0, y0, x1, y1, x2, y2 = px[F[k, 0]], py[F[k, 0]], px[F[k, 1]], py[F[k, 1]], px[F[k, 2]], py[F[k, 2]]
        zz = (P[F[k, 0], 2] + P[F[k, 1], 2] + P[F[k, 2], 2]) / 3
        xmin, xmax = int(max(0, min(x0, x1, x2))), int(min(size - 1, max(x0, x1, x2)))
        ymin, ymax = int(max(0, min(y0, y1, y2))), int(min(size - 1, max(y0, y1, y2)))
        if xmin > xmax or ymin > ymax:
            continue
        xs = np.arange(xmin, xmax + 1) + 0.5
        ys = np.arange(ymin, ymax + 1) + 0.5
        gx, gy = np.meshgrid(xs, ys)
        d = (y1 - y2) * (x0 - x2) + (x2 - x1) * (y0 - y2)
        if abs(d) < 1e-12:
            continue
        a = ((y1 - y2) * (gx - x2) + (x2 - x1) * (gy - y2)) / d
        b = ((y2 - y0) * (gx - x2) + (x0 - x2) * (gy - y2)) / d
        g = 1 - a - b
        m = (a >= -0.001) & (b >= -0.001) & (g >= -0.001)
        if not m.any():
            continue
        sub = z[ymin:ymax + 1, xmin:xmax + 1]
        closer = m & (zz < sub)
        if not closer.any():
            continue
        sub[closer] = zz
        col = np.clip(np.array([120, 150, 190]) * shade[k], 0, 255).astype(np.uint8)
        target = img[ymin:ymax + 1, xmin:xmax + 1]
        target[closer] = col
    return img

if __name__ == "__main__":
    V, F = load_obj(sys.argv[1])
    size = int(sys.argv[3]) if len(sys.argv) > 3 else 640
    yaw = float(sys.argv[4]) if len(sys.argv) > 4 else 35.0
    img = render(V, F, size, yaw)
    write_png(sys.argv[2], img)
    print(f"{sys.argv[1]}: {len(V)} verts {len(F)} tris -> {sys.argv[2]}")
