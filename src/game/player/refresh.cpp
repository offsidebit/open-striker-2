// Per-frame refresh of a player and the "does this team slot take part" predicate used by the visibility update,
// and the reset of a per-slot request word.
#include "abi.h"
#include "guest.h"
#include "player/player.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kFrameUpdate = 0x0C0696AC;  // player_frame_update(record, owner)
constexpr uint32_t kRefreshTail = 0x0C0BD572;  // 0C0BD572(record): int result, reached by a tail jump

constexpr uint32_t kGetField78Inactive = 0x0C0E52A4;  // player_get_field78_inactive(player) -> s8
constexpr uint32_t kGetField78Active = 0x0C0E52C2;    // player_get_field78_active(player) -> s8

}  // namespace

// Runs the frame update on the sub-record at +628 (with the player's first word as owner), then hands the sub-record
// at +964 to 0C0BD572 as a tail call; its result is ours.
int32_t player_refresh_slot_frame_update_pair(uint32_t player) {
    constexpr uint32_t kUpdateRecord = 628;   // 628 + player: record updated by player_frame_update
    constexpr uint32_t kTailRecord = 964;     // 964 + player: record handed to the tail callee
    constexpr uint32_t kSavedBytes = 8;       // the original had pushed one register and the return address
    {
        const GuestFrame frame(kSavedBytes);
        call_game<void>(kFrameUpdate, player + kUpdateRecord, load<uint32_t>(player));
    }
    return tail_call_game<int32_t>(kRefreshTail, player + kTailRecord);
}

// True when the team slot `player->team` (+0x0C) takes part in the current match mode. The mode is the 16-bit word at
// +16 of the record the context keeps at +0x34; each mode has its own rule, all of them comparing the slot with one of
// the slots the match state names (record at context +8) or with the controllers' sides.
int32_t slot_in_match_mode(uint32_t player, ContextPointer context) {
    constexpr uint32_t kPlayerOwner = 0xD00;      // word: record of the player's owner
    constexpr uint32_t kPlayerSide = 14;          // s8: side index into the context's team table
    constexpr uint32_t kPlayerSlot = 12;          // s8: team slot
    constexpr uint32_t kPlayerBlock = 13;         // s8 flag tested in mode 10
    constexpr uint32_t kCtxModeRecord = 0x34;     // word: record whose s16 at +16 is the match mode
    constexpr uint32_t kCtxState = 0x08;          // word: match state record
    constexpr uint32_t kCtxSideRecord = 0x18;     // word: record whose byte +8 is a side index
    constexpr uint32_t kCtxWorld = 0x04;          // word: world record
    constexpr uint32_t kCtxTeams = 0x4C;          // inline array of team record pointers
    constexpr uint32_t kModeRecordValue = 16;
    constexpr uint32_t kOwnerFlagA = 236;         // u8 in the owner record: 1 admits the slot
    constexpr uint32_t kOwnerFlagB = 23;          // u8 in the owner record: 1 or 2 admits the slot
    constexpr uint32_t kStateSlotA = 80, kStateSlotB = 204, kStateSlotC = 176;  // slots in the match state record
    constexpr uint32_t kTeamSlotA = 776, kTeamSlotB = 792;                     // slots in the team record
    constexpr uint32_t kWorldRecord = 14488;      // offset in the world record of a pointer to a float record
    constexpr uint32_t kWorldFloat = 8;           // float +8 of that record
    constexpr uint32_t kTeamMarkA = 60, kTeamMarkB = 61;  // bytes in the team record
    constexpr uint32_t kGlobalGate = 0x0C285C2D;  // byte: zero disables the slot test outside mode 2
    constexpr uint32_t kGlobalKind = 0x0C29E168;  // s8: 5 selects the explicit slot list below
    constexpr uint32_t kGlobalSlotA = 0x0C29E169;  // s8 slots admitted when kGlobalKind is 5
    constexpr uint32_t kGlobalSlotB = 0x0C29DD38;  // word
    constexpr uint32_t kGlobalSlotC = 0x0C29E11A;  // s8
    constexpr uint32_t kGlobalSlotD = 0x0C29E11B;  // s8
    constexpr int32_t kModeTeams = 2;
    constexpr int32_t kModeSide = 8, kModeSideB = 9;
    constexpr int32_t kModeScan = 3, kModeScanB = 4, kModeScanC = 5;
    constexpr int32_t kModeSpecial = 10;
    constexpr int32_t kFieldMarker = 18, kFieldLow = 17, kFieldHigh = 22;
    constexpr int32_t kTeamMarkSelected = 3;
    constexpr uint32_t kFrameBytes = 12;          // two saved registers and the return address

    const uint32_t ctx = context.address;
    const uint32_t owner = load<uint32_t>(player + kPlayerOwner);
    const int32_t side = load<int8_t>(player + kPlayerSide);
    const int32_t slot = load<int8_t>(player + kPlayerSlot);
    const uint32_t modeRecord = load<uint32_t>(ctx + kCtxModeRecord);
    const int32_t mode = load<int16_t>(modeRecord + kModeRecordValue);
    const uint32_t state = load<uint32_t>(ctx + kCtxState);
    // The team record of a side.
    auto team_of_side = [&](int32_t index) {
        return load<uint32_t>(ctx + kCtxTeams + 4 * static_cast<uint32_t>(index));
    };

    if (mode == kModeTeams) {
        if (load<uint8_t>(owner + kOwnerFlagA) == 1) return 1;
        if (slot == static_cast<int32_t>(load<uint32_t>(state + kStateSlotA))) return 1;
        if (slot == static_cast<int32_t>(load<uint32_t>(state + kStateSlotB))) return 1;
        if (load<uint8_t>(owner + kOwnerFlagB) == 1) return 1;
        if (load<uint8_t>(owner + kOwnerFlagB) == 2) return 1;
        return slot == static_cast<int32_t>(load<uint32_t>(team_of_side(side) + kTeamSlotA)) ? 1 : 0;
    }

    if (load<int8_t>(kGlobalGate) == 0) return 0;
    const int32_t mode2 = load<int16_t>(load<uint32_t>(ctx + kCtxModeRecord) + kModeRecordValue);
    if (load<int8_t>(kGlobalKind) == 5) {
        if (slot == load<int8_t>(kGlobalSlotA)) return 1;
        if (slot == static_cast<int32_t>(load<uint32_t>(kGlobalSlotB))) return 1;
        if (slot == load<int8_t>(kGlobalSlotC)) return 1;
        return slot == load<int8_t>(kGlobalSlotD) ? 1 : 0;
    }

    if (mode2 == kModeSide || mode2 == kModeSideB) {
        const uint32_t sideRecord = load<uint32_t>(ctx + kCtxSideRecord);
        if (side != static_cast<int32_t>(load<uint8_t>(sideRecord + 8))) return 0;
        return slot == static_cast<int32_t>(load<uint32_t>(team_of_side(side) + kTeamSlotB)) ? 1 : 0;
    }
    if (mode2 == kModeScan || mode2 == kModeScanB || mode2 == kModeScanC) {
        const GuestFrame frame(kFrameBytes);
        const int32_t inactive = static_cast<int8_t>(call_game<uint32_t>(kGetField78Inactive, owner));
        const int32_t active = static_cast<int8_t>(call_game<uint32_t>(kGetField78Active, owner));
        if (active == kFieldMarker) return 1;
        return (inactive >= kFieldLow && inactive <= kFieldHigh) ? 1 : 0;
    }
    if (mode2 != kModeSpecial) return 0;
    if (slot == static_cast<int32_t>(load<uint32_t>(state + kStateSlotC))) return 1;
    if (load<int8_t>(player + kPlayerBlock) != 0) return 0;
    const uint32_t floats = load<uint32_t>(load<uint32_t>(ctx + kCtxWorld) + kWorldRecord);
    const uint32_t team = team_of_side(side);
    const float value = load<float>(floats + kWorldFloat);
    const int8_t mark = load<int8_t>(team + (value > 0.0f ? kTeamMarkA : kTeamMarkB));
    return mark == kTeamMarkSelected ? 1 : 0;
}

// Resets the per-slot request word of slot `slot` (a byte) to 0 and clears two bytes of the request table. The word is
// meant to be set to 1 only when the match record has a zero 16-bit word at +8, the slot's pose row hits the context
// flag word (+60), the slot's 36-byte entry has a zero 16-bit word at +4 and the match record's word at +8 is non-zero;
// the last two tests contradict the first, so the word always ends up 0 (mirrored as written).
int32_t reset_slot_request(uint32_t slot, ContextPointer context) {
    constexpr uint32_t kRequestTable = 0x0C2E6750;  // word per slot, then two bytes at +8 and +11 are cleared
    constexpr uint32_t kPoseRows = 0x0C192EE4;      // 44-byte rows of pose flag words
    constexpr uint32_t kCtxTeamTable = 92, kCtxFlags = 60, kCtxModeRecord = 52, kCtxSlotEntries = 12;
    constexpr uint32_t kRowStride = 44, kEntryStride = 36, kEntryHead = 36;
    constexpr uint32_t kModeWord = 8, kEntryWord = 4;
    const uint32_t index = slot & 0xFF;
    const uint32_t modeRecord = load<uint32_t>(context.address + kCtxModeRecord);
    const uint32_t request = kRequestTable + 4 * index;
    uint32_t value = 0;
    if (load<int16_t>(modeRecord + kModeWord) == 0) {
        const uint32_t entry = load<uint32_t>(context.address + kCtxTeamTable + 4 * index);
        const uint32_t row = kPoseRows + load<uint32_t>(entry) * kRowStride;
        if ((load<uint32_t>(row) & load<uint32_t>(context.address + kCtxFlags)) != 0) {
            const uint32_t slotEntry =
                load<uint32_t>(context.address + kCtxSlotEntries) + kEntryHead + kEntryStride * index;
            if (load<int16_t>(slotEntry + kEntryWord) == 0 && load<int16_t>(modeRecord + kModeWord) != 0) value = 1;
        }
    }
    store<uint32_t>(request, value);
    store<uint8_t>(kRequestTable + 8, 0);
    store<uint8_t>(kRequestTable + 11, 0);
    return 0;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0E688E, player_refresh_slot_frame_update_pair,
                  game::player::player_refresh_slot_frame_update_pair)
VS2_GAME_FUNCTION(0x0C0E111C, player_slot_in_match_mode, game::player::slot_in_match_mode)
VS2_GAME_FUNCTION(0x0C0CD2C0, player_reset_slot_request, game::player::reset_slot_request)
