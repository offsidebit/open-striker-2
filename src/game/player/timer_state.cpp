// The per-frame timer record of a player's contact state.
#include "abi.h"
#include "guest.h"
#include "player/player.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kCheckKickIdTable = 0x0C0F76DA;  // player_check_kick_id_table(record, player)

}  // namespace

// Advances the timer record `state` of `player`: counts the frame (+76), and while its flag (+4) is 1 decides from
// the team's mode byte (+23) whether the charge float (+68) keeps running. Mode 2 tests the charge against fixed
// limits or the one the match record gives (word +24, float +84) and against a tenth of the team's float +252; mode 1
// tests the team masks from the 44-byte rows at 0x0C192ED4 against the two mask words of the context (+60, +64). A
// running charge grows by 4 up to 100 unless the world has its flag (+14680), and the flag drops after 25 frames.
// player_check_kick_id_table then classifies the speed (it works on the same record) and the wait counter +80 is
// set to 60.
void player_update_timer_state(uint32_t state, uint32_t player, ContextPointer context) {
    constexpr uint32_t kPlayerTeamRecord = 3328, kPlayerId = 68, kPlayerSlotIndex = 14;
    constexpr uint32_t kStateFlag = 4, kStateCharge = 68, kStateFrames = 76, kStateWait = 80, kStateHold = 96;
    constexpr uint32_t kStateReach = 108;
    constexpr uint32_t kTeamMode = 23, kTeamReach = 252;
    constexpr uint32_t kCtxSlotRecords = 76, kCtxRows = 92, kCtxMaskA = 60, kCtxMaskB = 64;
    constexpr uint32_t kCtxRecord = 24, kRecordLimit = 84, kCtxWorld = 4, kWorldFlag = 14680;
    constexpr uint32_t kObjectKind = 16, kObjectType = 17, kSlotGate = 120, kRowSize = 44, kRowTable = 0x0C192ED4;
    constexpr uint32_t kFrameBytes = 20;
    constexpr int32_t kFrameLimit = 25;
    constexpr uint32_t kWaitFrames = 60;
    const float kOne = 1.0f, kBoundary = float_from_bits(0x41200000), kTenth = float_from_bits(0x3DCCCCCC);
    const float kStep = float_from_bits(0x40800000), kMax = float_from_bits(0x42C80000);
    const SavedMacl savedMacl;
    const MatchContext ctx(context);
    const GuestFrame frame(kFrameBytes);
    const uint32_t team = load<uint32_t>(player + kPlayerTeamRecord);
    const uint32_t object = load<uint32_t>(ctx.object_array() + 4 * static_cast<uint32_t>(
                                               static_cast<int32_t>(load<int16_t>(player + kPlayerId))));
    const uint32_t slot_index = static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(player + kPlayerSlotIndex)));
    store<uint32_t>(state + kStateFrames, load<uint32_t>(state + kStateFrames) + 1);
    uint32_t first = 0, second = 0;

    if (load<uint32_t>(state + kStateFlag) == 1) {
        const uint8_t mode = load<uint8_t>(team + kTeamMode);
        if (mode == 2) {
            store<uint8_t>(frame[0], load<uint8_t>(object + kObjectType));
            const uint32_t object_kind = load<uint8_t>(object + kObjectKind);
            const uint32_t slot = load<uint32_t>(context.address + kCtxSlotRecords + 4 * slot_index);
            if (load<uint32_t>(slot + kSlotGate) == 0) {
                first = kOne > load<float>(state + kStateCharge) ? 1 : 0;
            } else {
                const uint32_t type = load<uint8_t>(frame[0]);
                if (type == 50 || object_kind == 13 || type == 54 || object_kind == 15) {
                    const float charge = load<float>(state + kStateCharge);
                    const float limit = load<float>(load<uint32_t>(context.address + kCtxRecord) + kRecordLimit);
                    first = (!(charge > limit) || !(charge > kBoundary)) ? 1 : 0;
                } else if (load<uint32_t>(state + kStateHold) == 1 &&
                           load<float>(team + kTeamReach) * kTenth > load<float>(state + kStateCharge)) {
                    first = 0;
                    store<uint32_t>(state + kStateHold, 0);
                } else {
                    first = load<float>(state + kStateReach) > load<float>(state + kStateCharge) ? 1 : 0;
                }
            }
        } else if (mode == 1) {
            const uint32_t row_owner = load<uint32_t>(load<uint32_t>(context.address + kCtxRows + 4 * slot_index));
            const uint32_t mask = load<uint32_t>(kRowTable + multiply_32(kRowSize, row_owner));
            first = (mask & load<uint32_t>(context.address + kCtxMaskA)) != 0 ? 1 : 0;
            second = (mask & load<uint32_t>(context.address + kCtxMaskB)) != 0 ? 1 : 0;
        }
        const bool run = first == 1 || (second == 1 && load<float>(state + kStateCharge) == 0.0f);
        bool keep = false;
        if (run && load<int8_t>(load<uint32_t>(context.address + kCtxWorld) + kWorldFlag) == 0) {
            const float charge = load<float>(state + kStateCharge) + kStep;
            store<float>(state + kStateCharge, charge);
            if (load<float>(state + kStateCharge) > kMax) store<float>(state + kStateCharge, kMax);
            keep = load<int32_t>(state + kStateFrames) < kFrameLimit;
        }
        store<uint32_t>(state + kStateFlag, keep ? 1 : 0);
    }
    call_game<void>(kCheckKickIdTable, state, player);
    store<uint32_t>(state + kStateWait, kWaitFrames);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0F755C, player_update_timer_state, game::player::player_update_timer_state)
