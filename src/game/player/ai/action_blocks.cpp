// Choice of the parameter blocks for an AI action (called by the per-player AI step sub_0c05ac48). The blocks are
// constant records in the game's data (0C12B7A8...0C12BA84); which game situation each one describes has not been
// established, so they are named by the case that selects them.
#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

// Parameter blocks.
constexpr uint32_t kBlockDefault = 0x0C12B7C0;
constexpr uint32_t kBlockKind7Allowed = 0x0C12B7A8;
constexpr uint32_t kBlockMode1Kind1 = 0x0C12B808;
constexpr uint32_t kBlockMode1Kind2 = 0x0C12B844;
constexpr uint32_t kBlockMode1Kind3 = 0x0C12B88C, kBlockMode1Kind3Second = 0x0C12BA3C;
constexpr uint32_t kBlockKind7 = 0x0C12B964;
constexpr uint32_t kBlockKind1 = 0x0C12B988;
constexpr uint32_t kBlockKind2 = 0x0C12B9A0;
constexpr uint32_t kBlockKind3 = 0x0C12B9DC, kBlockKind3Second = 0x0C12BA84;

// Player and AI record fields.
constexpr uint32_t kPlayerAi = 3328;    // word: the AI record
constexpr uint32_t kPlayerSide = 12;    // s8
constexpr uint32_t kAiStoredCode = 24;  // byte: receives the code argument when no block applies

// Match context.
constexpr uint32_t kContextWorld = 4;         // word: world record
constexpr uint32_t kContextMatch = 8;         // word: match record
constexpr uint32_t kContextBall = 20;         // word: record whose byte +125 is a ball state
constexpr uint32_t kWorldKind7Gate = 14680;   // s8: zero always allows the kind-7 block
constexpr uint32_t kMatchSide = 204;          // word compared with the player's side
constexpr uint32_t kBallState = 125;          // u8: 0..3 allow the kind-7 block

}  // namespace

// ai_select_action_blocks: writes the first (and, for kind 3, the second) parameter block for (mode, kind) into `blocks` and
// returns a case number. Mode and kind are bytes of the fifth and sixth (stack) arguments, `code` the byte of the
// seventh. The second block word is cleared first.
//  - mode 1: kind 1, 2, 3 give cases 3, 4, 5; kind 7 gives case 1 (block "kind 7 allowed") when the world's gate byte
//    is 0, or the match side equals the player's side and the ball state is 0..3 - otherwise, and for any other kind,
//    case 2 with the default block;
//  - any other mode: kind 7, 1, 2, 3 give cases 6..9; any other kind writes nothing to `blocks`, stores `code` in
//    the AI record and `value` at `out`, and returns 0.
int32_t select_action_blocks(uint32_t out, uint32_t player, uint32_t value, uint32_t blocks, ContextPointer context) {
    constexpr uint32_t kModeOne = 1;
    const uint32_t ai = load<uint32_t>(player + kPlayerAi);
    const uint32_t ballState = load<uint8_t>(load<uint32_t>(context.address + kContextBall) + kBallState);
    store<uint32_t>(blocks + 4, 0);
    const uint32_t kind = stack_argument<uint32_t>(1) & 0xFF;
    const uint32_t mode = stack_argument<uint32_t>(0) & 0xFF;
    if (mode == kModeOne) {
        switch (kind) {
            case 1:
                store<uint32_t>(blocks, kBlockMode1Kind1);
                return 3;
            case 2:
                store<uint32_t>(blocks, kBlockMode1Kind2);
                return 4;
            case 3:
                store<uint32_t>(blocks, kBlockMode1Kind3);
                store<uint32_t>(blocks + 4, kBlockMode1Kind3Second);
                return 5;
            case 7: {
                bool allowed = true;
                if (load<int8_t>(load<uint32_t>(context.address + kContextWorld) + kWorldKind7Gate) != 0) {
                    const uint32_t match = load<uint32_t>(context.address + kContextMatch);
                    const int32_t side = load<int8_t>(player + kPlayerSide);
                    if (load<uint32_t>(match + kMatchSide) != static_cast<uint32_t>(side)) {
                        allowed = false;
                    } else {
                        allowed = ballState == 0 || ballState == 1 || ballState == 2 || ballState == 3;
                    }
                }
                if (allowed) {
                    store<uint32_t>(blocks, kBlockKind7Allowed);
                    return 1;
                }
                break;
            }
            default:
                break;
        }
        store<uint32_t>(blocks, kBlockDefault);
        return 2;
    }
    switch (kind) {
        case 7:
            store<uint32_t>(blocks, kBlockKind7);
            return 6;
        case 1:
            store<uint32_t>(blocks, kBlockKind1);
            return 7;
        case 2:
            store<uint32_t>(blocks, kBlockKind2);
            return 8;
        case 3:
            store<uint32_t>(blocks, kBlockKind3);
            store<uint32_t>(blocks + 4, kBlockKind3Second);
            return 9;
        default:
            store<uint8_t>(ai + kAiStoredCode, static_cast<uint8_t>(stack_argument<uint32_t>(2)));
            store<uint32_t>(out, value);
            return 0;
    }
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C05B8DA, ai_select_action_blocks, game::player::select_action_blocks)
