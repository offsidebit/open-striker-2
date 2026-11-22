// The slot-7 step of a player's state record (entry 7 of the slot-step dispatcher). On its first run it picks the
// side of the pitch to work on (the sign byte +101: from the z of the player named by the world's owner word, or
// from the player's own z). While the player's action code is below 71 and he is not the designated player of the
// third side record, it looks for a clear target - toward the ball's x and +-34 in z, then toward the goal line
// corners (+-5, +-26), then a heading 12 along the x axis toward z +-34 checked with ai_cone_clear_both_sides - and
// loads the matching slot-table action into the AI record together with the heading. Afterwards it decides whether
// the record's "done" byte (+10) is set, picks the AI state code (+964) and drops the slot when the sides no longer
// match. What the slot means in the match is not established; the names describe the mechanics.
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "gfx/vector_unit.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kActionCodeAtLeast71 = 0x0C09CB84;  // player_target_action_code_ge_71(record) -> int
constexpr uint32_t kSetSlot = 0x0C09CB96;              // player_set_action_slot(record, slot); reads the context
constexpr uint32_t kFindClearHeading = 0x0C0A3878;     // ai_find_clear_target_heading(record, &heading, x, z)
constexpr uint32_t kFindClearNarrow = 0x0C0A393E;      // ai_find_clear_target_narrow(record, &heading, x, z)
constexpr uint32_t kConeClearBothSides = 0x0C0A1E4A;   // ai_cone_clear_both_sides(record, heading) -> int
constexpr uint32_t kRefreshSlotTable = 0x0C0E7654;     // player_refresh_slot_table(ai, row)
constexpr uint32_t kTeamAnyInCone = 0x0C0E4C8A;        // team_any_in_cone(player, side, heading, near, far, width)
constexpr uint32_t kTrackPos = 0x0C071DB2;             // match_track_pos(world, entry, &x, &z)
constexpr uint32_t kSideMismatch = 0x0C0A1EC0;         // ai_step_side_mismatch(record) -> int

// Saved r8..r13 (24), fr12..fr15 (16), pr and macl (8), then 40 bytes of locals.
constexpr uint32_t kFrameBytes = 24 + 16 + 8 + 40;
constexpr uint32_t kLocalHeading = 0;   // word: the heading found (written by the target searches) or computed
constexpr uint32_t kLocalPending = 4;   // word: 1 when a target is to be loaded with slot-table row 2
constexpr uint32_t kLocalTrackX = 8, kLocalTrackZ = 12;  // match_track_pos's results

// The state record handed in.
constexpr uint32_t kRecordPlayer = 0;      // word: the player record
constexpr uint32_t kRecordAi = 4;          // word: the player's AI record
constexpr uint32_t kRecordFlag9 = 9;       // u8: set to 1 on the first run
constexpr uint32_t kRecordDone = 10;       // s8: set to 1 once the slot's job is over
constexpr uint32_t kRecordPhase = 11;      // u8: 0 fresh, 7 set up
constexpr uint32_t kRecordMode = 14;       // u8: cleared on the first run
constexpr uint32_t kRecordNearLine = 72;   // word: set to 1 when the AI record's +524 is within 41.5
constexpr uint32_t kRecordSide = 101;      // s8: +1 / -1 the side of the pitch (sign of z) worked on, 0 undecided
constexpr uint32_t kRecordRequest = 156;   // s8: a pending target request (consumed here)
constexpr uint32_t kRecordFlag157 = 157;   // u8: set to 1 on the first run

// The player record.
constexpr uint32_t kPlayerId = 12;         // s8: the player's index (compared with the owner words)
constexpr uint32_t kPlayerSide = 14;       // s8: index of the player's side record
constexpr uint32_t kPlayerOtherSide = 15;  // s8: the opposing side's index
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;

// The AI record.
constexpr uint32_t kAiHeading = 52;        // word: the target heading (u16)
constexpr uint32_t kAiTargetSet = 101;     // u8: set to 1 with a new heading
constexpr uint32_t kAiBallHeading = 132;   // s16
constexpr uint32_t kAiValue148 = 148, kAiValue152 = 152;  // floats compared with each other
constexpr uint32_t kAiFacing = 244;        // s16: compared with the new heading to turn it by an eighth
constexpr uint32_t kAiLineDistance = 524;  // float
constexpr uint32_t kAiArrived = 556;       // s8
constexpr uint32_t kAiMoveKind = 765;      // u8: 2 = a move along the event track
constexpr uint32_t kAiStateCode = 964;     // u8: the AI state chosen

// Context and world words.
constexpr uint32_t kCtxSideRecords = 0x14;    // pointer: 44-byte side records; byte +38 a designated player
constexpr uint32_t kSideRecordSize = 44, kSideDesignated = 38;
constexpr uint32_t kThirdSideDesignated = 2 * kSideRecordSize + kSideDesignated;  // +126, read directly
constexpr uint32_t kWorldBall = 14488;        // word: the ball record (x at +8, heading s16 at +6)
constexpr uint32_t kWorldOwner = 14504;       // word: the index of the player owning the ball
constexpr uint32_t kWorldEventFlag = 14680;   // s8
constexpr uint32_t kStateCode = 4;            // word in the match state record
constexpr uint32_t kStateKicker = 60;         // word: a player index
constexpr uint32_t kStateCounter = 96;        // word
constexpr uint32_t kStateTaker = 204;         // word: a player index
constexpr int32_t kStateCode5 = 5;
constexpr int32_t kCounterLimit = 180;
constexpr int32_t kTrackEntry = 47;

constexpr float kCentreBand = 0x1.233332p+3f;    // 9.1 (0x41119999)
constexpr float kOwnerCentreBand = 0x1.233332p+2f;  // 4.55 (0x40919999)
constexpr float kLineBand = 41.5f;
constexpr float kWideX = 0x1.587AEp+5f;          // 43.06 (0x422C3D70)
constexpr float kFarX = 50.5f;
constexpr float kSideZ = 34.0f;
constexpr float kCornerX = 5.0f, kCornerZ = 26.0f;
constexpr float kStepAlongX = 12.0f;
constexpr float kConeNear = 0.0f, kConeFar = 5.0f, kConeWidth = 0.75f;
constexpr float kTrackReachSquared = 0x1.01028p+5f;  // 32.126221 (0x42008140)

constexpr uint32_t kHalfTurnMinusOne = 32767;
constexpr uint32_t kEighthTurn = 8191;
constexpr int32_t kBallHeadingWindow = 24575;
constexpr uint8_t kPhaseSetUp = 7;

// The slot-table rows loaded into the AI record.
constexpr uint32_t kRowRequested = 2, kRowFound = 4, kRowFallback = 0;

// The AI state codes.
constexpr uint8_t kStateDefault = 2, kStateKickerCode = 1, kStateTakerCode = 6, kStateActive = 7;

uint32_t player_id(uint32_t player) { return signed_index(load<int8_t>(player + kPlayerId)); }
int8_t side_sign(uint32_t record) { return load<int8_t>(record + kRecordSide); }

// The side sign from a z: +1 when z is negative, else -1.
void set_side_from_z(uint32_t record, float z) { store<int8_t>(record + kRecordSide, 0.0f > z ? 1 : -1); }

// The designated-player byte at `offset` in the side records, as the index it is compared with.
uint32_t designated_player(ContextPointer context, uint32_t offset) {
    return signed_index(load<int8_t>(load<uint32_t>(context.address + kCtxSideRecords) + offset));
}

// The offset of the player's side record (the original multiplies with muls.w, leaving the product in MACL).
uint32_t side_record_offset(uint32_t player) {
    return static_cast<uint32_t>(multiply_s16(kSideRecordSize, signed_index(load<int8_t>(player + kPlayerSide))));
}

// First run: mark the record set up and decide the side to work on - from the owner's z (none when he is within
// 4.55 of the centre line, or when the player owns the ball himself), else from the player's own z.
void set_up(uint32_t record, uint32_t player, uint32_t ai, MatchContext ctx) {
    store<uint8_t>(record + kRecordFlag9, 1);
    store<uint8_t>(record + kRecordPhase, kPhaseSetUp);
    store<uint8_t>(record + kRecordMode, 0);
    store<uint8_t>(record + kRecordFlag157, 1);
    if (kLineBand > std::fabs(load<float>(ai + kAiLineDistance))) store<uint32_t>(record + kRecordNearLine, 1);

    if (load<uint32_t>(ctx.world() + kWorldOwner) == player_id(player)) {
        store<int8_t>(record + kRecordSide, 0);
    } else {
        const uint32_t owner = ctx.player(static_cast<int32_t>(load<uint32_t>(ctx.world() + kWorldOwner)));
        set_side_from_z(record, load<float>(owner + kPlayerZ));
        if (kOwnerCentreBand > std::fabs(load<float>(owner + kPlayerZ))) store<int8_t>(record + kRecordSide, 0);
    }
    if (side_sign(record) == 0) set_side_from_z(record, load<float>(player + kPlayerZ));
}

// Whether the player is near the centre line (|z| < 9.1) but wide (|x| > 43.06).
bool wide_on_centre_line(uint32_t player) {
    return kCentreBand > std::fabs(load<float>(player + kPlayerZ)) &&
           std::fabs(load<float>(player + kPlayerX)) > kWideX;
}

// The searches for a clear target. Each one found sets `found`; the heading is left in the frame's heading word.
// The second try of each pair mirrors the first one's z: 0 > -z selects the negative constant, as the original
// compares.
void search_targets(uint32_t record, uint32_t player, ContextPointer context, MatchContext ctx, const GuestFrame& frame,
                    bool& found) {
    const uint32_t heading = frame[kLocalHeading];
    const float ballX = load<float>(load<uint32_t>(ctx.world() + kWorldBall) + 8);
    const float towardZ = side_sign(record) >= 0 ? kSideZ : -kSideZ;
    if (call_game<int32_t>(kFindClearHeading, record, heading, ballX, towardZ) != 0 ||
        call_game<int32_t>(kFindClearHeading, record, heading, ballX, 0.0f > -towardZ ? -kSideZ : kSideZ) != 0) {
        store<uint32_t>(frame[kLocalPending], 1);
        found = true;
    }
    if (load<uint32_t>(frame[kLocalPending]) != 0 || found) return;

    const float cornerX = 0.0f > load<float>(player + kPlayerX) ? -kCornerX : kCornerX;
    const float cornerZ = side_sign(record) >= 0 ? kCornerZ : -kCornerZ;
    if ((wide_on_centre_line(player) && call_game<int32_t>(kFindClearNarrow, record, heading, cornerX, cornerZ) != 0) ||
        call_game<int32_t>(kFindClearNarrow, record, heading, cornerX, 0.0f > -cornerZ ? -kCornerZ : kCornerZ) != 0)
        found = true;
    if (load<uint32_t>(frame[kLocalPending]) != 0 || found) return;

    // A point 12 along x toward the centre and at z +-34 on the player's own side; its heading must have clear
    // cones on both sides.
    const float targetZ = 0.0f > load<float>(player + kPlayerZ) ? -kSideZ : kSideZ;
    const float step = 0.0f > load<float>(player + kPlayerX) ? kStepAlongX : -kStepAlongX;
    const float targetX = load<float>(player + kPlayerX) + step;
    const float dz = targetZ - load<float>(player + kPlayerZ);
    const float dx = targetX - load<float>(player + kPlayerX);
    const uint32_t angle = static_cast<uint16_t>(context_angle(context, dx, dz));
    store<uint32_t>(heading, angle);
    if (call_game<int32_t>(kConeClearBothSides, record, angle) != 0) found = true;
}

// No target: a heading along the side (0, or half a turn on the negative side; a quarter turn more when wide on
// the centre line), turned by an eighth toward the AI facing when the player's side or the other side has someone
// in the cone ahead or the player is far out (|x| > 50.5).
void load_fallback_heading(uint32_t record, uint32_t player, uint32_t ai, const GuestFrame& frame) {
    const uint32_t heading = frame[kLocalHeading];
    store<uint32_t>(heading, side_sign(record) >= 0 ? kHalfTurnMinusOne : 0);
    if (wide_on_centre_line(player)) store<uint32_t>(heading, (load<uint32_t>(heading) + kHalfTurnMinusOne) & 0xFFFF);

    const auto someone_in_cone = [&](uint32_t sideOffset) {
        return call_game<int32_t>(kTeamAnyInCone, player, signed_index(load<int8_t>(player + sideOffset)),
                                  load<uint32_t>(heading), kConeNear, kConeFar, kConeWidth) != 0;
    };
    if (someone_in_cone(kPlayerSide) || someone_in_cone(kPlayerOtherSide) ||
        std::fabs(load<float>(player + kPlayerX)) > kFarX) {
        const int16_t toward = static_cast<int16_t>(load<int16_t>(ai + kAiFacing) - load<uint32_t>(heading));
        if (toward > 0)
            store<uint32_t>(heading, load<uint32_t>(heading) + kEighthTurn);
        else
            store<uint32_t>(heading, load<uint32_t>(heading) - kEighthTurn);
    }
    call_game(kRefreshSlotTable, ai, kRowFallback);
}

// Whether the slot's job is over: for a move along the event track, when the player is within reach of the track's
// entry 47 (and is not the taker, and the world's event flag is clear); otherwise when the AI record's +148 passed
// +152, the player owns the ball, or he has arrived and the ball's heading is within 24575 of his.
bool job_over(uint32_t player, uint32_t ai, MatchContext ctx, const GuestFrame& frame) {
    if (load<uint8_t>(ai + kAiMoveKind) == 2) {
        if (load<uint32_t>(ctx.state() + kStateTaker) == player_id(player)) return false;
        if (load<int8_t>(ctx.world() + kWorldEventFlag) != 0) return false;
        call_game(kTrackPos, ctx.world(), kTrackEntry, frame[kLocalTrackX], frame[kLocalTrackZ]);
        const float trackZ = load<float>(frame[kLocalTrackZ]), trackX = load<float>(frame[kLocalTrackX]);
        const float dz = load<float>(player + kPlayerZ) - trackZ;
        const float dx = load<float>(player + kPlayerX) - trackX;
        return kTrackReachSquared > gfx::vector_unit::planar_length_squared(dx, dz);
    }
    if (load<float>(ai + kAiValue148) > load<float>(ai + kAiValue152)) return true;
    if (load<uint32_t>(ctx.world() + kWorldOwner) == player_id(player)) return true;
    if (load<int8_t>(ai + kAiArrived) == 0) return false;
    const uint32_t ball = load<uint32_t>(ctx.world() + kWorldBall);
    const int16_t diff = static_cast<int16_t>(load<int16_t>(ball + 6) - load<int16_t>(ai + kAiBallHeading));
    return !(diff >= kBallHeadingWindow);
}

}  // namespace

void slot7_step(uint32_t record, ContextPointer context) {
    SavedMacl savedMacl;   // the original pushes MACL around its multiplication
    GuestFrame frame(kFrameBytes);
    const MatchContext ctx(context);
    const uint32_t player = load<uint32_t>(record + kRecordPlayer);
    const uint32_t ai = load<uint32_t>(record + kRecordAi);

    const uint8_t phase = load<uint8_t>(record + kRecordPhase);
    if (phase != 0 && phase != kPhaseSetUp) set_up(record, player, ai, ctx);

    if (call_game<int32_t>(kActionCodeAtLeast71, record) != 0) {
        // nothing to look for
    } else if (designated_player(context, kThirdSideDesignated) == player_id(player)) {
        call_game(kSetSlot, record, 0u);
    } else if (load<int32_t>(ctx.state() + kStateCode) == kStateCode5 &&
               designated_player(context, side_record_offset(player) + kSideDesignated) == player_id(player)) {
        store<uint8_t>(ai + kAiStateCode, kStateDefault);
    } else {
        store<uint32_t>(frame[kLocalPending], 0);
        if (load<int8_t>(record + kRecordRequest) != 0) store<uint32_t>(frame[kLocalPending], 1);
        store<int8_t>(record + kRecordRequest, 0);

        bool found = false;
        search_targets(record, player, context, ctx, frame, found);
        if (found || (load<uint32_t>(ctx.world() + kWorldOwner) == player_id(player) &&
                      load<int32_t>(ctx.state() + kStateCounter) > kCounterLimit)) {
            call_game(kRefreshSlotTable, ai, load<uint32_t>(frame[kLocalPending]) != 0 ? kRowRequested : kRowFound);
        } else if (load<int8_t>(ctx.world() + kWorldEventFlag) == 0 ||
                   load<uint32_t>(ctx.world() + kWorldOwner) == player_id(player)) {
            load_fallback_heading(record, player, ai, frame);
        }
        // The heading word is stored whenever the step got this far - also when no search wrote it, in which case
        // it is whatever the frame held, as in the original.
        store<uint32_t>(ai + kAiHeading, load<uint32_t>(frame[kLocalHeading]) & 0xFFFF);
        store<uint8_t>(ai + kAiTargetSet, 1);
    }

    if (load<int8_t>(record + kRecordDone) == 0 && job_over(player, ai, ctx, frame))
        store<int8_t>(record + kRecordDone, 1);

    uint8_t code = kStateDefault;
    if (load<uint32_t>(ctx.state() + kStateKicker) == player_id(player))
        code = kStateKickerCode;
    else if (load<uint32_t>(ctx.state() + kStateTaker) == player_id(player))
        code = kStateTakerCode;
    else if (load<int8_t>(record + kRecordDone) == 0)
        code = kStateActive;
    store<uint8_t>(ai + kAiStateCode, code);

    if (call_game<int32_t>(kSideMismatch, record) != 0) call_game(kSetSlot, record, 0u);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C09F3E0, ai_slot7_step, game::player::slot7_step)
