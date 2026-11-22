// A scripted scene driven by the frame counter at 0C29E19E: players update between frames 231 and 659, at 660 the
// scene is set up, at 930 the 22 players are shuffled, ordered by (byte +17 + 1) mod 3 and placed in three rows
// (7, 8 and 7 places) with a random animation each, between 931 and 1129 the HUD sometimes shows its default fields,
// and at 1130 the teams take their formations. Every frame ends by clearing two bytes of the slot record of each
// player standing more than 3 units from the centre in x or z.
#include <cmath>
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"
#include "sh4ctx.h"

namespace vs2::game::match {
namespace {

constexpr uint32_t kUpdatePlayers = 0x0C0C1B90;      // player_update_all()
constexpr uint32_t kSceneSetup = 0x0C0C1590;         // scene_line_up_players()
constexpr uint32_t kRandFloat = 0x0C10AA1C;          // rand_float_abs() -> [0, 1]
constexpr uint32_t kSetAnimation = 0x0C0DA4E0;       // player_anim_set(player, animation, flags, a, b)
constexpr uint32_t kClearHudFields = 0x0C093476;     // hud_clear_fields(display)
constexpr uint32_t kHudDefaultFields = 0x0C0932C6;   // hud_record_set_default_fields(display)
constexpr uint32_t kDrawRows = 0x0C08F3F4;           // hud_draw_sprite_17866_rows()
constexpr uint32_t kSetStateBytes = 0x0C0C85FA;      // match_set_state_bytes(a, b, c, d)
constexpr uint32_t kSetupFormation = 0x0C0FDD30;     // team_setup_formation(side)

constexpr uint32_t kFrameCounter = 0x0C29E19E;       // u16
constexpr uint32_t kAnimations = 0x0C13A00C;         // u32 animation ids: three for the third row, ...
constexpr uint32_t kSecondRowAnimations = kAnimations + 12, kFirstRowAnimations = kAnimations + 24;

constexpr uint32_t kDisplay = 36, kTeamSides = 76, kObjects = 196;   // controller
constexpr uint32_t kSideFirst = 4, kSideLast = 44, kSideFormation = 88;   // team side record: player indices, word
constexpr uint32_t kPlayerFlags = 24, kPlayerByte13 = 13, kPlayerByte17 = 17;   // s8: tested, sort key
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144, kPlayerTargetX = 1232, kPlayerTargetY = 1236;
constexpr uint32_t kPlayerTargetZ = 1240, kPlayerMode = 1228, kPlayerY = 1140;
constexpr uint32_t kPlayerSlotRecord = 3328;
constexpr uint32_t kSlotWord200 = 200, kSlotFormation = 520, kSlotBytes740 = 740;

constexpr uint32_t kPlayers = 22;
constexpr uint32_t kFlagsKeep = 0xFFFFFE3C, kFlagsA = 0x50, kFlagsB = 0x52;
constexpr uint32_t kLineUpMode = 31;
constexpr float kHalf = 0.5f, kOne = 1.0f, kCentreRange = 3.0f;
constexpr float kSpacing = 0.7f, kTargetShift = -10.0f, kThirdRowChoices = 3.0f;

}  // namespace

// match_place_players_formation @0C0C1CB8: the shuffle table of the original's frame (22 words at +8) is used in
// place: a draw of exactly 1 picks the word after it, the return address the original saved there, which counts as
// taken.
void place_players_formation(ContextPointer context) {
    const uint32_t returnAddress = g_cpu.pr;    // pushed by the original right after its locals
    SavedCalleeSavedFloats savedFloats;         // the original saves and restores fr12..fr15
    GuestFrame frame(140);                      // six registers, fr12..fr15, pr and 96 bytes
    const uint32_t order = frame[8];
    store<uint32_t>(frame[96], returnAddress);

    const uint32_t owner = context.address;
    const auto player = [owner](uint32_t index) { return load<uint32_t>(owner + kObjects + 4 * index); };
    const auto random = [] { return call_game<float>(kRandFloat); };

    store<uint16_t>(kFrameCounter, static_cast<uint16_t>(load<int16_t>(kFrameCounter) + 1));
    {
        const uint16_t frameNumber = load<uint16_t>(kFrameCounter);
        if (frameNumber > 230 && frameNumber < 660) call_game(kUpdatePlayers);
    }
    const uint16_t frameNumber = load<uint16_t>(kFrameCounter);
    if (frameNumber == 660) {
        call_game(kSceneSetup);
    } else if (frameNumber == 930) {
        // A random order of the 22 players...
        for (uint32_t entry = 0; entry < kPlayers; ++entry) store<int32_t>(order + 4 * entry, -1);
        for (int32_t index = 0; index < static_cast<int32_t>(kPlayers); ++index) {
            uint32_t pick;
            do {
                pick = op_ftrc(random() * 22.0f);
            } while (load<int32_t>(order + 4 * pick) != -1);
            store<int32_t>(order + 4 * pick, index);
        }
        // ...bubble-sorted by (byte +17 + 1) mod 3.
        for (uint32_t pass = kPlayers; pass != 0; --pass) {
            for (uint32_t entry = order; entry < order + 4 * (kPlayers - 1); entry += 4) {
                const uint32_t a = player(load<uint32_t>(entry)), b = player(load<uint32_t>(entry + 4));
                const int32_t rankA = game_mod(load<int8_t>(a + kPlayerByte17) + 1, 3);
                const int32_t rankB = game_mod(load<int8_t>(b + kPlayerByte17) + 1, 3);
                if (rankA > rankB) {
                    const uint32_t next = load<uint32_t>(entry + 4), current = load<uint32_t>(entry);
                    store<uint32_t>(entry, next);
                    store<uint32_t>(entry + 4, current);
                }
            }
        }
        // Rows: places 0..6 at z 25 (x from -2.1), 7..14 at z 25.5 (x from -2.45), 15..21 at z 26 (x from -2.1).
        for (uint32_t place = 0; place < kPlayers; ++place) {
            const int32_t index = static_cast<int32_t>(place);
            const uint32_t body = player(load<uint32_t>(order + 4 * place));
            const auto place_at = [body](float x, float z) {
                store<uint32_t>(body + kPlayerMode, kLineUpMode);
                store<float>(body + kPlayerX, x);
                store<float>(body + kPlayerZ, z);
            };
            const auto copy_target = [body] {
                store<float>(body + kPlayerTargetX, load<float>(body + kPlayerX));
                store<float>(body + kPlayerTargetY, load<float>(body + kPlayerY));
                store<float>(body + kPlayerTargetZ, load<float>(body + kPlayerZ) + kTargetShift);
                store<uint32_t>(body + kPlayerFlags, load<uint32_t>(body + kPlayerFlags) & kFlagsKeep);
            };
            const auto set_flags = [body](bool first) {
                const uint32_t flags = load<uint32_t>(body + kPlayerFlags) | (first ? kFlagsA : kFlagsB);
                store<uint32_t>(body + kPlayerFlags, flags);
                return flags;
            };
            if (place < 7) {
                place_at(kSpacing * static_cast<float>(index) + -2.1f, 25.0f);
                uint32_t animation = 0;
                if (load<int8_t>(body + kPlayerByte13) == 0)
                    animation = 2;
                else if (kHalf > random())
                    animation = 1;
                copy_target();
                const uint32_t flags = set_flags(kHalf > random());
                call_game(kSetAnimation, body, load<uint32_t>(kFirstRowAnimations + 4 * animation), flags, kOne, kOne);
            } else if (place < 15) {
                constexpr float kSecondRowStart = -0x1.399998p+1f;    // -2.45 (0xC01CCCCC)
                place_at(kSpacing * static_cast<float>(index - 7) + kSecondRowStart, 25.5f);
                const uint32_t animation = (place == 7 || place == 14) ? 1 : 0;
                copy_target();
                const bool first = (kHalf > random() && animation == 0) || place == 14;
                const uint32_t flags = set_flags(first);
                call_game(kSetAnimation, body, load<uint32_t>(kSecondRowAnimations + 4 * animation), flags, kOne, kOne);
            } else {
                place_at(kSpacing * static_cast<float>(index - 15) + -2.1f, 26.0f);
                const uint32_t animation = op_ftrc(random() * kThirdRowChoices);
                copy_target();
                const uint32_t flags = set_flags(kHalf > random());
                call_game(kSetAnimation, body, load<uint32_t>(kAnimations + 4 * animation), flags, kOne, kOne);
            }
            store<uint32_t>(load<uint32_t>(body + kPlayerSlotRecord) + kSlotWord200, 4);
        }
    } else if (frameNumber > 930 && frameNumber < 1130) {
        constexpr float kChance = 0x1.1eb85p-4f;    // 0.07 (0x3D8F5C28)
        call_game(kClearHudFields, load<uint32_t>(owner + kDisplay));
        if (kChance > random()) {
            call_game(kHudDefaultFields, load<uint32_t>(owner + kDisplay));
            call_game(kDrawRows);
        }
    } else if (frameNumber == 1130) {
        call_game(kClearHudFields, load<uint32_t>(owner + kDisplay));
        call_game(kSetStateBytes, 1, 0, 0, 1);
        for (uint32_t team = 0; team < 2; ++team) {
            const uint32_t side = load<uint32_t>(owner + kTeamSides + 4 * team);
            call_game(kSetupFormation, side);
            for (int32_t index = load<int32_t>(side + kSideFirst); !(index > load<int32_t>(side + kSideLast));
                 ++index) {
                const uint32_t slot = load<uint32_t>(player(static_cast<uint32_t>(index)) + kPlayerSlotRecord);
                store<uint32_t>(slot + kSlotFormation, load<uint32_t>(side + kSideFormation));
            }
        }
    }

    for (uint32_t index = 0; index < kPlayers; ++index) {
        const uint32_t slot = load<uint32_t>(player(index) + kPlayerSlotRecord);
        if (std::fabs(load<float>(player(index) + kPlayerX)) > kCentreRange ||
            std::fabs(load<float>(player(index) + kPlayerZ)) > kCentreRange) {
            store<uint8_t>(slot + kSlotBytes740, 0);
            store<uint8_t>(slot + kSlotBytes740 + 1, 0);
        }
    }
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C0C1CB8, match_place_players_formation, game::match::place_players_formation)
