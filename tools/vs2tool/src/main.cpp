// vs2tool - first native building block for the Virtua Striker 2 port.
//
// Replaces the console's GD-ROM asset path with plain host file I/O and
// validates the extracted tree against the engine's own 705-entry asset table
// (recovered from 1ST_READ.BIN at 0x0C19F5F0).
#include <cstdint>
#include <cstdio>
#include <deque>
#include <tuple>
#include <fstream>
#include <cstring>
#include <string>
#include <vector>

#include "vs2/assets.h"
#include "hle/gdfs.h"
#include "vs2/pol.h"
#include "vs2/dtpk.h"
#include "vs2/sh4.h"
#include "vs2/tex.h"

namespace {

struct DtpkHeader {
    char magic[4];
    uint32_t count;
    uint32_t fileSize;
    uint32_t zero;
    uint16_t rate;     // 0x10
    uint16_t fmt;      // 0x12
    uint32_t unk14;    // 0x14
    uint32_t unk18;    // 0x18
};

bool parseDtpk(const std::vector<uint8_t>& d, DtpkHeader& h) {
    if (d.size() < 0x20) return false;
    std::memcpy(&h, d.data(), sizeof(h));
    return std::memcmp(h.magic, "DTPK", 4) == 0;
}

const char* kindOf(const std::string& n) {
    auto dot = n.rfind('.');
    return dot == std::string::npos ? "(none)" : n.c_str() + dot;
}

void usage() {
    std::puts(
        "vs2tool - Virtua Striker 2 (USA) native asset tool\n"
        "\n"
        "usage:\n"
        "  vs2tool list     <extract_dir>          list the 705 engine assets\n"
        "  vs2tool verify   <extract_dir>          check every asset is present\n"
        "  vs2tool info     <extract_dir> <name>   dump parsed asset header\n"
        "  vs2tool pol      <file.POL>             parse model geometry\n"
        "  vs2tool dtpk     <file.BIN> [outdir]    parse/extract sound bank\n"
        "  vs2tool run      <1ST_READ.BIN> [steps] execute on the SH-4 core\n"
        "  vs2tool tex      <file.TEX|.PVR> <out.ppm>  decode ARGB1555 twiddled texture\n");
}

}  // namespace

// Minimal RIFF/WAVE writer for extracted audio.
void writeWav(const std::string& path, const std::vector<int16_t>& pcm, int rate) {
    std::ofstream f(path, std::ios::binary);
    if (!f) return;
    const uint32_t dataBytes = static_cast<uint32_t>(pcm.size() * 2);
    auto u32 = [&](uint32_t v) { f.write(reinterpret_cast<const char*>(&v), 4); };
    auto u16 = [&](uint16_t v) { f.write(reinterpret_cast<const char*>(&v), 2); };
    f.write("RIFF", 4); u32(36 + dataBytes); f.write("WAVE", 4);
    f.write("fmt ", 4); u32(16); u16(1); u16(1); u32(rate); u32(rate * 2); u16(2); u16(16);
    f.write("data", 4); u32(dataBytes);
    f.write(reinterpret_cast<const char*>(pcm.data()), dataBytes);
}

int cmdScan(const char* path, std::uint64_t maxSteps);

int main(int argc, char** argv) {
    if (argc < 3) { usage(); return 1; }
    const std::string cmd = argv[1];
    vs2::AssetDb db(argv[2]);

    if (cmd == "list") {
        for (std::size_t i = 0; i < db.size(); ++i) {
            auto bytes = db.load(i);
            std::printf("%4zu  %-16s %-6s %9zu\n", i, db.name(i), kindOf(db.name(i)),
                        bytes ? bytes->size() : 0);
        }
        return 0;
    }
    if (cmd == "verify") {
        std::size_t missing = 0, total = 0, files = 0, headered = 0;
        for (std::size_t i = 0; i < db.size(); ++i) {
            auto bytes = db.load(i);
            if (!bytes) { std::printf("MISSING %zu %s\n", i, db.name(i)); ++missing; continue; }
            ++files; total += bytes->size();
            if (vs2::parsePolHeader(*bytes)) ++headered;
        }
        std::printf("assets=%zu present=%zu missing=%zu bytes=%zu pol_headers_ok=%zu\n",
                    db.size(), files, missing, total, headered);
        return missing ? 2 : 0;
    }
    if (cmd == "tex") {
        if (argc < 4) { std::printf("usage: vs2tool tex <file.TEX|.PVR> <out.ppm>\n"); return 1; }
        std::ifstream f(argv[2], std::ios::binary);
        if (!f) { std::printf("cannot open %s\n", argv[2]); return 2; }
        std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(f)),
                                        std::istreambuf_iterator<char>());
        auto tex = vs2::loadPvr(bytes);
        const char* kind = "PVR";
        if (!tex) { tex = vs2::loadTex(bytes); kind = "TEX"; }
        if (!tex) { std::printf("cannot decode (texture bank needs model-supplied sizes)\n"); return 2; }
        std::ofstream o(argv[3], std::ios::binary);
        o << "P6\n" << tex->width << " " << tex->height << "\n255\n";
        for (std::uint32_t px : tex->rgba) {
            const char rgb[3] = {char((px >> 16) & 0xFF), char((px >> 8) & 0xFF), char(px & 0xFF)};
            o.write(rgb, 3);
        }
        std::printf("%s: %s %dx%d -> %s\n", argv[2], kind, tex->width, tex->height, argv[3]);
        return 0;
    }
    if (cmd == "scan") {
        return cmdScan(argv[2], argc > 3 ? std::strtoull(argv[3], nullptr, 0) : 30000);
    }
    if (cmd == "run") {
        // Load 1ST_READ.BIN and execute it on the SH-4 core.
        std::ifstream f(argv[2], std::ios::binary);
        if (!f) { std::printf("cannot open %s\n", argv[2]); return 2; }
        std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(f)),
                                        std::istreambuf_iterator<char>());
        vs2::Sh4 cpu;
        cpu.load(0x0C010000, bytes.data(), bytes.size());
        std::uint32_t entry = 0x0C010000;
        for (int i = 1; i + 1 < argc; ++i)
            if (std::strcmp(argv[i], "--entry") == 0 && i + 1 < argc)
                entry = std::strtoul(argv[i + 1], nullptr, 0);
        cpu.reset(entry);
        if (const char* pr = std::getenv("VS2_INITIAL_PR")) cpu.pr = std::strtoul(pr, nullptr, 0);
        const std::uint64_t steps = argc > 3 ? std::strtoull(argv[3], nullptr, 0) : 50000000;

        // The entry stub relocates file[0x100..0x4000] to 0x0C004000.
        std::vector<std::uint8_t> src(bytes.begin() + 0x100, bytes.begin() + 0x4000);
        cpu.reset(entry);

        std::uint32_t lastPc = 0;
        std::uint64_t distinct = 0;
        std::uint64_t stage2At = 0, stage2Pc = 0;
        const bool trace = argc > 4;
        std::deque<std::tuple<std::uint32_t, std::uint16_t, std::uint32_t, std::uint32_t>> hist;
        cpu.onStep = [&](vs2::Sh4& c, std::uint32_t pc, std::uint16_t op) {
            if (pc != lastPc) { lastPc = pc; ++distinct; }
            { const std::uint32_t ph = pc & 0x1FFFFFFFu;
              if (!stage2At && ph >= 0x0C004000 && ph < 0x0C008000) { stage2At = c.cycles; stage2Pc = pc; } }
            if (trace && distinct <= 24)
                std::printf("  %08x: %04x  r0=%08x r1=%08x r2=%08x\n",
                            pc, op, c.r[0], c.r[1], c.r[2]);
            hist.emplace_back(pc, op, c.r[4], c.r[5]);
            if (hist.size() > 24) hist.pop_front();
        };
        cpu.run(steps);

        const std::uint8_t* dst = cpu.ramAt(0x0C004000);
        std::size_t matched = 0;
        if (dst) {
            for (std::size_t i = 0; i < src.size(); ++i)
                if (dst[i] == src[i]) ++matched;
        }
        std::printf("steps=%llu  pc=%#010x  r15=%#010x  unknownOps=%llu  distinctPC=%llu\n",
                    (unsigned long long)steps, cpu.pc, cpu.r[15],
                    (unsigned long long)cpu.unknownOps, (unsigned long long)distinct);
        std::printf("relocation 0x0C004000 <- 0x0C010100: %zu/%zu bytes match (%.1f%%)\n",
                    matched, src.size(), 100.0 * matched / src.size());
        std::printf("regs: r0=%08x r1=%08x r2=%08x r3=%08x r4=%08x\n",
                    cpu.r[0], cpu.r[1], cpu.r[2], cpu.r[3], cpu.r[4]);
        std::printf("last instructions before halt:\n");
        for (auto& [p_, o_, r4_, r5_] : hist)
            std::printf("  %08x: %04x   r4=%08x r5=%08x\n", p_, o_, r4_, r5_);
        if (!cpu.externalBranches.empty()) {
            std::printf("external (BIOS/HW) branch targets:\n");
            int shown = 0;
            for (auto& [addr, count] : cpu.externalBranches) {
                std::printf("   %#010x  x%u\n", addr, count);
                if (++shown >= 12) break;
            }
        }
        if (cpu.haltedStep) {
            const char* why = "left RAM";
            if (cpu.lastBranchOp == 0x000B)
                why = "rts with PR=0 - the entry path returned to its caller";
            else if (cpu.lastBranchOp == 0x402B)
                why = "jmp through a null pointer";
            std::printf("halted at %#010x after %llu instructions (%s)\n",
                        cpu.haltedAt, (unsigned long long)cpu.haltedStep, why);
        }
        if (!cpu.unknownPcs.empty()) {
            std::printf("first unknown opcodes:");
            for (std::size_t i = 0; i < cpu.unknownPcs.size() && i < 12; ++i)
                std::printf(" %08x", cpu.unknownPcs[i]);
            std::printf("\n");
        }
        if (stage2At)
            std::printf("entered stage-2 at %#010x after %llu instructions\n",
                        (unsigned)stage2Pc, (unsigned long long)stage2At);
        else
            std::printf("never entered stage-2 (needs more steps)\n");
        return 0;
    }
    if (cmd == "dtpk") {
        std::ifstream f(argv[2], std::ios::binary);
        if (!f) { std::printf("cannot open %s\n", argv[2]); return 2; }
        std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(f)),
                                        std::istreambuf_iterator<char>());
        auto bank = vs2::loadDtpk(bytes);
        if (!bank) { std::printf("not a DTPK file\n"); return 2; }
        std::printf("%s: %zu bytes (declared %u) samples=%zu\n", argv[2], bytes.size(),
                    bank->declaredSize, bank->samples.size());
        const char* outdir = argc > 3 ? argv[3] : nullptr;
        std::size_t totalFrames = 0;
        for (size_t i = 0; i < bank->samples.size(); ++i) {
            const auto& s = bank->samples[i];
            const char* kind = s.adpcm ? "ADPCM" : (s.eightBit ? "PCM8 " : "PCM16");
            std::printf("  [%2zu] @%#08x %s len=%6u loop=%u..%u\n", i, s.offset, kind,
                        s.length, s.loopStart, s.loopEnd);
            auto pcm = vs2::decodeSample(bytes, s);
            totalFrames += pcm.size();
            if (outdir) writeWav(std::string(outdir) + "/" + std::to_string(i) + ".wav", pcm, 44100);
        }
        std::printf("  total %zu frames (%.1f s @44.1kHz)\n", totalFrames, totalFrames / 44100.0);
        return 0;
    }
    if (cmd == "pol") {
        std::ifstream f(argv[2], std::ios::binary);
        if (!f) { std::printf("cannot open %s\n", argv[2]); return 2; }
        std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(f)),
                                        std::istreambuf_iterator<char>());
        auto m = vs2::loadPol(bytes);
        if (!m) { std::printf("not a .POL file\n"); return 2; }
        std::printf("%s: %zu bytes date=%#x sections=%zu size_ok=%d\n",
                    argv[2], bytes.size(), m->buildDate, m->sections.size(), m->sizeOk);
        std::printf("  strips=%zu verts=%zu coverage=%.1f%%\n",
                    m->strips.size(), m->verticesCovered, m->coverage(bytes.size()));
        return 0;
    }
    if (cmd == "info") {
        if (argc < 4) { usage(); return 1; }
        std::size_t id = db.find(argv[3]);
        if (id == static_cast<std::size_t>(-1)) { std::printf("no such asset\n"); return 2; }
        auto bytes = db.load(id);
        if (!bytes) { std::printf("file missing on disk\n"); return 2; }
        std::printf("asset %zu  %s  %zu bytes\n", id, db.name(id), bytes->size());
        if (auto pol = vs2::parsePolHeader(*bytes)) {
            std::printf("  POL  magic=%#x buildDate=%#x headerSize=%#x fileSize=%u\n"
                        "       unk08=%#x unk0c=%#x unk14=%#x unk1c=%#x\n",
                        pol->magic, pol->buildDate, pol->headerSize, pol->fileSize,
                        pol->unk08, pol->unk0c, pol->unk14, pol->unk1c);
            if (bytes->size() >= 0x40) {
                std::printf("       section offsets:");
                for (int i = 0; i < 4; ++i) {
                    uint32_t v; std::memcpy(&v, bytes->data() + 0x30 + i * 4, 4);
                    std::printf(" %u", v);
                }
                std::printf("\n");
            }
        }
        DtpkHeader d;
        if (parseDtpk(*bytes, d))
            std::printf("  DTPK count=%u fileSize=%u rate=%#x fmt=%#x unk14=%#x unk18=%#x\n",
                        d.count, d.fileSize, d.rate, d.fmt, d.unk14, d.unk18);
        return 0;
    }
    usage();
    return 1;
}
