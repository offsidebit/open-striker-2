// The bracket screen's step 1 (bracket_screen_run continues here with a jump): the panel that announces the match
// about to be played. Over the record's frame counter (+8): frames 0..19 slide the selection panel and the "next
// match" marker in from the right while the backdrop fades in; frame 20 plays the round's sound; frames 20..80 hold
// the panel with the round's title fading in over the marker after frame 40, and wait for button 4 (which jumps the
// counter to 81); frames 81..100 slide the panel and the round title out. The step reports 1 once the counter has
// passed 100. The record is the slot record of bracket_screen.cpp.
#include "abi.h"
#include "guest.h"

namespace vs2::game::competition {
namespace {

constexpr uint32_t kReadPairs = 0x0C086AE4;  // competition_read_slot_pairs(record, first, second, fallbackSecond)
constexpr uint32_t kSideControllerClass = 0x0C085CD8;  // side_controller_class(side)
constexpr uint32_t kAssignMatchSides = 0x0C085898;  // competition_assign_match_sides(first cell, second cell)
constexpr uint32_t kDrawBracket = 0x0C086DBC;  // bracket_screen_draw(record)
constexpr uint32_t kPlayRoundSound = 0x0C116052;  // snd_play_se_command_3(sound)
constexpr uint32_t kButton4Free = 0x0C1157E0;  // input_button_4_free(side)
constexpr uint32_t kPlaySound = 0x0C11603E;  // snd_play_se_command_2(sound)
constexpr uint32_t kDrawSpriteAlpha = 0x0C0ECE54;  // hud_draw_sprite_alpha(asset, x, y, sx, sy, depth, alpha)
constexpr uint32_t kDrawSideRows = 0x0C0E97EE;  // hud_draw_side_rows_styled(x, a, b, style)
constexpr uint32_t kDrawSelectionPanel = 0x0C08796C;  // competition_draw_selection_panel(step)

// The record.
constexpr uint32_t kRound = 3, kButtonNotAlone = 6, kFrame = 8;
constexpr int32_t kThirdPlaceRound = 3;

// The match context and the session record.
constexpr uint32_t kControlRecord = 12, kControlSide = 10;
constexpr uint32_t kPadPressed = 0x44, kPadHeld = 0x3C;
constexpr uint32_t kButton4 = 0x4, kBlockingButtons = 1795;  // 0x703
constexpr uint32_t kSessionRecordPointer = 0x0C2DA628;
constexpr uint32_t kSessionMode = 2, kSessionTeams = 1;  // signed bytes
constexpr int32_t kSharedMode = 1, kSharedSide = 2;  // above that mode the screen reads side 2
constexpr int32_t kFourTeams = 4, kEightTeams = 8;

// Per round: the sound (a word) and the title sprite (a halfword).
constexpr uint32_t kRoundSounds = 0x0C12E3F8, kRoundTitles = 0x0C12E3EC;
constexpr uint32_t kCloseSoundA = 286, kCloseSoundB = 285;

// The frames.
constexpr int16_t kSoundFrame = 20, kHoldStart = 20, kHoldEnd = 80, kTitleFadeStart = 40, kSlideOutEnd = 80;
constexpr int16_t kSkippedFrame = 81, kLastFrame = 100;
constexpr int16_t kBackdropFadeOutStart = 60;
constexpr float kFadeFrames = 40.0f;

// The sprites.
constexpr uint32_t kBackdropSprite = 17856, kMarkerSprite = 21720;
constexpr float kBackdropX = -8.0f, kBackdropY = -8.0f, kBackdropScaleX = 82.0f, kBackdropScaleY = 62.0f;
constexpr float kBackdropAlpha = 0.5f;
constexpr float kBackdropDepth = 0x1.02ddfcp-9f;  // 0.001975 (0x3B016EFE)
constexpr float kSpriteDepth = 0x1.023638p-9f;  // 0.00197 (0x3B011B1C)
constexpr float kMarkerX = 248.0f, kTitleX = 228.0f, kThirdPlaceTitleX = 212.0f, kSpriteY = 136.0f;
constexpr float kSlideStep = 32.0f;  // x per frame of the slides
constexpr uint32_t kRowsX = 16, kRowsSlideStep = 4, kRowsA = 25, kRowsB = 37, kRowsStyle = 2;

// r8..r13, fr12..fr15, the return address and 12 bytes: the first team's pair at +8, the second's at +4 and the
// title's opacity at +0.
constexpr uint32_t kFrameBytes = 56;
constexpr uint32_t kTitleAlpha = 0, kSecondPair = 4, kFirstPair = 8;

int32_t s8(uint32_t address) { return load<int8_t>(address); }
int32_t frame_counter(uint32_t record) { return load<int16_t>(record + kFrame); }

// The first round of a smaller competition (the semi-finals of four teams, the quarter-finals of eight) uses the
// sound and title of the first round of sixteen.
bool opening_round(uint32_t record) {
    const int32_t teams = s8(load<uint32_t>(kSessionRecordPointer) + kSessionTeams);
    return (teams == kFourTeams && s8(record + kRound) == 2) || (teams == kEightTeams && s8(record + kRound) == 1);
}

uint32_t round_entry(uint32_t record, bool opening, uint32_t entryBytes) {
    return opening ? 0 : entryBytes * static_cast<uint32_t>(s8(record + kRound));
}

uint32_t round_title(uint32_t record, bool opening) {
    return static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(kRoundTitles + round_entry(record, opening, 2))));
}

float title_x(uint32_t record, bool opening) {
    return !opening && s8(record + kRound) == kThirdPlaceRound ? kThirdPlaceTitleX : kTitleX;
}

void draw_sprite(uint32_t asset, float x, float y, float scaleX, float scaleY, float depth, float alpha) {
    call_game(kDrawSpriteAlpha, asset, x, y, scaleX, scaleY, depth, alpha);
}

void draw_backdrop(float alpha) {
    draw_sprite(kBackdropSprite, kBackdropX, kBackdropY, kBackdropScaleX, kBackdropScaleY, kBackdropDepth, alpha);
}

void draw_side_rows(uint32_t x) { call_game(kDrawSideRows, x, kRowsA, kRowsB, kRowsStyle); }

// Frames 20..80: waits for button 4 and holds the panel, the marker fading out and the round title in after frame 40.
void hold_panel(uint32_t record, uint32_t side, const GuestFrame& frame, ContextPointer context) {
    if (call_game<uint32_t>(kButton4Free, side) != 0) {
        call_game(kPlaySound, kCloseSoundA);
        call_game(kPlaySound, kCloseSoundB);
        const bool alone = (load<uint32_t>(context.address + kPadPressed) & kButton4) != 0 &&
                           (load<uint32_t>(context.address + kPadHeld) & kBlockingButtons) == 0;
        store<int8_t>(record + kButtonNotAlone, alone ? 0 : 1);
        store<int16_t>(record + kFrame, kSkippedFrame);
    }
    const float titleAlpha = frame_counter(record) > kTitleFadeStart
                                 ? static_cast<float>(frame_counter(record) - kTitleFadeStart) / kFadeFrames
                                 : 0.0f;
    store<float>(frame[kTitleAlpha], titleAlpha);
    draw_sprite(kMarkerSprite, kMarkerX, kSpriteY, 1.0f, 1.0f, kSpriteDepth, 1.0f - titleAlpha);
    const bool opening = opening_round(record);
    draw_sprite(round_title(record, opening), title_x(record, opening), kSpriteY, 1.0f, 1.0f, kSpriteDepth,
                load<float>(frame[kTitleAlpha]));
    draw_backdrop(kBackdropAlpha);
    draw_side_rows(kRowsX);
    call_game(kDrawSelectionPanel, 0);
}

// Frames 0..19: the panel and the marker slide in, 32 units a frame, while the backdrop fades in.
void slide_in(uint32_t record) {
    draw_side_rows(kRowsSlideStep * static_cast<uint32_t>(kHoldStart - frame_counter(record)) + kRowsX);
    call_game(kDrawSelectionPanel, kHoldStart - frame_counter(record));
    draw_backdrop(static_cast<float>(frame_counter(record)) / kFadeFrames);
    const float x = kSlideStep * static_cast<float>(kHoldStart - frame_counter(record)) + kMarkerX;
    draw_sprite(kMarkerSprite, x, kSpriteY, 1.0f, 1.0f, kSpriteDepth, 1.0f);
}

// Frames 81..100: the panel and the round title slide out while the backdrop's opacity keeps rising.
void slide_out(uint32_t record) {
    draw_side_rows(kRowsSlideStep * static_cast<uint32_t>(kSlideOutEnd - frame_counter(record)) + kRowsX);
    call_game(kDrawSelectionPanel, kSlideOutEnd - frame_counter(record));
    draw_backdrop(static_cast<float>(frame_counter(record) - kBackdropFadeOutStart) / kFadeFrames);
    const bool opening = opening_round(record);
    const uint32_t title = round_title(record, opening);
    const float x = kSlideStep * static_cast<float>(kSlideOutEnd - frame_counter(record)) + title_x(record, opening);
    draw_sprite(title, x, kSpriteY, 1.0f, 1.0f, kSpriteDepth, 1.0f);
}

}  // namespace

// bracket_screen_select_panel @0C087A14(record, _, _, fallbackSecond): one frame of the match panel (see above). It
// reads the teams of the match being played (competition_read_slot_pairs, which gets the caller's r7: on the jump
// from bracket_screen_run that is what hud_place_panel_cells left there), gives them their sides
// (competition_assign_match_sides) and draws the bracket before the panel. Returns 1 once the frame counter has
// passed 100, else 0.
int32_t bracket_match_panel_step(uint32_t record, uint32_t /*unused*/, uint32_t /*unused*/, uint32_t fallbackSecond,
                                 ContextPointer context) {
    const SavedCalleeSavedFloats savedFloats;  // the original saves and restores fr12..fr15
    const GuestFrame frame(kFrameBytes);
    int32_t side = s8(load<uint32_t>(context.address + kControlRecord) + kControlSide);
    call_game(kReadPairs, record, frame[kFirstPair], frame[kSecondPair], fallbackSecond);
    if (s8(load<uint32_t>(kSessionRecordPointer) + kSessionMode) > kSharedMode) side = kSharedSide;
    const uint32_t pad = static_cast<uint32_t>(side);
    call_game(kSideControllerClass, pad);
    call_game(kAssignMatchSides, frame[kFirstPair], frame[kSecondPair]);
    call_game(kDrawBracket, record);
    if (frame_counter(record) == kSoundFrame) {
        call_game(kPlayRoundSound, load<uint32_t>(kRoundSounds + round_entry(record, opening_round(record), 4)));
    }

    const int32_t counter = frame_counter(record);
    if (counter >= kHoldStart && counter <= kHoldEnd) {
        hold_panel(record, pad, frame, context);
        if (frame_counter(record) < kHoldEnd) {
            store<int16_t>(record + kFrame, static_cast<int16_t>(frame_counter(record) + 1));
        }
    } else {
        if (frame_counter(record) < kHoldStart)
            slide_in(record);
        else
            slide_out(record);
        store<int16_t>(record + kFrame, static_cast<int16_t>(frame_counter(record) + 1));
    }
    return frame_counter(record) > kLastFrame ? 1 : 0;
}

}  // namespace vs2::game::competition

VS2_GAME_FUNCTION(0x0C087A14, bracket_screen_select_panel, game::competition::bracket_match_panel_step)
