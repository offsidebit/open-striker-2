// The team grid of the team selection screen (see team_select_screen.cpp for the screen record): the teams of the
// group under the cursor, one row each with the entrants that have chosen them, the group arrows and tabs, the panel
// of the team under the cursor (its flag, loaded as an asset when it changes, and its two region sprites), the
// chooser counter and, in game states 2 and 3, the numbers of entrants still to choose.
#include <cmath>
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::competition {
namespace {

constexpr uint32_t kDrawSpriteAlpha = 0x0C0ECE54;      // hud_draw_sprite_alpha(asset, x, y, sx, sy, z, alpha)
constexpr uint32_t kDrawUnitSprite = 0x0C0ED110;       // hud_draw_unit_sprite(asset, x, y, z)
constexpr uint32_t kDrawSpriteScaled = 0x0C0ED124;     // hud_draw_sprite_scaled(asset, x, y, z, alpha)
constexpr uint32_t kSpriteLayerAlloc = 0x0C122798;     // sprite_layer_alloc(layer, x, y, sprite): sprite or 0
constexpr uint32_t kGroupReleaseEntry = 0x0C0EC5A4;    // asset_group_release_entry(group, entry)
constexpr uint32_t kGroupLoadEntry = 0x0C0EC4C6;       // asset_group_load_entry(group, entry)
constexpr uint32_t kPalFlush = 0x0C025880;             // pal_flush()
constexpr uint32_t kDrawRemaining = 0x0C080FF0;        // the remaining-entrants number(count, x, y)

constexpr uint32_t kModeRecordPointer = 0x0C2DA628;    // word: mode record; s8 +2

// Match context.
constexpr uint32_t kContextMatch = 12;                 // word: match record; its s8 +10 is the side
constexpr uint32_t kMatchSide = 10;
constexpr uint32_t kContextClock = 52;                 // word: clock record
constexpr uint32_t kClockState = 8;                    // s16: the game state
constexpr uint32_t kClockFrames = 44;                  // word: frame counter

// Fields of the screen record.
constexpr uint32_t kState = 0, kEntrants = 1, kFirstRandom = 2, kChooser = 3;  // s8
constexpr uint32_t kCursorGroup = 4, kCursorItem = 5;  // s8
constexpr uint32_t kShownTeam = 8;                     // s8: team whose flag is loaded, -2 for none
constexpr uint32_t kGroupCount = 15;                   // s8
constexpr uint32_t kCells = 6064;                      // {s8 mark, s8 team} per entrant
constexpr uint32_t kTaken = 6238;                      // byte per team: 1 when taken

// Tables of the screen.
constexpr uint32_t kGroupLists = 0x0C25ABDC;           // per group, 11 bytes: s8 team count, then s8 team per item
constexpr uint32_t kGroupListBytes = 11;
constexpr uint32_t kTakenAtCursor = 0x0C12D838;        // s16 per team: row sprite, taken, under the cursor
constexpr uint32_t kTakenRow = 0x0C12D888;             // s16 per team: row sprite, taken
constexpr uint32_t kFreeRow = 0x0C12D8D8;              // s16 per team: row sprite, free
constexpr uint32_t kFreeAtCursor = 0x0C12D928;         // s16 per team: row sprite, free, under the cursor
constexpr uint32_t kCursorMarks = 0x0C12D978;          // s16 per entrant: entrant mark in the cursor row
constexpr uint32_t kMarks = 0x0C12D9C8;                // s16 per entrant: entrant mark
constexpr uint32_t kMarkCpuOffset = 78;                // the mark of an entrant that does not choose
constexpr uint32_t kGroupArrows = 0x0C12D792;          // per group: s16 left, s16 right arrow sprite (0: none)
constexpr uint32_t kGroupArrowPlaces = 0x0C12D7AC;     // per group: floats left x, y, right x, y
constexpr uint32_t kGroupTitles = 0x0C12D77A;          // s16 per group
constexpr uint32_t kGroupTabs = 0x0C12D786;            // s16 per group
constexpr uint32_t kGroupX6 = 0x0C12D820, kGroupX5 = 0x0C12D80C;  // float per group: x with 6 / 5 groups
constexpr uint32_t kTeamFlags = 0x0C12DA48;            // s8 per team: entry of asset group 29
constexpr uint32_t kPanelFrames = 0x0C12DA40;          // s16 x 4: the panel frame animation
constexpr uint32_t kTeamRegions = 0x0C17ADBE;          // 3 bytes per team: s8 first region, s8 second region
constexpr uint32_t kRegionWide = 0x0C12DAC8;           // word per region: non-zero for a wide name sprite
constexpr uint32_t kRegionNames = 0x0C12DA8E, kRegionSecondNames = 0x0C12DAAA;  // s16 per region
constexpr uint32_t kRegionLayers = 0x0C12DA70;         // s16 per region: layer sprite
constexpr uint32_t kDigits = 0x0C12D628;               // s16 per digit

constexpr int16_t kGameState2 = 2, kGameState3 = 3, kGameState5 = 5, kGameState7 = 7, kGameState8 = 8;
constexpr int8_t kChoosing = 3, kConfirmYes = 4, kConfirmNo = 5, kLeaving = 6, kDone = 7;
constexpr int32_t kTeam37 = 37, kTeam38 = 38, kTeam39 = 39;
constexpr int8_t kNoTeam = -2;
constexpr uint32_t kFlagGroup = 29;

constexpr float kDepth = 0x1.04d55p-9f;                // 0.00198999979 (0x3B026AA8)
constexpr float kCursorDepth = 0x1.042d88p-9f;         // 0.00198499952 (0x3B0216C4)
constexpr float kTabDepth = 0x1.057d14p-9f;            // 0.00199499959 (0x3B02BE8A)
constexpr float kPulseBase = 0x1.999998p-2f;           // 0.4 (0x3ECCCCCC)
constexpr float kBlinkPeriodShare = 0x1.333332p-1f;    // 0.6 (0x3F199999)
constexpr float kFirstLayerScale = 0x1.c71c70p-1f;     // 0.888888836 (0x3F638E38)
constexpr float kSecondLayerScale = 0x1.555554p-1f;    // 0.666666627 (0x3F2AAAAA)
constexpr float kOverviewAlpha = 0.5f;
constexpr float kMarkX = 120.0f, kCpuMarkX = 108.0f;

// r8..r13, fr12..fr15, pr, macl and 20 bytes of locals.
constexpr uint32_t kFrameBytes = 68;

int32_t byte_at(uint32_t record, uint32_t offset) { return load<int8_t>(record + offset); }
uint32_t word_index(int32_t index, uint32_t size) { return size * static_cast<uint32_t>(index); }
int32_t team_of(uint32_t record, int32_t entrant) { return load<int8_t>(record + kCells + word_index(entrant, 2) + 1); }
int16_t game_state(uint32_t context) { return load<int16_t>(load<uint32_t>(context + kContextClock) + kClockState); }
int32_t clock_frames(uint32_t context) { return load<int32_t>(load<uint32_t>(context + kContextClock) + kClockFrames); }
uint32_t sprite_at(uint32_t table, uint32_t offset) {
    return static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(table + offset)));
}
bool in_dialog(uint32_t record) {
    const int32_t state = byte_at(record, kState);
    return state == kLeaving || state == kConfirmYes || state == kConfirmNo;
}
bool hidden_team_taken(uint32_t record) { return load<uint8_t>(record + kTaken + kTeam39) != 0; }

uint32_t group_list(uint32_t record) {
    return kGroupLists + word_index(byte_at(record, kCursorGroup), kGroupListBytes);
}
int32_t group_size(uint32_t record) { return load<int8_t>(group_list(record)); }
// The team of item `item` of the cursor's group; team 38 shows as 39 once the hidden team is taken.
int32_t item_team(uint32_t record, int32_t item) {
    const int8_t team = load<int8_t>(group_list(record) + 1 + static_cast<uint32_t>(item));
    if (team == kTeam38 && hidden_team_taken(record)) return kTeam39;
    return team;
}

void draw(uint32_t sprite, float x, float y, float sx, float sy, float z, float alpha) {
    call_game<void>(kDrawSpriteAlpha, sprite, x, y, sx, sy, z, alpha);
}
void draw_unit(uint32_t sprite, float x, float y) { call_game<void>(kDrawUnitSprite, sprite, x, y, kDepth); }
uint32_t layer_sprite(uint32_t layer, uint32_t x, uint32_t y, uint32_t sprite) {
    return call_game<uint32_t>(kSpriteLayerAlloc, layer, x, y, sprite);
}
void scale_layer_sprite(uint32_t sprite, float scale) {
    if (sprite == 0) return;
    constexpr uint32_t kScaleX = 16, kScaleY = 20;
    store<float>(sprite + kScaleX, load<float>(sprite + kScaleX) * scale);
    store<float>(sprite + kScaleY, load<float>(sprite + kScaleY) * scale);
}

// A pulse between 0.4 and 1.0 with the frame counter: |((frames + 30) mod 60) - 30| / 50 + 0.4.
float pulse(uint32_t context) {
    const int32_t phase = game_mod(static_cast<int32_t>(static_cast<uint32_t>(clock_frames(context)) + 30u), 60);
    return std::fabs(static_cast<float>(phase - 30)) / 50.0f + kPulseBase;
}

// The y of the row of item `item`: 8 * (3 * item + 14).
float row_y(int32_t item) { return static_cast<float>(static_cast<int32_t>(word_index(item, 3) + 14) * 8); }

// In game state 5 with both entrants on the same team, the entrants' marks on that row blink in turn.
float blink_alpha(uint32_t context, int32_t entrant) {
    const int32_t phase = game_mod(clock_frames(context), 90) - 45;
    const float wave = std::fabs(static_cast<float>(phase)) / 75.0f + 0.0f;
    if (entrant == 0) return wave / kBlinkPeriodShare;
    return -(wave / kBlinkPeriodShare) + 1.0f;
}

// The marks of the entrants that have the team of row `item`.
void draw_entrant_marks(uint32_t record, uint32_t context, int32_t item, int32_t team) {
    const float y = row_y(item);
    const bool atCursor = byte_at(record, kCursorItem) == item;
    for (int32_t entrant = 0; entrant < byte_at(record, kEntrants); ++entrant) {
        const uint32_t marks = atCursor && !(byte_at(record, kState) > kChoosing) ? kCursorMarks : kMarks;
        const uint32_t entry = word_index(entrant, 2);
        if (game_state(context) == kGameState5 && byte_at(record, kState) > kChoosing &&
            team == team_of(record, entrant) && team_of(record, 0) == team_of(record, 1)) {
            const float alpha = blink_alpha(context, entrant);
            call_game<void>(kDrawSpriteScaled, sprite_at(kMarks, entry), kMarkX, y, kDepth, alpha);
            continue;
        }
        const bool sameTeam = team == team_of(record, entrant);
        const bool state5Cursor = game_state(context) == kGameState5 && byte_at(record, kCursorItem) == item &&
                                  team != kTeam38 && team != kTeam39;
        if (sameTeam && !state5Cursor) {
            if (entrant >= byte_at(record, kFirstRandom) || game_state(context) == kGameState8 ||
                (game_state(context) == kGameState7 && entrant == 1)) {
                draw_unit(sprite_at(marks, kMarkCpuOffset), kCpuMarkX, y);
                continue;
            }
            const bool second = (game_state(context) == kGameState7 ||
                                 load<int8_t>(load<uint32_t>(kModeRecordPointer) + 2) == 1) &&
                                load<int8_t>(load<uint32_t>(context + kContextMatch) + kMatchSide) == 1;
            draw_unit(sprite_at(marks, entry + (second ? 2 : 0)), kMarkX, y);
            continue;
        }
        // In game state 5 the second entrant's team also shows his mark while the two teams differ.
        if (game_state(context) == kGameState5 && team == team_of(record, 1) && byte_at(record, kState) > kChoosing &&
            team_of(record, 0) != team_of(record, 1)) {
            draw_unit(sprite_at(kMarks, 2), kMarkX, y);
        }
    }
}

// One row of the grid: the team's sprite (taken or free, under the cursor or not), the cursor's extras and the marks.
void draw_item_row(uint32_t record, uint32_t context, int32_t item) {
    const int32_t team = item_team(record, item);
    const uint32_t entry = word_index(team, 2);
    const bool atCursor = byte_at(record, kCursorItem) == item;
    uint32_t table;
    if (load<uint8_t>(record + kTaken + static_cast<uint32_t>(team)) != 0) {
        if (!atCursor) {
            table = kTakenRow;
        } else if (game_state(context) == kGameState5 && byte_at(record, kChooser) == 1 && team != kTeam38 &&
                   team != kTeam39) {
            table = kFreeAtCursor;   // the first entrant's team stays choosable for the second in game state 5
        } else {
            table = byte_at(record, kState) > kChoosing ? kTakenRow : kTakenAtCursor;
        }
    } else {
        table = atCursor ? kFreeAtCursor : kFreeRow;
    }
    layer_sprite(3, 3, word_index(item, 3) + 14, sprite_at(table, entry));

    if (byte_at(record, kCursorItem) == item) {
        if (team == kTeam39) draw_unit(21694, 448.0f, 96.0f);
        if (team == kTeam38) draw_unit(21696, 448.0f, 96.0f);
        if (team == kTeam37) draw_unit(21695, 296.0f, 176.0f);
        if (byte_at(record, kCursorItem) == item && !in_dialog(record)) {
            const float alpha = pulse(context);
            const float y = 24.0f * static_cast<float>(item) + 104.0f;
            draw(21605, 16.0f, y, 1.0f, 1.0f, kCursorDepth, alpha);
        }
    }
    draw_entrant_marks(record, context, item, team);
}

// The arrows to the neighbouring groups, where the group has them.
void draw_group_arrows(uint32_t record, uint32_t context) {
    const uint32_t arrows = kGroupArrows + word_index(byte_at(record, kCursorGroup), 4);
    if (load<uint16_t>(arrows) != 0) {
        const float alpha = pulse(context);
        const uint32_t place = kGroupArrowPlaces + word_index(byte_at(record, kCursorGroup), 16);
        draw(sprite_at(arrows, 0), load<float>(place), load<float>(place + 4), 1.0f, 1.0f, kDepth, alpha);
    }
    if (load<int16_t>(kGroupArrows + word_index(byte_at(record, kCursorGroup), 4) + 2) != 0) {
        const float alpha = pulse(context);
        const uint32_t place = kGroupArrowPlaces + word_index(byte_at(record, kCursorGroup), 16);
        const uint32_t sprite = sprite_at(kGroupArrows + word_index(byte_at(record, kCursorGroup), 4), 2);
        draw(sprite, load<float>(place + 8), load<float>(place + 12), 1.0f, 1.0f, kDepth, alpha);
    }
}

// Loads the flag of the team under the cursor when it changed (releasing the previous one).
void update_flag(uint32_t record, int32_t shownTeam) {
    if (byte_at(record, kShownTeam) == shownTeam) return;
    if (byte_at(record, kShownTeam) != kNoTeam) {
        const uint32_t previous = static_cast<uint32_t>(static_cast<int32_t>(
            load<int8_t>(kTeamFlags + static_cast<uint32_t>(byte_at(record, kShownTeam)))));
        call_game<void>(kGroupReleaseEntry, kFlagGroup, previous);
    }
    store<int8_t>(record + kShownTeam, static_cast<int8_t>(shownTeam));
    const uint32_t flagTeam = shownTeam == kTeam38 && hidden_team_taken(record)
                                  ? static_cast<uint32_t>(kTeam39)
                                  : static_cast<uint32_t>(byte_at(record, kShownTeam));
    call_game<void>(kGroupLoadEntry, kFlagGroup,
                    static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(kTeamFlags + flagTeam))));
    call_game<void>(kPalFlush);
}

// The panel of the team under the cursor: an animated frame (still in the dialog states), the team's two region
// names and layer sprites (fixed sprites for teams 37 to 39).
void draw_team_panel(uint32_t record, uint32_t context, int32_t shownTeam) {
    uint32_t frameSprite = 21699;
    if (!in_dialog(record)) {
        const int32_t step = game_mod(game_div(clock_frames(context), 7), 3) + 1;
        frameSprite = sprite_at(kPanelFrames, word_index(step, 2));
    }
    layer_sprite(3, 66, 6, frameSprite);
    layer_sprite(3, 65, 13, 21703);
    constexpr float kSecondY = 272.0f;
    if (shownTeam == kTeam38 || shownTeam == kTeam39 || shownTeam == kTeam37) {
        draw(21620, 500.0f, 184.0f, 1.0f, 1.0f, kDepth, 1.0f);
        draw(21621, 548.0f, 184.0f, 1.0f, 1.0f, kDepth, 1.0f);
        const auto special = [&] {
            if (shownTeam == kTeam37) return 21650u;
            return load<uint8_t>(record + kTaken + kTeam39) != 0 ? 21649u : 21651u;
        };
        scale_layer_sprite(layer_sprite(3, 65, 26, special()), kFirstLayerScale);
        draw(21635, 524.0f, kSecondY, 1.0f, 1.0f, kDepth, 1.0f);
        scale_layer_sprite(layer_sprite(3, 66, 36, special()), kSecondLayerScale);
        return;
    }
    const uint32_t regions = kTeamRegions + word_index(shownTeam, 3);
    const int32_t first = load<int8_t>(regions), second = load<int8_t>(regions + 1);
    const uint32_t firstName = sprite_at(kRegionNames, word_index(first, 2));
    if (load<uint32_t>(kRegionWide + word_index(first, 4)) != 0) {
        draw(firstName, 528.0f, 176.0f, 1.0f, 1.0f, kDepth, 1.0f);
        draw(21619, 496.0f, 192.0f, 1.0f, 1.0f, kDepth, 1.0f);
    } else {
        draw(firstName, 528.0f, 176.0f, 1.0f, 1.0f, kDepth, 1.0f);
        draw(21621, 520.0f, 192.0f, 1.0f, 1.0f, kDepth, 1.0f);
    }
    scale_layer_sprite(layer_sprite(3, 65, 26, sprite_at(kRegionLayers, word_index(first, 2))), kFirstLayerScale);
    const float secondX = load<uint32_t>(kRegionWide + word_index(second, 4)) != 0 ? 520.0f : 528.0f;
    draw(sprite_at(kRegionSecondNames, word_index(second, 2)), secondX, kSecondY, 1.0f, 1.0f, kDepth, 1.0f);
    scale_layer_sprite(layer_sprite(3, 66, 36, sprite_at(kRegionLayers, word_index(second, 2))), kSecondLayerScale);
}

uint32_t group_x_table(uint32_t record) { return byte_at(record, kGroupCount) == 6 ? kGroupX6 : kGroupX5; }

// "Entrant n" (n counted from 1, one more for the second side's controller), or a fixed caption once the players
// have chosen.
void draw_chooser_counter(uint32_t record, uint32_t context) {
    const int16_t state = game_state(context);
    bool caption = state == kGameState8 || (state == kGameState7 && byte_at(record, kChooser) > 0);
    if (!caption && byte_at(record, kChooser) >= byte_at(record, kFirstRandom) &&
        !(byte_at(record, kFirstRandom) >= byte_at(record, kEntrants))) {
        caption = state == kGameState3 || state == kGameState2;
    }
    if (caption) {
        layer_sprite(1, 54, 6, 21581);
        return;
    }
    int32_t number = in_dialog(record) ? byte_at(record, kChooser) : byte_at(record, kChooser) + 1;
    if ((game_state(context) == kGameState7 || load<int8_t>(load<uint32_t>(kModeRecordPointer) + 2) == 1) &&
        load<int8_t>(load<uint32_t>(context + kContextMatch) + kMatchSide) == 1) {
        ++number;
    }
    if (number > 9) layer_sprite(1, 54, 6, sprite_at(kDigits, word_index(game_div(number, 10), 2)));
    layer_sprite(1, 57, 6, sprite_at(kDigits, word_index(game_mod(number, 10), 2)));
    layer_sprite(1, 60, 6, 21582);
}

// Outside the choosing states: the teams of the group dimmed, and the help sprites.
void draw_overview(uint32_t record) {
    for (int32_t item = 0; item < group_size(record); ++item) {
        const uint32_t sprite = sprite_at(kFreeRow, word_index(item_team(record, item), 2));
        call_game<void>(kDrawSpriteScaled, sprite, 24.0f, row_y(item), kDepth, kOverviewAlpha);
    }
    draw(21668, 520.0f, 104.0f, 1.0f, 1.0f, kDepth, 1.0f);
    draw(21667, 520.0f, 208.0f, kFirstLayerScale, kFirstLayerScale, kDepth, 1.0f);
    draw(21667, 528.0f, 288.0f, kSecondLayerScale, kSecondLayerScale, kDepth, 1.0f);
    draw(21666, 528.0f, 48.0f, 1.0f, 1.0f, kDepth, 1.0f);
}

// Draws everything up to the remaining-entrants numbers; true when the second of them is still due (the original
// draws it with a tail jump after popping its frame).
bool draw_grid(uint32_t record, uint32_t context) {
    const GuestFrame frame(kFrameBytes);
    const int32_t screen = byte_at(record, kState);
    if (screen == kChoosing || screen == kLeaving || screen == kConfirmYes || screen == kConfirmNo) {
        int32_t shownTeam = load<int8_t>(group_list(record) + 1 + static_cast<uint32_t>(byte_at(record, kCursorItem)));
        if (in_dialog(record)) shownTeam = byte_at(record, kShownTeam);
        for (int32_t item = 0; item < group_size(record); ++item) draw_item_row(record, context, item);
        if (!in_dialog(record)) draw_group_arrows(record, context);
        update_flag(record, shownTeam);
        draw_team_panel(record, context, shownTeam);
        const uint32_t groupOffset = word_index(byte_at(record, kCursorGroup), 4);
        const float titleX = load<float>(group_x_table(record) + groupOffset);
        draw(sprite_at(kGroupTitles, word_index(byte_at(record, kCursorGroup), 2)), titleX, 368.0f, 1.0f, 1.0f, kDepth,
             1.0f);
        draw_chooser_counter(record, context);
    } else {
        draw_overview(record);
    }
    for (int32_t group = 0; group < byte_at(record, kGroupCount); ++group) {
        const float x = load<float>(group_x_table(record) + word_index(group, 4));
        draw(sprite_at(kGroupTabs, word_index(group, 2)), x, 368.0f, 1.0f, 1.0f, kTabDepth, 1.0f);
    }

    const int32_t state = byte_at(record, kState);
    if (!(state >= kChoosing) || state >= kDone) return false;
    if (game_state(context) != kGameState3 && game_state(context) != kGameState2) return false;
    if (byte_at(record, kFirstRandom) >= byte_at(record, kEntrants)) return false;
    if (!(byte_at(record, kChooser) >= byte_at(record, kFirstRandom))) return false;
    draw_unit(21663, 244.0f, 328.0f);
    draw_unit(21665, 340.0f, 328.0f);
    const int32_t left = byte_at(record, kState) >= kConfirmYes
                             ? 0
                             : byte_at(record, kEntrants) - byte_at(record, kChooser);
    call_game<void>(kDrawRemaining, static_cast<uint32_t>(left), 316.0f, 328.0f);
    return true;
}

}  // namespace

// team_select_grid_step @0C08104E(record): draws the team grid (see above). In game states 2 and 3, once the players
// have chosen and while the screen state is 3..6, the entrants left to choose (0 in the dialog states) and the
// entrants without a player are drawn as numbers, the second with a tail jump.
void team_select_grid_step(uint32_t record, ContextPointer context) {
    if (!draw_grid(record, context.address)) return;
    const int32_t withoutPlayer = byte_at(record, kEntrants) - byte_at(record, kFirstRandom);
    tail_call_game<void>(kDrawRemaining, static_cast<uint32_t>(withoutPlayer), 380.0f, 328.0f);
}

}  // namespace vs2::game::competition

VS2_GAME_FUNCTION(0x0C08104E, team_select_grid_step, game::competition::team_select_grid_step)