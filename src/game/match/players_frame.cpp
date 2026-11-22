// The per-frame player pass of the match (match_players_frame_update): refreshes the 22 player records' visibility in
// an order set by their kind, then draws the extras each side's slot role asks for, the display's player extras, and
// the teams' appearance.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"
#include "match_record.h"
#include "sh4ctx.h"

namespace vs2::game::match {
namespace {

constexpr uint32_t kCameraFraming = 0x0C0E0660;      // camera_update_framing()
constexpr uint32_t kUpdateVisibility = 0x0C0E0AC8;   // player_update_visibility(player)
constexpr uint32_t kRefreshNow = 0x0C0DDACC;         // model_draw_players_b(player): the immediate refresh
constexpr uint32_t kRefreshDeferred = 0x0C0DD6AC;    // model_draw_players_a(player): the refresh of the ordered pass
constexpr uint32_t kSlotRoleByte = 0x0C0952CC;       // player_slot_role_byte(side) -> s8 role
constexpr uint32_t kRoleExtra = 0x0C0DC934;          // 0C0DC934(player, value, scale)
constexpr uint32_t kRoleSprite = 0x0C0DC740;         // player_draw_role_marker(player, kind, index, a, b, c, d)
constexpr uint32_t kRoleGroup = 0x0C08CE3E;          // sub_0c08ce3e(player, side)
constexpr uint32_t kDisplayExtra = 0x0C0DCA44;       // 0C0DCA44(player, x, y)
constexpr uint32_t kTeamAppearance = 0x0C095324;     // player_refresh_team_appearance()
constexpr uint32_t kTeamExtras = 0x0C08CF2A;         // hud_draw_slot_models_scaled()

constexpr uint32_t kWord2855C8 = 0x0C2855C8;         // u32 cleared each frame
constexpr uint32_t kVisibilityFlag = 0x0C2C0250;     // u32 cleared each frame and before each refresh in mode 1
constexpr uint32_t kPauseWord = 0x0C2D82B0;          // s16, non-zero while paused
constexpr uint32_t kFrameTicker = 0x0C2E46F7;        // u8 counted while not paused

// Per-role entries: 2 bytes (+0 enabled when 1, +1 group), 16-byte group members (+0 s8 count - 1 in the first,
// +1 s8 player of the side, +4 kind, +8 / +12 floats), 8-byte display offsets (two floats).
constexpr uint32_t kRoleTable = 0x0C12E988;
constexpr uint32_t kRoleGroups = 0x0C12E9D4;
constexpr uint32_t kDisplayOffsets = 0x0C12EA74;
constexpr int32_t kLastRole = 37;                    // the highest role; 37 itself has its own extras
constexpr int32_t kRolePartner8 = 8, kRolePartner7 = 7;

constexpr uint32_t kPlayers = 196;                   // context: the 22 player record pointers
constexpr uint32_t kPlayerCount = 22;
constexpr uint32_t kPlayersPerSide = 11;
constexpr uint32_t kPlayerStride = 4096;             // the player records follow each other
constexpr uint32_t kPlayerActive = 0;                // player: u32, 0 for an unused record
constexpr uint32_t kPlayerValue15 = 15;              // player: s8 handed to 0C0DC934
constexpr uint32_t kPlayerKind = 20;                 // player: s8 kind (4 counts as 3)
constexpr uint32_t kPlayerFlags83 = 83;              // player: s8, bit 2 defers the refresh
constexpr uint32_t kPlayerPendingA = 3772, kPlayerPendingB = 3773;  // player: s8 refresh requests
constexpr uint32_t kDisplay = 36;                    // context: display record (+2, +3 bytes)

constexpr uint32_t kOrderRows = 4;                   // kinds 0..3
constexpr uint32_t kOrderWords = kOrderRows * kPlayerCount;

}  // namespace

// match_players_frame_update @0C08D21E. The frame holds a counter (+0), a cursor (+4), the 4 x 22 order table (-1 for
// "not deferred", +8..+359) and the two sides' roles (+360, +364), as in the original. A player with a refresh request
// (and bit 2 of +83 clear) is refreshed at once; the others are marked in the row of their kind and refreshed
// afterwards, row by row. The original keeps four floats in fr12..fr15 (restored on exit; no callee reads them), passed
// here as constants. MACL is saved across the function, as in the original.
void update_players_frame(ContextPointer context) {
    constexpr float kScaleNormal = 0x1.47ae14p+0f;     // 1.28
    constexpr float kScaleLarge = 0x1.7ae146p+0f;      // 1.48 (bits 0x3FBD70A3)
    constexpr float kRole7A = -0x1.18d25ep-4f;         // -0.06856
    constexpr float kRole7C = 0x1.1e2046p-3f;          // 0.13971
    constexpr float kRole7D = 0x1.999998p-2f;          // 0.4 (bits 0x3ECCCCCC)
    constexpr uint32_t kRole7Kind = 3163;
    constexpr int16_t kModeOne = 1, kStage9 = 9;
    constexpr uint8_t kRecordBigScale = 2;
    const MatchContext match(context);
    const uint32_t firstPlayer = context.address + kPlayers;
    const auto clear_in_mode_one = [&] {
        if (load<int16_t>(match.match_state() + 4) == kModeOne) store<uint32_t>(kVisibilityFlag, 0);
    };

    SavedMacl macl;           // pushed on entry, popped on exit
    GuestFrame frame(416);    // six saved registers, four floats, pr, macl and 368 bytes of locals
    const uint32_t counter = frame[0], cursor = frame[4], order = frame[8], roles = frame[360];
    store<uint32_t>(kWord2855C8, 0);
    store<uint32_t>(kVisibilityFlag, 0);
    store<uint32_t>(cursor, order);
    for (uint32_t word = 0; word < kOrderWords; ++word) store<int32_t>(order + 4 * word, -1);
    call_game(kCameraFraming);

    uint32_t player = load<uint32_t>(firstPlayer);
    store<uint32_t>(counter, 0);
    for (;;) {
        const int8_t kind = load<int8_t>(player + kPlayerKind);
        const uint32_t row = kind == 4 ? 3u : static_cast<uint32_t>(kind);
        if (load<uint32_t>(player + kPlayerActive) != 0) {
            const bool deferred = (load<int8_t>(player + kPlayerFlags83) & 4) != 0 ||
                                  (load<int8_t>(player + kPlayerPendingA) == 0 &&
                                   load<int8_t>(player + kPlayerPendingB) == 0);
            if (deferred) {
                const uint32_t slot = multiply_32(kPlayerCount, row) + load<uint32_t>(counter);
                store<uint32_t>(order + 4 * slot, 1);
            } else {
                call_game(kRefreshNow, player);
                store<uint8_t>(player + kPlayerPendingA, 0);
                store<uint8_t>(player + kPlayerPendingB, 0);
                clear_in_mode_one();
                call_game(kUpdateVisibility, player);
            }
        }
        const int32_t next = load<int32_t>(counter) + 1;
        player += kPlayerStride;
        store<int32_t>(counter, next);
        if (next >= static_cast<int32_t>(kPlayerCount)) break;
    }

    player = load<uint32_t>(firstPlayer);
    store<uint32_t>(counter, kOrderWords);
    for (;;) {
        const uint32_t entry = load<uint32_t>(cursor);
        store<uint32_t>(cursor, entry + 4);
        if (load<int32_t>(entry) > 0) {
            call_game(kRefreshDeferred, player);
            clear_in_mode_one();
            call_game(kUpdateVisibility, player);
        }
        player += kPlayerStride;
        if (game_mod(load<int32_t>(counter), kPlayerCount) == 1) player = load<uint32_t>(firstPlayer);
        const int32_t left = load<int32_t>(counter) - 1;
        store<int32_t>(counter, left);
        if (left <= 0) break;
    }

    if (load<int16_t>(kPauseWord) == 0) {
        store<int8_t>(kFrameTicker, static_cast<int8_t>(load<int8_t>(kFrameTicker) + 1));
    }
    store<int32_t>(roles, static_cast<int8_t>(call_game<uint32_t>(kSlotRoleByte, 0u)));
    store<int32_t>(roles + 4, static_cast<int8_t>(call_game<uint32_t>(kSlotRoleByte, 1u)));

    // The extras of each side's role (sprite indices counted across both sides).
    uint32_t spriteIndex = 0;
    for (uint32_t side = 0; side < 2; ++side) {
        const uint32_t roleWord = roles + 4 * side;
        if (load<int32_t>(roleWord) > kLastRole) continue;
        if (load<int8_t>(kRoleTable + 2 * load<uint32_t>(roleWord)) != 1) continue;
        const uint32_t sideBase = multiply_32(kPlayersPerSide, side);
        if (load<int32_t>(roleWord) == kLastRole) {
            const uint32_t keeper = load<uint32_t>(firstPlayer + 4 * (sideBase + 2));
            if (load<uint32_t>(keeper + kPlayerActive) == 0) continue;
            const int32_t partner = load<int32_t>(roles + 4 * (side ^ 1));
            if (partner == kRolePartner8) {
                float scale = kScaleNormal;
                if (load<uint8_t>(load<uint32_t>(context.address + 0x0C) + 9) == kRecordBigScale ||
                    load<int16_t>(match.match_state() + 16) == kStage9) {
                    scale = kScaleLarge;
                }
                call_game(kRoleExtra, keeper, static_cast<int32_t>(load<int8_t>(keeper + kPlayerValue15)), scale);
            } else if (partner == kRolePartner7) {
                call_game(kRoleSprite, keeper, kRole7Kind, spriteIndex, kRole7A, 0.0f, kRole7C, kRole7D);
                ++spriteIndex;
            }
        } else if (load<int32_t>(roleWord) == kRolePartner8) {
            const uint32_t member = load<uint32_t>(firstPlayer + 4 * (sideBase + 9));
            if (load<uint32_t>(member + kPlayerActive) == 0) continue;
            call_game(kRoleGroup, member, side);
        } else {
            const uint32_t group = load<int8_t>(kRoleTable + 2 * load<uint32_t>(roleWord) + 1);
            uint32_t entry = kRoleGroups + 16 * group;
            store<int32_t>(counter, load<int8_t>(entry));
            int32_t left;
            do {
                const uint32_t index = static_cast<uint32_t>(load<int8_t>(entry + 1)) + sideBase;
                const uint32_t member = load<uint32_t>(firstPlayer + 4 * index);
                if (load<uint32_t>(member + kPlayerActive) != 0) {
                    call_game(kRoleSprite, member, load<uint32_t>(entry + 4), spriteIndex, load<float>(entry + 8),
                              0.0f, load<float>(entry + 12), 0.0f);
                    ++spriteIndex;
                }
                left = load<int32_t>(counter);
                store<int32_t>(counter, left - 1);
                entry += 16;
            } while (left != 0);
        }
    }

    // The display's extra on the first player of a side (display bytes +3 / +2: 5 / 0 for side 0, 4 / 1 for 1).
    const auto display_extra = [&](uint32_t member, uint32_t side) {
        const uint32_t role = call_game<uint32_t>(kSlotRoleByte, side);
        const int8_t roleByte = static_cast<int8_t>(role);
        const int8_t shown = roleByte < 0 || roleByte > kLastRole ? 0 : roleByte;
        const uint32_t offsets = kDisplayOffsets + 8 * static_cast<uint32_t>(static_cast<int32_t>(shown));
        store<uint32_t>(counter, offsets);
        call_game(kDisplayExtra, member, load<float>(offsets), load<float>(offsets + 4));
    };
    const uint32_t display = load<uint32_t>(context.address + kDisplay);
    if (load<uint8_t>(display + 3) == 5 && load<int8_t>(display + 2) == 0) {
        const uint32_t member = load<uint32_t>(firstPlayer);
        if (load<uint32_t>(member + kPlayerActive) != 0) display_extra(member, 0);
    } else if (const uint32_t again = load<uint32_t>(context.address + kDisplay);
               load<uint8_t>(again + 3) == 4 && load<uint8_t>(again + 2) == 1) {
        const uint32_t member = load<uint32_t>(firstPlayer + 4 * kPlayersPerSide);
        if (load<uint32_t>(member + kPlayerActive) != 0) display_extra(member, 1);
    }

    call_game(kTeamAppearance);
    call_game(kTeamExtras);
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C08D21E, match_players_frame_update, game::match::update_players_frame)
