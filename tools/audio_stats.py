#!/usr/bin/env python3
"""Loudness profile of raw oracle audio (s16 stereo, 44.1 kHz): one RMS value per 10 s.

usage: tools/audio_stats.py <audio.raw> [...]
"""
import array, math, sys
for path in sys.argv[1:]:
    s = array.array("h", open(path, "rb").read())
    step = 44100 * 2 * 10
    rms = [math.sqrt(sum(x * x for x in s[i:i + step:16]) / max(1, len(s[i:i + step:16]))) for i in range(0, len(s), step)]
    print(f"{path}: {len(s) / 88200:.1f} s, RMS per 10 s:", " ".join(f"{r:.0f}" for r in rms))
