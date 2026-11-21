// Entry-point scan: run the interpreter from every plausible function entry and
// report which ones reach known landmarks in the game (the asset loader, the
// big init, the title screen code). Used to locate the real program entry.
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "vs2/sh4.h"

namespace {

struct Landmark { std::uint32_t addr; const char* name; };

constexpr Landmark kLandmarks[] = {
    {0x0C10D56C, "sceneInit"},     // registers the 705-entry asset table
    {0x0C122F6C, "assetLoad"},     // GD-ROM asset loader
    {0x0C0CDA30, "titleScreen"},   // references "VIRTUA STRIKER2"
    {0x0C122F40, "setAssetTable"},
};

}  // namespace

int cmdScan(const char* path, std::uint64_t maxSteps) {
    std::ifstream f(path, std::ios::binary);
    if (!f) { std::printf("cannot open %s\n", path); return 2; }
    std::vector<std::uint8_t> image((std::istreambuf_iterator<char>(f)),
                                    std::istreambuf_iterator<char>());

    // Candidate entries: every 0x4F22 (sts.l PR,@-r15) prologue plus the real
    // entry point.
    std::vector<std::uint32_t> entries{0x0C010000};
    for (std::size_t i = 0; i + 1 < image.size(); i += 2) {
        if (image[i] == 0x22 && image[i + 1] == 0x4F) {
            const std::uint32_t a = 0x0C010000 + static_cast<std::uint32_t>(i);
            if (a >= 0x0C010000 && a < 0x0C010000 + 0x210000) entries.push_back(a);
        }
    }
    std::printf("scanning %zu candidate entries, %llu steps each\n", entries.size(),
                (unsigned long long)maxSteps);

    vs2::Sh4 cpu;
    int hits = 0, longRunners = 0;
    for (std::uint32_t entry : entries) {
        cpu.clearRam();
        cpu.load(0x0C010000, image.data(), image.size());
        cpu.reset(entry);
        cpu.pr = 0xDEADBEEF;           // sentinel: a "return" is detectable
        const std::uint64_t limit = maxSteps;
        std::uint32_t hitAt = 0;
        const char* hitName = nullptr;
        cpu.onStep = [&](vs2::Sh4&, std::uint32_t pc, std::uint16_t) {
            if (pc == 0xDEADBEEF) return;
            for (const auto& l : kLandmarks) {
                if (pc == l.addr) { hitAt = pc; hitName = l.name; return; }
            }
        };
        // run in slices so we can stop as soon as a landmark is reached
        std::uint64_t done = 0;
        while (done < limit && !hitName) {
            const std::uint64_t n = cpu.run(limit - done < 4096 ? limit - done : 4096);
            done += n;
            if (n == 0 || cpu.haltedStep) break;
        }
        if (hitName) {
            ++hits;
            std::printf("  LANDMARK %#010x -> %s at step %llu\n", entry, hitName,
                        (unsigned long long)done);
        }
        // A program entry (main loop) keeps running instead of returning.
        if (!cpu.haltedStep && done >= limit && cpu.unknownOps == 0) {
            ++longRunners;
            std::printf("  LONGRUN  %#010x ran %llu steps, 0 unknown, pc=%#010x\n", entry,
                        (unsigned long long)done, cpu.pc);
        }
    }
    std::printf("%d/%zu entries reached a landmark, %d ran to the step limit\n",
                hits, entries.size(), longRunners);
    return 0;
}
