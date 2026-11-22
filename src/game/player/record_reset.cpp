// Full reset of a player's team-side state record. The record is the
// object at +3328 of a player; the two entry points only differ in two halfwords cleared first.
#include "abi.h"
#include "guest.h"
#include "player/player.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kInitSlot = 0x0C0690F6;       // ai_record_init(record + 628): AI slot initialisation
constexpr uint32_t kClearStruct = 0x0C0BC418;    // util_clear_struct(record + 964)
constexpr uint32_t kInitStepRecord = 0x0C07C5D0; // player_init_step_record(record + 1004)
constexpr uint32_t kFinish = 0x0C07BE18;         // sub_0c07be18(record + 1056): ends the reset (tail call)

struct FieldStore {
    uint16_t offset;
    uint8_t size;   // bytes: 1, 2 or 4
    int32_t value;  // stored as the low `size` bytes; the floats are all 0.0
};

// The stores of the reset in the order the original makes them, up to the byte copy +16 -> +17.
constexpr FieldStore kFirstStores[] = {
    {21, 1, 1},  {536, 4, 0}, {532, 4, 0}, {528, 4, 0}, {524, 4, 0}, {540, 4, 0}, {552, 4, 0},
    {572, 1, 0}, {564, 4, 0}, {560, 4, 0}, {568, 4, 0}, {557, 1, 0}, {556, 1, 0}, {573, 1, 0},
    {580, 4, 0}, {576, 4, 0}, {584, 4, 0}, {588, 1, 9}, {25, 1, 0},  {24, 1, 0},
};
// After the byte +23 (3 while the record's word +8 is zero, else 0).
constexpr FieldStore kSecondStores[] = {
    {32, 4, -1}, {28, 4, -1}, {44, 4, 0}, {40, 4, 0}, {36, 4, 0}, {70, 1, 0}, {67, 1, 0},  {65, 1, 0},  {68, 1, 0},
    {66, 1, 0},  {64, 1, 0},  {80, 4, 0}, {76, 4, 0}, {72, 4, 0}, {96, 4, 0}, {102, 1, 0}, {101, 1, 0}, {100, 1, 0},
};
// After the byte copy +16 -> +17.
constexpr FieldStore kThirdStores[] = {
    {136, 4, 0}, {132, 4, 0}, {152, 4, 0},  {148, 4, 0},  {237, 1, 0},  {216, 1, 0},  {118, 1, 0},
    {196, 4, 0}, {192, 4, 0}, {188, 4, 0},  {228, 1, 1},  {220, 4, -2}, {224, 4, -2}, {217, 1, 0},
    {105, 1, 0}, {184, 1, 0}, {104, 1, 0},  {169, 1, 9},  {168, 1, 9},  {172, 4, -1}, {112, 4, 0},
    {185, 1, 0}, {210, 1, 0}, {209, 1, 0},  {208, 1, 0},  {236, 1, 0},  {472, 4, 0},  {484, 4, 0},
    {480, 4, 0}, {476, 4, 0}, {492, 4, -1}, {488, 4, -1}, {516, 4, 0},  {512, 4, 0},  {508, 2, 0},
    {496, 4, 0}, {520, 4, 0}, {504, 4, -2}, {500, 4, -2}, {215, 1, 0},  {214, 1, 0},
};

template <size_t N>
void apply(uint32_t record, const FieldStore (&stores)[N]) {
    for (const FieldStore& entry : stores) {
        switch (entry.size) {
            case 1: store<uint8_t>(record + entry.offset, static_cast<uint8_t>(entry.value)); break;
            case 2: store<uint16_t>(record + entry.offset, static_cast<uint16_t>(entry.value)); break;
            default: store<uint32_t>(record + entry.offset, static_cast<uint32_t>(entry.value)); break;
        }
    }
}

// The shared body: clears the record's fields, re-initialises its AI slot and step record and finishes with
// sub_0c07be18 (a tail call, so its result is the function's result).
void reset_fields(uint32_t record) {
    constexpr uint32_t kFrameBytes = 8;  // saved register and return address
    constexpr uint32_t kWord8 = 8, kByte16 = 16, kByte17 = 17, kByte23 = 23;
    constexpr uint32_t kInitSlotOffset = 628, kClearOffset = 964, kStepOffset = 1004, kStepPointer = 1052;
    constexpr uint32_t kFinishOffset = 1056, kFinishPointer = 1064;
    {
        const GuestFrame frame(kFrameBytes);
        apply(record, kFirstStores);
        store<uint8_t>(record + kByte23, load<uint32_t>(record + kWord8) == 0 ? 3 : 0);
        apply(record, kSecondStores);
        store<uint8_t>(record + kByte17, load<uint8_t>(record + kByte16));
        apply(record, kThirdStores);
        call_game<void>(kInitSlot, record + kInitSlotOffset);
        call_game<void>(kClearStruct, record + kClearOffset);
        store<uint32_t>(record + kStepPointer, record + kStepOffset);
        call_game<void>(kInitStepRecord, load<uint32_t>(record + kStepPointer));
        store<uint32_t>(record + kFinishPointer, record + kFinishOffset);
    }
    tail_call_game<void>(kFinish, load<uint32_t>(record + kFinishPointer));
}

}  // namespace

// Clears two halfwords (+260, +258) of the record and then everything reset_fields does.
void player_reset_state(uint32_t record) {
    constexpr uint32_t kHalfA = 260, kHalfB = 258;
    store<uint16_t>(record + kHalfA, 0);
    store<uint16_t>(record + kHalfB, 0);
    reset_fields(record);
}

// Resets the record's motion, flag and counter fields to their start values and re-initialises its AI slot and step
// record (the second entry of player_reset_state; the argument in r5 the callers pass is not used).
void player_reset_full(uint32_t record) { reset_fields(record); }

// Binds a state record to a player: stores the player (the entry `index` of the context's player array) and the index
// in the record (+0/+4), the side flag `side` (+12) with its complement (+13) and a derived index (+8, the index minus
// 11
// for the second side), copies them into the player's own bytes (+14, +15, +13), sets the record's kind byte (+16) to
// 23
// and its six rate floats (+600..+620) and flag (+624) to 1, clears its bytes +14/+15 and halfword +256 and then
// resets the record like player_reset_state.
void player_bind_slot_record(uint32_t record, uint32_t side, uint32_t index, ContextPointer context) {
    constexpr uint32_t kPlayerPointer = 0, kIndex = 4, kDerived = 8, kSide = 12, kNotSide = 13, kClearA = 14;
    constexpr uint32_t kClearB = 15, kKind = 16, kRates = 600, kRateCount = 6, kFlag = 624, kHalf = 256;
    constexpr uint32_t kPlayerSide = 14, kPlayerNotSide = 15, kPlayerDerived = 13;
    constexpr uint32_t kFrameBytes = 4;
    constexpr uint8_t kKindValue = 23;
    constexpr int32_t kSecondSideShift = 11;
    uint32_t player;
    {
        const GuestFrame frame(kFrameBytes);
        const MatchContext ctx(context);
        player = ctx.player(static_cast<int32_t>(index));
        store<uint32_t>(record + kPlayerPointer, player);
        store<uint32_t>(record + kIndex, index);
        store<uint8_t>(record + kSide, static_cast<uint8_t>(side));
        store<uint8_t>(record + kNotSide, load<int8_t>(record + kSide) == 0 ? 1 : 0);
        const uint32_t derived = load<int8_t>(record + kSide) == 0 ? load<uint32_t>(record + kIndex)
                                                                   : load<uint32_t>(record + kIndex) - kSecondSideShift;
        store<uint32_t>(record + kDerived, derived);
        store<uint8_t>(player + kPlayerSide, load<uint8_t>(record + kSide));
        store<uint8_t>(player + kPlayerNotSide, load<uint8_t>(record + kNotSide));
        store<uint8_t>(player + kPlayerDerived, load<uint8_t>(record + kDerived));
        store<uint8_t>(record + kKind, kKindValue);
        for (uint32_t step = 0; step < kRateCount; ++step) {
            store<float>(record + kRates + 4 * (kRateCount - 1 - step), 1.0f);
        }
        store<uint8_t>(record + kFlag, 1);
        store<uint8_t>(record + kClearB, 0);
        store<uint8_t>(record + kClearA, 0);
        store<uint16_t>(record + kHalf, 0);
    }
    tail_call_game<void>(0x0C0E5374, record, index);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0E5374, player_reset_state, game::player::player_reset_state)
VS2_GAME_FUNCTION(0x0C0E537E, player_reset_full, game::player::player_reset_full)
VS2_GAME_FUNCTION(0x0C0E52E4, player_bind_slot_record, game::player::player_bind_slot_record)
