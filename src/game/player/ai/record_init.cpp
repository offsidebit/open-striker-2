// Initialisation of a player's AI record (the block at player + 628, reset by player_reset_full in
// record_reset.cpp). The record starts out pointing at the first object record of the context's object table
// (+0 and +4), with the per-kind entry of the table at 0C12BF10 (+8); everything else is cleared, apart from a few
// fields with non-zero defaults (+68 = -1, +72 = 1, +82 = 2, +117 = 3, +192 = -1, +199 = 2) and the 16-byte block
// at +208, copied from 0C12BE50. Field meanings are mostly not established; the offsets are the original's.
#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kClearStateBlock = 0x0C0657DC;   // player_clear_state_block(block)
constexpr uint32_t kKindEntries = 0x0C12BF10;       // one word per object kind
constexpr uint32_t kDefaultBlock = 0x0C12BE50;      // 16 bytes: 0, 1.0, 1.0, 0
constexpr uint32_t kContextObjects = 56;            // word: object table, one record word per object id
constexpr uint32_t kObjectKind = 17;                // u8

constexpr uint32_t kRecordObject = 0, kRecordObjectCopy = 4, kRecordKindEntry = 8;
constexpr uint32_t kStateBlockA = 224, kStateBlockB = 276;
constexpr uint32_t kBlock208 = 208, kBlock208Bytes = 16;

void clear_words(uint32_t first, uint32_t last) {
    for (uint32_t at = first; at <= last; at += 4) store<uint32_t>(at, 0);
}

void clear_bytes(uint32_t first, uint32_t last) {
    for (uint32_t at = first; at <= last; ++at) store<uint8_t>(at, 0);
}

}  // namespace

// ai_record_init @0C0690F6. The stores come in the original's four phases (before the two state-block clears, before
// the block copy, after it); within a phase they touch distinct bytes, so they are grouped by field here.
void ai_record_init(uint32_t record, ContextPointer context) {
    GuestFrame frame(12);   // two saved registers and the return address

    const uint32_t object = load<uint32_t>(load<uint32_t>(context.address + kContextObjects));
    store<uint32_t>(record + kRecordObjectCopy, object);
    store<uint32_t>(record + kRecordObject, object);
    const uint32_t kind = load<uint8_t>(object + kObjectKind);
    store<uint32_t>(record + kRecordKindEntry, kKindEntries + 4 * kind);
    clear_words(record + 12, record + 36);
    store<uint32_t>(record + 188, 0);

    call_game<void>(kClearStateBlock, record + kStateBlockA);
    call_game<void>(kClearStateBlock, record + kStateBlockB);

    store<float>(record + 100, 0.0f);
    store<float>(record + 96, 0.0f);
    store<float>(record + 92, 0.0f);
    store<uint32_t>(record + 104, 0);
    clear_bytes(record + 112, record + 116);
    store<uint32_t>(record + 108, 0);
    store<uint8_t>(record + 117, 3);

    copy_struct_words(record + kBlock208, kDefaultBlock, kBlock208Bytes);

    store<int32_t>(record + 68, -1);
    store<uint32_t>(record + 72, 1);
    store<uint32_t>(record + 76, 0);
    clear_bytes(record + 80, record + 81);
    store<uint8_t>(record + 82, 2);
    clear_bytes(record + 83, record + 88);
    clear_words(record + 52, record + 64);
    clear_bytes(record + 118, record + 119);
    store<uint32_t>(record + 120, 0);
    clear_bytes(record + 124, record + 136);
    clear_bytes(record + 40, record + 49);
    clear_bytes(record + 137, record + 138);
    store<uint16_t>(record + 142, 0);
    store<uint16_t>(record + 140, 0);
    store<uint16_t>(record + 144, 0);
    clear_bytes(record + 196, record + 198);
    store<uint8_t>(record + 199, 2);
    clear_bytes(record + 200, record + 203);
    store<uint32_t>(record + 148, 0);
    for (uint32_t at = 152; at <= 164; at += 4) store<float>(record + at, 0.0f);
    store<int32_t>(record + 192, -1);
    store<float>(record + 168, 0.0f);
    clear_words(record + 172, record + 188);
    clear_bytes(record + 204, record + 205);
    store<float>(record + 328, 0.0f);
    store<uint32_t>(record + 332, 0);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0690F6, ai_record_init, game::player::ai_record_init)
