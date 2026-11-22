// Set-up of the set-piece event whose spot is a corner of the pitch (x = +-51.8155, z = +-33.6578, the corner on the
// ball's side): it rolls the event's three choice bytes (+70 one of three, shuffled by a second roll; +71 one of
// three; +72 a count 7..18), aims the event at a point on the team's line, orders seven slots of the event's second
// record by a table row chosen by the side of the pitch, then sets every player's points and refreshes the teams.
// That the event is a corner kick is suggested by the spot; it is not otherwise established.
#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kRandomAbs = 0x0C10AA1C;        // rand_float_abs() -> 0..1
constexpr uint32_t kCachedPos = 0x0C073564;        // obj_get_cached_pos_39a4(world, &x, &y, &z)
constexpr uint32_t kStorePos = 0x0C0F25F8;         // player_store_pos_xy(event, x, z)
constexpr uint32_t kSetFixedPair = 0x0C0F0ABA;     // util_set_fixed_pair_15_degrees(event)
constexpr uint32_t kAssignRows = 0x0C0F1468;       // team_assign_row_positions(event)
constexpr uint32_t kSetPiecePoints = 0x0C0F0418;   // player_set_piece_points_second_kind(event, player)
constexpr uint32_t kSyncPositions = 0x0C0F5422;    // player_sync_pos_vec(event)
constexpr uint32_t kScanPair = 0x0C0F205E;         // player_pair_nearest_players(event)
constexpr uint32_t kScanTeam = 0x0C0F1BFC;         // set_piece_clear_spot_area(event)
constexpr uint32_t kUpdateFloatPairs = 0x0C0F518A; // team_update_player_float_pairs(event)

// Saved r8..r13, fr13..fr15 and pr, plus 16 bytes of locals.
constexpr uint32_t kFrameBytes = 6 * 4 + 3 * 4 + 4 + 16;
constexpr uint32_t kBallX = 0, kBallY = 12, kBallZ = 8;  // obj_get_cached_pos_39a4's results

// The match context (r14).
constexpr uint32_t kCtxDirection = 0;  // word: the direction routine (dx, dz) -> 16-bit angle
constexpr uint32_t kCtxWorld = 4;
constexpr uint32_t kCtxTeams = 76;
constexpr uint32_t kCtxPlayers = 196;

// The event record.
constexpr uint32_t kEventTeam = 0;          // word: the team record
constexpr uint32_t kEventSlots = 4;         // word: the record whose slots get ordered
constexpr uint32_t kEventStage = 10;        // u8
constexpr uint32_t kEventSpotX = 28, kEventSpotZ = 32;
constexpr uint32_t kEventDirection = 60;    // s16
constexpr uint32_t kEventFacing = 62;       // u16
constexpr uint32_t kEventChoiceA = 70;      // s8: 0..2
constexpr uint32_t kEventChoiceB = 71;      // u8: 0..2
constexpr uint32_t kEventCount = 72;        // u8: 7..18 (or 1)
constexpr uint32_t kEventWord76 = 76;
constexpr uint32_t kEventDistance = 92;     // float
constexpr uint32_t kEventSlotOrder = 236;   // words, indexed by a slot byte of the slot record

// The team record.
constexpr uint32_t kTeamMode = 120;         // word: 1 selects the rolled aim
constexpr uint32_t kTeamLineX = 72;         // float, times 41.5 for choice B 2
constexpr uint32_t kTeamAimStep = 76;       // float
constexpr uint32_t kTeamAimBase = 752;      // float
constexpr uint32_t kTeamSideA = 58, kTeamSideB = 59;  // s8: chooses the slot table for z > 0 / otherwise
constexpr uint32_t kTeamPlayers = 4;        // 11 words: player indices

// The slot record.
constexpr uint32_t kSlotsRow = 284;         // s8: row of the slot tables
constexpr uint32_t kSlotsBytes = 347;       // s8 slot bytes, indexed by the table entries

constexpr uint32_t kSlotTableA = 0x0C16DFAA, kSlotTableB = 0x0C16E005, kSlotRowSize = 7;

constexpr float kCornerX = 0x1.9e862ep+5f;   // 51.81552 (0x424F4317)
constexpr float kCornerZ = 0x1.0d4316p+5f;   // 33.657757 (0x4206A18B)
constexpr float kStartDistance = -2.5f;
constexpr float kLineScale = 41.5f;
constexpr uint16_t kFacingAheadLeft = 35316, kFacingAheadRight = 62988;
constexpr uint16_t kFacingBehindLeft = 30219, kFacingBehindRight = 2548;
constexpr uint8_t kStageCorner = 4;
constexpr int32_t kMinCount = 7, kMaxCount = 18;
constexpr int32_t kSlotCount = 7;
constexpr uint32_t kTeamPlayerBytes = 44;

// The count of choice B: 7 + 11 * roll (from the original's float), clamped to 7..18.
void roll_count(uint32_t event) {
    const int32_t count = static_cast<int32_t>(op_ftrc(call_game<float>(kRandomAbs) * 11.0f)) + kMinCount;
    store<uint8_t>(event + kEventCount, static_cast<uint8_t>(count));
    if (load<uint8_t>(event + kEventCount) < kMinCount)
        store<uint8_t>(event + kEventCount, kMinCount);
    else if (load<uint8_t>(event + kEventCount) > kMaxCount)
        store<uint8_t>(event + kEventCount, kMaxCount);
}

}  // namespace

// set_piece_setup_corner @0C0F00C8 (event).
void set_piece_setup_corner(uint32_t event, ContextPointer context) {
    const GuestFrame frame(kFrameBytes);
    const uint32_t slots = load<uint32_t>(event + kEventSlots);
    const uint32_t team = load<uint32_t>(event + kEventTeam);

    store<uint8_t>(event + kEventStage, kStageCorner);
    store<uint32_t>(event + kEventWord76, 0);
    store<float>(event + kEventDistance, kStartDistance);
    store<uint8_t>(event + kEventChoiceA, static_cast<uint8_t>(op_ftrc(call_game<float>(kRandomAbs) * 3.0f)));
    float shuffle;
    {
        // The original keeps the choice's address pushed across the second roll.
        const PushedWords saved{event + kEventChoiceA};
        shuffle = call_game<float>(kRandomAbs);
    }
    const int32_t step = op_ftrc(shuffle * 2.0f) != 0 ? -1 : 1;
    store<int8_t>(event + kEventChoiceA, static_cast<int8_t>(load<int8_t>(event + kEventChoiceA) + step));
    if (load<int8_t>(event + kEventChoiceA) == 3)
        store<uint8_t>(event + kEventChoiceA, 0);
    else if (load<int8_t>(event + kEventChoiceA) == -1)
        store<uint8_t>(event + kEventChoiceA, 2);

    call_game<void>(kCachedPos, load<uint32_t>(context.address + kCtxWorld), frame[kBallX], frame[kBallY],
                    frame[kBallZ]);
    const float spotZ = 0.0f > load<float>(frame[kBallZ]) ? -kCornerZ : kCornerZ;
    const float spotX = 0.0f > load<float>(frame[kBallX]) ? -kCornerX : kCornerX;
    call_game<void>(kStorePos, event, spotX, spotZ);

    // Choice B (0..2) and the aim's x: on the team's line for choice B 2 in mode 1 (count 1), else a rolled step
    // along the team's aim line (12 * the roll in mode 1, 4 otherwise) with a rolled count.
    const float roll = call_game<float>(kRandomAbs) * 12.0f;
    store<uint8_t>(event + kEventChoiceB, static_cast<uint8_t>(op_ftrc(roll / 4.0f)));
    float aimX;
    if (load<uint32_t>(team + kTeamMode) == 1) {
        if (load<int8_t>(event + kEventChoiceB) == 2) {
            aimX = load<float>(team + kTeamLineX) * kLineScale;
            store<uint8_t>(event + kEventCount, 1);
        } else {
            aimX = roll * load<float>(team + kTeamAimStep) + load<float>(team + kTeamAimBase);
            roll_count(event);
        }
    } else {
        aimX = 4.0f * load<float>(team + kTeamAimStep) + load<float>(team + kTeamAimBase);
        roll_count(event);
    }

    // The facing by the corner (the sign tests repeat in the original; the values cannot change between them).
    const auto spot_x = [&] { return load<float>(event + kEventSpotX); };
    const auto spot_z = [&] { return load<float>(event + kEventSpotZ); };
    if (!(0.0f > spot_x())) {
        store<uint16_t>(event + kEventFacing, !(0.0f > spot_z()) ? kFacingAheadLeft : kFacingAheadRight);
    } else {
        store<uint16_t>(event + kEventFacing, !(0.0f > spot_z()) ? kFacingBehindLeft : kFacingBehindRight);
    }

    // The direction from the spot to (aim x, 0).
    const uint32_t routine = load<uint32_t>(context.address + kCtxDirection);
    const float dz = 0.0f - spot_z();
    const float dx = aimX - spot_x();
    store<int16_t>(event + kEventDirection, static_cast<int16_t>(call_game<uint32_t>(routine, dx, dz)));

    // The slot order: entry i of the chosen table row names a slot byte; that byte's word gets i.
    const int8_t side = spot_z() > 0.0f ? load<int8_t>(team + kTeamSideA) : load<int8_t>(team + kTeamSideB);
    const uint32_t table = side == 0 ? kSlotTableA : kSlotTableB;
    const uint32_t row = table + kSlotRowSize * static_cast<uint32_t>(load<int8_t>(slots + kSlotsRow));
    for (int32_t i = 0; i < kSlotCount; ++i) {
        const uint32_t entry = load<uint8_t>(row + i);
        const int32_t slot = load<int8_t>(slots + kSlotsBytes + entry);
        store<uint32_t>(event + kEventSlotOrder + 4 * slot, static_cast<uint32_t>(i));
    }

    call_game<void>(kSetFixedPair, event);
    call_game<void>(kAssignRows, event);
    for (uint32_t teamIndex = 0; teamIndex < 2; ++teamIndex) {
        for (uint32_t offset = 0; offset < kTeamPlayerBytes; offset += 4) {
            const uint32_t sideTeam = load<uint32_t>(context.address + kCtxTeams + 4 * teamIndex);
            const uint32_t index = load<uint32_t>(sideTeam + kTeamPlayers + offset);
            const uint32_t player = load<uint32_t>(context.address + kCtxPlayers + 4 * index);
            call_game<void>(kSetPiecePoints, event, player);
        }
    }
    call_game<void>(kSyncPositions, event);
    call_game<void>(kScanPair, event);
    call_game<void>(kScanTeam, event);
    call_game<void>(kUpdateFloatPairs, event);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0F00C8, set_piece_setup_corner, game::player::set_piece_setup_corner)
