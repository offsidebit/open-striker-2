// The rating screen that closes a run of matches: one side's totals over the rows of the team statistics table
// played so far, a grade stamped onto the screen, and a remark on the side's weakest figure.
//
// The screen record the caller passes (at 0C2E48F4) holds, as signed bytes, the last row played (+0), the team
// (+1), the screen's frame counter (+7) and the competition mode (+8); +12 is a word of save-flag bits the run earns.
// The grade comes from the level meter (hud_compute_meter_level, 0 .. 38) through the table at 0C140E54: grade 0 is
// the best, 8 the worst, and 9 replaces 8 in mode 5. The frame counter drives the screen: a fade in over the first
// 30 frames, the grade stamp zooming in from frame 51 with its sound at frame 70, a wait for the side's button at
// frame 80 (frame 81 once it is pressed), a fade out from frame 81 and the end after frame 113.
#include <cmath>
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::competition {
namespace {

constexpr uint32_t kSideControllerClass = 0x0C085CD8;  // side_controller_class(side)
constexpr uint32_t kClearLayerFlags = 0x0C122CC0;      // sprite_layer_clear_flags_all()
constexpr uint32_t kPlacePanelCells = 0x0C0ECB9C;      // hud_place_panel_cells(count)
constexpr uint32_t kDrawUnitSprite = 0x0C0ED110;       // hud_draw_unit_sprite(asset, x, y, depth)
constexpr uint32_t kDrawSpriteAlpha = 0x0C0ECE54;      // hud_draw_sprite_alpha(asset, x, y, sx, sy, depth, alpha)
constexpr uint32_t kDrawThreeDigits = 0x0C0860E8;      // draw_three_digit_number(value, x, y)
constexpr uint32_t kMeterLevel = 0x0C0CD5DE;           // hud_compute_meter_level(last row, side) -> level
constexpr uint32_t kRankWordsDescending = 0x0C084988;  // rank_words_descending(words, ranks, count)
constexpr uint32_t kPlaySoundA = 0x0C11603E;           // snd_play_se_command_2(sound)
constexpr uint32_t kPlaySoundB = 0x0C116052;           // snd_play_se_command_3(sound)

// The screen record.
constexpr uint32_t kLastRow = 0, kTeam = 1, kFrame = 7, kMode = 8, kEarnedFlags = 12;

// The match context (the current object) and its control record.
constexpr uint32_t kControlRecord = 12, kControlSide = 10;   // record word, then the side byte in it
constexpr uint32_t kPadPressed = 0x44, kPadHeld = 0x3C;      // pad words, 16 bits per side
constexpr uint32_t kContinueButton = 0x4;                    // the button that ends the wait
constexpr uint32_t kBlockingButtons = 1795;                  // 0x703: the wait ignores it while one of these is held
constexpr uint32_t kBitsPerSide = 16;

// The team statistics table: rows of 80 bytes, a 40-byte entry per side.
constexpr uint32_t kTeamStats = 0x0C2E65BC, kRowBytes = 80, kSideBytes = 40;
constexpr uint32_t kGoals = 0, kFigureA = 4, kFigureB = 5, kFigureC = 8, kFigureD = 16;   // bytes, +16 a word

// The saved statistics block: a word of flags and a halfword counter the run's end updates.
constexpr uint32_t kSaveFlags = 0x0C2DB4B4 + 48, kSaveCounter = 0x0C2DB4B4 + 52;
constexpr uint16_t kCounterCost = 5;

constexpr uint32_t kGradeOfLevel = 0x0C140E54;         // u8 per meter level 0 .. 38
constexpr int32_t kTopLevel = 38;
constexpr uint32_t kWorstGrade = 8, kWorstGradeMode5 = 9;
constexpr int32_t kMode5 = 5;

// Sprite and sound tables.
constexpr uint32_t kTeamNameSprites = 0x0C12DDB8, kTeamSecondSprites = 0x0C12DE08;   // s16 per team
constexpr uint32_t kGradeSprites = 0x0C12DE58;         // s16 per grade
constexpr uint32_t kModeSprites = 0x0C12DE80;          // s16 per competition mode
constexpr uint32_t kRemarkSprites = 0x0C12DE94;        // s16: four weakest-figure remarks, then one per grade
constexpr uint32_t kGradeRemarks = 4;
constexpr uint32_t kGradeSounds = 0x0C12DEB0;          // u32 per grade
constexpr uint32_t kTitleSprite = 20739, kModeLabelSprite = 20795, kFigureLabelSprite = 20798;
constexpr uint32_t kFigureUnitSprite = 20784, kFigureALabelSprite = 20781;
constexpr uint32_t kGoalsForLabelSprite = 20799, kGoalsAgainstLabelSprite = 20800, kRemarkLabelSprite = 17938;
constexpr uint32_t kFadeSprite = 17856;
constexpr uint32_t kOpeningSound = 236, kCloseSoundA = 286, kCloseSoundB = 285;

// Frame counter steps.
constexpr int32_t kFadeInEnd = 30, kOpeningSoundFrame = 20, kStampStart = 50, kGradeSoundFrame = 70;
constexpr int32_t kWaitFrame = 80, kAfterWaitFrame = 81, kLastFrame = 113;

// Layout (screen units).
constexpr float kLeftX = 80.0f, kHeaderY = 104.0f, kTeamNameX = 384.0f, kTeamSecondX = 432.0f;
constexpr float kModeLabelX = 88.0f, kModeLabelY = 160.0f, kModeX = 536.0f, kModeY = 152.0f;
constexpr float kFirstLineY = 208.0f, kSecondLineY = 248.0f, kFigureUnitX = 272.0f, kLeftNumberX = 256.0f;
constexpr float kRightLabelX = 368.0f, kRightNumberX = 512.0f;
constexpr float kRemarkLabelX = 136.0f, kRemarkLabelY = 304.0f, kGradeRemarkY = 328.0f, kWeakestRemarkY = 368.0f;
constexpr float kHeaderDepth = 0x1.04d55p-9f;          // 0.00199 (0x3B026AA8)
constexpr float kBodyDepth = 0x1.0385c4p-9f;           // 0.00198 (0x3B01C2E2)
constexpr float kFadeDepth = 0x1.00e6aep-9f;           // 0.00196 (0x3B007357)
constexpr float kFadeX = -8.0f, kFadeY = -8.0f, kFadeScaleX = 82.0f, kFadeScaleY = 62.0f;
constexpr float kFadeFrames = 30.0f;

// The grade stamp: four copies, two frames apart in time, each shrinking from a large scale to 1 while it fades in.
constexpr int32_t kStampCopyEnd = 8, kStampCopyStep = 2, kStampDelay = 24;
constexpr float kStampShrink = 4.0f, kStampFadeFrames = 30.0f;
constexpr float kStampCentreX = 320.0f, kStampHalfWidth = 48.0f, kStampCentreY = 116.0f, kStampHalfHeight = 44.0f;

// The four figures ranked to find the weakest, in the original's locals (rank_words_descending reads and writes
// them there).
constexpr uint32_t kRanks = 36, kScores = 52;
constexpr uint32_t kFigures = 4;
constexpr uint32_t kWeakestRank = 3;
constexpr int32_t kFigureOffset = 50, kFigureDOffset = 100, kFigureDScale = 10;
constexpr uint32_t kFigureAScale = 5, kNoFigureAScore = 1000;

constexpr uint32_t kFrameBytes = 112;   // r8..r13, fr12..fr15, pr and 68 bytes of locals

// Picking the reward: the first four rows are averaged into row 4 for the meter, then row 4 is cleared again.
constexpr uint32_t kClearTeamStatsRow = 0x0C0E8930;   // sub_0c0e8930(row): zeroes that 80-byte row
constexpr int32_t kRowsBeforeReward = 4;
constexpr uint32_t kAverageRow = 4;
constexpr int32_t kAveragedRows = 4;
constexpr uint32_t kFigureE = 9;                      // a signed byte
constexpr uint32_t kRewardCode = 6;                   // screen record: s8 code of the reward
constexpr uint32_t kRewardBits = 0x0C12DED8;          // u32 save-flag bit per grade 0 .. 6
constexpr uint32_t kRewardCodes = 0x0C12DEF4;         // s8 per grade
constexpr int32_t kRewardGrades = 7;
constexpr int32_t kCounterStep = 5;                   // every 5 counts of the saved counter improve the grade by one
constexpr uint16_t kCounterLimit = 35;
constexpr uint32_t kPickFrameBytes = 56;              // r8..r13, pr and 28 bytes of locals

uint32_t sprite(uint32_t table, uint32_t index) {
    return static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(table + 2 * index)));
}

void draw_unit(uint32_t asset, float x, float y, float depth) { call_game(kDrawUnitSprite, asset, x, y, depth); }

void draw_number(uint32_t value, float x, float y) { call_game(kDrawThreeDigits, value, x, y); }

// The full-screen fade sprite at `opacity`.
void draw_fade(float opacity) {
    call_game(kDrawSpriteAlpha, kFadeSprite, kFadeX, kFadeY, kFadeScaleX, kFadeScaleY, kFadeDepth, opacity);
}

// The meter level clamped to 0 .. 38 the way the originals do it: they ask the meter again for each test (the meter
// also stores its terms, so every call counts). `last_row()` is the meter's row argument, read for each call.
template <typename LastRow>
int32_t clamped_meter_level(LastRow last_row, uint32_t side) {
    const auto level = [&] { return static_cast<int8_t>(call_game<uint32_t>(kMeterLevel, last_row(), side)); };
    if (level() < 0) return 0;
    if (level() > kTopLevel) return kTopLevel;
    return level();
}

uint32_t grade_of_level(int32_t level) { return load<uint8_t>(kGradeOfLevel + static_cast<uint32_t>(level)); }

}  // namespace

// rating_screen_draw @0C086176(screen): draws the rating screen for the context's side and advances its frame counter;
// returns 1 on the frame the screen ends (its frame counter past 113), after adding the run's flags to the saved
// flags in mode 5 or taking 5 from the saved counter (down to 0) otherwise - nothing when the run earned no flags.
int32_t draw_rating_screen(uint32_t screen, ContextPointer context) {
    const SavedCalleeSavedFloats savedFloats;   // the original saves and restores fr12..fr15
    const GuestFrame frame(kFrameBytes);
    const auto byte = [screen](uint32_t field) { return static_cast<int32_t>(load<int8_t>(screen + field)); };
    const auto u = [](int32_t value) { return static_cast<uint32_t>(value); };

    const int32_t side = load<int8_t>(load<uint32_t>(context.address + kControlRecord) + kControlSide);
    call_game(kSideControllerClass, u(side));
    call_game(kClearLayerFlags);
    call_game(kPlacePanelCells, 4u);

    // Header: the title and the team's two sprites (the team byte is read again for each).
    draw_unit(kTitleSprite, kLeftX, kHeaderY, kHeaderDepth);
    draw_unit(sprite(kTeamNameSprites, u(byte(kTeam))), kTeamNameX, kHeaderY, kHeaderDepth);
    draw_unit(sprite(kTeamSecondSprites, u(byte(kTeam))), kTeamSecondX, kHeaderY, kHeaderDepth);

    // Totals over the rows played (0 .. last row, the bound re-read each time): the side's own figures and two of
    // the other side's (its goals, the goals against, and its +4 byte).
    const uint32_t own = kSideBytes * u(side), other = kSideBytes * (1u ^ u(side));
    uint32_t goalsFor = 0, goalsAgainst = 0, totalB = 0, otherTotalA = 0, totalC = 0, totalD = 0;
    for (int32_t row = 0; row < byte(kLastRow) + 1; ++row) {
        const uint32_t ownEntry = kTeamStats + kRowBytes * u(row) + own;
        const uint32_t otherEntry = kTeamStats + kRowBytes * u(row) + other;
        goalsFor += load<uint8_t>(ownEntry + kGoals);
        goalsAgainst += load<uint8_t>(otherEntry + kGoals);
        totalB += load<uint8_t>(ownEntry + kFigureB);
        otherTotalA += load<uint8_t>(otherEntry + kFigureA);
        totalC += load<uint8_t>(ownEntry + kFigureC);
        totalD += load<uint32_t>(ownEntry + kFigureD);
    }
    const int32_t averageB = game_div(static_cast<int32_t>(totalB), byte(kLastRow) + 1);

    uint32_t grade = grade_of_level(clamped_meter_level([&] { return u(byte(kLastRow)); }, u(side)));
    const int32_t rowsPlayed = byte(kLastRow) + 1;
    const int32_t averageC = game_div(static_cast<int32_t>(totalC), rowsPlayed);
    const int32_t averageD = game_div(static_cast<int32_t>(totalD), rowsPlayed);
    if (grade == kWorstGrade && byte(kMode) == kMode5) grade = kWorstGradeMode5;

    // The grade stamp, from frame 51: four copies, each larger the later it starts and fading in over 30 frames.
    if (byte(kFrame) > kStampStart) {
        const int32_t sinceStart = byte(kFrame) - kStampStart;
        for (int32_t copy = 0; copy < kStampCopyEnd; copy += kStampCopyStep) {
            float scale = static_cast<float>(copy - sinceStart + kStampDelay) / kStampShrink + 1.0f;
            if (1.0f > scale) scale = 1.0f;
            const float opacity = static_cast<float>(sinceStart - copy) / kStampFadeFrames;
            call_game(kDrawSpriteAlpha, sprite(kGradeSprites, grade), kStampCentreX - scale * kStampHalfWidth,
                      kStampCentreY - scale * kStampHalfHeight, scale, scale, kBodyDepth, opacity);
        }
    }
    if (byte(kFrame) == kOpeningSoundFrame) call_game(kPlaySoundB, kOpeningSound);
    if (byte(kFrame) == kGradeSoundFrame) call_game(kPlaySoundB, load<uint32_t>(kGradeSounds + 4 * grade));

    // The competition mode and the figures.
    draw_unit(kModeLabelSprite, kModeLabelX, kModeLabelY, kBodyDepth);
    draw_unit(sprite(kModeSprites, u(byte(kMode))), kModeX, kModeY, kBodyDepth);
    draw_unit(kFigureLabelSprite, kLeftX, kFirstLineY, kBodyDepth);
    draw_unit(kFigureUnitSprite, kFigureUnitX, kFirstLineY, kBodyDepth);
    draw_number(u(averageB), kLeftNumberX, kFirstLineY);
    draw_unit(kFigureALabelSprite, kLeftX, kSecondLineY, kBodyDepth);
    draw_number(otherTotalA, kLeftNumberX, kSecondLineY);
    draw_unit(kGoalsForLabelSprite, kRightLabelX, kFirstLineY, kBodyDepth);
    draw_number(goalsFor, kRightNumberX, kFirstLineY);
    draw_unit(kGoalsAgainstLabelSprite, kRightLabelX, kSecondLineY, kBodyDepth);
    draw_number(goalsAgainst, kRightNumberX, kSecondLineY);

    // The weakest of four scores: the averages of +5 and +8 less 50, five per row not counted in the other side's
    // +4 total (1000 when that total is 0) and a tenth of the +16 average less 100. The last figure ranked 3 wins.
    store<uint32_t>(frame[kScores + 0], u(averageB - kFigureOffset));
    store<uint32_t>(frame[kScores + 4], u(averageC - kFigureOffset));
    store<uint32_t>(frame[kScores + 8], (u(byte(kLastRow)) - otherTotalA) * kFigureAScale);
    store<uint32_t>(frame[kScores + 12], u(game_div(averageD - kFigureDOffset, kFigureDScale)));
    if (otherTotalA == 0) store<uint32_t>(frame[kScores + 8], kNoFigureAScore);
    call_game(kRankWordsDescending, frame[kScores], frame[kRanks], kFigures);
    uint32_t weakest = 0;
    for (uint32_t figure = 0; figure < kFigures; ++figure) {
        if (load<uint32_t>(frame[kRanks + 4 * figure]) == kWeakestRank) weakest = figure;
    }
    draw_unit(kRemarkLabelSprite, kRemarkLabelX, kRemarkLabelY, kBodyDepth);
    draw_unit(sprite(kRemarkSprites, grade + kGradeRemarks), kLeftX, kGradeRemarkY, kBodyDepth);
    draw_unit(sprite(kRemarkSprites, weakest), kLeftX, kWeakestRemarkY, kBodyDepth);

    // Frame 80 waits for the side's button (pressed, with none of the blocking buttons held); the frame counter
    // stays there until then.
    if (byte(kFrame) == kWaitFrame) {
        const uint32_t shift = kBitsPerSide * u(side);
        if ((load<uint32_t>(context.address + kPadPressed) & logical_shift(kContinueButton, shift)) == 0) return 0;
        if ((load<uint32_t>(context.address + kPadHeld) & logical_shift(kBlockingButtons, shift)) != 0) return 0;
        call_game(kPlaySoundA, kCloseSoundA);
        call_game(kPlaySoundA, kCloseSoundB);
        store<int8_t>(screen + kFrame, static_cast<int8_t>(kAfterWaitFrame));
        return 0;
    }

    if (byte(kFrame) < kFadeInEnd) {
        draw_fade(std::fabs(static_cast<float>(byte(kFrame) - kFadeInEnd) / kFadeFrames));
    }
    if (byte(kFrame) > kWaitFrame) {
        draw_fade(std::fabs(static_cast<float>(byte(kFrame) - kWaitFrame) / kFadeFrames));
    }
    store<int8_t>(screen + kFrame, static_cast<int8_t>(byte(kFrame) + 1));
    if (byte(kFrame) <= kLastFrame) return 0;

    if (load<uint32_t>(screen + kEarnedFlags) != 0) {
        if (byte(kMode) == kMode5) {
            store<uint32_t>(kSaveFlags, load<uint32_t>(kSaveFlags) | load<uint32_t>(screen + kEarnedFlags));
        } else if (load<uint16_t>(kSaveCounter) >= kCounterCost) {
            store<uint16_t>(kSaveCounter, static_cast<uint16_t>(load<uint16_t>(kSaveCounter) - kCounterCost));
        } else {
            store<uint16_t>(kSaveCounter, 0);
        }
    }
    return 1;
}

// rating_screen_pick_reward @0C0866A0(screen), before the rating screen once at least four rows are played: averages the
// side's first four statistics rows into row 4 (the side's +5, +8, +9 and +16 figures, the other side's +4 and
// goals), takes the grade the meter gives with that row, zeroes row 4 again and picks the reward.
// The grade improves by one for every 5 counts of the saved counter; the reward is the first grade from there up to
// 6 whose save-flag bit is not set yet: its bit goes to the screen's +12 word and its code to +6. A run that earns
// nothing (the +12 word, which nothing here clears, is 0) adds one to the saved counter, up to 35.
void pick_rating_reward(uint32_t screen, ContextPointer context) {
    const GuestFrame frame(kPickFrameBytes);
    const int32_t side = load<int8_t>(load<uint32_t>(context.address + kControlRecord) + kControlSide);
    if (load<int8_t>(screen + kLastRow) < kRowsBeforeReward) return;

    const uint32_t own = kSideBytes * static_cast<uint32_t>(side);
    const uint32_t other = kSideBytes * (1u ^ static_cast<uint32_t>(side));
    const uint32_t averageRow = kTeamStats + kRowBytes * kAverageRow;
    uint32_t totalB = 0, totalC = 0, totalD = 0, totalE = 0, otherTotalA = 0, goalsAgainst = 0;
    for (uint32_t row = kTeamStats; row < averageRow; row += kRowBytes) {
        totalB += load<uint8_t>(row + own + kFigureB);
        totalC += load<uint8_t>(row + own + kFigureC);
        totalD += load<uint32_t>(row + own + kFigureD);
        totalE += static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(row + own + kFigureE)));
        otherTotalA += load<uint8_t>(row + other + kFigureA);
        goalsAgainst += load<uint8_t>(row + other + kGoals);
    }
    const auto average = [](uint32_t total) { return game_div(static_cast<int32_t>(total), kAveragedRows); };
    store<uint8_t>(averageRow + own + kFigureB, static_cast<uint8_t>(average(totalB)));
    store<uint8_t>(averageRow + own + kFigureC, static_cast<uint8_t>(average(totalC)));
    store<uint32_t>(averageRow + own + kFigureD, static_cast<uint32_t>(average(totalD)));
    store<uint8_t>(averageRow + own + kFigureE, static_cast<uint8_t>(average(totalE)));
    store<uint8_t>(averageRow + other + kFigureA, static_cast<uint8_t>(average(otherTotalA)));
    store<uint8_t>(averageRow + other + kGoals, static_cast<uint8_t>(average(goalsAgainst)));

    int32_t grade = static_cast<int32_t>(
        grade_of_level(clamped_meter_level([] { return kAverageRow; }, static_cast<uint32_t>(side))));
    call_game(kClearTeamStatsRow, kAverageRow);

    const uint16_t counter = load<uint16_t>(kSaveCounter);
    if (counter >= kCounterStep) grade -= game_div(counter, kCounterStep);
    if (grade < 0) grade = 0;
    for (int32_t candidate = grade; candidate < kRewardGrades; ++candidate) {
        const uint32_t bit = kRewardBits + 4 * static_cast<uint32_t>(candidate);
        if ((load<uint32_t>(kSaveFlags) & load<uint32_t>(bit)) == 0) {
            grade = candidate;
            store<uint32_t>(screen + kEarnedFlags, load<uint32_t>(bit));
            break;
        }
    }

    if (load<uint32_t>(screen + kEarnedFlags) != 0) {
        store<int8_t>(screen + kRewardCode, load<int8_t>(kRewardCodes + static_cast<uint32_t>(grade)));
        return;
    }
    store<uint16_t>(kSaveCounter, static_cast<uint16_t>(load<uint16_t>(kSaveCounter) + 1));
    if (load<uint16_t>(kSaveCounter) > kCounterLimit) store<uint16_t>(kSaveCounter, kCounterLimit);
}

}  // namespace vs2::game::competition

VS2_GAME_FUNCTION(0x0C086176, rating_screen_draw, game::competition::draw_rating_screen)
VS2_GAME_FUNCTION(0x0C0866A0, rating_screen_pick_reward, game::competition::pick_rating_reward)