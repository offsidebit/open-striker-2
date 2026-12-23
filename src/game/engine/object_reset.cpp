// Reset routines for object records: long runs of stores that put a record
// into its idle state.
#include <cstdint>

#include "abi.h"
#include "engine/engine.h"
#include "engine/functions.h"
#include "guest.h"

namespace vs2::game::engine {
namespace {

// ---- Slot table record (0x144+ bytes): three 44-byte sub-records, then scattered fields ----
constexpr uint32_t kSubRecordCount = 3;
constexpr uint32_t kSubRecordStride = 44;
constexpr uint32_t kSubRecordFloats[] = {24, 20, 16, 12, 8, 4, 0};  // zeroed floats in every sub-record
constexpr uint32_t kSubRecordFlagA = 37;                            // zeroed bytes in every sub-record
constexpr uint32_t kSubRecordFlagB = 40;
constexpr uint32_t kSubRecordUnsetA = 38;                           // bytes set to 0xFE in every sub-record
constexpr uint32_t kSubRecordUnsetB = 39;

constexpr uint32_t kZeroedFloats[] = {156, 152, 140, 208, 204, 200, 196, 192, 188, 184, 180, 176, 260, 296, 300, 212};
constexpr uint32_t kZeroedWords[] = {148, 144, 160, 164, 220, 256, 276, 284, 320, 168,
                                     244, 240, 232, 228, 216, 224, 272, 316, 312, 308};
constexpr uint32_t kZeroedBytes[] = {172, 173, 289, 282, 288, 304, 174, 281, 236};
constexpr uint32_t kWordNoneA = 264;      // word set to -1
constexpr uint32_t kWordNoneB = 292;      // word set to -2
constexpr uint32_t kByteNoneA = 280;      // byte set to 0xFE
constexpr uint32_t kBytesAllOnes[] = {248, 269, 268};  // bytes set to 0xFF

// ---- Slot record with state bytes at +8..+10 ----
constexpr uint32_t kStateByteA = 8;
constexpr uint32_t kStateByteB = 9;
constexpr uint32_t kStateByteC = 10;
constexpr uint32_t kHeaderFloats[] = {40, 36, 32, 28, 20, 16};
constexpr uint32_t kHeaderHalfwords[] = {66, 64, 68, 62, 60};
constexpr uint32_t kHeaderByteA = 124;
constexpr uint32_t kHeaderByteB = 123;
constexpr uint32_t kHeaderByteC = 125;     // set to 3
constexpr uint32_t kPairCount = 2;
constexpr uint32_t kPairByteBase = 121;    // one byte per pair
constexpr uint32_t kPairWordBase = 140;    // one word per pair
constexpr uint32_t kPairFlagBase = 126;    // one byte per pair
constexpr uint32_t kPairClearBase = 128;   // six zeroed bytes per pair, 5 bytes apart
constexpr uint32_t kPairClearStride = 5;
constexpr uint32_t kPairClearCount = 6;
constexpr uint32_t kPairIdBase = 97;       // eleven 0xFE bytes per pair
constexpr uint32_t kPairIdStride = 11;
constexpr uint32_t kPairIdCount = 11;
constexpr uint8_t kIdUnset = 0xFE;

// ---- Id bytes and arrays (shared tail of both slot resets) ----
constexpr uint32_t kIdBytes[] = {15, 14, 13, 12, 11};
constexpr uint32_t kTailFloats[] = {56, 52, 48, 44};
constexpr uint32_t kTailIdBytes[] = {26, 25, 24};
constexpr uint32_t kTailIdBytes2[] = {81, 80};
constexpr uint32_t kTailZeroBytes[] = {71, 70, 72};
constexpr uint32_t kTailWord = 76;
constexpr uint32_t kTailFloats2[] = {92, 88, 84};
constexpr uint32_t kArrayCount = 11;
constexpr uint32_t kArrayWordsA = 236;     // words set to 0xFFFFFFFE
constexpr uint32_t kArrayFloatsA = 192;
constexpr uint32_t kArrayFloatsB = 148;
constexpr uint32_t kArrayWordsB = 280;     // zeroed words
constexpr uint32_t kArrayBytes = 324;      // zeroed bytes, one per element
constexpr uint32_t kFinalByteA = 335;
constexpr uint32_t kFinalWord = 336;
constexpr uint32_t kFinalByteB = 340;

}  // namespace

// Sets the id bytes to 0xFE, clears two float groups, the 11-element arrays
// and the trailing flags. (Shared tail of the two slot resets below.)
void reset_slot_tail(uint32_t record) {
    for (const uint32_t offset : kIdBytes) store<uint8_t>(record + offset, kIdUnset);
    for (const uint32_t offset : kTailFloats) store<float>(record + offset, 0.0f);
    for (const uint32_t offset : kTailIdBytes) store<uint8_t>(record + offset, kIdUnset);
    for (const uint32_t offset : kTailIdBytes2) store<uint8_t>(record + offset, kIdUnset);
    for (const uint32_t offset : kTailZeroBytes) store<uint8_t>(record + offset, 0);
    store<uint32_t>(record + kTailWord, 0);
    for (const uint32_t offset : kTailFloats2) store<float>(record + offset, 0.0f);
    for (uint32_t i = 0; i < kArrayCount; ++i) {
        store<uint32_t>(record + kArrayWordsA + 4 * i, 0xFFFFFFFE);
        store<float>(record + kArrayFloatsA + 4 * i, 0.0f);
        store<float>(record + kArrayFloatsB + 4 * i, 0.0f);
        store<uint32_t>(record + kArrayWordsB + 4 * i, 0);
        store<uint8_t>(record + kArrayBytes + i, 0);
    }
    store<uint8_t>(record + kFinalByteA, kIdUnset);
    store<uint8_t>(record + kFinalByteB, kIdUnset);
    store<uint32_t>(record + kFinalWord, 0);
}

// Clears the state bytes and header fields of a slot record, then the shared tail.
void reset_slot(uint32_t record) {
    store<uint8_t>(record + kStateByteB, 0);
    store<uint8_t>(record + kStateByteA, 0);
    store<uint8_t>(record + kStateByteC, 0);
    for (const uint32_t offset : kHeaderFloats) store<float>(record + offset, 0.0f);
    for (const uint32_t offset : kHeaderHalfwords) store<uint16_t>(record + offset, 0);
    store<uint8_t>(record + kHeaderByteA, 0);
    store<uint8_t>(record + kHeaderByteB, 0);
    store<uint8_t>(record + kHeaderByteC, 3);
    for (uint32_t pair = 0; pair < kPairCount; ++pair) {
        store<uint8_t>(record + kPairByteBase + pair, 0);
        store<uint32_t>(record + kPairWordBase + 4 * pair, 0);
        store<uint8_t>(record + kPairFlagBase + pair, 0);
        for (uint32_t i = 0; i < kPairClearCount; ++i) {
            store<uint8_t>(record + kPairClearBase + kPairClearStride * pair + i, 0);
        }
        for (uint32_t i = 0; i < kPairIdCount; ++i) {
            store<uint8_t>(record + kPairIdBase + kPairIdStride * pair + i, kIdUnset);
        }
    }
    reset_slot_tail(record);
}

// Same as reset_slot but the state bytes start as (0, 1, 0) before being cleared.
void reset_slot_with_flag(uint32_t record) {
    store<uint8_t>(record + kStateByteA, 0);
    store<uint8_t>(record + kStateByteB, 1);
    store<uint8_t>(record + kStateByteC, 0);
    reset_slot(record);
}

// Clears the slot table record: three 44-byte sub-records (floats and flag
// bytes zeroed, two bytes set to 0xFE), then the scattered fields.
void clear_slot_table(uint32_t record) {
    for (uint32_t entry = kSubRecordCount; entry-- > 0;) {
        const uint32_t sub = record + entry * kSubRecordStride;
        store<uint8_t>(sub + kSubRecordFlagA, 0);
        store<uint8_t>(sub + kSubRecordFlagB, 0);
        for (const uint32_t offset : kSubRecordFloats) store<float>(sub + offset, 0.0f);
    }
    for (const uint32_t offset : kZeroedFloats) store<float>(record + offset, 0.0f);
    for (const uint32_t offset : kZeroedWords) store<uint32_t>(record + offset, 0);
    for (const uint32_t offset : kZeroedBytes) store<uint8_t>(record + offset, 0);
    store<uint32_t>(record + kWordNoneA, 0xFFFFFFFF);
    store<uint32_t>(record + kWordNoneB, 0xFFFFFFFE);
    store<uint8_t>(record + kByteNoneA, kIdUnset);
    for (const uint32_t offset : kBytesAllOnes) store<uint8_t>(record + offset, 0xFF);
    for (uint32_t entry = kSubRecordCount; entry-- > 0;) {
        const uint32_t sub = record + entry * kSubRecordStride;
        store<uint8_t>(sub + kSubRecordUnsetB, kIdUnset);
        store<uint8_t>(sub + kSubRecordUnsetA, kIdUnset);
    }
}

// Jump stub to clear_slot_table.
void clear_slot_table_jump(uint32_t record) { call::util_clear_slot_table.tail(record); }

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C0EF1D6, slot_reset_ids, game::engine::reset_slot_tail)
VS2_GAME_FUNCTION(0x0C0EF126, slot_reset_state, game::engine::reset_slot)
VS2_GAME_FUNCTION(0x0C0EF118, slot_reset_state_flagged, game::engine::reset_slot_with_flag)
VS2_GAME_FUNCTION(0x0C0AD6B0, util_clear_slot_table, game::engine::clear_slot_table)
VS2_GAME_FUNCTION(0x0C0AD7DA, util_clear_slot_table_jump, game::engine::clear_slot_table_jump)
