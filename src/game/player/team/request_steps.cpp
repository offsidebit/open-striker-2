// Request steps around the focus player: resetting a player into the restart state facing the pitch, the action
// request that faces the focus player, and the table request that lines the side's last player and two more up
// beside the focus player.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "math/fsca.h"
#include "player/context.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kClearFlags = 0x0C076FE4;          // player_clear_flags(record)
constexpr uint32_t kSetState = 0x0C076ED4;            // player_set_state(record, state)
constexpr uint32_t kRequestWithBit = 0x0C0B5A7E;      // player_request_action_with_bit(ai, table, a, b)
constexpr uint32_t kCollectNeighbours = 0x0C0E1816;   // player_collect_team_neighbours(count, side, flag, x, z)

constexpr uint32_t kStateFocus = 176;
constexpr uint32_t kOptionsEntries = 36, kOptionsEntrySize = 36;
constexpr uint32_t kEntryKind = 8;   // s8: 37 is special
constexpr uint32_t kEntryFlag = 24;  // s8

constexpr uint32_t kPlayerSide = 14;   // s8: 0 for the first side
constexpr uint32_t kPlayerSlot = 12;   // s8
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;
constexpr uint32_t kTeamLast = 44, kTeamReserve = 124, kTeamPlayers = 240;

constexpr uint32_t kAiBusy = 480, kAiTimer = 496, kAiPartner = 500;
constexpr uint32_t kAiTargetX = 512, kAiTargetZ = 516, kAiTargetHeading = 520;
constexpr uint32_t kBusyBits = 34;

constexpr uint32_t kSideReady = 0x0C2C023C;  // one word per side: 1 when ready

uint32_t ai_of(uint32_t player) { return load<uint32_t>(player + Player::kTeamPointer); }

}  // namespace

// player_reset_state_step @0C0B9DEA: clears the record's flags, marks +93, and by the focus player's options entry
// flag sets +205 to 5 or 6 and the heading (+96, +200) to face the pitch for the focus player's side, moves the
// position x (+24 from +0) by the heading's sine and z (+32 from +8) by its cosine, then sets state 16.
void reset_state_step(uint32_t record, ContextPointer context) {
    // r13, r12, pr and 20 bytes of locals.
    const GuestFrame frame(32);
    const MatchContext ctx(context);
    const uint32_t focus = ctx.player(load<int32_t>(ctx.state() + kStateFocus));
    call_game(kClearFlags, record);
    store<uint8_t>(record + 93, 1);
    const uint32_t entry = context_word(context, kCtxOptions) + kOptionsEntries +
                           kOptionsEntrySize * signed_index(load<int8_t>(focus + kPlayerSide));
    uint32_t angle;
    if (load<int8_t>(entry + kEntryFlag) != 0) {
        store<uint8_t>(record + 205, 5);
        angle = load<int8_t>(focus + kPlayerSide) == 0 ? 47104 : 18432;
    } else {
        store<uint8_t>(record + 205, 6);
        angle = load<int8_t>(focus + kPlayerSide) == 0 ? 49152 : 16384;
    }
    angle &= 0xFFFF;
    store<uint32_t>(record + 96, angle);
    store<uint32_t>(record + 200, angle);
    const math::SineCosine first = math::fsca_sin_cos(angle);
    store<uint32_t>(frame[0], angle);
    store<float>(frame[8], first.sin);
    store<float>(frame[16], first.cos);
    store<float>(record + 24, load<float>(record) + load<float>(frame[8]));
    const math::SineCosine second = math::fsca_sin_cos(load<uint32_t>(frame[0]));
    store<float>(frame[12], second.sin);
    store<float>(frame[4], second.cos);
    store<float>(record + 32, load<float>(record + 8) + load<float>(frame[4]));
    call_game(kSetState, record, 16);
}

// player_request_action_bit_step @0C0B5AA8: gives the player's AI the facing request (26, 13) - the table 0C139010
// when its slot is the focus AI's partner, else 0C139440 -, busy bits 34, the timer 100 and the target (x, z) with the
// heading towards the focus player.
void request_action_bit_step(uint32_t /*unused*/, uint32_t player, float x, float z, ContextPointer context) {
    // r13, r12, r11, pr and 16 bytes of locals.
    const GuestFrame frame(32);
    const MatchContext ctx(context);
    store<float>(frame[4], x);
    store<float>(frame[0], z);
    const uint32_t ai = ai_of(player);
    const uint32_t focus = ctx.player(load<int32_t>(ctx.state() + kStateFocus));
    store<uint32_t>(frame[12], ai_of(focus));
    const float dz = load<float>(focus + kPlayerZ) - load<float>(player + kPlayerZ);
    const float dx = load<float>(focus + kPlayerX) - load<float>(player + kPlayerX);
    store<int16_t>(frame[8], static_cast<int16_t>(context_angle(context, dx, dz)));
    const bool partner = load<int8_t>(player + kPlayerSlot) == load<int32_t>(load<uint32_t>(frame[12]) + kAiPartner);
    call_game(kRequestWithBit, ai, partner ? 0x0C139010u : 0x0C139440u, 26, 13);
    store<uint32_t>(ai + kAiBusy, load<uint32_t>(ai + kAiBusy) | kBusyBits);
    store<int32_t>(ai + kAiTimer, 100);
    store<float>(ai + kAiTargetX, load<float>(frame[4]));
    store<float>(ai + kAiTargetZ, load<float>(frame[0]));
    store<uint32_t>(ai + kAiTargetHeading, load<uint16_t>(frame[8]));
}

// player_request_table_action_step @0C0B97AA: when the side's options entry is of kind 37, the side is ready
// (0C2C023C) and the focus player is not the side's last player, that last player gets the request 0C138EE0 and
// lines up 1.5 behind and 1 to the side of the focus player; then the side's neighbours around the focus player are
// collected and the first two others (neither the focus nor the last player) line up beside the focus player 0.3
// either way (requests 0C138F70 and 0C138F90).
void request_table_action_step(uint32_t side, ContextPointer context) {
    // r8..r13, fr15, pr and 12 bytes of locals.
    const GuestFrame frame(48);
    const MatchContext ctx(context);
    const uint32_t sideOffset = 4 * (side & 0xFF);
    const uint32_t team = load<uint32_t>(context.address + kCtxTeams + sideOffset);
    store<uint32_t>(frame[0], team);
    const int32_t last = load<int32_t>(team + kTeamLast);
    const uint32_t lastAi = ai_of(ctx.player(last));
    const uint32_t focus = ctx.player(load<int32_t>(ctx.state() + kStateFocus));
    const bool firstSide = load<int8_t>(focus + kPlayerSide) == 0;
    const float behind = firstSide ? -1.5f : 1.5f;
    store<int32_t>(frame[4], -static_cast<int32_t>(load<int8_t>(team + kTeamReserve)) + 10);
    const uint32_t entry =
        context_word(context, kCtxOptions) + kOptionsEntries + kOptionsEntrySize * (side & 0xFF);
    if (load<int8_t>(entry + kEntryKind) != 37) return;
    if (load<int32_t>(kSideReady + sideOffset) != 1) return;
    if (load<int32_t>(ctx.state() + kStateFocus) == last) return;

    const auto heading = [&] { return load<int8_t>(focus + kPlayerSide) == 0 ? 1280u : 64000u; };
    call_game(kRequestWithBit, lastAi, 0x0C138EE0u, 26, 6);
    store<float>(lastAi + kAiTargetX, load<float>(focus + kPlayerX) + behind);
    store<float>(lastAi + kAiTargetZ, load<float>(focus + kPlayerZ) + -1.0f);
    store<uint32_t>(lastAi + kAiTargetHeading, heading());
    store<uint32_t>(lastAi + kAiBusy, load<uint32_t>(lastAi + kAiBusy) | kBusyBits);
    call_game(kCollectNeighbours, load<int32_t>(frame[4]), side, 1, load<float>(focus + kPlayerX),
              load<float>(focus + kPlayerZ), context);

    store<uint32_t>(frame[8], team + kTeamPlayers);
    int32_t left = 2;
    for (int32_t i = 0; i < load<int32_t>(frame[4]); ++i) {
        loop_back_edge(0x0C0B98C4);
        const uint32_t cursor = load<uint32_t>(frame[8]);
        store<uint32_t>(frame[8], cursor + 4);
        const int32_t number = load<int32_t>(cursor);
        if (number == load<int32_t>(ctx.state() + kStateFocus) || number == last) continue;
        const uint32_t ai = ai_of(ctx.player(number));
        call_game(kRequestWithBit, ai, left == 2 ? 0x0C138F70u : 0x0C138F90u, 26, 6);
        const float lineX = load<float>(focus + kPlayerX) + behind;
        // -0.3 / 0.3 as the game stores them (0xBE999999 / 0x3E999999).
        const float offset = left == 2 ? -0x1.333332p-2f : 0x1.333332p-2f;
        store<float>(ai + kAiTargetX, lineX + offset);
        store<float>(ai + kAiTargetZ, load<float>(focus + kPlayerZ));
        store<uint32_t>(ai + kAiTargetHeading, heading());
        --left;
        store<uint32_t>(ai + kAiBusy, load<uint32_t>(ai + kAiBusy) | kBusyBits);
        if (left == 0) return;
    }
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0B9DEA, player_reset_state_step, game::player::reset_state_step)
VS2_GAME_FUNCTION(0x0C0B5AA8, player_request_action_bit_step, game::player::request_action_bit_step)
VS2_GAME_FUNCTION(0x0C0B97AA, player_request_table_action_step, game::player::request_table_action_step)
