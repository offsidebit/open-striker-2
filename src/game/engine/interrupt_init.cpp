// Start-up initialisation of the interrupt controller registers and of the handler vector tables.
#include <cstdint>
#include "abi.h"
#include "guest.h"

namespace vs2::game::engine {
namespace {

// Interrupt controller registers cleared at start-up (ICR, IPRA, IPRB, IPRC).
constexpr uint32_t kIcr = 0xFFD00000;
constexpr uint32_t kIpra = 0xFFD00004;
constexpr uint32_t kIprb = 0xFFD00008;
constexpr uint32_t kIprc = 0xFFD0000C;
constexpr uint32_t kRegisterPairs = 0x0C12AF10;  // {address, value} words, ended by address 0

// Handler tables: {handler, 0} pairs in two interleaved tables (A at 0x0C23A88C, B 8 bytes after it),
// 16 bytes apart, plus a zero word at 0x0C23A908.
constexpr uint32_t kTableEnd = 0x0C23A908;
constexpr uint32_t kTableA = 0x0C23A88C;
constexpr uint32_t kTableB = kTableEnd - 116;
constexpr uint32_t kTableStride = 16;
struct HandlerEntry {
    uint32_t address;
    uint32_t handler;
};
constexpr HandlerEntry kHandlerEntries[] = {
    {kTableA + 0 * kTableStride, 0x0C04A072}, {kTableB + 0 * kTableStride, 0x0C04A076},
    {kTableA + 1 * kTableStride, 0x0C04A07A}, {kTableB + 1 * kTableStride, 0x0C04A0A0},
    {kTableA + 2 * kTableStride, 0x0C04A0A4}, {kTableB + 2 * kTableStride, 0x0C04A0A8},
    {kTableA + 3 * kTableStride, 0x0C04A0AC}, {kTableB + 3 * kTableStride, 0x0C04A0B0},
    {kTableA + 4 * kTableStride, 0x0C04A0B4}, {kTableB + 4 * kTableStride, 0x0C04A0F2},
};

}  // namespace

// Clears the interrupt controller's mode and priority registers, then writes
// the {address, value} pairs of a table until a zero address.
void interrupt_registers_init() {
    bus::store<uint16_t>(kIcr, 0);
    bus::store<uint16_t>(kIpra, 0);
    bus::store<uint16_t>(kIprb, 0);
    bus::store<uint16_t>(kIprc, 0);
    for (uint32_t pair = kRegisterPairs; bus::load<uint32_t>(pair) != 0; pair += 8) {
        const uint32_t value = bus::load<uint32_t>(pair + 4);
        bus::store<uint32_t>(bus::load<uint32_t>(pair), value);
    }
}

// Fills the handler tables with {handler, 0} pairs.
void vector_table_init() {
    bus::store<uint32_t>(kTableEnd, 0);
    for (const HandlerEntry& entry : kHandlerEntries) {
        bus::store<uint32_t>(entry.address, entry.handler);
        bus::store<uint32_t>(entry.address + 4, 0);
    }
}

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C0499F0, sys_interrupt_regs_init, game::engine::interrupt_registers_init)
VS2_GAME_FUNCTION(0x0C049B20, engine_vector_table_init, game::engine::vector_table_init)
