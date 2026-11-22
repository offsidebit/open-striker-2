// A pad-driven level of a player's action record: while one of the side's pad buttons is held the level (+116)
// moves toward a target level at a rate set by the AI's mode character (+766: 'S', 'R', 'M', 'P'), rising
// (state 3) or falling (state 7) and stopping at the target. Which button is held picks the target: one of the two
// levels the record keeps at +108/+112 (refreshed by sub_0c0a43e6 first), or the team's own level (+100). The pad
// masks are the 44-byte rows of the table at 0x0C192EC8 selected by the side's list word, tested against the
// context's held-buttons word. The context (r14) is the match context.
#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kRefreshTargets = 0x0C0A43E6;     // player_scan_nearest_two_sides(record, reach): refreshes the levels at +108/+112
constexpr uint32_t kSettleLevel = 0x0C0A4374;        // player_clamp_scan_window(record): settles +116 against the targets

constexpr uint32_t kPadMasks = 0x0C192EC8;           // 44-byte rows, one per value of a side's list word
constexpr uint32_t kPadMaskRow = 44;
constexpr uint32_t kMaskFirst = 32, kMaskSecond = 28, kMaskTeam = 36, kMaskTeamAlt = 40;

constexpr uint32_t kContextHeld = 60;                // word: held pad buttons
constexpr uint32_t kContextTeams = 76;               // team record per team slot
constexpr uint32_t kContextSideLists = 92;           // word per team slot: the side's list word (row index at +0)

constexpr uint32_t kRecordPlayer = 0, kRecordAi = 4;   // words
constexpr uint32_t kRecordState = 68;                // u8: 3 rising, 7 falling, 5 kept, 0 idle
constexpr uint32_t kRecordTargets = 108;             // two words: the scanned target levels
constexpr uint32_t kRecordLevel = 116;               // word

constexpr uint32_t kPlayerTeamSlot = 14;             // s8
constexpr uint32_t kPlayerObjectIndex = 68;          // s16
constexpr uint32_t kPlayerFrame = 1184, kPlayerFrameRate = 1192;   // floats

constexpr uint32_t kAiModeChar = 766;                // s8: 'S', 'R', 'M' or 'P'
constexpr uint32_t kAiModePReady = 765;                 // u8: 1 lets mode 'P' move the level
constexpr uint32_t kAiStateRecord = 628;             // the AI state record:
constexpr uint32_t kStateLatchEntry = 4;             //   word: its latched entry (id word +0)
constexpr uint32_t kStateMessage = 208;              //   u8: 1 while a message is pending
constexpr uint32_t kStateTime = 328;                 //   float

constexpr uint32_t kTeamLevel = 100;                 // s16 of the team record
constexpr uint32_t kTeamSwapTargets = 48;            // s8: 1 swaps the two scanned targets

constexpr uint8_t kModeS = 'S', kModeR = 'R', kModeM = 'M', kModeP = 'P';
constexpr int16_t kSpecialObjectS = 862, kSpecialObjectR = 688;
constexpr int32_t kRateS = 409, kRateSpecialS = 231, kRateR = 255, kRateSpecialR = 303, kRateMP = 512;
constexpr int32_t kLatchedEntryM = 691;
constexpr uint8_t kStateRising = 3, kStateFalling = 7, kStateKept = 5, kStateIdle = 0;
constexpr float kReachR = 40.0f;

// The rate at which the level moves for the AI's mode; 0 when it does not move.
int32_t level_rate(uint32_t player, uint32_t ai, uint8_t mode) {
    switch (mode) {
        case kModeS:
            return load<int16_t>(player + kPlayerObjectIndex) == kSpecialObjectS ? kRateSpecialS : kRateS;
        case kModeR:
            return load<int16_t>(player + kPlayerObjectIndex) == kSpecialObjectR ? kRateSpecialR : kRateR;
        case kModeM: {
            // Only once the player's frame is a step past the state record's time, with a message pending and the
            // latched entry being object 691.
            const uint32_t state = ai + kAiStateRecord;
            const float due = load<float>(state + kStateTime) + load<float>(player + kPlayerFrameRate);
            if (!(load<float>(player + kPlayerFrame) > due)) return 0;
            if (load<uint8_t>(state + kStateMessage) != 1) return 0;
            return load<int32_t>(load<uint32_t>(state + kStateLatchEntry)) == kLatchedEntryM ? kRateMP : 0;
        }
        case kModeP:
            return load<uint8_t>(ai + kAiModePReady) == 1 ? kRateMP : 0;
        default:
            return 0;
    }
}

}  // namespace

// player_step_pad_level @0C0A4154: one step of the pad-driven level of `record` (see the file comment), then the level is
// settled by sub_0c0a4374 (the original falls through into it). Without a held button the state goes idle unless
// it is kept (5). Mode 'S' does not move a level that is on the wrong side of the team's level.
void player_step_pad_level(uint32_t record, ContextPointer context) {
    const uint32_t ctx = context.address;
    {
        SavedMacl macl;          // pushed on entry, popped before the fall-through
        GuestFrame frame(32);    // six saved registers, pr and macl
        const uint32_t player = load<uint32_t>(record + kRecordPlayer);
        const uint32_t ai = load<uint32_t>(record + kRecordAi);
        const uint32_t teamSlot = static_cast<uint32_t>(load<int8_t>(player + kPlayerTeamSlot));
        const uint32_t team = load<uint32_t>(ctx + kContextTeams + 4 * teamSlot);
        const uint8_t mode = static_cast<uint8_t>(load<int8_t>(ai + kAiModeChar));
        const int32_t rate = level_rate(player, ai, mode);

        // The held button picks the target: 0 or 1 a scanned level, 2 the team's level.
        const uint32_t sideList = load<uint32_t>(ctx + kContextSideLists + 4 * teamSlot);
        const auto held = [&](uint32_t maskOffset) {
            const uint32_t row = kPadMasks + kPadMaskRow * load<uint32_t>(sideList);
            return (load<uint32_t>(row + maskOffset) & load<uint32_t>(ctx + kContextHeld)) != 0;
        };
        bool anyHeld = true;
        uint32_t target = 2;
        if (held(kMaskFirst)) {
            target = 0;
        } else if (held(kMaskSecond)) {
            target = 1;
        } else if (!held(kMaskTeam)) {
            anyHeld = held(kMaskTeamAlt);
        }

        if (!anyHeld) {
            if (load<uint8_t>(record + kRecordState) != kStateKept) store<uint8_t>(record + kRecordState, kStateIdle);
        } else {
            int32_t targetLevel;
            if (target == 2) {
                targetLevel = load<int16_t>(team + kTeamLevel);
            } else {
                if (load<int8_t>(team + kTeamSwapTargets) == 1) target = target == 0 ? 1 : 0;
                call_game<void>(kRefreshTargets, record, mode == kModeR ? kReachR : 0.0f);
                targetLevel = load<int32_t>(record + kRecordTargets + 4 * target);
            }
            const int32_t limit = static_cast<int32_t>(static_cast<uint32_t>(targetLevel) & 0xFFFF);
            const int32_t step = static_cast<int32_t>(static_cast<uint32_t>(rate) & 0xFFFF);
            const auto teamLevel = [&]() {
                return static_cast<int32_t>(static_cast<uint32_t>(load<int16_t>(team + kTeamLevel)) & 0xFFFF);
            };
            if (!(load<int32_t>(record + kRecordLevel) >= limit)) {
                store<uint8_t>(record + kRecordState, kStateRising);
                if (mode != kModeS || load<int32_t>(record + kRecordLevel) >= teamLevel()) {
                    const int32_t level =
                        static_cast<int32_t>(load<uint32_t>(record + kRecordLevel) + static_cast<uint32_t>(step));
                    store<int32_t>(record + kRecordLevel, level);
                    if (level > limit) store<int32_t>(record + kRecordLevel, limit);
                }
            } else {
                store<uint8_t>(record + kRecordState, kStateFalling);
                if (mode != kModeS || !(load<int32_t>(record + kRecordLevel) > teamLevel())) {
                    const int32_t level =
                        static_cast<int32_t>(load<uint32_t>(record + kRecordLevel) - static_cast<uint32_t>(step));
                    store<int32_t>(record + kRecordLevel, level);
                    if (!(level >= limit)) store<int32_t>(record + kRecordLevel, limit);
                }
            }
        }
    }
    tail_call_game<void>(kSettleLevel, record);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0A4154, player_step_pad_level, game::player::player_step_pad_level)
