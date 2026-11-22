// Per-player handlers of the match events: when the match enters an event (the mode word +0x10 of the clock record,
// context +0x34), the event loop (0C0C816E) calls one of these for the AI record of every player. Each one turns the
// player (its heading word +0x2C) towards the event's point, or - for the one or two players of the event's team named
// in the team record (+0x318, +0x31C) - places it at the event and gives it a role byte, then lets the AI state block
// notice the event and resets the AI's per-event state. The handlers differ in how the named players are placed:
//
//   mode 1 (0C0E56CE): the first named player faces (team +0x48, 0); nobody is moved.
//   mode 3 (0C0E57B8): the second named player stands 9 units from the point along the event angle.
//   mode 4 (0C0E5BD8): the second one stands 15 units away along the event angle turned by +-910.
//   mode 5 (0C0E58F8): the second one stands 8 units away along player_clamp_angle_idx's angle.
//   mode 7 (0C0E5A40): only the first one is placed; players of the other team flagged in the event's table at +0x118
//                      take the event's second angle (+0x44).
//
// The AI record (the argument) points to its player at +0x00. The event record is the context's word +0x18.
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"
#include "player/ai/records.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

// Fields of the AI record.
constexpr uint32_t kAiPlayer = 0x00;       // word: the player record
constexpr uint32_t kAiNumber = 0x04;       // word: the player's number, compared with the team's named players
constexpr uint32_t kAiEventIndex = 0x08;   // word: index into the event's per-player table (+0x118)
constexpr uint32_t kAiSide = 0x0C;         // s8: the player's team, index into the context's team and controller arrays
constexpr uint32_t kAiHandsOver = 0x11;    // s8: zero when the side's controller is to be told about the event
constexpr uint32_t kAiRole = 0x17;         // u8: role in the event, 2 or 1 (see role_for_team)
constexpr uint32_t kAiStateBlock = 0x274;  // inline state block handed to the notify routines

// Fields of the player record.
constexpr uint32_t kPlayerHeading = 0x2C;  // word: a 16-bit heading
constexpr uint32_t kPlayerX = 0x470, kPlayerZ = 0x478;

// Fields of a team record.
constexpr uint32_t kTeamGoalX = 0x48;      // float: x of the point the first named player faces in mode 1
constexpr uint32_t kTeamRoleMode = 0x78;   // word: 1 gives the first named player role 2, anything else role 1
constexpr uint32_t kTeamFirstNamed = 0x318, kTeamSecondNamed = 0x31C;  // words: player numbers

// The match context and the event record.
constexpr uint32_t kCtxEvent = 0x18;       // pointer: the event record
constexpr uint32_t kEventSide = 0x08;      // u8: the team the event belongs to
constexpr uint32_t kEventX = 0x1C, kEventZ = 0x20;  // floats: the event's point
constexpr uint32_t kEventAngle = 0x3C;     // s16
constexpr uint32_t kEventSecondAngle = 0x44;  // s16
constexpr uint32_t kEventPlayerFlags = 0x118;  // words indexed by kAiEventIndex; 1 = take the second angle

// Game routines.
constexpr uint32_t kEventGate = 0x0C0E5D48;         // ai_event_reset_state(ai)
constexpr uint32_t kEventCleanup = 0x0C0E5ED8;      // player_event_cleanup(ai)
constexpr uint32_t kPolarOffset = 0x0C0E4EF8;       // math_polar_offset16(angle, &x, &z, base x, base z, radius)
constexpr uint32_t kClampAngle = 0x0C0F23BA;        // player_clamp_angle_idx(event) -> angle
constexpr uint32_t kTargetModePlaced = 4;           // player_set_target_pos mode of a placed player

// Distances of the placed player from the event's point, and the turn of mode 4.
constexpr float kMode3Radius = 9.0f;
constexpr float kMode4Radius = 15.0f;
constexpr float kMode5Radius = 8.0f;
constexpr uint32_t kMode4Turn = 910;
constexpr uint32_t kMode4TurnBack = 0xFC72;  // -910 as the 16-bit word the game adds

uint32_t event_record(ContextPointer context) { return load<uint32_t>(context.address + kCtxEvent); }

uint32_t team_of(uint32_t ai, ContextPointer context) {
    return MatchContext(context).team(load<int8_t>(ai + kAiSide));
}

// Whether the event belongs to the AI's team. The event's side is read unsigned and the AI's signed, so a negative
// side never matches.
bool owns_event(uint32_t ai, ContextPointer context) {
    return static_cast<int32_t>(load<uint8_t>(event_record(context) + kEventSide)) ==
           static_cast<int32_t>(load<int8_t>(ai + kAiSide));
}

void set_role(uint32_t ai, uint32_t team) {
    store<uint8_t>(ai + kAiRole, load<uint32_t>(team + kTeamRoleMode) == 1 ? 2 : 1);
}

// The heading from the player to the event's point, as the context's angle routine (word +0x00) gives it. The
// original parks the event record in its frame slot before the call.
uint16_t heading_to_event(uint32_t player, ContextPointer context, const GuestFrame& frame) {
    const uint32_t event = event_record(context);
    const uint32_t angle_routine = load<uint32_t>(context.address);
    store<uint32_t>(frame[0], event);
    const float dz = load<float>(event + kEventZ) - load<float>(player + kPlayerZ);
    const float dx = load<float>(event + kEventX) - load<float>(player + kPlayerX);
    return static_cast<uint16_t>(call_game<int32_t>(angle_routine, dx, dz));
}

void face_event(uint32_t player, ContextPointer context, const GuestFrame& frame) {
    store<uint32_t>(player + kPlayerHeading, heading_to_event(player, context, frame));
}

// Puts the player `radius` from the event's point along `angle`, turns it back towards the point and makes that its
// target.
void place_at_event(uint32_t ai, uint32_t player, ContextPointer context, const GuestFrame& frame, uint32_t angle,
                    float radius) {
    const uint32_t event = event_record(context);
    call_game<void>(kPolarOffset, angle, player + kPlayerX, player + kPlayerZ, load<float>(event + kEventX),
                    load<float>(event + kEventZ), radius);
    const uint16_t heading = heading_to_event(player, context, frame);
    store<uint32_t>(player + kPlayerHeading, heading);
    call_game<void>(layout::kSetTargetPos, ai, kTargetModePlaced, static_cast<uint32_t>(heading),
                    load<float>(player + kPlayerX), load<float>(player + kPlayerZ));
}

// The event angle as the first named player's heading.
void take_event_angle(uint32_t player, ContextPointer context, uint32_t field) {
    store<uint32_t>(player + kPlayerHeading,
                    static_cast<uint16_t>(load<int16_t>(event_record(context) + field)));
}

// Whether the AI's player is one of the two its team names for the event. The first test of each handler.
bool is_named(uint32_t ai, uint32_t team) {
    const uint32_t number = load<uint32_t>(ai + kAiNumber);
    return load<uint32_t>(team + kTeamFirstNamed) == number || load<uint32_t>(team + kTeamSecondNamed) == number;
}

bool is_first_named(uint32_t ai, uint32_t team) {
    return load<uint32_t>(team + kTeamFirstNamed) == load<uint32_t>(ai + kAiNumber);
}

// The common end of the handlers (minus mode 1, which notifies in its own order): the gate, the state block's notify
// routine for this mode, the cleanup.
void finish(uint32_t ai, uint32_t player, uint32_t notify) {
    call_game<void>(kEventGate, ai);
    call_game<void>(notify, ai + kAiStateBlock, player);
    call_game<void>(kEventCleanup, ai);
}

// The tail of every handler: unless the AI's +0x11 is set, the side's controller record goes to `routine` (a tail
// jump, after the frame is gone).
void hand_over(uint32_t ai, ContextPointer context, uint32_t routine) {
    if (load<int8_t>(ai + kAiHandsOver) != 0) return;
    const int32_t side = load<int8_t>(ai + kAiSide);
    tail_call_game<void>(routine, load<uint32_t>(context.address + layout::kCtxControllers + 4 * side));
}

}  // namespace

// Mode 1.
void ai_event_mode1_setup(uint32_t ai, ContextPointer context) {
    constexpr uint32_t kNotifyFirst = 0x0C069320;   // ai_event_block_default(block)
    constexpr uint32_t kNotifySecond = 0x0C069334;  // ai_event_block_mode1(block, player)
    constexpr uint32_t kHandOver = 0x0C09C996;
    constexpr uint32_t kFrameBytes = 20;            // r11..r13, pr and a slot
    {
        const GuestFrame frame(kFrameBytes);
        const uint32_t team = team_of(ai, context);
        const uint32_t player = load<uint32_t>(ai + kAiPlayer);
        uint16_t heading;
        if (owns_event(ai, context) && load<uint32_t>(team + kTeamFirstNamed) == load<uint32_t>(ai + kAiNumber)) {
            // Faces (goal x, 0): the original computes both differences with these exact operations.
            const float dz = -load<float>(player + kPlayerZ) + 0.0f;
            const float dx = load<float>(team + kTeamGoalX) * 1.0f - load<float>(player + kPlayerX);
            heading = static_cast<uint16_t>(context_angle(context.address, dx, dz));
        } else {
            heading = heading_to_event(player, context, frame);
        }
        store<uint32_t>(player + kPlayerHeading, heading);
        call_game<void>(kEventGate, ai);
        call_game<void>(kNotifyFirst, ai + kAiStateBlock);
        call_game<void>(kEventCleanup, ai);
        call_game<void>(kNotifySecond, ai + kAiStateBlock, player);
    }
    hand_over(ai, context, kHandOver);
}

// Mode 3.
void ai_event_mode3_setup(uint32_t ai, ContextPointer context) {
    constexpr uint32_t kNotify = 0x0C0693CC;    // ai_event_block_mode3(block, player)
    constexpr uint32_t kHandOver = 0x0C09C9F6;
    constexpr uint32_t kFrameBytes = 20;        // r11..r13, pr and a slot
    {
        const GuestFrame frame(kFrameBytes);
        const uint32_t team = team_of(ai, context);
        const uint32_t player = load<uint32_t>(ai + kAiPlayer);
        if (!owns_event(ai, context) || !is_named(ai, team)) {
            face_event(player, context, frame);
        } else if (is_first_named(ai, team)) {
            set_role(ai, team);
            take_event_angle(player, context, kEventAngle);
        } else {
            const uint32_t angle = static_cast<uint16_t>(load<int16_t>(event_record(context) + kEventAngle));
            place_at_event(ai, player, context, frame, angle, kMode3Radius);
        }
        finish(ai, player, kNotify);
    }
    hand_over(ai, context, kHandOver);
}

// Mode 5.
void ai_event_mode5_setup(uint32_t ai, ContextPointer context) {
    constexpr uint32_t kNotify = 0x0C069418;    // ai_event_block_mode5(block, player)
    constexpr uint32_t kHandOver = 0x0C09CA0C;  // thunk_to_sub_0c09cb68
    constexpr uint32_t kFrameBytes = 16;        // r12, r13, pr and a slot
    {
        const GuestFrame frame(kFrameBytes);
        const uint32_t team = team_of(ai, context);
        const uint32_t player = load<uint32_t>(ai + kAiPlayer);
        if (!owns_event(ai, context) || !is_named(ai, team)) {
            face_event(player, context, frame);
        } else if (is_first_named(ai, team)) {
            set_role(ai, team);
            const uint32_t heading = call_game<uint32_t>(kClampAngle, event_record(context));
            store<uint32_t>(player + kPlayerHeading, heading & 0xFFFF);
        } else {
            uint32_t angle;
            {
                // The original keeps the two position pointers pushed across this call.
                const PushedWords saved{player + kPlayerZ, player + kPlayerX};
                angle = call_game<uint32_t>(kClampAngle, event_record(context)) & 0xFFFF;
                store<uint32_t>(frame[0], event_record(context));
            }
            place_at_event(ai, player, context, frame, angle, kMode5Radius);
        }
        finish(ai, player, kNotify);
    }
    hand_over(ai, context, kHandOver);
}

// Mode 7.
void ai_event_mode7_setup(uint32_t ai, ContextPointer context) {
    constexpr uint32_t kNotify = 0x0C069480;    // ai_event_block_mode7(block, player)
    constexpr uint32_t kHandOver = 0x0C09CA1C;
    constexpr uint32_t kFrameBytes = 16;        // r12, r13, pr and a slot
    {
        const GuestFrame frame(kFrameBytes);
        const uint32_t team = team_of(ai, context);
        const uint32_t player = load<uint32_t>(ai + kAiPlayer);
        if (owns_event(ai, context) && is_first_named(ai, team)) {
            set_role(ai, team);
            take_event_angle(player, context, kEventAngle);
        } else {
            const uint32_t event = event_record(context);
            const bool own_side = static_cast<int32_t>(load<uint8_t>(event + kEventSide)) ==
                                  static_cast<int32_t>(load<int8_t>(ai + kAiSide));
            const uint32_t flag = event + kEventPlayerFlags + (load<uint32_t>(ai + kAiEventIndex) << 2);
            if (!own_side && load<uint32_t>(flag) == 1) {
                take_event_angle(player, context, kEventSecondAngle);
            } else {
                face_event(player, context, frame);
            }
        }
        finish(ai, player, kNotify);
    }
    hand_over(ai, context, kHandOver);
}

// Mode 4.
void ai_event_mode4_setup(uint32_t ai, ContextPointer context) {
    constexpr uint32_t kNotify = 0x0C069648;    // ai_event_block_mode4(block, player)
    constexpr uint32_t kHandOver = 0x0C09CAE0;  // thunk_to_sub_0c09cb68_0c09cae0
    constexpr uint32_t kFrameBytes = 16;        // r12, r13, pr and a slot
    {
        const GuestFrame frame(kFrameBytes);
        const uint32_t team = team_of(ai, context);
        const uint32_t player = load<uint32_t>(ai + kAiPlayer);
        if (!owns_event(ai, context) || !is_named(ai, team)) {
            face_event(player, context, frame);
        } else if (is_first_named(ai, team)) {
            set_role(ai, team);
            take_event_angle(player, context, kEventAngle);
        } else {
            // Turned one way or the other by the sign of the point's x * z.
            const uint32_t event = event_record(context);
            const float product = load<float>(event + kEventX) * load<float>(event + kEventZ);
            const uint32_t turn = 0.0f > product ? kMode4TurnBack : kMode4Turn;
            const uint32_t angle =
                (static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(event + kEventAngle))) + turn) & 0xFFFF;
            store<uint32_t>(frame[0], event_record(context));
            place_at_event(ai, player, context, frame, angle, kMode4Radius);
        }
        finish(ai, player, kNotify);
    }
    hand_over(ai, context, kHandOver);
}

namespace {

// Fields of the AI record written by the per-event reset (meanings not established beyond what is noted).
constexpr uint32_t kAiRoleCode = 0x08;          // word: 9, 4, 10 and 0 select the player flag bits set below
constexpr uint32_t kAiCleared0x68 = 0x68;       // u8, cleared
constexpr uint32_t kAiCleared0x7a = 0x7A, kAiCleared0x7b = 0x7B;  // u8, cleared
constexpr uint32_t kAiEventDistance = 0x94;     // float, copied to +0x98
constexpr uint32_t kAiEventDistanceCopy = 0x98;
constexpr uint32_t kAiClearedWordA = 0xBC, kAiClearedWordB = 0xC4;  // words, cleared
constexpr uint32_t kAiNoneA = 0xDC, kAiNoneB = 0xE0, kAiNoneC = 0x108;  // words, set to -2 ("none")
constexpr uint32_t kAiLevelValues = 0x258;      // six floats from the level table, then a level byte (+0x270)
constexpr uint32_t kAiLevelByte = 0x270;

// Fields of the player record.
constexpr uint32_t kPlayerTeamSlot = 0x0C;      // s8: compared with the team's named players
constexpr uint32_t kPlayerLevelRow = 0x0D;      // s8: row of the player's level record; non-zero enables the bias
constexpr uint32_t kPlayerSide = 0x0E;          // s8: index into the context's team array
constexpr uint32_t kPlayerLevelSet = 0x10;      // s8: index into kLevelRecordSets
constexpr uint32_t kPlayerFlags = 0x53;         // u8: flag bits set from the AI's role code
constexpr uint32_t kPlayerAi = 0xD00;           // word: the player's AI record
constexpr uint32_t kAiRepositionFlag = 0x0F;    // s8 of that AI record: 1 moves unnamed players to their rest point

// The options record (context +0x0C) holds a 36-byte block per side from +0x24.
constexpr uint32_t kCtxOptions = 0x0C;
constexpr uint32_t kOptionsSideBlocks = 0x24, kOptionsSideBlockSize = 36;
constexpr uint32_t kSideBlockMode = 0x08;       // s8: 37 enables the role flags
constexpr uint32_t kSideBlockLevelFlag = 0x18;  // s8: zero (with kOptionsLevelFlag zero) lowers the levels by one
constexpr uint32_t kOptionsLevelFlag = 0x0D;    // s8
constexpr int8_t kSpecialMode = 37;             // the mode code both the side blocks and team records test

// Per-side words read by the event reset.
constexpr uint32_t kSideRoleTable = 0x0C2C023C;   // word per side: 0 or 1 selects the flag sets below
constexpr uint32_t kSideLevelReapply = 0x0C2C0248;  // word per side: non-zero re-runs ai_apply_level_table
constexpr uint32_t kRoleTenEnable = 0x0C2C0244;    // a single word

// Level data.
constexpr uint32_t kLevelRecordSets = 0x0C1651BC;  // pointer per set to 14-byte records of 2-bit levels
constexpr uint32_t kLevelRecordSize = 14;
constexpr uint32_t kLevelValueRows = 0x0C163A1C;   // 28-byte rows (seven floats) indexed by a level
constexpr uint32_t kLevelValueRowSize = 28;
constexpr uint32_t kTeamMode = 0x02;               // s8 of a team record
constexpr uint32_t kTeamCode = 0x00;               // s8 of a team record: index of its side block

constexpr uint32_t kRestX = 0x0C0E50E2;            // player_slot_mean_extent(player) -> x of the player's rest point
constexpr uint32_t kRestZ = 0x0C0E5108;            // player_count_offset(player) -> its z
constexpr uint32_t kPickLevelRow = 0x0C0FEFCA;     // sub_0c0fefca(team, row, 1) -> row
constexpr uint32_t kApplyLevels = 0x0C0E5516;      // ai_apply_level_table

constexpr uint32_t kCoincidentSquaredBits = 0x33D6BF94;  // 1e-7: squared distances below it count as zero

void or_player_flags(uint32_t player, uint8_t bits) {
    store<uint8_t>(player + kPlayerFlags, load<uint8_t>(player + kPlayerFlags) | bits);
}

int32_t clamp_level(int32_t value, int32_t low, int32_t high) {
    if (value < low) return low;
    return value > high ? high : value;
}

}  // namespace

// The per-event reset of an AI (called by every handler above). When the player's AI has +0x0F set to 1, a player
// that is not one of the event team's named players goes back to its rest point. Then the AI's per-event fields are
// cleared, its distance to the event's point is stored, and - when the side's options block is in mode 37 - the
// player's flag bits are set from the AI's role code (and the level table may be re-applied, as a tail jump).
// The distance pairs the player's x with the point's z and its z with the point's x, exactly as the game does.
void ai_event_reset_state(uint32_t ai, ContextPointer context) {
    constexpr uint32_t kFrameBytes = 12;  // r12, r13 and pr
    const uint32_t player = load<uint32_t>(ai + kAiPlayer);
    if (load<int8_t>(load<uint32_t>(player + kPlayerAi) + kAiRepositionFlag) == 1) {
        const int32_t side = load<int8_t>(player + kPlayerSide);
        const uint32_t team = MatchContext(context).team(side);
        const auto named = [&](uint32_t field) {
            return load<uint32_t>(team + field) ==
                   static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(player + kPlayerTeamSlot)));
        };
        const bool owns = static_cast<int32_t>(load<uint8_t>(event_record(context) + kEventSide)) == side;
        if (!owns || (!named(kTeamFirstNamed) && !named(kTeamSecondNamed))) {
            const GuestFrame frame(kFrameBytes);
            store<float>(player + kPlayerX, call_game<float>(kRestX, player));
            store<float>(player + kPlayerZ, call_game<float>(kRestZ, player));
        }
    }

    store<uint32_t>(ai + kAiClearedWordA, 0);
    store<uint32_t>(ai + kAiClearedWordB, 0);
    store<uint8_t>(ai + kAiCleared0x68, 0);
    const uint32_t event = event_record(context);
    const float across = load<float>(player + kPlayerX) - load<float>(event + kEventZ);
    const float along = load<float>(player + kPlayerZ) - load<float>(event + kEventX);
    const float alongSquared = along * along;
    const float squared = across * across + alongSquared;
    store<float>(ai + kAiEventDistance,
                 float_from_bits(kCoincidentSquaredBits) > squared ? 0.0f : std::sqrt(squared));
    store<float>(ai + kAiEventDistanceCopy, load<float>(ai + kAiEventDistance));
    constexpr uint32_t kNone = static_cast<uint32_t>(-2);
    store<uint32_t>(ai + kAiNoneC, kNone);
    store<uint8_t>(ai + kAiCleared0x7a, 0);
    store<uint8_t>(ai + kAiCleared0x7b, 0);
    store<uint32_t>(ai + kAiNoneA, kNone);
    store<uint32_t>(ai + kAiNoneB, kNone);
    store<uint8_t>(player + kPlayerFlags, 0);

    const int32_t side = load<int8_t>(ai + kAiSide);
    const uint32_t options = load<uint32_t>(context.address + kCtxOptions);
    const uint32_t block = options + kOptionsSideBlocks + kOptionsSideBlockSize * static_cast<uint32_t>(side);
    if (load<int8_t>(block + kSideBlockMode) != kSpecialMode) return;
    const uint32_t role = load<uint32_t>(ai + kAiRoleCode);
    if (role == 9) {
        or_player_flags(player, 0x40);
        return;
    }
    const uint32_t sideWord = 4 * static_cast<uint32_t>(side);
    if (load<uint32_t>(kSideRoleTable + sideWord) == 0) {
        if (role == 4) {
            or_player_flags(player, 0x08);
            if (load<uint32_t>(kSideLevelReapply + sideWord) != 0) tail_call_game<void>(kApplyLevels, ai);
        } else if (role == 10) {
            if (load<uint32_t>(kRoleTenEnable) != 0) or_player_flags(player, 0x04);
        }
        return;
    }
    if (load<uint32_t>(kSideRoleTable + sideWord) != 1) return;
    switch (role) {
        case 0: or_player_flags(player, 0x10); break;
        case 4: or_player_flags(player, 0x20); break;
        case 10: or_player_flags(player, 0x80); break;
        default: break;
    }
}

// Sets the AI's six level values (+0x258..+0x26C) and its level byte (+0x270) from the player's level record: a
// 14-byte record of 2-bit fields picked by the player's set (+0x10) and row (+0x0D, or sub_0c0fefca's row for a team in
// mode 37). Each field indexes a row of the value table; value k is column k of its row. When the player's row is
// non-zero, three of the fields are first lowered by one if the side's options say so and kept within their range.
void ai_apply_level_table(uint32_t ai, ContextPointer context) {
    constexpr uint32_t kFrameBytes = 36;  // r11..r13, pr, macl and four local words
    const SavedMacl savedMacl;            // the original saves and restores MACL around its multiplications
    const GuestFrame frame(kFrameBytes);
    const uint32_t player = load<uint32_t>(ai + kAiPlayer);
    const uint32_t team = MatchContext(context).team(load<int8_t>(ai + kAiSide));
    const uint32_t records =
        load<uint32_t>(kLevelRecordSets + 4 * static_cast<uint32_t>(load<int8_t>(player + kPlayerLevelSet)));
    store<uint32_t>(frame[0], records);  // a local the original keeps in its frame across the call below
    int32_t row = load<int8_t>(player + kPlayerLevelRow);
    if (load<int8_t>(team + kTeamMode) == kSpecialMode) row = call_game<int32_t>(kPickLevelRow, team, row, 1);

    const uint32_t options = load<uint32_t>(context.address + kCtxOptions);
    const int32_t teamCode = load<int8_t>(team + kTeamCode);
    const uint32_t block = options + kOptionsSideBlocks + kOptionsSideBlockSize * static_cast<uint32_t>(teamCode);
    const int32_t bias =
        load<int8_t>(block + kSideBlockLevelFlag) == 0 && load<int8_t>(options + kOptionsLevelFlag) == 0 ? -1 : 0;

    // The 2-bit fields at bit offsets 0, 2, 4, 6, 8, 10 and 12 from the top of the record's first halfword (the
    // game reads the fourth directly as the low bits of byte 1).
    const uint32_t record = records + kLevelRecordSize * static_cast<uint32_t>(row);
    const uint32_t level0 = bitfield_extract_s16(record, 0x0002);
    uint32_t level1 = bitfield_extract_s16(record, 0x0202);
    const uint32_t level2 = bitfield_extract_s16(record, 0x0402);
    const uint32_t level3 = static_cast<uint32_t>(load<int8_t>(record + 1)) & 3;
    uint32_t level4 = bitfield_extract_s16(record, 0x0802);
    const uint32_t level5 = bitfield_extract_s16(record, 0x0A02);
    uint32_t levelByte = bitfield_extract_s16(record, 0x0C02);
    if (load<int8_t>(player + kPlayerLevelRow) != 0) {
        level1 = static_cast<uint32_t>(clamp_level(bias + static_cast<int32_t>(level1), 0, 3));
        level4 = static_cast<uint32_t>(clamp_level(bias + static_cast<int32_t>(level4), 0, 3));
        levelByte = static_cast<uint32_t>(clamp_level(bias + static_cast<int32_t>(levelByte), 1, 2));
    }

    const uint32_t levels[6] = {level0, level1, level2, level3, level4, level5};
    for (uint32_t k = 0; k < 6; ++k) {
        const uint32_t value = kLevelValueRows + kLevelValueRowSize * levels[k] + 4 * k;
        store<float>(ai + kAiLevelValues + 4 * k, load<float>(value));
    }
    store<uint8_t>(ai + kAiLevelByte, static_cast<uint8_t>(levelByte));
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0E5516, ai_apply_level_table, game::player::ai_apply_level_table)
VS2_GAME_FUNCTION(0x0C0E5D48, ai_event_reset_state, game::player::ai_event_reset_state)
VS2_GAME_FUNCTION(0x0C0E56CE, ai_event_mode1_setup, game::player::ai_event_mode1_setup)
VS2_GAME_FUNCTION(0x0C0E57B8, ai_event_mode3_setup, game::player::ai_event_mode3_setup)
VS2_GAME_FUNCTION(0x0C0E58F8, ai_event_mode5_setup, game::player::ai_event_mode5_setup)
VS2_GAME_FUNCTION(0x0C0E5A40, ai_event_mode7_setup, game::player::ai_event_mode7_setup)
VS2_GAME_FUNCTION(0x0C0E5BD8, ai_event_mode4_setup, game::player::ai_event_mode4_setup)
