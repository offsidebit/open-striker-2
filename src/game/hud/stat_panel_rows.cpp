// Helpers of the stat panel screens: the row decoder that copies a 16-entry stat table into the panel record, the
// check that the panel's mark bytes are all 'p', and the two sprite drawers that fill an asset info record from float
// arguments (cousins of hud_draw_sprite_alpha in sprite_draw.cpp, which they share their stack frame with).
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::hud {
namespace {

constexpr uint32_t kAssetGetRect = 0x0C123F3C;        // asset_get_rect(asset): shared rectangle record
constexpr uint32_t kAssetInitInfo = 0x0C1240D8;       // asset_init_info(info)
constexpr uint32_t kAssetFillInfo = 0x0C124044;       // asset_fill_info(rect, info)
constexpr uint32_t kAssetSetVector = 0x0C1240BE;      // asset_info_set_vec3(info, x, y, z)
constexpr uint32_t kAssetSetFields = 0x0C1240CC;      // asset_info_set_fields(info, a, b, c, alpha)
constexpr uint32_t kGfxDrawSprite = 0x0C02C858;       // gfx_draw_sprite(info)

constexpr uint32_t kInfoWidth = 16, kInfoHeight = 20;  // floats of the asset info record
constexpr uint32_t kInfoWord40 = 0, kInfoWord48 = 0xFFFFFFFF;
constexpr uint32_t kInfoFlags = 5125;                  // asset_info_set_fields' fourth argument
constexpr uint32_t kInfoMarginLeft = 28, kInfoMarginRight = 36;   // floats the pair drawer fills in

constexpr uint32_t kStatTable = 0x0C2DB3DC;            // byte table the panel rows are copied from
constexpr uint32_t kRowIndexTable = 0x0C12E774;        // 16 signed bytes: the table entry shown by each row
constexpr uint32_t kRowOutput = 0x0C2DB4B4;
constexpr uint32_t kStatusPointer = 0x0C2DA628;        // word: address of the current screen's status record
constexpr uint32_t kRowCount = 16, kColumnCount = 10;
constexpr uint8_t kMarkByte = 112;                     // 'p'

}  // namespace

// hud_decode_signed_bitfield_row @0C08BE68(context, record): for each of the 16 rows copies the two bytes and the 10
// column bytes the row's table entry (a signed byte of 0C12E774) designates into the panel record, counts the rows
// whose first byte is not 'p', and stores the two fields extracted from the halfword at table +194 in the output
// block. When more than one row differs the panel's mode byte (+10 of the context's word +12) is cleared; the
// status record's byte +1 is set to 16. The panel record is the second argument (r5): the original overwrites r4
// with the stat table's address before reading it, and the context is the caller's r14.
void decode_signed_bitfield_row(ContextPointer context, uint32_t /*unused (r4)*/, uint32_t record) {
    int32_t differing = 0;
    for (uint32_t row = 0;;) {
        const int32_t signedRow = static_cast<int32_t>(row);
        // r11 = (row + (0 > row)) >> 1 << 2; r0 = row & 1 (negated around the mask for a negative row).
        const uint32_t pair = static_cast<uint32_t>((signedRow + (0 > signedRow ? 1 : 0)) >> 1) << 2;
        const uint32_t rowBase = record + 12 + pair;
        const uint32_t parity = signedRow >= 0 ? (row & 1) : 0u - ((0u - row) & 1);
        const uint32_t half = parity << 1;
        const uint32_t entry = static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(row + kRowIndexTable)));
        store<uint8_t>(rowBase + half, static_cast<uint8_t>(load<int8_t>((entry << 1) + kStatTable + 1)));
        const uint32_t secondEntry = static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(row + kRowIndexTable)));
        store<uint8_t>(rowBase + half + 1, static_cast<uint8_t>(load<int8_t>((secondEntry << 1) + kStatTable + 1 + 1)));
        const uint32_t rowOffset = (row + (row << 2)) << 1;   // 10 * row
        for (uint32_t column = 0;;) {
            const uint32_t source = static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(row + kRowIndexTable)));
            const uint32_t byteIndex = (source + (source << 2)) << 1;   // 10 * entry
            store<uint8_t>(column + record + 80 + rowOffset, load<uint8_t>(kStatTable + 33 + byteIndex + column));
            if (static_cast<int32_t>(++column) >= static_cast<int32_t>(kColumnCount)) break;
            loop_back_edge(0x0C08BF1C);
        }
        if (load<int8_t>(half + record + 12 + pair) != static_cast<int8_t>(kMarkByte)) ++differing;
        store<uint8_t>(kRowOutput + 26, static_cast<uint8_t>(bitfield_extract_s16(kStatTable + 194, 6)));
        store<uint8_t>(kRowOutput + 27, static_cast<uint8_t>(bitfield_extract_s16(kStatTable + 194, 0x0606)));
        if (static_cast<int32_t>(++row) >= static_cast<int32_t>(kRowCount)) break;
        loop_back_edge(0x0C08BE86);
    }
    if (differing > 1) store<uint8_t>(load<uint32_t>(context.address + 12) + 10, 0);
    store<uint8_t>(load<uint32_t>(kStatusPointer) + 1, 16);
}

// hud_stat_panel_offset_check @0C08BFA4(record): 1 when any of the 16 bytes at record +79, +81, ... +109 is not 'p'.
uint32_t stat_panel_marks_differ(uint32_t record) {
    uint32_t differ = 0;
    uint32_t cursor = record + 79;
    for (;;) {
        const bool isMark = load<int8_t>(cursor) == static_cast<int8_t>(kMarkByte);
        cursor += 2;
        if (!isMark) differ = 1;
        if (cursor >= record + 111) break;
        loop_back_edge(0x0C08BFAC);
    }
    return differ;
}

// hud_fill_asset_info_fields @0C0ECEE0: hud_draw_sprite_alpha with the fixed fourth field argument 5125 (the
// original takes it from the record in the other).
void fill_asset_info_fields(uint32_t asset, float x, float y, float scaleX, float scaleY, float z, float alpha) {
    if (0.0f > alpha) alpha = 0.0f;

    GuestFrame frame(112);   // fr15, pr and 104 bytes of locals; the info record is at +24
    const uint32_t info = frame[24];
    const uint32_t rect = call_game<uint32_t>(kAssetGetRect, asset);
    call_game(kAssetInitInfo, info);
    call_game(kAssetFillInfo, rect, info);
    call_game(kAssetSetVector, info, x, y, z);
    call_game(kAssetSetFields, info, kInfoWord40, kInfoWord48, kInfoFlags, alpha);
    store<float>(info + kInfoWidth, load<float>(info + kInfoWidth) * scaleX);
    store<float>(info + kInfoHeight, load<float>(info + kInfoHeight) * scaleY);
    call_game(kGfxDrawSprite, info);
}

// hud_fill_asset_info_fields_pair @0C0ECF84: the same for a sprite whose width is scaled by `scaleX`, whose height
// is scaled by `scaleY` and by the extent (`last` - `first`) of a vertical band, and which records the band's two
// ends in the info record (+28 and +36).
void fill_asset_info_band(uint32_t asset, float x, float y, float scaleX, float scaleY, float z, float alpha,
                          float first, float last) {
    if (0.0f > alpha) alpha = 0.0f;

    GuestFrame frame(120);   // fr15, fr14, fr13, pr and 104 bytes of locals; the info record is at +24
    const uint32_t info = frame[24];
    const uint32_t rect = call_game<uint32_t>(kAssetGetRect, asset);
    call_game(kAssetInitInfo, info);
    call_game(kAssetFillInfo, rect, info);
    call_game(kAssetSetVector, info, x, y, z);
    call_game(kAssetSetFields, info, kInfoWord40, kInfoWord48, kInfoFlags, alpha);
    const float extent = last - first;
    store<float>(info + kInfoWidth, load<float>(info + kInfoWidth) * scaleX);
    store<float>(info + kInfoHeight, load<float>(info + kInfoHeight) * scaleY * extent);
    store<float>(info + kInfoMarginLeft, first);
    store<float>(info + kInfoMarginRight, last);
    call_game(kGfxDrawSprite, info);
}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C08BE68, hud_decode_signed_bitfield_row, game::hud::decode_signed_bitfield_row)
VS2_GAME_FUNCTION(0x0C08BFA4, hud_stat_panel_offset_check, game::hud::stat_panel_marks_differ)
VS2_GAME_FUNCTION(0x0C0ECEE0, hud_fill_asset_info_fields, game::hud::fill_asset_info_fields)
VS2_GAME_FUNCTION(0x0C0ECF84, hud_fill_asset_info_fields_pair, game::hud::fill_asset_info_band)
