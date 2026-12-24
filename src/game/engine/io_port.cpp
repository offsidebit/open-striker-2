// Port D data register read and the write-block hook of the I/O port code.
#include <cstdint>
#include "abi.h"
#include "guest.h"

namespace vs2::game::engine {
namespace {

constexpr uint32_t kPortDRegister = 0xFF800030;  // PDTRA
constexpr uint32_t kPortDMask = 0x0300;
constexpr uint32_t kWriteBlockHook = 0x0C18AB50;  // word: optional callback io_port_write_blocks calls when nonzero

}  // namespace

// Port D data register masked with 0x0300.
uint32_t read_port_d_masked() { return bus::load<uint16_t>(kPortDRegister) & kPortDMask; }

// Removes the optional callback of io_port_write_blocks.
void clear_write_hook() { bus::store<uint32_t>(kWriteBlockHook, 0); }

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C03ED0E, engine_read_port_d_masked, game::engine::read_port_d_masked)
VS2_GAME_FUNCTION(0x0C03ED20, io_clear_write_hook, game::engine::clear_write_hook)
