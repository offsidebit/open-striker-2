#!/usr/bin/env python3
"""DTPK sound-bank parser/extractor for Virtua Striker 2 (USA).

DTPK is AM2's AICA sound bank: sample data plus the tables the AICA plays it
with. Format from the AM2 DTPK SND specification (Sappharad/Vincent/Preppy).

Header: "DTPK", u32 id @0x04, u32 size @0x08, then eight u32 table offsets
@0x20..0x3C: combination, program, unknown, sequencer, spi, ics, effects, sample.

Sample table @header[0x3C]:
    u32 lastSampleIndex
    entries of 0x10 bytes:
        u32 location  bits 0-22 offset, 23 quality, 24 format(1=ADPCM),
            25 unknown, 26-31 type
        u16 loopStart, u16 loopEnd      (in samples)
        u32 stereo (0 = mono, 0x80 = stereo)
        u32 length (bytes)

Usage:
    python3 dtpk.py bank.BIN --list
    python3 dtpk.py bank.BIN --extract OUTDIR
"""
import struct, sys, os, wave

TABLE_NAMES = ["combination", "program", "unknown", "sequencer",
               "spi", "ics", "effects", "sample"]

SCALE = (0x0E6, 0x0E6, 0x0E6, 0x0E6, 0x133, 0x199, 0x200, 0x266)


class Dtpk:
    def __init__(self, data):
        if data[:4] != b"DTPK":
            raise ValueError("not a DTPK file")
        self.d = data
        self.size = struct.unpack_from("<I", data, 0x08)[0]
        self.tables = dict(zip(TABLE_NAMES, struct.unpack_from("<8I", data, 0x20)))
        self.samples = self._samples()

    def _samples(self):
        st = self.tables["sample"]
        if not st or st >= len(self.d):
            return []
        count = struct.unpack_from("<I", self.d, st)[0] + 1
        out = []
        for i in range(count):
            o = st + 4 + i * 16
            if o + 16 > len(self.d):
                break
            loc, ls, le, stereo, ln = struct.unpack_from("<IHHII", self.d, o)
            if ln == 0 or (loc & 0x7FFFFF) + ln > len(self.d):
                continue
            out.append(dict(index=i, offset=loc & 0x7FFFFF,
                            quality=(loc >> 23) & 1, adpcm=(loc >> 24) & 1,
                            loop_start=ls, loop_end=le, stereo=stereo == 0x80,
                            length=ln))
        return out

    def pcm(self, s):
        """Decode one sample to a list of int16."""
        raw = self.d[s["offset"]:s["offset"] + s["length"]]
        if s["adpcm"]:
            return adpcm_decode(raw)
        if s["quality"]:                       # 8-bit
            return [((b ^ 0x80) - 0x80) * 256 for b in raw]
        return list(struct.unpack("<%dh" % (len(raw) // 2), raw[:len(raw) // 2 * 2]))

    def write_wav(self, s, path, rate=44100):
        data = self.pcm(s)
        with wave.open(path, "wb") as w:
            w.setnchannels(1)
            w.setsampwidth(2)
            w.setframerate(rate)
            w.writeframes(struct.pack("<%dh" % len(data), *data))
        return len(data)


def adpcm_decode(raw):
    """AICA/Yamaha 4-bit ADPCM: low nibble first, 2 samples per byte."""
    out = []
    scale, prev = 0x7F, 0
    for byte in raw:
        for nib in (byte & 0x0F, byte >> 4):
            delta = nib & 7
            step = (delta * 2 + 1) * scale // 8
            prev += -step if (nib & 8) else step
            prev = -32768 if prev < -32768 else (32767 if prev > 32767 else prev)
            scale = max(127, min(24576, scale * SCALE[delta] // 256))
            out.append(prev)
    return out


def main():
    if len(sys.argv) < 3:
        print(__doc__); sys.exit(1)
    path, mode = sys.argv[1], sys.argv[2]
    bank = Dtpk(open(path, "rb").read())
    name = os.path.basename(path)
    if mode == "--list":
        print(f"{name}: {os.path.getsize(path)} bytes, declared {bank.size}")
        print("  tables:", {k: hex(v) for k, v in bank.tables.items() if v})
        print(f"  samples: {len(bank.samples)}")
        for s in bank.samples:
            kind = "ADPCM" if s["adpcm"] else ("PCM8" if s["quality"] else "PCM16")
            n = s["length"] * 2 if s["adpcm"] else (s["length"] if s["quality"] else s["length"] // 2)
            print(f"    [{s['index']:2}] @{s['offset']:#08x} {kind:6} len={s['length']:6} "
                  f"~{n:6} samples  loop={s['loop_start']}..{s['loop_end']}")
        return
    if mode == "--extract":
        outdir = sys.argv[3]
        os.makedirs(outdir, exist_ok=True)
        total = 0
        for s in bank.samples:
            p = os.path.join(outdir, f"{os.path.splitext(name)[0]}_{s['index']:02d}.wav")
            n = bank.write_wav(s, p)
            total += n
        print(f"{name}: wrote {len(bank.samples)} wavs, {total} samples "
              f"({total/44100:.1f}s @44.1kHz) -> {outdir}")
        return
    print(__doc__)


if __name__ == "__main__":
    main()
