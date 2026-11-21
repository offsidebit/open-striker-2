// Minimal SH-4 interpreter - the CPU core the native port will run on.
//
// Scope: enough of the integer instruction set to execute the game's boot
// path and to serve as the execution substrate for the HLE layer
// (GD-ROM, PVR, AICA, Maple).  Floating point is stubbed to the register
// file so code runs past it without corrupting general registers.
#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>
#include <map>

namespace vs2 {

class Sh4 {
public:
    static constexpr std::uint32_t kRamBase = 0x0C000000;
    static constexpr std::uint32_t kRamSize = 0x00400000;   // 4 MB of the 16 MB

    Sh4();

    // Loads an image at `addr` (RAM-relative aliases handled by the bus).
    void load(std::uint32_t addr, const std::uint8_t* data, std::size_t size);
    void clearRam();   // zero all RAM (used between entry-point probes)
    std::uint8_t* ramAt(std::uint32_t addr);
    std::uint32_t ramSize() const { return kRamSize; }

    void reset(std::uint32_t pc);
    // Executes up to `maxSteps` instructions. Returns steps executed.
    std::uint64_t run(std::uint64_t maxSteps);

    // Optional hook: called for every instruction executed (0 = no trace).
    std::function<void(Sh4&, std::uint32_t pc, std::uint16_t op)> onStep;

    // --- register state (public: the HLE layer pokes at it) ------------------
    std::uint32_t r[16] = {0};
    std::uint32_t pc = 0, pr = 0, sr = 0x40000000, gbr = 0, vbr = 0;
    std::uint32_t mach = 0, macl = 0, fpul = 0, fpscr = 0;
    std::uint32_t ssr = 0, spc = 0, sgr = 0, dbr = 0;
    std::uint32_t rBank[8] = {0};   // R0_BANK..R7_BANK
    bool t = false;
    bool inDelaySlot = false;      // next instruction executes after a branch
    std::uint32_t delayTarget = 0;

    std::uint64_t cycles = 0;
    std::uint64_t unknownOps = 0;
    std::string lastUnknown;
    // PCs of instructions the decoder did not implement (capped).
    std::vector<std::uint32_t> unknownPcs;
    // Set when execution leaves RAM (e.g. a BIOS call we do not emulate yet).
    std::uint32_t haltedAt = 0;
    std::uint64_t haltedStep = 0;
    std::uint16_t lastOp = 0;
    std::uint16_t lastBranchOp = 0;
    // Branch targets outside RAM (BIOS / hardware vectors), with hit counts.
    std::map<std::uint32_t, std::uint32_t> externalBranches;

private:
    std::uint8_t read8(std::uint32_t a);
    std::uint16_t read16(std::uint32_t a);
    std::uint32_t read32(std::uint32_t a);
    void write8(std::uint32_t a, std::uint8_t v);
    void write16(std::uint32_t a, std::uint16_t v);
    void write32(std::uint32_t a, std::uint32_t v);
    std::uint8_t* hostPtr(std::uint32_t a, std::size_t n);

    void branch(std::uint32_t target);
    void noteUnknown(std::uint32_t ia);
    void exec(std::uint16_t op);

    std::vector<std::uint8_t> ram_;
};

}  // namespace vs2
