// The mode gate of the player records.
#include "abi.h"
#include "guest.h"
#include "player/player.h"
#include "player/context.h"
#include "player/fields.h"

namespace vs2::game::player {

// Whether a record's player may act under the current match phase (the first word of the state record): always in
// phases 1 and 3, never in phases other than 0 and 2, and in phases 2 and 0 a long list of checks on the clock mode
// (+16 of the clock record), the team's markers (+776/+792/+796), the state record's flags and the record's own
// bytes decides. A last check asks the field-0x78 helper for the player's marker, 10 and 18 passing.
int32_t player_mode_gate_check(uint32_t record, ContextPointer context) {
    constexpr uint32_t kFrameBytes = 4;  // pr
    constexpr uint32_t kRecordSide = 12, kRecordOwner = 4, kRecordFlag185 = 185, kRecordMode = 23, kRecordFlag65 = 65;
    constexpr uint32_t kRecordFloat = 148, kRecordCounter = 76;
    constexpr uint32_t kTeamMarkerFirst = 776, kTeamMarkerA = 792, kTeamMarkerB = 796;
    constexpr uint32_t kClockMode = 16;
    constexpr uint32_t kStateFlag156 = 156, kStateFlag152 = 152, kStateWord204 = 204, kStateOwner = 80;
    constexpr uint32_t kWorldFlag = 14680, kWorldBallOwner = 14504;
    constexpr uint32_t kCtxByteTable = 24, kCtxWord20 = 20;
    constexpr uint32_t kNone = 0xFFFFFFFE;
    constexpr uint32_t kFieldHelper = 0x0C0E52C2;  // player_get_field78_active(player)
    const float kFloatLimit = float_from_bits(0x40A00000);  // 5.0
    const MatchContext ctx(context);
    const GuestFrame frame(kFrameBytes);
    const uint32_t team = ctx.team(load<int8_t>(record + kRecordSide));
    const uint32_t phase = load<uint32_t>(ctx.state());
    auto clock_mode = [&]() {
        return static_cast<int32_t>(load<int16_t>(context_word(context, kCtxClock) + kClockMode));
    };
    const uint32_t owner = load<uint32_t>(record + kRecordOwner);
    if (phase == 1) return 1;
    if (phase == 3) return 1;
    if (phase != 2 && phase != 0) return 0;
    if (phase == 2) {
        if (clock_mode() == 19) return 1;
        const uint32_t byte8 = load<uint8_t>(context_word(context, kCtxByteTable) + 8);
        if (byte8 != static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(record + kRecordSide)))) {
            if (load<uint32_t>(team + kTeamMarkerB) == owner) return 1;
        }
        if (byte8 == static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(record + kRecordSide)))) {
            if (load<uint32_t>(team + kTeamMarkerA) == owner) return 0;
        }
    }
    if (clock_mode() == 6) return 1;
    if (load<int8_t>(record + kRecordFlag185) == 1) {
        if (load<uint8_t>(ctx.state() + kStateFlag156) != 1) return 1;
        if (load<uint32_t>(team + kTeamMarkerFirst) != owner) return 1;
        if (load<uint32_t>(team + kTeamMarkerB) == owner) return 1;
    }
    const uint32_t mode = load<uint8_t>(record + kRecordMode);
    if (mode == 1 || mode == 2) {
        if (load<uint8_t>(record + kRecordFlag65) == 0) {
            if (load<int8_t>(ctx.world() + kWorldFlag) == 1) {
                if (load<uint32_t>(ctx.state() + kStateFlag152) == 0) return 1;
            }
        }
    }
    if (load<uint32_t>(ctx.state() + kStateWord204) == owner) return 1;
    bool useHelper = true;
    if (load<int8_t>(context_word(context, kCtxWord20) + 127) == static_cast<int8_t>(-2) &&
        load<uint32_t>(team + kTeamMarkerFirst) == owner) {
        useHelper = false;
    }
    if (useHelper) {
        const int32_t marker = static_cast<int8_t>(call_game<int32_t>(kFieldHelper, record));
        return (marker == 10 || marker == 18) ? 1 : 0;
    }
    const uint32_t world = ctx.world();
    const uint32_t state = ctx.state();
    const uint32_t ballOwner = load<uint32_t>(world + kWorldBallOwner);
    if (load<uint32_t>(state + kStateOwner) == owner) {
        if (load<int8_t>(world) != 2) return 0;
        if (ballOwner == kNone) return 0;
        if (load<int8_t>(ctx.player(static_cast<int32_t>(ballOwner)) + 13) != 0) return 0;
    }
    if (load<uint8_t>(record + kRecordFlag65) == 0) {
        if (load<float>(record + kRecordFloat) > kFloatLimit) {
            if (static_cast<int32_t>(load<uint32_t>(record + kRecordCounter)) > 4) return 1;
        }
    }
    if (load<uint32_t>(state + kStateFlag152) != 1) return 0;
    if (clock_mode() != 2) return 0;
    return 1;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0E825A, player_mode_gate_check, game::player::player_mode_gate_check)
