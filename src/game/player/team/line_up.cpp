// The line-up of the scripted scene (set up at its frame 660): both teams' players, ordered by ascending level score
// (team_rank_players_by_level), stand in one line at z = 30 (a small random spread), team 0 on the negative x side and
// team 1 on the positive one, 0.7 apart, the highest score nearest the centre. Each gets a standing animation by the
// class of its kind byte (+16) and a roll; class 2 players also get a body-part value from the table 0C13A108 for the
// pair (their byte +17, the next-ranked team-mate's) and a held animation (926 in slots 0 and 10, else 925;
// team 0's slot 0 and team 1's slot 10 mirrored).
#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kRankPlayers = 0x0C0C13D8;    // team_rank_players_by_level(&ids, &scores)
constexpr uint32_t kRandomAbs = 0x0C10AA1C;      // rand_float_abs() -> 0..1
constexpr uint32_t kSetAnimation = 0x0C0DA4E0;   // player_anim_set(player, anim, flags, rate, frame)
constexpr uint32_t kSetPartValues = 0x0C0DAE1E;  // player_set_part_values(player, mask, a, b, value; c on the stack)

// Saved r8..r13, fr12..fr15, pr and MACL, plus 184 bytes of locals (the ranked id lists among them).
constexpr uint32_t kFrameBytes = 6 * 4 + 4 * 4 + 4 + 4 + 184;
constexpr uint32_t kRankedIds = 96;   // two rows of 11 player ids (44 bytes each)
constexpr uint32_t kRankScores = 8;
constexpr uint32_t kRowBytes = 44;
constexpr int32_t kPlayersPerTeam = 11, kPlayers = 22;

constexpr uint32_t kCtxPlayers = 196;

// Player record fields set here.
constexpr uint32_t kPlayerActive = 0;      // word
constexpr uint32_t kPlayerFlags = 24;      // word
constexpr uint32_t kPlayerHeading = 44;    // word
constexpr uint32_t kPlayerKind = 16;       // s8
constexpr uint32_t kPlayerGroup = 13;      // s8
constexpr uint32_t kPlayerPartRow = 17;    // s8: row (and column) of the part value table
constexpr uint32_t kPlayerX = 1136, kPlayerY = 1140, kPlayerZ = 1144;
constexpr uint32_t kPlayerTimer = 1228;    // word
constexpr uint32_t kPlayerTimerValue = 1232;  // float
constexpr uint32_t kPlayerRangeA = 1236, kPlayerRangeB = 1240;  // floats
constexpr uint32_t kFlagsCleared = ~5u;    // bits 0 and 2 cleared ...
constexpr uint32_t kFlagsSet = 0x100;      // ... bit 8 set
constexpr uint32_t kFlagMirror = 0x2, kFlagHold = 0x8;

constexpr uint32_t kPartTable = 0x0C13A108, kPartRowSize = 12;  // floats
constexpr uint32_t kPartMaskTeam0 = 0x08000000, kPartMaskTeam1 = 0x10000000;
constexpr uint32_t kPartStackValue = 65535;

// Class of a kind byte (0..37; anything else, negative kinds included, is class 3).
constexpr uint8_t kKindClasses[38] = {0, 0, 0, 0, 0, 0, 0, 2, 1, 1, 0, 0, 1, 2, 1, 0, 1, 0, 2,
                                      0, 1, 1, 3, 0, 1, 1, 0, 1, 0, 2, 0, 0, 0, 0, 0, 0, 0, 3};

constexpr float kSpacing = 0.7f;                  // 0x3F333333
constexpr float kSpreadOffset = -0x1.999998p-5f;  // -0.05 (0xBD4CCCCC)
constexpr float kSpread = 0x1.999998p-4f;         // 0.1 (0x3DCCCCCC)
constexpr float kLineZ = 30.0f;
constexpr float kThird = 0x1.555554p-2f;          // 1/3 (0x3EAAAAAA)
constexpr float kTwoThirds = 0x1.555554p-1f;      // 2/3 (0x3F2AAAAA)
constexpr float kHoldFrame = 0x1.0624dcp-10f;     // 0.001 (0x3A83126E)
constexpr uint32_t kTimerStart = 31;
constexpr float kRangeA = 10.0f, kRangeB = 50.0f;

// Standing animations: [class][roll band] for rolls above 1/3, above 2/3 (never, after the first test) and below.
constexpr uint32_t kAnimClass0[3] = {877, 920, 922};
constexpr uint32_t kAnimClass1[3] = {876, 921, 923};
constexpr uint32_t kAnimClass3[3] = {924, 927, 928};
constexpr uint32_t kAnimGroup8 = 876;           // class 0 players of kind 0 in group 8
constexpr uint32_t kAnimEnd = 926, kAnimInner = 925;  // class 2: slots 0 and 10, the others

uint32_t pick(const uint32_t (&anims)[3], float roll) {
    if (roll > kThird) return anims[0];
    if (roll > kTwoThirds) return anims[1];
    return anims[2];
}

uint32_t ranked_player(ContextPointer context, uint32_t rowAddress, uint32_t slot) {
    return load<uint32_t>(context.address + kCtxPlayers + 4 * load<uint32_t>(rowAddress + 4 * slot));
}

}  // namespace

// scene_line_up_players @0C0C1590 (no arguments; called by the scripted scene at its frame 660).
void scene_line_up_players(ContextPointer context) {
    // The original saves MACL around its row multiplies (mul.l), and fr12..fr15 / r8..r13 as usual.
    const SavedMacl savedMacl;
    const GuestFrame frame(kFrameBytes);
    call_game<void>(kRankPlayers, frame[kRankedIds], frame[kRankScores]);

    for (int32_t index = 0; index < kPlayers; ++index) {
        const int32_t team = game_div(index, kPlayersPerTeam);
        const int32_t slot = game_mod(index, kPlayersPerTeam);
        const uint32_t row = frame[kRankedIds] + multiply_32(kRowBytes, static_cast<uint32_t>(team));
        const uint32_t player = ranked_player(context, row, static_cast<uint32_t>(slot));

        store<uint32_t>(player + kPlayerActive, 1);
        store<uint32_t>(player + kPlayerHeading, 0);
        store<float>(player + kPlayerY, 0.0f);
        store<uint32_t>(player + kPlayerFlags, (load<uint32_t>(player + kPlayerFlags) & kFlagsCleared) | kFlagsSet);
        store<uint32_t>(player + kPlayerTimer, kTimerStart);
        store<float>(player + kPlayerTimerValue, 0.0f);
        store<float>(player + kPlayerRangeA, kRangeA);
        store<float>(player + kPlayerRangeB, kRangeB);
        const float roll = call_game<float>(kRandomAbs);

        const uint32_t kind = static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(player + kPlayerKind)));
        const uint8_t kindClass = kind < 38 ? kKindClasses[kind] : 3;

        // x: (11 - slot) * 0.7 from the centre, negative for team 0; all but class 2 get a random 0.1 spread.
        float x = static_cast<float>(kPlayersPerTeam - slot) * kSpacing;
        if (kindClass == 2) {
            if (team == 0) x = -x;
            store<float>(player + kPlayerX, x);
        } else {
            if (team == 0) x = -x;
            x = call_game<float>(kRandomAbs) * kSpread + x;
            store<float>(player + kPlayerX, x + kSpreadOffset);
        }
        const float spreadZ = call_game<float>(kRandomAbs) * kSpread + kSpreadOffset;
        store<float>(player + kPlayerZ, -(spreadZ * 1.0f) + kLineZ);

        uint32_t anim;
        switch (kindClass) {
            case 0:
                if (load<int8_t>(player + kPlayerKind) == 0 && load<int8_t>(player + kPlayerGroup) == 8)
                    anim = kAnimGroup8;
                else
                    anim = pick(kAnimClass0, roll);
                break;
            case 1: anim = pick(kAnimClass1, roll); break;
            case 2: {
                // The part value for the pair (this player, the next-ranked one; the last slot pairs with itself).
                const uint32_t rowAgain = frame[kRankedIds] + multiply_32(kRowBytes, static_cast<uint32_t>(team));
                const uint32_t partner = slot == 10 ? ranked_player(context, rowAgain, static_cast<uint32_t>(slot))
                                                    : ranked_player(context, rowAgain, static_cast<uint32_t>(slot) + 1);
                {
                    const PushedWords pushed{kPartStackValue};
                    const uint32_t mask = team == 0 ? kPartMaskTeam0 : kPartMaskTeam1;
                    const uint32_t partRow = static_cast<uint32_t>(load<int8_t>(player + kPlayerPartRow));
                    const uint32_t partColumn = static_cast<uint32_t>(load<int8_t>(partner + kPlayerPartRow));
                    const uint32_t cell = kPartTable + kPartRowSize * partRow + 4 * partColumn;
                    call_game<void>(kSetPartValues, player, mask, int32_t{0}, int32_t{0}, load<float>(cell));
                }
                if ((team == 1 && slot == 10) || (team == 0 && slot == 0)) {
                    store<uint32_t>(player + kPlayerFlags, load<uint32_t>(player + kPlayerFlags) | kFlagMirror);
                }
                const uint32_t endAnim = (slot == 0 || slot == 10) ? kAnimEnd : kAnimInner;
                call_game<void>(kSetAnimation, player, endAnim, load<uint32_t>(player + kPlayerFlags) | kFlagHold, 1.0f,
                                kHoldFrame);
                continue;
            }
            default: anim = pick(kAnimClass3, roll); break;
        }
        call_game<void>(kSetAnimation, player, anim, load<uint32_t>(player + kPlayerFlags), 1.0f, 1.0f);
    }
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0C1590, scene_line_up_players, game::player::scene_line_up_players)
