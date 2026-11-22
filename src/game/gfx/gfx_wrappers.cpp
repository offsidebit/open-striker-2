// Thin graphics and texture wrappers: register writes, guarded entry points and small forwarding routines.
#include "abi.h"
#include "gfx/records.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kPvrWriteReg = 0x0C058AC4;   // write a PVR register: (register offset, value)
constexpr uint32_t kSlotFlag = 0x0C032C38;      // flag word of a VMU slot

}  // namespace

// Forwards to the PVR register writer with the same arguments.
int32_t pvr_write_reg_thunk(uint32_t first, uint32_t second, uint32_t third, uint32_t fourth) {
    return tail_call_game<int32_t>(kPvrWriteReg, first, second, third, fourth);
}

// Writes `value` to PVR register 0xB8 (184); always returns 0.
int32_t pvr_set_reg_0xb8(uint32_t value) {
    constexpr uint32_t kRegister = 184;
    GuestFrame frame(8);  // pr and one local word holding the value
    store<uint32_t>(frame[0], value);
    call_game<int32_t>(kPvrWriteReg, kRegister, value);
    return 0;
}

// Forwards the word to the register-0xB8 writer.
void gfx_flush_ae38(uint32_t value) {
    constexpr uint32_t kSetRegister0xB8 = 0x0C04AE38;
    tail_call_game(kSetRegister0xB8, value);
}

// Hands a packed colour to the register-0xB0 writer, which takes it on the stack (its argument sits at the
// caller's stack pointer on entry).
void gfx_set_reg_0xb0_packed_colour(uint32_t packed) {
    constexpr uint32_t kSetRegister0xB0 = 0x0C04AD6E;
    constexpr uint32_t kFrameBytes = 12;   // saved r14 and pr, and one local word holding the colour
    GuestFrame frame(kFrameBytes);
    store<uint32_t>(frame[0], packed);
    const PushedWords pushed{packed};
    call_game(kSetRegister0xB0);
}

// Applies the default state table with a far-clip distance of 100000; the integer arguments pass through.
void gfx_apply_default_state(uint32_t first, uint32_t second, uint32_t third, uint32_t fourth) {
    constexpr uint32_t kApplyStateTable = 0x0C026C10;
    constexpr float kFarClip = 100000.0f;
    tail_call_game(kApplyStateTable, first, second, third, fourth, kFarClip);
}

// Stores the mode word and tells the texture module.
void gfx_set_palette_format(uint32_t mode) {
    constexpr uint32_t kNotifyMode = 0x0C0258B0;
    RenderState(RenderState::kAddress).set_palette_format(mode);   // the PVR palette RAM format
    tail_call_game(kNotifyMode, mode);
}

// Passes `second` on with the sign-extended low byte of `first` as the second argument.
void effect_send_stub(uint32_t first, uint32_t second) {
    constexpr uint32_t kSend = 0x0C116BE0;
    tail_call_game(kSend, second, static_cast<int32_t>(static_cast<int8_t>(first)));
}

// -1 when the VMU slot's flag is set; otherwise the two wrappers below tail-call their card routine.
// Reads the card's information block of `slot` into `argument` (0C0339FC: 32 bytes of volume data, the date, ...).
int32_t vmu_read_card_info_unless_busy(uint32_t slot, uint32_t argument) {
    constexpr uint32_t kTarget = 0x0C0339FC;
    {
        GuestFrame frame(12);  // pr and two local words: slot, argument
        store<uint32_t>(frame[0], slot);
        store<uint32_t>(frame[4], argument);
        if (call_game<uint32_t>(kSlotFlag, slot) != 0) return -1;
    }
    return tail_call_game<int32_t>(kTarget, slot, argument);
}

// Looks up the file named `argument` on the card of `slot` (0C03475A, through vmu_find_entry_by_name): 0 when it
// exists, a negative card error otherwise.
int32_t vmu_find_file_unless_busy(uint32_t slot, uint32_t argument) {
    constexpr uint32_t kTarget = 0x0C03475A;
    {
        GuestFrame frame(12);  // pr and two local words: slot, argument
        store<uint32_t>(frame[0], slot);
        store<uint32_t>(frame[4], argument);
        if (call_game<uint32_t>(kSlotFlag, slot) != 0) return -1;
    }
    return tail_call_game<int32_t>(kTarget, slot, argument);
}

// Uploads a texture block: the destination is moved past a 4-byte header and the length comes from the size
// table entry for the log2 code of `sizeCode`, plus 4.
void tex_upload_block(uint32_t destination, uint32_t source, uint32_t sizeCode) {
    constexpr uint32_t kHeaderBytes = 4;
    constexpr uint32_t kLog2Code = 0x0C04DD80, kSizeTable = 0x0C12B340, kDmaCopyBlock = 0x0C058B60;
    uint32_t code;
    {
        GuestFrame frame(16);  // pr and three local words: the size code, the source, the destination past the header
        store<uint32_t>(frame[0], sizeCode);
        store<uint32_t>(frame[8], source);
        store<uint32_t>(frame[4], destination + kHeaderBytes);
        code = call_game<uint32_t>(kLog2Code, sizeCode, sizeCode);
        store<uint32_t>(frame[0], code);
    }
    const uint32_t length = load<uint32_t>(kSizeTable + code * 4) + kHeaderBytes;
    tail_call_game(kDmaCopyBlock, destination + kHeaderBytes, source, length);
}

// Flushes the two frame-buffer sort queues.
void tex_flush_sort_queues() {
    constexpr uint32_t kSortQueue = 0x0C0557AE, kFlushPair = 0x0C0557EE;
    GuestFrame frame(4);  // pr
    call_game(kSortQueue);
    call_game(kFlushPair);
}

// Processes the block lists at 0C18AE1C and, if that reports nothing, the ones at 0C18AE30. Each list is a block of
// head pointers: (+8, +12, +0, +4) go to the processing routine. Returns the first non-zero result, else 0.
uint32_t tex_flush_sort_pair() {
    constexpr uint32_t kFirstLists = 0x0C18AE1C, kSecondLists = 0x0C18AE30, kProcessList = 0x0C0567EC;
    GuestFrame frame(8);  // saved r14 and pr
    auto process = [](uint32_t lists) {
        return call_game<uint32_t>(kProcessList, lists + 8, lists + 12, lists, lists + 4);
    };
    const uint32_t result = process(kFirstLists);
    return result != 0 ? result : process(kSecondLists);
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C0578EC, pvr_write_reg_thunk, game::gfx::pvr_write_reg_thunk)
VS2_GAME_FUNCTION(0x0C04AE38, pvr_set_reg_0xb8, game::gfx::pvr_set_reg_0xb8)
VS2_GAME_FUNCTION(0x0C028140, gfx_flush_ae38, game::gfx::gfx_flush_ae38)
VS2_GAME_FUNCTION(0x0C028100, gfx_set_reg_0xb0_packed_colour, game::gfx::gfx_set_reg_0xb0_packed_colour)
VS2_GAME_FUNCTION(0x0C025C90, gfx_apply_default_state, game::gfx::gfx_apply_default_state)
VS2_GAME_FUNCTION(0x0C114E72, gfx_set_mode, game::gfx::gfx_set_palette_format)
VS2_GAME_FUNCTION(0x0C0E056A, effect_send_stub, game::gfx::effect_send_stub)
VS2_GAME_FUNCTION(0x0C022B7C, vmu_read_card_info_unless_busy, game::gfx::vmu_read_card_info_unless_busy)
VS2_GAME_FUNCTION(0x0C022FA4, vmu_find_file_unless_busy, game::gfx::vmu_find_file_unless_busy)
VS2_GAME_FUNCTION(0x0C04E040, tex_upload_block, game::gfx::tex_upload_block)
VS2_GAME_FUNCTION(0x0C04DA94, tex_flush_sort_queues, game::gfx::tex_flush_sort_queues)
VS2_GAME_FUNCTION(0x0C0557EE, tex_flush_sort_pair, game::gfx::tex_flush_sort_pair)
