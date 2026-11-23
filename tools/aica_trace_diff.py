#!/usr/bin/env python3
"""Compare two VS2_AICA_TRACE logs (lines "sample who offset size value", who A = sound driver, S = SH-4).

Typical use: the ARM7 driver's trace against the native driver's (VS2_NATIVE_SOUND=1) for the same session.

  tools/aica_trace_diff.py ref.txt native.txt                 strict: ordered stream of driver writes
  tools/aica_trace_diff.py ref.txt native.txt --channels      voices may get different channel numbers
  tools/aica_trace_diff.py ref.txt native.txt --channels --reorder 64
                                                              ... and writes may move by up to 64 places
  tools/aica_trace_diff.py shadow.txt --pair                  one VS2_NATIVE_SOUND=shadow trace: the ARM's
                                                              writes (A) against the native shadow's (N)

What is compared: the ordered stream of (offset, size, value) of the driver's register writes, sample numbers
ignored. Housekeeping is filtered out: INTClear (0x2d04), the MSLC / MOBUF register (0x280c/0x280d: the voice monitor
selects a voice there on every pass), the timer B reload (0x2894) and interrupt acknowledges (0x28a4). Everything else
is kept: voice registers (offsets < 0x2000, KYONEX included as bit 15 of +0x00 / the byte +0x01), the DSP (0x2000..,
0x3000.., 0x4000..), the mixer and the common registers.

--channels: a voice in one trace may be on another channel in the other (voice frees depend on when the voice
monitor looks at a voice, so a small timing difference changes which channel the free ring hands out next). A
channel mapping is kept; it is set at a voice's first write (note-on: +0x10 W32; ICS layer: +0x00 W32 0x8000 from
the register template) and every other write must agree with it. A difference that only this mapping absorbs is a
benign allocation difference; a different register value is not.
--reorder N: a write may also be matched with one up to N places later in the other stream (benign reordering:
e.g. a voice freed by the monitor one pass earlier or later relative to a note-on); the number of moved writes is
reported, the first write with no partner in the window is the divergence.
"""
import argparse
import collections
import sys

HOUSEKEEPING = {0x2d04, 0x2d05, 0x280c, 0x280d, 0x2894, 0x28a4}


def load(path, who, limit):
    out = []   # (offset, size, value, sample, line number)
    with open(path) as f:
        for n, line in enumerate(f, 1):
            p = line.split()
            if len(p) != 5 or p[1] not in who:
                continue
            off = int(p[2], 16)
            if off in HOUSEKEEPING:
                continue
            out.append((off, int(p[3]), int(p[4], 16), int(p[0]), n))
            if limit and len(out) >= limit:
                break
    return out


def reg_class(off):
    if off < 0x2000:
        return 'voice+%02x' % (off & 0x7f)
    if 0x3000 <= off < 0x3400:
        return 'dsp COEF/MADRS'
    if 0x3400 <= off < 0x3c00:
        return 'dsp MPRO'
    if off >= 0x4000:
        return 'dsp TEMP..EXTS'
    if 0x2000 <= off < 0x2048:
        return 'dsp EFSDL/EFPAN/EXTS'
    return 'common %04x' % off


def fmt(e):
    off, size, val, sample, n = e
    ch = (' ch%-2d +%02x' % (off >> 7, off & 0x7f)) if off < 0x2000 else ' ' * 9
    return 'line %-9d sample %-10d %04x%s %d %x' % (n, sample, off, ch, size, val)


def is_lifetime_start(e):
    off, size, val = e[0], e[1], e[2]
    if off >= 0x2000 or size != 4:
        return False
    r = off & 0x7f
    return r == 0x10 or (r == 0x00 and val == 0x8000)


class Mapper:
    """Channel mapping between stream A and stream B."""

    def __init__(self, enabled):
        self.enabled = enabled
        self.a2b = {c: c for c in range(64)}
        self.b2a = {c: c for c in range(64)}
        self.remaps = 0

    def match(self, a, b, commit=True):
        if a[1] != b[1] or a[2] != b[2]:
            return False
        if a[0] >= 0x2000 or b[0] >= 0x2000:
            return a[0] == b[0]
        if (a[0] & 0x7f) != (b[0] & 0x7f):
            return False
        ca, cb = a[0] >> 7, b[0] >> 7
        if not self.enabled:
            return ca == cb
        if self.a2b.get(ca) == cb:
            return True
        if is_lifetime_start(a) and is_lifetime_start(b):
            if commit:
                ob, oa = self.a2b.pop(ca, None), self.b2a.pop(cb, None)
                if ob is not None:
                    self.b2a.pop(ob, None)
                if oa is not None:
                    self.a2b.pop(oa, None)
                self.a2b[ca], self.b2a[cb] = cb, ca
                self.remaps += 1
            return True
        return False


def counts(stream):
    c = collections.Counter()
    for e in stream:
        c[(reg_class(e[0]), e[1])] += 1
    return c


def show_context(a, b, i, j, ctx):
    print('--- A (reference) around the divergence')
    for k in range(max(0, i - ctx), min(len(a), i + ctx + 1)):
        print(('>> ' if k == i else '   ') + fmt(a[k]))
    print('--- B around the divergence')
    for k in range(max(0, j - ctx), min(len(b), j + ctx + 1)):
        print(('>> ' if k == j else '   ') + fmt(b[k]))


def strict(a, b, mapper, ctx):
    n = min(len(a), len(b))
    for i in range(n):
        if not mapper.match(a[i], b[i]):
            print('FIRST DIVERGENCE at driver write #%d (of %d / %d)' % (i, len(a), len(b)))
            show_context(a, b, i, i, ctx)
            return i
    if len(a) != len(b):
        print('streams agree for %d writes; then one ends (A %d, B %d)' % (n, len(a), len(b)))
        return n
    print('IDENTICAL: %d driver writes' % n)
    return None


def windowed(a, b, mapper, window, ctx):
    used = [False] * len(b)
    j0 = 0          # first unused index in b
    high = -1       # highest b index matched so far
    shown_at = 0
    moved = 0
    moves = collections.Counter()
    for i, e in enumerate(a):
        while j0 < len(b) and used[j0]:
            j0 += 1
        j, seen, found = j0, 0, -1
        while j < len(b) and seen <= window:
            if not used[j]:
                if mapper.match(e, b[j]):
                    found = j
                    break
                seen += 1
            j += 1
        if found < 0:
            print('FIRST UNMATCHED reference write #%d (of %d; %d writes matched, %d of them out of order)' %
                  (i, len(a), i, moved))
            show_context(a, b, i, j0, ctx)
            return i, moved, moves
        used[found] = True
        if found < high:   # matched before a write that was already matched later: out of order
            moved += 1
            moves[reg_class(e[0])] += 1
        high = max(high, found)
    extra = [k for k, u in enumerate(used) if not u]
    print('ALL %d reference writes matched (%d out of order within the window); %d extra writes in B' %
          (len(a), moved, len(extra)))
    shown = 0
    for k in extra:
        if shown >= 3:
            break
        if shown == 0 or k > shown_at + ctx:
            print('--- extra in B:')
            for m in range(max(0, k - 3), min(len(b), k + 4)):
                print(('>> ' if not used[m] else '   ') + fmt(b[m]))
            shown += 1
            shown_at = k
    return None, moved, moves


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('a', help='reference trace (ARM7 driver)')
    ap.add_argument('b', nargs='?', help='trace to check (native driver); omitted with --pair')
    ap.add_argument('--pair', action='store_true', help='compare writers A and N of the single trace a')
    ap.add_argument('--who', default='A', help='writers to compare: A (driver, default), S (SH-4) or AS')
    ap.add_argument('--channels', action='store_true', help='allow different channel numbers per voice')
    ap.add_argument('--reorder', type=int, default=0, help='allow writes to move by up to N places')
    ap.add_argument('--context', type=int, default=12)
    ap.add_argument('--limit', type=int, default=0, help='compare only the first N writes')
    ap.add_argument('--no-counts', action='store_true')
    args = ap.parse_args()
    if args.pair:
        a = load(args.a, {'A'}, args.limit)
        b = load(args.a, {'N'}, args.limit)
    else:
        if not args.b:
            ap.error('two traces, or one with --pair')
        a = load(args.a, set(args.who), args.limit)
        b = load(args.b, set(args.who), args.limit)
    if not args.no_counts:
        ca, cb = counts(a), counts(b)
        keys = sorted(set(ca) | set(cb))
        diff = [k for k in keys if ca[k] != cb[k]]
        print('register class            size  %10s %10s' % ('A', 'B'))
        for k in keys:
            print('%-25s %4d  %10d %10d%s' % (k[0], k[1], ca[k], cb[k], '' if ca[k] == cb[k] else '   *'))
        print('%d classes, %d with different counts' % (len(keys), len(diff)))
    mapper = Mapper(args.channels)
    if args.reorder:
        res = windowed(a, b, mapper, args.reorder, args.context)[0]
    else:
        res = strict(a, b, mapper, args.context)
    if args.channels:
        print('channel remaps: %d' % mapper.remaps)
    sys.exit(0 if res is None else 1)


if __name__ == '__main__':
    main()
