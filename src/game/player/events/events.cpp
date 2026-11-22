// Event queue helpers and action target bookkeeping of the player code.
#include "abi.h"
#include "guest.h"
#include "player/player.h"
#include "player/context.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kClampListB = 0x0C10296A;     // player_event_queue_clamp(count)
constexpr uint32_t kEnqueueEvent9 = 0x0C105C8E;  // player_enqueue_event9(player)
constexpr uint32_t kQueue2Push = 0x0C104CD0;     // player_event_queue2_push(player, code)
constexpr uint32_t kNone = 0xFFFFFFFE;

uint32_t next_entry_b() { return kEventListB + kEventListEntries + kEventEntrySize * load<uint8_t>(kEventListB); }

}  // namespace

// Queues the "contact" event for a player when the match is not in the state the team already handles: it is
// skipped while the controller of the player's team (flag +157) is active, and on the first team (the state's +80
// equals the team's +4); otherwise event 9 (match flag +14680 is 1) or event 5 is queued.
void player_queue_event9_if_needed(uint32_t team_slot, ContextPointer context) {
    constexpr uint32_t kTeamPlayerIndex = 776, kTeamState = 4, kStateOwner = 80;
    constexpr uint32_t kCtxControllers = 84, kControllerActive = 157;
    constexpr uint32_t kWorldMode = 14680;
    constexpr uint32_t kPlayerNumber = 12;
    constexpr uint32_t kEventFive = 5;
    const MatchContext ctx(context);
    const uint32_t slot = team_slot & 0xFF;
    const uint32_t team = ctx.team(static_cast<int32_t>(slot));
    const uint32_t player = ctx.player(static_cast<int32_t>(load<uint32_t>(team + kTeamPlayerIndex)));
    if (load<uint32_t>(ctx.state() + kStateOwner) == load<uint32_t>(team + kTeamState)) {
        const uint32_t controller = load<uint32_t>(context.address + kCtxControllers + 4 * slot);
        if (load<int8_t>(controller + kControllerActive) != 0) return;
    }
    const uint32_t number = static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(player + kPlayerNumber)));
    if (load<int8_t>(ctx.world() + kWorldMode) == 1) {
        tail_call_game<void>(kEnqueueEvent9, number);
    } else {
        tail_call_game<void>(kQueue2Push, number, kEventFive);
    }
}

// Pushes (code, player) with two floats on list B (the +12 and +16 entry floats) and marks the player's AI record.
void player_event_queue_push_rev(uint32_t player, uint32_t code, float valueA, float valueB, ContextPointer context) {
    constexpr uint32_t kFrameBytes = 24;  // r13, pr and 16 bytes of locals
    constexpr uint32_t kEntryCode = 0, kEntryPlayer = 4, kEntryWord = 8, kEntryValueA = 12, kEntryValueB = 16;
    constexpr uint32_t kAiEventCode = 120;
    const MatchContext ctx(context);
    const GuestFrame frame(kFrameBytes);
    store<uint32_t>(frame[4], player);
    store<uint8_t>(frame[0], static_cast<uint8_t>(code));
    store<float>(frame[8], valueA);
    store<float>(frame[12], valueB);
    call_game<void>(kClampListB, static_cast<uint32_t>(load<uint8_t>(kEventListB)));
    store<uint32_t>(next_entry_b() + kEntryPlayer, load<uint32_t>(frame[4]));
    store<uint8_t>(next_entry_b() + kEntryCode, load<uint8_t>(frame[0]));
    store<uint32_t>(next_entry_b() + kEntryWord, kNone);
    store<float>(next_entry_b() + kEntryValueA, load<float>(frame[8]));
    store<float>(next_entry_b() + kEntryValueB, load<float>(frame[12]));
    store<uint8_t>(kEventListB, static_cast<uint8_t>(load<int8_t>(kEventListB) + 1));
    const uint32_t ai =
        load<uint32_t>(ctx.player(static_cast<int32_t>(load<uint32_t>(frame[4]))) + Player::kTeamPointer);
    store<uint8_t>(ai + kAiEventCode, load<uint8_t>(frame[0]));
}

// The pointer into the shared animation table of a record for the action code of a player: base key plus 60 bytes
// per step of an action list (18 -> +0, 19 -> +60, 17 -> +120, 16 -> +180, ...). The second argument is unused.
uint32_t player_select_target_obj(uint32_t player, uint32_t /*unused*/, uint32_t record, ContextPointer context) {
    constexpr uint32_t kRecordKind = 17, kKindOwn = 24, kRecordAnims = 4;
    constexpr uint32_t kActionCode = 199;
    struct Action {
        uint8_t code;
        uint16_t offset;
    };
    static constexpr Action kActions[] = {{18, 0},     {19, 60},    {17, 120},   {16, 180},  {14, 240}, {15, 300},
                                          {13, 360},   {12, 420},   {11, 480},   {48, 540},  {81, 600}, {93, 660},
                                          {94, 720},   {95, 780},   {89, 840},   {97, 900},  {98, 960}, {99, 1020},
                                          {100, 1080}, {102, 1140}, {103, 1200}, {104, 1260}};
    const MatchContext ctx(context);
    uint32_t owner;
    if (load<uint8_t>(record + kRecordKind) == kKindOwn) {
        owner = load<uint32_t>(record + kRecordAnims);
    } else {
        owner = load<uint32_t>(load<uint32_t>(ctx.object_array()) + kRecordAnims);
    }
    const uint32_t base = load<uint32_t>(owner + 20);
    const uint32_t action = load<uint8_t>(player + kActionCode);
    for (const Action& entry : kActions) {
        if (action == entry.code) return base + entry.offset;
    }
    return base;
}

// Stores an action target (up to three slot values a, b, c; c == -2 means two) in the record (+664..), resolves the
// slots' players and writes the action numbers back into the record's tables, then tells each player's AI to act.
void player_set_action_target(uint32_t record, uint32_t a, uint32_t b, uint32_t c, ContextPointer context) {
    constexpr uint32_t kFrameBytes = 44;  // six saved registers, pr and 16 bytes of locals
    constexpr uint32_t kTargets = 664, kPlayers = 676, kCountOffset = 660, kOwners = 4;
    constexpr uint32_t kTableBase = 347, kNumbers = 340, kSlotByte = 284;
    constexpr uint32_t kTargetTables = 0x0C13B1E0;
    constexpr uint32_t kUpdateAction = 0x0C0CA826;  // player_update_action(ai, flags)
    constexpr uint32_t kAiSlot = 17, kPlayerNumber = 12, kPlayerKit = 13;
    constexpr int32_t kActionFlags = -128;
    const MatchContext ctx(context);
    const int32_t count = c == kNone ? 2 : 3;
    const GuestFrame frame(kFrameBytes);
    const uint32_t temp = frame[4];
    if (count == 2) {
        store<uint32_t>(record + kTargets, a);
        store<uint32_t>(record + kTargets + 4, b);
        store<uint32_t>(record + kTargets + 8, kNone);
        store<uint32_t>(temp, b);
        store<uint32_t>(temp + 4, a);
        store<uint32_t>(temp + 8, kNone);
    } else {
        store<uint32_t>(record + kTargets, a);
        store<uint32_t>(record + kTargets + 4, b);
        store<uint32_t>(record + kTargets + 8, c);
        store<uint32_t>(temp, b);
        store<uint32_t>(temp + 4, c);
        store<uint32_t>(temp + 8, a);
    }
    if (count > 0) {
        int32_t index = 0;
        do {
            const uint32_t slot = load<uint32_t>(record + kTargets + 4 * index);
            const int32_t owner = load<int8_t>(record + kTableBase + slot);
            store<uint32_t>(record + kPlayers + 4 * index, load<uint32_t>(record + kOwners + 4 * owner));
            ++index;
        } while (index < count);
    }
    store<uint32_t>(frame[0],
                    load<uint32_t>(kTargetTables + 4 * static_cast<uint32_t>(load<int8_t>(record + kSlotByte))));
    if (count > 0) {
        int32_t index = 0;
        do {
            const uint32_t player = ctx.player(static_cast<int32_t>(load<uint32_t>(record + kPlayers + 4 * index)));
            const uint32_t ai = load<uint32_t>(player + Player::kTeamPointer);
            const uint32_t target = load<uint32_t>(temp + 4 * index);
            store<uint8_t>(ai + kAiSlot, static_cast<uint8_t>(target));
            const int32_t number = load<int8_t>(target + load<uint32_t>(frame[0]));
            store<uint8_t>(record + kNumbers + static_cast<uint32_t>(number),
                           static_cast<uint8_t>(load<int8_t>(player + kPlayerNumber)));
            store<uint8_t>(record + kTableBase + target, static_cast<uint8_t>(load<int8_t>(player + kPlayerKit)));
            call_game<void>(kUpdateAction, ai, static_cast<uint32_t>(kActionFlags));
            ++index;
        } while (index < count);
    }
    store<uint32_t>(record + kCountOffset, static_cast<uint32_t>(count));
}

// Applies the stored action target slots of a record (the same walk as the second half of player_set_action_target):
// each slot's player gets its AI slot byte, the record's number/kit tables are filled in and the AI is told to act;
// the record's slot count (+660) is then cleared.
void player_apply_action_slots(uint32_t record, ContextPointer context) {
    constexpr uint32_t kFrameBytes = 28;  // six saved registers and pr
    constexpr uint32_t kTargets = 664, kPlayers = 676, kCountOffset = 660, kLastTarget = 672;
    constexpr uint32_t kTableBase = 347, kNumbers = 340, kSlotByte = 284;
    constexpr uint32_t kTargetTables = 0x0C13B1E0;
    constexpr uint32_t kUpdateAction = 0x0C0CA826;  // player_update_action(ai, flags)
    constexpr uint32_t kAiSlot = 17, kPlayerNumber = 12, kPlayerKit = 13;
    constexpr int32_t kActionFlags = -128;
    const MatchContext ctx(context);
    const GuestFrame frame(kFrameBytes);
    const int32_t count = load<uint32_t>(record + kLastTarget) == kNone ? 2 : 3;
    const uint32_t table = load<uint32_t>(kTargetTables + 4 * static_cast<uint32_t>(load<int8_t>(record + kSlotByte)));
    if (count > 0) {
        int32_t index = 0;
        do {
            const uint32_t player = ctx.player(static_cast<int32_t>(load<uint32_t>(record + kPlayers + 4 * index)));
            const uint32_t target = load<uint32_t>(record + kTargets + 4 * index);
            const uint32_t ai = load<uint32_t>(player + Player::kTeamPointer);
            store<uint8_t>(ai + kAiSlot, static_cast<uint8_t>(target));
            const int32_t number = load<int8_t>(table + target);
            store<uint8_t>(record + kNumbers + static_cast<uint32_t>(number),
                           static_cast<uint8_t>(load<int8_t>(player + kPlayerNumber)));
            store<uint8_t>(record + kTableBase + target, static_cast<uint8_t>(load<int8_t>(player + kPlayerKit)));
            call_game<void>(kUpdateAction, ai, static_cast<uint32_t>(kActionFlags));
            ++index;
        } while (index < count);
    }
    store<uint32_t>(record + kCountOffset, 0);
}

// Starts the pass-score search for a record's team when it is idle: not flagged at +292, with +120 set, whose entry in
// the options record (36 bytes per team, kind byte +8 not 37, word +20 clear) allows it. Stores the score at +285.
void player_card_check(uint32_t record, ContextPointer context) {
    constexpr uint32_t kFrameBytes = 8;  // r13 and pr
    constexpr uint32_t kBusy = 292, kActive = 120, kScore = 285, kEntryKind = 8, kEntryFlag = 20;
    constexpr uint32_t kEntries = 36, kEntrySize = 36;
    constexpr uint32_t kPassScore = 0x0C0ACE88;  // ball_compute_pass_score(team) -> score
    const GuestFrame frame(kFrameBytes);
    if (load<uint32_t>(record + kBusy) == 1) return;
    if (load<uint32_t>(record + kActive) != 1) return;
    const uint32_t entry =
        context_word(context, kCtxOptions) + kEntries + kEntrySize * static_cast<uint32_t>(load<int8_t>(record));
    if (load<int8_t>(entry + kEntryKind) == 37) return;
    const uint32_t entryAgain =
        context_word(context, kCtxOptions) + kEntries + kEntrySize * static_cast<uint32_t>(load<int8_t>(record));
    if (load<uint32_t>(entryAgain + kEntryFlag) != 0) return;
    const uint32_t score = call_game<uint32_t>(kPassScore, static_cast<uint32_t>(load<int8_t>(record)));
    store<uint8_t>(record + kScore, static_cast<uint8_t>(score));
}

// Handles a team event of kind `mode` for a record: mode 2 (or an options entry whose +20 word is 1) first runs the
// full reset (sub_0c0fda5c) and clears the latch byte +285; otherwise the 32 bytes at +296 are cleared and the latch is
// set to `mode`, or to the other side when the entry allows it and a random roll is at least 0.75. The latch is then
// copied to +286..+288, and +292 and +289 are cleared.
void player_handle_team_event_latch(uint32_t record, uint32_t mode, ContextPointer context) {
    constexpr uint32_t kFrameBytes = 16;  // r13, r12, r11 and pr
    constexpr uint32_t kFullReset = 0x0C0FDA5C;
    constexpr uint32_t kLatch = 285, kClearStart = 296, kClearBytes = 32;
    constexpr uint32_t kEntries = 36, kEntrySize = 36, kEntryFlag = 20, kEntryRandom = 24;
    const float kRandomLimit = float_from_bits(0x3F400000);  // 0.75
    const GuestFrame frame(kFrameBytes);
    const uint32_t options = context_word(context, kCtxOptions);
    const uint32_t entry = options + kEntries + kEntrySize * static_cast<uint32_t>(load<int8_t>(record));
    bool reset = mode == 2;
    if (!reset) reset = load<uint32_t>(entry + kEntryFlag) == 1;
    if (reset) {
        call_game<void>(kFullReset, record);
        store<uint8_t>(record + kLatch, 0);
    } else {
        for (uint32_t offset = 0; offset < kClearBytes; ++offset) store<uint8_t>(record + kClearStart + offset, 0);
        const uint32_t entryAgain =
            context_word(context, kCtxOptions) + kEntries + kEntrySize * static_cast<uint32_t>(load<int8_t>(record));
        bool keep = load<int8_t>(entryAgain + kEntryRandom) != 0;
        if (!keep) {
            const float roll = call_game<float>(refs::kRandomAbs);
            keep = kRandomLimit > roll;
        }
        if (keep) {
            store<uint8_t>(record + kLatch, static_cast<uint8_t>(mode));
        } else {
            store<uint8_t>(record + kLatch, static_cast<uint8_t>((mode + 1) & 1));
        }
    }
    store<uint8_t>(record + kLatch + 3, load<uint8_t>(record + kLatch));
    store<uint8_t>(record + kLatch + 2, load<uint8_t>(record + kLatch));
    store<uint8_t>(record + kLatch + 1, load<uint8_t>(record + kLatch));
    store<uint32_t>(record + kLatch + 7, 0);
    store<uint8_t>(record + kLatch + 4, 0);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C1059D4, player_queue_event9_if_needed, game::player::player_queue_event9_if_needed)
VS2_GAME_FUNCTION(0x0C102AB6, player_event_queue_push_rev, game::player::player_event_queue_push_rev)
VS2_GAME_FUNCTION(0x0C0EE470, player_select_target_obj, game::player::player_select_target_obj)
VS2_GAME_FUNCTION(0x0C10224E, player_set_action_target, game::player::player_set_action_target)
VS2_GAME_FUNCTION(0x0C10235A, player_apply_action_slots, game::player::player_apply_action_slots)
VS2_GAME_FUNCTION(0x0C0FDC32, player_card_check, game::player::player_card_check)
VS2_GAME_FUNCTION(0x0C0FD994, player_handle_team_event_latch, game::player::player_handle_team_event_latch)
