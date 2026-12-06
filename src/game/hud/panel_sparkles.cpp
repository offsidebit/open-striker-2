// The sparkle above a side of the player panel: while the side's panel counter (+0x08 / +0x0C) is 0 the sparkle
// sprite (19403, with 19404 or 19402 beside it for a slot whose byte +0x18 is 1) is placed under the panel's
// side cell and erased again once the side is held (or the panel's +0x00 counter is below 45); in the slot
// states 5, 9, 15, 21, 29, 37 and 45 it picks a random frame and a random pair of the 13 marker keys and hands
// them to hud_panel_random_sparkle, which orders the pair around a third key with the key-order table and
// stores the three keys in the side's team record. Each step ends by placing the sprite of the side's frame.
//
// Tables: 0C17AD74 holds the order (rank) of each of the 13 keys, 0C17AD81 the key at each rank (its inverse);
// 0C13479A one frame number (s16, every 4 bytes) per marker index; 0C1A7154 / 0C1A715A are the layout entries
// (sprite_layout.h) of frames 19402 and 19403 (0x4000 + 3018 / 3019), whose byte +4 is the frame's width.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"
#include "match/match_record.h"

namespace vs2::game::hud {
namespace {

constexpr uint32_t kRandFloatAbs = 0x0C10AA1C;      // rand_float_abs() -> [0, 1], uses the context
constexpr uint32_t kScreenOriginY = 0x0C12251A;     // gd_status_second_word_get()
constexpr uint32_t kSpriteAlloc = 0x0C122798;       // sprite_layer_alloc(layer, x, y, frame) -> sprite or 0
constexpr uint32_t kFreeSpritesAt = 0x0C12287C;     // sprite_layer_free_at_position(layer, x, y, frame)
constexpr uint32_t kRandomSparkle = 0x0C09C2DC;     // hud_panel_random_sparkle(panel, side, key, first, [stack] second)
constexpr uint32_t kFrameCounter = 0x0C2CB0E8;      // u32, the frame counter the blink phases are taken from

constexpr uint32_t kKeyRanks = 0x0C17AD74;          // u8 rank per key (13 keys)
constexpr uint32_t kKeysByRank = 0x0C17AD81;        // u8 key per rank (13 ranks)
constexpr uint32_t kLastRankKey = kKeysByRank + 12; // 0C17AD8D
constexpr uint32_t kMarkerFrames = 0x0C13479A;      // s16 frame, 4 bytes per marker index
constexpr uint32_t kSparkleWidth = 0x0C1A715E;      // u8, layout byte +4 of frame 19403
constexpr uint32_t kGlowWidth = 0x0C1A7158;         // u8, layout byte +4 of frame 19402

constexpr uint32_t kSparkleFrame = 19403, kGlowOnFrame = 19404, kGlowOffFrame = 19402;

uint8_t key_rank(uint32_t key) { return load<uint8_t>(kKeyRanks + key); }

// The team record's three keys and their redraw flags.
constexpr uint32_t kTeamHighKey = 328, kTeamKey = 329, kTeamLowKey = 330;
constexpr uint32_t kTeamKeyRedraw = 285;            // three bytes, one per key

}  // namespace

// hud_panel_random_sparkle (0C09C2DC): `first` and the stack argument `second` (bytes) are two keys; the one of
// higher rank (`second` on a tie) becomes the high key, the other the low key. When the high key ranks below
// `key`, it is replaced by a random key ranked above `key` (rank r + 1 + trunc((11 - r) * random)); otherwise,
// when the low key ranks above `key`, the low key is replaced by a random key ranked below it (rank
// (r - 1) - trunc((r - 1) * random)). Neither is replaced when `key`'s rank equals the key stored at rank 12
// (upper case) or at rank 0 (lower case) - the original compares a rank with a key there. The three keys go to
// the side's team record (+0x148..+0x14A) and its three flags +0x11D..+0x11F are set to 1. The first argument
// (the panel) is not read.
void panel_random_sparkle(uint32_t, uint32_t side_word, uint32_t key_word, uint32_t first_word,
                          ContextPointer context) {
    const uint8_t second = stack_argument<uint8_t>(0);
    // Saved r8..r13, fr12, pr and one local.
    GuestFrame frame(36);
    const match::MatchContext controller(context);
    const uint32_t side = side_word & 0xFF;
    const uint32_t key = key_word & 0xFF;
    const uint8_t first = static_cast<uint8_t>(first_word);
    const uint32_t team = controller.team(side);
    uint8_t high, low;
    if (key_rank(first) > key_rank(second)) {
        high = first;
        low = second;
    } else {
        low = first;
        high = second;
    }
    const uint8_t rank = key_rank(key);
    if (key_rank(high) < rank) {
        if (load<uint8_t>(kLastRankKey) != rank) {
            const float above = static_cast<float>(11 - static_cast<int32_t>(rank));
            const float spread = above * call_game<float>(kRandFloatAbs);
            high = load<uint8_t>(kKeysByRank + (rank + 1u + op_ftrc(spread)));
        }
    } else if (key_rank(low) > rank) {
        if (load<uint8_t>(kKeysByRank) != rank) {
            const uint32_t below = rank - 1u;
            const float spread = static_cast<float>(static_cast<int32_t>(below)) * call_game<float>(kRandFloatAbs);
            low = load<uint8_t>(kKeysByRank + (below - op_ftrc(spread)));
        }
    }
    store<uint8_t>(team + kTeamHighKey, high);
    store<uint8_t>(team + kTeamKey, static_cast<uint8_t>(key));
    store<uint8_t>(team + kTeamLowKey, low);
    // The team pointer is read again before each flag, as the original does.
    for (uint32_t i = 0; i < 3; ++i) store<uint8_t>(controller.team(side) + kTeamKeyRedraw + i, 1);
}

// hud_panel_sparkle_spawn (0C09C424): one step of side `side`'s sparkle; see the top of the file. Returns the
// sprite the closing sprite_layer_alloc tail call gives (frame from 0C13479A by the side's frame word +0x108).
uint32_t panel_sparkle_spawn(uint32_t panel, uint32_t side_word, ContextPointer context) {
    constexpr uint32_t kCounters = 0x08, kFrameWords = 0x108, kHoldCounter = 0x00;
    constexpr int32_t kHoldLimit = 45;
    constexpr uint32_t kSlotLit = 1, kSideSwapped = 1, kStateSideSwap = 84, kHoldMask = 0x44;
    constexpr uint32_t kHoldBits[4] = {4, 2, 1024, 512};
    constexpr uint32_t kSlotTop = 55, kSideWidth = 48, kSideX = 4;
    constexpr float kFrameRange = 12.0f;            // bits 0x41400000
    constexpr float kKeyRange = 6.0f;               // bits 0x40C00000
    constexpr uint32_t kKeyCount = 13;
    const uint32_t side = side_word & 0xFF;
    const uint32_t counter = panel + kCounters + 4 * side;
    const uint32_t frame_word = panel + kFrameWords + 4 * side;
    const uint32_t x = kSideWidth * side + kSideX;
    uint32_t y;
    {
        // Saved r8..r13, fr15, pr and three locals (the match record at +8 is stored and never read back).
        GuestFrame frame(44);
        // 0C09C43C..0C09C488 test the slot (state 37 or word +0x14 == 1) and the other side's slot, but the
        // result (T) is overwritten before any branch: only loads, so nothing to mirror.
        y = call_game<uint32_t>(kScreenOriginY) + kSlotTop;
        const uint32_t state = load<uint32_t>(counter);
        const auto slot_lit = [&] { return match::MatchRecord(context).slot(side).byte_18() == kSlotLit; };
        const auto random_frame = [&] {
            const PushedWords pushed{frame_word};
            store<uint32_t>(frame_word, op_ftrc(call_game<float>(kRandFloatAbs) * kFrameRange));
        };
        if (state == 0) {
            call_game(kSpriteAlloc, 0u, x, y, kSparkleFrame);
            const uint32_t glow_x = load<uint8_t>(kSparkleWidth) + x, glow_y = y - 1;
            if (slot_lit())
                call_game(kSpriteAlloc, 0u, glow_x, glow_y,
                          (load<uint32_t>(kFrameCounter) & 8) != 0 ? kGlowOnFrame : kGlowOffFrame);
            uint32_t view_side = side;
            const match::MatchContext controller(context);
            if (load<uint32_t>(controller.match_state() + kStateSideSwap) == kSideSwapped) view_side ^= 1;
            const uint32_t mask = load<uint32_t>(context.address + kHoldMask);
            bool held = false;
            for (const uint32_t bit : kHoldBits) {
                if ((logical_shift(bit, view_side * 16) & mask) != 0) {
                    held = true;
                    break;
                }
            }
            if ((held && slot_lit()) || load<int32_t>(panel + kHoldCounter) < kHoldLimit) {
                store<uint32_t>(counter, load<uint32_t>(counter) + 1);
                call_game(kFreeSpritesAt, 0u, x, y, kSparkleFrame);
                if (slot_lit()) {
                    call_game(kFreeSpritesAt, 0u, glow_x, glow_y, kGlowOnFrame);
                    call_game(kFreeSpritesAt, 0u, glow_x, glow_y, kGlowOffFrame);
                }
            }
            if ((load<uint32_t>(kFrameCounter) & 3) == 0) random_frame();
        } else {
            if (state == 5 || state == 9 || state == 15 || state == 21 || state == 29 || state == 37 ||
                state == 45) {
                random_frame();
                const uint32_t base = load<uint32_t>(frame_word);
                uint32_t first = op_ftrc(call_game<float>(kRandFloatAbs) * kKeyRange) + 1;
                const uint32_t step = op_ftrc(call_game<float>(kRandFloatAbs) * kKeyRange);
                first += base;
                uint32_t second = step + 7 + base;
                if (static_cast<int32_t>(first) >= static_cast<int32_t>(kKeyCount)) first -= kKeyCount;
                if (static_cast<int32_t>(second) >= static_cast<int32_t>(kKeyCount)) second -= kKeyCount;
                const PushedWords pushed{second};
                call_game(kRandomSparkle, panel, side_word, base, first);
            }
            store<uint32_t>(counter, load<uint32_t>(counter) + 1);
        }
    }
    const uint32_t sprite_x = x + load<uint8_t>(kSparkleWidth) + load<uint8_t>(kGlowWidth);
    const uint32_t sprite_frame =
        static_cast<uint32_t>(load<int16_t>(kMarkerFrames + 4 * load<uint32_t>(frame_word)));
    return tail_call_game<uint32_t>(kSpriteAlloc, 0u, sprite_x, y, sprite_frame);
}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C09C2DC, hud_panel_random_sparkle, game::hud::panel_random_sparkle)
VS2_GAME_FUNCTION(0x0C09C424, hud_panel_sparkle_spawn, game::hud::panel_sparkle_spawn)
