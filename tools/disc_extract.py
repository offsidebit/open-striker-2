"""Pull the two executables the recompilers need out of the user's disc image.

usage: disc_extract.py <disc.cdi> <outdir>
writes <outdir>/IP.BIN (boot sector block), <outdir>/1ST_READ.BIN and
<outdir>/SNDDRV.BIN and checks their hashes against the known release so a
wrong/modified disc is reported early. IP.BIN and 1ST_READ.BIN are embedded in
the game executable; at run time the disc only supplies assets.
"""
import hashlib
import os
import sys

sys.path.insert(0, os.path.dirname(__file__))
import extract_cdi as cdi  # noqa: E402

EXPECTED = {
    "IP.BIN": "80ebbbbeb7e6ceb0e6edc0d589f53bdeb9e2af22",
    "1ST_READ.BIN": "5c0d2eb230a7f986bcf199136dee4c006449a2ef",
    "SNDDRV.BIN": "36c3f8769dff9c395b5f9267d6f00dbac5781d93",
}


def main():
    img = cdi.Image(sys.argv[1])
    out = sys.argv[2]
    os.makedirs(out, exist_ok=True)
    found = {}
    for ses in img.sessions:
        info = img.pvd(ses)
        if not info:
            continue
        ses["lba0"] = 45000 if info["root_lba"] > 30000 else 0
        if ses["lba0"] == 45000 and "IP.BIN" not in found:
            found["IP.BIN"] = img.sector(ses, 45000, 16)      # first 16 sectors of the HD area
        entries = []
        cdi.walk(img, ses, info["root_lba"], info["root_size"], 0, entries, "")
        for e in entries:
            name = e["path"].lstrip("/")
            if name in EXPECTED and e["type"] == "F" and name not in found:
                s2 = next(s for s in img.sessions if s["base"] == e["ses"])
                data = img.sector(s2, e["lba"], (e["size"] + 2047) // 2048)[:e["size"]]
                found[name] = data
    for name in EXPECTED:
        if name not in found:
            sys.exit(f"error: {name} not found on disc - is this Virtua Striker 2 (USA)?")
        data = found[name]
        open(os.path.join(out, name), "wb").write(data)
        h = hashlib.sha1(data).hexdigest()
        print(f"{name}: {len(data)} bytes sha1={h}")
        if EXPECTED[name] and h != EXPECTED[name]:
            print(f"warning: {name} differs from the supported release ({EXPECTED[name]}); "
                  "the recompiled build may not work", file=sys.stderr)


if __name__ == "__main__":
    main()
