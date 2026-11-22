// Small leaf routines of the player/ball code: a ball-side sign, the pending-action record of the active player and a
// per-slot flag reset.
#include "abi.h"
#include "guest.h"
#include "player/player.h"
#include "player/fields.h"

namespace vs2::game::player {

// +1 when the byte at +59 (+58 while the player's float at +1144 is positive) of the player's team record is zero,
// else -1.
int32_t team_mark_sign(uint32_t player, ContextPointer context) {
    constexpr uint32_t kPlayerSide = 14;     // s8: index into the context's team table
    constexpr uint32_t kPlayerForward = 1144;  // float
    constexpr uint32_t kTeamMarkForward = 58, kTeamMarkBack = 59;
    const MatchContext ctx(context);
    const uint32_t team = ctx.team(load<int8_t>(player + kPlayerSide));
    const bool forward = load<float>(player + kPlayerForward) > 0.0f;
    const int8_t mark = load<int8_t>(team + (forward ? kTeamMarkForward : kTeamMarkBack));
    return mark == 0 ? 1 : -1;
}

// Stores a pending action in the owner record of the active player (the player the match state record names at +176):
// +496 `code`, +512/+516 a point, +520 `argument`; then ORs the owner's 16-bit word at +508 into the global flag word.
void set_pending_action(uint32_t argument, uint32_t code, float x, float y, ContextPointer context) {
    constexpr uint32_t kStateActivePlayer = 176;
    constexpr uint32_t kPlayerOwner = 3328;  // word: owner record
    constexpr uint32_t kOwnerCode = 496, kOwnerX = 512, kOwnerY = 516, kOwnerArgument = 520, kOwnerFlags = 508;
    constexpr uint32_t kPendingFlags = 0x0C2E6774;  // word: pending flag bits
    const MatchContext ctx(context);
    const uint32_t active = ctx.player(static_cast<int32_t>(load<uint32_t>(ctx.state() + kStateActivePlayer)));
    const uint32_t owner = load<uint32_t>(active + kPlayerOwner);
    store<uint32_t>(owner + kOwnerCode, code);
    store<float>(owner + kOwnerX, x);
    store<float>(owner + kOwnerY, y);
    store<uint32_t>(owner + kOwnerArgument, argument);
    const uint32_t flags = load<uint16_t>(owner + kOwnerFlags);
    store<uint32_t>(kPendingFlags, load<uint32_t>(kPendingFlags) | flags);
}

// Resets the per-slot request word of slot `slot` (a byte) to 0 and clears two bytes of the request table. The word is
// meant to be set to 1 only when the match record has a zero 16-bit word at +8, the slot's pose row hits the context
// flag word (+60), the slot's 36-byte entry has a zero 16-bit word at +4 and the match record's word at +8 is non-zero;
// the last two tests contradict the first, so the word always ends up 0 (mirrored as written).
int32_t reset_slot_request(uint32_t slot, ContextPointer context) {
    constexpr uint32_t kRequestTable = 0x0C2E6750;  // word per slot, then two bytes at +8 and +11 are cleared
    constexpr uint32_t kPoseRows = 0x0C192EE4;      // 44-byte rows of pose flag words
    constexpr uint32_t kCtxTeamTable = 92, kCtxFlags = 60, kCtxModeRecord = 52, kCtxSlotEntries = 12;
    constexpr uint32_t kRowStride = 44, kEntryStride = 36, kEntryHead = 36;
    constexpr uint32_t kModeWord = 8, kEntryWord = 4;
    const uint32_t index = slot & 0xFF;
    const uint32_t modeRecord = load<uint32_t>(context.address + kCtxModeRecord);
    const uint32_t request = kRequestTable + 4 * index;
    uint32_t value = 0;
    if (load<int16_t>(modeRecord + kModeWord) == 0) {
        const uint32_t entry = load<uint32_t>(context.address + kCtxTeamTable + 4 * index);
        const uint32_t row = kPoseRows + load<uint32_t>(entry) * kRowStride;
        if ((load<uint32_t>(row) & load<uint32_t>(context.address + kCtxFlags)) != 0) {
            const uint32_t slotEntry =
                load<uint32_t>(context.address + kCtxSlotEntries) + kEntryHead + kEntryStride * index;
            if (load<int16_t>(slotEntry + kEntryWord) == 0 && load<int16_t>(modeRecord + kModeWord) != 0) value = 1;
        }
    }
    store<uint32_t>(request, value);
    store<uint8_t>(kRequestTable + 8, 0);
    store<uint8_t>(kRequestTable + 11, 0);
    return 0;
}

// The eight-way action code of a direction `angle` (a signed 16-bit-range value) for team entry `team`: the angle is
// rounded to the nearest eighth of a turn (half an eighth is added in the direction of the angle's sign) and the sector
// number is rotated by 2, or by 6 when the team's byte +48 is zero.
int32_t action_code_from_angle(uint32_t teamIndex, int32_t angle, ContextPointer context) {
    constexpr uint32_t kTeamMirrorByte = 48;
    constexpr uint32_t kHalfSector = 4096;
    constexpr uint32_t kSectorMask = 0xE000;  // three bits: eight sectors of 0x2000
    // Codes per sector for a team whose byte +48 is non-zero / zero.
    static constexpr int32_t kCodes[2][8] = {{2, 3, 4, 5, 6, 7, 0, 1}, {6, 7, 0, 1, 2, 3, 4, 5}};
    const MatchContext ctx(context);
    const uint32_t team = ctx.team(static_cast<int32_t>(teamIndex));
    const bool mirrored = load<int8_t>(team + kTeamMirrorByte) == 0;
    const uint32_t rounding = angle >= 0 ? kHalfSector : static_cast<uint32_t>(-static_cast<int32_t>(kHalfSector));
    const uint32_t sector = ((rounding + static_cast<uint32_t>(angle)) & kSectorMask) & 0xFFFF;
    return kCodes[mirrored ? 1 : 0][sector >> 13];
}

// True ("keep the current target") unless the match state's two target slots agree, neither player's owner is flagged
// above 1 for the heading test, and both the first player's heading and its owner's heading are within 12287 (about a
// sixth of a turn) of the target team's heading. Fields: state +28 and +88 words that must be equal, +80 first player
// slot, +36 team index; team +848 second player slot, +88 s16 heading; player +44 word, +1136 float, +3328 owner;
// owner +176 s8 level, +680 s16 heading.
int32_t keep_current_target(ContextPointer context) {
    constexpr uint32_t kStateKey = 28, kStateTeamKey = 88, kStateFirst = 80, kStateTeam = 36;
    constexpr uint32_t kTeamSecond = 848, kTeamHeading = 88;
    constexpr uint32_t kPlayerWord44 = 44, kPlayerSpeed = 1136, kPlayerOwner = 3328;
    constexpr uint32_t kOwnerLevel = 176, kOwnerHeading = 680;
    constexpr int32_t kLevelLimit = 1;
    constexpr int32_t kHeadingLimit = 12287;
    const MatchContext ctx(context);
    const uint32_t state = ctx.state();
    const uint32_t teamKey = load<uint32_t>(state + kStateTeamKey);
    if (teamKey != load<uint32_t>(state + kStateKey)) return 1;

    const uint32_t first = ctx.player(static_cast<int32_t>(load<uint32_t>(state + kStateFirst)));
    const uint32_t target = ctx.team(static_cast<int32_t>(load<uint32_t>(state + kStateTeam)));
    const uint32_t second = ctx.player(static_cast<int32_t>(load<uint32_t>(target + kTeamSecond)));
    const uint32_t secondOwner = load<uint32_t>(second + kPlayerOwner);
    const uint32_t firstOwner = load<uint32_t>(first + kPlayerOwner);
    if (load<int8_t>(firstOwner + kOwnerLevel) > kLevelLimit) return 1;
    if (load<int8_t>(secondOwner + kOwnerLevel) > kLevelLimit) {
        // Both flagged: compare the magnitudes of the two players' floats.
        float a = load<float>(first + kPlayerSpeed);
        if (0.0f > a) a = -a;
        float b = load<float>(second + kPlayerSpeed);
        if (0.0f > b) b = -b;
        if (b > a) return 1;
    }

    const uint32_t keyedTeam = ctx.team(static_cast<int32_t>(teamKey));
    const auto angle_gap = [](uint32_t from, uint32_t to) {
        const int32_t difference = static_cast<int16_t>(static_cast<uint32_t>(load<int16_t>(from)) - to);
        return static_cast<uint32_t>(static_cast<uint16_t>(difference >= 0 ? difference : -difference));
    };
    const uint32_t gapPlayer = angle_gap(keyedTeam + kTeamHeading, load<uint32_t>(first + kPlayerWord44));
    if (static_cast<int32_t>(gapPlayer) > kHeadingLimit) return 1;
    const uint32_t ownerHeading = static_cast<uint32_t>(load<int16_t>(firstOwner + kOwnerHeading));
    const uint32_t gapOwner = angle_gap(keyedTeam + kTeamHeading, ownerHeading);
    return static_cast<int32_t>(gapOwner) > kHeadingLimit ? 1 : 0;
}

// True when the two entries a pair record points to (+15 and +14, signed bytes naming rows of the 36-byte table the
// context keeps at +12, rows start at +36) hold the kinds 8 and 37 in either order (byte +8 of a row) and the record's
// byte +12 matches the second one: 11 * the +14 index, plus 2 (first kind 8, second 37) or plus 9 (first 37, second 8).
int32_t pair_kinds_match(uint32_t pair, ContextPointer context) {
    constexpr uint32_t kPairFirst = 15, kPairSecond = 14, kPairSlot = 12;
    constexpr uint32_t kCtxRows = 12, kRowsHead = 36, kRowStride = 36, kRowKind = 8;
    constexpr int32_t kKindA = 8, kKindB = 37;
    constexpr int32_t kStride = 11, kOffsetAB = 2, kOffsetBA = 9;
    const uint32_t rows = load<uint32_t>(context.address + kCtxRows) + kRowsHead;
    const auto kind_of = [&](uint32_t field) {
        const int32_t index = load<int8_t>(pair + field);
        const uint32_t row = rows + kRowStride * static_cast<uint32_t>(index);
        return static_cast<int32_t>(load<int8_t>(row + kRowKind));
    };
    const auto slot_matches = [&](int32_t offset) {
        const int32_t slot = load<int8_t>(pair + kPairSlot);
        return slot == static_cast<int32_t>(kStride * load<int8_t>(pair + kPairSecond) + offset);
    };
    if (kind_of(kPairFirst) == kKindA && kind_of(kPairSecond) == kKindB && slot_matches(kOffsetAB)) return 1;
    if (kind_of(kPairFirst) != kKindB) return 0;
    if (kind_of(kPairSecond) != kKindA) return 0;
    return slot_matches(kOffsetBA) ? 1 : 0;
}

// Submits a target-position request for the player (the owner's velocity pair is passed on as the point): mode 4 when
// both components, floats at +464/+468, are within 9.15 of zero, else mode 1; the parameter is the owner's word at
// +520. The result 7 is a constant the original leaves behind.
int32_t request_target_position(uint32_t player) {
    constexpr uint32_t kPlayerOwner = 3328;
    constexpr uint32_t kOwnerVelocityX = 464, kOwnerVelocityZ = 468, kOwnerParameter = 520;
    constexpr uint32_t kSetTargetPos = 0x0C0C869C;  // player_set_target_pos(owner, mode, parameter, x, z)
    constexpr uint32_t kSavedBytes = 12;            // one saved register, the return address and one local
    constexpr int32_t kModeSlow = 4, kModeFast = 1;
    constexpr int32_t kResult = 7;
    const float kLimit = float_from_bits(0x41126666);  // 9.15
    const uint32_t owner = load<uint32_t>(player + kPlayerOwner);
    const float x = load<float>(owner + kOwnerVelocityX);
    const float z = load<float>(owner + kOwnerVelocityZ);
    const float magnitudeX = 0.0f > x ? -x : x;
    int32_t mode = kModeFast;
    if (kLimit > magnitudeX) {
        const float magnitudeZ = 0.0f > z ? -z : z;
        if (kLimit > magnitudeZ) mode = kModeSlow;
    }
    const GuestFrame frame(kSavedBytes);
    store<uint8_t>(frame[0], static_cast<uint8_t>(mode));
    call_game<void>(kSetTargetPos, owner, static_cast<uint32_t>(static_cast<int32_t>(static_cast<int8_t>(mode))),
                    load<uint32_t>(owner + kOwnerParameter), x, z);
    return kResult;
}

// Stores the point (x, z) in the record at +28/+32, mirrors it into the world record (+14692/+14696) and refreshes the
// motion values of both teams.
void player_store_pos_xy(uint32_t record, float x, float z, ContextPointer context) {
    constexpr uint32_t kRecordX = 28, kRecordZ = 32;
    constexpr uint32_t kWorldX = 14692, kWorldZ = 14696;
    constexpr uint32_t kCalcMotionSpeed = 0x0C0FFE22;  // player_calc_motion_speed(team record)
    constexpr uint32_t kTeamCount = 2;
    constexpr uint32_t kSavedBytes = 16;  // three saved registers and the return address
    const MatchContext ctx(context);
    store<float>(record + kRecordX, x);
    store<float>(record + kRecordZ, z);
    store<float>(ctx.world() + kWorldX, load<float>(record + kRecordX));
    store<float>(ctx.world() + kWorldZ, load<float>(record + kRecordZ));
    const GuestFrame frame(kSavedBytes);
    for (uint32_t team = 0; team < kTeamCount; ++team) {
        call_game<void>(kCalcMotionSpeed, ctx.team(static_cast<int32_t>(team)));
    }
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0B0A4C, player_team_mark_sign, game::player::team_mark_sign)
VS2_GAME_FUNCTION(0x0C0B96DC, player_set_pending_action, game::player::set_pending_action)
VS2_GAME_FUNCTION(0x0C0CD2C0, player_reset_slot_request, game::player::reset_slot_request)
VS2_GAME_FUNCTION(0x0C0B1DF8, player_action_code_from_angle, game::player::action_code_from_angle)
VS2_GAME_FUNCTION(0x0C0C8084, player_keep_current_target, game::player::keep_current_target)
VS2_GAME_FUNCTION(0x0C0BB7F8, player_pair_kinds_match, game::player::pair_kinds_match)
VS2_GAME_FUNCTION(0x0C0DF8A4, player_request_target_position, game::player::request_target_position)
VS2_GAME_FUNCTION(0x0C0F25F8, player_store_pos_xy, game::player::player_store_pos_xy)
