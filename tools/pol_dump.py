#!/usr/bin/env python3
"""Extract geometry from a Virtua Striker 2 .POL model.

Recovered format (see docs/03-asset-formats.md):

  header  0x00 u32 magic 0x200 | 0x04 u32 build date YYYYMMDD
          0x10 u32 0x30 (header size)
          0x14 u32 data start = 0x30 + 4*sectionCount
          0x18 u32 file size
          0x30 u32 sectionOffsets[sectionCount]

  geometry is a list of triangle STRIPS (the engine calls
  _kmStartVertexStrip/_kmSetVertex).  Each strip:

      u32 attribute        bitfield, 24 distinct values observed
                           (low bits = primitive/UV mode, high nibble = material)
      u32 vertexCount
      vertexCount x 32 bytes:
          float32 x, y, z        position
          float32 nx, ny, nz     unit normal
          float32 u, v           texcoord

Usage: python3 pol_dump.py file.POL [out.obj]
"""
import struct, math, sys, os, collections

REC = 32

def valid_vertex(d, o):
    if o + REC > len(d):
        return False
    x, y, z, nx, ny, nz, u, v = struct.unpack_from("<8f", d, o)
    ln = math.sqrt(nx * nx + ny * ny + nz * nz)
    return (0.9 < ln < 1.1 and max(abs(x), abs(y), abs(z)) < 10000
            and -8.0 < u < 8.0 and -8.0 < v < 8.0)


def parse_header(d):
    if len(d) < 0x34 or struct.unpack_from("<I", d, 0)[0] != 0x200:
        raise ValueError("not a .POL file")
    data_start = struct.unpack_from("<I", d, 0x14)[0]
    size = struct.unpack_from("<I", d, 0x18)[0]
    count = (data_start - 0x30) // 4
    return dict(date=struct.unpack_from("<I", d, 4)[0],
                header_size=struct.unpack_from("<I", d, 0x10)[0],
                data_start=data_start, file_size=size,
                size_ok=(size == len(d)),
                sections=struct.unpack_from("<%dI" % count, d, 0x30) if count else ())


def parse_strips(d):
    """Walk strip headers; resync by 4 bytes when a header fails validation."""
    out, o = [], 0x38
    while o < len(d) - 40:
        attr, count = struct.unpack_from("<2I", d, o)
        if 3 <= count <= 4000 and o + 8 + count * REC <= len(d):
            if all(valid_vertex(d, o + 8 + i * REC) for i in range(count)):
                out.append((attr, [struct.unpack_from("<8f", d, o + 8 + i * REC)
                                   for i in range(count)]))
                o += 8 + count * REC
                continue
        o += 4
    return out


def write_obj(strips, path, name):
    with open(path, "w") as f:
        f.write("# %s - extracted from Virtua Striker 2 (USA)\n" % name)
        base = 1
        group = None
        for attr, s in strips:
            if attr != group:
                f.write("g attr_%02x\n" % attr)
                group = attr
            for (x, y, z, nx, ny, nz, u, v) in s:
                f.write("v %.6f %.6f %.6f\n" % (x, y, z))
            for (x, y, z, nx, ny, nz, u, v) in s:
                f.write("vn %.6f %.6f %.6f\n" % (nx, ny, nz))
            for (x, y, z, nx, ny, nz, u, v) in s:
                f.write("vt %.6f %.6f\n" % (u, v))
            for t in range(len(s) - 2):              # triangle strip
                a, b, c = base + t, base + t + 1, base + t + 2
                if t % 2:
                    a, b = b, a
                f.write("f %d/%d/%d %d/%d/%d %d/%d/%d\n" %
                        (a, a, a, b, b, b, c, c, c))
            base += len(s)


def main():
    if len(sys.argv) < 2:
        print(__doc__); sys.exit(1)
    path = sys.argv[1]
    d = open(path, "rb").read()
    h = parse_header(d)
    strips = parse_strips(d)
    nv = sum(len(s) for _, s in strips)
    print("%s: %d bytes date=%#x sections=%d size_ok=%s" %
          (os.path.basename(path), len(d), h["date"], len(h["sections"]), h["size_ok"]))
    print("  strips=%d verts=%d coverage=%.1f%%" % (len(strips), nv, 100.0 * nv * 32 / len(d)))
    if strips:
        xs = [v[0] for _, s in strips for v in s]
        ys = [v[1] for _, s in strips for v in s]
        zs = [v[2] for _, s in strips for v in s]
        print("  bbox x[%.2f,%.2f] y[%.2f,%.2f] z[%.2f,%.2f]" %
              (min(xs), max(xs), min(ys), max(ys), min(zs), max(zs)))
        print("  attributes:", dict(collections.Counter(hex(a) for a, _ in strips)))
    if len(sys.argv) > 2:
        write_obj(strips, sys.argv[2], os.path.basename(path))
        print("  wrote", sys.argv[2])


if __name__ == "__main__":
    main()
