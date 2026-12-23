"""Reads a VS2_PROFILE sample file (src/platform/diagnostics.cpp) and names its samples."""
import bisect, collections, os, subprocess

Sample = collections.namedtuple("Sample", "pc thread module symbol offset caller")
# offset: address inside its module; caller: the program's function that called a library's leaf function, or ""


def symbols(path, dynamic=False):
    command = ["nm", "-C", "-S", "--defined-only"] + (["-D"] if dynamic else []) + [path]
    found = []
    for line in subprocess.run(command, capture_output=True, text=True).stdout.splitlines():
        p = line.split(" ", 3)
        if len(p) == 4 and p[2] in "tTwWi":
            found.append((int(p[0], 16), int(p[1], 16), p[3]))
    return sorted(found)


def name_at(table, starts, offset):
    i = bisect.bisect_right(starts, offset) - 1
    if i >= 0 and offset < table[i][0] + table[i][1]:
        return table[i][2]
    return "?"


def load(path, binary):
    base, main, maps, raw = 0, 0, [], []
    for line in open(path):
        p = line.split(None, 4)
        if p[0] == "base":
            base = int(p[1], 16)
        elif p[0] == "main":
            main = int(p[1])
        elif p[0] == "map":
            maps.append((int(p[1], 16), int(p[2], 16), int(p[3], 16), p[4].strip()))
        elif p[0] == "thread":
            continue   # CPU time of each thread, for prof_report.py
        else:
            raw.append((int(p[0], 16), int(p[1]), int(p[2], 16)))
    program = symbols(binary)
    anchor = next(a for a, _, name in program if name == "vs2::profiler_start()")
    starts, loaded = [s[0] for s in program], base - anchor
    libraries, samples = {}, []
    for pc, thread, top in raw:
        where = next((m for m in maps if m[0] <= pc < m[1]), None)
        file = where[3] if where else "-"
        if where and where[0] <= base < where[1]:
            samples.append(Sample(pc, thread, "vs2", name_at(program, starts, pc - loaded), pc - loaded, ""))
            continue
        if file not in libraries:
            table = symbols(file, True) if file.startswith("/") and os.path.exists(file) else []
            libraries[file] = (table, [s[0] for s in table], segment_delta(file))
        table, at, delta = libraries[file]
        offset = pc - where[0] + where[2] + delta if where else pc
        samples.append(Sample(pc, thread, os.path.basename(file), name_at(table, at, offset), offset,
                              name_at(program, starts, top - loaded).replace("?", "")))
    return samples, main


def segment_delta(file):
    """Virtual address minus file offset of the executable segment."""
    if not file.startswith("/"):
        return 0
    lines = subprocess.run(["readelf", "-lW", file], capture_output=True, text=True).stdout.splitlines()
    for line in lines:
        p = line.split()
        if p and p[0] == "LOAD" and "E" in "".join(p[6:-1]):
            return int(p[2], 16) - int(p[1], 16)
    return 0
