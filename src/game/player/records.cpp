// Initialisers and small mutators of the records that sit next to the players: AI slots, turn state, step cursors, and the store of a word pair.
// What exactly each record stands for is not known; fields are named by offset.
#include "abi.h"
#include "camera/camera_record.h"
#include "guest.h"
#include "player/player.h"

namespace vs2::game::player {
namespace {

// Global pointer cell: holds the address of the record cleared by reset_turn_state.
constexpr uint32_t kTurnStatePointer = 0x0C2E4970;
// Default pointer stored into a record by init_handle (a table in game data).
constexpr uint32_t kHandleTable = 0x0C12CFA8;

constexpr int8_t kNoStep = -2;  // cursor value meaning "no current step"

}  // namespace

// Stores a byte at +0x5C and a half-word at +0x64 of the player.
void set_flags_pair(uint32_t player, uint32_t byteValue, uint32_t halfValue) {
    camera::CameraRecord& cam = camera::camera_record(player);
    cam.holding = static_cast<uint8_t>(byteValue);
    cam.holdTime = static_cast<int16_t>(halfValue);
}

// Zeroes the player's turn accumulators (+0xA8, +0xAC) and four fields of the record the global pointer designates.
// The pointer is read again before every store, as the original does.
void reset_turn_state(uint32_t player) {
    camera::CameraRecord& cam = camera::camera_record(player);
    cam.lastTurnTick = 0;
    cam.turnTick = 0;
    store<uint32_t>(load<uint32_t>(kTurnStatePointer) + 8, 0);
    store<uint32_t>(load<uint32_t>(kTurnStatePointer) + 12, 0);
    store<float>(load<uint32_t>(kTurnStatePointer) + 16, 0.0f);
    store<float>(load<uint32_t>(kTurnStatePointer) + 20, 0.0f);
}

// Copies the player's position (+0x18, +0x1C, +0x20) to three output addresses, one component at a time (the outputs
// may alias the player).
void get_pos_out(uint32_t player, float& outX, float& outY, float& outZ) {
    camera::CameraRecord& cam = camera::camera_record(player);
    outX = cam.lookAt.x;
    outY = cam.lookAt.y;
    outZ = cam.lookAt.z;
}

// Resets a record: bytes 0..3 become 0, 0, 0xFE, 0; words +8..+0x1C and +0x24, +0x28 become 0, and some bytes at
// +0x20, +0x21, +0x2C..+0x2E.
void init_record(uint32_t record) {
    store<uint8_t>(record + 0, 0);
    store<uint8_t>(record + 1, 0);
    store<uint8_t>(record + 2, static_cast<uint8_t>(kNoStep));
    store<uint8_t>(record + 3, 0);
    for (uint32_t offset = 0x1C; offset >= 8; offset -= 4) store<uint32_t>(record + offset, 0);
    store<uint8_t>(record + 0x20, 0);
    store<uint8_t>(record + 0x2E, 0);
    store<uint8_t>(record + 0x2D, 0);
    store<uint8_t>(record + 0x2C, 0);
    store<uint8_t>(record + 0x21, 0);
    store<uint32_t>(record + 0x28, 0);
    store<uint32_t>(record + 0x24, 0);
}

// Initialises a small step-sequence record: id byte at +0, no step selected, steps table at +8.
void init_handle(uint32_t record, uint32_t id) {
    store<uint8_t>(record + 0, static_cast<uint8_t>(id));
    store<uint8_t>(record + 1, 0);
    store<uint32_t>(record + 4, 0);
    store<uint32_t>(record + 8, kHandleTable);
    store<uint8_t>(record + 12, static_cast<uint8_t>(kNoStep));
}

// Advances the step cursor (byte at +0xC) through a table of 8-byte entries (pointer at +8). The sequence ends - the
// cursor goes back to "no step" - when the next entry's byte at +1 is zero.
void advance_step_cursor(uint32_t record) {
    if (load<int8_t>(record + 12) == kNoStep) return;
    store<uint8_t>(record + 12, static_cast<uint8_t>(load<int8_t>(record + 12) + 1));
    const int32_t step = load<int8_t>(record + 12);
    const uint32_t table = load<uint32_t>(record + 8);
    if (load<int8_t>(table + step * 8 + 1) == 0) store<uint8_t>(record + 12, static_cast<uint8_t>(kNoStep));
}

// Zeroes a record: bytes +0, +1, +8, word +0xC and bytes +2..+6.
void init_slot_c(uint32_t record) {
    store<uint8_t>(record + 0, 0);
    store<uint8_t>(record + 1, 0);
    store<uint8_t>(record + 8, 0);
    store<uint32_t>(record + 12, 0);
    for (uint32_t offset = 2; offset < 7; ++offset) store<uint8_t>(record + offset, 0);
}

// Two-level counter: once the byte at +2 exceeds 1 it is cleared and the byte at +0 steps up; when that passes 7 it is
// cleared too and the byte at +1 steps up.
void advance_wrapping_counter(uint32_t record) {
    if (load<int8_t>(record + 2) <= 1) return;
    store<uint8_t>(record + 2, 0);
    store<uint8_t>(record + 0, static_cast<uint8_t>(load<uint8_t>(record + 0) + 1));
    if (load<int8_t>(record + 0) <= 7) return;
    store<uint8_t>(record + 0, 0);
    store<uint8_t>(record + 1, static_cast<uint8_t>(load<uint8_t>(record + 1) + 1));
}

// Zeroes the five header fields of an AI slot record (three floats at +0/+4/+8, flag bytes at +0xC and +0xD).
void clear_ai_slot(uint32_t slot) {
    store<float>(slot + 8, 0.0f);
    store<float>(slot + 4, 0.0f);
    store<float>(slot + 0, 0.0f);
    store<uint8_t>(slot + 12, 0);
    store<uint8_t>(slot + 13, 0);
}

// Resets a player-array record to its defaults: zeroes and a few non-zero starting values (16.0, 0.05 and -0.4).
void reset_slot(uint32_t slot) {
    constexpr float kStart40 = 16.0f;
    constexpr float kStart36 = 0.04999999701976776f;
    constexpr float kStart32 = -0.3999999761581421f;
    store<uint8_t>(slot + 1, 0);
    store<float>(slot + 20, 0.0f);
    store<float>(slot + 16, 0.0f);
    store<float>(slot + 28, 0.0f);
    store<float>(slot + 24, 0.0f);
    store<float>(slot + 40, kStart40);
    store<float>(slot + 36, kStart36);
    store<uint16_t>(slot + 12, 0);
    store<uint16_t>(slot + 10, 0);
    store<float>(slot + 32, kStart32);
}

// Stores the two words at `out`.
void player_store_pair(uint32_t out, uint32_t first, uint32_t second) {
    store<uint32_t>(out, first);
    store<uint32_t>(out + 4, second);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C078BA8, player_set_flags_pair, game::player::set_flags_pair)
VS2_GAME_FUNCTION(0x0C0793BC, player_reset_turn_state, game::player::reset_turn_state)
VS2_GAME_FUNCTION(0x0C07A406, player_get_pos_out, game::player::get_pos_out)
VS2_GAME_FUNCTION(0x0C07C5D0, player_init_step_record, game::player::init_record)
VS2_GAME_FUNCTION(0x0C07EFB0, player_init_step_handle, game::player::init_handle)
VS2_GAME_FUNCTION(0x0C07F36C, ai_advance_step_cursor, game::player::advance_step_cursor)
VS2_GAME_FUNCTION(0x0C085D4C, player_init_slot_record_small, game::player::init_slot_c)
VS2_GAME_FUNCTION(0x0C08AE42, player_advance_wrapping_counter, game::player::advance_wrapping_counter)
VS2_GAME_FUNCTION(0x0C08F002, ai_clear_slot, game::player::clear_ai_slot)
VS2_GAME_FUNCTION(0x0C091C5C, player_reset_slot, game::player::reset_slot)
VS2_GAME_FUNCTION(0x0C10413A, player_store_pair, game::player::player_store_pair)
