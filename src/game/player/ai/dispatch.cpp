// Player AI steps that dispatch to other checks or advance a small state counter. They read the caller's "current
// object" (r14) as a ContextPointer; its fields are named by offset only because what it is has not been established.
#include "abi.h"
#include "guest.h"
#include "player/player.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kInitFromEntityFunction = 0x0C06B43E;  // player_init_from_entity
constexpr uint32_t kPrepareFunction = 0x0C06A9F8;          // ai_build_entry_flag_word: result is passed on to the next call
constexpr uint32_t kBlendFunction = 0x0C0DA5A6;            // player_anim_switch
constexpr uint32_t kScoreFunction = 0x0C068AFC;            // ai_kind_height_difference: returns a float
constexpr uint32_t kChooseActionFunction = 0x0C063790;     // ai_action_decider_first
constexpr uint32_t kSecondCheckFunction = 0x0C063DEC;      // ai_attempt_code4_action
constexpr uint32_t kThirdCheckFunction = 0x0C063F04;       // ai_attempt_kind4_action

}  // namespace

// Re-initialises `player` from `other` and refreshes its score. After the preparation step, a call is made with
// the player's floats at +0xD4 and +0xD8, the other's float at +0x4A4 and the player's u16 at +0xD2; then the player is
// initialised from the other (player_init_from_entity), the byte +0x76 is copied to +0xC8 and +0x56 to +0x76, the
// score function's result is stored as the float at +0xA8, and the byte +0xC5 is cleared when it equals the byte at
// +0x13 of the record at +4. What the individual values mean has not been established.
void refresh_from_entry(uint32_t player, uint32_t other) {
    GuestFrame frame(16);  // saved r12, r13 and pr, one local
    const uint32_t prepared = call_game<uint32_t>(kPrepareFunction, player, other);
    call_game<void>(kBlendFunction, other, static_cast<uint32_t>(load<uint16_t>(player + 210)), prepared,
                    load<float>(player + 212), load<float>(player + 216), load<float>(other + 1188));
    call_game<void>(kInitFromEntityFunction, player, other);
    store<uint8_t>(player + 200, load<uint8_t>(player + 118));
    store<uint8_t>(player + 118, load<uint8_t>(player + 86));
    store<float>(player + 168, call_game<float>(kScoreFunction, player, other));
    if (load<int8_t>(load<uint32_t>(player + 4) + 19) == load<int8_t>(player + 197)) store<uint8_t>(player + 197, 0);
}

// Advances the counters of a player: byte +0xB0 is copied to +0xB1 first; any other value than 2 or 3 ends it there.
// Otherwise it is set to 2 or 3 again by a test that involves the context's +8 record (words +0x3C, +0x50, +0xCC)
// and the record of the player that +0x3C indexes in the context's table at +0xC4:
// 2 when a limit (1.0, 2.0 or 3.0 chosen from that record) exceeds the
// float at its +0x94, else 3. The word at +0x88 then counts frames with +0xB0 equal to 2 (reset to 0 otherwise), and
// the word at +0x8C counts down while the 16-bit word at +0x10 of the context's +0x34 record is 2. The original also
// tests byte +0x66 against a copy of itself (it can never differ), so that block is not reproduced.
void advance_state_counters(uint32_t player, ContextPointer context) {
    const uint8_t value = load<uint8_t>(player + 176);
    store<uint8_t>(player + 177, value);
    if (value != 2 && value != 3) return;  // the original stops here: the counters below are not touched
    {
        const uint32_t control = load<uint32_t>(context.address + 8);
        const uint32_t reference = load<uint32_t>(control + 60);
        const uint32_t pending = load<uint32_t>(load<uint32_t>(context.address + 4) + 14504);
        bool replace = false;
        if (reference != 0xFFFFFFFEu && reference == pending) {
            const uint32_t second = load<uint32_t>(context.address + 8);
            const uint32_t other = load<uint32_t>(context.address + 196 + 4 * load<uint32_t>(second + 60));
            const uint32_t team = Player(other).team();
            const uint32_t extra = load<uint32_t>(team + 632);
            float limit = 2.0f;
            if (load<uint32_t>(second + 60) == load<uint32_t>(second + 80) &&
                load<uint32_t>(load<uint32_t>(team + 628)) == 506) {
                const uint8_t kind = load<uint8_t>(extra + 17);
                limit = (load<uint8_t>(team + 836) == 1 && (kind == 11 || kind == 12)) ? 1.0f : 3.0f;
            }
            replace = limit > load<float>(team + 148);
        }
        store<uint8_t>(player + 176, replace ? 2 : 3);
    }
    if (load<uint8_t>(player + 176) == 2) {
        store<uint32_t>(player + 136, load<uint32_t>(player + 136) + 1);
    } else {
        store<uint32_t>(player + 136, 0);
    }
    if (load<int16_t>(load<uint32_t>(context.address + 52) + 16) == 2) {
        const uint32_t counter = load<uint32_t>(player + 140);
        if (counter != 0) store<uint32_t>(player + 140, counter - 1);
    }
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C06A990, ai_refresh_from_entry, game::player::refresh_from_entry)
VS2_GAME_FUNCTION(0x0C07702C, ai_advance_state_counters, game::player::advance_state_counters)
