// Native replacement for the Dreamcast hardware the game talks to.
#pragma once
#include <cstdint>
#include <cstdio>
#include <string>
#include "sh4ctx.h"

namespace vs2 {

constexpr uint32_t kVramSize = 8u << 20;
constexpr uint32_t kAramSize = 2u << 20;
constexpr uint64_t kCpuHz = 200000000ull;
constexpr uint64_t kCyclesPerFrame = kCpuHz / 60;

extern uint8_t g_vram[kVramSize + kMemoryMargin];     // 64-bit-path layout (what the PVR reads textures from)
extern uint8_t g_aram[kAramSize + kMemoryMargin];

// logging ----------------------------------------------------------------
extern int g_logLevel;      // 0 quiet, 1 info, 2 mmio, 3 trace
#define LOGI(...)                              \
    do {                                       \
        if (vs2::g_logLevel >= 1) {            \
            std::fprintf(stderr, __VA_ARGS__); \
            std::fputc('\n', stderr);          \
        }                                      \
    } while (0)
#define LOGM(...)                              \
    do {                                       \
        if (vs2::g_logLevel >= 2) {            \
            std::fprintf(stderr, __VA_ARGS__); \
            std::fputc('\n', stderr);          \
        }                                      \
    } while (0)

// unhandled-register census (printed at exit) ------------------------------
void note_unhandled(const char* kind, uint32_t addr, uint32_t val, int size, bool write);
void print_unhandled();

// interrupts ---------------------------------------------------------------
void holly_raise_nrm(int bit);
void holly_raise_ext(int bit);
void holly_clear_ext(int bit);
int irq_pending_level(uint32_t* intevt);   // highest-priority request, 0 = none
void sh4_raise_exception(Sh4Ctx* c, uint32_t vector_offset, uint32_t intevt, uint32_t resumePc);

// memory map bookkeeping (mem.cpp) ------------------------------------------------
extern uint64_t g_hwAccesses;        // accesses that left main RAM
extern uint64_t g_hwOpaqueAccesses;  // ... whose effect the rewrite checker cannot replay
extern uint32_t g_vramPageGen[];     // per-4 KB generation counters of texture memory
extern uint64_t g_texEpoch;          // bumped on any texture-memory or palette write

// timing ---------------------------------------------------------------------
void hw_advance(uint64_t cycles);  // run timers / scanline events up to cpu.cycles
void tmu_update();
bool tmu_interrupts();    // a running timer may raise one
void hw_idle(bool interruptsOnly = false);   // skip ahead to the next scanline / scheduled event

// subsystems -------------------------------------------------------------------
uint32_t holly_read(uint32_t a, int size);
void holly_write(uint32_t a, uint32_t v, int size);
uint32_t pvr_read(uint32_t a);
void pvr_write(uint32_t a, uint32_t v);
void ta_write_block(const uint8_t* p32);          // 32-byte TA FIFO block
void ta_texture_write(uint32_t addr, const uint8_t* p, uint32_t len);
uint32_t aica_read(uint32_t a, int size);
double aica_rtc_base();   // Unix seconds of the RTC at cycle 0 (see aica.cpp)
void aica_advance();
bool aica_interrupts();   // the sound hardware may raise one on the SH-4
void aica_aram_written(uint32_t address);  // before the game writes sound RAM
void aica_aram_access(uint32_t address);   // before a sound RAM access: mixes the samples that wait if it is in the effects memory
void aica_write(uint32_t a, uint32_t v, int size);
void schedule_device_answers();   // raises the "device answers arrived" interrupt shortly
uint32_t vram32_to_64(uint32_t off32);

// BIOS / disc --------------------------------------------------------------
bool disc_open(const std::string& path);
bool disc_read(uint32_t lba, uint32_t count, uint8_t* dst);
// Whole sectors into the game's memory, whose users are told that it changed.
void disc_read_to_memory(uint32_t sector, uint32_t count, uint32_t address);
void bios_install(Sh4Ctx* c);
bool bios_is_hle(uint32_t pc);
void bios_call(Sh4Ctx* c, uint32_t pc);

// frame hooks and diagnostics (frontend) -----------------------------------
void pvr_start_render();
void frontend_shutdown();
extern bool g_cardFinished;      // the boot-time memory-card phase is over
extern FILE* g_callLog;          // VS2_CALLLOG / VS2_CALLCOUNT
extern uint64_t g_texUploads;    // VS2_FRAMETIMES counters
extern uint64_t g_bench_gdReads;
extern uint64_t g_renderUs;
// The controllers on ports A and B, as the game's next poll reads them (holly.cpp). A is always plugged in.
struct PadState {
    bool connected = false;
    uint32_t buttons = 0xFFFF;             // active-low Dreamcast button mask
    uint8_t trigger[2] = {0, 0};           // right, left
    uint8_t axis[2] = {0x80, 0x80};        // x, y; 0x80 is the centre
    bool operator==(const PadState& o) const {
        return connected == o.connected && buttons == o.buttons && trigger[0] == o.trigger[0] && trigger[1] == o.trigger[1] &&
               axis[0] == o.axis[0] && axis[1] == o.axis[1];
    }
};
extern PadState g_pads[2];
extern uint64_t g_frames;
extern bool g_widescreen;
extern float g_wideVisW;
extern bool g_quit;

}  // namespace vs2
