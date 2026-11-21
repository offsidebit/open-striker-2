#include "vs2/sh4.h"

#include <algorithm>
#include <cstring>

namespace vs2 {

Sh4::Sh4() : ram_(kRamSize, 0) {}

std::uint8_t* Sh4::hostPtr(std::uint32_t a, std::size_t n) {
    // RAM is aliased at 0x0C000000 (P0), 0x8C000000 (P1) and 0xAC000000 (P2).
    const std::uint32_t phys = a & 0x1FFFFFFF;
    if (phys >= kRamBase && phys + n <= kRamBase + kRamSize)
        return ram_.data() + (phys - kRamBase);
    return nullptr;
}

std::uint8_t Sh4::read8(std::uint32_t a) {
    if (auto* p = hostPtr(a, 1)) return *p;
    return 0;                                   // MMIO / unmapped reads as 0
}
std::uint16_t Sh4::read16(std::uint32_t a) {
    if (auto* p = hostPtr(a, 2)) { std::uint16_t v; std::memcpy(&v, p, 2); return v; }
    return 0;
}
std::uint32_t Sh4::read32(std::uint32_t a) {
    if (auto* p = hostPtr(a, 4)) { std::uint32_t v; std::memcpy(&v, p, 4); return v; }
    return 0;
}
void Sh4::write8(std::uint32_t a, std::uint8_t v) {
    if (auto* p = hostPtr(a, 1)) *p = v;
}
void Sh4::write16(std::uint32_t a, std::uint16_t v) {
    if (auto* p = hostPtr(a, 2)) std::memcpy(p, &v, 2);
}
void Sh4::write32(std::uint32_t a, std::uint32_t v) {
    if (auto* p = hostPtr(a, 4)) std::memcpy(p, &v, 4);
}

void Sh4::clearRam() { std::fill(ram_.begin(), ram_.end(), 0); }

void Sh4::load(std::uint32_t addr, const std::uint8_t* data, std::size_t size) {
    std::memcpy(ram_.data() + (addr - kRamBase), data, size);
}
std::uint8_t* Sh4::ramAt(std::uint32_t addr) {
    return (addr >= kRamBase && addr - kRamBase < kRamSize) ? ram_.data() + (addr - kRamBase)
                                                            : nullptr;
}

void Sh4::reset(std::uint32_t entry) {
    std::memset(r, 0, sizeof(r));
    std::memset(rBank, 0, sizeof(rBank));
    pc = entry; pr = 0; sr = 0x40000000; gbr = vbr = ssr = spc = sgr = dbr = 0;
    // The BIOS sets SP before entering the boot program; without it every push
    // to 0xFFFFFFFC is dropped and the first "pop" returns zero.
    r[15] = 0x0C00F000;
    mach = macl = fpul = fpscr = 0;
    t = false; inDelaySlot = false; delayTarget = 0;
    cycles = 0; unknownOps = 0; unknownPcs.clear();
}

void Sh4::noteUnknown(std::uint32_t ia) {
    ++unknownOps;
    if (unknownPcs.size() < 4096) unknownPcs.push_back(ia);
}

void Sh4::branch(std::uint32_t target) {
    lastBranchOp = lastOp;
    if (externalBranches.size() < 512 && !hostPtr(target, 2) && target != 0)
        ++externalBranches[target];
    delayTarget = target;
    inDelaySlot = true;
}

void Sh4::exec(std::uint16_t op) {
    const int n = (op >> 8) & 0xF;
    const int m = (op >> 4) & 0xF;
    const std::uint32_t imm8 = op & 0xFF;
    // run() already advanced pc; PC-relative operands are measured from the
    // instruction's own address.
    const std::uint32_t ia = pc - 2;
    const int32_t disp = static_cast<int8_t>(op & 0xFF);   // signed branch/load disp

    // Exact-match special instructions first, so the format-0 nibble cases
    // below cannot shadow them (nop/rts/sett/... share those nibbles).
    switch (op) {
    case 0x0008: t = false; return;                                   // clrt
    case 0x0018: t = true; return;                                    // sett
    case 0x0028: mach = macl = 0; return;                             // clrmac
    case 0x0009: return;                                              // nop
    case 0x000B: branch(pr); return;                                  // rts
    case 0x002B: pc = read32(r[15]); r[15] += 4; return;              // rte
    case 0x001B: return;                                              // sleep
    default: break;
    }

    switch (op >> 12) {
    case 0x0:
        switch (op & 0xF) {
        // 0x0nm2 is mov.b Rm,@(R0,Rn) except for m=0..4, which encode
        // stc SR/GBR/VBR/SSR/SPC,Rn (pattern 0000nnnnmmm m0010).
        case 0x2:
            switch (m) {
            case 0: r[n] = sr; return;
            case 1: r[n] = gbr; return;
            case 2: r[n] = vbr; return;
            case 3: r[n] = ssr; return;
            case 4: r[n] = spc; return;
            default: write8(r[n] + r[0], static_cast<std::uint8_t>(r[m])); return;
            }
        case 0x3: write8(r[n] + r[0], static_cast<std::uint8_t>(r[m])); return;
        case 0x4: r[n] -= 1; write8(r[n], static_cast<std::uint8_t>(r[m])); return;
        case 0x5: r[n] -= 2; write16(r[n], static_cast<std::uint16_t>(r[m])); return;
        case 0x6: r[n] -= 4; write32(r[n], r[m]); return;
        case 0x7: macl = std::uint32_t(std::uint64_t(r[n]) * r[m]); return;      // mul.l
        case 0x8: t = (r[n] & r[m]) == 0; return;                                // tst
        case 0x9: r[n] &= r[m]; return;                                          // and
        // 0x0nmA is xor Rm,Rn except m=0,1,2,5,6 (sts MACH/MACL/PR/FPUL/FPSCR).
        case 0xA:
            switch (m) {
            case 0: r[n] = mach; return;
            case 1: r[n] = macl; return;
            case 2: r[n] = pr; return;
            case 5: r[n] = fpul; return;
            case 6: r[n] = fpscr; return;
            default: r[n] ^= r[m]; return;
            }
        case 0xB: r[n] |= r[m]; return;                                          // or
        case 0xC: r[n] = read8(r[m] + r[0]); return;
        case 0xD: r[n] = read16(r[m] + r[0]); return;
        case 0xE: r[n] = read32(r[m] + r[0]); return;
        case 0xF: mach = std::uint32_t((int64_t(int32_t(r[n])) * int32_t(r[m])) >> 32);
                  macl = std::uint32_t(int32_t(r[n]) * int32_t(r[m])); return;
        default: noteUnknown(ia); return;
        }
    case 0x2:
        switch (op & 0xF) {
        case 0x0: write8(r[n], static_cast<std::uint8_t>(r[m])); return;
        case 0x1: write16(r[n], static_cast<std::uint16_t>(r[m])); return;
        case 0x2: write32(r[n], r[m]); return;
        case 0x4: r[n] -= 1; write8(r[n], static_cast<std::uint8_t>(r[m])); return;   // mov.b Rm,@-Rn
        case 0x5: r[n] -= 2; write16(r[n], static_cast<std::uint16_t>(r[m])); return; // mov.w Rm,@-Rn
        case 0x6: r[n] -= 4; write32(r[n], r[m]); return;                             // mov.l Rm,@-Rn
        case 0x8: t = (r[n] & r[m]) == 0; return;
        case 0x9: r[n] &= r[m]; return;
        case 0xA: r[n] ^= r[m]; return;
        case 0xB: r[n] |= r[m]; return;
        case 0xE: mach = std::uint32_t(std::uint64_t(r[n]) * r[m]); return;      // mulu.w
        case 0xF: mach = std::uint32_t((int64_t(int32_t(r[n])) * int32_t(r[m])) >> 32);
                  macl = std::uint32_t(int32_t(r[n]) * int32_t(r[m])); return;
        default: noteUnknown(ia); return;
        }
    case 0x3:
        switch (op & 0xF) {
        case 0x0: t = r[n] == r[m]; return;
        case 0x2: t = r[n] >= r[m]; return;
        case 0x3: t = int32_t(r[n]) >= int32_t(r[m]); return;
        case 0x6: t = r[n] > r[m]; return;
        case 0x7: t = int32_t(r[n]) > int32_t(r[m]); return;
        case 0x8: r[n] -= r[m]; return;
        case 0xA: { std::uint32_t d = r[m] + (t ? 1u : 0u); t = r[n] < d; r[n] -= d; return; }
        case 0xB: { int32_t a = int32_t(r[n]), b = int32_t(r[m]);
                    int64_t d = int64_t(b) + (t ? 1 : 0);
                    int32_t res = int32_t(int64_t(a) - d);
                    t = ((a ^ b) & (a ^ res)) < 0; r[n] = res; return; }
        case 0xC: r[n] += r[m]; return;
        case 0xD: mach = std::uint32_t((int64_t(int32_t(r[n])) * int32_t(r[m])) >> 32);
                  macl = std::uint32_t(int32_t(r[n]) * int32_t(r[m])); return;
        case 0xE: mach = std::uint32_t(std::uint64_t(r[n]) * r[m]); return;
        case 0xF: mach = std::uint32_t((int64_t(int32_t(r[n])) * int32_t(r[m])) >> 32);
                  macl = std::uint32_t(int32_t(r[n]) * int32_t(r[m])); return;
        default: noteUnknown(ia); return;
        }
    case 0x4: {
        const std::uint32_t low = op & 0xFF;
        const std::uint32_t mid = (op >> 4) & 0xF;
        switch (op & 0xF) {
        case 0x0: t = (r[n] >> 31) & 1; r[n] <<= 1; return;                       // shll
        case 0x1: t = r[n] & 1; r[n] >>= 1; return;                               // shlr
        case 0x4: t = (r[n] >> 31) & 1; r[n] = (r[n] << 1) | (r[n] >> 31); return; // rotl
        case 0x5: t = r[n] & 1; r[n] = (r[n] >> 1) | (r[n] << 31); return;         // rotr
        case 0x8: r[n] <<= (mid == 0 ? 2 : mid == 1 ? 8 : 16); return;             // shll2/8/16
        case 0x9: r[n] >>= (mid == 0 ? 2 : mid == 1 ? 8 : 16); return;             // shlr2/8/16
        default: break;
        }
        if (low == 0x0B) { pr = ia + 4; branch(r[n]); return; }     // jsr @Rn
        if (low == 0x2B) { branch(r[n]); return; }                  // jmp @Rn
        if (low == 0x0E) { sr = r[n]; return; }                     // ldc Rn,SR
        if (low == 0x1E) { gbr = r[n]; return; }                    // ldc Rn,GBR
        if (low == 0x2E) { vbr = r[n]; return; }                    // ldc Rn,VBR
        if (low == 0x3E) { ssr = r[n]; return; }                    // ldc Rn,SSR
        if (low == 0x4E) { spc = r[n]; return; }                    // ldc Rn,SPC
        if (low == 0x0A) { mach = r[n]; return; }                   // lds Rn,MACH
        if (low == 0x1A) { macl = r[n]; return; }                   // lds Rn,MACL
        if (low == 0x2A) { pr = r[n]; return; }                     // lds Rn,PR
        if (low == 0x5A) { fpul = r[n]; return; }                   // lds Rn,FPUL
        if (low == 0x6A) { fpscr = r[n]; return; }                  // lds Rn,FPSCR
        // Context save/restore.
        switch (low) {
        case 0x02: r[n] -= 4; write32(r[n], mach);  return;
        case 0x12: r[n] -= 4; write32(r[n], macl);  return;
        case 0x22: r[n] -= 4; write32(r[n], pr);    return;
        case 0x52: r[n] -= 4; write32(r[n], fpul);  return;
        case 0x62: r[n] -= 4; write32(r[n], fpscr); return;
        case 0x06: mach  = read32(r[n]); r[n] += 4; return;
        case 0x16: macl  = read32(r[n]); r[n] += 4; return;
        case 0x26: pr    = read32(r[n]); r[n] += 4; return;
        case 0x56: fpul  = read32(r[n]); r[n] += 4; return;
        case 0x66: fpscr = read32(r[n]); r[n] += 4; return;
        case 0x03: r[n] -= 4; write32(r[n], sr);  return;
        case 0x13: r[n] -= 4; write32(r[n], gbr); return;
        case 0x23: r[n] -= 4; write32(r[n], vbr); return;
        case 0x33: r[n] -= 4; write32(r[n], ssr); return;
        case 0x43: r[n] -= 4; write32(r[n], spc); return;
        case 0x07: sr  = read32(r[n]); r[n] += 4; return;
        case 0x17: gbr = read32(r[n]); r[n] += 4; return;
        case 0x27: vbr = read32(r[n]); r[n] += 4; return;
        case 0x37: ssr = read32(r[n]); r[n] += 4; return;
        case 0x47: spc = read32(r[n]); r[n] += 4; return;
        default: break;
        }
        noteUnknown(ia); return;
    }
    case 0x5: r[n] = read32(r[m] + n * 4); return;                  // mov.l @(disp,Rm),Rn
    case 0x6:
        switch (op & 0xF) {
        case 0x0: r[n] = read8(r[m]); return;
        case 0x1: r[n] = read16(r[m]); return;
        case 0x2: r[n] = read32(r[m]); return;
        case 0x3: r[n] = r[m]; return;
        case 0x4: r[n] = read8(r[m]); r[m] += 1; return;
        case 0x5: r[n] = read16(r[m]); r[m] += 2; return;
        case 0x6: r[n] = read32(r[m]); r[m] += 4; return;
        case 0x7: r[n] = ~r[m]; return;
        case 0x8: r[n] = (r[m] << 16) | (r[m] >> 16); return;          // swap.b
        case 0x9: r[n] = (r[m] << 8) | ((r[m] >> 8) & 0xFF); return;   // swap.w
        case 0xB: r[n] = std::uint32_t(-int32_t(r[m])); return;        // neg
        case 0xC: r[n] = r[m] & 0xFF; return;
        case 0xD: r[n] = r[m] & 0xFFFF; return;
        case 0xE: r[n] = std::uint32_t(int32_t(int8_t(r[m] & 0xFF))); return;
        case 0xF: r[n] = std::uint32_t(int32_t(int16_t(r[m] & 0xFFFF))); return;
        default: noteUnknown(ia); return;
        }
    case 0x7: r[n] += imm8; return;                                            // add #imm,Rn
    case 0x8:
        switch ((op >> 8) & 0xF) {
        case 0x0: write8(r[n] + imm8, static_cast<std::uint8_t>(r[0])); return;
        case 0x1: write16(r[n] + imm8 * 2, static_cast<std::uint16_t>(r[0])); return;
        case 0x4: r[0] = read8(r[m] + imm8); return;
        case 0x5: r[0] = read16(r[m] + imm8 * 2); return;
        case 0x8: t = r[0] == imm8; return;
        case 0x9: if (t) pc += 2 + disp * 2; return;                 // bt
        case 0xB: if (!t) pc += 2 + disp * 2; return;                // bf
        case 0xD: if (t) branch(ia + 4 + disp * 2); return;          // bt/s
        case 0xF: if (!t) branch(ia + 4 + disp * 2); return;         // bf/s
        default: noteUnknown(ia); return;
        }
    case 0x9: r[n] = read16((ia & ~1u) + 4 + imm8 * 2); return;     // mov.w @(disp,PC),Rn
    case 0xA: branch(ia + 4 + disp * 2); return;                    // bra
    case 0xB: pr = ia + 4; branch(ia + 4 + disp * 2); return;       // bsr
    case 0xC:
        switch ((op >> 8) & 0xF) {
        case 0x0: write8(gbr + imm8, static_cast<std::uint8_t>(r[0])); return;
        case 0x1: write16(gbr + imm8 * 2, static_cast<std::uint16_t>(r[0])); return;
        case 0x2: write32(gbr + imm8 * 4, r[0]); return;
        case 0x3: return;                                            // trapa (ignored)
        case 0x4: r[0] = read8(gbr + imm8); return;
        case 0x5: r[0] = read16(gbr + imm8 * 2); return;
        case 0x6: r[0] = read32(gbr + imm8 * 4); return;
        case 0x7: r[0] = (ia & ~3u) + 4 + imm8 * 4; return;          // mova
        case 0x8: t = (r[0] & imm8) == 0; return;
        case 0x9: r[0] &= imm8; return;
        case 0xA: r[0] ^= imm8; return;
        case 0xB: r[0] |= imm8; return;
        default: noteUnknown(ia); return;
        }
    case 0xD: r[n] = read32((ia & ~3u) + 4 + imm8 * 4); return;     // mov.l @(disp,PC),Rn
    case 0xE: r[n] = imm8; return;                                  // mov #imm,Rn
    case 0xF:
        // FPU: bank switches are no-ops for now; arithmetic does not touch the
        // integer register file, so the trace stays valid.
        return;
    }
}

std::uint64_t Sh4::run(std::uint64_t maxSteps) {
    std::uint64_t steps = 0;
    while (steps < maxSteps) {
        if (!hostPtr(pc, 2)) {           // left RAM: BIOS call / wild jump
            haltedAt = pc; haltedStep = steps; break;
        }
        const std::uint32_t thisPc = pc;
        const std::uint16_t op = read16(pc);
        lastOp = op;
        if (onStep) onStep(*this, thisPc, op);
        if (inDelaySlot) {
            inDelaySlot = false;
            pc += 2;
            const std::uint32_t tgt = delayTarget;
            exec(op);
            if (!inDelaySlot) pc = tgt;
            ++steps; ++cycles;
            continue;
        }
        pc += 2;
        exec(op);
        ++steps; ++cycles;
    }
    return steps;
}

}  // namespace vs2
