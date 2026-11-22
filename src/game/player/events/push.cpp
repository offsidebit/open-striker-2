// Appending to the two player event lists (see fields.h): each push caps the count first, fills the next
// 0x14-byte entry and marks the player's AI record with the event code.
#include "abi.h"
#include "guest.h"
#include "player/player.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kClampListB = 0x0C10296A;  // player_event_queue_clamp(count)
constexpr uint32_t kClampListA = 0x0C104CC0;  // player_event_queue2_clamp(count)
constexpr uint32_t kPushListB = 0x0C10297A;   // player_event_queue_push(player, code)
constexpr uint32_t kInsertUnique = 0x0C10256C;  // player_list_insert_unique(team, player)
constexpr uint32_t kCheckMatchOwner = 0x0C0E4BD8;  // player_check_match_owner() -> 1 when it holds

// Entry fields.
constexpr uint32_t kEntryCode = 0x00;    // byte
constexpr uint32_t kEntryPlayer = 0x04;  // word: player number
constexpr uint32_t kEntryWord = 0x08;    // word, -2 when unused
constexpr uint32_t kEntryValueA = 0x0C, kEntryValueB = 0x10;  // floats, start at 0
constexpr uint32_t kNoneWord = 0xFFFFFFFE;

constexpr uint32_t kAiEventCode = 0x78;  // byte in the player's AI record
constexpr uint32_t kFrameSmall = 16;     // r13, pr and 8 bytes of locals
constexpr uint32_t kFrameLarge = 20;     // r13, pr and 12 bytes of locals

// The entry the next push fills. The game recomputes it from the count before every field it writes.
uint32_t next_entry(uint32_t list) { return list + kEventListEntries + kEventEntrySize * load<uint8_t>(list); }

// Counts the pushed entry and stores the code in the player's AI record.
void finish_push(uint32_t list, uint32_t player, uint8_t code, ContextPointer context) {
    store<uint8_t>(list, static_cast<uint8_t>(load<int8_t>(list) + 1));
    const MatchContext ctx(context);
    store<uint8_t>(load<uint32_t>(ctx.player(static_cast<int32_t>(player)) + Player::kTeamPointer) + kAiEventCode,
                   code);
}

}  // namespace

// Pushes (code, player) on list B.
void player_event_queue_push(uint32_t player, uint32_t code, ContextPointer context) {
    const GuestFrame frame(kFrameSmall);
    call_game<void>(kClampListB, static_cast<uint32_t>(load<uint8_t>(kEventListB)));
    store<uint32_t>(next_entry(kEventListB) + kEntryPlayer, player);
    store<uint8_t>(next_entry(kEventListB) + kEntryCode, static_cast<uint8_t>(code));
    store<uint32_t>(next_entry(kEventListB) + kEntryWord, kNoneWord);
    store<float>(next_entry(kEventListB) + kEntryValueA, 0.0f);
    store<float>(next_entry(kEventListB) + kEntryValueB, 0.0f);
    finish_push(kEventListB, player, static_cast<uint8_t>(code), context);
}

// Pushes (code, player, word) on list B.
void player_event_queue_push_ex(uint32_t player, uint32_t code, uint32_t word, ContextPointer context) {
    const GuestFrame frame(kFrameLarge);
    call_game<void>(kClampListB, static_cast<uint32_t>(load<uint8_t>(kEventListB)));
    store<uint32_t>(next_entry(kEventListB) + kEntryPlayer, player);
    store<uint8_t>(next_entry(kEventListB) + kEntryCode, static_cast<uint8_t>(code));
    store<uint32_t>(next_entry(kEventListB) + kEntryWord, word);
    store<float>(next_entry(kEventListB) + kEntryValueA, 0.0f);
    store<float>(next_entry(kEventListB) + kEntryValueB, 0.0f);
    finish_push(kEventListB, player, static_cast<uint8_t>(code), context);
}

// Pushes (code, player) on list A. This one writes the unused word after the two floats.
void player_event_queue2_push(uint32_t player, uint32_t code, ContextPointer context) {
    const GuestFrame frame(kFrameSmall);
    call_game<void>(kClampListA, static_cast<uint32_t>(load<uint8_t>(kEventListA)));
    store<uint32_t>(next_entry(kEventListA) + kEntryPlayer, player);
    store<uint8_t>(next_entry(kEventListA) + kEntryCode, static_cast<uint8_t>(code));
    store<float>(next_entry(kEventListA) + kEntryValueA, 0.0f);
    store<float>(next_entry(kEventListA) + kEntryValueB, 0.0f);
    store<uint32_t>(next_entry(kEventListA) + kEntryWord, kNoneWord);
    finish_push(kEventListA, player, static_cast<uint8_t>(code), context);
}

// Pushes (code, player) on list A with the two entry floats given.
void player_event_queue2_push_values(uint32_t player, uint32_t code, float valueA, float valueB,
                                     ContextPointer context) {
    constexpr uint32_t kFrameBytes = 24;  // r13, pr and 16 bytes of locals
    const GuestFrame frame(kFrameBytes);
    call_game<void>(kClampListA, static_cast<uint32_t>(load<uint8_t>(kEventListA)));
    store<uint32_t>(next_entry(kEventListA) + kEntryPlayer, player);
    store<uint8_t>(next_entry(kEventListA) + kEntryCode, static_cast<uint8_t>(code));
    store<uint32_t>(next_entry(kEventListA) + kEntryWord, kNoneWord);
    store<float>(next_entry(kEventListA) + kEntryValueA, valueA);
    store<float>(next_entry(kEventListA) + kEntryValueB, valueB);
    finish_push(kEventListA, player, static_cast<uint8_t>(code), context);
}

// Pushes (code, player, word) on list A.
void player_event_queue2_push_ex(uint32_t player, uint32_t code, uint32_t word, ContextPointer context) {
    const GuestFrame frame(kFrameLarge);
    call_game<void>(kClampListA, static_cast<uint32_t>(load<uint8_t>(kEventListA)));
    store<uint32_t>(next_entry(kEventListA) + kEntryPlayer, player);
    store<uint8_t>(next_entry(kEventListA) + kEntryCode, static_cast<uint8_t>(code));
    store<uint32_t>(next_entry(kEventListA) + kEntryWord, word);
    store<float>(next_entry(kEventListA) + kEntryValueA, 0.0f);
    store<float>(next_entry(kEventListA) + kEntryValueB, 0.0f);
    finish_push(kEventListA, player, static_cast<uint8_t>(code), context);
}

// Puts the player number into the team's three-word list at +0x378: into the word that pairs with its entry in the
// list at +0x384 when it is there, else into the first empty (-2) word. Nothing happens when neither exists.
void player_list_insert_unique(uint32_t team, uint32_t player) {
    constexpr uint32_t kList = 0x378, kKnown = 0x384, kWords = 3;
    for (uint32_t i = 0; i < kWords; ++i) {
        if (load<uint32_t>(team + kKnown + 4 * i) == player) {
            store<uint32_t>(team + kList + 4 * i, player);
            return;
        }
    }
    for (uint32_t i = 0; i < kWords; ++i) {
        if (load<uint32_t>(team + kList + 4 * i) == kNoneWord) {
            store<uint32_t>(team + kList + 4 * i, player);
            return;
        }
    }
}

// Queues the state event of a player on list B: event 9 for mode 1 (after adding the player to its team's list),
// otherwise 4 when its AI's +0x7B is 1, else 5 or 7 by player_check_match_owner.
void player_queue_state_event(uint32_t player, int32_t mode, ContextPointer context) {
    constexpr uint32_t kRecordTeam = 0x0E;  // s8 in the player's record
    constexpr uint32_t kAiPending = 0x7B;   // s8
    constexpr uint32_t kEventJoin = 9, kEventPending = 4, kEventOwner = 5, kEventOther = 7;
    constexpr uint32_t kFrameBytes = 8;     // r13 and pr
    const MatchContext ctx(context);
    const uint32_t record = ctx.player(static_cast<int32_t>(player));
    if (mode == 1) {
        {
            const GuestFrame frame(kFrameBytes);
            call_game<void>(kInsertUnique, ctx.team(load<int8_t>(record + kRecordTeam)), player);
        }
        call_game<void>(kPushListB, player, kEventJoin);  // the pushes are tail jumps in the original
        return;
    }
    if (load<int8_t>(load<uint32_t>(record + Player::kTeamPointer) + kAiPending) == 1) {
        call_game<void>(kPushListB, player, kEventPending);
        return;
    }
    int32_t owner;
    {
        const GuestFrame frame(kFrameBytes);
        owner = call_game<int32_t>(kCheckMatchOwner, player, static_cast<uint32_t>(mode));
    }
    tail_call_game<void>(kPushListB, player, owner == 1 ? kEventOwner : kEventOther);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C10297A, player_event_queue_push, game::player::player_event_queue_push)
VS2_GAME_FUNCTION(0x0C102A20, player_event_queue_push_ex, game::player::player_event_queue_push_ex)
VS2_GAME_FUNCTION(0x0C104CD0, player_event_queue2_push, game::player::player_event_queue2_push)
VS2_GAME_FUNCTION(0x0C104E0E, player_event_queue2_push_values, game::player::player_event_queue2_push_values)
VS2_GAME_FUNCTION(0x0C104D78, player_event_queue2_push_ex, game::player::player_event_queue2_push_ex)
VS2_GAME_FUNCTION(0x0C10256C, player_list_insert_unique, game::player::player_list_insert_unique)
VS2_GAME_FUNCTION(0x0C1040BA, player_queue_state_event, game::player::player_queue_state_event)
