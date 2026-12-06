// The second half of an AI record's pose update (player_ai_update_role_pose runs ai_update_pose, then this with the
// same mode byte): the pose (+65) of the anchor angle (+52) is looked up on the map grid again, its previous value
// latched, and the frames the anchor stays on its target angle (+56) counted.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kMapCellLookupPair = 0x0C0E1684;  // map_cell_lookup_pair(angle, out byte, out word)

// The AI record.
constexpr uint32_t kAiPlayer = 0x00;     // word: the player record
constexpr uint32_t kAiClass = 23;        // u8: pose class
constexpr uint32_t kAiAnchor = 52;       // word: anchor angle
constexpr uint32_t kAiTarget = 56;       // word: target angle
constexpr uint32_t kAiLatchedTarget = 60;  // word
constexpr uint32_t kAiPose = 65;         // s8
constexpr uint32_t kAiPrevPose = 67;     // s8
constexpr uint32_t kAiChangedPose = 70;  // s8: the previous pose when it changed
constexpr uint32_t kAiStable = 76;       // word: frames on target
constexpr uint32_t kAiLastStable = 80;   // word
constexpr uint32_t kAiPoseWord = 88;     // word written by the lookup
constexpr uint32_t kAiLooked = 101;      // s8: 1 once the pose was looked up
constexpr uint32_t kAiHold = 102;        // s8

constexpr uint32_t kPlayerWord44 = 44, kPlayerSlot = 68;
constexpr uint32_t kObjectKind = 16;     // u8
constexpr uint32_t kHalfTurn = 0xFFFF8000u;  // -32768

bool turned_kind(uint32_t kind) { return kind >= 9 && kind <= 18; }

}  // namespace

// player_zone_pair_lookup @0C0E6D94.
void ai_update_role_pose_tail(uint32_t ai, uint32_t modeArgument, ContextPointer context) {
    const GuestFrame frame(12);  // r13, the return address and the mode byte (kept on the stack by the original)
    const int8_t mode = static_cast<int8_t>(modeArgument);
    const uint32_t player = load<uint32_t>(ai + kAiPlayer);
    const int32_t slot = load<int16_t>(player + kPlayerSlot);
    const uint32_t object = load<uint32_t>(MatchContext(context).object_array() + 4 * static_cast<uint32_t>(slot));
    const uint32_t anchor = load<uint32_t>(ai + kAiAnchor);
    const uint32_t angle = turned_kind(load<uint8_t>(object + kObjectKind)) ? anchor + kHalfTurn
                                                                             : anchor - load<uint32_t>(player + kPlayerWord44);
    store<int8_t>(ai + kAiPrevPose, load<int8_t>(ai + kAiPose));

    const uint8_t poseClass = load<uint8_t>(ai + kAiClass);
    bool lookUp = true;
    if (poseClass == 1 || poseClass == 2 || poseClass == 3) {
        if (load<int8_t>(ai + kAiLooked) != 1) {
            store<int8_t>(ai + kAiPose, 0);
            lookUp = false;
        }
    } else {
        store<int8_t>(ai + kAiLooked, 1);
    }
    if (lookUp) {
        call_game<void>(kMapCellLookupPair, static_cast<int32_t>(static_cast<int16_t>(angle)), ai + kAiPose, ai + kAiPoseWord);
    }

    if (load<int8_t>(ai + kAiPose) != load<int8_t>(ai + kAiPrevPose)) {
        store<int8_t>(ai + kAiChangedPose, load<int8_t>(ai + kAiPrevPose));
    }
    if (mode != 0) return;
    const bool onTarget =
        static_cast<uint16_t>(load<uint32_t>(ai + kAiAnchor)) == static_cast<uint16_t>(load<uint32_t>(ai + kAiTarget));
    if (onTarget || (load<int8_t>(ai + kAiHold) == 0 && load<int8_t>(ai + kAiLooked) == 0)) {
        store<uint32_t>(ai + kAiStable, load<uint32_t>(ai + kAiStable) + 1);
    } else {
        store<uint32_t>(ai + kAiLatchedTarget, load<uint32_t>(ai + kAiTarget));
        store<uint32_t>(ai + kAiLastStable, load<uint32_t>(ai + kAiStable));
        store<uint32_t>(ai + kAiStable, 0);
    }
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0E6D94, player_zone_pair_lookup, game::player::ai_update_role_pose_tail)
