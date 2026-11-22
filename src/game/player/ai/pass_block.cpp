// AI pass-block check (tentative name from the original analysis): a player whose descriptor type is 15 or 16 tests
// a partner against a target player (found through the context's team and player tables); when the lane or range
// check and the collision radii allow it, both sides are marked, their animation key pairs are set and the target
// enters a new state. Field meanings are not established beyond what the code shows; offsets are written out.
#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

// Context object (r14).
constexpr uint32_t kContextMatch = 8;          // pointer to the match record
constexpr uint32_t kContextFlags = 20;         // pointer to a record with the word +276
constexpr uint32_t kContextObjects = 56;       // object table, one word per object id
constexpr uint32_t kContextTeams = 76;         // team records, one word per side
constexpr uint32_t kContextPlayers = 196;      // player records, one word per player index

constexpr uint32_t kPlayerProfile = 3328;      // word: the player's profile (team-side) record
constexpr uint32_t kPlayerObjectId = 68;       // s16: index into the object table
constexpr uint32_t kTeamTargetIndex = 776;     // word: index into the context's player table
constexpr uint32_t kPartnerSide = 15;          // s8: team side of the partner

constexpr uint32_t kDescriptorType = 17;       // s8 in the descriptor (+0x00 of the player)
constexpr uint8_t kTypeLaneCheck = 15;
constexpr uint8_t kTypeRangeCheck = 16;
constexpr uint32_t kObjectKind = 17;           // byte in the object record: index into kKindTable
constexpr uint32_t kObjectSpecialCode = 397;   // object word +0 value that never blocks
constexpr uint32_t kKindTable = 0x0C12BF10;    // 4-byte entries; byte +3 bits 0..2 enable the check
constexpr uint32_t kKindFlags = 3;
constexpr uint32_t kKindMask = 0x7;

constexpr uint32_t kPlayerBusy = 131;          // byte: 1 while engaged (set here)
constexpr uint32_t kPlayerMode133 = 133;       // byte
constexpr uint32_t kPlayerMode113 = 113;       // byte
constexpr uint32_t kPlayerStateBlock = 224;    // 13-word state block
constexpr uint32_t kPlayerCopied = 203;        // byte: copy of the profile byte +119
constexpr uint32_t kProfileFlag = 119;         // byte
constexpr uint32_t kProfileEngaged = 759;      // byte: set to 1 here
constexpr uint32_t kProfileStateRecord = 628;  // state record inside the profile
constexpr uint32_t kStateRecordFlag = 135;     // byte inside that state record
constexpr uint32_t kTargetFlag13 = 13;         // s8 in the target player
constexpr uint32_t kTargetStateArg = 40;       // word passed to player_enter_state
constexpr uint32_t kMatchWords = 120;          // three words in the match record: +120, +124, +128
constexpr uint32_t kFlagsWord = 276;

constexpr uint32_t kLaneCheck = 0x0C0654B0;        // ai_pair_fields_present(partner, target)
constexpr uint32_t kRangeCheck = 0x0C0653D4;       // ai_pair_mask_check(partner, target, out)
constexpr uint32_t kCollisionRadii = 0x0C06553A;   // player_get_collision_radii(player, out_a, out_b)
constexpr uint32_t kSetAnimPair = 0x0C0DAE46;      // player_set_pair_0x494(player, a, b)
constexpr uint32_t kUpdateFlags = 0x0C0650A4;      // ai_start_gate(player, partner, target)
constexpr uint32_t kClearStateBlock = 0x0C0657DC;  // player_clear_state_block(block)
constexpr uint32_t kMotionIndex = 0x0C065028;      // ai_pick_action_code_store_index(player, partner, target)
constexpr uint32_t kEnterState = 0x0C07030E;       // player_enter_state(record, player, value, code)
constexpr uint32_t kPlaySound = 0x0C116052;        // snd_play_se_command_3(id)
constexpr uint32_t kSetModeFlag = 0x0C0702D4;      // ai_release_mode_flag(player, flag)

}  // namespace

// ai_pass_block_check @0C06FFE8: returns 1 when the block was carried out, else 0.
int32_t pass_block_check(uint32_t player, uint32_t partner, ContextPointer context) {
    constexpr float kPartnerKey = 0.7f;            // (0x3F333333)
    constexpr float kTargetKey = 0x1.999998p-4f;   // game value 0.099999994 (0x3DCCCCCC)
    constexpr int8_t kNoMotion = -1;
    constexpr uint32_t kDefaultCode = 49;
    constexpr int32_t kSilentA = 84, kSilentB = 85, kSilentC = 96;
    constexpr uint32_t kBlockSound = 150;
    const uint32_t ctx = context.address;

    GuestFrame frame(48);  // six saved registers, one float, the return address and four local words
    const uint32_t partnerProfile = load<uint32_t>(partner + kPlayerProfile);
    const int32_t side = load<int8_t>(partner + kPartnerSide);
    const uint32_t team = load<uint32_t>(ctx + kContextTeams + 4 * side);
    const uint32_t targetIndex = load<uint32_t>(team + kTeamTargetIndex);
    const uint32_t target = load<uint32_t>(ctx + kContextPlayers + 4 * targetIndex);
    const uint32_t targetProfile = load<uint32_t>(target + kPlayerProfile);
    const int32_t objectId = load<int16_t>(target + kPlayerObjectId);
    const uint32_t object = load<uint32_t>(load<uint32_t>(ctx + kContextObjects) + 4 * objectId);
    const uint32_t kindEntry = kKindTable + 4 * load<uint8_t>(object + kObjectKind);
    const uint8_t type = static_cast<uint8_t>(load<int8_t>(load<uint32_t>(player) + kDescriptorType));

    if (load<int8_t>(player + kPlayerBusy) == 1) return 0;
    uint32_t passed;
    if (type == kTypeLaneCheck) {
        passed = call_game<uint32_t>(kLaneCheck, partner, target);
    } else if (type == kTypeRangeCheck) {
        passed = call_game<uint32_t>(kRangeCheck, partner, target, frame[8]);
    } else {
        return 0;
    }

    if (passed == 0) {
        // Neither check passed: unless both profiles have their flag set, remember the partner profile's flag.
        if (load<int8_t>(partnerProfile + kProfileFlag) == 0 || load<int8_t>(targetProfile + kProfileFlag) == 0) {
            if (load<int8_t>(player + kPlayerCopied) != 0) return 0;
            store<int8_t>(player + kPlayerCopied, load<int8_t>(partnerProfile + kProfileFlag));
            return 0;
        }
    }

    if (load<uint32_t>(object) == kObjectSpecialCode) return 0;
    if ((load<uint8_t>(kindEntry + kKindFlags) & kKindMask) == 0) return 0;
    if (call_game<int32_t>(kCollisionRadii, partner, frame[0], frame[4]) != 1) return 0;

    store<int8_t>(player + kPlayerBusy, 1);
    const uint32_t stateRecord = targetProfile + kProfileStateRecord;
    store<int8_t>(targetProfile + kProfileEngaged, 1);
    call_game<void>(kSetAnimPair, partner, kPartnerKey, kPartnerKey);
    call_game<void>(kSetAnimPair, target, kTargetKey, kTargetKey);

    if (call_game<int32_t>(kUpdateFlags, player, partner, target) == 1) {
        if (load<int8_t>(player + kPlayerMode133) == 1 && load<int8_t>(target + kTargetFlag13) != 0) {
            store<int8_t>(stateRecord + kStateRecordFlag, 1);
            if (load<int8_t>(player + kPlayerMode113) == 1) {
                store<int8_t>(player + kPlayerMode113, 0);
                call_game<void>(kClearStateBlock, player + kPlayerStateBlock);
            }
        } else {
            // Publish the two sides and the target's byte +12 in the match record (its pointer re-read each time).
            store<int32_t>(load<uint32_t>(ctx + kContextMatch) + kMatchWords, load<int8_t>(partner + 14));
            store<int32_t>(load<uint32_t>(ctx + kContextMatch) + kMatchWords + 4, load<int8_t>(partner + 12));
            store<int32_t>(load<uint32_t>(ctx + kContextMatch) + kMatchWords + 8, load<int8_t>(target + 12));
        }
    }

    const uint32_t motion = call_game<uint32_t>(kMotionIndex, player, partner, target);
    const uint32_t stateValue = load<uint32_t>(target + kTargetStateArg);
    const uint32_t code = static_cast<int8_t>(motion) == kNoMotion ? kDefaultCode : motion;
    call_game<void>(kEnterState, targetProfile + kProfileStateRecord, target, stateValue, code);

    const int32_t motionCode = static_cast<int8_t>(motion);
    if (motionCode != kSilentA && motionCode != kSilentB && motionCode != kSilentC) {
        call_game<void>(kPlaySound, kBlockSound);
    }
    if (load<int8_t>(stateRecord + kStateRecordFlag) == 0) call_game<void>(kSetModeFlag, target, 1);

    const uint32_t flags = load<uint32_t>(ctx + kContextFlags);
    if (load<int32_t>(flags + kFlagsWord) == 1) store<uint32_t>(load<uint32_t>(ctx + kContextFlags) + kFlagsWord, 0);
    return 1;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C06FFE8, ai_pass_block_check, game::player::pass_block_check)
