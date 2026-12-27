// Helpers of the stat panel screens: the row decoder that copies the qualified teams (the Qualified record) into the
// knockout record, the check that the group record's qualified marks are all 'p', and the two sprite drawers that
// fill an asset info record from float arguments (cousins of hud_draw_sprite_alpha in sprite_draw.cpp, which they
// share their stack frame with).
#include <cstddef>
#include <cstdint>

#include "abi.h"
#include "competition/records.h"
#include "engine/functions.h"
#include "gfx/functions.h"
#include "guest.h"
#include "libc/runtime.h"
#include "save/settings_record.h"

namespace vs2::game::hud {
namespace {

constexpr uint32_t kInfoWidth = 16, kInfoHeight = 20;  // floats of the asset info record
constexpr uint32_t kInfoWord40 = 0, kInfoWord48 = 0xFFFFFFFF;
constexpr uint32_t kInfoFlags = 5125;                  // asset_info_set_fields' fourth argument
constexpr uint32_t kInfoMarginLeft = 28, kInfoMarginRight = 36;   // floats the pair drawer fills in

// The Qualified record's fields the panel rows are copied from; the row index table does not bound its entries, so
// they are reached by address.
using competition::kQualifiedAddress;
using competition::Qualified;
constexpr uint32_t kQualifiedCells = kQualifiedAddress + offsetof(Qualified, cells);
constexpr uint32_t kQualifiedPlayerBytes = kQualifiedAddress + offsetof(Qualified, playerBytes);
constexpr uint32_t kQualifiedBits = kQualifiedAddress + offsetof(Qualified, settingsBits);
constexpr uint32_t kRowIndexTable = 0x0C12E774;        // 16 signed bytes: the table entry shown by each row
constexpr uint32_t kStatusPointer = 0x0C2DA628;        // word: address of the current screen's status record
constexpr uint32_t kRowCount = 16, kColumnCount = 10;
constexpr uint8_t kMarkByte = 112;                     // 'p'

}  // namespace

// hud_decode_signed_bitfield_row @0C08BE68(context, record): for each of the 16 rows copies the cell and the 10
// player bytes of the qualified team the row's table entry (a signed byte of 0C12E774) designates into the knockout
// record's first round, counts the rows whose mark is not 'p', and stores the two fields extracted from the
// Qualified record's settingsBits in the settings record. When more than one row differs the panel's mode byte (+10
// of the context's word +12) is cleared; the status record's byte +1 is set to 16. The knockout record is the second
// argument (r5): the original overwrites r4 with the Qualified record's address before reading it, and the context
// is the caller's r14.
void decode_signed_bitfield_row(ContextPointer context, uint32_t /*unused (r4)*/, uint32_t record) {
    competition::Knockout& knockout = in_game_memory<competition::Knockout>(record);
    int32_t differing = 0;
    for (uint32_t row = 0;;) {
        competition::TeamCell& cell = knockout.firstRound[row];
        const uint32_t entry = static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(row + kRowIndexTable)));
        cell.mark = load<int8_t>((entry << 1) + kQualifiedCells);
        const uint32_t secondEntry = static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(row + kRowIndexTable)));
        cell.team = load<int8_t>((secondEntry << 1) + kQualifiedCells + 1);
        for (uint32_t column = 0;;) {
            const uint32_t source = static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(row + kRowIndexTable)));
            const uint32_t byteIndex = (source + (source << 2)) << 1;   // 10 * entry
            knockout.playerBytes[row][column] =
                static_cast<int8_t>(load<uint8_t>(kQualifiedPlayerBytes + byteIndex + column));
            if (static_cast<int32_t>(++column) >= static_cast<int32_t>(kColumnCount)) break;
        }
        if (cell.mark != static_cast<int8_t>(kMarkByte)) ++differing;
        save::settings().modeSettings[1].settingB = static_cast<int8_t>(bitfield_extract_s16(kQualifiedBits, 6));
        save::settings().modeSettings[1].settingC = static_cast<int8_t>(bitfield_extract_s16(kQualifiedBits, 0x0606));
        if (static_cast<int32_t>(++row) >= static_cast<int32_t>(kRowCount)) break;
    }
    if (differing > 1) store<uint8_t>(load<uint32_t>(context.address + 12) + 10, 0);
    store<uint8_t>(load<uint32_t>(kStatusPointer) + 1, 16);
}

// hud_stat_panel_offset_check @0C08BFA4(record): 1 when the mark of any of the group record's 16 qualified cells is
// not 'p'.
uint32_t stat_panel_marks_differ(uint32_t record) {
    uint32_t differ = 0;
    for (const competition::TeamCell& cell : in_game_memory<competition::Group>(record).qualified) {
        if (cell.mark != static_cast<int8_t>(kMarkByte)) differ = 1;
    }
    return differ;
}

// hud_fill_asset_info_fields @0C0ECEE0: hud_draw_sprite_alpha with the fixed fourth field argument 5125 (the
// original takes it from the record in the other).
void fill_asset_info_fields(uint32_t asset, float x, float y, float scaleX, float scaleY, float z, float alpha) {
    if (0.0f > alpha) alpha = 0.0f;

    SpriteInfo info;
    const uint32_t rect = call::asset_get_rect(asset);
    call::asset_init_info(info);
    call::asset_fill_info(rect, info);
    call::asset_info_set_vec3(info, x, y, z);
    call::asset_info_set_fields(info, kInfoWord40, kInfoWord48, kInfoFlags, alpha);
    info.scaleX = info.scaleX * scaleX;
    info.scaleY = info.scaleY * scaleY;
    call::gfx_draw_sprite(info);
}

// hud_fill_asset_info_fields_pair @0C0ECF84: the same for a sprite whose width is scaled by `scaleX`, whose height
// is scaled by `scaleY` and by the extent (`last` - `first`) of a vertical band, and which records the band's two
// ends in the info record (+28 and +36).
void fill_asset_info_band(uint32_t asset, float x, float y, float scaleX, float scaleY, float z, float alpha,
                          float first, float last) {
    if (0.0f > alpha) alpha = 0.0f;

    SpriteInfo info;
    const uint32_t rect = call::asset_get_rect(asset);
    call::asset_init_info(info);
    call::asset_fill_info(rect, info);
    call::asset_info_set_vec3(info, x, y, z);
    call::asset_info_set_fields(info, kInfoWord40, kInfoWord48, kInfoFlags, alpha);
    const float extent = last - first;
    info.scaleX = info.scaleX * scaleX;
    info.scaleY = info.scaleY * scaleY * extent;
    info.v0 = first;
    info.v1 = last;
    call::gfx_draw_sprite(info);
}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C08BE68, hud_decode_signed_bitfield_row, game::hud::decode_signed_bitfield_row)
VS2_GAME_FUNCTION(0x0C08BFA4, hud_stat_panel_offset_check, game::hud::stat_panel_marks_differ)
VS2_GAME_FUNCTION(0x0C0ECEE0, hud_fill_asset_info_fields, game::hud::fill_asset_info_fields)
VS2_GAME_FUNCTION(0x0C0ECF84, hud_fill_asset_info_fields_pair, game::hud::fill_asset_info_band)
