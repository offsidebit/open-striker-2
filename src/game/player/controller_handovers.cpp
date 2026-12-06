// The routines a match event hands a side's controller record to (see player/events/setup.cpp and event_begin.cpp):
// each one restarts the record's state (player_init_state_record or player_clear_state_record) and, when the event
// belongs to the record's side, picks the record's next action slot.
//
// The controller record points to its player at +0 (and to a second record at +4); the player's byte +14 is its
// side and +15 its team index. The context's word +24 is the event record (byte +9: the side the event belongs to,
// floats +28/+32: the event's point) and +12 the options record (36-byte side entries from +36).
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kClearStateRecord = 0x0C09C840;  // player_clear_state_record(record)
constexpr uint32_t kInitStateRecord = 0x0C09CB68;   // player_init_state_record(record); reads the context
constexpr uint32_t kSetActionSlot = 0x0C09CB96;     // player_set_action_slot(record, slot); reads the context
constexpr uint32_t kThresholdTier = 0x0C0A236E;     // ai_threshold_tier(record, distance) -> tier; reads the context
constexpr uint32_t kDrawSideCard = 0x0C0EA8CC;      // hud_draw_side_card_pieces(side)
constexpr uint32_t kTeamStatInc2 = 0x0C0E883E;      // team_stat_inc_02(team); reads the context

// Per-side tables.
constexpr uint32_t kSideWords = 0x0C2CB0D0;  // word per side
constexpr uint32_t kSideTimers = 0x0C25B74C;  // s16 per side
constexpr uint32_t kSideModes = 0x0C25B750;   // word per side

// Fields of the controller record.
constexpr uint32_t kRecordPlayer = 0;     // word: the player record
constexpr uint32_t kRecordSecond = 4;     // word: a second record (its s16 +244 is a heading)
constexpr uint32_t kRecordFlag = 9;       // byte
constexpr uint32_t kRecordTier = 12;      // byte
constexpr uint32_t kRecordPhase = 14;     // byte
constexpr uint32_t kRecordCardShown = 28; // word: 1 once the side card was drawn
constexpr uint32_t kRecordStatDone = 60;  // s8: set once the team stat was counted
constexpr uint32_t kRecordLatch = 88;     // byte
constexpr uint32_t kRecordMode = 154;     // byte

constexpr uint32_t kSecondHeading = 244;  // s16

// Fields of the player record.
constexpr uint32_t kPlayerSide = 14, kPlayerTeam = 15;  // s8
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;    // floats

// The match context (r14).
constexpr uint32_t kCtxOptions = 12;
constexpr uint32_t kCtxEvent = 24;
constexpr uint32_t kCtxClock = 52;
constexpr uint32_t kCtxTeams = 76;

constexpr uint32_t kOptionsSides = 36, kOptionsSideStride = 36;
constexpr uint32_t kOptionsSideBusy = 14, kOptionsSideCard = 24;  // s8
constexpr uint32_t kEventSide = 9;                                // u8
constexpr uint32_t kEventX = 28, kEventZ = 32;                    // floats
constexpr uint32_t kClockPhase = 16;                              // s16
constexpr uint32_t kTeamCardSide = 48;                            // s8

constexpr int16_t kClockPhaseStat = 8;
constexpr int16_t kSideTimerStart = 20;
constexpr uint8_t kTierOutOfReach = 3;
constexpr uint16_t kHeadingWindow = 6371;  // about 35 degrees of the 65536-step turn
constexpr int32_t kSlotCard = 12, kSlotStat = 9;
constexpr uint8_t kModeCard = 13;

int8_t options_side_byte(ContextPointer context, int32_t side, uint32_t field) {
    const uint32_t sides = load<uint32_t>(context.address + kCtxOptions) + kOptionsSides;
    return load<int8_t>(sides + static_cast<uint32_t>(side) * kOptionsSideStride + field);
}

// The event belongs to the player's side (an unsigned event byte against the signed side byte).
bool event_is_ours(ContextPointer context, uint32_t player) {
    const uint32_t eventSide = load<uint8_t>(load<uint32_t>(context.address + kCtxEvent) + kEventSide);
    return static_cast<int32_t>(eventSide) == load<int8_t>(player + kPlayerSide);
}

}  // namespace

// 0C09C996 (mode 1's hand-over): clears the record's state; when neither the player's side nor its team index has its
// options entry busy, the per-side word, timer and mode of the player's side are cleared.
void controller_clear_step(uint32_t record, ContextPointer context) {
    const GuestFrame frame(12);  // r13, the return address and a local word
    const uint32_t player = load<uint32_t>(record + kRecordPlayer);
    call_game<void>(kClearStateRecord, record);
    if (options_side_byte(context, load<int8_t>(player + kPlayerSide), kOptionsSideBusy) != 0) return;
    if (options_side_byte(context, load<int8_t>(player + kPlayerTeam), kOptionsSideBusy) != 0) return;
    store<uint32_t>(kSideWords + 4 * static_cast<uint32_t>(int32_t{load<int8_t>(player + kPlayerSide)}), 0);
    store<uint16_t>(kSideTimers + 2 * static_cast<uint32_t>(int32_t{load<int8_t>(player + kPlayerSide)}), 0);
    store<uint32_t>(kSideModes + 4 * static_cast<uint32_t>(int32_t{load<int8_t>(player + kPlayerSide)}), 0);
}

// 0C09C9F6 (mode 3's hand-over): restarts the record's state and clears its phase.
void controller_init_step(uint32_t record) {
    {
        const GuestFrame frame(8);  // the return address and a local word
        call_game<void>(kInitStateRecord, record);
    }
    store<uint8_t>(record + kRecordPhase, 0);
}

// 0C09CA1C (mode 7's hand-over): restarts the record's state. When the event is the player's side's, the record gets
// mode 13 and the threshold tier of the event's distance; within reach (tier other than 3) and with the player
// facing - by the second record's heading - within 6371 steps of the direction to the event's point, the side card is
// drawn (when the side's options entry asks for it) and the record moves to slot 12 with flag 1 and the latch clear.
void controller_card_step(uint32_t record, ContextPointer context) {
    const GuestFrame frame(20);  // r12, r13, the return address and two local words
    const uint32_t second = load<uint32_t>(record + kRecordSecond);
    const uint32_t player = load<uint32_t>(record + kRecordPlayer);
    call_game<void>(kInitStateRecord, record);
    if (!event_is_ours(context, player)) return;

    store<uint8_t>(record + kRecordMode, kModeCard);
    const float eventX = load<float>(load<uint32_t>(context.address + kCtxEvent) + kEventX);
    store<uint8_t>(record + kRecordTier, static_cast<uint8_t>(call_game<uint32_t>(kThresholdTier, record, eventX)));
    if (load<uint8_t>(record + kRecordTier) == kTierOutOfReach) return;

    const uint32_t event = load<uint32_t>(context.address + kCtxEvent);
    const float dz = load<float>(event + kEventZ) - load<float>(player + kPlayerZ);
    const float dx = load<float>(event + kEventX) - load<float>(player + kPlayerX);
    const int16_t direction = static_cast<int16_t>(context_angle(context, dx, dz));
    const int16_t gap = static_cast<int16_t>(direction - load<int16_t>(second + kSecondHeading));
    const uint16_t size = static_cast<uint16_t>(gap >= 0 ? gap : -int32_t{gap});
    if (size >= kHeadingWindow) return;

    if (options_side_byte(context, load<int8_t>(player + kPlayerSide), kOptionsSideCard) != 0) {
        const int32_t side = load<int8_t>(player + kPlayerSide);
        const uint32_t team = load<uint32_t>(context.address + kCtxTeams + 4 * static_cast<uint32_t>(side));
        call_game<void>(kDrawSideCard, int32_t{load<int8_t>(team + kTeamCardSide)});
        store<uint32_t>(record + kRecordCardShown, 1);
    }
    call_game<void>(kSetActionSlot, record, kSlotCard);
    store<uint8_t>(record + kRecordFlag, 1);
    store<uint8_t>(record + kRecordLatch, 0);
}

// 0C09CAE4 (ai_event_begin's hand-over): restarts the record's state. When the event is the player's side's, the
// record moves to slot 9 with flag 1; the first time (+60 clear), with the side's timer at 0 and the clock in phase 8,
// team stat 2 of the player's team is counted and the side's timer starts at 20. Otherwise the phase and the flag are
// cleared.
void controller_stat_step(uint32_t record, ContextPointer context) {
    const GuestFrame frame(12);  // r12, r13 and the return address
    const uint32_t player = load<uint32_t>(record + kRecordPlayer);
    call_game<void>(kInitStateRecord, record);
    if (!event_is_ours(context, player)) {
        store<uint8_t>(record + kRecordPhase, 0);
        store<uint8_t>(record + kRecordFlag, 0);
        return;
    }
    if (load<int8_t>(record + kRecordStatDone) == 0 &&
        load<int16_t>(kSideTimers + 2 * static_cast<uint32_t>(int32_t{load<int8_t>(player + kPlayerSide)})) == 0 &&
        load<int16_t>(load<uint32_t>(context.address + kCtxClock) + kClockPhase) == kClockPhaseStat) {
        call_game<void>(kTeamStatInc2, int32_t{load<int8_t>(player + kPlayerTeam)});
        store<uint8_t>(record + kRecordStatDone, 1);
        store<int16_t>(kSideTimers + 2 * static_cast<uint32_t>(int32_t{load<int8_t>(player + kPlayerSide)}),
                       kSideTimerStart);
    }
    call_game<void>(kSetActionSlot, record, kSlotStat);
    store<uint8_t>(record + kRecordFlag, 1);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C09C996, player_state_record_clear_step, game::player::controller_clear_step)
VS2_GAME_FUNCTION(0x0C09C9F6, player_state_record_init_entry, game::player::controller_init_step)
VS2_GAME_FUNCTION(0x0C09CA1C, player_state_card_update, game::player::controller_card_step)
VS2_GAME_FUNCTION(0x0C09CAE4, player_state_record_init_team_stat, game::player::controller_stat_step)
