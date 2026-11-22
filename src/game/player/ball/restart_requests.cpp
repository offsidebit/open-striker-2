// Action requests recorded for a player (and, in phase 9, for the rest of its team) when a restart begins.
#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kSetActionRequest = 0x0C0B5A5A;     // ball_set_action_request(player, request, parameter, flags)
constexpr uint32_t kRequestWithBit = 0x0C0B5A7E;       // player_request_action_with_bit(player, request, param, flags)

// Request records.
constexpr uint32_t kRequestDefault = 0x0C139680;
constexpr uint32_t kRequestHome = 0x0C138F10;
constexpr uint32_t kRequestDelayed = 0x0C138D00;
constexpr uint32_t kRequestNoZone = 0x0C139700;
constexpr uint32_t kRequestOthers = 0x0C139A10;
constexpr uint32_t kRequestRotation[5] = {0x0C139680, 0x0C139740, 0x0C1396A0, 0x0C1396C0, 0x0C1396E0};
constexpr uint32_t kPendingMask = 0x0C2E6774;          // word: or of the players' request bits

// Fields of the match context (r14).
constexpr uint32_t kContextWorld = 4;                  // word: world block with a word at +14752
constexpr uint32_t kContextSides = 12;                 // word: side block (36-byte records from +36, byte at +24)
constexpr uint32_t kContextSituation = 24;             // word: record with a byte at +125 (the restart situation)
constexpr uint32_t kContextPhase = 52;                 // word: phase record with an s16 at +16
constexpr uint32_t kContextTeams = 76;                 // words: team records
constexpr uint32_t kContextPlayers = 196;              // words: player records

constexpr uint32_t kWorldRestartWord = 14752;
constexpr uint32_t kSituationByte = 125;
constexpr uint32_t kSideRecordSize = 36, kSideRecordsStart = 36, kSideActiveByte = 24;
constexpr uint32_t kPlayerTimer = 496;                 // word of the first argument's record
constexpr uint32_t kPlayerRequestBits = 508;           // u16 of the first argument's record
constexpr uint32_t kPlayerRecord = 3328;               // word: player's record
constexpr uint32_t kRecordBusy = 480;                  // word: non-zero players are skipped
constexpr uint32_t kTeamPlayers = 4;                   // 11 words per team record
constexpr uint32_t kTeamSize = 11;

constexpr int32_t kNoRestart = -2;
constexpr int16_t kPhaseWatching = 9;
constexpr uint32_t kHomeTimer = 60, kDelayedTimer = 180;
constexpr uint32_t kNoParameter = 0, kFlags = 6, kOthersParameter = 30, kOthersFlags = 3;

}  // namespace

// player_request_restart_actions @0C0B637C: records the restart's action request for `subject` (a player record): by situation byte
// 1/2 the home request with a 60 timer, 0 the default request, any other value the delayed request with a 180 timer
// (and the no-zone request when the world word is -2). A mode (1 when the side's byte at +24 is set, 2 otherwise,
// 0 for the other situations) is kept for the second part: in match phase 9 the 11 players of team `team_index`
// that are not busy get requests of their own - the rotating default requests for mode 0, a short request with
// the bit for mode 1, the common request otherwise - except that situation 3 gives everybody the common request.
// The second argument register is not read.
void player_request_restart_actions(uint32_t team_index, uint32_t /*unused*/, uint32_t subject,
                                    ContextPointer context) {
    GuestFrame frame(32);  // 6 registers, pr and the team index byte
    store<uint8_t>(frame[0], static_cast<uint8_t>(team_index));
    uint32_t mode = 0;
    const uint32_t situation = load<uint8_t>(load<uint32_t>(context.address + kContextSituation) + kSituationByte);
    const auto side_flag = [&]() {
        const uint32_t index = load<uint8_t>(frame[0]);
        return load<int8_t>(load<uint32_t>(context.address + kContextSides) + kSideRecordsStart +
                            kSideRecordSize * index + kSideActiveByte);
    };

    if (static_cast<int32_t>(load<uint32_t>(load<uint32_t>(context.address + kContextWorld) + kWorldRestartWord)) ==
        kNoRestart) {
        call_game<void>(kRequestWithBit, subject, kRequestNoZone, kNoParameter, kFlags);
    } else if (situation == 1 || situation == 2) {
        call_game<void>(kRequestWithBit, subject, kRequestHome, kNoParameter, kFlags);
        store<uint32_t>(subject + kPlayerTimer, kHomeTimer);
        mode = side_flag() != 0 ? 1 : 2;
    } else if (situation == 0) {
        call_game<void>(kSetActionRequest, subject, kRequestDefault, kNoParameter, kFlags);
    } else {
        call_game<void>(kRequestWithBit, subject, kRequestDelayed, kNoParameter, kFlags);
        store<uint32_t>(subject + kPlayerTimer, kDelayedTimer);
    }
    store<uint32_t>(kPendingMask, load<uint32_t>(kPendingMask) | load<uint16_t>(subject + kPlayerRequestBits));

    if (load<int16_t>(load<uint32_t>(context.address + kContextPhase) + 16) != kPhaseWatching) return;
    const uint32_t team_offset = 4 * static_cast<uint32_t>(load<uint8_t>(frame[0]));
    for (int32_t slot = 0; slot < static_cast<int32_t>(kTeamSize); ++slot) {
        const uint32_t team = load<uint32_t>(context.address + kContextTeams + team_offset);
        const uint32_t index = load<uint32_t>(team + kTeamPlayers + 4 * static_cast<uint32_t>(slot));
        const uint32_t record =
            load<uint32_t>(load<uint32_t>(context.address + kContextPlayers + 4 * index) + kPlayerRecord);
        if (load<uint32_t>(record + kRecordBusy) != 0) continue;
        if (situation != 3) {
            if (mode == 1) {
                call_game<void>(kRequestWithBit, record, 0u, kOthersParameter, kOthersFlags);
                continue;
            }
            if (mode == 0) {
                const int32_t rotation = game_mod(slot, 5);
                if (rotation < 0 || rotation > 4) continue;
                call_game<void>(kSetActionRequest, record, kRequestRotation[rotation], kNoParameter, kFlags);
                continue;
            }
        }
        call_game<void>(kSetActionRequest, record, kRequestOthers, kNoParameter, kFlags);
    }
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0B637C, player_request_restart_actions, game::player::player_request_restart_actions)
