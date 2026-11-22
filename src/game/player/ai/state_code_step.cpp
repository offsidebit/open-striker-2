// The per-frame step of an AI state record while its player is in a state: the shared upkeep (frame counter,
// heading, shot readiness, intercept refresh), then the step of the action the record is in (its code byte +138,
// 2..83), and finally the common tail - a pending pass to a team-mate is armed, a requested state block is saved
// and cleared, and the team's free-ball claim (+952) is updated.
//
// Most action steps compare the player's distance along the action (+1184, and the extra length +1192) with the
// action entry's own length (+116 of the entry) and, once the player is past it, start the ball action, restart
// the ring or hand a cue to the match record. What the codes and cues stand for is only partly known; offsets are
// written out.
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kHeadingStep = 0x0C06C860;          // ai_heading_step(record, player)
constexpr uint32_t kShotReadyUpdate = 0x0C06CC44;      // ai_shot_ready_update(record, player)
constexpr uint32_t kRefreshIntercept = 0x0C06CEEC;     // ai_refresh_intercept(record, player)
constexpr uint32_t kTargetInWindow = 0x0C0686F4;       // ai_target_in_window(record, player) -> 1 when in it
constexpr uint32_t kReleaseModeFlag = 0x0C0702D4;      // ai_release_mode_flag(player, reload)
constexpr uint32_t kSetPending = 0x0C096EEA;           // ai_set_pending(match, side, delay)
constexpr uint32_t kApplyPoseXform = 0x0C0BB88C;       // player_apply_pose_xform(player)
constexpr uint32_t kPoseStep577 = 0x0C0BB9B4;          // pose step for object 577 (player)
constexpr uint32_t kPoseStepB = 0x0C0BBCB8;            // pose step (player)
constexpr uint32_t kPoseStepC = 0x0C0BC246;            // pose step (player)
constexpr uint32_t kPoseStepD = 0x0C0BC008;            // pose step (player)
constexpr uint32_t kPoseStepE = 0x0C0BBAF2;            // pose step (player)
constexpr uint32_t kPoseStepF = 0x0C0BBA6C;            // pose step (player)
constexpr uint32_t kPoseStepG = 0x0C0BC160;            // pose step (player)
constexpr uint32_t kFollowHeading = 0x0C0BC1E4;        // player_follow_heading(player)
constexpr uint32_t kFacingFlag = 0x0C06C6EC;           // (player) -> non-zero sets the record's byte +205
constexpr uint32_t kFaceSelected = 0x0C06D42A;         // ai_face_selected(player)
constexpr uint32_t kPlaySoundA = 0x0C11603E;           // snd_play_se_command_2(id)
constexpr uint32_t kPlaySoundB = 0x0C116052;           // snd_play_se_command_3(id)
constexpr uint32_t kResetSubRecords = 0x0C0AD7DE;      // ai_record_reset_entries(ball)
constexpr uint32_t kSecondMotionRow = 0x0C0B0570;      // player_start_second_motion_row(ball, player, row)
constexpr uint32_t kAdjustAimOffset = 0x0C06746C;      // ai_adjust_aim_offset(record, player)
constexpr uint32_t kBallActionType2 = 0x0C0AFEDA;      // ball_start_action_type2(ball, player, mode)
constexpr uint32_t kBallActionWithTurn = 0x0C0B0094;   // ball_start_action_with_turn(ball, player, mode)
constexpr uint32_t kBallActionTurned = 0x0C0B039C;     // ball_start_action_turned(ball, player, mode)
constexpr uint32_t kRingAtMidpoint = 0x0C067570;       // match_restart_ring_at_midpoint(record, player)
constexpr uint32_t kRingWeighted = 0x0C067618;         // match_restart_ring_weighted(record, player, weight)
constexpr uint32_t kRingAtSidePoint = 0x0C067778;      // match_ring_restart_at_side_point(record, player, code)
constexpr uint32_t kMarkPassCandidates = 0x0C0A48AE;   // ai_mark_pass_candidates(player, value, flag)
constexpr uint32_t kRingLaunch = 0x0C070FA8;           // match_ring_launch(world, side, a, b, x, y, z)
constexpr uint32_t kUpdateAimHeading = 0x0C0678B4;     // ai_update_aim_heading(record, player)
constexpr uint32_t kBlockedByOwner = 0x0C070AA8;       // (record, player) -> 1 keeps the action weight
constexpr uint32_t kActionWeight = 0x0C0E25F4;         // ai_action_weight(ai, entry) -> float
constexpr uint32_t kActionCodeValue = 0x0C070A22;      // match_action_code_value(code) -> float
constexpr uint32_t kSetReach = 0x0C0DAE38;             // player_set_value_4a4_clear_flag_100(player, value)
constexpr uint32_t kRandomAbs = 0x0C10AA1C;            // rand_float_abs() -> [0, 1)
constexpr uint32_t kKickRecordUpdate = 0x0C0F72E8;     // player_kick_record_update(kick, player)
constexpr uint32_t kSetTeamSpeeds = 0x0C0708A8;        // match_set_team_speeds(player)
constexpr uint32_t kStepPadLevel = 0x0C0A4154;         // player_step_pad_level(controller)
constexpr uint32_t kStepPadLevelCpu = 0x0C0A4374;      // the same step for a side without a pad
constexpr uint32_t kBlendOffset = 0x0C068DBA;          // ai_blend_offset(player, partner, flag)
constexpr uint32_t kClearStateBlock = 0x0C0657DC;      // player_clear_state_block(block)

constexpr uint32_t kRestartToggle = 0x0C23ABC0;        // word: which of the two code-30 restarts ran last
constexpr uint32_t kCodeFlags = 0x0C12BF13;            // byte per code, 4 apart: bit 4 lets the team claim
constexpr uint8_t kCodeFlagClaim = 0x10;

// Words of the match context.
constexpr uint32_t kContextWorld = 4;
constexpr uint32_t kContextMatch = 8;
constexpr uint32_t kContextOptions = 12;     // options record: 36-byte team entries from +36
constexpr uint32_t kContextKick = 16;
constexpr uint32_t kContextBall = 20;
constexpr uint32_t kContextControl = 24;
constexpr uint32_t kContextPhaseCode = 28;   // record whose byte +204 is a phase code
constexpr uint32_t kContextPhase = 52;       // record whose signed half-word +16 is the match phase
constexpr uint32_t kContextTeams = 76;       // team record per team slot
constexpr uint32_t kContextControllers = 84; // controller record per team slot
constexpr uint32_t kContextPlayers = 196;    // player record per player number

// World.
constexpr uint32_t kWorldMode = 0;           // signed byte: 2 releases the mode flag at once
constexpr uint32_t kWorldWord24 = 24;
constexpr uint32_t kWorldBall = 14488;       // word: ball record (float +8 is its z)
constexpr uint32_t kWorldWord14496 = 14496;
constexpr uint32_t kWorldOwner = 14504;      // word: number of the player owning the ball
constexpr uint32_t kBallZ = 8;

// Match record.
constexpr uint32_t kMatchPlayer = 60;        // word: a player number, -2 for none
constexpr uint32_t kMatchWord152 = 152;
constexpr uint32_t kMatchCue = 156;          // byte: cue for ai_set_pending
constexpr uint32_t kMatchCueLength = 160;    // word
constexpr uint32_t kMatchPhasePlayer = 176;  // word: player number
constexpr uint32_t kMatchPasser = 188;       // word: number of the passing player
constexpr uint32_t kMatchReceiver = 192;     // word: number of the receiving player, -2 for none
constexpr uint32_t kMatchWord204 = 204;      // word: player number

// Other records of the context.
constexpr uint32_t kKickState = 0, kKickPending = 4, kKickSide = 16;   // kick record words
constexpr uint32_t kBallClaim = 126;         // signed byte of the ball record: -2 while nobody claims it
constexpr uint32_t kBallTargetX = 88, kBallTargetZ = 92;               // floats
// The ball record's launch parameters, named by the argument of match_ring_launch they become.
constexpr uint32_t kBallLaunchFirstFloat = 140, kBallLaunchSecondFloat = 156, kBallLaunchThirdFloat = 152;
constexpr uint32_t kBallLaunchFirstWord = 148, kBallLaunchSecondWord = 144;
constexpr uint32_t kBallWord168 = 168;
constexpr uint32_t kControlCueArmed = 10;    // byte of the control record: a cue may be given
constexpr uint32_t kControlTable = 324;      // bytes of the control record by the player's byte +13
constexpr uint32_t kPhaseCodeByte = 204;
constexpr uint32_t kPhaseCode = 16;
constexpr uint32_t kTeamPartner = 776, kTeamMarker = 796;   // words of a team record: player numbers
constexpr uint32_t kTeamClaim = 952;         // word of a team record: player number claiming, -2 for none
constexpr uint32_t kControllerFlag14 = 14, kControllerFlag23 = 23;    // bytes of a controller record
constexpr uint32_t kControllerRecord = 4, kControllerRing = 36, kControllerWord56 = 56;
constexpr uint32_t kControllerHeading = 116; // signed half-word
constexpr uint32_t kControllerAngleA = 244, kControllerAngleB = 540;  // half-words of the controller's record +4
constexpr uint32_t kOptionsTeams = 36, kOptionsTeamSize = 36, kOptionsHasPad = 24;

// AI state record.
constexpr uint32_t kRecordEntry = 0;         // word: action entry (id word +0)
constexpr uint32_t kRecordWord32 = 32;
constexpr uint32_t kRecordReach = 42;        // byte: set once the reach was given
constexpr uint32_t kRecordStarted = 43;      // byte
constexpr uint32_t kRecordReady = 49;        // byte
constexpr uint32_t kRecordWord108 = 108;
constexpr uint32_t kRecordRequest = 112;     // signed byte: 1 asks for the state block to be saved
constexpr uint32_t kRecordRequested = 113;   // byte
constexpr uint32_t kRecordSaveBlock = 114;   // signed byte: 1 saves the block; cleared every frame
constexpr uint32_t kRecordFacing = 130;      // byte: 0, 1 or 2
constexpr uint32_t kRecordFlag136 = 136;     // signed byte
constexpr uint32_t kRecordCode = 138;        // byte: the action code
constexpr uint32_t kRecordObjectIndex = 140; // u16
constexpr uint32_t kRecordFrames = 144;      // half-word: frames in the action
constexpr uint32_t kRecordEntryValue = 148;  // word: copy of the entry's +8
constexpr uint32_t kRecordWord184 = 184;
constexpr uint32_t kRecordFromAiSet = 202;   // byte
constexpr uint32_t kRecordFacingSet = 205;   // byte
constexpr uint32_t kRecordSavedBlock = 224, kRecordBlock = 276, kRecordBlockBytes = 52;
constexpr uint32_t kRecordExtraLength = 328; // float
constexpr uint32_t kRecordSidePoint = 332;   // word: code for the side-point restart

// Action entry.
constexpr uint32_t kEntryId = 0;
constexpr uint32_t kEntryValuePointer = 8;   // word: record whose half-word +4 must be set
constexpr uint32_t kEntrySound = 20;         // word: sound id
constexpr uint32_t kEntryKind = 24;          // byte
constexpr uint32_t kEntryRate = 96;          // float
constexpr uint32_t kEntryPassValue = 100;    // word
constexpr uint32_t kEntryLength = 116;       // float
constexpr uint32_t kEntryStart = 148;        // float

// Player and his AI record.
constexpr uint32_t kPlayerSide = 12;         // signed byte: player number used by the match records
constexpr uint32_t kPlayerControlIndex = 13; // signed byte
constexpr uint32_t kPlayerTeamSlot = 14;     // signed byte
constexpr uint32_t kPlayerFlags = 24;        // word: bit 0 set by codes 77/78, bit 1 picks a side
constexpr uint32_t kPlayerHeading = 44;      // word
constexpr uint32_t kPlayerObjectIndex = 68;  // signed half-word
constexpr uint32_t kPlayerByte83 = 83;       // bit 7 and bit 2 gate codes 4 and 55/70
constexpr uint32_t kPlayerDistance = 1184;   // float: distance along the action
constexpr uint32_t kPlayerExtra = 1192;      // float: extra length
constexpr uint32_t kPlayerAi = 3328;         // word: AI record
constexpr uint32_t kAiFromAi = 64;           // byte
constexpr uint32_t kAiByte65 = 65;           // signed byte: 2 or 8 set the record's facing byte
constexpr uint32_t kAiWord76 = 76;
constexpr uint32_t kAiByte101 = 101;         // signed byte
constexpr uint32_t kAiByte118 = 118;
constexpr uint32_t kAiHeading = 132;         // signed half-word
constexpr uint32_t kAiRating = 148;          // float
constexpr uint32_t kAiTargetX = 456, kAiTargetZ = 460;   // floats copied from the ball record's target
constexpr uint32_t kAiWord480 = 480, kAiWord484 = 484, kAiWord500 = 500;
constexpr uint32_t kAiPassLock = 832;        // byte: non-zero keeps the pass kind
constexpr uint32_t kAiPassKind = 833;        // byte: 3 for a rated receiver, 4 otherwise

constexpr float kCueMargin = 4.0f;           // past the entry's length by this much a cue is given
constexpr int32_t kNone = -2;
constexpr uint32_t kHalfTurn = 16383, kWideTurn = 12287, kQuarterTurn = 16384;
constexpr uint32_t kLaunchSpread = 4095, kLaunchHeight = 1024;
constexpr float kRatedReceiver = 0x1.333332p-1f;       // game value 0.599999964
constexpr float kLaunchSpeedLow = 0x1.1C71C6p+0f;      // game value 1.11111104
constexpr float kLaunchSpeedHigh = 0x1.AAAAA8p+1f;     // game value 3.33333302
constexpr float kPitchHalfLength = 52.25f;
constexpr float kPitchInnerLength = 0x1.348F5Cp+5f;    // game value 38.5699997

struct Step {
    uint32_t record, player, ai, ctx;

    uint32_t context_word(uint32_t offset) const { return load<uint32_t>(ctx + offset); }
    uint32_t match() const { return context_word(kContextMatch); }
    uint32_t world() const { return context_word(kContextWorld); }
    uint32_t ball() const { return context_word(kContextBall); }
    uint32_t control() const { return context_word(kContextControl); }
    uint32_t entry() const { return load<uint32_t>(record + kRecordEntry); }
    int32_t side() const { return load<int8_t>(player + kPlayerSide); }
    int32_t team_slot() const { return load<int8_t>(player + kPlayerTeamSlot); }
    uint32_t team() const { return context_word(kContextTeams + 4 * static_cast<uint32_t>(team_slot())); }
    uint32_t controller() const { return context_word(kContextControllers + 4 * static_cast<uint32_t>(team_slot())); }
    float distance() const { return load<float>(player + kPlayerDistance); }
    float extra() const { return load<float>(player + kPlayerExtra); }
    float entry_length() const { return load<float>(entry() + kEntryLength); }

    // The player has not yet covered the entry's length.
    bool short_of_entry() const {
        const float length = entry_length();
        return length > distance();
    }
    // The player is past the entry's length by more than `margin`.
    bool past_entry_by(float margin) const {
        const float limit = entry_length() + margin;
        return distance() > limit;
    }
    bool world_mode_two() const { return load<int8_t>(world()) == 2; }
    bool owns_ball() const { return load<uint32_t>(world() + kWorldOwner) == static_cast<uint32_t>(side()); }

    void release_mode_flag(uint32_t reload) const { call_game(kReleaseModeFlag, player, reload); }
    void set_pending(uint32_t delay) const { call_game(kSetPending, match(), side(), delay); }
    void player_call(uint32_t address) const { call_game(address, player); }
    void ball_call(uint32_t address, uint32_t mode) const { call_game(address, ball(), player, mode); }
    void reset_sub_records() const { call_game(kResetSubRecords, ball()); }
    void set_reach(float value) const { call_game(kSetReach, player, value); }
    void mark_pass_candidates() const {
        call_game(kMarkPassCandidates, player, load<uint32_t>(entry() + kEntryPassValue), 1u);
    }

    // The mode flag is released unless the match record names the player (or nobody).
    void release_unless_named() const {
        if (!world_mode_two()) {
            if (load<int32_t>(match() + kMatchPlayer) == kNone) return;
            if (load<uint32_t>(match() + kMatchPlayer) == static_cast<uint32_t>(side())) return;
        }
        release_mode_flag(0);
    }

    // Codes 2 and 8 of the AI record's byte +65 set the facing byte to 2 and 1.
    void copy_facing() const {
        const int8_t value = load<int8_t>(ai + kAiByte65);
        if (value == 2)
            store<uint8_t>(record + kRecordFacing, 2);
        else if (value == 8)
            store<uint8_t>(record + kRecordFacing, 1);
    }

    // A cue is given once per arming of the control record: it is disarmed, the cue stored and handed on.
    bool take_cue_arm() const {
        if (load<int8_t>(control() + kControlCueArmed) == 0) return false;
        store<int8_t>(control() + kControlCueArmed, 0);
        return true;
    }
    void give_cue(uint8_t cue, uint32_t delay, int32_t length) const {
        store<uint8_t>(match() + kMatchCue, cue);
        set_pending(delay);
        store<int32_t>(match() + kMatchCueLength, length);
    }
    // The common ending of the ball actions: past the entry by the margin with an armed cue, the cue is given.
    void cue_when_past(uint8_t cue, uint32_t delay) const {
        if (!past_entry_by(kCueMargin)) return;
        if (!take_cue_arm()) return;
        give_cue(cue, delay, 6);
    }

    // Heading gap between the AI record's heading and the player's, as an unsigned 16-bit magnitude.
    uint32_t heading_gap() const {
        const int32_t gap = static_cast<int16_t>(static_cast<uint32_t>(load<int16_t>(ai + kAiHeading)) -
                                                 load<uint32_t>(player + kPlayerHeading));
        return static_cast<uint32_t>(gap >= 0 ? gap : -gap) & 0xFFFF;
    }

    // Steps the controller's pad level: the side either has a pad or is played by the machine.
    void step_pad_level(uint32_t controllerRecord) const {
        const uint32_t options = context_word(kContextOptions);
        const uint32_t teamEntry = options + kOptionsTeams + kOptionsTeamSize * static_cast<uint32_t>(team_slot());
        if (load<int8_t>(teamEntry + kOptionsHasPad) != 0)
            call_game(kStepPadLevel, controllerRecord);
        else
            call_game(kStepPadLevelCpu, controllerRecord);
    }
};

// Code 64: the control record's byte for the player counts down by 3 while it is at least 4.
void step_code64(const Step& s, int32_t object) {
    const auto entry_byte = [&s]() {
        return s.control() + kControlTable + static_cast<uint32_t>(load<int8_t>(s.player + kPlayerControlIndex));
    };
    const uint8_t value = load<uint8_t>(entry_byte());
    if (object != 473) return;
    if (value < 4) return;
    store<uint8_t>(entry_byte(), static_cast<uint8_t>(value - 3));
}

void step_code14(const Step& s, int32_t object) {
    if (load<uint32_t>(s.match() + kMatchWord204) == static_cast<uint32_t>(s.side()) && object == 16) {
        store<uint8_t>(s.ai + kAiByte118, 1);
    }
    if (object == 578) s.player_call(kApplyPoseXform);
}

void step_code23(const Step& s, int32_t object) {
    if (object == 577) {
        s.player_call(kPoseStep577);
        return;
    }
    const uint32_t phaseRecord = s.context_word(kContextPhaseCode);
    if (object == 33 && load<uint8_t>(phaseRecord + kPhaseCodeByte) == 8) {
        const uint32_t number = load<uint32_t>(s.match() + kMatchPhasePlayer);
        const uint32_t other = s.context_word(kContextPlayers + 4 * number);
        if (load<uint32_t>(load<uint32_t>(other + kPlayerAi) + kAiWord500) == 8) s.player_call(kPoseStepB);
        return;
    }
    if (load<uint8_t>(s.context_word(kContextPhaseCode) + kPhaseCodeByte) != 2) return;
    if (static_cast<uint32_t>(s.side()) == load<uint32_t>(s.match() + kMatchPhasePlayer)) s.player_call(kPoseStepC);
}

void step_code65(const Step& s, int32_t object) {
    if (load<int32_t>(s.ai + kAiWord480) == 0) return;
    if (object == 550)
        s.player_call(kPoseStepD);
    else if (object == 616)
        s.player_call(kFollowHeading);
}

void step_code6(const Step& s, int32_t object) {
    bool release = s.world_mode_two();
    if (!release) {
        const int32_t named = load<int32_t>(s.match() + kMatchPlayer);
        release = named != kNone && static_cast<uint32_t>(named) != static_cast<uint32_t>(s.side());
    }
    if (release) {
        s.release_mode_flag(0);
    } else if (static_cast<uint32_t>(s.side()) != load<uint32_t>(s.context_word(kContextKick) + kKickSide) &&
               static_cast<int32_t>(load<uint16_t>(s.record + kRecordObjectIndex)) == object &&
               s.heading_gap() > kHalfTurn) {
        s.release_mode_flag(1);
    }
    if (load<int8_t>(s.record + kRecordFacing) != 0) return;
    s.copy_facing();
}

void mark_facing(const Step& s) {
    if (call_game<int32_t>(kFacingFlag, s.player) != 0) store<uint8_t>(s.record + kRecordFacingSet, 2);
}

void step_code10(const Step& s, int32_t object) {
    mark_facing(s);
    s.release_unless_named();
    if (load<int8_t>(s.record + kRecordFacing) == 0 && object != 397) s.copy_facing();
    s.player_call(kFaceSelected);
}

// Code 15: the entry's sound plays while the player is within 5 of the entry's length, counting the extra length.
void step_code15(const Step& s) {
    constexpr float kSoundWindow = -5.0f;
    if (load<int8_t>(s.ball() + kBallClaim) != kNone) return;
    const float start = s.entry_length() + kSoundWindow;
    if (start > s.distance()) return;
    const float end = (s.entry_length() + s.extra()) + kSoundWindow;
    if (end > s.distance()) call_game(kPlaySoundA, load<uint32_t>(s.entry() + kEntrySound));
}

// Gives the player the reach `value`, marks the record started and copies the entry's value word.
void start_with_reach(const Step& s, float value) {
    s.set_reach(value);
    store<uint8_t>(s.record + kRecordStarted, 1);
    store<uint32_t>(s.record + kRecordEntryValue, load<uint32_t>(s.entry() + kEntryValuePointer));
}

void request_from_world(const Step& s) {
    store<uint8_t>(s.record + kRecordRequested, 1);
    store<uint32_t>(s.record + kRecordWord108, load<uint32_t>(s.world() + kWorldWord14496));
}

void step_code17(const Step& s, int32_t object) {
    if (object == 338) {
        constexpr float kNear = 12.0f, kRateMargin = -4.0f;
        const float distance = s.distance();
        if (kNear > distance) return;
        const float limit = load<float>(s.entry() + kEntryRate) + kRateMargin;
        if (distance > limit) return;
        if (load<int8_t>(s.ai + kAiByte101) != 1) return;
        start_with_reach(s, s.distance());
        return;
    }
    if (object != 476) return;
    constexpr float kStart = 11.0f;
    const float distance = s.distance();
    if (kStart > distance) return;
    const float end = s.extra() + kStart;
    if (end > distance) request_from_world(s);
}

void step_code31(const Step& s) {
    constexpr float kLead = 10.0f;
    if (s.entry_length() > s.distance()) request_from_world(s);
    if (load<int32_t>(s.match() + kMatchWord152) != 1) return;
    const float limit = s.entry_length() + kLead;
    if (!(s.distance() > limit)) return;
    const uint32_t marker = load<uint32_t>(s.team() + kTeamMarker);
    const uint32_t markerAi = load<uint32_t>(s.context_word(kContextPlayers + 4 * marker) + kPlayerAi);
    s.reset_sub_records();
    call_game(kSecondMotionRow, s.ball(), s.player, 2u);
    store<uint32_t>(markerAi + kAiTargetZ, load<uint32_t>(s.ball() + kBallTargetZ));
    store<uint32_t>(markerAi + kAiTargetX, load<uint32_t>(s.ball() + kBallTargetX));
}

void step_code29(const Step& s) {
    call_game(kAdjustAimOffset, s.record, s.player);
    s.reset_sub_records();
    s.ball_call(kBallActionType2, 1);
    call_game(kRingAtMidpoint, s.record, s.player);
}

// Code 30: the first restart runs while the player is short of the entry; once past it the second one (with a ring
// launch) runs once, the toggle word remembering which ran last.
void step_code30(const Step& s) {
    if (s.short_of_entry()) {
        store<int32_t>(kRestartToggle, 0);
        s.reset_sub_records();
        s.ball_call(kBallActionType2, 1);
        call_game(kRingAtMidpoint, s.record, s.player);
    } else if (!s.short_of_entry() && load<int32_t>(kRestartToggle) == 0) {
        store<int32_t>(kRestartToggle, 1);
        s.reset_sub_records();
        s.ball_call(kBallActionType2, 2);
        store<int32_t>(s.ball() + kBallWord168, 1);
        call_game(kRingAtMidpoint, s.record, s.player);
        s.mark_pass_candidates();
        const uint32_t ball = s.ball();
        const float third = load<float>(ball + kBallLaunchThirdFloat);
        const float second = load<float>(ball + kBallLaunchSecondFloat);
        const float first = load<float>(ball + kBallLaunchFirstFloat);
        const uint32_t secondWord = load<uint32_t>(ball + kBallLaunchSecondWord);
        const uint32_t firstWord = load<uint32_t>(ball + kBallLaunchFirstWord);
        call_game(kRingLaunch, s.world(), s.side(), firstWord, secondWord, first, second, third);
    }
    s.cue_when_past(2, 30);
}

void aim_and_start(const Step& s, uint32_t ballAction) {
    call_game(kUpdateAimHeading, s.record, s.player);
    s.reset_sub_records();
    s.ball_call(ballAction, 1);
}

// Codes 38 and 43: the ball action starts while short of the entry; past it a cue is given.
void start_short_then_cue(const Step& s, uint32_t ballAction, uint8_t cue) {
    if (s.short_of_entry()) {
        s.reset_sub_records();
        s.ball_call(ballAction, 1);
    }
    s.cue_when_past(cue, 30);
}

void step_code4(const Step& s) {
    if ((load<uint8_t>(s.player + kPlayerByte83) & 0x80) != 0 && !s.owns_ball()) {
        if (call_game<int32_t>(kBlockedByOwner, s.record, s.player) == 1) return;
    }
    if (load<int8_t>(s.record + kRecordRequest) != 0) return;
    if (load<int8_t>(s.record + kRecordRequested) != 0) return;
    const float weight = call_game<float>(kActionWeight, s.ai, s.entry());
    if (load<float>(s.player + kPlayerExtra) == weight) return;
    store<float>(s.player + kPlayerExtra, weight);
}

void step_code11(const Step& s) {
    if (load<uint8_t>(s.entry() + kEntryKind) != 1) return;
    s.cue_when_past(3, 0);
}

// Codes 57 and 59: the team's partner gets the code's reach when it lies between his distance and the end of the
// extra length.
void step_code57(const Step& s) {
    if (load<uint32_t>(s.team() + kTeamPartner) != static_cast<uint32_t>(s.side())) return;
    const float reach = call_game<float>(kActionCodeValue, load<uint32_t>(s.entry() + kEntryId));
    if (reach == 0.0f) return;
    const float distance = s.distance();
    if (!(reach > distance)) return;
    const float end = distance + s.extra();
    if (reach > end) return;
    s.set_reach(reach);
    store<uint8_t>(s.record + kRecordReach, 1);
}

// Codes 55 and 70: on every eighth unit of distance, one random draw in two plays one of two sounds.
void step_code55(const Step& s) {
    constexpr float kHalf = 0.5f;
    if ((load<uint8_t>(s.player + kPlayerByte83) & 4) == 0) return;
    if ((op_ftrc(s.distance()) & 7) != 0) return;
    if (!(call_game<float>(kRandomAbs) > kHalf)) return;
    call_game(kPlaySoundB, call_game<float>(kRandomAbs) > kHalf ? 129u : 128u);
}

// Gives the reach `limit` when the player is within it but the extra length takes him beyond it.
bool reach_limit(const Step& s, float distance, float extra, float limit) {
    if (!(limit > distance)) return false;
    const float end = distance + extra;
    if (limit > end) return false;
    s.set_reach(limit);
    store<uint8_t>(s.record + kRecordReach, 1);
    return true;
}

void step_code34(const Step& s) {
    if (load<int16_t>(s.player + kPlayerObjectIndex) == 180) {
        const float distance = s.distance();
        const float extra = s.extra();
        const bool reached = load<int8_t>(s.record + kRecordFlag136) == 1 && reach_limit(s, distance, extra, 42.0f);
        if (!reached && s.owns_ball()) reach_limit(s, distance, extra, 36.0f);
    }
    if (load<int16_t>(s.player + kPlayerObjectIndex) != 506) return;
    if (s.past_entry_by(3.0f) && !s.owns_ball()) {
        s.release_mode_flag(1);
        return;
    }
    if (s.heading_gap() > kHalfTurn) {
        s.release_mode_flag(1);
        return;
    }
    if (!(load<float>(s.ai + kAiRating) > 0.5f)) return;
    if (s.heading_gap() > kWideTurn) s.release_mode_flag(1);
}

void step_kick_handover(const Step& s) {
    if (!s.short_of_entry()) return;
    const uint32_t kick = s.context_word(kContextKick);
    if (load<int32_t>(kick + kKickState) != 1) return;
    if (load<int32_t>(s.context_word(kContextKick) + kKickPending) != 0) return;
    call_game(kKickRecordUpdate, s.context_word(kContextKick), s.player);
}

void step_code50(const Step& s) {
    constexpr uint8_t kCueCode50 = 3, kCueOther = 7;
    constexpr int16_t kPhaseWait = 9;
    constexpr uint32_t kWaitDelay = 600;
    if (s.past_entry_by(kCueMargin) && load<int8_t>(s.control() + kControlCueArmed) != 0) {
        if (load<uint8_t>(s.record + kRecordCode) == 50) {
            store<int8_t>(s.control() + kControlCueArmed, 0);
            store<uint8_t>(s.match() + kMatchCue, kCueCode50);
            s.set_pending(0);
        } else if (load<int16_t>(s.context_word(kContextPhase) + kPhaseCode) == kPhaseWait) {
            store<uint8_t>(s.match() + kMatchCue, kCueOther);
            s.set_pending(kWaitDelay);
        } else {
            store<int8_t>(s.control() + kControlCueArmed, 0);
            store<uint8_t>(s.match() + kMatchCue, kCueOther);
            s.set_pending(0);
        }
        store<int32_t>(s.match() + kMatchCueLength, 6);
    }
    step_kick_handover(s);
}

void step_code72(const Step& s) {
    const uint32_t controller = s.controller();
    if (load<int8_t>(controller + kControllerFlag14) != 0) return;
    const uint32_t angles = load<uint32_t>(controller + kControllerRecord);
    const int32_t gap = static_cast<int16_t>(static_cast<uint32_t>(load<int16_t>(angles + kControllerAngleA)) -
                                             static_cast<uint32_t>(load<int16_t>(angles + kControllerAngleB)));
    const uint32_t magnitude = static_cast<uint32_t>(gap >= 0 ? gap : -gap) & 0xFFFF;
    if (magnitude > kQuarterTurn) store<uint8_t>(controller + kControllerFlag23, 1);
}

void restart_cue(const Step& s, uint32_t delay) {
    store<uint8_t>(s.match() + kMatchCue, 6);
    s.set_pending(delay);
    store<int32_t>(s.match() + kMatchCueLength, 4);
}

void step_code77(const Step& s) {
    const uint32_t controller = s.controller();
    if (load<int32_t>(controller + kControllerRing) != 0) {
        const float covered = s.distance() - load<float>(s.entry() + kEntryStart);
        float weight;
        if (covered > 0.0f)
            weight = load<float>(s.entry() + kEntryRate) / covered;
        else
            weight = 0.0f;
        call_game(kRingWeighted, s.record, s.player, weight);
        restart_cue(s, 60);
        s.player_call(kSetTeamSpeeds);
        // Near either end of the pitch, or well inside it, the player's flag bit 0 is set.
        const float ballZ = std::fabs(load<float>(load<uint32_t>(s.world() + kWorldBall) + kBallZ));
        bool mark = ballZ > kPitchHalfLength;
        if (!mark) mark = kPitchInnerLength > std::fabs(load<float>(load<uint32_t>(s.world() + kWorldBall) + kBallZ));
        if (mark) store<uint32_t>(s.player + kPlayerFlags, load<uint32_t>(s.player + kPlayerFlags) | 1);
        return;
    }
    const float end = load<float>(s.record + kRecordExtraLength) + s.extra();
    if (s.distance() > end) {
        if (load<int16_t>(load<uint32_t>(s.entry() + kEntryValuePointer) + 4) == 0) return;
        start_with_reach(s, s.distance() + s.extra());
        return;
    }
    if (load<int32_t>(controller + kControllerWord56) == 0) return;
    store<uint32_t>(s.record + kRecordWord184,
                    load<uint32_t>(load<uint32_t>(controller + kControllerRecord) + kControllerAngleB));
    if (s.distance() == 5.0f) call_game(kPlaySoundA, 266u);
}

void step_code75(const Step& s, int32_t object) {
    const uint32_t controller = s.controller();
    if (load<int32_t>(controller + kControllerRing) != 0) {
        if (object == 691)
            call_game(kRingWeighted, s.record, s.player, 1.0f);
        else
            call_game(kRingAtSidePoint, s.record, s.player, load<uint32_t>(s.record + kRecordSidePoint));
        restart_cue(s, 60);
        s.player_call(kSetTeamSpeeds);
        return;
    }
    if (!s.owns_ball()) return;
    if (load<int32_t>(s.world() + kWorldWord24) != 0) return;
    s.mark_pass_candidates();
    call_game(kRingLaunch, s.world(), s.side(), load<uint32_t>(s.record + kRecordWord32), 0u, kLaunchSpeedLow, 0.0f,
              0.0f);
}

void step_code82(const Step& s, int32_t object) {
    const uint32_t controller = s.controller();
    const float limit = object == 688 ? 27.0f : 32.0f;
    const bool sideBit = ((load<uint32_t>(s.player + kPlayerFlags) >> 1) & 1) != 0;
    if (limit > s.distance()) {
        call_game(kRingAtSidePoint, s.record, s.player, sideBit ? 6u : 8u);
        s.step_pad_level(controller);
    } else if (s.world_mode_two()) {
        const int32_t spread = ((load<uint32_t>(s.player + kPlayerFlags) >> 1) & 1) != 0
                                   ? static_cast<int32_t>(kLaunchSpread)
                                   : -static_cast<int32_t>(kLaunchSpread);
        const uint32_t angle =
            (static_cast<uint32_t>(load<int16_t>(controller + kControllerHeading)) + static_cast<uint32_t>(spread)) &
            0xFFFF;
        s.mark_pass_candidates();
        call_game(kRingLaunch, s.world(), s.side(), angle, kLaunchHeight, kLaunchSpeedHigh, 0.0f, 0.0f);
    }
    if (s.past_entry_by(kCueMargin)) return;
    restart_cue(s, 5);
    s.player_call(kSetTeamSpeeds);
}

void step_code83(const Step& s) {
    if (s.short_of_entry()) {
        const uint32_t controller = s.controller();
        call_game(kRingAtSidePoint, s.record, s.player, load<uint32_t>(s.record + kRecordSidePoint));
        s.step_pad_level(controller);
    }
    if (s.past_entry_by(kCueMargin)) return;
    restart_cue(s, 5);
    s.player_call(kSetTeamSpeeds);
}

// Codes without a step of their own: in the restart phase some entry ids get a pose step, in phases 14 and 16 the
// ids 610 and 549 get one unless the AI record's word +484 is 10.
void step_default(const Step& s) {
    constexpr int16_t kPhaseRestart = 10, kPhaseKickOff = 14, kPhaseSixteen = 16;
    const int16_t phase = load<int16_t>(s.context_word(kContextPhase) + kPhaseCode);
    if (phase == kPhaseRestart) {
        const int32_t id = load<int32_t>(s.entry() + kEntryId);
        if (id == 628 || id == 629 || id == 625 || id == 626) {
            s.player_call(kPoseStepE);
        } else if (id == 551 || id == 552 || id == 627 || id == 635) {
            s.player_call(kPoseStepB);
        } else if (id == 575) {
            s.player_call(kPoseStepF);
        } else if (id == 567) {
            s.player_call(kPoseStepG);
        } else if (id == 906) {
            if (load<uint8_t>(s.context_word(kContextPhaseCode) + kPhaseCodeByte) == 2 &&
                static_cast<uint32_t>(s.side()) == load<uint32_t>(s.match() + kMatchPhasePlayer)) {
                s.player_call(kPoseStepC);
            }
        }
    } else if (phase == kPhaseKickOff || phase == kPhaseSixteen) {
        const int32_t id = load<int32_t>(s.entry() + kEntryId);
        if ((id == 610 || id == 549) && load<int32_t>(s.ai + kAiWord484) != 10) s.player_call(kPoseStepD);
    }
}

// The common tail. A pass of entry 397 from this player to a named receiver gives the receiver's AI record its pass
// kind (3 when rated above 0.6, unless locked) and, for kind 4 and the receiver's object 879, blends the offset.
// Then a requested state block is saved and cleared, and the team claims a free ball for codes flagged for it.
void finish_step(const Step& s) {
    constexpr int32_t kPassEntry = 397;
    constexpr uint8_t kPassRated = 3, kPassPlain = 4;
    const uint32_t match = s.match();
    if (load<int32_t>(s.entry() + kEntryId) == kPassEntry &&
        load<uint32_t>(match + kMatchPasser) == static_cast<uint32_t>(s.side()) &&
        load<int32_t>(s.match() + kMatchReceiver) != kNone) {
        const uint32_t receiver = s.context_word(kContextPlayers + 4 * load<uint32_t>(s.match() + kMatchReceiver));
        const uint32_t receiverAi = load<uint32_t>(receiver + kPlayerAi);
        if (load<int8_t>(receiverAi + kAiPassLock) == 0) {
            store<uint8_t>(receiverAi + kAiPassKind,
                           load<float>(receiverAi + kAiRating) > kRatedReceiver ? kPassRated : kPassPlain);
        }
        if (load<uint8_t>(receiverAi + kAiPassKind) == kPassPlain &&
            load<int16_t>(receiver + kPlayerObjectIndex) == 879) {
            call_game(kBlendOffset, s.player, receiver, (load<uint32_t>(s.player + kPlayerFlags) >> 1) & 1);
        }
    }

    if (load<int8_t>(s.record + kRecordRequest) == 1 && load<int8_t>(s.record + kRecordRequested) == 0 &&
        load<int8_t>(s.record + kRecordSaveBlock) == 1) {
        copy_struct_words(s.record + kRecordSavedBlock, s.record + kRecordBlock, kRecordBlockBytes);
        call_game(kClearStateBlock, s.record + kRecordBlock);
    }
    store<uint8_t>(s.record + kRecordSaveBlock, 0);

    if (load<int8_t>(s.ball() + kBallClaim) != kNone) return;
    const uint32_t code = load<uint8_t>(s.record + kRecordCode);
    if ((load<int8_t>(kCodeFlags + 4 * code) & kCodeFlagClaim) == 0) return;
    const uint32_t team = s.team();
    if (load<int32_t>(team + kTeamClaim) == kNone) {
        store<int32_t>(team + kTeamClaim, s.side());
    } else if (load<int8_t>(s.ball() + kBallClaim) == kNone) {
        store<int32_t>(team + kTeamClaim, kNone);
    }
}

}  // namespace

// ai_state_code_step @0C06B4BC (see the file comment).
void state_code_step(uint32_t record, uint32_t player, ContextPointer context) {
    constexpr uint8_t kFirstCode = 2, kCodeCount = 82;
    GuestFrame frame(40);  // r8-r13, fr14, fr15, pr and the player's object index kept at +0
    const Step s{record, player, load<uint32_t>(player + kPlayerAi), context.address};
    const int32_t object = load<int16_t>(player + kPlayerObjectIndex);
    store<int16_t>(record + kRecordFrames, static_cast<int16_t>(load<int16_t>(record + kRecordFrames) + 1));
    call_game(kHeadingStep, record, player);
    if (load<int8_t>(s.ai + kAiFromAi) != 0) store<uint8_t>(record + kRecordFromAiSet, 1);
    if (load<int32_t>(s.ai + kAiWord76) == 0) store<uint8_t>(record + kRecordReady, 0);
    call_game(kShotReadyUpdate, record, player);
    call_game(kRefreshIntercept, record, player);
    if (call_game<int32_t>(kTargetInWindow, record, player) == 1) store<uint8_t>(record + kRecordReady, 0);
    if (load<int16_t>(s.context_word(kContextPhase) + kPhaseCode) != 2 || load<int32_t>(s.ai + kAiWord480) != 0) {
        s.release_mode_flag(1);
    }

    const uint32_t code = load<uint8_t>(record + kRecordCode);
    switch (code - kFirstCode < kCodeCount ? code : 0) {
        case 2:
            if (object == 579) s.player_call(kApplyPoseXform);
            break;
        case 4: step_code4(s); break;
        case 6: step_code6(s, object); break;
        case 7:
            mark_facing(s);
            s.release_unless_named();
            break;
        case 8:
        case 9: s.release_unless_named(); break;
        case 10: step_code10(s, object); break;
        case 11:
        case 48: step_code11(s); break;
        case 14: step_code14(s, object); break;
        case 15: step_code15(s); break;
        case 17: step_code17(s, object); break;
        case 23: step_code23(s, object); break;
        case 27:
        case 28:
        case 61:
        case 62: step_kick_handover(s); break;
        case 29: step_code29(s); break;
        case 30: step_code30(s); break;
        case 31: step_code31(s); break;
        case 34: step_code34(s); break;
        case 35:
        case 36:
        case 37: aim_and_start(s, kBallActionWithTurn); break;
        case 38: start_short_then_cue(s, kBallActionWithTurn, 4); break;
        case 39: s.cue_when_past(4, 90); break;
        case 40:
        case 41:
        case 42: aim_and_start(s, kBallActionTurned); break;
        case 43: start_short_then_cue(s, kBallActionTurned, 5); break;
        case 44: s.cue_when_past(5, 30); break;
        case 45:
        case 46:
        case 47:
        case 51:
        case 52:
        case 53: call_game(kUpdateAimHeading, record, player); break;
        case 49: s.cue_when_past(3, 0); break;
        case 50:
        case 54: step_code50(s); break;
        case 55:
        case 70: step_code55(s); break;
        case 57:
        case 59: step_code57(s); break;
        case 64: step_code64(s, object); break;
        case 65: step_code65(s, object); break;
        case 72: step_code72(s); break;
        case 75:
        case 80:
        case 81: step_code75(s, object); break;
        case 77:
        case 78: step_code77(s); break;
        case 82: step_code82(s, object); break;
        case 83: step_code83(s); break;
        default: step_default(s); break;
    }
    finish_step(s);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C06B4BC, ai_state_code_step, game::player::state_code_step)
