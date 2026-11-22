// FPU-mode audit (build with -DVS2_FPSCR_AUDIT, see docs/07-optimization.md): records the FPSCR mode (PR/SZ) every
// recompiled function is entered with and whether it returns in a different one, to validate the recompiler's static
// FPU-mode assumptions. The report goes to VS2_FPSCR_AUDIT_OUT, or to stderr.
#ifdef VS2_FPSCR_AUDIT
#include <cstdio>
#include <cstdlib>
#include <map>

#include "rc_runtime.h"

namespace vs2 {

static std::map<uint32_t, std::pair<uint32_t, uint32_t>>*
    g_fpAudit;   // pc -> (entry modes seen, modes where exit != entry)
static void fpscr_audit_dump() {
    const char* out = std::getenv("VS2_FPSCR_AUDIT_OUT");
    FILE* f = out ? std::fopen(out, "w") : stderr;
    for (auto& [pc, m] : *g_fpAudit) std::fprintf(f, "%08x entry %x changed %x\n", pc, m.first, m.second);
    if (out) std::fclose(f);
}

void rc_fpscr_note(uint32_t pc, uint32_t entryMode, uint32_t exitMode) {
    if (!g_fpAudit) {
        g_fpAudit = new std::map<uint32_t, std::pair<uint32_t, uint32_t>>;
        std::atexit(fpscr_audit_dump);
    }
    const uint32_t bit = 1u << ((entryMode >> 19) & 3);   // bit0: PR=0,SZ=0  bit1: PR=1  bit2: SZ=1  bit3: both
    auto& m = (*g_fpAudit)[pc];
    m.first |= bit;
    if (exitMode != entryMode) m.second |= bit;
}

}  // namespace vs2
#endif  // VS2_FPSCR_AUDIT
