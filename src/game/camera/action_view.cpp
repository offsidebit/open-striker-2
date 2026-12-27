// The action view: the camera that frames one player during an action, and what it reads from the player.
#include <cmath>
#include <cstdint>

#include "camera/functions.h"
#include "abi.h"
#include "camera/camera_record.h"
#include "engine/functions.h"
#include "guest.h"
#include "libc/runtime.h"
#include "math/fsca.h"
#include "math/functions.h"
#include "player/ball/functions.h"
#include "player/events/functions.h"
#include "player/fields.h"
#include "player/functions.h"
#include "player/motion/functions.h"
#include "player/player.h"
#include "player/team/functions.h"
#include "player/zones/functions.h"

namespace vs2::game::camera {

using player::MatchContext;
using player::float_from_bits;
namespace {

constexpr uint32_t kPlayerSlotNumber = 0x44;  // s16

}  // namespace

// The player record the frame check works with: normally the active player (or the one a context record names when
// the match state's flag is set or mode 9 applies); when the camera's action byte (+204) is 31 and that player's
// target is a record whose id is 629 and whose float +1184 exceeds 150, that target instead.
uint32_t action_view_player(camera::CameraRecord& cam, ContextPointer context) {
    constexpr uint32_t kFlagWord = 0x0C2E677C;
    constexpr uint32_t kCtxModeRecord = 52, kModeValue = 16, kCtxLookup = 24;
    constexpr uint32_t kLookupSide = 8, kLookupSlot = 9, kTeamSlot = 792, kStateActive = 176;
    constexpr uint32_t kPhaseSelected = 31;
    constexpr uint32_t kPlayerOwner = 3328, kOwnerTarget = 500, kPlayerId = 68, kPlayerReach = 1184;
    constexpr int32_t kModeKick = 9;
    constexpr uint32_t kTargetId = 629;
    constexpr uint32_t kRowStride = 44;
    const float kReachLimit = 150.0f;
    const MatchContext ctx(context);
    const int32_t mode = load<int16_t>(load<uint32_t>(context.address + kCtxModeRecord) + kModeValue);
    const uint32_t flag = load<uint32_t>(kFlagWord);
    const auto by_lookup_slot = [&]() {
        // The word at a 44-byte stride from the player table, indexed by byte +9 of the lookup record.
        const uint32_t lookup = load<uint32_t>(context.address + kCtxLookup);
        return load<uint32_t>(context.address + 196 + kRowStride * load<uint8_t>(lookup + kLookupSlot));
    };
    uint32_t player;
    if (mode == kModeKick) {
        if (flag != 0) {
            player = by_lookup_slot();
        } else {
            const uint32_t lookup = load<uint32_t>(context.address + kCtxLookup);
            const uint32_t team = ctx.team(load<uint8_t>(lookup + kLookupSide));
            player = ctx.player(static_cast<int32_t>(load<uint32_t>(team + kTeamSlot)));
        }
    } else if (flag == 0) {
        player = ctx.player(static_cast<int32_t>(load<uint32_t>(ctx.state() + kStateActive)));
    } else {
        player = by_lookup_slot();
    }
    if (cam.action == kPhaseSelected) {
        const uint32_t owner = load<uint32_t>(player + kPlayerOwner);
        const uint32_t target = ctx.player(static_cast<int32_t>(load<uint32_t>(owner + kOwnerTarget)));
        if (static_cast<uint16_t>(load<int16_t>(target + kPlayerId)) == kTargetId) {
            if (load<float>(target + kPlayerReach) > kReachLimit) player = target;
        }
    }
    return player;
}

// Float rate factor for an animation: 1.2 by default, 1.8 or 0.5 in a few cases of the camera's action and stance
// (+0xCC/+0xCD), or the player's own float at +0xBB4 when none applies.
float action_view_height(uint32_t player, camera::CameraRecord& cam, ContextPointer context) {
    constexpr uint32_t kObjectTable = 0x0C;      // context: base of 0x24-byte entries, indexed by the team byte
    constexpr uint32_t kEntryOffset = 0x24, kEntryStride = 0x24, kEntryCode = 8;
    constexpr uint32_t kRecordTeamByte = 0x0E;
    constexpr uint32_t kContextFlagRecord = 0x18, kContextFlag = 0x7D;
    constexpr uint32_t kOwnFactor = 0xBB4;
    constexpr int8_t kEntryCodeSpecial = 37;
    const float kDefault = float_from_bits(0x3F999999);
    const float kHigh = float_from_bits(0x3FE66666);
    const float kHalf = float_from_bits(0x3F000000);
    const uint32_t table = load<uint32_t>(context.address + kObjectTable);
    const int32_t team = load<int8_t>(player + kRecordTeamByte);
    const uint32_t entry = table + kEntryOffset + kEntryStride * static_cast<uint32_t>(team);
    const uint8_t action = cam.action;
    if (load<int8_t>(entry + kEntryCode) == kEntryCodeSpecial) {
        if (action == 21 || action == 22) return kDefault;
        return load<float>(player + kOwnFactor);
    }
    if (action != 23) {
        const uint8_t sub = cam.stance;
        if (sub != 7) return sub == 8 ? kHalf : kDefault;
        const uint32_t flagRecord = load<uint32_t>(context.address + kContextFlagRecord);
        if (load<int8_t>(flagRecord + kContextFlag) != 0) return kHigh;
    }
    return load<float>(player + kOwnFactor);
}

// Counts a frame at +0x64 while the camera's action (+0xCC) is 4. On entering that action it also seeds +0x1C with a
// float constant, and the frame is only counted when the controlled player's object (the state's +0xB0 index) has
// the id 0x240 at +0x44.
void count_kick_frames(camera::CameraRecord& cam, ContextPointer context) {
    constexpr uint8_t kActionKick = 4;
    constexpr uint32_t kControlledIndex = 0xB0;   // in the match state record
    constexpr float kSeededHeight = 0x1.96872ap+0f;  // 1.588 (0x3FCB4395)
    constexpr int16_t kRequiredId = 0x240;
    const MatchContext ctx(context);
    if (cam.action == kActionKick) {
        const uint32_t controlled = ctx.player(load<int32_t>(ctx.state() + kControlledIndex));
        cam.lookAt.y = kSeededHeight;
        if (load<int16_t>(controlled + kPlayerSlotNumber) != kRequiredId) return;
    }
    cam.holdTime = static_cast<int16_t>(cam.holdTime + 1);
}

// Picks the camera's stance byte (+205) from its action byte (+204) and the other player's kind byte (+14): action
// 4 gives 2 with a 35 percent chance and 1 otherwise, the actions 23, 31, 1 and 30 give 0, 29 and 8 give 3 or 4,
// anything else rolls 50 percent for 0 and otherwise gives 3 for the actions 24, 25, 7, 26 and 28 (or kind 1) and 4
// for the rest. In the match phase 9 it then forces 8 when a slot of the controlled pair is the next in the queue
// and free, else 7.
void choose_action_stance(camera::CameraRecord& cam, ContextPointer context) {
    constexpr uint32_t kCtxState = 8, kStateSlot = 176, kCtxClock = 52, kClockPhase = 16, kCtxQueue = 24;
    constexpr uint32_t kCtxSlots = 12, kSlotsFirst = 36, kSlotSize = 36, kSlotBusy = 24;
    constexpr uint32_t kQueueFirst = 8, kQueueSecond = 9, kQueueNext = 125;
    constexpr uint32_t kLinkedKind = 14;
    constexpr int16_t kPhaseNine = 9;
    const float kLikely = float_from_bits(0x3EB33333), kHalf = float_from_bits(0x3F000000);
    const MatchContext ctx(context);
    const uint32_t state = load<uint32_t>(context.address + kCtxState);
    const uint32_t linked = ctx.player(static_cast<int32_t>(load<uint32_t>(state + kStateSlot)));
    const uint32_t action = cam.action;
    const auto set_stance = [&](uint8_t value) { cam.stance = value; };
    const auto by_link = [&](bool zero_gives_three) {
        const bool zero = load<int8_t>(linked + kLinkedKind) == 0;
        set_stance(zero == zero_gives_three ? 3 : 4);
    };
    if (action == 4) {
        const float roll = call::rand_float_abs();
        set_stance(kLikely > roll ? 2 : 1);
    } else if (action == 23 || action == 31 || action == 1 || action == 30) {
        set_stance(0);
    } else if (action == 29 || action == 8) {
        by_link(true);
    } else {
        const float roll = call::rand_float_abs();
        if (kHalf > roll) {
            set_stance(0);
        } else {
            const uint32_t again = cam.action;
            if (again == 24 || again == 25 || again == 7 || again == 26 || again == 28) {
                by_link(true);
            } else if (load<int8_t>(linked + kLinkedKind) == 1) {
                set_stance(3);
            } else {
                set_stance(4);
            }
        }
    }
    if (load<int16_t>(load<uint32_t>(context.address + kCtxClock) + kClockPhase) != kPhaseNine) return;
    const uint32_t queue = load<uint32_t>(context.address + kCtxQueue);
    const uint32_t first = load<uint8_t>(queue + kQueueFirst);
    const uint32_t second = load<uint8_t>(queue + kQueueSecond);
    const uint32_t next = load<uint8_t>(queue + kQueueNext);
    const uint32_t slots = load<uint32_t>(context.address + kCtxSlots) + kSlotsFirst;
    if (next == first + 1 && load<int8_t>(slots + kSlotSize * first + kSlotBusy) == 0) {
        set_stance(8);
    } else if (next == second + 1 && load<int8_t>(slots + kSlotSize * second + kSlotBusy) == 0) {
        set_stance(8);
    } else {
        set_stance(7);
    }
}

// Angle word (1/65536 turn) chosen from two bytes of the match's queue record (+8, and +125 which
// selects the table) and, when the camera's stance is 7, from a global flag. 0x3FFF and 0xBFFF are opposite
// directions; a queue byte of 1 or more switches to the pairs 0x31C7 / 0xCE38 and 0xB1C7 / 0x4E38.
int32_t queue_heading(camera::CameraRecord& cam, ContextPointer context) {
    constexpr uint32_t kCtxQueue = 24, kQueueFirst = 8, kQueueNext = 125;
    constexpr uint8_t kStanceSeven = 7;
    constexpr uint32_t kGlobalFlag = 0x0C2E677C;
    constexpr int32_t kAngleA = 16383, kAngleB = 49151, kAngleC = 12743, kAngleD = 52792, kAngleE = 45511,
                      kAngleF = 20024;
    const uint32_t queue = load<uint32_t>(context.address + kCtxQueue);
    const uint8_t next = load<uint8_t>(queue + kQueueNext);
    const uint8_t first = load<uint8_t>(queue + kQueueFirst);
    if (cam.stance == kStanceSeven) {
        if (next == 0) return first == 0 ? kAngleA : kAngleB;
        const bool flag = load<uint32_t>(kGlobalFlag) != 0;
        if (next == 1) return flag ? kAngleB : kAngleA;
        return flag ? kAngleA : kAngleB;
    }
    if (next == 0) return first == 0 ? kAngleA : kAngleB;
    if (next == 1) return first == 0 ? kAngleC : kAngleD;
    return first == 1 ? kAngleE : kAngleF;
}

// The heading (stored at +0x60 and +0xC8) is, for action 1, the direction from the match owner (player number at
// state +0xB0) to the world's tracked record (world +0x3898, its point at +0x08/+0x10); for actions 30 and 31, the
// direction from the owner to the player its AI names at +0x1F4; for stances 7 and 8, queue_heading's angle; otherwise
// the reverse of the direction from the camera's eye (+0x00, +0x08) to its aim point (+0x18, +0x20). The aim point
// is then set to the eye plus (sin, cos) of the heading.
void face_action(camera::CameraRecord& cam, ContextPointer context) {
    constexpr uint32_t kStateOwner = 0xB0;         // word of the match state: a player number
    constexpr uint32_t kWorldTracked = 0x3898;     // pointer in the world record
    constexpr uint32_t kTrackedX = 0x08, kTrackedZ = 0x10;
    constexpr uint32_t kPlayerAi = 0xD00, kAiNamedPlayer = 0x1F4;
    constexpr uint32_t kPlayerX = 0x470, kPlayerZ = 0x478;
    constexpr uint32_t kHalfTurn = 0x8000;

    const MatchContext match(context);
    const uint32_t owner = match.player(static_cast<int32_t>(load<uint32_t>(match.state() + kStateOwner)));
    const uint8_t stance = cam.stance;
    const uint8_t action = cam.action;
    const auto direction = [&](float dx, float dz) { return call::math_atan2_fixed(dx, dz); };

    uint32_t heading;
    if (action == 1) {
        const uint32_t world = match.world();
        const uint32_t tracked = load<uint32_t>(world + kWorldTracked);
        const float dz = load<float>(tracked + kTrackedZ) - load<float>(owner + kPlayerZ);
        const float dx = load<float>(tracked + kTrackedX) - load<float>(owner + kPlayerX);
        heading = static_cast<uint16_t>(direction(dx, dz));
    } else if (action == 30 || action == 31) {
        const uint32_t ai = load<uint32_t>(owner + kPlayerAi);
        const uint32_t named = match.player(static_cast<int32_t>(load<uint32_t>(ai + kAiNamedPlayer)));
        const float dz = load<float>(named + kPlayerZ) - load<float>(owner + kPlayerZ);
        const float dx = load<float>(named + kPlayerX) - load<float>(owner + kPlayerX);
        heading = static_cast<uint16_t>(direction(dx, dz));
    } else if (stance == 8 || stance == 7) {
        heading = static_cast<uint32_t>(call::camera_queue_heading(cam)) & 0xFFFF;
    } else {
        const float dz = cam.lookAt.z - cam.eye.z;
        const float dx = cam.lookAt.x - cam.eye.x;
        heading = (static_cast<uint32_t>(direction(dx, dz)) + kHalfTurn) & 0xFFFF;
    }
    cam.aimHeading = heading;
    cam.headingCopy = heading;

    const math::SineCosine unit = math::fsca_sin_cos(heading);
    cam.lookAt.x = cam.eye.x + unit.sin;
    cam.lookAt.z = cam.eye.z + unit.cos;
}

// Enters the action view: clears the camera's follow flags, then - unless the options record (context +0x0C) has 2 at
// its u8 +0x09 and the action byte is 24..27, which hands the camera to camera_enter_focus_player_view - picks its
// stance and facing and sets state 10. Both endings are tail jumps.
void enter_action_view(camera::CameraRecord& cam, ContextPointer context) {
    constexpr uint32_t kCtxOptions = 0x0C, kOptionsMode = 0x09;
    constexpr int32_t kState = 10;

    bool special = false;
    call::camera_clear_follow_flags(cam);
    if (load<uint8_t>(load<uint32_t>(context.address + kCtxOptions) + kOptionsMode) == 2) {
        const int32_t action = cam.action;
        special = !(action > 27) && action >= 24;
    }
    if (!special) {
        call::camera_choose_action_stance(cam);
        call::camera_face_action(cam);
    }
    if (special) {
        call::camera_enter_focus_player_view.tail(cam);
    } else {
        call::camera_set_state.tail(cam, kState);
    }
}

}  // namespace vs2::game::camera

VS2_GAME_FUNCTION(0x0C0BAA86, camera_action_view_player, game::camera::action_view_player)
VS2_GAME_FUNCTION(0x0C0BAB74, camera_action_view_height, game::camera::action_view_height)
VS2_GAME_FUNCTION(0x0C0BAB3C, camera_count_kick_frames, game::camera::count_kick_frames)
VS2_GAME_FUNCTION(0x0C0BA7F4, camera_choose_action_stance, game::camera::choose_action_stance)
VS2_GAME_FUNCTION(0x0C0BA760, camera_queue_heading, game::camera::queue_heading)
VS2_GAME_FUNCTION(0x0C0B9DA8, camera_enter_action_view, game::camera::enter_action_view)
VS2_GAME_FUNCTION(0x0C0BA93E, camera_face_action, game::camera::face_action)
