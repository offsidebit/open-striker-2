// The three steps of the sequence whose handlers are the table at 0C13A2B8 (the s16 at +20 of the match state is the
// step): the first lists the active team's three chosen players (the team's +44, +4 and +20 player indices) that are
// free to act, gives each 90 frames and goes on to the second; the second plays the crowd and pose cues at the right
// frames and, once its countdown runs out, lines the players up (the team's three at x = -0.8, 0 and 0.8, y = 34);
// the third draws the marker over the team's +4 player and, at the end, the match info panels before the play phase.
// Plus the event message the second step sends with a timer.
//
// The s32 at +32 of the match state is the countdown of these steps.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "match_record.h"

namespace vs2::game::match {
namespace {

constexpr uint32_t kStepHandlers = 0x0C13A2B8;
constexpr uint32_t kStateStep = 20;        // s16 of the match state
constexpr uint32_t kStateCountdown = 32;   // s32 of the match state
constexpr uint32_t kListCount = 0x0C2E481C, kList = 0x0C2E4820;   // chosen players free to act
constexpr uint32_t kStartFrame = 0x0C2E482C, kCuePhase = 0x0C2E4830;
constexpr uint32_t kEventWord = 0x0C29E120;
constexpr uint32_t kPlayers = 196, kPlayerCount = 22;
constexpr uint32_t kSetStateBytes = 0x0C0C85FA, kPlayEffect = 0x0C11603E, kAnimSet = 0x0C0DA4E0;
constexpr uint32_t kMarkerLayout = 0x0C1A7112;
constexpr uint32_t kMarkerSprite = 19391;
constexpr int8_t kOpponentSlot = 37;

uint32_t state_of(ContextPointer context) { return MatchContext(context).match_state(); }
uint32_t countdown(ContextPointer context) { return load<uint32_t>(state_of(context) + kStateCountdown); }
uint32_t player_at(ContextPointer context, uint32_t index) {
    return load<uint32_t>(context.address + kPlayers + 4 * index);
}

// 0 when the match record's +44 byte is 37, else 1: the side whose team is shown.
uint32_t shown_side(ContextPointer context) {
    return load<int8_t>(load<uint32_t>(context.address + 12) + 44) == kOpponentSlot ? 0 : 1;
}

// The original's halving of a signed value (`cmp/gt`, `addc`, `shar`): rounds towards zero.
int32_t half(int32_t value) { return (value + (0 > value ? 1 : 0)) >> 1; }

// The marker's position: the layout's width and height centred in 80 x 60.
uint32_t marker_x() { return static_cast<uint32_t>(half(80 - static_cast<int32_t>(load<uint8_t>(kMarkerLayout + 4)))); }
uint32_t marker_y() { return static_cast<uint32_t>(half(60 - static_cast<int32_t>(load<uint8_t>(kMarkerLayout + 5)))); }

// Whether player `player` is held (byte +15 of its +3328 record).
int8_t hold_state(uint32_t player) { return load<int8_t>(load<uint32_t>(player + 3328) + 15); }

void count_up_step(ContextPointer context) {
    const uint32_t state = state_of(context);
    store<int16_t>(state + kStateStep, static_cast<int16_t>(load<int16_t>(state + kStateStep) + 1));
}

}  // namespace

// match_step_jump_field20_near_sprite_alloc @0C0C771C: jumps to the handler of the state's step (the table at
// 0C13A2B8).
void kicker_step_dispatch(ContextPointer context) {
    const int32_t step = load<int16_t>(state_of(context) + kStateStep);
    tail_call_game(load<uint32_t>(kStepHandlers + 4 * static_cast<uint32_t>(step)));
}

// match_sprite_alloc_and_state @0C0C772A: state bytes (2, 0, 0, 0), clears 0C29E120, the list count and the cue phase;
// lists those of the side's three chosen players (the other side than the match record's +10 byte) that are not
// held, sets the start frame to 90 per listed player and the countdown to 120 past it, goes to the next step and runs
// it, then shows the marker sprite, plays effects 282 and 283 and puts the controller's player in state 15.
void kicker_list_step(ContextPointer context) {
    constexpr uint32_t kSpriteLayerAlloc = 0x0C122798, kPlayerSetState = 0x0C076ED4;
    GuestFrame frame(28);   // saved r13, pr and macl, 16 bytes of locals
    SavedMacl macl;
    call_game(kSetStateBytes, 2u, 0u, 0u, 0u);
    store<uint32_t>(kEventWord, 0);
    store<uint32_t>(kListCount, 0);
    store<uint32_t>(kCuePhase, 0);
    const int32_t activeSlot = load<int8_t>(load<uint32_t>(context.address + 12) + 10);
    const uint32_t team = load<uint32_t>(context.address + 76 + 4 * static_cast<uint32_t>(1 - activeSlot));
    const uint32_t chosen[3] = {load<uint32_t>(team + 44), load<uint32_t>(team + 4), load<uint32_t>(team + 20)};
    for (const uint32_t index : chosen) {
        loop_back_edge(0x0C0C77CC);   // the loop is entered at its test, which branches back here
        if (hold_state(player_at(context, index)) == 0) {
            store<uint32_t>(kList + 4 * load<uint32_t>(kListCount), index);
            store<uint32_t>(kListCount, load<uint32_t>(kListCount) + 1);
        }
    }
    const uint32_t start = multiply_32(load<uint32_t>(kListCount), 90);
    store<uint32_t>(kStartFrame, start);
    store<uint32_t>(state_of(context) + kStateCountdown, start + 120);
    count_up_step(context);
    {
        // The registers the original leaves for the next step's handler: the list count, the start frame, the end of
        // its local list and the list.
        const int32_t step = load<int16_t>(state_of(context) + kStateStep);
        call_game(load<uint32_t>(kStepHandlers + 4 * static_cast<uint32_t>(step)), kListCount, kStartFrame, frame[16],
                  kList);
    }
    call_game(kSpriteLayerAlloc, 0u, marker_x(), marker_y(), kMarkerSprite);
    call_game(kPlayEffect, 282u);
    call_game(kPlayEffect, 283u);
    call_game(kPlayerSetState, load<uint32_t>(context.address + 28), 15u);
}

// match_crowd_pose_setup @0C0C786E: effect 117 at 90 frames past the start frame; at the start frame state bytes
// (1, 1, 1, 1), sets 0C29E120 to 256, frees the marker, clears bit 9 of every player's +24 and starts the crowd
// reaction of the shown side; from the start frame on, poses the team's +4 player when its kit's +17 byte is 71 or
// more; sets the cue phase (0 before frame 90, 1 before 180 unless one player is listed, 2 with three listed). When
// the countdown runs out: clears 0C2C023C/0C2C0240, state bytes (1, 0, 0, 0), sets up every player's parts with its
// slot's +8 byte, a countdown of 120, every player's +0 cleared, resets the team tables, builds the team's status
// lines, lines the team's three players up (0C139FE8), stores the +44 player's pose pair when 0C2C0244 is 1, sends
// the event with its timer and goes to the next step.
void crowd_pose_setup(ContextPointer context) {
    constexpr uint32_t kPlayEffect3 = 0x0C116052, kFreeAtPosition = 0x0C12287C, kCrowdReaction = 0x0C094618;
    constexpr uint32_t kPoseRecordInit = 0x0C0DA3DC, kSetupParts = 0x0C0DFB14, kResetTeamTables = 0x0C0E137A;
    constexpr uint32_t kBuildStatusLines = 0x0C0FEF96, kMeanExtent = 0x0C0E50E2, kCountOffset = 0x0C0E5108;
    constexpr uint32_t kStorePosePair = 0x0C0E03A0, kSendEventWithTimer = 0x0C09404C;
    constexpr uint32_t kLineUp = 0x0C139FE8, kLineUpFlags = 0x0C2C0248, kPoseFlag = 0x0C2C0244;
    constexpr uint32_t kClearedPair = 0x0C2C023C, kKitBlock = 0x0C2E65A8;
    constexpr float kLineSpacing = 0x1.999998p-1f;   // 0.8 (0x3F4CCCCC)
    constexpr float kLineDepth = 34.0f;
    constexpr uint32_t kClearBit9 = 0xFFFFFDFF, kLineUpKeep = 0xFFFFFF5A;   // -513, -166

    GuestFrame frame(68);   // saved r8..r13, fr12..fr15, pr and macl, 20 bytes of locals
    SavedMacl macl;
    const uint32_t side = shown_side(context);
    const uint32_t team = load<uint32_t>(context.address + 76 + 4 * side);
    if (countdown(context) == load<uint32_t>(kStartFrame) + 90) call_game(kPlayEffect3, 117u);
    if (countdown(context) == load<uint32_t>(kStartFrame)) {
        call_game(kSetStateBytes, 1u, 1u, 1u, 1u);
        store<uint32_t>(kEventWord, 256);
        call_game(kFreeAtPosition, 0u, marker_x(), marker_y(), kMarkerSprite);
        for (uint32_t offset = 0;;) {
            const uint32_t player = load<uint32_t>(context.address + kPlayers + offset);
            offset += 4;
            store<uint32_t>(player + 24, load<uint32_t>(player + 24) & kClearBit9);
            if (offset >= 4 * kPlayerCount) break;
            loop_back_edge(0x0C0C792E);
        }
        call_game(kCrowdReaction, side);
    }
    if (static_cast<int32_t>(countdown(context)) <= static_cast<int32_t>(load<uint32_t>(kStartFrame))) {
        const uint32_t player = player_at(context, load<uint32_t>(team + 4));
        const int32_t kit = load<int16_t>(player + 68);
        const uint32_t kitRecord = load<uint32_t>(load<uint32_t>(context.address + 56) + 4 * static_cast<uint32_t>(kit));
        if (static_cast<int32_t>(load<uint8_t>(kitRecord + 17)) >= 71) {
            call_game(kPoseRecordInit, player);
            const uint32_t flags = load<uint32_t>(player + 24) | 0x2000;
            store<uint32_t>(player + 24, flags);
            call_game(kAnimSet, player, 0u, flags, 1.0f, 1.0f);
        }
    }
    if (static_cast<int32_t>(countdown(context)) < 90) {
        store<uint32_t>(kCuePhase, 0);
    } else if (static_cast<int32_t>(countdown(context)) < 180 && load<uint32_t>(kListCount) != 1) {
        store<uint32_t>(kCuePhase, 1);
    } else if (load<uint32_t>(kListCount) == 3) {
        store<uint32_t>(kCuePhase, 2);
    }

    {
        const uint32_t state = state_of(context);
        const uint32_t left = load<uint32_t>(state + kStateCountdown);
        store<uint32_t>(state + kStateCountdown, left - 1);
        if (left != 0) return;
    }
    store<uint32_t>(kClearedPair + 4, 0);
    store<uint32_t>(kClearedPair, 0);
    call_game(kSetStateBytes, 1u, 0u, 0u, 0u);
    for (uint32_t offset = 0;;) {
        const uint32_t player = load<uint32_t>(context.address + kPlayers + offset);
        const int32_t slot = load<int8_t>(player + 14);
        const uint32_t slotRecord = load<uint32_t>(context.address + 12) + 36 + 36 * static_cast<uint32_t>(slot);
        store<uint8_t>(player + 16, load<uint8_t>(slotRecord + 8));
        call_game(kSetupParts, load<uint32_t>(context.address + kPlayers + offset));
        offset += 4;
        if (offset >= 4 * kPlayerCount) break;
        loop_back_edge(0x0C0C7A1E);
    }
    store<uint32_t>(state_of(context) + kStateCountdown, 120);
    for (uint32_t offset = 0;;) {
        const uint32_t player = load<uint32_t>(context.address + kPlayers + offset);
        offset += 4;
        store<uint32_t>(player, 0);
        if (offset >= 4 * kPlayerCount) break;
        loop_back_edge(0x0C0C7A5A);
    }
    call_game(kResetTeamTables);
    call_game(kBuildStatusLines, team);

    const uint32_t teamBase = multiply_32(side, 11);
    const uint32_t lineUpFlag = kLineUpFlags + 4 * side;
    int32_t place = -1;
    for (uint32_t entry = kLineUp;;) {
        const uint32_t player = player_at(context, load<uint32_t>(entry) + teamBase);
        if (hold_state(player) == 1) {
            store<float>(player + 1136, call_game<float>(kMeanExtent, player));
            store<float>(player + 1144, call_game<float>(kCountOffset, player));
        } else {
            const float x = static_cast<float>(place) * kLineSpacing;
            store<uint32_t>(player + 44, 32768);
            store<float>(player + 1140, 0.0f);
            store<float>(player + 1136, x);
            store<float>(player + 1144, kLineDepth);
            store<uint32_t>(player + 24, load<uint32_t>(player + 24) & kLineUpKeep);
            store<uint32_t>(player + 24, load<uint32_t>(player + 24) | 0x100);
            uint32_t animation = 549;
            if (load<uint32_t>(lineUpFlag) != 0 && load<int8_t>(player + 13) == 4) {
                store<uint8_t>(load<uint32_t>(kKitBlock) + 1, 4);
                animation = 560;
            }
            call_game(kAnimSet, player, animation, load<uint32_t>(player + 24), 1.0f, 1.0f);
        }
        entry += 4;
        store<uint32_t>(player, 1);
        ++place;
        if (entry >= kLineUp + 12) break;
        loop_back_edge(0x0C0C7A9E);
    }
    if (load<uint32_t>(kPoseFlag) == 1) call_game(kStorePosePair, player_at(context, load<uint32_t>(team + 44)));
    call_game(kSendEventWithTimer, side);
    count_up_step(context);
}

// match_camera_hud_match_info @0C0C7BB4: while the HUD shows (+2 of the controller's +36 record), projects the marker
// over the shown team's +4 player with the view matrix and focal length, grown by 1 per frame above 100; at countdown
// 118 plays effect 310 (315 unless 0C2C0244 is 1); when the countdown runs out, draws the match info, side count,
// team scores and time banner, enters the play phase of 0C2E472C and sets every player's +0 to 1.
void camera_hud_match_info(ContextPointer context) {
    constexpr uint32_t kGetViewMatrix = 0x0C114238, kGetFocal = 0x0C1147B6, kProjectMarker = 0x0C0932F2;
    constexpr uint32_t kClearFields = 0x0C093476, kDrawMatchInfo = 0x0C0E928C, kDrawSideCount = 0x0C0EADFA;
    constexpr uint32_t kDrawTeamScores = 0x0C0AD314, kShowTimeBanner = 0x0C0E99A6, kSetPlayPhase = 0x0C0BD8FA;
    constexpr uint32_t kPoseFlag = 0x0C2C0244, kPlayPhase = 0x0C2E472C;
    constexpr int32_t kGrowFrom = 100;
    GuestFrame frame(12);   // saved r13, fr15 and pr
    const uint32_t hud = load<uint32_t>(context.address + 36);
    if (load<int8_t>(hud + 2) != 0) {
        const uint32_t team = load<uint32_t>(context.address + 76 + 4 * shown_side(context));
        const uint32_t player = player_at(context, load<uint32_t>(team + 4));
        float scale = 1.0f;
        if (static_cast<int32_t>(countdown(context)) > kGrowFrom)
            scale += static_cast<float>(static_cast<int32_t>(countdown(context) - kGrowFrom));
        const uint32_t view = call_game<uint32_t>(kGetViewMatrix);
        float focal;
        {
            PushedWords pushed{view};
            focal = call_game<float>(kGetFocal);
        }
        call_game(kProjectMarker, load<uint32_t>(context.address + 36), 7u, view, scale, focal,
                  load<float>(player + 1136), load<float>(player + 1140), load<float>(player + 1144), 255.0f);
    }
    if (countdown(context) == 118) call_game(kPlayEffect, load<uint32_t>(kPoseFlag) == 1 ? 310u : 315u);
    const uint32_t state = state_of(context);
    const uint32_t left = load<uint32_t>(state + kStateCountdown);
    store<uint32_t>(state + kStateCountdown, left - 1);
    if (left != 0) return;
    call_game(kClearFields, load<uint32_t>(context.address + 36));
    call_game(kDrawMatchInfo);
    call_game(kDrawSideCount);
    call_game(kDrawTeamScores);
    call_game(kShowTimeBanner);
    call_game(kSetPlayPhase, load<uint32_t>(kPlayPhase));
    for (uint32_t offset = 0;;) {
        const uint32_t player = load<uint32_t>(context.address + kPlayers + offset);
        offset += 4;
        store<uint32_t>(player, 1);
        if (offset >= 4 * kPlayerCount) break;
        loop_back_edge(0x0C0C7CA8);
    }
}

// match_event_send_with_timer_500 @0C09404C: sends the pending event message (0C2E2060), then sets the event timer
// 0C2E2098 to 500 times the whole part of the float +76 of team `side`.
void send_event_with_timer(uint8_t side, ContextPointer context) {
    constexpr uint32_t kMessageInit = 0x0C094942, kPendingMessage = 0x0C2E2060, kEventTimer = 0x0C2E2098;
    GuestFrame frame(12);   // saved pr and macl, 4 bytes of locals
    SavedMacl macl;
    call_game(kMessageInit, load<uint32_t>(kPendingMessage));
    const uint32_t team = load<uint32_t>(context.address + 76 + 4 * static_cast<uint32_t>(side));
    const uint32_t seconds = op_ftrc(load<float>(team + 76));
    store<uint16_t>(kEventTimer, static_cast<uint16_t>(multiply_s16(seconds, 500)));
}

// match_event_message_init @0C094942: sends the pending event message (0C2E2060, not `message`), then resets
// `message`: +12 and +16 to 120, +20, +4 and +0 to 0, +28 to 1.
void event_message_init(uint32_t message) {
    constexpr uint32_t kSendEventMessage = 0x0C0948D8, kPendingMessage = 0x0C2E2060;
    {
        GuestFrame frame(8);   // saved r13 and pr
        call_game(kSendEventMessage, load<uint32_t>(kPendingMessage));
    }
    store<uint32_t>(message + 12, 120);
    store<uint32_t>(message + 16, 120);
    store<uint32_t>(message + 20, 0);
    store<uint32_t>(message + 4, 0);
    store<uint32_t>(message + 28, 1);
    store<uint32_t>(message + 0, 0);
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C0C771C, match_step_jump_field20_near_sprite_alloc, game::match::kicker_step_dispatch)
VS2_GAME_FUNCTION(0x0C0C772A, match_sprite_alloc_and_state, game::match::kicker_list_step)
VS2_GAME_FUNCTION(0x0C0C786E, match_crowd_pose_setup, game::match::crowd_pose_setup)
VS2_GAME_FUNCTION(0x0C0C7BB4, match_camera_hud_match_info, game::match::camera_hud_match_info)
VS2_GAME_FUNCTION(0x0C09404C, match_event_send_with_timer_500, game::match::send_event_with_timer)
VS2_GAME_FUNCTION(0x0C094942, match_event_message_init, game::match::event_message_init)
