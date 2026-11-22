// ARM7 core state for the recompiled AICA sound driver.
#pragma once
#include <cstdint>

namespace vs2 {

struct Arm {
    uint32_t r[16];
    uint32_t n, z, c, v;        // flags kept unpacked
    uint32_t ctl;               // CPSR low byte: I(7) F(6) T(5) mode(4:0)
    uint32_t spsr;              // SPSR of the current mode
    // banked registers
    uint32_t usr8_14[7], fiq8_14[7];
    uint32_t irq13_14[2], svc13_14[2], abt13_14[2], und13_14[2];
    uint32_t spsr_fiq, spsr_irq, spsr_svc, spsr_abt, spsr_und;
    int64_t budget;             // instructions left in the current slice
    uint32_t pc;
};

typedef uint32_t (*ArmBlock)(Arm*);
extern ArmBlock const g_armBlocks[];
extern const unsigned g_armBlockCount;
extern const uint32_t g_armImageSize;
extern const uint8_t g_armImage[];

enum { M_USR = 0x10, M_FIQ = 0x11, M_IRQ = 0x12, M_SVC = 0x13, M_ABT = 0x17, M_UND = 0x1B, M_SYS = 0x1F };

uint32_t arm_get_cpsr(const Arm* a);
void arm_set_cpsr(Arm* a, uint32_t v);
void arm_msr_cpsr(Arm* a, uint32_t v, uint32_t mask);
uint32_t arm_get_user_reg(Arm* a, int r);
void arm_set_user_reg(Arm* a, int r, uint32_t v);
uint32_t arm_undefined(Arm* a, uint32_t addr);
uint32_t arm_swi(Arm* a, uint32_t addr);

// memory (aica.cpp): 2 MB sound RAM at 0, AICA registers at 0x800000
uint32_t arm_rd32(uint32_t a);
uint32_t arm_rd16(uint32_t a);
uint32_t arm_rd8(uint32_t a);
void arm_wr32(uint32_t a, uint32_t v);
void arm_wr16(uint32_t a, uint16_t v);
void arm_wr8(uint32_t a, uint8_t v);
inline uint32_t arm_rd32r(uint32_t a) {   // unaligned LDR rotates the word
    uint32_t v = arm_rd32(a & ~3u), s = (a & 3) * 8;
    return s ? (v >> s) | (v << (32 - s)) : v;
}

// barrel shifter, immediate amount (amt 0 encodes LSR/ASR #32 and RRX)
inline uint32_t arm_shi(Arm* a, uint32_t v, int type, int amt, uint32_t* co) {
    switch (type) {
        case 0: *co = (v >> (32 - amt)) & 1; return v << amt;                     // LSL (amt>0)
        case 1:
            if (!amt) {
                *co = v >> 31;
                return 0;
            }
            *co = (v >> (amt - 1)) & 1;
            return v >> amt;
        case 2:
            if (!amt) {
                *co = v >> 31;
                return (uint32_t)((int32_t)v >> 31);
            }
            *co = (v >> (amt - 1)) & 1;
            return (uint32_t)((int32_t)v >> amt);
        default:
            if (!amt) {
                *co = v & 1;
                return (a->c << 31) | (v >> 1);
            }           // RRX
            *co = (v >> (amt - 1)) & 1;
            return (v >> amt) | (v << (32 - amt));
    }
}
// barrel shifter, register amount (0..255)
inline uint32_t arm_shr(Arm*, uint32_t v, int type, uint32_t amt, uint32_t* co) {
    if (amt == 0) return v;
    switch (type) {
        case 0:
            if (amt < 32) {
                *co = (v >> (32 - amt)) & 1;
                return v << amt;
            }
            *co = amt == 32 ? (v & 1) : 0;
            return 0;
        case 1:
            if (amt < 32) {
                *co = (v >> (amt - 1)) & 1;
                return v >> amt;
            }
            *co = amt == 32 ? (v >> 31) : 0;
            return 0;
        case 2:
            if (amt < 32) {
                *co = (v >> (amt - 1)) & 1;
                return (uint32_t)((int32_t)v >> amt);
            }
            *co = v >> 31;
            return (uint32_t)((int32_t)v >> 31);
        default: {
            uint32_t s = amt & 31;
            if (s == 0) {
                *co = v >> 31;
                return v;
            }
            *co = (v >> (s - 1)) & 1;
            return (v >> s) | (v << (32 - s));
        }
    }
}

}  // namespace vs2
