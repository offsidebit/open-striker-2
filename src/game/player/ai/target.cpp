// Choosing the AI's current target and handing it to the candidate check.
#include "abi.h"
#include "guest.h"
#include "player/player.h"

namespace vs2::game::player {
namespace {

constexpr int32_t kNoSlot = -2;                      // "none" marker in slot fields
constexpr uint32_t kPlayerSlotCopy = 14;             // signed byte of a player: slot index
constexpr uint32_t kContextWorld = 4;                // in the context: address of the world record
constexpr uint32_t kContextTeamA = 16;               // in the context: record whose word at +28 is a slot
constexpr uint32_t kContextTeamB = 20;               // in the context: record with a nested slot record (+88)
constexpr uint32_t kContextSlotRecords = 196;        // in the context: words indexed by slot
constexpr uint32_t kTeamBByte = 126;                 // byte of record B: slot, -2 = none
constexpr uint32_t kTeamBNested = 88;                // offset of the nested record in record B
constexpr uint32_t kNestedSlotByte = 38;             // signed byte of the nested record: slot, -2 = none
constexpr uint32_t kTeamASlotWord = 28;              // word of record A: slot, -2 = none
constexpr uint32_t kWorldTimerRecord = 14488;        // word of the world record: address of a timer record
constexpr uint32_t kTimerValue = 12;                 // float of the timer record
constexpr float kTimerLimit = 0x1.999998p-1f;        // game value 0.799999952
constexpr uint32_t kCurrentTargetFunction = 0x0C06F850;   // ai_get_current_target(&index)
constexpr uint32_t kCandidateCheckFunction = 0x0C06F95A;  // (player, record)

constexpr uint32_t kOwnerOffset = 0xD00;             // word of a player: the record it points to (3328)
constexpr uint32_t kOwnerMode = 64;                  // signed byte of an owner record: movement mode
constexpr uint32_t kContextAimRecord = 24;           // in the context: record holding the aim offset
constexpr uint32_t kAimOffset = 60;                  // halfword of the aim record: aim offset
constexpr uint32_t kAimAngle = 28;                   // float of the aim record: polar base x
constexpr uint32_t kAimBaseZ = 32;                   // float of the aim record: polar base z
constexpr uint32_t kAimRadius = 92;                  // float of the aim record: polar radius
constexpr uint32_t kPlayerAimAngle = 44;             // word of a player: receives the aim offset
constexpr uint32_t kPlayerPositionX = 1136;          // float of a player
constexpr uint32_t kPlayerPositionZ = 1144;          // float of a player
constexpr uint16_t kAimNudge = 109;                  // the offset is nudged by this much, down for modes 6..8
constexpr uint32_t kClampAimFunction = 0x0C0674FC;   // ai_clamp_aim_offset(first)
constexpr uint32_t kPolarOffsetFunction = 0x0C0E4EF8;  // math_polar_offset16(angle, &out_a, &out_b, base_a, base_b, r)
constexpr uint32_t kShiftPositionFunction = 0x0C0DADE4;  // player_shift_position(player, dx, dz)

}  // namespace

// Skips everything when the player is already the target of the slot found in either record (or when both records
// have no slot); otherwise, while the timer is below the limit, asks for the current target and runs the candidate
// check against that target's record.
void resolve_target(uint32_t player, ContextPointer context) {
    const uint32_t ctx = context.address;
    GuestFrame frame(20);  // three saved registers, return address and two local words
    store<int32_t>(frame[0], kNoSlot);

    const uint32_t recordB = load<uint32_t>(ctx + kContextTeamB);
    const bool bHasSlot = load<int8_t>(recordB + kTeamBByte) != kNoSlot;
    if (!bHasSlot) {
        const uint32_t recordA = load<uint32_t>(ctx + kContextTeamA);
        if (load<int32_t>(recordA + kTeamASlotWord) == kNoSlot) return;
    }
    const uint32_t nested = load<uint32_t>(ctx + kContextTeamB) + kTeamBNested;
    store<uint32_t>(frame[4], nested);
    const int32_t nestedSlot = load<int8_t>(nested + kNestedSlotByte);
    const auto slotRecordMatches = [&](uint32_t slot) {
        const uint32_t record = load<uint32_t>(ctx + kContextSlotRecords + 4 * slot);
        return load<int8_t>(record + kPlayerSlotCopy) == load<int8_t>(player + kPlayerSlotCopy);
    };
    if (nestedSlot != kNoSlot && slotRecordMatches(static_cast<uint32_t>(nestedSlot))) return;
    const uint32_t recordA = load<uint32_t>(ctx + kContextTeamA);
    if (load<int32_t>(recordA + kTeamASlotWord) != kNoSlot) {
        const uint32_t slot = load<uint32_t>(load<uint32_t>(ctx + kContextTeamA) + kTeamASlotWord);
        if (slotRecordMatches(slot)) return;
    }
    const uint32_t timer = load<uint32_t>(load<uint32_t>(ctx + kContextWorld) + kWorldTimerRecord);
    if (!(kTimerLimit > load<float>(timer + kTimerValue))) return;
    if (call_game<int32_t>(kCurrentTargetFunction, frame[0]) == 0) return;
    const uint32_t record = load<uint32_t>(ctx + kContextSlotRecords + 4 * load<uint32_t>(frame[0]));
    call_game<void>(kCandidateCheckFunction, player, record);
}

// Nudges the aim offset (a 16-bit angle at +0x3C of the context's aim record) by 109 units in the direction the
// owner's mode implies (down for modes 6..8, up for 2..4), clamps it, copies it into the player and moves the player
// by the difference between the polar point the offset describes and the player's current position.
void adjust_aim_offset(uint32_t first, uint32_t player, ContextPointer context) {
    GuestFrame frame(20);  // two saved registers, return address and two local words
    const uint32_t ctx = context.address;
    const uint32_t owner = load<uint32_t>(player + kOwnerOffset);
    switch (load<int8_t>(owner + kOwnerMode)) {
        case 6:
        case 7:
        case 8: {
            const uint32_t aim = load<uint32_t>(ctx + kContextAimRecord);
            const int32_t lowered = load<int16_t>(aim + kAimOffset) - static_cast<int32_t>(kAimNudge);
            store<uint16_t>(aim + kAimOffset, static_cast<uint16_t>(lowered));
            break;
        }
        case 4:
        case 3:
        case 2: {
            const uint32_t aim = load<uint32_t>(ctx + kContextAimRecord);
            store<uint16_t>(aim + kAimOffset, static_cast<uint16_t>(load<int16_t>(aim + kAimOffset) + kAimNudge));
            break;
        }
        default: break;
    }
    call_game<void>(kClampAimFunction, first);

    const uint32_t angle = load<uint16_t>(load<uint32_t>(ctx + kContextAimRecord) + kAimOffset);
    store<uint32_t>(player + kPlayerAimAngle, angle);
    const uint32_t aim = load<uint32_t>(ctx + kContextAimRecord);
    const float radius = load<float>(aim + kAimRadius);
    const float baseZ = load<float>(aim + kAimBaseZ);
    const float baseX = load<float>(aim + kAimAngle);
    call_game<void>(kPolarOffsetFunction, angle, frame[0], frame[4], baseX, baseZ, radius);
    const float dx = load<float>(frame[0]) - load<float>(player + kPlayerPositionX);
    const float dz = load<float>(frame[4]) - load<float>(player + kPlayerPositionZ);
    call_game<void>(kShiftPositionFunction, player, dx, dz);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C06F7B6, ai_resolve_target, game::player::resolve_target)
VS2_GAME_FUNCTION(0x0C06746C, ai_adjust_aim_offset, game::player::adjust_aim_offset)
