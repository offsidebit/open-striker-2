// The match intro screen: one frame of the screen shown before a match. It hands the two sides their cells (the
// cell of the side opposite the match record's side byte carries the 'p' mark), draws the panel, the title of the
// screen's mode and both sides' rows, zooms in a banner and, at the end, fades out. The screen's frame counter
// (byte +7) stops at 30 until the side's controller confirms.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "gfx/vector_unit.h"
#include "libc/runtime.h"

namespace vs2::game::competition {
namespace {

constexpr uint32_t kSideControllerClass = 0x0C085CD8;  // side_controller_class(side)
constexpr uint32_t kAssignMatchSides = 0x0C085898;     // assign_match_sides(first cell, second cell)
constexpr uint32_t kClearLayerFlags = 0x0C122CC0;      // sprite_layer_clear_flags_all()
constexpr uint32_t kPlacePanelCells = 0x0C0ECB9C;      // hud_place_panel_cells(layer)
constexpr uint32_t kDrawUnitSprite = 0x0C0ED110;       // hud_draw_unit_sprite(asset, x, y, z)
constexpr uint32_t kDrawSideRows = 0x0C0E97EE;         // hud_draw_side_rows_styled(x, y, step, style)
constexpr uint32_t kDrawSpriteScaled = 0x0C0ED124;     // hud_draw_sprite_scaled(asset, x, y, z, alpha)
constexpr uint32_t kDrawSpriteAlpha = 0x0C0ECE54;      // hud_draw_sprite_alpha(asset, x, y, sx, sy, z, alpha)
constexpr uint32_t kPlaySound = 0x0C11603E;            // snd_play_se_a(sound)

constexpr uint32_t kTitleX = 0x0C12DD54;               // s16 per mode: x of the mode title
constexpr uint32_t kTitleSprite = 0x0C12DDAE;          // s16 per mode: sprite of the mode title

// Fields of the screen record.
constexpr uint32_t kScreenMode = 0;                    // s8: selects the title, and the team code of the 'p' cell
constexpr uint32_t kScreenTeam = 1;                    // byte: team code of the side's own cell
constexpr uint32_t kScreenModeTeams = 2;               // bytes per mode: team code of the 'p' cell
constexpr uint32_t kScreenFrame = 7;                   // s8: frame counter
constexpr uint32_t kScreenAltTitle = 12;               // word: non-zero shows the alternative title in mode 4

// Match context.
constexpr uint32_t kContextMatch = 12;                 // word: match record; its s8 +10 is the side
constexpr uint32_t kMatchSide = 10;
constexpr uint32_t kContextHeld = 60;                  // word: buttons held, 16 bits per side
constexpr uint32_t kContextPressed = 68;               // word: buttons pressed this frame, 16 bits per side

constexpr uint8_t kMarkPlayer = 112;                   // 'p'
constexpr uint32_t kPanelLayer = 4;
constexpr float kDepth = 0x1.0385c4p-9f;               // 0.00197999971 (0x3B01C2E2)
constexpr float kTitleY = 80.0f;
constexpr int8_t kAltTitleMode = 4;
constexpr uint32_t kAltTitleSprite = 20853;
constexpr float kAltTitleX = 220.0f;

constexpr int32_t kRowsBase = 30, kRowsScale = 4, kRowsOffset = 16;  // rows x = (30 - frame) * 4 + 16
constexpr uint32_t kRowsY = 24, kRowsStep = 40, kRowsStyle = 2;

constexpr uint32_t kBannerSprite = 20854;
constexpr float kBannerX = 288.0f, kBannerY = 264.0f;
constexpr int32_t kBannerFrom = 20, kBannerFull = 24, kBannerShrinkBase = 23;
constexpr float kBannerGrow = 0x1.51eb84p-2f;          // 0.329999983 (0x3EA8F5C2) per frame after 20
constexpr float kBannerShrink = 0x1.47ae14p-4f;        // 0.08 (0x3DA3D70A) per frame after 23
constexpr float kBannerMin = 0x1.333332p-1f;           // 0.599999964 (0x3F199999)

constexpr uint32_t kFadeSprite = 17856;
constexpr float kFadeOrigin = -8.0f;
constexpr float kFadeWidth = 82.0f, kFadeHeight = 62.0f;
constexpr float kFadeDepth = 0x1.00e6aep-9f;           // 0.00195999979 (0x3B007357)
constexpr float kFadeFrames = 20.0f;

constexpr int32_t kWaitFrame = 30, kLastFrame = 51;
constexpr uint32_t kConfirmButton = 4;                 // pressed bit that confirms ...
constexpr uint32_t kBlockingButtons = 1795;            // ... while none of these (0x703) is held
constexpr uint32_t kSoundConfirmA = 286, kSoundConfirmB = 285;

// Locals of the original's frame (r11..r13, fr14, fr15, pr and 8 bytes): the two side cells.
constexpr uint32_t kFrameBytes = 32;
constexpr uint32_t kCells = 4;

}  // namespace

// match_intro_screen_step @0C085E68(screen): returns 1 once the frame counter has passed 51, else 0.
// Frames 21..23 grow the banner's alpha by 0.33 a frame, from 24 on it shrinks by 0.08 a frame down to 0.6; after
// frame 30 the fade sprite's alpha is (frame - 30) / 20. At frame 30 the counter only moves on (to 31, with two
// sounds) when the side's controller has pressed button 4 with none of 0x703 held; before and after, it counts up.
// Every float move of the original is a single move (it is not in the FPU-mode audit; the check catches a caller
// entering with paired moves).
int32_t match_intro_screen_step(uint32_t screen, ContextPointer context) {
    gfx::vector_unit::require_single_moves("match_intro_screen_step");
    const GuestFrame frame(kFrameBytes);
    const uint32_t ctx = context.address;
    const int32_t side = load<int8_t>(load<uint32_t>(ctx + kContextMatch) + kMatchSide);
    const int32_t opponent = side ^ 1;
    call_game<void>(kSideControllerClass, static_cast<uint32_t>(side));

    const uint32_t cells = frame[kCells];
    const uint32_t ownCell = cells + 2 * static_cast<uint32_t>(side);
    store<uint8_t>(ownCell, 0);
    store<uint8_t>(ownCell + 1, load<uint8_t>(screen + kScreenTeam));
    const uint32_t opponentCell = cells + 2 * static_cast<uint32_t>(opponent);
    store<uint8_t>(opponentCell, kMarkPlayer);
    const int32_t mode = load<int8_t>(screen + kScreenMode);
    store<uint8_t>(opponentCell + 1, load<uint8_t>(screen + kScreenModeTeams + static_cast<uint32_t>(mode)));
    call_game<void>(kAssignMatchSides, cells, cells + 2);
    call_game<void>(kClearLayerFlags);
    call_game<void>(kPlacePanelCells, kPanelLayer);

    if (load<int8_t>(screen + kScreenMode) == kAltTitleMode && load<uint32_t>(screen + kScreenAltTitle) != 0) {
        call_game<void>(kDrawUnitSprite, kAltTitleSprite, kAltTitleX, kTitleY, kDepth);
    } else {
        const uint32_t entry = 2 * static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(screen + kScreenMode)));
        const float x = static_cast<float>(load<int16_t>(kTitleX + entry));
        const uint32_t sprite = static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(kTitleSprite + entry)));
        call_game<void>(kDrawUnitSprite, sprite, x, kTitleY, kDepth);
    }
    const int32_t rowsFrame = load<int8_t>(screen + kScreenFrame);
    const uint32_t rowsX = static_cast<uint32_t>(kRowsBase - rowsFrame) * kRowsScale + kRowsOffset;
    call_game<void>(kDrawSideRows, rowsX, kRowsY, kRowsStep, kRowsStyle);

    if (load<int8_t>(screen + kScreenFrame) > kBannerFrom) {
        const int32_t bannerFrame = load<int8_t>(screen + kScreenFrame);
        float alpha;
        if (bannerFrame >= kBannerFull) {
            alpha = -(static_cast<float>(bannerFrame - kBannerShrinkBase) * kBannerShrink) + 1.0f;
            if (kBannerMin > alpha) alpha = kBannerMin;
        } else {
            alpha = static_cast<float>(load<int8_t>(screen + kScreenFrame) - kBannerFrom) * kBannerGrow;
        }
        call_game<void>(kDrawSpriteScaled, kBannerSprite, kBannerX, kBannerY, kDepth, alpha);
    }
    if (load<int8_t>(screen + kScreenFrame) > kWaitFrame) {
        const float alpha = static_cast<float>(load<int8_t>(screen + kScreenFrame) - kWaitFrame) / kFadeFrames;
        call_game<void>(kDrawSpriteAlpha, kFadeSprite, kFadeOrigin, kFadeOrigin, kFadeWidth, kFadeHeight,
                        kFadeDepth, alpha);
    }

    const int8_t counter = load<int8_t>(screen + kScreenFrame);
    if (counter == kWaitFrame) {
        const uint32_t shift = 16 * static_cast<uint32_t>(static_cast<int32_t>(
                                        load<int8_t>(load<uint32_t>(ctx + kContextMatch) + kMatchSide)));
        if ((load<uint32_t>(ctx + kContextPressed) & logical_shift(kConfirmButton, shift)) == 0) return 0;
        if ((load<uint32_t>(ctx + kContextHeld) & logical_shift(kBlockingButtons, shift)) != 0) return 0;
        call_game<void>(kPlaySound, kSoundConfirmA);
        call_game<void>(kPlaySound, kSoundConfirmB);
        store<uint8_t>(screen + kScreenFrame, static_cast<uint8_t>(kWaitFrame + 1));
        return 0;
    }
    store<uint8_t>(screen + kScreenFrame, static_cast<uint8_t>(counter + 1));
    return load<int8_t>(screen + kScreenFrame) > kLastFrame ? 1 : 0;
}

}  // namespace vs2::game::competition

VS2_GAME_FUNCTION(0x0C085E68, match_intro_screen_step, game::competition::match_intro_screen_step)