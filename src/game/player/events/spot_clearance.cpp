// The clearance of a set-piece event's spot (run by the set-piece setups after they placed the players): for both
// teams' outfield players (entries +8..+44 of each team record) it keeps the AI's direct point (+0x1D0/+0x1D4) and
// held point (+0x1C8/+0x1CC) on the pitch (|x| <= 52, |z| <= 33.5; in mode 6 also |x| <= 35.57 while |z| < 20.6)
// and moves a direct point that lies within 11.15 of the event's spot: in clock state 8 to the next fixed position
// of the player's side (two tables of x, z pairs scaled by the event team's sign), otherwise radially out to 11.15
// from the spot. Players flagged out of play (AI +15), the event team's first taker and, depending on the event's
// mode, its second taker or the player the event names are left alone.
#include <cmath>

#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kPolarOffset16 = 0x0C0E4EF8;   // math_polar_offset16(angle, &x, &z, x0, z0, radius)

// Saved r8..r13 (24), fr12..fr15 (16) and pr (4), then 28 bytes of locals.
constexpr uint32_t kFrameBytes = 24 + 16 + 4 + 28;
constexpr uint32_t kLocalX = 0, kLocalZ = 4;      // the direct point being adjusted

// The event record.
constexpr uint32_t kEventTeam = 8;                // u8: the event team's index
constexpr uint32_t kEventMode = 10;               // u8
constexpr uint32_t kEventSpotX = 28, kEventSpotZ = 32;  // floats
constexpr uint32_t kEventMarks = 280;             // words by a player's +13 byte: 1 marks him
constexpr uint32_t kEventNamed = 340;             // s8: a player number

// The match context, team, player and AI records.
constexpr uint32_t kCtxClock = 52, kCtxTeams = 76, kCtxPlayers = 196;
constexpr uint32_t kClockState = 16;              // s16
constexpr uint32_t kTeamMembersFirst = 8, kTeamMembersEnd = 48;  // words: player numbers
constexpr uint32_t kTeamSign = 52;                // float: +-1, scales the fixed positions
constexpr uint32_t kTeamFirstTaker = 792, kTeamSecondTaker = 796;  // words: player numbers
constexpr uint32_t kPlayerNumber = 12;            // s8
constexpr uint32_t kPlayerMarkIndex = 13;         // s8
constexpr uint32_t kPlayerAi = 3328;
constexpr uint32_t kAiOutOfPlay = 15;             // s8: 1 skips the player
constexpr uint32_t kAiHeldX = 456, kAiHeldZ = 460;      // floats
constexpr uint32_t kAiDirectX = 464, kAiDirectZ = 468;  // floats

// The fixed positions used in clock state 8: (x, z) pairs, one table per side.
constexpr uint32_t kPositionsOtherSide = 0x0C16E1C4;
constexpr uint32_t kPositionsEventSide = 0x0C16E194;
constexpr uint32_t kPositionSize = 8;

constexpr uint8_t kModeSecondTakerFirst = 2, kModeSecondTakerLast = 4, kModeNamed = 5, kModeNarrow = 6;
constexpr int16_t kClockStateFixed = 8;
constexpr int32_t kTeamCount = 2;

constexpr float kHalfLength = 52.0f, kHalfWidth = 33.5f;
constexpr float kNarrowHalfLength = 0x1.1c8f5cp+5f;  // 35.57 (0x420E47AE)
constexpr float kNarrowBand = 0x1.499998p+4f;        // 20.6 (0x41A4CCCC)
constexpr float kClearance = 0x1.64ccccp+3f;         // 11.15 (0x41326666)
constexpr float kMinSquared = 0x1.ad7f28p-24f;       // 1e-7 (0x33D6BF94): below it the distance is 0

// The original's clamp (low bound first, then high). Its code also has the bounds the other way round under a
// flag that is always set, so only this order runs.
float clamp(float value, float low, float high) {
    if (low > value) return low;
    if (value > high) return high;
    return value;
}

// Whether the player is exempt from the clearance.
bool exempt(uint32_t event, uint32_t eventTeam, int32_t side, uint32_t player, uint32_t ai) {
    if (load<int8_t>(ai + kAiOutOfPlay) == 1) return true;
    const uint32_t number = signed_index(load<int8_t>(player + kPlayerNumber));
    if (number == load<uint32_t>(eventTeam + kTeamFirstTaker)) return true;
    const uint8_t mode = load<uint8_t>(event + kEventMode);
    if (mode >= kModeSecondTakerFirst && mode <= kModeSecondTakerLast)
        return signed_index(load<int8_t>(player + kPlayerNumber)) == load<uint32_t>(eventTeam + kTeamSecondTaker);
    if (mode == kModeNamed) {
        if (side != static_cast<int32_t>(load<uint8_t>(event + kEventTeam))) {
            const uint32_t markIndex = signed_index(load<int8_t>(player + kPlayerMarkIndex));
            if (load<uint32_t>(event + kEventMarks + 4 * markIndex) == 1) return true;
        }
        return load<int8_t>(event + kEventNamed) == load<int8_t>(player + kPlayerNumber);
    }
    return false;
}

}  // namespace

void set_piece_clear_spot_area(uint32_t event, ContextPointer context) {
    const GuestFrame frame(kFrameBytes);
    const uint32_t eventTeam = load<uint32_t>(context.address + kCtxTeams + 4 * load<uint8_t>(event + kEventTeam));
    for (int32_t side = 0; side < kTeamCount; ++side) {
        const uint32_t team = load<uint32_t>(context.address + kCtxTeams + 4 * static_cast<uint32_t>(side));
        uint32_t otherPosition = kPositionsOtherSide, eventPosition = kPositionsEventSide;
        for (uint32_t member = team + kTeamMembersFirst; member < team + kTeamMembersEnd; member += 4) {
            const uint32_t player = load<uint32_t>(context.address + kCtxPlayers + 4 * load<uint32_t>(member));
            const uint32_t ai = load<uint32_t>(player + kPlayerAi);
            if (exempt(event, eventTeam, side, player, ai)) continue;

            store<float>(frame[kLocalX], clamp(load<float>(ai + kAiDirectX), -kHalfLength, kHalfLength));
            store<float>(frame[kLocalZ], clamp(load<float>(ai + kAiDirectZ), -kHalfWidth, kHalfWidth));
            const float heldX = clamp(load<float>(ai + kAiHeldX), -kHalfLength, kHalfLength);
            const float heldZ = clamp(load<float>(ai + kAiHeldZ), -kHalfWidth, kHalfWidth);
            if (load<uint8_t>(event + kEventMode) == kModeNarrow) {
                const float z = load<float>(frame[kLocalZ]);
                if (kNarrowBand > (0.0f > z ? -z : z))
                    store<float>(frame[kLocalX], clamp(load<float>(frame[kLocalX]), -kNarrowHalfLength,
                                                       kNarrowHalfLength));
            }

            const float dx = load<float>(event + kEventSpotX) - load<float>(frame[kLocalX]);
            const float dz = load<float>(event + kEventSpotZ) - load<float>(frame[kLocalZ]);
            const float squared = dz * dz + dx * dx;
            const float distance = kMinSquared > squared ? 0.0f : std::sqrt(squared);
            if (kClearance > distance) {
                if (load<int16_t>(load<uint32_t>(context.address + kCtxClock) + kClockState) == kClockStateFixed) {
                    // The next fixed position of the player's side; both tables advance.
                    const uint32_t position =
                        side == static_cast<int32_t>(load<uint8_t>(event + kEventTeam)) ? eventPosition
                                                                                         : otherPosition;
                    store<float>(frame[kLocalX], load<float>(position) * load<float>(eventTeam + kTeamSign));
                    store<float>(frame[kLocalZ], load<float>(position + 4) * load<float>(eventTeam + kTeamSign));
                    otherPosition += kPositionSize;
                    eventPosition += kPositionSize;
                } else {
                    // Out along the line from the spot to 11.15, kept on the pitch.
                    const float awayX = load<float>(frame[kLocalX]) - load<float>(event + kEventSpotX);
                    const float awayZ = load<float>(frame[kLocalZ]) - load<float>(event + kEventSpotZ);
                    const int32_t heading = context_angle(context, awayX, awayZ);
                    call_game(kPolarOffset16, static_cast<uint32_t>(static_cast<uint16_t>(heading)), frame[kLocalX],
                              frame[kLocalZ], load<float>(event + kEventSpotX), load<float>(event + kEventSpotZ),
                              kClearance);
                    store<float>(frame[kLocalX], clamp(load<float>(frame[kLocalX]), -kHalfLength, kHalfLength));
                    store<float>(frame[kLocalZ], clamp(load<float>(frame[kLocalZ]), -kHalfWidth, kHalfWidth));
                }
            }

            store<float>(ai + kAiDirectX, load<float>(frame[kLocalX]));
            store<float>(ai + kAiDirectZ, load<float>(frame[kLocalZ]));
            store<float>(ai + kAiHeldX, heldX);
            store<float>(ai + kAiHeldZ, heldZ);
        }
    }
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0F1BFC, set_piece_clear_spot_area, game::player::set_piece_clear_spot_area)
