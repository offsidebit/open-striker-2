// The penalty shootout's score panel: one row per team with the team's name sprite, a stretched filler and an end
// piece, then the kick marks of both teams (pk_shootout_draw_marks, see match/penalty_shootout.cpp).
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "gfx/vector_unit.h"
#include "player/context.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kModeSettingA = 0x0C1130EE;     // match_mode_setting_column3() -> the current match mode's setting
constexpr uint32_t kScreenWord = 0x0C122514;       // gd_status_first_word_get() -> the panel's top
constexpr uint32_t kSpriteAlloc = 0x0C122798;      // sprite_layer_alloc(layer, x, y, frame) -> sprite or 0
constexpr uint32_t kDrawMarks = 0x0C0F4C46;        // pk_shootout_draw_marks(team, index, 0)

constexpr uint32_t kKicksPerSetting = 0x0C16DC48;  // u32 per setting: kicks per team, 12345 for open-ended
constexpr uint32_t kOpenEnded = 12345;
constexpr int32_t kOpenEndedKicks = 5;
constexpr uint32_t kLayout = 0x0C1A2A98;           // 6 bytes per sprite frame: +4 width, +5 height
constexpr uint32_t kLayoutBytes = 6;
constexpr uint32_t kLayoutWidth = 4, kLayoutHeight = 5;
constexpr uint32_t kFrameNumberMask = 0xFFFFBFFF;  // a sprite id without its 0x4000 bit is its layout index
constexpr uint32_t kTeamNameFrames = 0x0C199F28;   // s16 sprite frame per team code
constexpr uint32_t kAltCodeFlag = 0x0C2855CC;      // word: 0 picks code 38, else 39
constexpr int32_t kAltCodeOff = 38, kAltCodeOn = 39;

constexpr uint32_t kMarkFrame = 3125;              // its width spaces the marks
constexpr uint32_t kRowFrame = 1098;               // its height spaces the rows
constexpr uint32_t kFillerFrame = 3123;            // its width is the filler's unit
constexpr uint32_t kFillerSprite = 19507, kEndSprite = 19510;
constexpr int32_t kLayer = 3;
constexpr int32_t kRowWidth = 56;
constexpr int32_t kNameField = 23;                 // the name and the filler together
constexpr uint32_t kTopMargin = 12;
constexpr uint32_t kSpriteScaleX = 16;             // float of a placed sprite

constexpr uint32_t kCtxClockRecord = 0x34;         // context: record whose s16 +8 is non-zero while it runs
constexpr uint32_t kClockTick = 8;
constexpr uint32_t kOptionsSide = 35;              // u8 of the options record: the side with the alternative code
constexpr uint32_t kOptionsSideCodes = 36 + 8;     // s8 team code of each side, 36 bytes apart
constexpr uint32_t kSideCodeStride = 36;

constexpr uint32_t kFrameBytes = 48;               // r8..r13, pr, macl and 16 bytes of locals
constexpr uint32_t kLocalRowLayout = 0, kLocalFillerLayout = 4, kLocalNameEntry = 8, kLocalLeft = 12;

}  // namespace

// pk_shootout_draw_panel @0C0F4A92: places the shootout panel on sprite layer 3. The row is 56 wide, centred for
// the number of kicks per team (3, 4, or 5 marks - the open-ended shootout counts as 5). For each team: its name
// sprite (code 38/39 while the clock record runs and the options name this side, else the side's code), then,
// when the name is narrower than 23, sprite 19507 stretched by the difference, and, unless wider, the end sprite
// 19510. Rows are sprite 1098's height apart below the screen word plus 12. Then both teams' marks for every kick.
// The register moves are single moves only with FPSCR.SZ = 0 (the entry mode was never audited); MACL is saved and
// restored around the products, as the original does.
void shootout_draw_panel(ContextPointer context) {
    gfx::vector_unit::require_single_moves("pk_shootout_draw_panel entered with FPSCR.SZ=1");
    const SavedMacl savedMacl;
    const GuestFrame frame(kFrameBytes);
    const uint32_t setting = call_game<uint32_t>(kModeSettingA) & 0xFF;
    const uint32_t perTeam = load<uint32_t>(kKicksPerSetting + 4 * setting);
    const int32_t kicks = perTeam == kOpenEnded ? kOpenEndedKicks : static_cast<int32_t>(perTeam);
    const int32_t markWidth = load<uint8_t>(kLayout + kLayoutBytes * kMarkFrame + kLayoutWidth);
    const int32_t marks = kicks == 3 ? 3 : (kicks == 4 ? 4 : 5);
    store<uint32_t>(frame[kLocalLeft], static_cast<uint32_t>((kRowWidth - marks * markWidth) / 2));
    store<uint32_t>(frame[kLocalRowLayout], kLayout + kLayoutBytes * kRowFrame);
    store<uint32_t>(frame[kLocalFillerLayout], kLayout + kLayoutBytes * kFillerFrame);

    for (uint32_t side = 0; static_cast<int32_t>(side) <= 1; ++side) {
        uint32_t x = load<uint32_t>(frame[kLocalLeft]);
        const uint32_t rowHeight = load<uint8_t>(load<uint32_t>(frame[kLocalRowLayout]) + kLayoutHeight);
        const uint32_t rowOffset = multiply_32(rowHeight, side);
        const uint32_t y = rowOffset + call_game<uint32_t>(kScreenWord) + kTopMargin;

        int32_t code;
        const uint32_t options = context_word(context, kCtxOptions);
        if (load<int16_t>(context_word(context, kCtxClockRecord) + kClockTick) != 0 &&
            load<uint8_t>(options + kOptionsSide) == side) {
            code = load<uint32_t>(kAltCodeFlag) == 0 ? kAltCodeOff : kAltCodeOn;
        } else {
            code = load<int8_t>(context_word(context, kCtxOptions) + kOptionsSideCodes + kSideCodeStride * side);
        }
        const uint32_t nameEntry = kTeamNameFrames + 2 * static_cast<uint32_t>(code);
        store<uint32_t>(frame[kLocalNameEntry], nameEntry);
        call_game<uint32_t>(kSpriteAlloc, kLayer, x, y, static_cast<uint32_t>(load<int16_t>(nameEntry)));

        const uint32_t nameFrame = load<uint16_t>(load<uint32_t>(frame[kLocalNameEntry])) & kFrameNumberMask;
        const uint32_t nameWidth = load<uint8_t>(kLayout + kLayoutWidth + kLayoutBytes * nameFrame);
        const int32_t gap = kNameField - static_cast<int32_t>(nameWidth);
        x += nameWidth;
        if (gap > 0) {
            const uint32_t filler = call_game<uint32_t>(kSpriteAlloc, kLayer, x, y, kFillerSprite);
            if (filler != 0) {
                store<float>(filler + kSpriteScaleX, load<float>(filler + kSpriteScaleX) * static_cast<float>(gap));
            }
            const uint32_t fillerWidth = load<uint8_t>(load<uint32_t>(frame[kLocalFillerLayout]) + kLayoutWidth);
            x += multiply_32(static_cast<uint32_t>(gap), fillerWidth);
        }
        if (gap >= 0) call_game<uint32_t>(kSpriteAlloc, kLayer, x, y, kEndSprite);
    }

    for (int32_t index = 0; index < kicks; ++index) {
        call_game<void>(kDrawMarks, 0, index, 0);
        call_game<void>(kDrawMarks, 1, index, 0);
    }
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0F4A92, pk_shootout_draw_panel, game::player::shootout_draw_panel)
