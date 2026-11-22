// The count of the current side shown under the match HUD (hud_draw_side_count): a label sprite, the number (at most
// 99) drawn by the number-row routine and a word sprite after it, singular for a count of 1. What is counted (the byte
// at +6 of the side's slot record) is not established.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "match/match_record.h"

namespace vs2::game::hud {
namespace {

constexpr uint32_t kSpriteLayerAlloc = 0x0C122798;   // sprite_layer_alloc(layer, x, y, frame) -> sprite
constexpr uint32_t kDrawNumberRow = 0x0C0E8BF2;      // hud_draw_number_row(a, value, digits, layer, [stack] x, y, frame)
constexpr uint32_t kScreenOrigin = 0x0C122514;       // engine_word_0c362304_get(): y origin of the HUD rows

// Sprite layout entries (6 bytes each: +4 width - 1, +5 height - 1).
constexpr uint32_t kLayout = 0x0C1A2A98;
constexpr uint32_t kLayoutEntry = 6;
constexpr uint32_t kLayoutWidth = 4, kLayoutHeight = 5;
constexpr uint32_t kLabelLayout = kLayout + kLayoutEntry * 3066;    // the label
constexpr uint32_t kRowLayout = kLayout + kLayoutEntry * 2979;      // the number row
constexpr uint32_t kDigitLayout = kLayout + kLayoutEntry * 2969;    // one digit

constexpr uint32_t kLabelFrame = 19363;
constexpr uint32_t kDigitFrame = 19353;
constexpr uint32_t kSingularFrame = 19364, kPluralFrame = 19365;

constexpr uint32_t kSlotCount = 6;                   // slot record: u8 the count shown
constexpr uint32_t kRecordCurrentSide = 10;          // match record: s8 current side
constexpr int32_t kHudWidth = 80;
constexpr uint32_t kRowGap = 5;
constexpr uint32_t kMaxShown = 99;

}  // namespace

// hud_draw_side_count @0C0EADFA: nothing for a zero count. The label is centred in an 80-pixel area (halved toward
// zero), then shifted right by its width for side 1 or left by the number row's width for side 0. The number row goes
// below it, and the word sprite follows the digit, two digit widths further right. The count lives in a halfword of the
// frame (the original's local, clamped there for the plural case) and the digit layout address in the next word; the
// three number-row arguments are pushed around the screen-origin query exactly as in the original. Returns the last
// sprite_layer_alloc's result, or the zero count.
uint32_t draw_side_count(ContextPointer context) {
    const uint32_t record = load<uint32_t>(context.address + 0x0C);
    const int32_t side = load<int8_t>(record + kRecordCurrentSide);
    const uint8_t count = load<uint8_t>(match::MatchRecord(record).slot_at(static_cast<uint32_t>(side)) + kSlotCount);

    GuestFrame frame(36);    // six saved registers, pr and two locals
    store<uint16_t>(frame[0], count);
    if (load<uint16_t>(frame[0]) == 0) return 0;

    const int32_t labelWidth = load<uint8_t>(kLabelLayout + kLayoutWidth);
    int32_t x;
    if (load<int8_t>(load<uint32_t>(context.address + 0x0C) + kRecordCurrentSide) != 0) {
        x = (kHudWidth - labelWidth) / 2 + load<uint8_t>(kLabelLayout + kLayoutWidth);
    } else {
        x = (kHudWidth - labelWidth) / 2 - load<uint8_t>(kRowLayout + kLayoutWidth);
    }
    const uint32_t labelY = call_game<uint32_t>(kScreenOrigin) + kRowGap;
    call_game(kSpriteLayerAlloc, 0u, static_cast<uint32_t>(x), labelY, kLabelFrame);

    const uint16_t shown = load<uint16_t>(frame[0]);
    const bool singular = shown == 1;
    if (!singular) store<uint16_t>(frame[0], shown > kMaxShown ? kMaxShown : shown);
    {
        GuestFrame arguments(12);    // frame, y, x: the number row's stack arguments
        store<uint32_t>(arguments[8], kDigitFrame);
        const uint32_t origin = call_game<uint32_t>(kScreenOrigin);
        store<uint32_t>(arguments[4], load<int8_t>(kRowLayout + kLayoutHeight) + origin + kRowGap);
        store<uint32_t>(frame[4], kDigitLayout);
        store<uint32_t>(arguments[0], load<int8_t>(kDigitLayout + kLayoutWidth) + static_cast<uint32_t>(x));
        const uint32_t value = singular ? shown : load<uint16_t>(frame[0]);
        call_game(kDrawNumberRow, 0u, value, 3u, 0u);
    }

    const uint32_t rowHeight = load<uint8_t>(kRowLayout + kLayoutHeight);
    uint32_t origin;
    {
        PushedWords pushed{rowHeight};
        origin = call_game<uint32_t>(kScreenOrigin);
    }
    const uint32_t digitWidth = load<uint8_t>(load<uint32_t>(frame[4]) + kLayoutWidth);
    store<uint32_t>(frame[0], digitWidth);
    const uint32_t wordX = static_cast<uint32_t>(x) + digitWidth + digitWidth + 1;
    return call_game<uint32_t>(kSpriteLayerAlloc, 0u, wordX, origin + rowHeight + kRowGap,
                               singular ? kSingularFrame : kPluralFrame);
}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C0EADFA, hud_draw_side_count, game::hud::draw_side_count)
