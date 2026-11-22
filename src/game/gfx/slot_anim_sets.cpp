// Loading a slot's animation sets: for each of the eleven clip styles, finds the clip row the slot's role gives for
// that style and copies its animation words (three element groups of eight words, then a fourth group of a different
// layout) into
// the slot's animation record.
#include "abi.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kSlotRoleByte = 0x0C0952CC;     // player_slot_role_byte(slot) -> signed role byte
constexpr uint32_t kSpecialClip = 0x0C0FEFCA;      // sub_0c0fefca(team record, style, 0) -> clip index

constexpr uint32_t kRoleClipTables = 0x0C1651BC;   // word per role: base of its 14-byte clip rows
constexpr uint32_t kClipRowBytes = 14, kClipAnimByte = 11;
constexpr uint32_t kAnimRowTables = 0x0C1609DC;    // word per clip byte: base of its animation row
constexpr uint32_t kSpecialModeFlag = 0x0C2855CC;
constexpr uint32_t kSpecialModeClips = 0x0C194430, kNormalModeClips = 0x0C160AB0;   // byte tables by clip index

constexpr uint32_t kCtxPair = 12, kPairSlotByte = 35;   // the context's record at +12: byte +35 names a slot
constexpr uint32_t kCtxTeams = 76, kCtxSlotRecords = 196;
constexpr int32_t kTeamKindSpecial = 37;
constexpr uint32_t kStyles = 11;
constexpr uint32_t kFrameBytes = 48;   // six saved registers, pr, MACL and 16 bytes of locals

constexpr uint32_t kDestinationFlag = 1244;   // word set to 1 in the animation record

// One word read from the animation row and the record offsets it is stored to.
struct Move {
    uint32_t source;
    uint32_t destinations[3];   // 0 ends the list
};

// The first three words of each group are copied one by one (`element` * 4 added to every offset), ...
constexpr Move kElementMoves[] = {
    {0, {1308, 1272}},  {16, {1320, 1284}}, {32, {1392, 1356}},       {48, {1404, 1368}},
    {64, {1332, 1296}}, {80, {1416, 1380}}, {96, {1344, 1428, 1248}}, {112, {1260}},
};
// ... and the group after them has its own layout, read from the row's fourth word.
constexpr Move kTailMoves[] = {
    {0, {1532, 1520}},  {16, {1524, 1536}}, {32, {1560, 1548}},       {48, {1564, 1552}},
    {64, {1540, 1528}}, {80, {1568, 1556}}, {96, {1544, 1572, 1512}}, {112, {1516}},
};
constexpr uint32_t kElements = 3, kTailSource = 12;

uint32_t role_clip_table(ContextPointer context, uint32_t slot) {
    const int32_t role = static_cast<int8_t>(call_game<uint32_t>(kSlotRoleByte, context, slot));
    return load<uint32_t>(kRoleClipTables + 4 * static_cast<uint32_t>(role));
}

// Copies each move's word from `source_base + element_offset + source` to `record + element_offset + destination`.
void copy_moves(const Move* moves, uint32_t count, uint32_t source_base, uint32_t record, uint32_t element_offset) {
    for (uint32_t i = 0; i < count; ++i) {
        const uint32_t word = load<uint32_t>(source_base + element_offset + moves[i].source);
        for (uint32_t destination : moves[i].destinations) {
            if (destination != 0) store<uint32_t>(record + element_offset + destination, word);
        }
    }
}

}  // namespace

// Fills the slot's eleven animation records (word `slot * 11 + style` of the table at context +196) for the clip
// styles whose row exists; a style whose clip byte is -1 is skipped.
void player_load_slot_anim_sets(uint32_t slot, ContextPointer context) {
    SavedMacl saved;   // the original pushes MACL on entry and pops it on exit
    GuestFrame frame(kFrameBytes);
    store<uint32_t>(frame[8], slot << 2);
    store<uint32_t>(frame[12], multiply_32(slot, kStyles));

    for (uint32_t style = 0; style < kStyles; ++style) {
        const uint32_t clip_table = role_clip_table(context, slot);

        uint32_t clip = style;
        if (static_cast<int8_t>(call_game<uint32_t>(kSlotRoleByte, context, slot)) == kTeamKindSpecial) {
            const uint32_t team = load<uint32_t>(context.address + kCtxTeams + (slot << 2));
            clip = call_game<uint32_t>(kSpecialClip, context, team, style, 0u);
        }

        int32_t clip_byte;
        const uint32_t pair = load<uint32_t>(context.address + kCtxPair);
        if (load<uint8_t>(pair + kPairSlotByte) == slot) {
            const uint32_t table = load<uint32_t>(kSpecialModeFlag) != 0 ? kSpecialModeClips : kNormalModeClips;
            clip_byte = load<int8_t>(clip + table);
        } else {
            clip_byte = load<int8_t>(multiply_32(clip, kClipRowBytes) + clip_table + kClipAnimByte);
        }

        const uint32_t row = load<uint32_t>(kAnimRowTables + (static_cast<uint32_t>(clip_byte) << 2));
        store<uint32_t>(frame[0], row);
        if (clip_byte == -1) continue;

        const uint32_t record = load<uint32_t>(context.address + kCtxSlotRecords + ((slot * kStyles + style) << 2));
        for (uint32_t element = 0; element < kElements; ++element) {
            copy_moves(kElementMoves, sizeof kElementMoves / sizeof kElementMoves[0], row, record, 4 * element);
        }
        store<uint32_t>(record + kDestinationFlag, 1);
        store<uint32_t>(frame[4], kElements << 2);
        copy_moves(kTailMoves, sizeof kTailMoves / sizeof kTailMoves[0], row + kTailSource, record, 0);
    }
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C0E137E, player_load_slot_anim_sets, game::gfx::player_load_slot_anim_sets)
