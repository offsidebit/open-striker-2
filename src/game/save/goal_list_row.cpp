// One row of the memory-card goal list (match_draw_bitfield_row, 0C11956A; drawn by save_draw_timer_digits and
// vmu_screen_draw_list): a goal record's columns, each faded by its distance to the highlight position, or the
// list's header row (row -1, from the current match) or the blocks row (row -2).
//
// The row's x shift is minus the list's scroll x (0C349F30), which row 0 first eases by 4 towards 56 * the first
// goal shown; row -1 is not shifted. The columns, left to right, are placed at highlight positions 25 apart from 25 to
// 89 (the position of the column at 25 * k): the side and kind icons, the two 5-bit numbers with a separator, the
// goal type's label, a 12-bit number, a 16-bit number and the blocks count. With a filled record a column's fade is
// |position - highlight| / 25 and the column takes the value of record 0 (the goal being edited) when the highlight
// is on it; with an empty record every column takes record 0's value and fades in as (highlight - position + 25) / 25.
// All fades are clamped to 0..1.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::save {
namespace {

// Game functions.
constexpr uint32_t kLayerScale = 0x0C122638;        // sprite_layer_get_scale(layer) -> float depth
constexpr uint32_t kDrawSprite = 0x0C0ED028;        // hud_fill_asset_info_33797(sprite, x, y, sx, sy, z, alpha)

// Game data.
constexpr uint32_t kGoalRecords = 0x0C29E1A0;       // goal_record: 120-byte goal records, record 0 being edited
constexpr uint32_t kRecordBytes = 120;
constexpr uint32_t kGoalType = 0x0C2E48BC;          // u32 goal_type of the current match
constexpr uint32_t kListScrollX = 0x0C349F30;       // s16: the list's horizontal scroll
constexpr uint32_t kFirstShown = 0x0C349F29;        // byte: the first goal shown
constexpr uint32_t kBlinkClock = 0x0C349F38;        // u32 frame counter
constexpr uint32_t kRowGoalTypes = 0x0C349EE0;      // byte per row: the goal type shown
constexpr uint32_t kRowNumbers = 0x0C349EEA;        // s16 per row: the 16-bit number shown
constexpr uint32_t kHeaderNumber = 0x0C349EFE;      // s16: the header row's 16-bit number (kRowNumbers + 20)
constexpr uint32_t kRowBlocks = 0x0C349ED6;         // s8 per row: the blocks count shown
constexpr uint32_t kTotalBlocks = 0x0C349F3C;       // u32: the header row's blocks count

// Sprite tables (halfword sprite ids, sign-extended).
constexpr uint32_t kIconSprites = 0x0C12E604;       // 4 per icon: one per blink phase
constexpr uint32_t kDigitSprites = 0x0C17FC42;      // digits 0..9
constexpr uint32_t kGoalTypeLabels = 0x0C17FC06;    // per goal type
constexpr uint32_t kGoalTypeLabelX = 0x0C17FC20;    // per goal type: byte, x of the label minus 248
constexpr uint32_t kHeaderSprite = 17858, kSeparatorSprite = 20567;

// Record fields (`packed` = offset from the top << 8 | width; see libc/runtime.h).
constexpr uint32_t kFilled = 0;                     // s16: nonzero when the record holds a goal
constexpr uint32_t kSideHalf = 10, kSide = 1026;    // halfword +10
constexpr uint32_t kKindHalf = 12;                  // halfword +12: two 2-bit kinds and a 12-bit number
constexpr uint32_t kKindA = 2, kKindB = 514, kNumber12 = 1036;
constexpr uint32_t kNumber12Mask = 4095;
constexpr uint32_t kIconWord = 16;                  // word +16: two 6-bit icons and two 5-bit numbers
constexpr uint32_t kIconA = 1286, kIconB = 5382, kNumberA = 5, kNumberB = 4101;
constexpr uint32_t kNumberACap = 19, kNumberBCap = 17;   // the byte holding the number's top bits

constexpr uint32_t kKindIcon3 = 39, kKindIconOther = 38;
constexpr int32_t kFadeSpan = 25;
constexpr float kFadeSpanF = 25.0f;
constexpr float kRowStep = 8.0f;
constexpr float kOne = 1.0f;
constexpr float kDepthFactor = 0x1.999998p-1f;      // 0.8 as stored (0x3F4CCCCC)
constexpr float kHeaderDepthFactor = 0x1.b33332p-1f;   // 0.85 as stored (0x3F599999)
static_assert(__builtin_bit_cast(uint32_t, kDepthFactor) == 0x3F4CCCCCu);
static_assert(__builtin_bit_cast(uint32_t, kHeaderDepthFactor) == 0x3F599999u);

uint32_t record_at(uint32_t index) { return kGoalRecords + (index & 0xFF) * kRecordBytes; }

uint32_t sprite_id(uint32_t table, uint32_t index) {
    return static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(table + (index << 1))));
}

float layer_depth() { return call_game<float>(kLayerScale, 0u); }

void draw(uint32_t sprite, float x, float y, float sx, float sy, float depth, float alpha) {
    call_game(kDrawSprite, sprite, x, y, sx, sy, depth, alpha);
}

// `float` of an unsigned word: the signed conversion, plus 2^32 when the top bit is set.
float unsigned_float(uint32_t value) {
    float result = static_cast<float>(static_cast<int32_t>(value));
    if (static_cast<int32_t>(value) < 0) result = result + 0x1p32f;
    return result;
}

// The y of the row's line `line` (0..3 below the row's y): 8 * (y + line) + the x shift, as the original's fmac.
float line_y(uint32_t y, uint32_t line, int32_t shift) {
    const float row = unsigned_float(y + line);
    const float shifted = static_cast<float>(shift);
    return kRowStep * row + shifted;
}

float clamp_fade(float value) {
    const float fade = value / kFadeSpanF;
    if (0.0f > fade) return 0.0f;
    if (fade > 1.0f) return 1.0f;
    return fade;
}

// A column's fade: |position - highlight| / 25 for a filled record, (highlight - position + 25) / 25 for an empty one.
float column_fade(bool filled, uint32_t highlight, int32_t position) {
    const int32_t at = static_cast<int32_t>(highlight & 0xFFFF);
    if (filled) return clamp_fade(__builtin_fabsf(static_cast<float>(position - at)));
    return clamp_fade(static_cast<float>(at - (position - kFadeSpan)));
}

bool record_filled(uint32_t record) { return load<int16_t>(record + kFilled) != 0; }

// Record 0's field into `record`'s (the word at +16 / the halfword at +12).
void take_word_field(uint32_t record, uint32_t packed) {
    bitfield_store_u32(record + kIconWord, packed, bitfield_extract_u32(kGoalRecords + kIconWord, packed));
}
void take_half_field(uint32_t record, uint32_t packed) {
    bitfield_store_u16(record + kKindHalf, packed, bitfield_extract_s16(kGoalRecords + kKindHalf, packed));
}

// The icon column's icon of `record`: the 6-bit icon when its kind is 0, else 39 for kind 3 and 38 for the others.
uint8_t kind_icon(uint32_t record, uint32_t kindPacked, uint32_t iconPacked) {
    if ((bitfield_extract_s16(record + kKindHalf, kindPacked) & 0xFFFF) == 0)
        return static_cast<uint8_t>(bitfield_extract_u32(record + kIconWord, iconPacked));
    return bitfield_extract_s16(record + kKindHalf, kindPacked) == 3 ? kKindIcon3 : kKindIconOther;
}

struct Row {
    uint32_t index;      // goal record (low byte)
    int8_t row;          // list row, -1 for the header row
    uint32_t y;
    uint32_t highlight;  // the highlight position (low halfword)
    int32_t shift;       // x shift
};

// An icon column (side icon at 25, kind icon at 57): returns the icon, taking record 0's fields first when the
// highlight is on it (filled record) or always (empty record), with the column's fade in `fade`.
uint8_t icon_column(const Row& r, int32_t position, uint32_t kindPacked, uint32_t iconPacked, float& fade) {
    const uint32_t record = record_at(r.index);
    if (record_filled(record)) {
        fade = column_fade(true, r.highlight, position);
        if (position - static_cast<int32_t>(r.highlight & 0xFFFF) == 0) {
            take_word_field(record, iconPacked);
            take_half_field(record, kindPacked);
        }
        return kind_icon(record, kindPacked, iconPacked);
    }
    take_word_field(record, iconPacked);
    take_half_field(record, kindPacked);
    fade = column_fade(false, r.highlight, position);
    return kind_icon(kGoalRecords, kindPacked, iconPacked);
}

// A 5-bit number column: two digits (or one when the tens are 0) at line 2. A number of 100 or more first gets the
// top bits of its byte set to 3.
void number_column(const Row& r, int32_t position, uint32_t packed, uint32_t capByte, float tensX, float unitsX,
                   float aloneX) {
    float fade;
    const uint32_t record = record_at(r.index);
    if (record_filled(record)) {
        fade = column_fade(true, r.highlight, position);
        if (position - static_cast<int32_t>(r.highlight & 0xFFFF) == 0) take_word_field(record, packed);
    } else {
        take_word_field(record, packed);
        fade = column_fade(false, r.highlight, position);
    }
    if (bitfield_extract_u32(record + kIconWord, packed) >= 100)
        store<uint8_t>(record + capByte, static_cast<uint8_t>((load<uint8_t>(record + capByte) & 7) | 0x18));
    const uint8_t tens = static_cast<uint8_t>(game_udiv(bitfield_extract_u32(record + kIconWord, packed), 10));
    const uint8_t units = static_cast<uint8_t>(bitfield_extract_u32(record + kIconWord, packed) - tens * 10u);
    if (tens != 0) {
        float depth = layer_depth() * kDepthFactor;
        const float y = line_y(r.y, 2, r.shift);
        draw(sprite_id(kDigitSprites, tens), tensX, y, kOne, kOne, depth, fade);
        depth = layer_depth() * kDepthFactor;
        draw(sprite_id(kDigitSprites, units), unitsX, y, kOne, kOne, depth, fade);
    } else {
        const float depth = layer_depth() * kDepthFactor;
        draw(sprite_id(kDigitSprites, units), aloneX, line_y(r.y, 2, r.shift), kOne, kOne, depth, fade);
    }
}

// A column's fade for the columns that the header row draws at full opacity: the filled/empty fade, and the row's
// byte in `table` takes `taken` when the highlight is on it (filled) or always (empty).
template <typename Take>
float row_column_fade(const Row& r, int32_t position, const Take& take) {
    const uint32_t record = record_at(r.index);
    if (load<int16_t>(record + kFilled) != 0) {
        const float fade = column_fade(true, r.highlight, position);
        if (position - static_cast<int32_t>(r.highlight & 0xFFFF) == 0) take(true);
        return fade;
    }
    take(false);
    return column_fade(false, r.highlight, position);
}

// The 16-bit number's four digits: thousands, hundreds, tens and units. The units are the low byte of the value less
// the others (the thousands times 232: 1000's low byte; the byte is the same).
void four_digits(uint32_t value, uint8_t digits[4]) {
    const int16_t signedValue = static_cast<int16_t>(value);
    const int32_t unsignedValue = static_cast<uint16_t>(value);
    digits[0] = static_cast<uint8_t>(game_div(unsignedValue, 1000));
    int32_t rest = unsignedValue - static_cast<int32_t>(digits[0] * 1000u);
    digits[1] = static_cast<uint8_t>(game_div(rest, 100));
    rest -= static_cast<int32_t>(digits[1] * 100u);
    digits[2] = static_cast<uint8_t>(game_div(rest, 10));
    const auto low_product = [](uint32_t factor, uint8_t digit) {   // mulu.w with the sign-extended digit byte
        return factor * static_cast<uint16_t>(static_cast<int16_t>(static_cast<int8_t>(digit)));
    };
    const int32_t units = signedValue - static_cast<int32_t>(low_product(232, digits[0])) -
                          static_cast<int32_t>(low_product(100, digits[1])) -
                          static_cast<int32_t>(static_cast<int8_t>(digits[2])) * 10;
    digits[3] = static_cast<uint8_t>(units);
}

}  // namespace

// match_draw_bitfield_row @0C11956A: row `row` of the goal list for goal record `index` at `y`, with the highlight
// at `highlight` (see the top of the file). Row -2 draws only the header bar and the blocks digit 0.
void draw_goal_list_row(uint32_t index, uint32_t rowArg, uint32_t y, uint32_t highlight) {
    const SavedMacl savedMacl;
    const GuestFrame frame(132);   // r8..r13, fr12..fr15, pr, macl and 84 bytes of locals
    Row r{index, static_cast<int8_t>(rowArg), y, highlight, 0};

    const uint8_t side =
        static_cast<uint8_t>(bitfield_extract_s16(record_at(index) + kSideHalf, kSide));
    if (r.row != -1) {
        const int16_t scroll = load<int16_t>(kListScrollX);
        if (r.row == 0) {
            const int32_t target = static_cast<int32_t>(load<uint8_t>(kFirstShown) * 56u);
            if (scroll < target)
                store<int16_t>(kListScrollX, static_cast<int16_t>(load<int16_t>(kListScrollX) + 4));
            else if (scroll > target)
                store<int16_t>(kListScrollX, static_cast<int16_t>(load<int16_t>(kListScrollX) - 4));
        }
        r.shift = -static_cast<int32_t>(load<int16_t>(kListScrollX));
    }

    {   // the row's bar
        const float depth = layer_depth() * kHeaderDepthFactor;
        draw(kHeaderSprite, 40.0f, line_y(y, 0, r.shift), 70.0f, 6.0f, depth, 0.5f);
    }
    if (r.row == -2) {
        const float depth = layer_depth() * kDepthFactor;
        draw(sprite_id(kDigitSprites, 0), 560.0f, line_y(y, 2, r.shift), kOne, kOne, depth, 0.0f);
        return;
    }

    // The side icon blinks through phases 1..3 of the clock / 7 on side 0, the kind icon on side 1.
    const uint8_t phase = static_cast<uint8_t>(game_umod(game_udiv(load<uint32_t>(kBlinkClock), 7), 3) + 1);
    const uint8_t sidePhase = side != 0 ? 0 : phase;
    const uint8_t kindPhase = side != 0 ? phase : 0;

    float fade = 0.0f;
    uint8_t icon = icon_column(r, 25, kKindA, kIconA, fade);
    {
        const float depth = layer_depth() * kDepthFactor;
        const float lineY = line_y(y, 1, r.shift);
        draw(sprite_id(kIconSprites, icon * 4u + sidePhase), 56.0f, lineY, kOne, kOne, depth, fade);
    }
    icon = icon_column(r, 57, kKindB, kIconB, fade);
    {
        const float depth = layer_depth() * kDepthFactor;
        const float lineY = line_y(y, 1, r.shift);
        draw(sprite_id(kIconSprites, icon * 4u + kindPhase), 192.0f, lineY, kOne, kOne, depth, fade);
    }

    number_column(r, 33, kNumberA, kNumberACap, 112.0f, 128.0f, 120.0f);
    number_column(r, 49, kNumberB, kNumberBCap, 152.0f, 168.0f, 160.0f);

    {   // the separator, twice as wide
        fade = column_fade(record_filled(record_at(index)), highlight, 41);
        const float depth = layer_depth() * kDepthFactor;
        draw(kSeparatorSprite, 140.0f, line_y(y, 3, r.shift), 2.0f, kOne, depth, fade);
    }

    // The goal type's label: the current match's on the header row, else the row's (taking record 0's).
    const uint32_t goalType = load<uint32_t>(kGoalType);
    const uint32_t rowOffset = static_cast<uint32_t>(static_cast<int32_t>(r.row));
    if (r.row == -1) {
        const float depth = layer_depth() * kDepthFactor;
        const float lineY = line_y(y, 2, r.shift);
        const float labelX = static_cast<float>(static_cast<int32_t>(load<uint8_t>(kGoalTypeLabelX + goalType)));
        const uint32_t sprite = sprite_id(kGoalTypeLabels, load<uint32_t>(kGoalType));
        draw(sprite, labelX + 248.0f, lineY, kOne, kOne, depth, kOne);
    } else {
        fade = row_column_fade(r, 65, [&](bool filled) {
            store<uint8_t>(kRowGoalTypes + rowOffset,
                           filled ? load<uint8_t>(kGoalType) : static_cast<uint8_t>(goalType));
        });
        const float depth = layer_depth() * kDepthFactor;
        const float lineY = line_y(y, 2, r.shift);
        const uint32_t type = load<uint8_t>(kRowGoalTypes + rowOffset);
        const float labelX = static_cast<float>(static_cast<int32_t>(load<uint8_t>(kGoalTypeLabelX + type)));
        draw(sprite_id(kGoalTypeLabels, type), labelX + 248.0f, lineY, kOne, kOne, depth, fade);
    }

    {   // the 12-bit number: hundreds (when not 0), tens (when either is not 0) and units
        const uint32_t record = record_at(index);
        if (record_filled(record)) {
            fade = column_fade(true, highlight, 73);
            if (73 - static_cast<int32_t>(highlight & 0xFFFF) == 0)
                bitfield_store_u16(record + kKindHalf, kNumber12,
                                   static_cast<uint32_t>(load<int16_t>(kGoalRecords + kKindHalf)) & kNumber12Mask);
        } else {
            bitfield_store_u16(record + kKindHalf, kNumber12,
                               static_cast<uint32_t>(load<int16_t>(kGoalRecords + kKindHalf)) & kNumber12Mask);
            fade = column_fade(false, highlight, 73);
        }
        const int32_t number = static_cast<int32_t>(static_cast<uint32_t>(load<int16_t>(record + kKindHalf)) &
                                                    kNumber12Mask);
        const int32_t hundreds = game_div(number, 100);
        const uint8_t hundredsByte = static_cast<uint8_t>(hundreds);
        const uint8_t tens = static_cast<uint8_t>(game_div(number - static_cast<int32_t>(hundredsByte * 100u), 10));
        const int32_t again = static_cast<int32_t>(static_cast<uint32_t>(load<int16_t>(record + kKindHalf)) &
                                                   kNumber12Mask);
        const uint8_t units = static_cast<uint8_t>(again - static_cast<int32_t>(multiply_u16(100, hundreds)) -
                                                   static_cast<int32_t>(static_cast<int8_t>(tens)) * 10);
        if (hundredsByte != 0) {
            const float depth = layer_depth() * kDepthFactor;
            draw(sprite_id(kDigitSprites, hundredsByte), 394.0f, line_y(y, 2, r.shift), kOne, kOne, depth, fade);
        }
        if (hundredsByte != 0 || tens != 0) {
            const float depth = layer_depth() * kDepthFactor;
            draw(sprite_id(kDigitSprites, tens), 410.0f, line_y(y, 2, r.shift), kOne, kOne, depth, fade);
        }
        const float depth = layer_depth() * kDepthFactor;
        draw(sprite_id(kDigitSprites, units), 426.0f, line_y(y, 2, r.shift), kOne, kOne, depth, fade);
    }

    {   // the 16-bit number, four digits: the header row's, else the row's (taking the header row's)
        uint8_t digits[4];
        if (r.row == -1) {
            four_digits(static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(kHeaderNumber))), digits);
            fade = kOne;
        } else {
            const uint32_t slot = kRowNumbers + (rowOffset << 1);
            fade = row_column_fade(r, 81, [&](bool) { store<int16_t>(slot, load<int16_t>(kHeaderNumber)); });
            four_digits(static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(slot))), digits);
        }
        const float x[4] = {460.0f, 476.0f, 492.0f, 508.0f};
        float lineY = 0.0f;
        for (int i = 0; i < 4; ++i) {
            const float depth = layer_depth() * kDepthFactor;
            if (i == 0) lineY = line_y(y, 2, r.shift);
            draw(sprite_id(kDigitSprites, digits[i]), x[i], lineY, kOne, kOne, depth, fade);
        }
    }

    // The blocks count, two digits: the header row's total, else the row's (taking the total's low byte).
    if (r.row == -1) {
        float depth = layer_depth() * kDepthFactor;
        const float lineY = line_y(y, 2, r.shift);
        const uint32_t tens = game_udiv(load<uint32_t>(kTotalBlocks), 10);
        draw(sprite_id(kDigitSprites, tens), 546.0f, lineY, kOne, kOne, depth, kOne);
        depth = layer_depth() * kDepthFactor;
        const uint32_t units = game_umod(load<uint32_t>(kTotalBlocks), 10);
        draw(sprite_id(kDigitSprites, units), 562.0f, lineY, kOne, kOne, depth, kOne);
    } else {
        const uint32_t total = load<uint32_t>(kTotalBlocks);
        const uint32_t slot = kRowBlocks + rowOffset;
        fade = row_column_fade(r, 89, [&](bool filled) {
            store<uint8_t>(slot, filled ? load<uint8_t>(kTotalBlocks) : static_cast<uint8_t>(total));
        });
        float depth = layer_depth() * kDepthFactor;
        const float lineY = line_y(y, 2, r.shift);
        const int32_t tens = game_div(load<int8_t>(slot), 10);
        draw(sprite_id(kDigitSprites, static_cast<uint32_t>(tens)), 546.0f, lineY, kOne, kOne, depth, fade);
        depth = layer_depth() * kDepthFactor;
        const int32_t units = game_mod(load<int8_t>(slot), 10);
        draw(sprite_id(kDigitSprites, static_cast<uint32_t>(units)), 562.0f, lineY, kOne, kOne, depth, fade);
    }
}

}  // namespace vs2::game::save

VS2_GAME_FUNCTION(0x0C11956A, save_draw_goal_list_row, game::save::draw_goal_list_row)
