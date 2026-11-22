// Decision whether a player may take the ball (a kick or hand-over), reporting the request mode through a byte
//.
#include "abi.h"
#include "guest.h"
#include "player/player.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kCheckPlayer = 0x0C0BD3B8;     // ball_travel_aligned(player) -> non-zero when the player may act
constexpr uint32_t kPointInTriangle = 0x0C109AF4;  // math_point_in_triangle(px, pz, ax, az, bx, bz, cx, cz) -> 1/0
constexpr uint32_t kNotifyRecord = 0x0C0AD7DE;     // ai_record_reset_entries(record)

}  // namespace

// Returns 1 and stores a request mode in the byte `request` (1 normally, 8 or 2 in the special cases below) when the
// player may take the ball, else 0. Order of the tests: a player whose team slot matches in the match modes 14, 16 and
// 17
// always may (mode 1); then the match state's special case (word +152 = 1, byte +156 = 6, owner byte +17 set: mode 8),
// the owner's flags +103 (mode 2) and +100 (mode 1), the kinds of the player's object (17, 4, 5, 11, 12: mode 1); then
// player_ball_travel_aligned decides, or - when the context record's word +160 is above 8, the match state's slot +204 is the
// player's, the owner's byte +556 is clear, the object's byte +16 is not 1 - the player's position inside the
// triangle formed by two of the world's reference points and the owner's point (mode 2).
int32_t may_take_ball(uint32_t request, uint32_t player, ContextPointer context) {
    constexpr uint32_t kPlayerOwner = 3328, kPlayerSide = 14, kPlayerSlot = 12, kPlayerId = 68;
    constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;
    constexpr uint32_t kCtxTeams = 76, kCtxModeRecord = 52, kCtxObjects = 56, kCtxState = 8, kCtxBall = 20;
    constexpr uint32_t kCtxWorld = 4;
    constexpr uint32_t kTeamSlot = 776;
    constexpr uint32_t kModeValue = 16;
    constexpr uint32_t kStateFlag = 152, kStateCode = 156, kStateSlot = 204;
    constexpr uint32_t kOwnerFlagA = 17, kOwnerFlagB = 103, kOwnerFlagC = 100, kOwnerBlocked = 556;
    constexpr uint32_t kOwnerPointA = 524, kOwnerPointB = 528;
    constexpr uint32_t kObjectKind = 17, kObjectState = 16;
    constexpr uint32_t kBallLimit = 160;
    constexpr uint32_t kWorldRecordA = 14488, kWorldRecordB = 14492, kRecordX = 8, kRecordZ = 16;
    constexpr uint32_t kSavedBytes = 28;  // six saved registers and the return address
    constexpr uint8_t kModeTake = 1, kModeSpecial = 8, kModeNotify = 2;

    const GuestFrame frame(kSavedBytes);
    const uint32_t owner = load<uint32_t>(player + kPlayerOwner);
    const uint32_t side = static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(player + kPlayerSide)));
    const uint32_t team = load<uint32_t>(context.address + kCtxTeams + 4 * side);
    const int32_t slot = load<int8_t>(player + kPlayerSlot);
    const int32_t objectIndex = load<int16_t>(player + kPlayerId);
    const uint32_t objects = load<uint32_t>(context.address + kCtxObjects);
    const uint32_t object = load<uint32_t>(objects + 4 * static_cast<uint32_t>(objectIndex));
    const int32_t mode = load<int16_t>(load<uint32_t>(context.address + kCtxModeRecord) + kModeValue);
    const uint32_t state = load<uint32_t>(context.address + kCtxState);

    const auto accept = [&](uint8_t value) {
        store<uint8_t>(request, value);
        return 1;
    };

    if (static_cast<int32_t>(load<uint32_t>(team + kTeamSlot)) == slot) {
        const uint32_t m = static_cast<uint32_t>(mode) & 0xFF;
        if (m == 14 || m == 16 || m == 17) return accept(kModeTake);
    }
    if (load<uint32_t>(state + kStateFlag) == 1 && load<uint8_t>(state + kStateCode) == 6 &&
        load<int8_t>(owner + kOwnerFlagA) != 0) {
        return accept(kModeSpecial);
    }
    if (load<int8_t>(owner + kOwnerFlagB) == 1) return accept(kModeNotify);
    if (load<int8_t>(owner + kOwnerFlagC) == 1) return accept(kModeTake);
    const uint32_t kind = load<uint8_t>(object + kObjectKind);
    if (kind == 17 || kind == 4 || kind == 5 || kind == 11 || kind == 12) return accept(kModeTake);

    bool notify = call_game<uint32_t>(kCheckPlayer, player) != 0;
    if (!notify) {
        const uint32_t ball = load<uint32_t>(context.address + kCtxBall);
        if (!(static_cast<int32_t>(load<uint32_t>(ball + kBallLimit)) > 8)) return 0;
        if (static_cast<int32_t>(load<uint32_t>(state + kStateSlot)) != slot) return 0;
        if (load<int8_t>(owner + kOwnerBlocked) != 0) return 0;
        if (load<uint8_t>(object + kObjectState) == 1) return 0;
        const uint32_t world = load<uint32_t>(context.address + kCtxWorld);
        const uint32_t recordA = load<uint32_t>(world + kWorldRecordA);
        const uint32_t recordB = load<uint32_t>(world + kWorldRecordB);
        const int32_t inside = call_game<int32_t>(
            kPointInTriangle, load<float>(player + kPlayerX), load<float>(player + kPlayerZ),
            load<float>(owner + kOwnerPointA), load<float>(owner + kOwnerPointB), load<float>(recordB + kRecordX),
            load<float>(recordB + kRecordZ), load<float>(recordA + kRecordX), load<float>(recordA + kRecordZ));
        notify = inside == 1;
        if (!notify) return 0;
    }
    store<uint8_t>(request, kModeNotify);
    call_game<void>(kNotifyRecord, load<uint32_t>(context.address + kCtxBall));
    return 1;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0BCEC4, player_may_take_ball, game::player::may_take_ball)
