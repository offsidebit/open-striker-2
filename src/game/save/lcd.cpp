// Slot-indexed helpers of the save layer: slot records, the per-slot hook
// table, the "ready ports" mask and the VMU LCD blit.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "save/records.h"

namespace vs2::game::save {
namespace {

// The decoded info of a port (output of read_port_info): five halfwords' worth of fields.
class LcdPortInfo : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    uint32_t field_a() const { return load<uint16_t>(at(0)); }
    uint32_t field_b() const { return load<uint16_t>(at(2)); }
    uint32_t field_c() const { return load<uint16_t>(at(4)); }
    uint32_t byte_6() const { return load<uint8_t>(at(6)); }
    uint32_t byte_7() const { return load<uint8_t>(at(7)); }
};

constexpr uint32_t kTouchRequestEntry = 0x0C031102;   // maple_touch_request_entry(index)
constexpr uint32_t kReadPortInfo = 0x0C031522;        // pad_read_port_info_b(output, request entry)
constexpr uint32_t kPortIsReady = 0x0C03F238;         // io_port_is_ready(slot)
constexpr uint32_t kIsLcdDevice = 0x0C02406E;         // vmu_is_lcd_device(slot)
constexpr uint32_t kLcdBlitMode = 0x0C0240E4;
constexpr uint32_t kSlotCommand = 0x0C03128C;         // takes three extra arguments on the stack

constexpr uint32_t kSlotRecordBase = 0x0C34E548;      // 76-byte records
constexpr uint32_t kSlotRecordSize = 76;
constexpr uint32_t kHookTable = 0x0C1B2550;           // 128-byte slot records (see vmu.cpp)
constexpr uint32_t kHookOffset = 120;                 // word: function to call, 0 for none
constexpr int kPortSlotCount = 8;

// vmu_is_lcd_device: the device description it wants.
constexpr uint32_t kLcdFunctionWord = 14;
constexpr uint16_t kLcdFieldA = 1;
constexpr uint16_t kLcdFieldB = 192;
constexpr uint16_t kLcdFieldC = 1;

// vmu_lcd_blit.
constexpr uint32_t kLcdIndexTable = 0x0C129BFC;       // byte per slot
constexpr uint32_t kLcdRecords = 0x0C1AB6C8;          // 192-byte records
constexpr uint32_t kLcdRecordSize = 192;
constexpr uint32_t kLcdFlipH = 0x0C049A9A;
constexpr uint32_t kLcdFlipV = 0x0C049A68;
constexpr uint32_t kLcdFlipHV = 0x0C049AC6;
constexpr uint32_t kLcdPlain = 0x0C049AF2;
constexpr uint32_t kSlotCommandCode = 4;
constexpr uint32_t kSlotCommandSize = 48;
constexpr int kBlitNotLcd = -2;

// Slot lookup tables.
constexpr uint32_t kSlotKindTable = 0x0C129C14;       // byte per slot: index passed to maple_touch_request_entry
constexpr uint32_t kRequestFieldOffset = 18;
constexpr uint32_t kSlotCombineTable = 0x0C129BEC;    // 4 bytes per first index
constexpr uint32_t kRecordArgumentOffset = 36;

uint32_t sign_extend_16(uint32_t value) {
    return static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(value)));
}

}  // namespace

// Address of the 76-byte record of slot `index`.
uint32_t slot_record_76(uint32_t index) { return index * kSlotRecordSize + kSlotRecordBase; }

// Calls the hook of slot `index` (0x0C1B2550 table, offset 120) with the
// index when one is set; returns the hook's result (120 when there is none).
uint32_t invoke_slot_hook(uint32_t index, uint32_t b, uint32_t c, uint32_t d) {
    const uint32_t record = kHookTable + (index << 7);
    const uint32_t hook = load<uint32_t>(record + kHookOffset);
    if (hook == 0) return kHookOffset;
    return tail_call_game<uint32_t>(hook, index, b, c, d);
}

// Bit i set when port slot i (0-7) reports ready.
uint32_t ready_port_mask() {
    GuestFrame frame(24);  // saved r10..r14 and pr
    uint32_t mask = 0;
    for (int slot = 0; slot < kPortSlotCount; ++slot) {
        if (call_game<uint32_t>(kPortIsReady, static_cast<uint32_t>(slot)) != 0) mask |= 1u << slot;
    }
    return mask;
}

// 1 when the slot's device description matches the LCD unit: function word
// 14, and unpacked fields 1, 192, 1, 0, 0.
int is_lcd_device(uint32_t slot) {
    GuestFrame frame(20);  // saved r14 and pr, and 12 bytes of locals (the slot at +0, the info record at +4)
    store<uint32_t>(frame[0], slot);
    const uint32_t request = call_game<uint32_t>(kTouchRequestEntry, slot);
    const uint32_t info_address = frame[4];
    const int32_t status = call_game<int32_t>(kReadPortInfo, info_address, request);
    if (status < 0) return 0;
    if (load<uint32_t>(request) != kLcdFunctionWord) return 0;
    const LcdPortInfo info(info_address);
    if (info.field_a() != kLcdFieldA) return 0;
    if (info.field_b() != kLcdFieldB) return 0;
    if (info.field_c() != kLcdFieldC) return 0;
    if (info.byte_6() != 0) return 0;
    if (info.byte_7() != 0) return 0;
    return 1;
}

// Picks the LCD blit routine for the flip mode (1 horizontal, 2 vertical,
// 3 both, anything else none) and runs it with the same arguments.
uint32_t lcd_blit_mode(uint32_t a, uint32_t b, uint32_t mode, uint32_t d) {
    uint32_t routine;
    switch (mode) {
        case 1: routine = kLcdFlipH; break;
        case 2: routine = kLcdFlipV; break;
        case 3: routine = kLcdFlipHV; break;
        default: routine = kLcdPlain; break;
    }
    return tail_call_game<uint32_t>(routine, a, b, mode, d);
}

// Blits to the LCD of `slot`: -2 when the slot is not an LCD unit; otherwise
// runs the blit with the slot's record (index * 192 truncated to 16 bits
// signed, as the original does) and returns 0, or -1 when the follow-up
// slot command fails.
int lcd_blit(uint32_t slot, uint32_t first, uint32_t second) {
    GuestFrame frame(20);  // saved r13, r14 and pr, and two local words: first (+0), second (+4)
    store<uint32_t>(frame[0], first);
    store<uint32_t>(frame[4], second);
    if (call_game<uint32_t>(kIsLcdDevice, slot) == 0) return kBlitNotLcd;
    const uint32_t index = load<uint8_t>(kLcdIndexTable + slot);
    const uint32_t record = sign_extend_16(static_cast<uint32_t>(multiply_s16(index, kLcdRecordSize))) + kLcdRecords;
    call_game<uint32_t>(kLcdBlitMode, record, first, second, 0u);
    const PushedWords pushed{kSlotCommandSize, record, 0u};
    const int32_t result = call_game<int32_t>(kSlotCommand, slot, kSlotCommandCode, 0u, 0u);
    return result >= 0 ? 0 : -1;
}

// Combines two request entries' bytes through a lookup table: the byte of
// the first request entry (picked by slot kind, offset +18, one past it for
// slots 2/8/14/20) selects a row, the second request entry's byte the column.
uint32_t slot_combined_byte(uint32_t slot) {
    const uint32_t kind = load<uint8_t>(kSlotKindTable + slot);
    GuestFrame frame(12);  // saved r14, pr and a local word: the first request entry
    const uint32_t first = call_game<uint32_t>(kTouchRequestEntry, kind);
    store<uint32_t>(frame[0], first);
    const uint32_t second = call_game<uint32_t>(kTouchRequestEntry, slot);
    const bool is_special = slot == 2 || slot == 8 || slot == 14 || slot == 20;
    const uint32_t column = load<uint8_t>(second + kRequestFieldOffset);
    const uint32_t row = load<uint8_t>(first + kRequestFieldOffset + (is_special ? 1 : 0));
    return load<uint8_t>(kSlotCombineTable + row * 4 + column);
}

// Calls the first handler of the mode block (offset 12) with the word at +36
// of the 328-byte slot record and `value * 2`; other registers pass through.
uint32_t call_mode_handler(uint32_t index, uint32_t value, uint32_t c, uint32_t d) {
    const uint32_t record = sign_extend_16(static_cast<uint32_t>(multiply_s16(index, kDriveRecordBytes))) +
                            kDriveRecords;
    const uint32_t handler = load<uint32_t>(load<uint32_t>(kModeBlockPointer) + kReadHandlerOffset);
    return tail_call_game<uint32_t>(handler, load<uint32_t>(record + kRecordArgumentOffset), value << 1, c, d);
}

}  // namespace vs2::game::save

VS2_GAME_FUNCTION(0x0C121F86, vmu_get_slot_record, game::save::slot_record_76)
VS2_GAME_FUNCTION(0x0C032B7E, vmu_invoke_slot_hook, game::save::invoke_slot_hook)
VS2_GAME_FUNCTION(0x0C0331E8, io_ports_ready_mask, game::save::ready_port_mask)
VS2_GAME_FUNCTION(0x0C02406E, vmu_is_lcd_device, game::save::is_lcd_device)
VS2_GAME_FUNCTION(0x0C0240E4, vmu_lcd_blit_mode, game::save::lcd_blit_mode)
VS2_GAME_FUNCTION(0x0C023FBC, vmu_lcd_blit, game::save::lcd_blit)
VS2_GAME_FUNCTION(0x0C023F50, io_slot_combined_byte, game::save::slot_combined_byte)
VS2_GAME_FUNCTION(0x0C03627C, vmu_call_mode_handler, game::save::call_mode_handler)
