#!/usr/bin/env python3
"""
extract_cdi.py - Extract the ISO9660 filesystem from a Dreamcast GD-ROM .cdi image.

Dreamcast .cdi files (DiscJuggler container) as produced for GD-ROM dumps use
2336-byte sectors with 2048 bytes of user data at offset 0 of each sector.
The image starts with a small header + 150-sector (2 s) pregap, then the
low-density session, then (after the audio tracks) the high-density session
which is mastered with LBA starting at 45000.

Usage:
    python3 extract_cdi.py <image.cdi> <outdir>

Writes:
    <outdir>/<A|B>/<path>       extracted files
    <outdir>/manifest.json      size + md5 + sha1 + LBA per file
"""
import sys, os, json, mmap, struct, hashlib

SEC = 2336          # physical sector stride in the container
DATA = 2048         # user data per sector
SECTOR_OFFSET = 0   # user data starts at offset 0 inside the 2336-byte sector


class Image:
    def __init__(self, path):
        self.path = path
        self.f = open(path, "rb")
        self.mm = mmap.mmap(self.f.fileno(), 0, access=mmap.ACCESS_READ)
        self.size = os.path.getsize(path)
        self.sessions = self._find_sessions()

    def _find_sessions(self):
        """Locate ISO9660 PVDs and derive each session's track base + LBA bias."""
        out, off = [], 0
        while True:
            i = self.mm.find(b"CD001", off)
            if i < 0:
                break
            off = i + 1
            pvd = i - 1
            base = pvd - 16 * SEC              # PVD lives at session sector 16
            if base < 0 or pvd + 2048 > self.size:
                continue
            rec = self.mm[pvd:pvd + 2048]
            if rec[0] != 1 or rec[1:6] != b"CD001" or rec[6] != 1:
                continue                       # not a primary volume descriptor
            vsize = struct.unpack_from("<I", rec, 80)[0]
            lbs = rec[128]
            root_lba = struct.unpack_from("<I", rec, 158)[0]
            if lbs not in (0, 2048) or not (0 < vsize < 700000) or not (16 < root_lba < 700000):
                continue                       # reject random data hits
            out.append(dict(base=base, lba0=0, pvd=pvd))
        return out

    def sector(self, ses, lba, count=1):
        b = ses["base"]
        parts = []
        for i in range(count):
            o = b + (lba - ses["lba0"] + i) * SEC + SECTOR_OFFSET
            parts.append(self.mm[o:o + DATA])
        return b"".join(parts)

    def pvd(self, ses):
        d = self.sector(ses, 16)
        if d[1:6] != b"CD001":
            return None
        le32 = lambda o: struct.unpack_from("<I", d, o)[0]
        return dict(volume_id=d[40:72].decode("latin1").strip(),
                    volume_space=le32(80), root_lba=le32(156 + 2),
                    root_size=le32(156 + 10), logical_block=d[128])


def walk(img, ses, lba, size, depth=0, out=None, path=""):
    data = img.sector(ses, lba, (size + DATA - 1) // DATA) if size else b""
    i = 0
    while i < len(data):
        ln = data[i]
        if ln == 0:                                  # move to next sector
            i = ((i // DATA) + 1) * DATA
            continue
        rec = data[i:i + ln]
        if len(rec) < 34:
            break
        ex = struct.unpack_from("<I", rec, 2)[0]
        fs = struct.unpack_from("<I", rec, 10)[0]
        flags = rec[25]
        nlen = rec[32]
        name = rec[33:33 + nlen]
        if nlen == 1 and name in (b"\x00", b"\x01"):
            i += ln
            continue
        nm = name.decode("latin1").split(";")[0]
        out.append(dict(type="D" if flags & 2 else "F", path=path + "/" + nm,
                        lba=ex, size=fs, ses=ses["base"]))
        if flags & 2 and depth < 16:
            walk(img, ses, ex, fs, depth + 1, out, path + "/" + nm)
        i += ln


def main():
    if len(sys.argv) != 3:
        print(__doc__)
        sys.exit(1)
    img = Image(sys.argv[1])
    outdir = sys.argv[2]
    os.makedirs(outdir, exist_ok=True)
    print(f"image: {img.size} bytes, {len(img.sessions)} ISO sessions")
    entries, manifest = [], []
    for n, ses in enumerate(img.sessions):
        info = img.pvd(ses)
        if not info:
            continue
        # LBA 45000 bias for the high-density session
        ses["lba0"] = 45000 if info["root_lba"] > 30000 else 0
        label = "B" if ses["lba0"] == 45000 else "A"
        print(f"  session {label}: base={ses['base']:#x} volume='{info['volume_id']}' "
              f"root_lba={info['root_lba']} sectors={info['volume_space']}")
        got = []
        walk(img, ses, info["root_lba"], info["root_size"], 0, got, "")
        for e in got:
            e["label"] = label
            entries.append(e)
    for e in entries:
        dst = os.path.join(outdir, e["label"], e["path"].lstrip("/"))
        if e["type"] == "D":
            os.makedirs(dst, exist_ok=True)
            continue
        os.makedirs(os.path.dirname(dst), exist_ok=True)
        ses = next(s for s in img.sessions if s["base"] == e["ses"])
        data = img.sector(ses, e["lba"], (e["size"] + DATA - 1) // DATA)[:e["size"]]
        open(dst, "wb").write(data)
        manifest.append(dict(session=e["label"], path=e["path"], lba=e["lba"],
                             size=e["size"], md5=hashlib.md5(data).hexdigest(),
                             sha1=hashlib.sha1(data).hexdigest()))
    json.dump(manifest, open(os.path.join(outdir, "manifest.json"), "w"), indent=1)
    print(f"extracted {len(manifest)} files, {sum(m['size'] for m in manifest)/1e6:.1f} MB")


if __name__ == "__main__":
    main()
