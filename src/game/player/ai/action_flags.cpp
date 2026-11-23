// Adds flag bits to a caller's word from the current action code of an AI record, during match phase 10 only. The
// meaning of the action codes and of the two bits is not established: bit 2 is set from per-code player tests (often
// match_blend_and_compare_slots failing), bit 4 for a fixed set of codes. The context (r14) is the match context.
#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"
#include "player/player.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kBlendCompare = 0x0C067C40;  // match_blend_and_compare_slots(slot block, player) -> u8

// Fields of the match context and the records it points to.
constexpr uint32_t kContextState = 8;       // word: match state record; its word +176 is a player number
constexpr uint32_t kContextMode = 28;       // word: record whose byte +204 is a mode (28 tested)
constexpr uint32_t kContextPhase = 52;      // word: record whose s16 at +16 is the match phase
constexpr uint32_t kStateNumber = 176;
constexpr uint32_t kModeByte = 204;
constexpr uint32_t kPhaseCode = 16;

constexpr uint32_t kRecordAction = 4;       // word of the AI record: the action record; its first word is the code
constexpr uint32_t kAiSlotBlock = 628;      // offset in the player's AI record (+0xD00) passed to the blend compare

// Fields of a player record.
constexpr uint32_t kPlayerNumber = 12;      // s8
constexpr uint32_t kPlayerTeamIndex = 14;   // s8: 0 or 1 tested
constexpr uint32_t kPlayerSide = kPlayerTeamIndex;
constexpr uint32_t kPlayerFlags = 24;       // word: bit 1 tested
constexpr uint32_t kPlayerAnim = 68;        // s16: 584 and 23 tested

constexpr uint32_t kFlagTwo = 0x2, kFlagFour = 0x4;

}  // namespace

// ai_collect_action_flags @0C06AB60: in phase 10, by the action code:
//   23: when the mode byte is 28 and the state's number is the player's, bit 2 unless the blend compare holds;
//   625, 628, 570, 572: bit 2 unless the blend compare holds, then bit 4 when the player's s16 +68 is 584 or 23;
//   573: bit 4;   574: bit 2 when the player's flag bit 1 is set;   906, 551: bit 2 when the player's team is 0;
//   606, 487, 562, 575, 576, 560, 561, 581, 563, 564, 566, 636: bit 4, then bit 2 when the player's team is 1.
// Other codes and phases change nothing. The result register holds nothing useful (the caller ignores it).
void ai_action_flags(uint32_t record, uint32_t player, uint32_t flags, ContextPointer context) {
    constexpr int16_t kPhaseActive = 10;
    constexpr uint8_t kModeTested = 28;
    constexpr int16_t kAnimA = 584, kAnimB = 23;

    if (load<int16_t>(load<uint32_t>(context.address + kContextPhase) + kPhaseCode) != kPhaseActive) return;
    // Saved registers and the return address; the blend compare runs at this depth.
    GuestFrame frame(16);
    const auto set = [&](uint32_t bit) { store<uint32_t>(flags, load<uint32_t>(flags) | bit); };
    const auto blend_holds = [&]() {
        const uint32_t block = Player(player).team() + kAiSlotBlock;
        return static_cast<uint8_t>(call_game<uint32_t>(kBlendCompare, block, player)) != 0;
    };
    const auto team_is = [&](int8_t team) { return load<int8_t>(player + kPlayerTeamIndex) == team; };

    switch (load<uint32_t>(load<uint32_t>(record + kRecordAction))) {
        case 23: {
            if (load<uint8_t>(load<uint32_t>(context.address + kContextMode) + kModeByte) != kModeTested) return;
            const uint32_t number = load<uint32_t>(load<uint32_t>(context.address + kContextState) + kStateNumber);
            if (static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(player + kPlayerNumber))) != number) return;
            if (!blend_holds()) set(kFlagTwo);
            return;
        }
        case 625:
        case 628:
        case 570:
        case 572: {
            if (!blend_holds()) set(kFlagTwo);
            const int16_t anim = load<int16_t>(player + kPlayerAnim);
            if (anim == kAnimA || anim == kAnimB) set(kFlagFour);
            return;
        }
        case 573: set(kFlagFour); return;
        case 906:
        case 551:
            if (team_is(0)) set(kFlagTwo);
            return;
        case 574:
            if (((load<uint32_t>(player + kPlayerFlags) >> 1) & 1) != 0) set(kFlagTwo);
            return;
        case 606:
        case 487:
        case 562:
        case 575:
        case 576:
        case 560:
        case 561:
        case 581:
        case 563:
        case 564:
        case 566:
        case 636:
            set(kFlagFour);
            if (team_is(1)) set(kFlagTwo);
            return;
        default: return;
    }
}

// ai_action_field_conflict: the conflict test behind bit 4 of ai_build_entry_flag_word's flag word. Two 5-bit fields are compared: the
// player's own (bits 18..14 of word +24 of the AI record's first record) and the action's (bits 23..19 of word +24
// of the action record). Before that, unless the player's byte +13 is set, a few situations count as a conflict
// outright: an action of type 71 or above while the AI state is below 71, a set byte +23 in the side's record, an
// action of kind 20 unless the player's animation is 692, and action 615 in match phase 19. With either field 0
// there is no conflict; otherwise byte +43 or +42 of the AI record (the latter unless the state is 1), a reach
// (float +96) of the AI record's first record beyond the player's clock plus length (when that record's flag 0x20
// and byte +42 are clear), a field equal to 1, or two different fields mean one. Returns 1 for a conflict, else 0.
int32_t action_field_conflict(uint32_t record, uint32_t player, ContextPointer context) {
    constexpr uint32_t kOwnField = 0x0D05, kActionField = 0x0805;  // bitfield descriptors: offset, width
    constexpr uint32_t kFieldWord = 24;
    constexpr uint32_t kRecordOwn = 0;            // word of the AI record: its own record
    constexpr uint32_t kRecordHold = 42, kRecordForce = 43;  // signed bytes
    constexpr uint32_t kRecordState = 138;        // byte: AI state code
    constexpr uint32_t kActionKind = 16, kActionType = 17;  // bytes of the action record
    constexpr uint32_t kPlayerExempt = 13;        // signed byte: non-zero skips the outright tests
    constexpr uint32_t kContextSides = 84;        // words: per-side records
    constexpr uint32_t kSideBlocked = 23;         // signed byte of a side record
    constexpr uint32_t kOwnFlags = 25, kOwnReach = 96;  // byte and float of the AI record's own record
    constexpr uint32_t kPlayerClock = 1184, kPlayerLength = 1192;  // floats
    constexpr int32_t kTypeLimit = 71;
    constexpr uint8_t kKindChecked = 20;
    constexpr int16_t kAnimExempt = 692;
    constexpr int16_t kPhaseChecked = 19;
    constexpr uint32_t kActionChecked = 615;
    constexpr uint8_t kOwnFlagNoReach = 0x20;

    const uint32_t own = bitfield_extract_u32(load<uint32_t>(record + kRecordOwn) + kFieldWord, kOwnField);
    const uint32_t wanted = bitfield_extract_u32(load<uint32_t>(record + kRecordAction) + kFieldWord, kActionField);
    const auto action = [&] { return load<uint32_t>(record + kRecordAction); };
    if (load<int8_t>(player + kPlayerExempt) == 0) {
        if (!(load<uint8_t>(record + kRecordState) >= kTypeLimit) &&
            load<uint8_t>(action() + kActionType) >= kTypeLimit) {
            return 1;
        }
        const int32_t side = load<int8_t>(player + kPlayerSide);
        const uint32_t sideRecord = load<uint32_t>(context.address + kContextSides + 4 * static_cast<uint32_t>(side));
        if (load<int8_t>(sideRecord + kSideBlocked) != 0) return 1;
        if (load<uint8_t>(action() + kActionKind) == kKindChecked &&
            load<int16_t>(player + kPlayerAnim) != kAnimExempt) {
            return 1;
        }
        if (load<int16_t>(load<uint32_t>(context.address + kContextPhase) + kPhaseCode) == kPhaseChecked &&
            load<uint32_t>(action()) == kActionChecked) {
            return 1;
        }
    }
    const uint32_t ownField = own & 0xFF, wantedField = wanted & 0xFF;
    if (ownField == 0 || wantedField == 0) return 0;
    if (load<int8_t>(record + kRecordForce) == 1) return 1;
    if (load<int8_t>(record + kRecordHold) == 1 && load<uint8_t>(record + kRecordState) != 1) return 1;
    const uint32_t ownRecord = load<uint32_t>(record + kRecordOwn);
    if ((load<uint8_t>(ownRecord + kOwnFlags) & kOwnFlagNoReach) == 0 && load<int8_t>(record + kRecordHold) == 0) {
        const float extent = load<float>(player + kPlayerClock) + load<float>(player + kPlayerLength);
        if (load<float>(ownRecord + kOwnReach) > extent) return 1;
    }
    if (ownField == 1 || wantedField == 1) return 1;
    return wantedField == ownField ? 0 : 1;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C06AD10, ai_action_field_conflict, game::player::action_field_conflict)
VS2_GAME_FUNCTION(0x0C06AB60, ai_collect_action_flags, game::player::ai_action_flags)
