#!/usr/bin/env python3
"""Decode-coverage report for every asset in the game's 705-entry table.

Runs each decoder the project has (POL geometry, DTPK sound banks, TEX/PVR
textures) over the extracted tree and reports what the native port can load.

Usage: python3 asset_report.py extract/B [out.json]
"""
import json, os, struct, sys, collections

def pol_stats(d):
    if len(d) < 0x34 or struct.unpack_from("<I", d, 0)[0] != 0x200:
        return None
    import math
    def vok(o):
        if o + 32 > len(d): return False
        x, y, z, nx, ny, nz, u, v = struct.unpack_from("<8f", d, o)
        ln = math.sqrt(nx * nx + ny * ny + nz * nz)
        return (0.9 < ln < 1.1 and max(abs(x), abs(y), abs(z)) < 10000
                and -8 < u < 8 and -8 < v < 8)
    o, strips, verts = 0x38, 0, 0
    while o + 40 < len(d):
        a, c = struct.unpack_from("<2I", d, o)
        if 3 <= c <= 4000 and o + 8 + c * 32 <= len(d) and all(vok(o + 8 + i * 32) for i in range(c)):
            strips += 1; verts += c; o += 8 + c * 32
        else:
            o += 4
    return dict(strips=strips, verts=verts, coverage=round(100.0 * verts * 32 / len(d), 1))

def dtpk_stats(d):
    if d[:4] != b"DTPK":
        return None
    st = struct.unpack_from("<I", d, 0x3C)[0]
    if not st or st + 4 > len(d):
        return dict(samples=0)
    n = struct.unpack_from("<I", d, st)[0] + 1
    frames = 0
    for i in range(n):
        o = st + 4 + i * 16
        if o + 16 > len(d): break
        loc, ls, le, stereo, ln = struct.unpack_from("<IHHII", d, o)
        if ln and (loc & 0x7FFFFF) + ln <= len(d):
            frames += ln * 2 if (loc >> 24) & 1 else (ln if (loc >> 23) & 1 else ln // 2)
    return dict(samples=n, frames=frames)

def tex_stats(d):
    if len(d) % 2: return None
    n = len(d) // 2
    if n and (n & (n - 1)) == 0:
        side = int(round(n ** 0.5))
        if side * side == n:
            return dict(width=side, height=side)
        return dict(bank=True, texels=n)
    return dict(bank=True, texels=n)

def main():
    root = sys.argv[1]
    names = [l.split("\t")[1].strip()
             for l in open(os.path.join(os.path.dirname(__file__), "..", "native", "gen",
                                        "asset_db.tsv"), encoding="latin1") if "\t" in l]
    rows, kinds = [], collections.Counter()
    for i, name in enumerate(names):
        p = os.path.join(root, name)
        if not os.path.exists(p):
            rows.append(dict(id=i, name=name, status="missing")); continue
        d = open(p, "rb").read()
        ext = os.path.splitext(name)[1].upper()
        info = {"id": i, "name": name, "size": len(d), "ext": ext}
        if ext == ".POL":
            s = pol_stats(d); info.update(kind="model", decoded=bool(s), **(s or {}))
        elif d[:4] == b"DTPK":
            s = dtpk_stats(d); info.update(kind="audio", decoded=bool(s), **(s or {}))
        elif ext in (".TEX", ".TX1", ".TX2"):
            s = tex_stats(d); info.update(kind="texture", decoded=bool(s and not s.get("bank")),
                                          **(s or {}))
        else:
            info.update(kind="data", decoded=False)
        kinds[(info["kind"], info["decoded"])] += 1
        rows.append(info)
    out = sys.argv[2] if len(sys.argv) > 2 else os.path.join(root, "asset_report.json")
    json.dump(rows, open(out, "w"), indent=1)
    print(f"assets: {len(rows)} -> {out}")
    for (k, d), c in sorted(kinds.items()):
        print(f"  {k:8} decoded={str(d):5} {c:4}")
    pol = [r for r in rows if r.get("kind") == "model"]
    print(f"  models : {sum(r['verts'] for r in pol):,} vertices from {len(pol)} files")
    aud = [r for r in rows if r.get("kind") == "audio"]
    print(f"  audio  : {sum(r['frames'] for r in aud):,} frames "
          f"({sum(r['frames'] for r in aud)/44100/60:.1f} min) from {len(aud)} banks")
    tex = [r for r in rows if r.get("kind") == "texture"]
    print(f"  textures: {sum(1 for r in tex if r['decoded'])} decode fully, "
          f"{sum(1 for r in tex if not r['decoded'])} are banks")

if __name__ == "__main__":
    main()
