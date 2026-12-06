// match_frame_poses_tracks_and_slots: the set-up step of a kick-off formation. It refreshes the poses, plays the
// kick-off track in mode 1, sets up both teams (roles, counters, event latch, formation, player parts and poses),
// begins the event track, resets the HUD panels and the player tables, then lines the 22 players up: the side that
// kicks off (the options record's s8 +10 picks it) at x = -5, the other at x = +5, each in two rows of six and five
// (z 33 and 34) with a starting animation, and finally sets the state timer and counts up the step.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "sh4ctx.h"

namespace vs2::game::match {
namespace {

constexpr uint32_t kCtxWorld = 4, kCtxPlayers = 8, kCtxOptions = 12, kCtxCamera = 28, kCtxStateBytes = 32;
constexpr uint32_t kCtxState = 52, kCtxTeams = 76, kCtxObjects = 196;

constexpr uint32_t kRefreshPoses = 0x0C092784;       // player_refresh_poses()
constexpr uint32_t kChannelLoadSound = 0x0C1246BC;   // snd_channel_load_sound(sound, channel, flags)
constexpr uint32_t kPlayTrack = 0x0C115FE4;          // snd_play_track(track)
constexpr uint32_t kClampSlotIndex = 0x0C0ACDA0;     // match_clamp_slot_index()
constexpr uint32_t kUpdateSlotOffsets = 0x0C0AC7DC;  // match_update_slot_offsets()
constexpr uint32_t kSetStateBytes = 0x0C0C85FA;      // match_set_state_bytes(a, b, c, d)
constexpr uint32_t kClearPendingRoles = 0x0C0FDDF0;  // team_clear_pending_roles(team)
constexpr uint32_t kResetCounters = 0x0C0FD752;      // team_reset_counters(team)
constexpr uint32_t kEventLatch = 0x0C0FD994;         // player_handle_team_event_latch(team, kind)
constexpr uint32_t kChooseFormation = 0x0C0FDC98;    // team_choose_formation(team)
constexpr uint32_t kSetupParts = 0x0C0DFB14;         // player_setup_parts(player)
constexpr uint32_t kPoseRecordInit = 0x0C0DA3DC;     // player_pose_record_init(player)
constexpr uint32_t kResetState = 0x0C0E5374;         // player_reset_state(slot record, team byte)
constexpr uint32_t kStartBlockAction = 0x0C095BF4;   // player_start_block_action(players)
constexpr uint32_t kBeginEventTrack = 0x0C070E30;    // match_begin_event_track(world, x, y, z)
constexpr uint32_t kPlaceScaledPanels = 0x0C0EA02E;  // hud_place_scaled_panels()
constexpr uint32_t kReadStateBytes = 0x0C0F94FA;     // player_read_state_bytes(record)
constexpr uint32_t kResetPlayerTables = 0x0C0E137A;  // team_reset_player_tables()
constexpr uint32_t kAnimSet = 0x0C0DA4E0;            // player_anim_set(player, animation, flags, speed, blend)
constexpr uint32_t kAnimFrame = 0x0C0DA840;          // player_anim_frame(player)
constexpr uint32_t kRandFloatAbs = 0x0C10AA1C;       // rand_float_abs()
constexpr uint32_t kInitTwoParamSets = 0x0C07725A;   // player_init_state_two_param_sets(player)

constexpr uint32_t kLatchKinds = 0x0C17ADC0;         // u8 latch kind per team code (3-byte rows)
constexpr uint32_t kFirstWords = 0x0C2C023C, kSecondWords = 0x0C2C0248;
constexpr uint32_t kKickoffSide = 0x0C25B784;
constexpr uint32_t kPlayerTablesWord = 0x0C29E120;
constexpr uint32_t kUnitScale = 0x0C2C033C, kUnitOffset = 0x0C2C0344, kClearedByte = 0x0C2E4705;
constexpr uint32_t kAnimations = 0x0C139FF4;         // start animations: +0..+8 back row, +12..+20 front row
constexpr uint32_t kTightFlag = 0x0C2855CC;

// Options record (the match record): s8 +8 mode, s8 +10 kick-off side, u8 +11 team, u8 +35 team code; from +36 one
// 36-byte block per side (s8 +8 team code, u8 +24 event flag).
constexpr uint32_t kSideBlocks = 36, kSideBlockBytes = 36, kNoTeam = 37;
// Team record: player numbers from +4 to +44.
constexpr uint32_t kTeamPlayers = 4, kTeamPlayersEnd = 48;
// Player record.
constexpr uint32_t kPlayerTeamByte = 12, kPlayerCode = 14, kPlayerPartsByte = 16, kPlayerKind = 17;
constexpr uint32_t kPlayerFlags = 24, kPlayerHeading = 44, kPlayerX = 1136, kPlayerY = 1140, kPlayerZ = 1144;
constexpr uint32_t kPlayerPose = 1228, kPlayerSlotRecord = 3328;

uint32_t ctx(ContextPointer context, uint32_t offset) { return load<uint32_t>(context.address + offset); }
uint32_t player(ContextPointer context, uint32_t number) { return load<uint32_t>(context.address + kCtxObjects + 4 * number); }

void set_up_team(ContextPointer context, int32_t side) {
    const uint32_t team = load<uint32_t>(context.address + kCtxTeams + 4 * static_cast<uint32_t>(side));
    call_game(kClearPendingRoles, team);
    call_game(kResetCounters, team);
    const uint32_t blockOffset = kSideBlockBytes * static_cast<uint32_t>(side);
    const uint32_t block = ctx(context, kCtxOptions) + kSideBlocks + blockOffset;
    if (load<uint8_t>(block + 24) == 1 && load<int8_t>(block + 8) != kNoTeam) {
        call_game(kEventLatch, team, 0);
    } else {
        const int32_t code = load<int8_t>(ctx(context, kCtxOptions) + kSideBlocks + blockOffset + 8);
        call_game(kEventLatch, team, static_cast<uint32_t>(load<uint8_t>(kLatchKinds + 3 * static_cast<uint32_t>(code))));
    }
    call_game(kChooseFormation, team);
    const uint32_t options = ctx(context, kCtxOptions);
    if (load<int8_t>(options + 8) == 0) {
        const uint32_t other = 1 - signed_index(load<int8_t>(options + 10));
        if (load<int8_t>(options + kSideBlocks + kSideBlockBytes * other + 8) == kNoTeam) {
            const uint32_t index = 4 * (1 - signed_index(load<int8_t>(ctx(context, kCtxOptions) + 10)));
            store<uint32_t>(kFirstWords + index, 1);
            store<uint32_t>(kSecondWords + index, 0);
        }
    }
    for (uint32_t number = team + kTeamPlayers; number < team + kTeamPlayersEnd;) {
        loop_back_edge(0x0C0C42C0);
        const uint32_t record = player(context, load<uint32_t>(number));
        number += 4;
        store<int8_t>(record + kPlayerPartsByte, load<int8_t>(ctx(context, kCtxOptions) + kSideBlocks + blockOffset + 8));
        call_game(kSetupParts, record);
    }
    for (uint32_t number = team + kTeamPlayers; number < team + kTeamPlayersEnd;) {
        loop_back_edge(0x0C0C42EC);
        const uint32_t record = player(context, load<uint32_t>(number));
        number += 4;
        call_game(kPoseRecordInit, record);
        call_game(kResetState, load<uint32_t>(record + kPlayerSlotRecord),
                  static_cast<int32_t>(load<int8_t>(record + kPlayerTeamByte)));
    }
}

// Whether the player's code matches the options record's team code (+35, unsigned) while 0C2855CC (`flag`) is set.
bool tight_player(ContextPointer context, uint32_t record, uint32_t flag) {
    return flag != 0 && static_cast<int32_t>(load<int8_t>(record + kPlayerCode)) ==
                            static_cast<int32_t>(load<uint8_t>(ctx(context, kCtxOptions) + 35));
}

// The common start of a player's line-up: a fresh pose, flags 0x80/0x20 cleared and pose -2; a tight player gets
// heading 8192, flag 0x20 and pose 28, any other heading 0; the height (+1140) is cleared.
void start_line_up(ContextPointer context, uint32_t record) {
    constexpr uint32_t kClearedFlags = ~0xA0u;   // -161
    call_game(kPoseRecordInit, record);
    store<uint32_t>(record + kPlayerFlags, load<uint32_t>(record + kPlayerFlags) & kClearedFlags);
    store<int32_t>(record + kPlayerPose, -2);
    if (tight_player(context, record, load<uint32_t>(kTightFlag))) {
        store<int32_t>(record + kPlayerHeading, 8192);
        store<uint32_t>(record + kPlayerFlags, load<uint32_t>(record + kPlayerFlags) | 0x20);
        store<int32_t>(record + kPlayerPose, 28);
    } else {
        store<int32_t>(record + kPlayerHeading, 0);
    }
    store<float>(record + kPlayerY, 0.0f);
}

// The back-row animation index: 0 for kind 2, else a random 0 or 1 (rand_float_abs() * 2, truncated).
uint32_t back_row_animation(uint32_t record) {
    if (load<int8_t>(record + kPlayerKind) == 2) return 0;
    const float random = call_game<float>(kRandFloatAbs);
    float two = 1.0f;
    two += two;
    return op_ftrc(random * two);
}

}  // namespace

void frame_poses_tracks_and_slots(ContextPointer context) {
    constexpr float kFrontOffset = -2.5f, kBackOffset = -2.0f;
    constexpr float kTightFront = 1.0f, kFront = 0x1.333332p-1f, kTightBack = 0x1.199998p+0f, kBack = 0x1.999998p-1f;
    constexpr float kFrontZ = 33.0f, kBackZ = 34.0f, kSideX = 5.0f;
    constexpr int32_t kPlayers = 22, kTeamSize = 11, kFrontRow = 6;
    const SavedCalleeSavedFloats savedFloats;
    GuestFrame frame(68);   // r8..r13, fr12..fr15, pr and 24 bytes of locals
    call_game(kRefreshPoses);
    if (load<int16_t>(ctx(context, kCtxState) + 8) == 1) {
        call_game(kChannelLoadSound, 489, 11, 4);
        call_game(kPlayTrack, 37);
    }
    call_game(kClampSlotIndex);
    call_game(kUpdateSlotOffsets);
    call_game(kSetStateBytes, 1, 0, 0, 0);
    for (int32_t side = 0; side < 2; ++side) {
        loop_back_edge(0x0C0C41C8);
        set_up_team(context, side);
    }
    const uint32_t players = ctx(context, kCtxPlayers);
    store<int32_t>(players + 44, load<int8_t>(ctx(context, kCtxOptions) + 10));
    store<uint8_t>(kKickoffSide, static_cast<uint8_t>(load<uint32_t>(ctx(context, kCtxPlayers) + 44)));
    const uint32_t kickoff = ctx(context, kCtxPlayers);
    store<uint32_t>(kickoff + 48, load<uint32_t>(kickoff + 44) == 0 ? 1 : 0);
    call_game(kStartBlockAction, ctx(context, kCtxPlayers));
    call_game(kBeginEventTrack, ctx(context, kCtxWorld), 0.0f, 0x1.999998p-4f, 0.0f);
    call_game(kPlaceScaledPanels);
    call_game(kReadStateBytes, ctx(context, kCtxStateBytes));
    store<uint32_t>(kPlayerTablesWord, 255);
    call_game(kResetPlayerTables);
    store<float>(kUnitScale + 4, 1.0f);
    store<float>(kUnitScale, 1.0f);
    store<float>(kUnitOffset + 4, 0.0f);
    store<float>(kUnitOffset, 0.0f);
    store<uint8_t>(kClearedByte, 0);

    // The locals: +0 the animation table, +4 / +8 the first player number of the kicking-off / other side, +12 / +16
    // the first back-row number of the other / kicking-off side, +20 the end of the kicking-off side.
    float sideSign;
    if (load<int8_t>(ctx(context, kCtxOptions) + 10) == 0) {
        store<int32_t>(frame[4], 0);
        store<int32_t>(frame[8], kTeamSize);
        sideSign = 1.0f;
    } else {
        sideSign = -1.0f;
        store<int32_t>(frame[4], kTeamSize);
        store<int32_t>(frame[8], 0);
    }
    const float sideX = sideSign * kSideX;
    store<int32_t>(frame[20], load<int32_t>(frame[4]) + kTeamSize);
    store<int32_t>(frame[16], load<int32_t>(frame[4]) + kFrontRow);
    store<uint32_t>(frame[0], kAnimations);
    store<int32_t>(frame[12], load<int32_t>(frame[8]) + kFrontRow);
    store<uint32_t>(frame[0], kAnimations);

    for (int32_t number = 0; number < kPlayers; ++number) {
        loop_back_edge(0x0C0C440A);
        const uint32_t record = player(context, static_cast<uint32_t>(number));
        const bool kickingOff = number >= load<int32_t>(frame[4]) && number < load<int32_t>(frame[20]);
        uint32_t animation;
        start_line_up(context, record);
        if (kickingOff) {
            // The kicking-off side, at x = -5 (or +5 when the second side kicks off).
            const int32_t place = number - load<int32_t>(frame[4]);
            if (number < load<int32_t>(frame[16])) {
                if (tight_player(context, record, load<uint32_t>(kTightFlag))) {
                    store<float>(record + kPlayerX, (static_cast<float>(place) + kFrontOffset) * kTightFront - sideX);
                    if (load<float>(record + kPlayerX) > 0.0f)
                        store<uint32_t>(record + kPlayerHeading, 0u - load<uint32_t>(record + kPlayerHeading));
                } else {
                    store<float>(record + kPlayerX, (static_cast<float>(place) + kFrontOffset) * kFront - sideX);
                }
                store<float>(record + kPlayerZ, kFrontZ);
                uint32_t row;
                if (number == load<int32_t>(frame[4])) row = 2;
                else row = load<int8_t>(record + kPlayerKind) == 2 ? 1 : 0;
                animation = load<uint32_t>(load<uint32_t>(frame[0]) + 4 * row + 12);
            } else {
                if (tight_player(context, record, load<uint32_t>(kTightFlag))) {
                    store<float>(record + kPlayerX, (static_cast<float>(place - kFrontRow) + kBackOffset) * kTightBack - sideX);
                    store<int32_t>(record + kPlayerHeading, 0.0f > load<float>(record + kPlayerX) ? 14336 : 51200);
                } else {
                    store<float>(record + kPlayerX, (static_cast<float>(place - kFrontRow) + kBackOffset) * kBack - sideX);
                }
                store<float>(record + kPlayerZ, kBackZ);
                const uint32_t row = back_row_animation(record);
                animation = load<uint32_t>(load<uint32_t>(frame[0]) + 4 * row);
            }
        } else {
            // The other side, mirrored.
            const int32_t place = number - load<int32_t>(frame[8]);
            const uint32_t flag = load<uint32_t>(kTightFlag);
            if (number < load<int32_t>(frame[12])) {
                if (tight_player(context, record, flag)) {
                    store<float>(record + kPlayerX, kTightFront * (static_cast<float>(place) + kFrontOffset) + sideX);
                    if (load<float>(record + kPlayerX) > 0.0f)
                        store<uint32_t>(record + kPlayerHeading, 0u - load<uint32_t>(record + kPlayerHeading));
                } else {
                    store<float>(record + kPlayerX, kFront * (static_cast<float>(place) + kFrontOffset) + sideX);
                }
                store<float>(record + kPlayerZ, kFrontZ);
                uint32_t row;
                if (number == load<int32_t>(frame[8])) row = 2;
                else row = load<int8_t>(record + kPlayerKind) == 2 ? 1 : 0;
                animation = load<uint32_t>(load<uint32_t>(frame[0]) + 4 * row + 12);
            } else {
                if (tight_player(context, record, flag)) {
                    store<float>(record + kPlayerX, kTightBack * (static_cast<float>(place - kFrontRow) + kBackOffset) + sideX);
                    store<int32_t>(record + kPlayerHeading, 0.0f > load<float>(record + kPlayerX) ? 14336 : 51200);
                } else {
                    store<float>(record + kPlayerX, kBack * (static_cast<float>(place - kFrontRow) + kBackOffset) + sideX);
                }
                store<float>(record + kPlayerZ, kBackZ);
                const uint32_t row = back_row_animation(record);
                animation = load<uint32_t>(load<uint32_t>(frame[0]) + 4 * row);
            }
        }
        call_game(kAnimSet, record, animation, load<uint32_t>(record + kPlayerFlags), 1.0f, 1.0f);
        call_game(kAnimFrame, record);
    }
    const uint32_t state = ctx(context, kCtxState);
    store<int32_t>(state + 32, load<uint8_t>(ctx(context, kCtxOptions) + 11) == 4 ? 1920 : 480);
    call_game(kInitTwoParamSets, ctx(context, kCtxCamera));
    const uint32_t step = ctx(context, kCtxState) + 20;
    store<int16_t>(step, static_cast<int16_t>(load<int16_t>(step) + 1));
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C0C4172, match_frame_poses_tracks_and_slots, game::match::frame_poses_tracks_and_slots)
