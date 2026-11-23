#!/usr/bin/env python3
"""Compare two VS2_FRAME_HASH logs and report the first divergence.

The renderer migration (docs/09) changes who produces render::Frame. A pixel
oracle can hide ordering or material changes; the frame hash cannot. Run the
same scripted session twice - before and after a change - and diff the logs:

    VS2_FRAME_HASH=1 ... build/vs2 ... 2> before.txt
    VS2_FRAME_HASH=1 ... build/vs2 ... 2> after.txt
    python3 tools/frame_diff.py before.txt after.txt

Exit status 0 means every render call hashed identically.
"""
import re, sys

LINE = re.compile(r"\[framehash\] (\d+) ctx=([0-9a-f]+) verts=(\d+) draws=(\d+) shadows=(\d+) hash=([0-9a-f]+)")


def load(path):
    out = []
    with open(path, errors="replace") as f:
        for line in f:
            m = LINE.search(line)
            if m:
                out.append((int(m.group(1)), m.group(2), int(m.group(3)), int(m.group(4)),
                            int(m.group(5)), m.group(6)))
    return out


def main():
    if len(sys.argv) != 3:
        print(__doc__)
        sys.exit(2)
    a, b = load(sys.argv[1]), load(sys.argv[2])
    print(f"{sys.argv[1]}: {len(a)} renders")
    print(f"{sys.argv[2]}: {len(b)} renders")
    if not a or not b:
        print("no [framehash] lines found - was VS2_FRAME_HASH set?")
        sys.exit(2)
    n = min(len(a), len(b))
    for i in range(n):
        if a[i] != b[i]:
            print(f"first difference at render {i}:")
            print(f"  before: ctx={a[i][1]} verts={a[i][2]} draws={a[i][3]} shadows={a[i][4]} hash={a[i][5]}")
            print(f"  after : ctx={b[i][1]} verts={b[i][2]} draws={b[i][3]} shadows={b[i][4]} hash={b[i][5]}")
            sys.exit(1)
    if len(a) != len(b):
        print(f"identical for {n} renders, but the runs differ in length")
        sys.exit(1)
    print(f"identical: {n} renders, every hash equal")
    sys.exit(0)


if __name__ == "__main__":
    main()
