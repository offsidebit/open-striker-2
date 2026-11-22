// The replay camera director: where the camera stands during each shot of a goal replay and, while a replay plays
// back (capture mode 5), the replay's presentation - its playback speed, slow motion and freezes, the offside line
// and the goal-of-the-day result sprites.
//
// A goal replay is cut into shots. The replay code picks the shot code (camera record +206, 0..54) and resets the
// shot's step (+208); camera_replay_shot_step runs once a frame while the camera record is in state 11:
//   1. placement: one handler per shot code (table A of the original, 55 entries). Most shots set themselves up in
//      step 0 (advancing the step) and then move the camera a little every frame in step 1 or later steps;
//   2. presentation (playback only): a second handler per shot code (table B) that says when the playback rate
//      should change and how - a target rate in 1/256 frames per tick at +212, the frame at which the saved camera
//      position comes back (0C29E144), slow-motion or freeze counts (0C29E140);
//   3. the timing step: it advances the replay's event cursor and moves the playback rate toward the target.
// The camera code aims the camera at its look-at point (+24..+32); the director only reads that point.
//
// Pitch coordinates: x runs between the goals (goal lines at +-52.5), z across the pitch (touchlines at +-34), y up.
#include <cmath>
#include <cstdint>

#include "abi.h"
#include "gfx/vector_unit.h"
#include "guest.h"
#include "libc/runtime.h"
#include "math/fsca.h"
#include "sh4ctx.h"

namespace vs2::game::camera {
namespace {

// Replay state.
constexpr uint32_t kCaptureMode = 0x0C29E168;        // s8; 5 while a replay plays back
constexpr int8_t kPlaybackMode = 5;
constexpr uint32_t kPlaybackRate = 0x0C29E120;       // s32: frames per tick in 1/256 (256: normal speed)
constexpr uint32_t kReplayFrame = 0x0C29E128;        // s32: the frame being played, relative to the record
constexpr uint32_t kRateFraction = 0x0C29E12C;       // s32: the sub-frame fraction (0..255)
constexpr uint32_t kSlowMotion = 0x0C29E140;         // s32: < 0 slow motion counting up, > 0 freeze counting down
constexpr uint32_t kRestoreFrame = 0x0C29E144;       // s32: frame at which the saved camera position comes back
constexpr uint32_t kRecordIndex = 0x0C29E15A;        // u8: goal record being played
constexpr uint32_t kRecordCount = 0x0C29E15B;        // s8
constexpr uint32_t kTargetChangeFrame = 0x0C29E16C;  // u16: frame of the offside shot's camera change (+2)
constexpr uint32_t kDisplayClock = 0x0C29E19E;       // u16: frames since the result screen started
constexpr uint32_t kEventCursor = 0x0C29EC68;        // u8: event of the goal record the replay has reached
constexpr uint32_t kGoalRecords = 0x0C29E1A0;        // goal records, 120 bytes each
constexpr uint32_t kGoalRecordSize = 120;
constexpr uint32_t kReplayBallX = 0x0C29DD28, kReplayBallY = 0x0C29DD2C, kReplayBallZ = 0x0C29DD30;
constexpr int32_t kNormalRate = 256;
constexpr int32_t kNoRestore = 99999;
constexpr int32_t kNoEvent = -2;

// The goal-of-the-day classification of the replayed goal (goal_evaluate.cpp).
constexpr uint32_t kShotBallY = 0x0C2E4880, kShotBallZ = 0x0C2E4884;   // the ball at the shot
constexpr uint32_t kLastBallZ = 0x0C2E4890;                            // the ball at the last touch
constexpr uint32_t kShotDistance = 0x0C2E4894;       // float
constexpr uint32_t kShotEvent = 0x0C2E4898;          // s32 event index of the shot
constexpr uint32_t kScorerEvent = 0x0C2E489C;        // s32 event index of the scorer's touch, -2 when none

// Presentation data.
constexpr uint32_t kSideStates = 0x0C25B73C;         // u32 per side
constexpr int32_t kSideState2047 = 2047;
constexpr uint32_t kLanguage = 0x0C2DB4B4;           // s8: saved language, picks the commentary samples
constexpr uint32_t kHudPassCount = 0x0C2E46F8;       // s32
constexpr uint32_t kTitleSprite = 0x0C19320C;        // the result title's sprite
constexpr uint32_t kOffsideCounter = 0x0C1932D4;     // s32: frames the offside shot has been held
constexpr uint32_t kOffsideCameraX = 0x0C2854C0, kOffsideCameraZ = 0x0C2854C4;
constexpr uint32_t kLayoutWidths = 0x0C1A2A9C;       // layout table +4: u8 width, 6 bytes per sprite frame
constexpr uint32_t kSpriteFrameMask = 0xFFFFBFFF;    // bit 14 of a sprite frame is a flag, not part of the index
constexpr uint32_t kResultSounds = 0x0C141070, kResultSoundsAlternate = 0x0C141090;   // u32 per step
constexpr uint32_t kRankSprites = 0x0C1410D0, kRankSpritesAlternate = 0x0C141110;     // 8 bytes per step
constexpr uint32_t kStepSprites = 0x0C141150;        // per step: a count, then (frame, x, y) halfword triples
constexpr uint32_t kStepTimes = 0x0C141190;          // s16 per step: display clock at which the step shows

// Game functions called.
constexpr uint32_t kReadBallFrame = 0x0C0D09F8;      // replay_read_kind1_record(frame, fraction): ball -> 0C29DD28
constexpr uint32_t kSetSlotField36 = 0x0C0AD2F4;     // match_set_slot_field_36(slot, value)
constexpr uint32_t kStepTowardTarget = 0x0C07A2A8;   // player_step_toward_target_clamped(record)
constexpr uint32_t kAnglesToDirection = 0x0C0906B8;  // math_sincos_angle(pitch, yaw, &side, &up; &forward)
constexpr uint32_t kRandUnit = 0x0C10AA1C;           // rand_float_abs()
constexpr uint32_t kPlaySoundA = 0x0C11603E;         // snd_play_se_command_2(sound)
constexpr uint32_t kPlaySoundB = 0x0C116052;         // snd_play_se_command_3(sound)
constexpr uint32_t kHudSetDefaults = 0x0C0932C6;     // hud_record_set_default_fields(hud)
constexpr uint32_t kHudClearFields = 0x0C093476;     // hud_clear_fields(hud)
constexpr uint32_t kHudSparkleRows = 0x0C08F3F4;     // hud_draw_sprite_17866_rows()
constexpr uint32_t kHudSetGauge = 0x0C08E58C;        // hud_set_gauge_value(index, kind, value, maximum)
constexpr uint32_t kTransformSlots = 0x0C0D2E6C;     // camera_clock_keyframe_path(camera)
constexpr uint32_t kSpriteAlloc = 0x0C122798;        // sprite_layer_alloc(layer, x, y, frame)
constexpr uint32_t kSpriteFree = 0x0C12287C;         // sprite_layer_free_at_position(layer, x, y, frame)
constexpr uint32_t kScreenTop = 0x0C12251A;          // gd_status_second_word_get(): a y offset for the sprites
constexpr uint32_t kLookAtSave = 0x0C076E9C;         // gfx_camera_look_at_obj_save(object)
constexpr uint32_t kLineSetup = 0x0C114400;          // sub_0c114400()
constexpr uint32_t kLineStateA = 0x0C02D3E0;         // gfx_set_line_segment_length(value)
constexpr uint32_t kLineStateB = 0x0C02D3F0;         // gfx_set_line_width(value)
constexpr uint32_t kDrawLine = 0x0C02D360;           // gfx_draw_line(from, to, colour)

// Match context.
constexpr uint32_t kWorld = 4;                       // world block: +14488 the ball object, +14752 a side word
constexpr uint32_t kWorldBall = 14488, kWorldSideWord = 14752;
constexpr uint32_t kPlayBlock = 8;                   // +112 u32 mode word, +116/+117 s8 and +128 u32 player slots
constexpr uint32_t kCameraObject = 28;
constexpr uint32_t kVenue = 32;                      // pointer to a byte; 5 selects the tighter orbit of shot 35
constexpr uint32_t kHud = 36;
constexpr uint32_t kMatchState = 52;                 // +4, +16, +20 s16 codes, +32 u32
constexpr uint32_t kTeams = 76;                      // two team record pointers
constexpr uint32_t kPlayers = 196;                   // the 22 player record pointers

// Player and team records.
constexpr uint32_t kPlayerSide = 14;                 // s8
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;
constexpr uint32_t kTeamAnchorPlayer = 4;            // u32 player index (presumably the goalkeeper)
constexpr uint32_t kTeamNearSlot = 58, kTeamFarSlot = 59;   // s8 indices into the team's offset table
constexpr uint32_t kTeamOffsets = 64;                // floats

constexpr float kLowestHeight = 0x1.999998p-4f;      // 0.1 (0x3DCCCCCC): no shot takes the camera lower

// The camera record the director moves.
class ReplayCamera : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    float x() const { return load<float>(at(0)); }
    float y() const { return load<float>(at(4)); }
    float z() const { return load<float>(at(8)); }
    void set_x(float value) const { store<float>(at(0), value); }
    void set_y(float value) const { store<float>(at(4), value); }
    void set_z(float value) const { store<float>(at(8), value); }
    float look_x() const { return load<float>(at(24)); }   // the point the camera aims at
    float look_y() const { return load<float>(at(28)); }
    float look_z() const { return load<float>(at(32)); }
    void set_byte_92(uint8_t value) const { store<uint8_t>(at(92), value); }   // set by shot 13; meaning unknown
    uint8_t shot() const { return load<uint8_t>(at(206)); }
    uint8_t step() const { return load<uint8_t>(at(208)); }
    int8_t signed_step() const { return load<int8_t>(at(208)); }
    void set_step(uint8_t value) const { store<uint8_t>(at(208), value); }
    void advance_step() const { store<uint8_t>(at(208), static_cast<uint8_t>(signed_step() + 1)); }
    void step_back() const { store<uint8_t>(at(208), static_cast<uint8_t>(signed_step() - 1)); }
    uint8_t list_cursor() const { return load<uint8_t>(at(209)); }    // the result shot's sprite-list position
    int8_t signed_list_cursor() const { return load<int8_t>(at(209)); }
    void set_list_cursor(uint8_t value) const { store<uint8_t>(at(209), value); }
    uint16_t counter() const { return load<uint16_t>(at(210)); }      // a per-shot frame counter or angle
    int16_t signed_counter() const { return load<int16_t>(at(210)); }
    void set_counter(int32_t value) const { store<uint16_t>(at(210), static_cast<uint16_t>(value)); }
    int16_t target_rate() const { return load<int16_t>(at(212)); }    // > 0 a rate to reach, <= 0 a rate change
    void set_target_rate(int32_t value) const { store<uint16_t>(at(212), static_cast<uint16_t>(value)); }
    float saved_x() const { return load<float>(at(216)); }            // a remembered position
    float saved_y() const { return load<float>(at(220)); }
    float saved_z() const { return load<float>(at(224)); }
    void set_saved_x(float value) const { store<float>(at(216), value); }
    void set_saved_y(float value) const { store<float>(at(220), value); }
    void set_saved_z(float value) const { store<float>(at(224), value); }
    float scratch() const { return load<float>(at(228)); }            // a distance, ratio or step of the shot
    void set_scratch(float value) const { store<float>(at(228), value); }
    int8_t hold() const { return load<int8_t>(at(232)); }
};

// An event of a goal record: one touch of the ball in the build-up.
class GoalEvent : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    int16_t frame() const { return load<int16_t>(at(0)); }
    int8_t player_slot() const { return load<int8_t>(at(2)); }
    int8_t side() const { return load<int8_t>(at(3)); }
    uint32_t kind() const { return bitfield_extract_u32(at(8), 0x0205); }
    uint32_t kind_low_bits() const { return bitfield_extract_u32(at(8), 0x0002); }
    bool flag_6() const { return (load<int8_t>(at(8)) & 0x40) != 0; }
};

// The goal record being replayed.
class GoalRecord : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    uint16_t length() const { return load<uint16_t>(at(0)); }        // recorded frames
    uint16_t start() const { return load<uint16_t>(at(2)); }
    int32_t event_count() const { return load<int8_t>(at(10)) & 0x1F; }
    uint32_t scoring_side() const { return bitfield_extract_s16(at(10), 0x0402); }
    uint32_t slot_field(uint32_t packed) const { return bitfield_extract_u32(at(16), packed); }
    // Event `index` (-1 addresses the word before the list, as the original's index arithmetic does).
    GoalEvent event(int32_t index) const { return GoalEvent(at(24) + 4 * static_cast<uint32_t>(2 * index + index)); }
};

// The match ball object: re-read through the world block at every access, as the original does.
uint32_t ball_object(uint32_t context) { return load<uint32_t>(load<uint32_t>(context + kWorld) + kWorldBall); }
float ball_x(uint32_t context) { return load<float>(ball_object(context) + 8); }
float ball_y(uint32_t context) { return load<float>(ball_object(context) + 12); }
float ball_z(uint32_t context) { return load<float>(ball_object(context) + 16); }

uint32_t player_record(uint32_t context, uint32_t slot) { return load<uint32_t>(context + kPlayers + 4 * slot); }
uint32_t play_block(uint32_t context) { return load<uint32_t>(context + kPlayBlock); }
uint32_t match_state(uint32_t context) { return load<uint32_t>(context + kMatchState); }
uint32_t hud_record(uint32_t context) { return load<uint32_t>(context + kHud); }

// The ball of a recorded frame, read into 0C29DD28..0C29DD30.
void read_replay_ball(int32_t frame) { call_game(kReadBallFrame, frame, 0); }

// The first side's state is 2047, or it is unset and the second side's is.
bool side_state_2047() {
    return load<int32_t>(kSideStates) == kSideState2047 ||
           (load<int32_t>(kSideStates) == kNoEvent && load<int32_t>(kSideStates + 4) == kSideState2047);
}

// `value` limited to [lo, hi], compared in the original's order (a NaN passes through).
float clamp_ordered(float value, float lo, float hi) {
    if (lo > value) return lo;
    if (value > hi) return hi;
    return value;
}

// `value` kept between `current` and `bound`, whichever order they are in: the shots lower the camera by a step
// this way, never below the bound and never raising a camera that is already under it. Compares as the original.
float limit_between(float value, float current, float bound) {
    if (!(bound > current)) {
        if (bound > value) return bound;
        if (value > current) return current;
        return value;
    }
    if (current > value) return current;
    if (value > bound) return bound;
    return value;
}

}  // namespace

// math_fsca_sin / _cos / _sin_scaled / _cos_scaled @0C0D1F88 / 1F9E / 1FB4 / 1FCE: the sine or cosine of a binary
// angle (fsca), optionally scaled.
float fsca_sine(uint32_t angle) { return math::fsca_sin_cos(angle).sin; }
float fsca_cosine(uint32_t angle) { return math::fsca_sin_cos(angle).cos; }
float fsca_scaled_sine(uint32_t angle, float scale) { return scale * math::fsca_sin_cos(angle).sin; }
float fsca_scaled_cosine(uint32_t angle, float scale) { return scale * math::fsca_sin_cos(angle).cos; }

// camera_replay_place_toward @0C0D33E0: puts the camera `distance` units from its look-at point toward (x, y, z) -
// onto the point itself when it is closer. The fraction of the way (1 when closer) is left at +228, which first
// holds the point's distance from the look-at point; that distance is the result.
float place_camera_toward(uint32_t camera, float x, float y, float z, float distance) {
    using gfx::vector_unit::Vec4;
    const ReplayCamera cam(camera);
    const float dx = x - cam.look_x(), dy = y - cam.look_y(), dz = z - cam.look_z();
    const Vec4 offset{dx, dy, dz, 0.0f};
    const float pointDistance = std::sqrt(gfx::vector_unit::dot(offset, offset));
    cam.set_scratch(pointDistance);
    if (distance > cam.scratch())
        cam.set_scratch(1.0f);
    else
        cam.set_scratch(distance / cam.scratch());
    cam.set_x(cam.look_x() - (cam.look_x() - x) * cam.scratch());
    cam.set_y(cam.look_y() - (cam.look_y() - y) * cam.scratch());
    cam.set_z(cam.look_z() - (cam.look_z() - z) * cam.scratch());
    return pointDistance;
}

// camera_replay_save_position @0C0D2E14: remembers the camera position (+216..+224) while the replay runs at normal
// speed.
void save_replay_position(uint32_t camera) {
    const ReplayCamera cam(camera);
    if (load<int32_t>(kPlaybackRate) != kNormalRate) return;
    cam.set_saved_x(cam.x());
    cam.set_saved_y(cam.y());
    cam.set_saved_z(cam.z());
}

// camera_replay_restore_position @0C0D1FE8: puts the camera back at the remembered position.
void restore_replay_position(uint32_t camera) {
    const ReplayCamera cam(camera);
    cam.set_x(cam.saved_x());
    cam.set_y(cam.saved_y());
    cam.set_z(cam.saved_z());
}

namespace {

// What the director does after a shot's placement.
enum class Flow { kPresent, kEnd };

// The values the director computes on entry, and the few it carries from one stage to the next.
struct Shot {
    ReplayCamera camera;
    GoalRecord goal;
    GoalEvent event;            // the current event: the cursor's, or the last one once the cursor is past it
    uint32_t eventPlayer;       // the current event's player record
    uint32_t defendingTeam;     // team record of the side opposite the record's scoring side
    float frameStep;            // the playback rate in frames per tick
    float descent;              // how far the behind-goal shots lower the camera per frame; 0 unless they set it
    uint32_t rankSprites;       // sprite frames of the result shot, by side state
    bool positionFlag;          // a frame word the presentation sets and the timing step clears before reading it
    uint32_t context;
    const GuestFrame& frame;
};

// ---- Placement (table A) ----------------------------------------------------------------------------------------

constexpr float kGoalEndX = 58.5f;              // beyond the goal line
constexpr float kAcrossLimitZ = 36.0f;

// The ball at the record's last event (the goal), read into 0C29DD28.
void read_last_event_ball(const Shot& s) { read_replay_ball(s.goal.event(s.goal.event_count() - 1).frame()); }

// The behind-goal shots' step 2: the camera slides across (z) to keep the ball in line with the look-at point,
// using where the ball crosses the camera's x as seen from the look-at point.
void follow_ball_across(const Shot& s) {
    const ReplayCamera& cam = s.camera;
    const float offset = cam.look_x() - ball_x(s.context);
    const float spread = 0.0f > offset ? -offset : offset;
    if (0x1.47ae14p-7f > spread) {   // 0.01
        cam.set_z(ball_z(s.context));
        return;
    }
    const float ratio = (ball_x(s.context) - cam.x()) / offset;
    float target;
    if ((ball_z(s.context) > 0.0f && cam.look_z() + -1.0f > ball_z(s.context)) ||
        (0.0f > ball_z(s.context) && ball_z(s.context) > cam.look_z() + 1.0f)) {
        target = cam.z();
    } else {
        target = ball_z(s.context) - (cam.look_z() - ball_z(s.context)) * ratio;
    }
    cam.set_z(0x1.e66666p-1f * cam.z() + target * 0x1.999998p-5f);   // 0.95 / 0.05
    cam.set_z(clamp_ordered(cam.z(), -kAcrossLimitZ, kAcrossLimitZ));
}

// Shots 7, 12, 17, 36: behind the goal the ball went into, 10 high, sinking 0.012 a frame; 7, 17 and 36 keep the
// camera at the end the ball is at, step 2 follows the ball across.
Flow place_behind_goal_high(Shot& s) {
    constexpr float kSink = -0x1.89374ap-7f;    // -0.012
    const ReplayCamera& cam = s.camera;
    switch (cam.step()) {
        case 0:
            cam.set_x(kGoalEndX);
            read_last_event_ball(s);
            if (0.0f > load<float>(kReplayBallX)) cam.set_x(-cam.x());
            cam.set_saved_z(0.0f);
            cam.set_z(0.0f);
            cam.set_saved_y(10.0f);
            cam.set_y(10.0f);
            cam.set_saved_x(cam.x());
            cam.set_list_cursor(0);
            cam.advance_step();
            return Flow::kPresent;
        case 1:
            if (cam.shot() == 7 || cam.shot() == 17 || cam.shot() == 36) {
                cam.set_x(kGoalEndX);
                if (0.0f > ball_x(s.context)) cam.set_x(-cam.x());
            }
            cam.set_y(limit_between(cam.y() + kSink, cam.y(), kLowestHeight));
            return Flow::kPresent;
        case 2:
            follow_ball_across(s);
            cam.set_y(limit_between(cam.y() + kSink, cam.y(), kLowestHeight));
            return Flow::kPresent;
        default: return Flow::kPresent;
    }
}

// The shot distance less `offset`, limited to [0, top].
float shot_distance_over(float offset, float top) {
    return clamp_ordered(load<float>(kShotDistance) - offset, 0.0f, top);
}

// Shots 0, 30, 31, 32, 45, step 1: how fast the camera sinks, from the shot distance and from where the replay is
// relative to the shot and the scorer's touch. Paths that set nothing leave the rate at 0.
void choose_descent(Shot& s) {
    constexpr float kFast = 0x1.cac082p-6f, kSlow = 0x1.89374ap-7f, kMiddle = 0x1.0624dcp-6f;   // 0.028 .012 .016
    constexpr float kPerMetre = 0x1.a36e2ep-12f;                                                // 0.0004
    const uint8_t shot = s.camera.shot();
    if (shot == 45 || shot == 0) {
        const int32_t cursor = load<uint8_t>(kEventCursor);
        const int32_t scorer = load<int32_t>(kScorerEvent);
        if (cursor > load<int32_t>(kShotEvent) || (scorer != kNoEvent && cursor > scorer)) {
            s.descent = kFast - shot_distance_over(1.0f, 30.0f) * kPerMetre;
        } else if (scorer == kNoEvent) {
            s.descent = kSlow - shot_distance_over(1.0f, 30.0f) * kPerMetre;
        } else if (!(cursor < scorer)) {
            s.descent = kMiddle - shot_distance_over(1.0f, 30.0f) * kPerMetre;
        }
    } else if (shot == 32) {
        const int32_t cursor = load<uint8_t>(kEventCursor);
        const int32_t scorer = load<int32_t>(kScorerEvent);
        if (cursor >= load<int32_t>(kShotEvent) || (scorer != kNoEvent && cursor > scorer)) {
            s.descent = kFast - shot_distance_over(1.0f, 15.0f) * kPerMetre;
        } else if (scorer != kNoEvent && cursor >= scorer) {
            s.descent = 0x1.89374ap-6f - shot_distance_over(1.0f, 15.0f) * 0x1.a36e2ep-11f;   // 0.024 - d * 0.0008
        }
        // A high shot seen from high up sinks faster.
        if (load<float>(kShotBallY) > 0x1.333332p+0f && s.camera.y() > 0x1.1851eap+1f) {   // 1.2, 2.19
            s.descent = s.descent * 1.5f;
        }
    } else if (shot == 30) {
        if (static_cast<int32_t>(load<uint8_t>(kEventCursor)) <= load<int32_t>(kShotEvent)) {
            s.descent = 0x1.47ae14p-6f - shot_distance_over(16.5f, 30.0f) * 0x1.3a92a2p-11f;   // .02 - d * .0006
        } else {
            s.descent = 0x1.0624dcp-5f - shot_distance_over(16.5f, 30.0f) * 0x1.a36e2ep-14f;   // .032 - d * .0001
        }
    } else if (shot == 31) {
        s.descent = 0x1.6872bp-6f;   // 0.022
    }
}

// Shots 0, 30, 31, 32, 45, step 1, once the replay has reached the shot: the camera moves across toward the side
// of the goal the ball goes in, by a lateral offset from the defending team's table.
void aim_across(const Shot& s) {
    const uint32_t team = s.defendingTeam;
    const float lastZ = load<float>(kLastBallZ), shotZ = load<float>(kShotBallZ);
    const auto slot_byte = [team](bool near) { return load<int8_t>(team + (near ? kTeamNearSlot : kTeamFarSlot)); };
    const uint8_t shot = s.camera.shot();
    uint8_t slot;
    float offset, targetZ;
    if (shot == 30) {
        slot = static_cast<uint8_t>(slot_byte(lastZ > shotZ));
        offset = load<float>(team + kTeamOffsets + 4 * slot);
        targetZ = 0x1.333332p-1f * offset + lastZ;   // 0.6
    } else {
        if (shot == 0 || shot == 45) {
            slot = static_cast<uint8_t>(slot_byte(shotZ > lastZ));
        } else if (shot == 32) {
            if (static_cast<int32_t>(load<uint8_t>(kEventCursor)) > load<int32_t>(kShotEvent)) {
                slot = static_cast<uint8_t>(slot_byte(lastZ > 0.0f));
            } else {
                slot = static_cast<uint8_t>(slot_byte(shotZ > lastZ));
            }
        } else {
            slot = static_cast<uint8_t>(slot_byte(lastZ > 0.0f));
        }
        offset = load<float>(team + kTeamOffsets + 4 * slot);
        targetZ = lastZ - offset * 0x1.333332p-1f;
    }
    // The camera's own side of the target, compared with the chosen slot: a sign-extended byte against the
    // zero-extended one, as in the original.
    const int32_t cameraSlot = slot_byte(s.camera.z() > targetZ);
    if (cameraSlot == static_cast<int32_t>(slot)) return;
    s.camera.set_z(0x1.47ae14p-6f * offset + s.camera.z());   // 0.02
}

// Shots 0, 30, 31, 32, 45: the main goal view, behind the goal the ball went into. The camera starts 6, 4 or 3
// high and sinks at a rate set by the shot distance; once the replay reaches the shot it drifts across toward the
// corner the ball goes in; step 2 follows the ball across and sinks at half the rate.
Flow place_behind_goal_shot(Shot& s) {
    const ReplayCamera& cam = s.camera;
    switch (cam.step()) {
        case 0: {
            cam.set_x(kGoalEndX);
            read_last_event_ball(s);
            if (0.0f > load<float>(kReplayBallX)) cam.set_x(-cam.x());
            cam.set_saved_z(0.0f);
            cam.set_z(0.0f);
            const uint8_t shot = cam.shot();
            if (shot == 45)
                cam.set_y(6.0f);
            else if (shot == 0 || shot == 32)
                cam.set_y(6.0f);
            else if (shot == 30)
                cam.set_y(4.0f);
            else if (shot == 31)
                cam.set_y(3.0f);
            cam.set_saved_x(cam.x());
            cam.set_list_cursor(0);
            cam.advance_step();
            return Flow::kPresent;
        }
        case 1: {
            choose_descent(s);
            cam.set_y(limit_between(cam.y() - s.descent, cam.y(), kLowestHeight));
            const int32_t cursor = load<uint8_t>(kEventCursor);
            const int32_t scorer = load<int32_t>(kScorerEvent);
            if (cursor <= load<int32_t>(kShotEvent) && (scorer == kNoEvent || cursor <= scorer)) {
                // Before the shot only the shot's own event, with no scorer touch, and a step of 0 (re-read here,
                // where it is 1) start the move across.
                if (scorer != kNoEvent) return Flow::kPresent;
                if (cursor != load<int32_t>(kShotEvent)) return Flow::kPresent;
                if (cam.signed_step() != 0) return Flow::kPresent;
            }
            aim_across(s);
            return Flow::kPresent;
        }
        case 2: {
            follow_ball_across(s);
            const uint8_t shot = cam.shot();
            if (shot == 31) {
                s.descent = 0x1.6872bp-6f;   // 0.022
            } else if (shot == 32) {
                s.descent = 0x1.cac082p-6f - shot_distance_over(1.0f, 15.0f) * 0x1.a36e2ep-12f;
            } else if (shot == 45 || shot == 0) {
                s.descent = 0x1.cac082p-6f - shot_distance_over(1.0f, 30.0f) * 0x1.a36e2ep-12f;
            } else if (shot == 30) {
                s.descent = 0x1.0624dcp-5f - shot_distance_over(16.5f, 30.0f) * 0x1.a36e2ep-14f;
            }
            cam.set_y(limit_between(cam.y() - s.descent / 2.0f, cam.y(), kLowestHeight));
            return Flow::kPresent;
        }
        default: return Flow::kPresent;
    }
}

// Shots 1, 33: from a high corner (26.25 out, 25.5 across, on the far side from the ball), sinking from 50 as the
// replay runs out and closing in on the goal end.
Flow place_high_corner(Shot& s) {
    const ReplayCamera& cam = s.camera;
    switch (cam.step()) {
        case 0:
            cam.set_x(26.25f);
            read_last_event_ball(s);
            if (0.0f > load<float>(kReplayBallX)) cam.set_x(-cam.x());
            cam.set_z(25.5f);
            if (ball_z(s.context) > 0.0f) cam.set_z(-cam.z());
            cam.set_saved_y(50.0f);
            cam.set_y(50.0f);
            cam.set_saved_x(cam.x());
            cam.set_saved_z(cam.z());
            cam.advance_step();
            return Flow::kPresent;
        case 1: {
            constexpr float kCentreBand = 0x1.d47aep+1f, kDrift = 0x1.999998p-5f;   // 3.66, 0.05
            if (cam.z() > kCentreBand) cam.set_z(cam.z() - kDrift);
            if (-kCentreBand > cam.z()) cam.set_z(cam.z() + kDrift);
            const int32_t framesLeft = s.goal.length() - load<int32_t>(kReplayFrame);
            const int32_t played = s.goal.length() - s.goal.start();
            cam.set_y(static_cast<float>(framesLeft) / static_cast<float>(played) * 50.0f);
            if (cam.x() > 0.0f) {
                if (!(50.5f > cam.x())) return Flow::kPresent;
                cam.set_x(0x1.999998p-4f * s.frameStep + cam.x());
            } else {
                if (!(cam.x() > -50.5f)) return Flow::kPresent;
                cam.set_x(cam.x() - s.frameStep * 0x1.999998p-4f);
            }
            return Flow::kPresent;
        }
        default: return Flow::kPresent;
    }
}

// Shots 2, 44: low (1 high) beside the ball on the goal side, 20 units back and closing to 3, the ball's z widened
// by 10 per cent.
Flow place_low_chase(Shot& s) {
    const ReplayCamera& cam = s.camera;
    switch (cam.step()) {
        case 0:
            cam.set_scratch(20.0f);
            cam.advance_step();
            return Flow::kPresent;
        case 1:
            if (ball_x(s.context) > 0.0f)
                cam.set_x(ball_x(s.context) - cam.scratch());
            else
                cam.set_x(ball_x(s.context) + cam.scratch());
            if (cam.scratch() > 3.0f) cam.set_scratch(cam.scratch() - s.frameStep * 0x1.999998p-6f);   // 0.025
            cam.set_y(1.0f);
            cam.set_z(ball_z(s.context) * 0x1.199998p+0f);   // 1.1
            return Flow::kPresent;
        default: return Flow::kPresent;
    }
}

// Shots 4, 46: from the corner flag (55.5, 39) of the ball's end and side, rising from 0.1 to 2.44 and closing in
// on the goal mouth; a set counter at +210 moves it next to the event's player once (outside the last event).
Flow place_corner_flag(Shot& s) {
    const ReplayCamera& cam = s.camera;
    switch (cam.step()) {
        case 0:
            cam.set_x(55.5f);
            read_last_event_ball(s);
            if (0.0f > load<float>(kReplayBallX)) cam.set_x(-cam.x());
            cam.set_z(39.0f);
            if (0.0f > ball_z(s.context)) cam.set_z(-cam.z());
            cam.set_saved_y(kLowestHeight);
            cam.set_y(kLowestHeight);
            cam.set_saved_x(cam.x());
            cam.set_saved_z(cam.z());
            cam.set_counter(0);
            cam.advance_step();
            return Flow::kPresent;
        case 1: {
            constexpr float kAcross = 0x1.333332p-3f;   // 0.15 per frame
            if (0x1.3851eap+1f > cam.y()) cam.set_y(0x1.47ae14p-8f * s.frameStep + cam.y());   // below 2.44: + 0.005
            if (-2.0f > cam.z()) cam.set_z(kAcross * s.frameStep + cam.z());
            if (cam.z() > 2.0f) cam.set_z(cam.z() - s.frameStep * kAcross);
            if (cam.signed_counter() != 0 && s.goal.event_count() != load<uint8_t>(kEventCursor)) {
                cam.set_counter(0);
                cam.set_z(load<float>(s.eventPlayer + kPlayerZ));
                cam.set_z(0.0f > cam.z() ? cam.z() - 8.0f : cam.z() + 8.0f);
                if (s.goal.scoring_side() == 1)
                    cam.set_x(load<float>(s.eventPlayer + kPlayerX) + -6.0f);
                else
                    cam.set_x(load<float>(s.eventPlayer + kPlayerX) + 6.0f);
            }
            if (s.event.kind() != 0) return Flow::kPresent;
            if (s.event.kind_low_bits() != 0) return Flow::kPresent;
            if (s.goal.scoring_side() == 1)
                cam.set_x(cam.x() - s.frameStep * 0x1.333332p-2f);   // 0.3
            else
                cam.set_x(0x1.333332p-2f * s.frameStep + cam.x());
            cam.set_x(clamp_ordered(cam.x(), -kGoalEndX, kGoalEndX));
            return Flow::kPresent;
        }
        default: return Flow::kPresent;
    }
}

// Shots 5, 43: high behind the scoring end (64.5 out, 50 up), held 0.1 * counter from the look-at point; the
// counter falls from 400 to 150 so the camera closes in.
Flow place_high_behind_goal(Shot& s) {
    const ReplayCamera& cam = s.camera;
    switch (cam.step()) {
        case 0:
            cam.set_counter(400);
            cam.advance_step();
            [[fallthrough]];
        case 1: {
            cam.set_scratch(static_cast<uint16_t>(s.goal.scoring_side()) == 0 ? 64.5f : -64.5f);
            const float distance = static_cast<float>(cam.counter()) * 0x1.999998p-4f;   // a tenth of the counter
            place_camera_toward(cam.address(), cam.scratch(), 50.0f, 0.0f, distance);
            if (cam.counter() <= 150) return Flow::kPresent;
            cam.set_counter(cam.signed_counter() - 1);
            return Flow::kPresent;
        }
        default: return Flow::kPresent;
    }
}

// The heading from the look-at point to the ball (binary angle), turned a little (2048, 1/32 turn) - the
// direction shots 8, 37 and 13 put the camera behind.
uint16_t heading_past_ball(const Shot& s) {
    constexpr int32_t kTurn = 2048;
    const ReplayCamera& cam = s.camera;
    const int32_t angle = context_angle(s.context, ball_z(s.context) - cam.look_z(), ball_x(s.context) - cam.look_x());
    return static_cast<uint16_t>(static_cast<int16_t>(angle) + kTurn);
}

// Shots 8, 37: at ground level 6 units behind the look-at point, opposite the ball, set up again 10 frames after
// each event.
Flow place_behind_play(Shot& s) {
    const ReplayCamera& cam = s.camera;
    switch (cam.step()) {
        case 0: {
            cam.set_y(1.0f);
            const uint16_t heading = heading_past_ball(s);
            const float lookX = cam.look_x();
            cam.set_x(lookX - fsca_cosine(heading) * 6.0f);
            const float lookZ = cam.look_z();
            cam.set_z(lookZ - fsca_sine(heading) * 6.0f);
            cam.advance_step();
            [[fallthrough]];
        }
        case 1: {
            const int32_t cursor = load<uint8_t>(kEventCursor);
            const GoalEvent previous = s.goal.event(load<int8_t>(kEventCursor) == 0 ? cursor : cursor - 1);
            if (previous.frame() + 10 != load<int32_t>(kReplayFrame)) return Flow::kPresent;
            cam.step_back();
            return Flow::kPresent;
        }
        default: return Flow::kPresent;
    }
}

// Shot 13 (presumably the goal celebration): the camera swings a quarter ellipse about the origin (x from 20 to 0,
// z from 0 to 10), then plays sound 269 and the HUD sparkle rows; step 2 repeats the sounds now and then, step 3
// rises to (0, 4.45, 13.37), and steps 10 and 11 settle 6 units behind the look-at point, sinking from +228.
// Steps 5 to 8 hold still (the step is moved on from outside).
Flow place_swing_with_effects(Shot& s) {
    constexpr uint16_t kQuarterTurn = 16384;      // the counter is a binary angle here (65536 a turn) ...
    constexpr int32_t kSwingStep = 256;           // ... and swings a quarter turn in 64 frames
    constexpr int16_t kFinalWhistle = 21;         // match state +16 (presumably the final whistle)
    constexpr int32_t kSound = 269, kSoundB = 270, kSoundC = 271;
    constexpr float kRiseY = 0x1.1cccccp+2f, kRiseZ = 0x1.abd70ap+3f;   // 4.45, 13.37
    const ReplayCamera& cam = s.camera;
    cam.set_byte_92(1);
    switch (cam.step()) {
        case 0:
            cam.set_counter(0);
            cam.set_scratch(5.0f);
            cam.set_y(0.5f);
            cam.advance_step();
            [[fallthrough]];
        case 1:
            cam.set_x(20.0f * fsca_cosine(cam.counter()) + 0.0f);
            cam.set_z(fsca_sine(cam.counter()) * 10.0f);
            if (cam.counter() < kQuarterTurn) {
                cam.set_counter(cam.signed_counter() + kSwingStep);
                return Flow::kPresent;
            }
            cam.set_counter(kQuarterTurn);
            if (load<int16_t>(match_state(s.context) + 16) != kFinalWhistle) {
                call_game(kPlaySoundA, kSound);
                call_game(kHudSetDefaults, hud_record(s.context));
                call_game(kHudSparkleRows);
            }
            cam.advance_step();
            cam.set_counter(0);
            return Flow::kPresent;
        case 2: {
            cam.set_x(0.0f);
            cam.set_y(0.5f);
            cam.set_z(10.0f);
            // Now and then (7 per cent of frames, in match state 2 and not at the final whistle) one of the sounds again.
            const float chance = call_game<float>(kRandUnit);
            if (0x1.1eb85p-4f > chance && load<int16_t>(match_state(s.context) + 20) == 2 &&
                load<int16_t>(match_state(s.context) + 16) != kFinalWhistle) {
                const int32_t pick = static_cast<int32_t>(op_ftrc(call_game<float>(kRandUnit) * 3.0f));
                call_game(kPlaySoundA, pick == 0 ? kSound : pick == 1 ? kSoundB : kSoundC);
                call_game(kHudSetDefaults, hud_record(s.context));
                call_game(kHudSparkleRows);
                cam.set_counter(0);
            }
            const int32_t held = cam.signed_counter() + 1;
            cam.set_counter(held);
            if (static_cast<uint16_t>(held) < 3) return Flow::kPresent;
            call_game(kHudClearFields, hud_record(s.context));
            return Flow::kPresent;
        }
        case 3:
            if (kRiseY > cam.y())
                cam.set_y(cam.y() + 0x1.999998p-4f);
            else
                cam.set_y(kRiseY);
            if (kRiseZ > cam.z())
                cam.set_z(cam.z() + 0x1.999998p-4f);
            else
                cam.set_z(kRiseZ);
            return Flow::kPresent;
        case 4:
            cam.set_x(0.0f);
            cam.set_y(kRiseY);
            cam.set_z(kRiseZ);
            return Flow::kPresent;
        case 9:
            call_game(kHudClearFields, hud_record(s.context));
            cam.set_scratch(3.0f);
            if (load<int32_t>(kHudPassCount) != 0) return Flow::kPresent;
            cam.set_step(10);
            cam.set_counter(0);
            return Flow::kPresent;
        case 10:
        case 11: {
            cam.set_counter(0);
            const uint16_t heading = heading_past_ball(s);
            const float lookX = cam.look_x();
            const float targetX = lookX - fsca_cosine(heading) * 6.0f;
            const float lookZ = cam.look_z();
            const float targetZ = lookZ - fsca_sine(heading) * 6.0f;
            if (cam.step() == 11) {
                const float x = cam.x();
                cam.set_x(0x1.999998p-4f * (targetX - x) + x);
                cam.set_z(0x1.999998p-4f * (targetZ - cam.z()) + cam.z());
            } else {
                cam.set_x(targetX);
                cam.set_z(targetZ);
                cam.advance_step();
            }
            cam.set_y(cam.scratch());
            if (!(cam.scratch() > 0x1.999998p-3f)) return Flow::kPresent;   // sinks to 0.2
            cam.set_scratch(cam.scratch() - 0x1.0624dcp-10f);              // by 0.001 a frame
            return Flow::kPresent;
        }
        default: return Flow::kPresent;
    }
}

// Shot 14: no placement and no presentation.
Flow place_and_skip_presentation(Shot&) { return Flow::kEnd; }

// Shots 18, 23, 52: no placement.
Flow place_nothing(Shot&) { return Flow::kPresent; }

// Shots 15, 39: on the touchline level with the ball (24.66 out on the ball's side, 1 high), easing in to 4.66.
Flow place_touchline_level(Shot& s) {
    constexpr float kStart = 0x1.8a8f5cp+4f, kNear = 0x1.2a3d7p+2f, kEase = 0x1.eb851ep-6f;   // 24.66 4.66 .03
    constexpr int16_t kMatchState8 = 8;
    const ReplayCamera& cam = s.camera;
    switch (cam.step()) {
        case 0: {
            const float ballX = ball_x(s.context);
            cam.set_saved_x(ballX);
            cam.set_x(ballX);
            cam.set_y(1.0f);
            cam.set_z(ball_z(s.context) > 0.0f ? kStart : -kStart);
            if (load<int16_t>(match_state(s.context) + 4) != kMatchState8) call_game(kPlaySoundB, 118);
            cam.advance_step();
            [[fallthrough]];
        }
        case 1:
            cam.set_x(ball_x(s.context));
            if (cam.z() > kNear) cam.set_z(cam.z() - kEase);
            if (!(-kNear > cam.z())) return Flow::kPresent;
            cam.set_z(cam.z() + kEase);
            return Flow::kPresent;
        default: return Flow::kPresent;
    }
}

// Shots 3, 34: high (15) behind the scoring end, 20 from the look-at point.
Flow place_goal_end_high(Shot& s) {
    const float x = static_cast<uint16_t>(s.goal.scoring_side()) == 0 ? kGoalEndX : -kGoalEndX;
    place_camera_toward(s.camera.address(), x, 15.0f, 0.0f, 20.0f);
    return Flow::kPresent;
}

// Shot 38: high (15) over the main stand (z 49), 20 from the look-at point; the step counts the frames to 61.
Flow place_main_stand(Shot& s) {
    if (s.camera.step() <= 60) s.camera.advance_step();
    place_camera_toward(s.camera.address(), 0.0f, 15.0f, 49.0f, 20.0f);
    return Flow::kPresent;
}

// Shot 10: shot 38 with a sound on frame 60.
Flow place_main_stand_with_sound(Shot& s) {
    if (s.camera.step() == 60) call_game(kPlaySoundB, 121);
    if (s.camera.step() <= 60) s.camera.advance_step();
    place_camera_toward(s.camera.address(), 0.0f, 15.0f, 49.0f, 20.0f);
    return Flow::kPresent;
}

// Shots 26, 41: from the main stand toward the pitch, the aim point going from (0, 30, 49) down and in, at least
// 0.5 high.
Flow place_stand_descent(Shot& s) {
    const ReplayCamera& cam = s.camera;
    switch (cam.step()) {
        case 0:
            cam.set_saved_z(49.0f);
            cam.set_saved_y(30.0f);
            cam.advance_step();
            [[fallthrough]];
        case 1:
            place_camera_toward(cam.address(), 0.0f, cam.saved_y(), cam.saved_z(), 20.0f);
            cam.set_saved_z(cam.saved_z() - 0x1.dddddcp-5f);   // 0.0583
            cam.set_saved_y(cam.saved_y() + 0x1.86186p-7f);    // 0.0119
            if (!(0.5f > cam.y())) return Flow::kPresent;
            cam.set_y(0.5f);
            return Flow::kPresent;
        default: return Flow::kPresent;
    }
}

// Shots 25, 40: from high over the corner of the scoring end on the main-stand side (52.5, 20, 34), the distance
// to the look-at point falling from 34 to 10 (counter / 100), z kept within 17.
Flow place_corner_high(Shot& s) {
    const ReplayCamera& cam = s.camera;
    switch (cam.step()) {
        case 0:
            cam.set_counter(3400);
            cam.set_list_cursor(0);
            cam.advance_step();
            [[fallthrough]];
        case 1: {
            float x = 52.5f;
            if (static_cast<uint16_t>(s.goal.scoring_side()) == 0) x = -x;
            place_camera_toward(cam.address(), x, 20.0f, 34.0f, static_cast<float>(cam.counter()) * 0x1.47ae14p-7f);
            if (-17.0f > cam.z()) cam.set_z(-17.0f);
            if (cam.z() > 17.0f) cam.set_z(17.0f);
            if (cam.counter() <= 1000) return Flow::kPresent;
            cam.set_counter(cam.signed_counter() - 3);
            return Flow::kPresent;
        }
        default: return Flow::kPresent;
    }
}

// Shot 27: shot 25 with a sound when the counter passes 3220.
Flow place_corner_high_with_sound(Shot& s) {
    if (s.camera.step() == 1 && s.camera.counter() == 3220) call_game(kPlaySoundB, 122);
    return place_corner_high(s);
}

// Shots 11, 47: 3 high, 3 ahead of the ball (toward the scoring end) and 3 to its side, the ball taken three
// quarters of the way from the second-last event to the last; the camera jumps there in step 0 while the point is
// over 10 from the look-at point, and in step 1 eases toward the line from the look-at point.
Flow place_ahead_of_ball(Shot& s) {
    const ReplayCamera& cam = s.camera;
    const int32_t count = s.goal.event_count();
    const int32_t lastFrame = s.goal.event(count - 1).frame();
    int32_t blend = 3 * s.goal.event(count - 2).frame() + lastFrame;
    if (blend < 0) blend += 3;
    read_replay_ball(blend >> 2);
    const float targetZ = load<float>(kReplayBallZ) + -3.0f;
    const float targetX =
        s.goal.scoring_side() == 1 ? load<float>(kReplayBallX) + -3.0f : load<float>(kReplayBallX) + 3.0f;
    const float targetY = 3.0f;
    using gfx::vector_unit::Vec4;
    const Vec4 offset{targetX - cam.look_x(), targetY - cam.look_y(), targetZ - cam.look_z(), 0.0f};
    cam.set_scratch(std::sqrt(gfx::vector_unit::dot(offset, offset)));
    switch (cam.step()) {
        case 0:
            if (10.0f > cam.scratch()) cam.advance_step();
            cam.set_x(targetX);
            cam.set_saved_x(targetX);
            cam.set_y(targetY);
            cam.set_saved_y(targetY);
            cam.set_z(targetZ);
            cam.set_saved_z(targetZ);
            return Flow::kPresent;
        case 1: {
            if (cam.scratch() > 20.0f) {
                cam.advance_step();
                return Flow::kPresent;
            }
            if (cam.scratch() > 10.0f)
                cam.set_scratch(10.0f / cam.scratch());
            else if (5.0f > cam.scratch())
                cam.set_scratch(5.0f / cam.scratch());
            else
                cam.set_scratch(1.0f);
            // 0.9 of the position plus 0.1 of the point `scratch` of the way from the look-at point to the target.
            constexpr float kKeep = 0x1.ccccccp-1f, kTake = 0x1.999998p-4f;
            cam.set_x(kKeep * cam.x() + (cam.look_x() - (cam.look_x() - targetX) * cam.scratch()) * kTake);
            cam.set_y(kKeep * cam.y() + (cam.look_y() - (cam.look_y() - targetY) * cam.scratch()) * kTake);
            cam.set_z(kKeep * cam.z() + (cam.look_z() - (cam.look_z() - targetZ) * cam.scratch()) * kTake);
            return Flow::kPresent;
        }
        default: return Flow::kPresent;
    }
}

// Shot 9: close to the defending team's player at team +4 (presumably the goalkeeper), 2.02 beyond him on the line
// from the look-at point, 0.2 high; while the second-last event is more than 30 frames ahead it slides back along
// z (and along x when it is over 2.02 from him across) by a tenth of the frames left and rises as much.
Flow place_by_anchor_player(Shot& s) {
    constexpr float kRadius = 0x1.028f5cp+1f;     // 2.02
    const ReplayCamera& cam = s.camera;
    const uint32_t team = static_cast<uint16_t>(s.goal.scoring_side()) == 0 ? load<uint32_t>(s.context + kTeams + 4)
                                                                            : load<uint32_t>(s.context + kTeams);
    const uint32_t keeper = player_record(s.context, load<uint32_t>(team + kTeamAnchorPlayer));
    const float keeperX = load<float>(keeper + kPlayerX), keeperZ = load<float>(keeper + kPlayerZ);
    const float dx = cam.look_x() - keeperX, dz = cam.look_z() - keeperZ;
    const float distance = 0x1.ad7f28p-24f > dx * dx + dz * dz ? 0.0f : std::sqrt(dx * dx + dz * dz);   // 1e-7
    cam.set_scratch(kRadius / distance);
    cam.set_x(cam.scratch() * (load<float>(keeper + kPlayerX) - cam.look_x()) + load<float>(keeper + kPlayerX));
    cam.set_z(cam.scratch() * (load<float>(keeper + kPlayerZ) - cam.look_z()) + load<float>(keeper + kPlayerZ));
    cam.set_y(0x1.999998p-3f);   // 0.2
    const GoalEvent secondLast = s.goal.event(s.goal.event_count() - 2);
    if (load<int32_t>(kReplayFrame) + 30 >= secondLast.frame()) return Flow::kPresent;
    cam.set_scratch(static_cast<float>(secondLast.frame() - load<int32_t>(kReplayFrame) - 30) * 0x1.999998p-4f);
    read_replay_ball(s.goal.start());
    if (static_cast<uint16_t>(s.goal.scoring_side()) == 0)
        cam.set_z(cam.z() - cam.scratch());
    else
        cam.set_z(cam.z() + cam.scratch());
    // How far across the camera is from him: the original negates only his z in the negative case
    // (-keeper - camera rather than camera - keeper), an unparenthesised negation kept as it is.
    const float across = 0.0f > load<float>(keeper + kPlayerZ) - cam.z() ? -load<float>(keeper + kPlayerZ) - cam.z()
                                                                         : load<float>(keeper + kPlayerZ) - cam.z();
    if (0.0f > -across + kRadius) {
        read_replay_ball(secondLast.frame());
        if (load<float>(kReplayBallX) > 0.0f)
            cam.set_x(cam.x() - cam.scratch());
        else
            cam.set_x(cam.x() + cam.scratch());
    }
    cam.set_scratch(cam.scratch() * 0x1.999998p-4f);
    cam.set_y(cam.y() + cam.scratch());
    return Flow::kPresent;
}

// Shot 6: circling the look-at point at radius 8, 1.2 high, 128 / 65536 of a turn a frame.
Flow place_orbit(Shot& s) {
    const ReplayCamera& cam = s.camera;
    cam.set_counter(cam.signed_counter() + 128);
    const float lookX = cam.look_x();
    cam.set_x(lookX + fsca_scaled_cosine(cam.counter(), 8.0f));
    const float lookZ = cam.look_z();
    cam.set_z(lookZ - fsca_scaled_sine(cam.counter(), 8.0f));
    cam.set_y(0x1.333332p+0f);   // 1.2
    return Flow::kPresent;
}

// Shot 35: shot 6, at radius 5 when the venue byte is 5.
Flow place_orbit_by_venue(Shot& s) {
    const ReplayCamera& cam = s.camera;
    cam.set_counter(cam.signed_counter() + 128);
    const float radius = load<uint8_t>(load<uint32_t>(s.context + kVenue)) == 5 ? 5.0f : 8.0f;
    const float lookX = cam.look_x();
    cam.set_x(lookX + fsca_scaled_cosine(cam.counter(), radius));
    const float lookZ = cam.look_z();
    cam.set_z(lookZ - fsca_scaled_sine(cam.counter(), radius));
    cam.set_y(0x1.333332p+0f);
    return Flow::kPresent;
}

// Shots 16, 48: by the goal post (52.5 out, 3.16 across on the side away from the ball) at the height of the ball
// at the last event.
Flow place_goal_post(Shot& s) {
    const ReplayCamera& cam = s.camera;
    if (cam.step() != 0) return Flow::kPresent;
    read_last_event_ball(s);
    cam.set_x(52.5f);
    if (0.0f > load<float>(kReplayBallX)) cam.set_x(-cam.x());
    cam.set_y(load<float>(kReplayBallY));
    cam.set_z(0x1.947aep+1f);   // 3.16
    if (load<float>(kReplayBallZ) > 0.0f) cam.set_z(-cam.z());
    cam.advance_step();
    return Flow::kPresent;
}

// Shots 19, 21, 49: x drifts away from the goal end the ball is at (21: toward it, up to 58.5; the others down to
// 36.07).
void drift_from_goal(const Shot& s, float amount) {
    constexpr float kInner = 0x1.208f5cp+5f;      // 36.07
    const ReplayCamera& cam = s.camera;
    if (ball_x(s.context) > 0.0f) {
        if (cam.shot() == 21) {
            if (kGoalEndX > cam.x()) cam.set_x(cam.x() + amount);
        } else if (cam.x() > kInner) {
            cam.set_x(cam.x() - amount);
        }
    } else {
        if (cam.shot() == 21) {
            if (cam.x() > -kGoalEndX) cam.set_x(cam.x() - amount);
        } else if (-kInner > cam.x()) {
            cam.set_x(cam.x() + amount);
        }
    }
}

// Shots 19, 21, 49: starting at the ball, half a unit toward the centre. Near the centre (within 26.25) the camera
// slides across toward the middle (steps 3 and 5, by side); otherwise it rises to between 0.5 and 0.6, drifts
// along x and follows the ball's z slowly.
Flow place_ball_drift(Shot& s) {
    constexpr float kAcrossLimit = 0x1.233332p+3f;   // 9.1
    const ReplayCamera& cam = s.camera;
    switch (cam.step()) {
        case 0:
            cam.set_y(ball_y(s.context));
            cam.set_z(ball_z(s.context));
            if (0.0f > ball_x(s.context))
                cam.set_x(ball_x(s.context) + 0.5f);
            else
                cam.set_x(ball_x(s.context) + -0.5f);
            cam.set_counter(0);
            if (26.25f > std::fabs(ball_x(s.context))) {
                cam.set_step(ball_z(s.context) > 0.0f ? 3 : 5);
                return Flow::kPresent;
            }
            cam.advance_step();
            return Flow::kPresent;
        case 3:
        case 4:
            drift_from_goal(s, 0x1.999998p-4f);
            if (!(cam.z() > -kAcrossLimit)) return Flow::kPresent;
            cam.set_z(cam.z() - 0.25f);
            return Flow::kPresent;
        case 5:
        case 6:
            drift_from_goal(s, 0x1.999998p-4f);
            if (!(kAcrossLimit > cam.z())) return Flow::kPresent;
            cam.set_z(cam.z() + 0.25f);
            return Flow::kPresent;
        case 1:
        case 2:
            if (0.5f > cam.y())
                cam.set_y(cam.y() + 0x1.47ae14p-6f);                 // 0.02
            else if (cam.y() > 0x1.333332p-1f)
                cam.set_y(cam.y() - 0x1.47ae14p-6f);   // above 0.6
            drift_from_goal(s, 0.5f);
            if (cam.counter() == 30)
                cam.set_step(2);
            else
                cam.set_counter(cam.signed_counter() + 1);
            cam.set_z(0x1.999998p-5f * ball_z(s.context) + cam.z() * 0x1.e66666p-1f);   // 0.05 / 0.95
            return Flow::kPresent;
        default: return Flow::kPresent;
    }
}

// Shot 20: the camera record follows its own target (player_step_toward_target_clamped) 3 high, unless the replay
// is slowed or frozen or the record holds (+232).
Flow place_follow_target(Shot& s) {
    if (load<int32_t>(kSlowMotion) != 0) return Flow::kPresent;
    if (s.camera.hold() != 0) return Flow::kPresent;
    call_game(kStepTowardTarget, s.camera.address());
    s.camera.set_y(3.0f);
    return Flow::kPresent;
}

// Shot 22: at the top of the ball's flight. Step 0 finds the recorded frame where the ball is highest, then backs
// the camera off along the HUD record's view direction (+6 yaw, +8 pitch * 4) down to 1 high; step 1 drifts it
// toward the middle across and away from the centre line along x (to 41.5).
Flow place_ball_apex(Shot& s) {
    constexpr int32_t kFirstFrame = 16;
    const ReplayCamera& cam = s.camera;
    switch (cam.step()) {
        case 0: {
            cam.set_z(0.0f);
            cam.set_x(0.0f);
            cam.set_y(0.0f);
            for (int32_t frame = kFirstFrame; frame < s.goal.length(); ++frame) {
                read_replay_ball(frame);
                if (!(load<float>(kReplayBallY) > cam.y())) continue;
                cam.set_x(load<float>(kReplayBallX));
                cam.set_y(load<float>(kReplayBallY));
                cam.set_z(load<float>(kReplayBallZ));
            }
            // The direction comes back in three frame words (side, up, forward), the last through a stack argument.
            const uint32_t hud = hud_record(s.context);
            const int32_t yaw = load<int16_t>(hud + 6);
            int32_t pitch = load<uint16_t>(hud + 8);
            if (pitch < 0) pitch += 3;   // the original's rounding of a negative quotient; the halfword never is
            pitch >>= 2;
            const uint32_t side = s.frame[120], up = s.frame[116], forward = s.frame[112];
            {
                const PushedWords forwardArgument{forward};
                call_game(kAnglesToDirection, pitch, yaw, side, up);
            }
            const float back = (cam.y() + -1.0f) / load<float>(up);
            const float x = cam.x() - load<float>(side) * back;
            cam.set_x(x);
            cam.set_saved_x(x);
            const float y = cam.y() - load<float>(up) * back;
            cam.set_y(y);
            cam.set_saved_y(y);
            const float z = cam.z() - load<float>(forward) * back;
            cam.set_z(z);
            cam.set_saved_z(z);
            cam.set_x(clamp_ordered(cam.x(), -kGoalEndX, kGoalEndX));
            cam.advance_step();
            return Flow::kPresent;
        }
        case 1: {
            constexpr float kAcrossLimit = 0x1.233332p+3f, kAcross = 0x1.47ae14p-4f;   // 9.1, 0.08
            if (cam.z() > kAcrossLimit)
                cam.set_z(cam.z() - kAcross);
            else if (-kAcrossLimit > cam.z())
                cam.set_z(cam.z() + kAcross);
            if (cam.x() > 0.0f) {
                if (!(41.5f > cam.x())) return Flow::kPresent;
                cam.set_x(cam.x() + 0x1.999998p-4f);
            } else {
                if (!(cam.x() > -41.5f)) return Flow::kPresent;
                cam.set_x(cam.x() - 0x1.999998p-4f);
            }
            return Flow::kPresent;
        }
        default: return Flow::kPresent;
    }
}

// Shot 53: easing (0.9 / 0.1 a frame) toward (look-at x, 7, 50), wide from the main stand; the step is kept at 0.
Flow place_wide_stand(Shot& s) {
    const ReplayCamera& cam = s.camera;
    cam.set_x(0x1.ccccccp-1f * cam.x() + cam.look_x() * 0x1.999998p-4f);
    cam.set_step(0);
    cam.set_z(0x1.ccccccp-1f * cam.z() + 5.0f);
    cam.set_y(0x1.ccccccp-1f * cam.y() + 0x1.666666p-1f);   // 0.7 (0x3F333333): toward 7
    return Flow::kPresent;
}

// Shot 54: 30 per cent of the way from the ball to the centre line, 23 beyond it across, easing up toward 6.
Flow place_broadcast_follow(Shot& s) {
    const ReplayCamera& cam = s.camera;
    cam.set_x(ball_x(s.context) - ball_x(s.context) * 0x1.333332p-2f);   // 0.3
    cam.set_z(ball_z(s.context) + 23.0f);
    cam.set_y(0x1.666666p-1f * cam.y() + 0x1.ccccccp+0f);   // 0.7 y + 1.8
    return Flow::kPresent;
}

// Shots 24, 50: easing toward the look-at x; in step 0 to 10 beyond the look-at point across and 1 high, later to
// (z 60, y 7).
Flow place_ease_wide(Shot& s) {
    const ReplayCamera& cam = s.camera;
    cam.set_x(0x1.ccccccp-1f * cam.x() + cam.look_x() * 0x1.999998p-4f);
    constexpr float kKeep = 0x1.ccccccp-1f;      // 0.9
    if (cam.signed_step() == 0) {
        cam.set_z(kKeep * cam.z() + (cam.look_z() + 10.0f) * 0x1.999998p-4f);
        cam.set_y(0x1.ccccccp-1f * cam.y() + 0x1.999998p-4f);
        return Flow::kPresent;
    }
    cam.set_z(kKeep * cam.z() + 0x1.7ffffep+2f);           // 5.9999995 (0x40BFFFFF)
    cam.set_y(0x1.ccccccp-1f * cam.y() + 0x1.666664p-1f);   // 0.6999999 (0x3F333332)
    return Flow::kPresent;
}

// Shots 28, 42: from far behind the scoring end (82.5, 10, -20), 15 from the look-at point, x kept within 58.5.
Flow place_far_end(Shot& s) {
    const float x = static_cast<uint16_t>(s.goal.scoring_side()) == 0 ? 82.5f : -82.5f;
    place_camera_toward(s.camera.address(), x, 10.0f, -20.0f, 15.0f);
    s.camera.set_x(clamp_ordered(s.camera.x(), -kGoalEndX, kGoalEndX));
    return Flow::kPresent;
}

// Shots 29, 51: from the main stand side at (0, 10, 20), 15 from the look-at point.
Flow place_stand_centre(Shot& s) {
    place_camera_toward(s.camera.address(), 0.0f, 10.0f, 20.0f, 15.0f);
    return Flow::kPresent;
}

using Placement = Flow (*)(Shot&);

// Table A at 0C0D3588, entry by entry.
constexpr Placement kPlacements[] = {
    place_behind_goal_shot,        //  0
    place_high_corner,             //  1
    place_low_chase,               //  2
    place_goal_end_high,           //  3
    place_corner_flag,             //  4
    place_high_behind_goal,        //  5
    place_orbit,                   //  6
    place_behind_goal_high,        //  7
    place_behind_play,             //  8
    place_by_anchor_player,                  //  9
    place_main_stand_with_sound,   // 10
    place_ahead_of_ball,           // 11
    place_behind_goal_high,        // 12
    place_swing_with_effects,             // 13
    place_and_skip_presentation,          // 14
    place_touchline_level,         // 15
    place_goal_post,               // 16
    place_behind_goal_high,        // 17
    place_nothing,                 // 18
    place_ball_drift,              // 19
    place_follow_target,           // 20
    place_ball_drift,              // 21
    place_ball_apex,               // 22
    place_nothing,                 // 23
    place_ease_wide,               // 24
    place_corner_high,             // 25
    place_stand_descent,           // 26
    place_corner_high_with_sound,  // 27
    place_far_end,                 // 28
    place_stand_centre,            // 29
    place_behind_goal_shot,        // 30
    place_behind_goal_shot,        // 31
    place_behind_goal_shot,        // 32
    place_high_corner,             // 33
    place_goal_end_high,           // 34
    place_orbit_by_venue,          // 35
    place_behind_goal_high,        // 36
    place_behind_play,             // 37
    place_main_stand,              // 38
    place_touchline_level,         // 39
    place_corner_high,             // 40
    place_stand_descent,           // 41
    place_far_end,                 // 42
    place_high_behind_goal,        // 43
    place_low_chase,               // 44
    place_behind_goal_shot,        // 45
    place_corner_flag,             // 46
    place_ahead_of_ball,           // 47
    place_goal_post,               // 48
    place_ball_drift,              // 49
    place_ease_wide,               // 50
    place_stand_centre,            // 51
    place_nothing,                 // 52
    place_wide_stand,              // 53
    place_broadcast_follow,        // 54
};
constexpr uint32_t kShotCodes = sizeof kPlacements / sizeof kPlacements[0];
static_assert(kShotCodes == 55, "one placement per shot code");

// ---- Presentation (table B) -------------------------------------------------------------------------------------
//
// Each handler may ask for a playback rate: it saves the camera position (at normal speed), sets the target rate
// (+212: > 0 a rate to settle on, <= 0 a change per frame) and the frame at which the saved position comes back
// (0C29E144, 99999 for never), or starts a slow motion or a freeze (0C29E140).

int32_t replay_frame() { return load<int32_t>(kReplayFrame); }
int32_t event_cursor() { return load<uint8_t>(kEventCursor); }

void request_rate(Shot& s, int32_t targetRate, int32_t restoreFrame) {
    save_replay_position(s.camera.address());
    s.camera.set_target_rate(targetRate);
    store<int32_t>(kRestoreFrame, restoreFrame);
    s.positionFlag = true;
}

// Shots 0, 15: half speed from 17 frames before an event of kind 2.
void present_half_speed_before_kind_2(Shot& s) {
    if (s.event.frame() - 17 != replay_frame()) return;
    if (s.event.kind() != 2) return;
    request_rate(s, 128, kNoRestore);
}

// Shots 3, 4, 5: from 17 frames before an event of kind 2 (or kind 1 with flag 6) of the scoring side, the rate
// falls by 7 a frame; the position comes back 18 frames later.
void present_slow_down_on_shot(Shot& s) {
    if (s.event.frame() - 17 != replay_frame()) return;
    if (!(s.event.kind() == 1 && s.event.flag_6())) {
        if (s.event.kind() != 2) return;
    }
    if (static_cast<int32_t>(s.goal.scoring_side()) != s.event.side()) return;
    request_rate(s, -7, replay_frame() + 18);
}

// Shot 6: three-quarter speed.
void present_three_quarter_speed(Shot& s) {
    save_replay_position(s.camera.address());
    s.camera.set_target_rate(192);
    store<int32_t>(kRestoreFrame, kNoRestore);
    s.positionFlag = true;   // through the second entry of the timing step (0C0D73CA)
}

// Shots 7, 8: half speed in the last goal record, once the world's side word is set.
void present_half_speed_last_record(Shot& s) {
    if (load<int32_t>(load<uint32_t>(s.context + kWorld) + kWorldSideWord) == kNoEvent ||
        static_cast<int32_t>(load<uint8_t>(kRecordIndex)) != load<int8_t>(kRecordCount)) {
        return;
    }
    save_replay_position(s.camera.address());
    s.camera.set_target_rate(128);
    store<int32_t>(kRestoreFrame, kNoRestore);
    s.positionFlag = true;   // 0C0D73CA
}

// Shot 11: at the second-last event, three-quarter speed from 40 frames before it (back to the saved position 20
// frames later), half speed from 20 frames before it (14 frames later); before that event, 240 throughout.
void present_build_up_speeds(Shot& s) {
    const int32_t secondLast = s.goal.event_count() - 2;
    if (secondLast == event_cursor()) {
        if (s.event.frame() - 40 == replay_frame()) {
            request_rate(s, 192, replay_frame() + 20);
            return;
        }
        if (s.goal.event_count() - 2 == event_cursor() && s.event.frame() - 20 == replay_frame()) {
            request_rate(s, 128, replay_frame() + 14);
            return;
        }
    }
    if (s.goal.event_count() - 2 <= event_cursor()) return;
    request_rate(s, 240, kNoRestore);
}

// Shot 16: at the last event, the rate falls by 7 a frame from 17 frames before it.
void present_slow_down_on_last_event(Shot& s) {
    if (s.goal.event_count() - 1 != event_cursor() || s.event.frame() - 17 != replay_frame()) return;
    request_rate(s, -7, replay_frame() + 18);
}

// Shots 17, 25, 26 and 33 to 51: a rate that fits the record's length into about 900 (or 840) ticks.
void present_rate_for_length(Shot& s, int32_t ticks) {
    save_replay_position(s.camera.address());
    s.camera.set_target_rate(game_div(static_cast<int32_t>(s.goal.length()) << 8, ticks));
    store<int32_t>(kRestoreFrame, kNoRestore);
    s.positionFlag = true;
}
void present_rate_for_length_900(Shot& s) { present_rate_for_length(s, 900); }
void present_rate_for_length_840(Shot& s) { present_rate_for_length(s, 840); }

// Shot 24: 2 frames before an event of the scoring side whose player is not the second-last event's, when the
// event after it is that player's again (a one-two), 45 frames of slow motion; step 1 marks it.
void present_one_two(Shot& s) {
    if (s.event.frame() - 2 != replay_frame()) return;
    const int32_t count = s.goal.event_count();
    const GoalEvent secondLast = s.goal.event(count - 2);
    const GoalEvent next = event_cursor() >= count - 1 ? s.goal.event(count - 1) : s.goal.event(event_cursor() + 1);
    if (static_cast<int32_t>(s.goal.scoring_side()) != s.event.side()) return;
    if (s.event.player_slot() == secondLast.player_slot()) return;
    if (next.player_slot() != secondLast.player_slot()) return;
    save_replay_position(s.camera.address());
    store<int32_t>(kSlowMotion, -45);
    if (s.camera.signed_step() != 0) return;
    s.camera.set_step(1);
}

// Shot 54: speed 160 / 256.
void present_speed_160(Shot& s) {
    save_replay_position(s.camera.address());
    s.camera.set_target_rate(160);
    store<int32_t>(kRestoreFrame, kNoRestore);
}

// The result shot's three rank sprites of a step (x 3, 10, 17, frames from `frames`), shown or removed.
constexpr int32_t kSpriteLayer = 1;
constexpr int32_t kRankColumns[] = {3, 10, 17};
constexpr int32_t kRankRowOffset = 42;

void rank_sprites(uint32_t call, uint32_t frames) {
    for (int column = 0; column < 3; ++column) {
        const int32_t frame = load<int16_t>(frames + 2 * column);
        int32_t top;
        {
            const PushedWords savedFrame{static_cast<uint32_t>(frame)};
            top = call_game<int32_t>(kScreenTop);
        }
        call_game(call, kSpriteLayer, kRankColumns[column], top + kRankRowOffset, frame);
    }
}

// The step's list of extra sprites (count, then frame / x / y triples from the record's list position), shown or
// removed. Returns the count.
uint32_t step_sprites(const Shot& s, uint32_t call) {
    const auto entry = [&s](int32_t index) { return kStepSprites + 2 * (s.camera.list_cursor() + index); };
    const uint32_t count = load<uint16_t>(entry(0));
    for (int32_t i = 0; i < static_cast<int32_t>(count); ++i) {
        const int32_t frame = load<int16_t>(entry(3 * i + 1));
        const int32_t y = load<uint16_t>(entry(3 * i + 3));
        int32_t top;
        {
            const PushedWords savedFrame{static_cast<uint32_t>(frame)};
            top = call_game<int32_t>(kScreenTop);
        }
        call_game(call, kSpriteLayer, static_cast<int32_t>(load<uint16_t>(entry(3 * i + 2))), y + top, frame);
    }
    return count;
}

// Shot 20: the goal-of-the-day result. On the display clock: the title on frame 1, the points gauge for 120 frames
// from step 2's time, and per step (times at 0C141190) a commentary sample, the step's rank sprites (the previous
// step's removed) and its list of sprites; the replay freezes for 151 frames. 150 frames later the sprites go,
// replaced by the closing ones, and the step advances; in between the step's +6 sprite blinks every 20 frames.
void present_result(Shot& s) {
    constexpr uint16_t kTitleFrame = 17975;
    constexpr int32_t kTitleSpan = 80, kTitleY = 4;
    constexpr int32_t kGaugeFrames = 120, kGaugeMaximum = 80;
    constexpr int32_t kStepHold = 150;
    constexpr int32_t kFreezeFrames = 151;
    constexpr int32_t kBlinkFrame = 17984, kBlinkRowOffset = 37, kBlinkPeriod = 40, kBlinkOn = 20;
    const ReplayCamera& cam = s.camera;
    call_game(kTransformSlots, cam.address());
    const auto clock = [] { return static_cast<int32_t>(load<uint16_t>(kDisplayClock)); };
    const auto step_time = [&cam] { return static_cast<int32_t>(load<int16_t>(kStepTimes + 2 * cam.step())); };
    if (clock() == 1) {
        cam.set_list_cursor(0);
        const int32_t width = load<uint8_t>(kLayoutWidths + 6 * (kTitleFrame & kSpriteFrameMask));
        const int32_t left = (kTitleSpan - width) / 2;
        store<uint32_t>(kTitleSprite, call_game<uint32_t>(kSpriteAlloc, kSpriteLayer, left, kTitleY,
                                                          static_cast<int32_t>(static_cast<int16_t>(kTitleFrame))));
    }
    const int32_t gauge = clock() - load<int16_t>(kStepTimes + 4);
    if (gauge >= 0 && !(gauge >= kGaugeFrames)) {
        call_game(kHudSetGauge, 0, 2, gauge > kGaugeMaximum ? kGaugeMaximum : gauge, 60);
    }
    if (clock() == step_time()) {
        const uint32_t sounds = load<int8_t>(kLanguage) == 0 ? kResultSounds : kResultSoundsAlternate;
        call_game(kPlaySoundB, load<uint32_t>(sounds + 4 * cam.step()));
        if (cam.signed_step() != 0) rank_sprites(kSpriteFree, s.rankSprites + 8 * (cam.step() - 1));
        rank_sprites(kSpriteAlloc, s.rankSprites + 8 * cam.step());
        step_sprites(s, kSpriteAlloc);
        store<int32_t>(kSlowMotion, kFreezeFrames);
        return;
    }
    if (clock() == step_time() + kStepHold) {
        cam.advance_step();
        constexpr int32_t kClosing[] = {18413, 18419, 18410}, kClosingAlternate[] = {18419, 18413, 18407};
        const int32_t* closing = side_state_2047() ? kClosing : kClosingAlternate;
        for (int column = 0; column < 3; ++column) {
            const int32_t top = call_game<int32_t>(kScreenTop);
            call_game(kSpriteAlloc, kSpriteLayer, kRankColumns[column], top + kRankRowOffset, closing[column]);
        }
        const uint32_t count = step_sprites(s, kSpriteFree);
        // The list position moves past the count and the triples (the count taken as a signed byte).
        const int32_t used = static_cast<int8_t>(count);
        cam.set_list_cursor(static_cast<uint8_t>(cam.signed_list_cursor() + (3 * used + 1)));
        return;
    }
    if (!(clock() >= step_time())) return;
    if (clock() > step_time() + kStepHold) return;
    const uint32_t blink = s.rankSprites + 8 * cam.step() + 6;
    if (load<int16_t>(blink) == 0) return;
    const int32_t phase = game_mod(clock() - step_time(), kBlinkPeriod);
    const uint32_t call = phase < kBlinkOn ? kSpriteAlloc : kSpriteFree;
    int32_t top;
    {
        const PushedWords savedFrame{static_cast<uint32_t>(kBlinkFrame)};
        top = call_game<int32_t>(kScreenTop);
    }
    call_game(call, kSpriteLayer, load<uint16_t>(blink) + 1, top + kBlinkRowOffset, kBlinkFrame);
}

// Shot 53: the offside view. While the replay is at 2 frames before the frame at 0C29E16C the camera holds: for
// 130 frames 15 across from the ball 4 high, then moving a sixtieth of the way to the defender at play block +116
// each frame up to frame 190; slow motion is set each frame. Every frame a red line is drawn across the pitch at
// the x of the player at +117 (at the centre line when he is in his own half).
void present_offside_line(Shot& s) {
    constexpr int32_t kHoldFrames = 130, kMoveUntil = 190;
    constexpr float kLineY = 0x1.999998p-4f, kLineZ = 34.0f;
    constexpr uint32_t kRed = 0xFFFF0000;
    const ReplayCamera& cam = s.camera;
    const uint32_t play = play_block(s.context);
    const uint32_t defender = player_record(s.context, signed_index(load<int8_t>(play + 116)));
    const float stepX = (load<float>(defender + kPlayerX) - ball_x(s.context)) / 60.0f;
    const float stepZ = (load<float>(defender + kPlayerZ) - ball_z(s.context) + 0.0f) / 60.0f;
    if (static_cast<int32_t>(load<uint16_t>(kTargetChangeFrame)) - 2 == replay_frame()) {
        store<int32_t>(kOffsideCounter, load<int32_t>(kOffsideCounter) + 1);
        save_replay_position(cam.address());
        if (load<int32_t>(kOffsideCounter) > kHoldFrames) {
            cam.set_step(1);
            if (load<int32_t>(kOffsideCounter) < kMoveUntil) {
                store<float>(kOffsideCameraX, load<float>(kOffsideCameraX) + stepX);
                store<float>(kOffsideCameraZ, load<float>(kOffsideCameraZ) + stepZ);
            }
            cam.set_x(load<float>(kOffsideCameraX));
            cam.set_y(4.0f);
            cam.set_z(load<float>(kOffsideCameraZ));
        } else {
            cam.set_step(0);
            const float x = ball_x(s.context);
            store<float>(kOffsideCameraX, x);
            cam.set_x(x);
            cam.set_y(4.0f);
            const float z = ball_z(s.context) + 15.0f;
            store<float>(kOffsideCameraZ, z);
            cam.set_z(z);
        }
        store<int32_t>(kSlowMotion, -45);
    } else {
        store<int32_t>(kOffsideCounter, 0);
    }
    // The line's two ends, in the frame words gfx_draw_line reads.
    const uint32_t lineMan = player_record(s.context, signed_index(load<int8_t>(play + 117)));
    const uint32_t from = s.frame[24], to = s.frame[12];
    store<float>(from, load<float>(lineMan + kPlayerX));
    store<float>(to, load<float>(lineMan + kPlayerX));
    if ((load<int8_t>(lineMan + kPlayerSide) == 0 && load<float>(lineMan + kPlayerX) > 0.0f) ||
        (load<int8_t>(lineMan + kPlayerSide) == 1 && 0.0f > load<float>(lineMan + kPlayerX))) {
        store<float>(to, 0.0f);
        store<float>(from, 0.0f);
    }
    store<float>(from + 4, kLineY);
    store<float>(from + 8, kLineZ);
    store<float>(to + 4, kLineY);
    store<float>(to + 8, -kLineZ);
    call_game(kLookAtSave, load<uint32_t>(s.context + kCameraObject));
    call_game(kLineSetup);
    call_game(kLineStateA, 1.0f);
    call_game(kLineStateB, 2.0f);
    call_game(kDrawLine, from, to, kRed);
}

void present_nothing(Shot&) {}

using Presentation = void (*)(Shot&);

// Table B at 0C0D6700, entry by entry.
constexpr Presentation kPresentations[] = {
    present_half_speed_before_kind_2,   //  0
    present_nothing,                    //  1
    present_nothing,                    //  2
    present_slow_down_on_shot,          //  3
    present_slow_down_on_shot,          //  4
    present_slow_down_on_shot,          //  5
    present_three_quarter_speed,        //  6
    present_half_speed_last_record,     //  7
    present_half_speed_last_record,     //  8
    present_nothing,                    //  9
    present_nothing,                    // 10
    present_build_up_speeds,            // 11
    present_nothing,                    // 12
    present_nothing,                    // 13
    present_nothing,                    // 14
    present_half_speed_before_kind_2,   // 15
    present_slow_down_on_last_event,    // 16
    present_rate_for_length_900,        // 17
    present_nothing,                    // 18
    present_nothing,                    // 19
    present_result,                     // 20
    present_nothing,                    // 21
    present_nothing,                    // 22
    present_nothing,                    // 23
    present_one_two,                    // 24
    present_rate_for_length_900,        // 25
    present_rate_for_length_900,        // 26
    present_nothing,                    // 27
    present_nothing,                    // 28
    present_nothing,                    // 29
    present_nothing,                    // 30
    present_nothing,                    // 31
    present_nothing,                    // 32
    present_rate_for_length_840,        // 33
    present_rate_for_length_840,        // 34
    present_rate_for_length_840,        // 35
    present_rate_for_length_840,        // 36
    present_rate_for_length_840,        // 37
    present_rate_for_length_840,        // 38
    present_rate_for_length_840,        // 39
    present_rate_for_length_840,        // 40
    present_rate_for_length_840,        // 41
    present_rate_for_length_840,        // 42
    present_rate_for_length_840,        // 43
    present_rate_for_length_840,        // 44
    present_rate_for_length_840,        // 45
    present_rate_for_length_840,        // 46
    present_rate_for_length_840,        // 47
    present_rate_for_length_840,        // 48
    present_rate_for_length_840,        // 49
    present_rate_for_length_840,        // 50
    present_rate_for_length_840,        // 51
    present_nothing,                    // 52
    present_offside_line,               // 53
    present_speed_160,                  // 54
};
static_assert(sizeof kPresentations / sizeof kPresentations[0] == kShotCodes, "one presentation per shot code");

// ---- Timing ------------------------------------------------------------------------------------------------------

// The event cursor follows the replay; slow motion and freezes count out; otherwise the rate moves toward the
// target (by 8 a frame) or changes by it, and the saved position comes back on its frame. The celebration runs at
// its own rate, and no shot leaves the camera under 0.1.
void advance_timing(Shot& s) {
    constexpr int32_t kRateStep = 8, kRateTolerance = 7, kSlowestRate = 16;
    constexpr int32_t kSlowMotionAfterEvent = -28;
    constexpr uint32_t kPlayModeWord = 112;
    constexpr int32_t kCelebrationShot = 13;
    constexpr uint8_t kCelebrationEnd = 10;
    const ReplayCamera& cam = s.camera;
    if (!(s.event.frame() > replay_frame())) {
        if (event_cursor() < s.goal.event_count()) {
            store<uint8_t>(kEventCursor, static_cast<uint8_t>(load<int8_t>(kEventCursor) + 1));
        }
    }
    s.positionFlag = false;
    if (load<int32_t>(kSlowMotion) != 0) {
        if (load<int32_t>(kSlowMotion) < 0) {
            store<int32_t>(kPlaybackRate, 4);
            if (load<int32_t>(play_block(s.context) + kPlayModeWord) != 2) store<int32_t>(kPlaybackRate, 1);
            store<int32_t>(kSlowMotion, load<int32_t>(kSlowMotion) + 1);
        } else {
            store<int32_t>(kPlaybackRate, 0);
            store<int32_t>(kSlowMotion, load<int32_t>(kSlowMotion) - 1);
        }
        if (load<int32_t>(kSlowMotion) == 0) {
            store<int32_t>(kPlaybackRate, kNormalRate);
            s.positionFlag = true;
        }
    } else if (load<int32_t>(kRestoreFrame) > replay_frame()) {
        if (cam.target_rate() > 0) {
            if (load<int32_t>(kPlaybackRate) > cam.target_rate() + kRateTolerance) {
                store<int32_t>(kPlaybackRate, load<int32_t>(kPlaybackRate) - kRateStep);
            } else if (load<int32_t>(kPlaybackRate) < cam.target_rate() - kRateTolerance) {
                store<int32_t>(kPlaybackRate, load<int32_t>(kPlaybackRate) + kRateStep);
            } else {
                store<int32_t>(kPlaybackRate, cam.target_rate());
            }
        } else {
            const int32_t rate = load<int32_t>(kPlaybackRate) + cam.target_rate();
            store<int32_t>(kPlaybackRate, rate);
            if (!(rate > kSlowestRate)) store<int32_t>(kPlaybackRate, kSlowestRate);
            // On the frame before the event: the rest of this frame at normal speed, then slow motion.
            if (replay_frame() == s.event.frame() - 1) {
                store<int32_t>(kPlaybackRate, kNormalRate - load<int32_t>(kRateFraction));
                store<int32_t>(kSlowMotion, kSlowMotionAfterEvent);
                store<int32_t>(kRestoreFrame, 0);
            }
        }
    } else if (!s.positionFlag && cam.shot() != kCelebrationShot) {
        store<int32_t>(kPlaybackRate, kNormalRate);
    }
    if (load<int32_t>(kRestoreFrame) == replay_frame()) restore_replay_position(cam.address());
    if (cam.shot() == kCelebrationShot) {
        if (load<uint32_t>(match_state(s.context) + 32) != 0) {
            store<int32_t>(kPlaybackRate, cam.step() >= kCelebrationEnd ? 0 : kNormalRate);
        } else {
            store<int32_t>(kPlaybackRate, game_div(static_cast<int32_t>(s.goal.length()) << 8, 480));
        }
    }
    if (kLowestHeight > cam.y()) cam.set_y(kLowestHeight);
}

// After the placement (0C0D65CC): in playback only, the sprite set for the result shot, the slot fields set from
// the record on the replay frame of the second-last event, the shot's presentation (not for the last event, except
// in shots 20 and 54) and the timing step.
void present_and_time(Shot& s) {
    if (load<int8_t>(kCaptureMode) != kPlaybackMode) return;
    s.rankSprites = side_state_2047() ? kRankSpritesAlternate : kRankSprites;
    const ReplayCamera& cam = s.camera;
    if (s.goal.event_count() != event_cursor() || cam.shot() == 20 || cam.shot() == 54) {
        if (s.event.frame() == replay_frame() && s.goal.event_count() - 1 == event_cursor()) {
            const uint32_t sideWord = load<uint32_t>(s.context + kWorld) + kWorldSideWord;
            store<uint32_t>(sideWord, s.goal.scoring_side());
            call_game(kSetSlotField36, 0, s.goal.slot_field(0x0005));
            call_game(kSetSlotField36, 1, s.goal.slot_field(0x1005));
        }
        if (cam.shot() < kShotCodes) kPresentations[cam.shot()](s);
    }
    advance_timing(s);
}

}  // namespace

// camera_replay_shot_step @0C0D3480: one frame of the replay camera, for the camera record `camera` (context
// +28) in state 11.
void replay_shot_step(uint32_t camera, ContextPointer context) {
    const SavedMacl savedMacl;
    GuestFrame frame(172);   // r8, fr12, pr, macl and 156 bytes of locals
    const GoalRecord goal(kGoalRecords + multiply_u16(load<uint8_t>(kRecordIndex), kGoalRecordSize));
    const int32_t defendingSide = (static_cast<int32_t>(goal.scoring_side()) + 1) & 1;
    const uint32_t defendingTeam = load<uint32_t>(context.address + kTeams + 4 * defendingSide);
    // Past the last event the cursor equals the count; the last event stays current.
    const int32_t cursor = load<uint8_t>(kEventCursor);
    const GoalEvent event = goal.event(cursor == goal.event_count() ? cursor - 1 : cursor);
    Shot s{ReplayCamera(camera),
           goal,
           event,
           player_record(context.address, signed_index(event.player_slot())),
           defendingTeam,
           static_cast<float>(load<int32_t>(kPlaybackRate)) * 0x1p-8f,
           0.0f,
           0,
           false,
           context.address,
           frame};
    const uint8_t shot = s.camera.shot();
    if (shot < kShotCodes && kPlacements[shot](s) == Flow::kEnd) return;
    present_and_time(s);
}

}  // namespace vs2::game::camera

VS2_GAME_FUNCTION(0x0C0D1F88, math_fsca_sin, game::camera::fsca_sine)
VS2_GAME_FUNCTION(0x0C0D1F9E, math_fsca_cos, game::camera::fsca_cosine)
VS2_GAME_FUNCTION(0x0C0D1FB4, math_fsca_sin_scaled, game::camera::fsca_scaled_sine)
VS2_GAME_FUNCTION(0x0C0D1FCE, math_fsca_cos_scaled, game::camera::fsca_scaled_cosine)
VS2_GAME_FUNCTION(0x0C0D1FE8, camera_replay_restore_position, game::camera::restore_replay_position)
VS2_GAME_FUNCTION(0x0C0D2E14, camera_replay_save_position, game::camera::save_replay_position)
VS2_GAME_FUNCTION(0x0C0D33E0, camera_replay_place_toward, game::camera::place_camera_toward)
VS2_GAME_FUNCTION(0x0C0D3480, camera_replay_shot_step, game::camera::replay_shot_step)
