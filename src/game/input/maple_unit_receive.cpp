// Katana Maple driver: processing the reply of one unit (a device or an expansion socket) after
// a frame was received, called by mpdrv_frame_recv_main for every connected unit.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::input {
namespace {

constexpr uint32_t kDriverContextPointer = 0x0C1C01C4;  // word: address of the driver context
// Driver context layout.
constexpr uint32_t kPortInfo = 4;          // 8 bytes per port
constexpr uint32_t kPortInfoStride = 8;
constexpr uint32_t kUnitStates = 40;       // 44 bytes per unit
constexpr int16_t kUnitStateStride = 44;
constexpr uint32_t kUnitReplies = 1100;    // 120 bytes per unit
constexpr int16_t kUnitReplyStride = 120;
constexpr uint32_t kReplyBanks = 4072;     // two banks of 24 words (one per unit), 96 bytes apart
constexpr uint32_t kBankBytes = 96;
constexpr uint32_t kCurrentBank = 4276;    // byte: 0 or 1, the bank being filled

constexpr uint32_t kUnitKinds = 0x0C12A870;  // one byte per unit; the low five bits select the handler
constexpr uint32_t kKindMask = 31;

constexpr uint32_t kUpdateUnitEdges = 0x0C03E550;  // (kind, port info, reply, unit state, [stack] data)
constexpr uint32_t kComputeEdgeFlags = 0x0C03E4AE;  // maple_recv_edge_flags(port, reply, unit state, data)

// The per-unit state record (44 bytes); only the fields touched here are named.
class UnitState : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    // +0 / +4: current values; the update first copies them to the "previous" bytes +1 / +5.
    void remember_current_values() const {
        store<int8_t>(at(1), load<int8_t>(at(0)));
        store<int8_t>(at(5), load<int8_t>(at(4)));
    }
    int8_t edges_a() const { return load<int8_t>(at(2)); }       // set by the update
    int8_t edges_b() const { return load<int8_t>(at(3)); }
    bool has_data() const { return load<int8_t>(at(7)) != 0; }   // remember the reply word at +16
    int8_t collected() const { return load<int8_t>(at(12)); }    // edges accumulated until consumed
    void set_collected(int8_t v) const { store<int8_t>(at(12), v); }
    bool consumed() const { return load<int8_t>(at(13)) != 0; }  // +12 was read: start over
    void clear_consumed() const { store<int8_t>(at(13), 0); }
    void set_data(uint32_t v) const { store<uint32_t>(at(16), v); }
    uint32_t pending() const { return load<uint32_t>(at(28)); }
    void set_pending(uint32_t v) const { store<uint32_t>(at(28), v); }
    void set_last_pending(uint32_t v) const { store<uint32_t>(at(32), v); }
};

uint32_t context() { return load<uint32_t>(kDriverContextPointer); }

// The unit's word in the bank that is not being filled (bank offset as the original computes it).
uint32_t completed_reply_word(uint32_t unit_offset) {
    const uint32_t ctx = context();
    const int32_t current = load<int8_t>(ctx + kCurrentBank);
    const uint32_t bank = static_cast<uint32_t>((1 - current) * static_cast<int32_t>(kBankBytes)) & 0xFF;
    return load<uint32_t>(ctx + kReplyBanks + bank + unit_offset);
}

}  // namespace

// Status-byte reply of one port (the port's first unit). The port's 8-byte record holds the current byte (+0),
// the previous one (+1), the bits that went from clear to set (+2) and from set to clear (+3), and a count of
// missed replies (+4). A reply whose first word is a no-response code (-256 or -1) only counts: once the count
// exceeds the driver's limit the byte is forced to 0 (edges computed as usual) and -1 is returned, before that
// nothing changes and the result is 0. Any other reply resets the count and supplies the new byte - byte 1 of
// the word in status mode 1, byte 2 otherwise.
int32_t maple_recv_status_byte_edges(uint32_t port) {
    constexpr uint32_t kPortFirstUnit = 0x0C12A888;  // words: index of each port's first unit
    constexpr uint32_t kStatusMode = 4292;           // context word: 1 selects byte 1 of the reply word
    constexpr uint32_t kMissLimit = 4316;            // context word: missed replies tolerated
    constexpr uint32_t kCurrent = 0, kPrevious = 1, kSetEdges = 2, kClearEdges = 3, kMissCount = 4;
    constexpr int32_t kNoReply = -256, kNoDevice = -1;
    const uint32_t record = context() + kPortInfo + kPortInfoStride * port;
    const uint32_t reply = load<uint32_t>(completed_reply_word(4 * load<uint32_t>(kPortFirstUnit + 4 * port)));
    const int32_t code = static_cast<int32_t>(reply);

    int8_t status;
    int32_t result;
    if (code == kNoReply || code == kNoDevice) {
        store<uint32_t>(record + kMissCount, load<uint32_t>(record + kMissCount) + 1);
        const uint32_t limit = load<uint32_t>(context() + kMissLimit);
        if (load<uint32_t>(record + kMissCount) <= limit) return 0;
        status = 0;
        result = -1;
    } else {
        const bool firstByte = load<int32_t>(context() + kStatusMode) == 1;
        status = static_cast<int8_t>(reply >> (firstByte ? 8 : 16));
        result = 0;
        store<uint32_t>(record + kMissCount, 0);
    }
    store<int8_t>(record + kPrevious, load<int8_t>(record + kCurrent));
    store<int8_t>(record + kCurrent, status);
    const int8_t previous = load<int8_t>(record + kPrevious);
    const int8_t current = load<int8_t>(record + kCurrent);
    store<int8_t>(record + kSetEdges, static_cast<int8_t>((previous ^ current) & current));
    store<int8_t>(record + kClearEdges, static_cast<int8_t>((previous ^ current) & ~current));
    return result;
}

// Saves the unit's previous values, runs the handler of the unit's kind (or the plain edge
// computation for kind 0) on its reply, and collects the resulting edge bits. Returns the
// handler's result.
int32_t maple_receive_unit(int32_t unit, int32_t port) {
    GuestFrame frame(36);  // five saved registers, pr and three locals
    const uint32_t port_info = context() + kPortInfo + kPortInfoStride * static_cast<uint32_t>(port);
    const UnitState state(context() + kUnitStates + static_cast<int16_t>(multiply_s16(kUnitStateStride, unit)));
    const uint32_t reply = context() + kUnitReplies + static_cast<int16_t>(multiply_s16(kUnitReplyStride, unit));
    const uint32_t unit_offset = 4 * static_cast<uint32_t>(unit);
    const uint32_t data = completed_reply_word(unit_offset);

    state.remember_current_values();
    if (state.pending() != 0) {
        state.set_last_pending(state.pending());
        state.set_pending(0);
    }

    const uint32_t kind = static_cast<uint32_t>(load<int8_t>(kUnitKinds + unit)) & kKindMask;
    int32_t result;
    if (kind != 0) {
        // The handler takes a fifth argument, passed on the stack as the original pushes it.
        GuestFrame argument(4);
        store<uint32_t>(argument[0], data);
        result = call_game<int32_t>(kUpdateUnitEdges, kind, port_info, reply, state.address());
    } else {
        result = call_game<int32_t>(kComputeEdgeFlags, port, reply, state.address(), data);
    }

    if (state.has_data()) state.set_data(completed_reply_word(unit_offset));
    if (state.consumed()) {
        state.set_collected(0);
        state.clear_consumed();
    }
    state.set_collected(static_cast<int8_t>(state.collected() | state.edges_a()));
    state.set_collected(static_cast<int8_t>(state.collected() | state.edges_b()));
    return result;
}

}  // namespace vs2::game::input

VS2_GAME_FUNCTION(0x0C03E304, maple_receive_unit, game::input::maple_receive_unit)
VS2_GAME_FUNCTION(0x0C03E23E, maple_recv_status_byte_edges, game::input::maple_recv_status_byte_edges)
