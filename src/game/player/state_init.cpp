// Initialisation of a player's state record (the record player_set_slot, player_set_action_slot, works on): everything is
// cleared, the scale at +124 starts at 1.0, and a fresh record is put in slot 11 with phase 2 and flag 1.
// Field meanings are not established; the clear lists are grouped by store width as the original writes them.
#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kScale = 124;  // float, 1.0 after the clear
constexpr uint32_t kPhase = 14;  // byte
constexpr uint32_t kFlag = 9;  // byte

constexpr uint32_t kClearState = 0x0C09C840;  // player_clear_state_record(record)
constexpr uint32_t kSetSlot = 0x0C09CB96;  // player_set_action_slot(record, slot); also reads the context (r14)

}  // namespace

// player_clear_state_record @0C09C840: clears the record (bytes 8..23, 32..35, 44..47, 60..62, 68, 80, 81, 88, 100..102 and
// 154..157; halfwords 120 and 152; words and floats elsewhere) and sets the scale at +124 to 1.0.
void clear_player_state(uint32_t record) {
    constexpr uint32_t kWords[] = {104, 96, 92, 84, 76,  72,  64,  56,  52,  48,
                                   40,  36, 28, 24, 116, 112, 108, 148, 144, 140};
    constexpr uint32_t kBytes[] = {102, 101, 100, 88, 81, 80, 68, 62, 61, 60, 47, 46, 45, 44, 35, 34,  33,  32,  23,
                                   22,  21,  20,  19, 18, 17, 16, 15, 14, 13, 12, 11, 10, 9,  8,  155, 154, 157, 156};
    constexpr uint32_t kHalfwords[] = {120, 152};
    constexpr uint32_t kFloats[] = {192, 188, 184, 180, 176, 172, 136, 132, 128, 168, 164, 160};
    for (const uint32_t offset : kWords) store<uint32_t>(record + offset, 0);
    for (const uint32_t offset : kBytes) store<uint8_t>(record + offset, 0);
    for (const uint32_t offset : kHalfwords) store<uint16_t>(record + offset, 0);
    store<float>(record + kScale, 1.0f);
    for (const uint32_t offset : kFloats) store<float>(record + offset, 0.0f);
}

// player_init_state_record @0C09CB68: clears the record, puts it in slot 11, then sets phase 2 and flag 1.
void init_player_state(uint32_t record) {
    constexpr int32_t kInitialSlot = 11;
    constexpr uint8_t kInitialPhase = 2, kInitialFlag = 1;
    {
        GuestFrame frame(8);  // one saved register and the return address
        call_game<void>(kClearState, record);
        call_game<void>(kSetSlot, record, kInitialSlot);
    }
    store<uint8_t>(record + kPhase, kInitialPhase);
    store<uint8_t>(record + kFlag, kInitialFlag);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C09C840, player_clear_state_record, game::player::clear_player_state)
VS2_GAME_FUNCTION(0x0C09CB68, player_init_state_record, game::player::init_player_state)
