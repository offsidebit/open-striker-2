// The reset of an AI state record (the block at +0x274 of an AI record) when its player returns to the default
// state: the per-action bytes and links go back to their defaults, the ball record is told when it was waiting on
// the player's side, and the action the record was in (its kind byte +138) gets its closing step - a ball action,
// a flag release, a ring restart or a sound. Most fields are only known by offset. The context (r14) is the match
// context.
#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kInitFromEntity = 0x0C06B43E;     // player_init_from_entity(record, player)
constexpr uint32_t kCheckKickIdTable = 0x0C0F76DA;   // player_check_kick_id_table(kickRecord, player)
constexpr uint32_t kClearStateFlags = 0x0C0F5824;    // player_clear_state_flags(kickRecord)
constexpr uint32_t kSyncStateFlag = 0x0C068F28;      // player_sync_state_flag(record, player)
constexpr uint32_t kReleaseModeFlag = 0x0C0702D4;    // ai_release_mode_flag(player, reload)
constexpr uint32_t kBallSetAction = 0x0C0AD808;      // ball_start_action_generic(ball, player, 1): ball action, mode 1
constexpr uint32_t kBallStartTurned = 0x0C0B039C;    // ball_start_action_turned(ball, player, 1)
constexpr uint32_t kBallSetActionB = 0x0C0B0094;     // ball_start_action_with_turn(ball, player, 1)
constexpr uint32_t kRestartRing = 0x0C067618;        // match_restart_ring_weighted(record, player, weight)
constexpr uint32_t kCloseStep = 0x0C067778;          // match_ring_restart_at_side_point(record, player, code)
constexpr uint32_t kPlaySoundB = 0x0C116052;         // snd_play_se_b(id)
constexpr uint32_t kPlaySoundA = 0x0C11603E;         // snd_play_se_a(id)
constexpr uint32_t kSetPair494 = 0x0C0DAE46;         // player_set_pair_0x494(player, a, b)

constexpr uint32_t kCameraState = 0x0C2E208C;        // word: record whose +12/+16 words take a mode and a duration
constexpr uint32_t kCameraMode = 12, kCameraDuration = 16;

// Words of the match context.
constexpr uint32_t kContextState = 8;                // match state record
constexpr uint32_t kContextOptions = 12;             // options record: 36-byte team entries from +36
constexpr uint32_t kContextKick = 16;                // kick record
constexpr uint32_t kContextBall = 20;                // ball record
constexpr uint32_t kContextControl = 24;             // match control record
constexpr uint32_t kContextPhase = 28;               // record whose byte +204 is a phase code
constexpr uint32_t kContextObjects = 56;             // table of object records per object index
constexpr uint32_t kContextControllers = 84;         // controller record per team slot

constexpr uint32_t kStateSide = 204;                 // word of the match state: a side
constexpr uint32_t kBallMode = 288;                  // u8 of the ball record
constexpr uint32_t kControlFlag76 = 76;              // word of the control record, set to 1
constexpr uint32_t kPhaseCode = 204;                 // u8 of the phase record
constexpr uint32_t kOptionsTeams = 36, kOptionsTeamSize = 36, kOptionsTeamCode = 8;   // s8 code of a team entry
constexpr uint32_t kControllerByte81 = 81;           // byte of a controller record, cleared
constexpr uint32_t kControllerRing = 36;             // word of a controller record: non-zero lets the ring restart

// The kick record.
constexpr uint32_t kKickState = 0;                   // word: 1 while waiting
constexpr uint32_t kKickPending = 4;                 // word: 0 hands the kick over to the side's player
constexpr uint32_t kKickSide = 16;                   // word: side the kick belongs to
constexpr uint32_t kKickSavedSide = 24;              // word: copy of +16
constexpr uint32_t kKickDistance = 68;               // float

// The AI state record.
constexpr uint32_t kRecordEntry = 0;                 // word: entry (id word +0, sound id word +20)
constexpr uint32_t kRecordLinked = 8;                // word: record whose byte +3 bit 7 releases the mode flag
constexpr uint32_t kRecordHeading = 32;              // word: the player's heading (low 16 bits)
constexpr uint32_t kRecordAiWord52 = 36;             // word: copy of the AI record's +52
constexpr uint32_t kRecordByte41 = 41, kRecordByte45 = 45, kRecordByte87 = 87;
constexpr uint32_t kRecordTimer = 60;                // word, copied to +120
constexpr uint32_t kRecordSlot = 68;                 // word: -1 for none
constexpr uint32_t kRecordByte83 = 83, kRecordByte88 = 88;   // copied to +119 and +124
constexpr uint32_t kRecordByte115 = 115, kRecordByte116 = 116;
constexpr uint32_t kRecordArmed = 117;               // byte, set to 1
constexpr uint32_t kRecordByte119 = 119, kRecordTimerCopy = 120, kRecordByte124 = 124;
constexpr uint32_t kRecordKind = 138;                // u8: the action the record was in
constexpr uint32_t kRecordObjectIndex = 140;         // u16
constexpr uint32_t kRecordFloat152 = 152, kRecordFloat156 = 156;
constexpr uint32_t kRecordSlot192 = 192;             // word: -1 for none
constexpr uint32_t kRecordByte197 = 197;
constexpr uint32_t kRecordFromAi = 201;              // s8: copy of the AI record's +64
constexpr uint32_t kRecordFromAiSet = 202;           // byte: 1 when +201 is non-zero
constexpr uint32_t kRecordByte203 = 203;

// The player and his AI record.
constexpr uint32_t kPlayerSide = 12;                 // s8
constexpr uint32_t kPlayerTeamSlot = 14;             // s8
constexpr uint32_t kPlayerFlags = 24;                // word: bit 12 synchronises the state flag, bit 1 picks a code
constexpr uint32_t kPlayerHeading = 44;              // word
constexpr uint32_t kPlayerObjectIndex = 68;          // s16
constexpr uint32_t kPlayerAi = 3328;                 // word: AI record
constexpr uint32_t kAiMode = 28;                     // word: 3 keeps the kick record's flags
constexpr uint32_t kAiWord52 = 52;
constexpr uint32_t kAiByte64 = 64;                   // s8
constexpr uint32_t kAiByte100 = 100, kAiByte103 = 103, kAiByte118 = 118;

constexpr uint32_t kObjectKind = 17;                 // u8 of an object record

constexpr uint32_t kFlagSyncBit = 12;
constexpr uint32_t kFlagCodeBit = 1;
constexpr uint32_t kLinkedReleaseBit = 0x80;

constexpr uint8_t kKindAwaitKick = 8;
constexpr float kKickNear = 12.0f;
constexpr uint32_t kAiModeKeep = 3;

constexpr int32_t kNoSlot = -1;
constexpr int32_t kIdKeepsRing35 = 419, kIdKeepsRing40 = 432, kIdKeepsRing45 = 443;
constexpr uint8_t kBallModeFollow = 2;
constexpr uint8_t kPhaseWithVoice = 29;
constexpr int8_t kTeamCodeWithVoice = 37;
constexpr int16_t kIdWithVoice = 480;
constexpr uint32_t kVoiceId = 150;
constexpr int16_t kIdKeepsMode = 506;
constexpr uint32_t kCameraModeShort = 2, kCameraModeLong = 4, kCameraFrames = 30;
constexpr int32_t kCameraEntryIds[] = {111, 144, 145, 146, 147, 69, 70};

}  // namespace

// player_reset_to_default @0C06B038: returns the AI state record `record` of `player` to its defaults (see the file
// comment). The ball's kick record is handed back to the player's side when it was waiting on it with nothing
// pending, or has its flags cleared when the record was in kind 8 within 12 of it. After the kind's closing step a
// linked record with bit 7 of its byte +3 releases the mode flag (unless the player's object is 506), entry ids 111,
// 144..147, 69 and 70 request a short camera move, and the player's pair at +0x494 is set to (1, 1).
void player_reset_to_default(uint32_t record, uint32_t player, ContextPointer context) {
    const uint32_t ctx = context.address;
    // Six saved registers, a saved float, the return address and the object record kept at +0.
    GuestFrame frame(36);
    const uint32_t savedObject = frame[0];

    const uint32_t ai = load<uint32_t>(player + kPlayerAi);
    const uint32_t objectIndex = load<uint16_t>(record + kRecordObjectIndex);
    store<uint32_t>(savedObject, load<uint32_t>(load<uint32_t>(ctx + kContextObjects) + 4 * objectIndex));
    store<uint8_t>(record + kRecordByte197, 0);
    store<uint8_t>(ai + kAiByte100, 0);
    store<uint8_t>(ai + kAiByte103, 0);
    store<uint8_t>(ai + kAiByte118, 0);
    call_game<void>(kInitFromEntity, record, player);

    store<int32_t>(record + kRecordSlot, kNoSlot);
    store<uint8_t>(record + kRecordArmed, 1);
    store<int8_t>(record + kRecordFromAi, load<int8_t>(ai + kAiByte64));
    store<uint8_t>(record + kRecordFromAiSet, load<int8_t>(record + kRecordFromAi) != 0 ? 1 : 0);
    store<uint32_t>(record + kRecordHeading, load<uint32_t>(player + kPlayerHeading) & 0xFFFF);
    store<uint32_t>(record + kRecordAiWord52, load<uint32_t>(ai + kAiWord52));
    store<uint8_t>(record + kRecordByte87, 0);
    store<uint8_t>(record + kRecordByte116, 0);
    store<uint8_t>(record + kRecordByte115, 0);
    store<uint8_t>(record + kRecordByte41, 0);
    store<uint8_t>(record + kRecordByte45, 0);
    store<int32_t>(record + kRecordSlot192, kNoSlot);
    store<uint32_t>(record + kRecordTimerCopy, load<uint32_t>(record + kRecordTimer));
    store<int8_t>(record + kRecordByte119, load<int8_t>(record + kRecordByte83));
    store<int8_t>(record + kRecordByte124, load<int8_t>(record + kRecordByte88));
    store<float>(record + kRecordFloat152, 0.0f);
    store<float>(record + kRecordFloat156, 0.0f);

    const uint32_t kick = load<uint32_t>(ctx + kContextKick);
    if (load<int32_t>(kick + kKickSide) == load<int8_t>(player + kPlayerSide) &&
        load<int32_t>(kick + kKickState) == 1) {
        if (load<uint32_t>(load<uint32_t>(ctx + kContextKick) + kKickPending) == 0) {
            const uint32_t pendingKick = load<uint32_t>(ctx + kContextKick);
            store<uint32_t>(pendingKick + kKickSavedSide, load<uint32_t>(pendingKick + kKickSide));
            call_game<void>(kCheckKickIdTable, load<uint32_t>(ctx + kContextKick), player);
        } else if (load<uint8_t>(record + kRecordKind) == kKindAwaitKick &&
                   kKickNear > load<float>(load<uint32_t>(ctx + kContextKick) + kKickDistance) &&
                   load<uint32_t>(ai + kAiMode) != kAiModeKeep) {
            call_game<void>(kClearStateFlags, load<uint32_t>(ctx + kContextKick));
        }
    }

    if (((load<uint32_t>(player + kPlayerFlags) >> kFlagSyncBit) & 1) != 0) {
        call_game<void>(kSyncStateFlag, record, player);
    }

    const auto keep_ring_unless = [&](int32_t keepingId) {
        if (load<int16_t>(player + kPlayerObjectIndex) == keepingId) return;
        store<uint32_t>(load<uint32_t>(ctx + kContextControl) + kControlFlag76, 1);
    };
    const auto controller = [&]() {
        const int32_t slot = load<int8_t>(player + kPlayerTeamSlot);
        return load<uint32_t>(ctx + kContextControllers + 4 * static_cast<uint32_t>(slot));
    };
    switch (load<uint8_t>(record + kRecordKind)) {
        case 35:
            keep_ring_unless(kIdKeepsRing35);
            break;
        case 40:
            keep_ring_unless(kIdKeepsRing40);
            break;
        case 45:
            keep_ring_unless(kIdKeepsRing45);
            break;
        case 14:
            if (load<int32_t>(load<uint32_t>(ctx + kContextState) + kStateSide) == load<int8_t>(player + kPlayerSide) &&
                load<uint8_t>(load<uint32_t>(ctx + kContextBall) + kBallMode) == kBallModeFollow) {
                store<uint8_t>(ai + kAiByte118, 1);
            }
            [[fallthrough]];
        case 2:
        case 3:
            if (((load<uint32_t>(player + kPlayerFlags) >> kFlagSyncBit) & 1) != 0) {
                const uint8_t kind = load<uint8_t>(load<uint32_t>(savedObject) + kObjectKind);
                if (kind == 2 || load<uint8_t>(load<uint32_t>(savedObject) + kObjectKind) == 3) {
                    call_game<void>(kReleaseModeFlag, player, 1u);
                }
            }
            break;
        case 4: case 5: case 11: case 12: case 57: case 59: case 58: case 60: case 25:
            call_game<void>(kBallSetAction, load<uint32_t>(ctx + kContextBall), player, 1u);
            break;
        case 43:
            call_game<void>(kBallStartTurned, load<uint32_t>(ctx + kContextBall), player, 1u);
            break;
        case 38:
            call_game<void>(kBallSetActionB, load<uint32_t>(ctx + kContextBall), player, 1u);
            break;
        case 78:
            store<uint8_t>(controller() + kControllerByte81, 0);
            break;
        case 80:
            if (load<uint32_t>(controller() + kControllerRing) != 0) {
                call_game<void>(kRestartRing, record, player, 1.0f);
            }
            break;
        case 82:
        case 83: {
            const uint32_t code = ((load<uint32_t>(player + kPlayerFlags) >> kFlagCodeBit) & 1) != 0 ? 6 : 8;
            call_game<void>(kCloseStep, record, player, code);
            break;
        }
        case 70: {
            store<uint32_t>(load<uint32_t>(kCameraState) + kCameraMode, kCameraModeLong);
            store<uint32_t>(load<uint32_t>(kCameraState) + kCameraDuration, kCameraFrames);
            if (load<uint8_t>(load<uint32_t>(ctx + kContextPhase) + kPhaseCode) == kPhaseWithVoice) {
                const int32_t slot = load<int8_t>(player + kPlayerTeamSlot);
                const uint32_t team = load<uint32_t>(ctx + kContextOptions) + kOptionsTeams +
                                      kOptionsTeamSize * static_cast<uint32_t>(slot);
                if (load<int8_t>(team + kOptionsTeamCode) == kTeamCodeWithVoice &&
                    load<int16_t>(player + kPlayerObjectIndex) == kIdWithVoice) {
                    call_game<void>(kPlaySoundB, kVoiceId);
                }
            }
            break;
        }
        case 16: case 56: case 55: case 34:
            call_game<void>(kPlaySoundA, load<uint32_t>(load<uint32_t>(record + kRecordEntry) + 20));
            break;
        default:
            break;
    }

    if ((load<int8_t>(load<uint32_t>(record + kRecordLinked) + 3) & kLinkedReleaseBit) != 0 &&
        load<int16_t>(player + kPlayerObjectIndex) != kIdKeepsMode) {
        call_game<void>(kReleaseModeFlag, player, 1u);
    }
    const int32_t entryId = load<int32_t>(load<uint32_t>(record + kRecordEntry));
    for (const int32_t id : kCameraEntryIds) {
        if (entryId != id) continue;
        store<uint32_t>(load<uint32_t>(kCameraState) + kCameraMode, kCameraModeShort);
        store<uint32_t>(load<uint32_t>(kCameraState) + kCameraDuration, kCameraFrames);
        break;
    }
    call_game<void>(kSetPair494, player, 1.0f, 1.0f);
    store<uint8_t>(record + kRecordByte203, 0);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C06B038, player_reset_to_default, game::player::player_reset_to_default)
